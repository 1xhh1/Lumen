// Bookmark creation, editing, moving, deletion and folder maintenance.
// Every mutation backs up the live file into %APPDATA%\Lumen\backups, writes a
// temp file, replaces the original and verifies the change survived Edge.
#include "data.h"

#include <windows.h>
#include <algorithm>
#include <chrono>
#include <thread>

#include "json.h"
#include "util.h"

namespace {

const char* const kRootLabels[] = {"收藏夹栏", "其他收藏夹", "移动设备书签", "工作区"};
const char* const kRootKeys[] = {"bookmark_bar", "other", "synced", "workspaces_v2"};

std::string backup_dir() {
    std::string base = appdata_dir();
    if (base.empty()) base = temp_dir();
    return path_join(path_join(base, "Lumen"), "backups");
}

std::string temp_path_for(const std::string& file) {
    std::string dir = path_parent(file);
    std::string name = path_filename(file);
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) name = name.substr(0, dot);
    return path_join(dir, name + ".lumen-tmp");
}

MutateResult fail(const std::string& message) {
    MutateResult r;
    r.ok = false;
    r.message = message;
    return r;
}

const char* root_key_of_label(const std::string& label) {
    for (int i = 0; i < 4; i++) if (label == kRootLabels[i]) return kRootKeys[i];
    return nullptr;
}

std::string root_label_of_key(const std::string& key) {
    for (int i = 0; i < 4; i++) if (key == kRootKeys[i]) return kRootLabels[i];
    return "收藏夹栏";
}

Json* children_of(Json* node) {
    Json* ch = node ? node->get("children") : nullptr;
    return (ch && ch->is_array()) ? ch : nullptr;
}

Json* node_at(Json* node, const std::vector<size_t>& path, size_t idx = 0) {
    if (!node) return nullptr;
    if (idx == path.size()) return node;
    Json* ch = children_of(node);
    if (!ch || path[idx] >= ch->array.size()) return nullptr;
    return node_at(&ch->array[path[idx]], path, idx + 1);
}

Json* parent_of(Json* root, const std::vector<size_t>& path) {
    if (path.empty() || !root) return nullptr;
    std::vector<size_t> parent_path(path.begin(), path.end() - 1);
    return node_at(root, parent_path);
}

std::string node_guid(const Json& node) {
    const Json* g = node.get("guid");
    if (!g) g = node.get("id");
    return g ? g->as_string() : "";
}

bool find_by_id(const Json& node, const std::string& id, std::vector<size_t>& path) {
    const Json* ch = node.get("children");
    if (!ch || !ch->is_array()) return false;
    for (size_t i = 0; i < ch->array.size(); i++) {
        const Json& child = ch->array[i];
        if (node_guid(child) == id) {
            path.push_back(i);
            return true;
        }
        path.push_back(i);
        if (find_by_id(child, id, path)) return true;
        path.pop_back();
    }
    return false;
}

void max_id(const Json& node, uint64_t& mx) {
    if (const Json* id = node.get("id")) {
        if (id->is_string()) {
            char* end = nullptr;
            unsigned long long v = std::strtoull(id->string.c_str(), &end, 10);
            if (end && end != id->string.c_str()) mx = std::max(mx, (uint64_t)v);
        } else if (id->is_number()) {
            mx = std::max(mx, (uint64_t)id->number);
        }
    }
    if (const Json* ch = node.get("children"); ch && ch->is_array())
        for (const Json& c : ch->array) max_id(c, mx);
}

uint64_t highest_id(const Json& json) {
    uint64_t mx = 0;
    if (const Json* roots = json.get("roots"); roots && roots->is_object())
        for (const auto& [k, v] : roots->object) max_id(v, mx);
    return mx;
}

void collect_url_strings(const Json& node, std::vector<std::string>& out) {
    if (node.get("type") && node.get("type")->as_string() == "url") {
        if (const Json* url = node.get("url"); url && url->is_string()) out.push_back(url->string);
        return;
    }
    if (const Json* ch = node.get("children"); ch && ch->is_array())
        for (const Json& c : ch->array) collect_url_strings(c, out);
}

struct PathResult {
    bool ok = false;
    std::string root_key;
    std::vector<size_t> path;
    std::string error;
};

