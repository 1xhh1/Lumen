#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "icons_generated.h"
#include "util.h"

namespace {

struct SvgCursor {
    const char* s;
    size_t i = 0;
    size_t n = 0;
    void skip() {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == ',')) i++;
    }
    bool number(float& out) {
        skip();
        if (i >= n) return false;
        char* end = nullptr;
        out = std::strtof(s + i, &end);
        if (end == s + i) return false;
        i = (size_t)(end - s);
        return true;
    }
    bool command(char& out) {
        skip();
        if (i >= n) return false;
        char c = s[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            // 'e'/'E' cannot start a command here (only inside numbers).
            if (c == 'e' || c == 'E') return false;
            out = c;
            i++;
            return true;
        }
        return false;
    }
    bool end() {
        skip();
        return i >= n;
    }
};

void arc_to_bezier(ID2D1GeometrySink* sink, float x1, float y1, float rx, float ry, float phi_deg,
                   bool large_arc, bool sweep, float x2, float y2) {
    if (rx == 0 || ry == 0) {
        sink->AddLine(D2D1::Point2F(x2, y2));
        return;
    }
    rx = std::fabs(rx);
    ry = std::fabs(ry);
    float phi = phi_deg * 3.14159265358979323846f / 180.0f;
    float cosp = std::cos(phi), sinp = std::sin(phi);
    float dx2 = (x1 - x2) / 2.0f, dy2 = (y1 - y2) / 2.0f;
    float x1p = cosp * dx2 + sinp * dy2;
    float y1p = -sinp * dx2 + cosp * dy2;
    float lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lambda > 1.0f) {
        float scale = std::sqrt(lambda);
        rx *= scale;
        ry *= scale;
    }
    float sign = (large_arc != sweep) ? 1.0f : -1.0f;
    float num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
    float den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
    float factor = den == 0 ? 0.0f : sign * std::sqrt(std::max(0.0f, num / den));
    float cxp = factor * (rx * y1p / ry);
    float cyp = factor * (-ry * x1p / rx);
    float cx = cosp * cxp - sinp * cyp + (x1 + x2) / 2.0f;
    float cy = sinp * cxp + cosp * cyp + (y1 + y2) / 2.0f;
    auto angle = [](float ux, float uy, float vx, float vy) {
        float dot = ux * vx + uy * vy;
        float len = std::sqrt((ux * ux + uy * uy) * (vx * vx + vy * vy));
        float a = std::acos(std::clamp(len == 0 ? 1.0f : dot / len, -1.0f, 1.0f));
        if (ux * vy - uy * vx < 0) a = -a;
        return a;
    };
    float theta1 = angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry);
    float dtheta = angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);
    if (!sweep && dtheta > 0) dtheta -= 2.0f * 3.14159265358979323846f;
    if (sweep && dtheta < 0) dtheta += 2.0f * 3.14159265358979323846f;
    int segments = std::max(1, (int)std::ceil(std::fabs(dtheta) / (3.14159265358979323846f / 2.0f)));
    float delta = dtheta / segments;
    float t = (4.0f / 3.0f) * std::tan(delta / 4.0f);
    float theta = theta1;
    for (int k = 0; k < segments; k++) {
        float cos1 = std::cos(theta), sin1 = std::sin(theta);
        float cos2 = std::cos(theta + delta), sin2 = std::sin(theta + delta);
        auto map = [&](float x, float y) {
            return D2D1::Point2F(cx + cosp * rx * x - sinp * ry * y, cy + sinp * rx * x + cosp * ry * y);
        };
        D2D1_POINT_2F p1 = map(cos1 - t * sin1, sin1 + t * cos1);
        D2D1_POINT_2F p2 = map(cos2 + t * sin2, sin2 - t * cos2);
        D2D1_POINT_2F p3 = map(cos2, sin2);
        sink->AddBezier(D2D1::BezierSegment(p1, p2, p3));
        theta += delta;
    }
}