PathResult resolve_path(const Json& json, const std::vector<std::string>& parts) {
    PathResult out;
    std::string root_label = "收藏夹栏";
    size_t rest_start = 0;
    if (!parts.empty() && root_key_of_label(parts[0])) {
        root_label = parts[0];
        rest_start = 1;
    }
    out.root_key = root_key_of_label(root_label);
    const Json* roots = json.get("roots");
    if (!roots || !roots->is_object()) { out.error = "书签文件缺少 roots"; return out; }
    const Json* root = roots->get(out.root_key);
    if (!root) { out.error = "找不到根节点 " + out.root_key; return out; }
    const Json* current = root;
    for (size_t i = rest_start; i < parts.size(); i++) {
        const std::string& part = parts[i];
        const Json* ch = current->get("children");
        if (!ch || !ch->is_array()) { out.error = "「" + part + "」的父级没有子节点"; return out; }
        size_t index = (size_t)-1;
        for (size_t k = 0; k < ch->array.size(); k++) {
            const Json& child = ch->array[k];
            std::string type = child.get("type") ? child.get("type")->as_string() : "";
            std::string name = child.get("name") ? child.get("name")->as_string() : "";
            if (type == "folder" && name == part) { index = k; break; }
        }
        if (index == (size_t)-1) { out.error = "找不到文件夹「" + part + "」"; return out; }
        out.path.push_back(index);
        current = &ch->array[index];
    }
    out.ok = true;
    return out;
}

std::string clean_url_input(const std::string& url, bool* ok) {
    std::string trimmed = trim(url);
    std::string lower = to_lower_ascii(trimmed);
    if (starts_with(lower, "http://") || starts_with(lower, "https://")) {
        if (ok) *ok = true;
        return trimmed;
    }
    if (ok) *ok = false;
    return "";
}

std::string folder_label_for(const std::string& root_key, const std::vector<std::string>& folder_path) {
    std::string label = root_label_of_key(root_key);
    size_t start = (!folder_path.empty() && root_key_of_label(folder_path[0])) ? 1 : 0;
    for (size_t i = start; i < folder_path.size(); i++) label += " / " + folder_path[i];
    return label;
}

void touch_folder(Json* node) {
    if (node && node->is_object()) node->set("date_modified", Json::make_string(chrome_time_now()));
}

struct Target {
    std::string profile_dir;
    std::string file;
    std::string original;
    Json json;

    bool load(const std::string& profile, MutateResult& error) {
        std::string user_data = edge_user_data_dir();
        if (user_data.empty()) { error = fail("未找到 Edge 用户数据目录"); return false; }
        profile_dir = profile.empty() ? "Default" : profile;
        file = path_join(path_join(user_data, profile_dir), "Bookmarks");
        if (!read_file_bytes(file, original)) { error = fail("无法读取 " + file); return false; }
        if (!Json::parse(original, json)) { error = fail("书签文件无法解析"); return false; }
        return true;
    }