ID2D1PathGeometry* build_geometry(ID2D1Factory* factory, const char* data) {
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    sink->SetFillMode(D2D1_FILL_MODE_WINDING);
    SvgCursor c{data, 0, std::strlen(data)};
    float cx = 0, cy = 0, sx = 0, sy = 0;
    float last_cp_x = 0, last_cp_y = 0;
    char last_cmd = 0;
    bool open = false;
    auto ensure = [&](D2D1_POINT_2F p, bool closed_start) {
        if (!open) {
            sink->BeginFigure(p, closed_start ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
            open = true;
        }
    };
    char cmd = 0;
    while (!c.end()) {
        char next = 0;
        if (c.command(next)) cmd = next;
        else if (cmd == 0) break;
        bool rel = cmd >= 'a' && cmd <= 'z';
        char up = (char)(cmd >= 'a' && cmd <= 'z' ? cmd - 'a' + 'A' : cmd);
        auto read = [&](float& v) { return c.number(v); };
        auto pt = [&](float x, float y) -> D2D1_POINT_2F {
            if (rel) return D2D1::Point2F(cx + x, cy + y);
            return D2D1::Point2F(x, y);
        };
        if (up == 'M') {
            float x = 0, y = 0;
            if (!read(x) || !read(y)) break;
            D2D1_POINT_2F p = pt(x, y);
            if (open) {
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                open = false;
            }
            cx = p.x; cy = p.y; sx = cx; sy = cy;
            ensure(p, true);
            cmd = rel ? 'l' : 'L';
        } else if (up == 'L') {
            float x = 0, y = 0;
            if (!read(x) || !read(y)) break;
            D2D1_POINT_2F p = pt(x, y);
            ensure(p, true);
            sink->AddLine(p);
            cx = p.x; cy = p.y;
        } else if (up == 'H') {
            float x = 0;
            if (!read(x)) break;
            float nx = rel ? cx + x : x;
            D2D1_POINT_2F p = D2D1::Point2F(nx, cy);
            ensure(p, true);
            sink->AddLine(p);
            cx = nx;
        } else if (up == 'V') {
            float y = 0;
            if (!read(y)) break;
            float ny = rel ? cy + y : y;
            D2D1_POINT_2F p = D2D1::Point2F(cx, ny);
            ensure(p, true);
            sink->AddLine(p);
            cy = ny;
        } else if (up == 'C') {
            float x1, y1, x2, y2, x, y;
            if (!read(x1) || !read(y1) || !read(x2) || !read(y2) || !read(x) || !read(y)) break;
            D2D1_POINT_2F p1 = pt(x1, y1), p2 = pt(x2, y2), p3 = pt(x, y);
            ensure(D2D1::Point2F(cx, cy), true);
            sink->AddBezier(D2D1::BezierSegment(p1, p2, p3));
            last_cp_x = p2.x; last_cp_y = p2.y;
            cx = p3.x; cy = p3.y;
        } else if (up == 'S') {
            float x2, y2, x, y;
            if (!read(x2) || !read(y2) || !read(x) || !read(y)) break;
            D2D1_POINT_2F p1 = (last_cmd == 'C' || last_cmd == 'S')
                                   ? D2D1::Point2F(2 * cx - last_cp_x, 2 * cy - last_cp_y)
                                   : D2D1::Point2F(cx, cy);
            D2D1_POINT_2F p2 = pt(x2, y2), p3 = pt(x, y);
            ensure(D2D1::Point2F(cx, cy), true);
            sink->AddBezier(D2D1::BezierSegment(p1, p2, p3));
            last_cp_x = p2.x; last_cp_y = p2.y;
            cx = p3.x; cy = p3.y;
        } else if (up == 'Q') {
            float qx, qy, x, y;
            if (!read(qx) || !read(qy) || !read(x) || !read(y)) break;
            D2D1_POINT_2F q = pt(qx, qy), p = pt(x, y);
            D2D1_POINT_2F p0 = D2D1::Point2F(cx, cy);
            D2D1_POINT_2F p1 = D2D1::Point2F(p0.x + 2.0f / 3.0f * (q.x - p0.x), p0.y + 2.0f / 3.0f * (q.y - p0.y));
            D2D1_POINT_2F p2 = D2D1::Point2F(p.x + 2.0f / 3.0f * (q.x - p.x), p.y + 2.0f / 3.0f * (q.y - p.y));
            ensure(p0, true);
            sink->AddBezier(D2D1::BezierSegment(p1, p2, p));
            last_cp_x = q.x; last_cp_y = q.y;
            cx = p.x; cy = p.y;
        } else if (up == 'T') {
            float x, y;
            if (!read(x) || !read(y)) break;
            D2D1_POINT_2F p = pt(x, y);
            D2D1_POINT_2F q = (last_cmd == 'Q' || last_cmd == 'T')
                                   ? D2D1::Point2F(2 * cx - last_cp_x, 2 * cy - last_cp_y)
                                   : D2D1::Point2F(cx, cy);
            D2D1_POINT_2F p0 = D2D1::Point2F(cx, cy);
            D2D1_POINT_2F p1 = D2D1::Point2F(p0.x + 2.0f / 3.0f * (q.x - p0.x), p0.y + 2.0f / 3.0f * (q.y - p0.y));
            D2D1_POINT_2F p2 = D2D1::Point2F(p.x + 2.0f / 3.0f * (q.x - p.x), p.y + 2.0f / 3.0f * (q.y - p.y));
            ensure(p0, true);
            sink->AddBezier(D2D1::BezierSegment(p1, p2, p));
            last_cp_x = q.x; last_cp_y = q.y;
            cx = p.x; cy = p.y;
        } else if (up == 'A') {
            float rx, ry, rot, laf, sf, x, y;
            if (!read(rx) || !read(ry) || !read(rot) || !read(laf) || !read(sf) || !read(x) || !read(y)) break;
            D2D1_POINT_2F p = pt(x, y);
            ensure(D2D1::Point2F(cx, cy), true);
            arc_to_bezier(sink, cx, cy, rx, ry, rot, laf != 0, sf != 0, p.x, p.y);
            cx = p.x; cy = p.y;
        } else if (up == 'Z') {
            if (open) {
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                open = false;
            }
            cx = sx; cy = sy;
            char peek = 0;
            if (!c.command(peek)) break;
            cmd = peek;
            continue;
        } else {
            break;
        }
        last_cmd = up;
    }
    if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    sink->Release();
    return geo;
}

std::unordered_map<std::string, ID2D1PathGeometry*>& geometry_cache() {
    static std::unordered_map<std::string, ID2D1PathGeometry*> cache;
    return cache;
}

ID2D1PathGeometry* cached_geometry(ID2D1Factory* factory, const char* data) {
    auto& cache = geometry_cache();
    std::string key(data);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    ID2D1PathGeometry* geo = build_geometry(factory, data);
    cache.emplace(std::move(key), geo);
    return geo;
}

bool color_same(D2D1_COLOR_F a, D2D1_COLOR_F b) {
    return std::fabs(a.r - b.r) < 1e-4f && std::fabs(a.g - b.g) < 1e-4f &&
           std::fabs(a.b - b.b) < 1e-4f && std::fabs(a.a - b.a) < 1e-4f;
}

} // namespace

bool Ui::init(HWND hwnd) {
    hwnd_ = hwnd;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &factory_)) || !factory_) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&dwrite_)) || !dwrite_)
        return false;
    D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, 10.0f,
        D2D1_DASH_STYLE_SOLID, 0.0f);
    factory_->CreateStrokeStyle(&props, nullptr, 0, &round_stroke_);
    return true;
}

void Ui::shutdown() {
    for (auto& f : formats_) if (f.format) f.format->Release();
    formats_.clear();
    if (brush_) brush_->Release();
    if (round_stroke_) round_stroke_->Release();
    if (rt_) rt_->Release();
    if (dwrite_) dwrite_->Release();
    if (factory_) factory_->Release();
    for (auto& [k, geo] : geometry_cache()) if (geo) geo->Release();
    geometry_cache().clear();
    brush_ = nullptr;
    round_stroke_ = nullptr;
    rt_ = nullptr;
    dwrite_ = nullptr;
    factory_ = nullptr;
}

void Ui::resize(UINT pixel_width, UINT pixel_height, float dpi) {
    dpi_ = dpi > 0 ? dpi : 96.0f;
    pending_w_ = pixel_width;
    pending_h_ = pixel_height;
    width_ = pixel_width * 96.0f / dpi_;
    height_ = pixel_height * 96.0f / dpi_;
    // Creating a Direct2D HWND target while the window is still being created
    // (WM_SIZE inside CreateWindowEx) deadlocks inside DXGI, so the target is
    // only created or resized lazily on the first paint.
}