    MutateResult commit(const std::string& success, const std::string* expect_url, const std::string* deleted_url) {
        std::string bdir = backup_dir();
        ensure_dir(bdir);
        std::string backup_path = path_join(bdir, "Bookmarks-" + profile_dir + "-" + std::to_string(now_ms()) + ".json");
        write_file_bytes(backup_path, original);

        std::string serialized = json.dump();
        std::string tmp = temp_path_for(file);
        if (!write_file_bytes(tmp, serialized)) return fail("写入失败");
        if (!replace_file(tmp, file)) {
            remove_file(tmp);
            return fail("替换书签文件失败");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        std::string fresh_raw = read_file_text(file);
        Json fresh;
        bool parsed = !fresh_raw.empty() && Json::parse(fresh_raw, fresh);
        bool verified = false;
        if (parsed) {
            std::vector<std::string> urls;
            if (const Json* roots = fresh.get("roots"); roots && roots->is_object())
                for (const auto& [k, v] : roots->object) collect_url_strings(v, urls);
            if (expect_url) {
                std::string key = trim(*expect_url);
                while (!key.empty() && key.back() == '/') key.pop_back();
                for (const std::string& u : urls) {
                    std::string t = trim(u);
                    while (!t.empty() && t.back() == '/') t.pop_back();
                    if (t == key) { verified = true; break; }
                }
            } else if (deleted_url) {
                std::string key = trim(*deleted_url);
                while (!key.empty() && key.back() == '/') key.pop_back();
                verified = true;
                for (const std::string& u : urls) {
                    std::string t = trim(u);
                    while (!t.empty() && t.back() == '/') t.pop_back();
                    if (t == key) { verified = false; break; }
                }
            } else {
                verified = true;
            }
        }
        MutateResult r;
        r.ok = verified;
        r.verified = verified;
        r.backup = backup_path;
        r.message = verified ? success : success + "，但 Edge 已覆盖文件；请重启 Edge 后重试";
        return r;
    }
};

std::string normalize_folder_name(const std::string& name) { return trim(name); }

bool folder_child_exists(const Json* parent, const std::string& name) {
    const Json* ch = parent ? parent->get("children") : nullptr;
    if (!ch || !ch->is_array()) return false;
    for (const Json& c : ch->array) {
        if (c.get("type") && c.get("type")->as_string() == "folder" && c.get("name") && c.get("name")->as_string() == name) return true;
    }
    return false;
}

bool url_child_exists(const Json* parent, const std::string& url) {
    const Json* ch = parent ? parent->get("children") : nullptr;
    if (!ch || !ch->is_array()) return false;
    std::string key = trim(url);
    while (!key.empty() && key.back() == '/') key.pop_back();
    for (const Json& c : ch->array) {
        if (!(c.get("type") && c.get("type")->as_string() == "url")) continue;
        const Json* cu = c.get("url");
        if (!cu || !cu->is_string()) continue;
        std::string t = trim(cu->string);
        while (!t.empty() && t.back() == '/') t.pop_back();
        if (t == key) return true;
    }
    return false;
}

void append_child(Json* parent, Json node) {
    Json* ch = parent->get("children");
    if (ch && ch->is_array()) ch->push(std::move(node));
    else parent->set("children", Json::make_string("")); // replaced below
}

Json make_url_node(const std::string& title, const std::string& url, const std::string& id) {
    Json node = Json::make_object();
    node.set("date_added", Json::make_string(chrome_time_now()));
    node.set("date_last_used", Json::make_string("0"));
    node.set("guid", Json::make_string(new_guid()));
    node.set("id", Json::make_string(id));
    node.set("name", Json::make_string(title));
    node.set("type", Json::make_string("url"));
    node.set("url", Json::make_string(url));
    return node;
}

Json make_folder_node(const std::string& name, const std::string& id) {
    Json node = Json::make_object();
    node.set("children", Json::make_array());
    node.set("date_added", Json::make_string(chrome_time_now()));
    node.set("date_last_used", Json::make_string("0"));
    node.set("date_modified", Json::make_string(chrome_time_now()));
    node.set("guid", Json::make_string(new_guid()));
    node.set("id", Json::make_string(id));
    node.set("name", Json::make_string(name));
    node.set("type", Json::make_string("folder"));
    return node;
}

} // namespace

MutateResult create_folder(const std::string& profile, const std::vector<std::string>& folder_path, const std::string& name_in) {
    std::string name = normalize_folder_name(name_in);
    if (name.empty()) return fail("文件夹名称不能为空");
    if (name.find('/') != std::string::npos) return fail("文件夹名称不能包含 /");
    MutateResult error;
    Target target;
    if (!target.load(profile, error)) return error;
    PathResult resolved = resolve_path(target.json, folder_path);
    if (!resolved.ok) return fail(resolved.error);
    uint64_t highest = highest_id(target.json);
    Json* roots = target.json.get("roots");
    if (!roots || !roots->is_object()) return fail("书签文件缺少 roots");
    Json* root = roots->get(resolved.root_key);
    if (!root) return fail("找不到根节点 " + resolved.root_key);
    Json* parent = node_at(root, resolved.path);
    if (!parent) return fail("文件夹结构异常");
    if (folder_child_exists(parent, name)) return fail("「" + name + "」已存在");
    Json node = make_folder_node(name, std::to_string(highest + 1));
    Json* ch = parent->get("children");
    if (ch && ch->is_array()) ch->push(std::move(node));
    else parent->set("children", Json::make_array()).push(std::move(node));
    touch_folder(parent);

    std::vector<std::string> full = folder_path;
    if (full.empty()) full.push_back(root_label_of_key(resolved.root_key));
    full.push_back(name);
    return target.commit("已创建文件夹「" + join(full, " / ") + "」", nullptr, nullptr);
}