void Ui::set_theme(const Theme* theme) { theme_ = theme; }

bool Ui::begin() {
    if (!factory_ || !hwnd_) return false;
    if (!rt_) {
        // Software rasterization avoids loading the GPU driver (tens of MB of
        // mapped memory and worker threads) for this mostly-static launcher.
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            dpi_, dpi_);
        D2D1_HWND_RENDER_TARGET_PROPERTIES hprops =
            D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(pending_w_, pending_h_));
        if (FAILED(factory_->CreateHwndRenderTarget(&props, &hprops, &rt_)) || !rt_) return false;
        rt_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &brush_);
        rt_w_ = pending_w_;
        rt_h_ = pending_h_;
        rt_dpi_ = dpi_;
    } else if (rt_w_ != pending_w_ || rt_h_ != pending_h_ || std::fabs(rt_dpi_ - dpi_) > 0.01f) {
        rt_->SetDpi(dpi_, dpi_);
        rt_->Resize(D2D1::SizeU(pending_w_, pending_h_));
        rt_w_ = pending_w_;
        rt_h_ = pending_h_;
        rt_dpi_ = dpi_;
    }
    rt_->BeginDraw();
    if (theme_) rt_->Clear(theme_->bg);
    return true;
}

void Ui::end() {
    if (!rt_) return;
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        if (brush_) { brush_->Release(); brush_ = nullptr; }
        rt_->Release();
        rt_ = nullptr;
    }
}

void Ui::push_clip(const Rect& r) {
    if (!rt_) return;
    rt_->PushAxisAlignedClip(D2D1::RectF(r.l, r.t, r.r, r.b), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    clip_depth_++;
}

void Ui::pop_clip() {
    if (!rt_ || clip_depth_ <= 0) return;
    rt_->PopAxisAlignedClip();
    clip_depth_--;
}

void Ui::fill_rect(const Rect& r, D2D1_COLOR_F c, float radius) {
    if (!rt_ || !brush_ || r.r <= r.l || r.b <= r.t) return;
    brush_->SetColor(c);
    float rad = std::min(radius, std::min(r.w(), r.h()) / 2.0f);
    if (rad > 0.01f) {
        rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.l, r.t, r.r, r.b), rad, rad), brush_);
    } else {
        rt_->FillRectangle(D2D1::RectF(r.l, r.t, r.r, r.b), brush_);
    }
}

void Ui::stroke_rect(const Rect& r, D2D1_COLOR_F c, float width, float radius) {
    if (!rt_ || !brush_ || r.r <= r.l || r.b <= r.t) return;
    brush_->SetColor(c);
    float rad = std::min(radius, std::min(r.w(), r.h()) / 2.0f);
    if (rad > 0.01f) {
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.l, r.t, r.r, r.b), rad, rad), brush_, width);
    } else {
        rt_->DrawRectangle(D2D1::RectF(r.l, r.t, r.r, r.b), brush_, width);
    }
}

void Ui::fill_circle(float cx, float cy, float r, D2D1_COLOR_F c) {
    if (!rt_ || !brush_) return;
    brush_->SetColor(c);
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), brush_);
}

void Ui::fill_ellipse(float cx, float cy, float rx, float ry, D2D1_COLOR_F c) {
    if (!rt_ || !brush_) return;
    brush_->SetColor(c);
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), brush_);
}

void Ui::draw_line(float x1, float y1, float x2, float y2, D2D1_COLOR_F c, float width) {
    if (!rt_ || !brush_) return;
    brush_->SetColor(c);
    rt_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush_, width, round_stroke_);
}

void Ui::fill_rect_vgrad(const Rect& r, D2D1_COLOR_F top, D2D1_COLOR_F bottom, float radius) {
    // Two blended bands approximate the gradient without a gradient brush object.
    fill_rect(r, mix_color(top, bottom, 0.5), radius);
}

void Ui::fill_rect_hgradient(const Rect& r, D2D1_COLOR_F left, D2D1_COLOR_F right, float radius) {
    if (!rt_ || r.r <= r.l || r.b <= r.t) return;
    D2D1_GRADIENT_STOP stops[2] = {{0.0f, left}, {1.0f, right}};
    ID2D1GradientStopCollection* collection = nullptr;
    if (FAILED(rt_->CreateGradientStopCollection(stops, 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &collection)) ||
        !collection)
        return;
    ID2D1LinearGradientBrush* brush = nullptr;
    D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(r.l, r.t), D2D1::Point2F(r.r, r.t));
    HRESULT hr = rt_->CreateLinearGradientBrush(props, D2D1::BrushProperties(), collection, &brush);
    collection->Release();
    if (FAILED(hr) || !brush) return;
    float rad = std::min(radius, std::min(r.w(), r.h()) / 2.0f);
    if (rad > 0.01f) {
        rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.l, r.t, r.r, r.b), rad, rad), brush);
    } else {
        rt_->FillRectangle(D2D1::RectF(r.l, r.t, r.r, r.b), brush);
    }
    brush->Release();
}

IDWriteTextFormat* Ui::get_format(float size, FontWeight weight, bool mono, bool ellipsis) {
    int w = (int)weight;
    for (auto& f : formats_) {
        if (std::fabs(f.size - size) < 0.01f && f.weight == w && f.mono == mono && f.ellipsis == ellipsis) return f.format;
    }
    IDWriteTextFormat* format = nullptr;
    const wchar_t* family = mono ? L"Cascadia Code" : L"Segoe UI Variable Text";
    if (FAILED(dwrite_->CreateTextFormat(family, nullptr, (DWRITE_FONT_WEIGHT)w, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", &format)) || !format) {
        dwrite_->CreateTextFormat(mono ? L"Consolas" : L"Segoe UI", nullptr, (DWRITE_FONT_WEIGHT)w,
                                  DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", &format);
        if (!format) return nullptr;
    }
    if (ellipsis) {
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        IDWriteInlineObject* sign = nullptr;
        dwrite_->CreateEllipsisTrimmingSign(format, &sign);
        format->SetTrimming(&trimming, sign);
        if (sign) sign->Release();
    } else {
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    formats_.push_back({size, w, mono, ellipsis, format});
    return format;
}

float Ui::measure_text(const std::wstring& text, float size, FontWeight weight) {
    if (!dwrite_ || text.empty()) return 0;
    IDWriteTextFormat* format = get_format(size, weight, false, false);
    if (!format) return 0;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dwrite_->CreateTextLayout(text.c_str(), (UINT32)text.size(), format, 100000.0f, 100000.0f, &layout)) || !layout)
        return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    layout->Release();
    return metrics.width;
}

Rect Ui::draw_text(const Rect& r, const std::wstring& text, float size, D2D1_COLOR_F c, FontWeight weight,
                   TextAlign align, bool ellipsis, bool vcenter, bool mono) {
    if (!rt_ || !brush_ || text.empty() || r.w() <= 0) return r;
    IDWriteTextFormat* format = get_format(size, weight, mono, ellipsis);
    if (!format) return r;
    IDWriteTextLayout* layout = nullptr;
    float max_w = std::max(r.w(), 1.0f);
    if (FAILED(dwrite_->CreateTextLayout(text.c_str(), (UINT32)text.size(), format, max_w, 10000.0f, &layout)) || !layout)
        return r;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    float x = r.l;
    if (align == TextAlign::Center) x = r.l + (r.w() - metrics.width) / 2.0f;
    else if (align == TextAlign::Right) x = r.r - metrics.width;
    float y = vcenter ? r.t + (r.h() - metrics.height) / 2.0f : r.t;
    brush_->SetColor(c);
    rt_->DrawTextLayout(D2D1::Point2F(x, y), layout, brush_, D2D1_DRAW_TEXT_OPTIONS_NONE);
    layout->Release();
    return Rect{r.l, r.t, std::min(r.r, r.l + metrics.width), r.b};
}

void Ui::draw_highlight_text(const Rect& r, const std::wstring& text, const std::vector<int>& hits, float size,
                             D2D1_COLOR_F normal, D2D1_COLOR_F highlight, FontWeight weight, bool mono,
                             bool ellipsis, TextAlign align) {
    if (!rt_ || !brush_ || text.empty() || r.w() <= 0) return;
    if (hits.empty()) {
        draw_text(r, text, size, normal, weight, align, ellipsis, true, mono);
        return;
    }
    std::vector<char> marked(text.size(), 0);
    for (int index : hits) if (index >= 0 && index < (int)text.size()) marked[index] = 1;
    float total = measure_text(text, size, weight);
    if (total > r.w()) {
        draw_text(r, text, size, normal, weight, align, ellipsis, true, mono);
        return;
    }
    float x = align == TextAlign::Center ? r.l + (r.w() - total) / 2 : (align == TextAlign::Right ? r.r - total : r.l);
    float y = r.t + (r.h() - size * 1.34f) / 2.0f;
    size_t i = 0;
    while (i < text.size()) {
        bool hit = marked[i] != 0;
        size_t j = i + 1;
        while (j < text.size() && (marked[j] != 0) == hit) j++;
        std::wstring run = text.substr(i, j - i);
        float w = measure_text(run, size, weight);
        IDWriteTextFormat* format = get_format(size, weight, mono, false);
        if (format) {
            IDWriteTextLayout* layout = nullptr;
            if (SUCCEEDED(dwrite_->CreateTextLayout(run.c_str(), (UINT32)run.size(), format, w + 40, 10000.0f, &layout)) && layout) {
                brush_->SetColor(hit ? highlight : normal);
                rt_->DrawTextLayout(D2D1::Point2F(x, y), layout, brush_, D2D1_DRAW_TEXT_OPTIONS_NONE);
                layout->Release();
            }
        }
        x += w;
        i = j;
    }
}

void Ui::draw_icon(const char* name, const Rect& r, D2D1_COLOR_F c, float opacity, bool filled) {
    if (!rt_ || !brush_ || !factory_) return;
    const IconEntry* entry = nullptr;
    for (const IconEntry& e : kIcons) {
        if (std::strcmp(e.name, name) == 0) { entry = &e; break; }
    }
    if (!entry) return;
    float size = std::min(r.w(), r.h());
    float sx = size / 24.0f;
    D2D1_MATRIX_3X2_F old;
    rt_->GetTransform(&old);
    rt_->SetTransform(D2D1::Matrix3x2F::Scale(sx, sx) * D2D1::Matrix3x2F::Translation(r.l + (r.w() - size) / 2.0f, r.t + (r.h() - size) / 2.0f) * old);
    c.a *= opacity;
    brush_->SetColor(c);
    for (int i = 0; i < entry->count; i++) {
        ID2D1PathGeometry* geo = cached_geometry(factory_, entry->paths[i]);
        if (!geo) continue;
        if (filled) rt_->FillGeometry(geo, brush_);
        else rt_->DrawGeometry(geo, brush_, 1.8f, round_stroke_);
    }
    rt_->SetTransform(old);
}

void Ui::draw_path_geometry(const std::string& path_data, float viewbox, const Rect& box, D2D1_COLOR_F fill,
                            D2D1_COLOR_F stroke, float stroke_width) {
    if (!rt_ || !brush_ || !factory_ || path_data.empty()) return;
    ID2D1PathGeometry* geo = cached_geometry(factory_, path_data.c_str());
    if (!geo) return;
    float scale = std::min(box.w(), box.h()) / viewbox;
    D2D1_MATRIX_3X2_F old;
    rt_->GetTransform(&old);
    rt_->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(
                          box.l + (box.w() - viewbox * scale) / 2.0f, box.t + (box.h() - viewbox * scale) / 2.0f) * old);
    if (fill.a > 0.0f) {
        brush_->SetColor(fill);
        rt_->FillGeometry(geo, brush_);
    }
    if (stroke.a > 0.0f && stroke_width > 0.0f) {
        brush_->SetColor(stroke);
        rt_->DrawGeometry(geo, brush_, stroke_width, round_stroke_);
    }
    rt_->SetTransform(old);
}

static void create_target(Ui& ui, HWND hwnd, UINT pw, UINT ph, float dpi, ID2D1Factory* factory,
                          ID2D1HwndRenderTarget** out_rt, ID2D1SolidColorBrush** out_brush) {
    (void)ui; (void)hwnd; (void)pw; (void)ph; (void)dpi; (void)factory; (void)out_rt; (void)out_brush;
}