MutateResult add_bookmark_crud(const std::string& profile, const std::vector<std::string>& folder_path, const std::string& url_in, const std::string& title_in) {
    bool ok = false;
    std::string url = clean_url_input(url_in, &ok);
    if (!ok) return fail("只支持 http/https 链接");
    MutateResult error;
    Target target;
    if (!target.load(profile, error)) return error;
    PathResult resolved = resolve_path(target.json, folder_path);
    if (!resolved.ok) return fail(resolved.error);
    uint64_t highest = highest_id(target.json);
    Json* roots = target.json.get("roots");
    if (!roots || !roots->is_object()) return fail("书签文件缺少 roots");
    Json* root = roots->get(resolved.root_key);
    if (!root) return fail("找不到根节点 " + resolved.root_key);
    Json* folder = node_at(root, resolved.path);
    if (!folder) return fail("文件夹结构异常");
    std::string label = folder_label_for(resolved.root_key, folder_path);
    if (url_child_exists(folder, url)) {
        MutateResult r;
        r.ok = true;
        r.verified = true;
        r.message = "该链接已在「" + label + "」中";
        return r;
    }
    std::string display_title = trim(title_in).empty() ? url : trim(title_in);
    Json node = make_url_node(display_title, url, std::to_string(highest + 1));
    Json* ch = folder->get("children");
    if (ch && ch->is_array()) ch->push(std::move(node));
    else folder->set("children", Json::make_array()).push(std::move(node));
    touch_folder(folder);
    return target.commit("已添加到「" + label + "」", &url, nullptr);
}

MutateResult update_bookmark(const std::string& profile, const std::string& id, const std::string* title, const std::string* url) {
    if (trim(id).empty()) return fail("缺少书签标识");
    bool have_url = url != nullptr;
    std::string new_url;
    if (have_url) {
        bool ok = false;
        new_url = clean_url_input(*url, &ok);
        if (!ok) return fail("只支持 http/https 链接");
    }
    MutateResult error;
    Target target;
    if (!target.load(profile, error)) return error;
    Json* roots = target.json.get("roots");
    if (!roots || !roots->is_object()) return fail("书签文件缺少 roots");
    bool found = false;
    std::string root_key;
    std::vector<size_t> local;
    for (auto& [key, root] : roots->object) {
        std::vector<size_t> probe;
        if (find_by_id(root, id, probe)) {
            root_key = key;
            local = probe;
            found = true;
            break;
        }
    }
    if (!found) return fail("书签已不存在，可能已被修改，请重新扫描");
    Json* root = roots->get(root_key);
    Json* node = node_at(root, local);
    if (!node || !node->is_object()) return fail("书签结构异常");
    if (!(node->get("type") && node->get("type")->as_string() == "url")) return fail("只能编辑网址类型的书签");
    if (title) {
        std::string new_title = trim(*title);
        if (new_title.empty()) return fail("标题不能为空");
        node->set("name", Json::make_string(new_title));
    }
    if (have_url) node->set("url", Json::make_string(new_url));
    if (Json* parent = parent_of(root, local)) touch_folder(parent);
    return target.commit("书签已更新", have_url ? &new_url : nullptr, nullptr);
}

MutateResult delete_bookmark(const std::string& profile, const std::string& id) {
    if (trim(id).empty()) return fail("缺少书签标识");
    MutateResult error;
    Target target;
    if (!target.load(profile, error)) return error;
    Json* roots = target.json.get("roots");
    if (!roots || !roots->is_object()) return fail("书签文件缺少 roots");
    bool found = false;
    std::string root_key;
    std::vector<size_t> local;
    std::string url;
    for (auto& [key, root] : roots->object) {
        std::vector<size_t> probe;
        if (find_by_id(root, id, probe)) {
            root_key = key;
            local = probe;
            if (Json* node = node_at(&root, probe)) {
                if (const Json* u = node->get("url")) url = u->as_string();
            }
            found = true;
            break;
        }
    }
    if (!found) return fail("书签已不存在，可能已被修改，请重新扫描");
    Json* root = roots->get(root_key);
    if (!root) return fail("找不到根节点 " + root_key);
    Json* parent = parent_of(root, local);
    if (!parent) return fail("书签结构异常");
    Json* ch = children_of(parent);
    size_t index = local.back();
    if (!ch || index >= ch->array.size()) return fail("书签结构异常");
    ch->array.erase(ch->array.begin() + (std::ptrdiff_t)index);
    touch_folder(parent);
    return target.commit("书签已删除", nullptr, &url);
}

MutateResult move_bookmark(const std::string& profile, const std::string& id, const std::vector<std::string>& folder_path) {
    MutateResult error;
    Target target;
    if (!target.load(profile, error)) return error;
    PathResult resolved = resolve_path(target.json, folder_path);
    if (!resolved.ok) return fail(resolved.error);
    Json* roots = target.json.get("roots");
    if (!roots || !roots->is_object()) return fail("书签文件缺少 roots");
    bool found = false;
    std::string src_key;
    std::vector<size_t> src_path;
    Json node;
    for (auto& [key, root] : roots->object) {
        std::vector<size_t> probe;
        if (find_by_id(root, id, probe)) {
            src_key = key;
            src_path = probe;
            if (Json* n = node_at(&root, probe)) node = *n;
            found = true;
            break;
        }
    }
    if (!found) return fail("书签已不存在，可能已被修改，请重新扫描");
    std::vector<size_t> src_parent(src_path.begin(), src_path.end() - 1);
    if (src_key == resolved.root_key && src_parent == resolved.path) return fail("书签已在该文件夹中");
    std::string url = node.get("url") ? node.get("url")->as_string() : "";

    if (Json* src_root = roots->get(src_key)) {
        if (Json* parent = parent_of(src_root, src_path)) {
            Json* ch = children_of(parent);
            size_t index = src_path.back();
            if (ch && index < ch->array.size()) {
                Json moved = ch->array[index];
                ch->array.erase(ch->array.begin() + (std::ptrdiff_t)index);
                touch_folder(parent);
                node = std::move(moved);
            }
        }
    }
    if (Json* dest_root = roots->get(resolved.root_key)) {
        if (Json* folder = node_at(dest_root, resolved.path)) {
            Json* ch = folder->get("children");
            if (ch && ch->is_array()) ch->push(std::move(node));
            else folder->set("children", Json::make_array()).push(std::move(node));
            touch_folder(folder);
        }
    }
    std::string label = folder_label_for(resolved.root_key, folder_path);
    return target.commit("已移动到「" + label + "」", url.empty() ? nullptr : &url, nullptr);
}

MutateResult rename_folder(const std::string& profile, const std::vector<std::string>& folder_path, const std::string& name_in) {
    std::string name = normalize_folder_name(name_in);
    if (name.empty()) return fail("文件夹名称不能为空");
    if (name.find('/') != std::string::npos) return fail("文件夹名称不能包含 /");
    if (folder_path.empty()) return fail("根目录不能重命名");
    MutateResult error;
    Target target;
    if (!target.load(profile, error)) return error;
    PathResult resolved = resolve_path(target.json, folder_path);
    if (!resolved.ok) return fail(resolved.error);
    Json* roots = target.json.get("roots");
    if (!roots || !roots->is_object()) return fail("书签文件缺少 roots");
    Json* root = roots->get(resolved.root_key);
    if (!root) return fail("找不到根节点 " + resolved.root_key);
    Json* node = node_at(root, resolved.path);
    if (!node || !node->is_object()) return fail("文件夹已不存在，请重新扫描");
    if (!(node->get("type") && node->get("type")->as_string() == "folder")) return fail("只能重命名文件夹");
    node->set("name", Json::make_string(name));
    node->set("date_modified", Json::make_string(chrome_time_now()));
    return target.commit("文件夹已重命名为「" + name + "」", nullptr, nullptr);
}

MutateResult delete_folder(const std::string& profile, const std::vector<std::string>& folder_path) {
    if (folder_path.empty()) return fail("根目录不能删除");
    MutateResult error;
    Target target;
    if (!target.load(profile, error)) return error;
    PathResult resolved = resolve_path(target.json, folder_path);
    if (!resolved.ok) return fail(resolved.error);
    if (resolved.path.empty()) return fail("根目录不能删除");
    std::string name = folder_path.back();
    Json* roots = target.json.get("roots");
    if (!roots || !roots->is_object()) return fail("书签文件缺少 roots");
    Json* root = roots->get(resolved.root_key);
    if (!root) return fail("找不到根节点 " + resolved.root_key);
    Json* parent = parent_of(root, resolved.path);
    Json* ch = children_of(parent);
    size_t index = resolved.path.back();
    if (!parent || !ch || index >= ch->array.size()) return fail("文件夹已不存在，请重新扫描");
    ch->array.erase(ch->array.begin() + (std::ptrdiff_t)index);
    touch_folder(parent);
    return target.commit("已删除文件夹「" + name + "」及其中内容", nullptr, nullptr);
}
