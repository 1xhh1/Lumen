# Lumen · 书签 / 标签页 / VS Code / 便签 一处启动

**Lumen**（流明，光的单位）。Rust（Tauri 2 核心）+ Vue 3 写的启动器：一个窗口里搜书签、翻浏览器所有打开的标签页、跳到最近的 VS Code 工作区与远程会话、随手存便签。

English documentation: [README.md](README.md)

图标是白色几何 "L" + 深靛蓝渐变底 + 右上角光晕，16px 下仍是清晰的字母标。

书签多到在树形菜单里翻不动、标签页开了几十个、VS Code 项目散落在各处时，这个窗口就是入口。

## 功能

- **树形目录**：按 Edge 的真实文件夹层级展示，可逐级展开/折叠（默认只展开第一层，不会一次倒出全部），`Ctrl+E` 或按钮一键展开/折叠全部
- **快速便签**：侧栏「便签」区集中管理随手记录；置顶分组在前，按编辑时间排序；行内复制 / 置顶 / 编辑 / 删除（删除有确认）；在搜索框输入文字后按 `Ctrl+S` 即存为新便签；支持模糊搜索与高亮
- **配色与外观**：两套配色（芒果 / 暖灰）× 三种外观（浅色 / 深色 / 跟随系统），`data-color-theme` + `data-theme` 双轴模型，选择会持久化
- **列出所有打开的标签页**：用 `EnumWindows` 枚举每个 Chromium 窗口（Edge / Chrome / Brave / Vivaldi…），一个进程开多个窗口也不会漏；含"当前"标记，活动标签页的地址从地址栏直读，后台标签页用历史库按标题回填
- **VS Code 项目**：列出最近打开的工作区、文件夹与远程（SSH）会话，按最近使用排序，显示相对时间与"目录不存在"预警，回车即在 VS Code 新窗口打开
  - 每个项目显示 **git 分支**（直接读 `.git/HEAD`，不启动 git 进程，102 个项目约 0.3 秒）与 **未提交文件数**（`git status`，列表出来后再异步补上，不卡界面）
  - 行尾动作按钮：**在终端打开**（已 cd 到项目目录）/ 在资源管理器打开 / 复制路径
- **重复链接**：把同一 URL 被收藏在多个文件夹里的条目单独列出来，一眼看出冗余
- **导出书签**：一键导出 Netscape 格式 HTML 到「下载」目录，可导入 Edge/Chrome/Firefox
- **只读解析** Edge 的 `Bookmarks` JSON，不修改、不接管浏览器数据
- **多配置文件**：自动扫描 `User Data/Default` 与 `User Data/Profile *`，显示真实配置文件名称
- **自动去重**：`synced` / `workspaces_v2` 里与 `other` 重复的条目合并为一条，并标注 `×N`
- **模糊搜索**：子序列匹配 + 连续命中/词首加权，空格分词，标题与文件夹路径都可命中并高亮（搜索时自动切成扁平结果）
- **一键打开**：`Edge 原配置`（回到书签所属配置文件）或 `默认浏览器`；`Shift+Enter` 临时改用默认浏览器
- **收藏 / 最近打开**：本地持久化，常用书签置顶
- **自动跟随变化**：空闲时每 20 秒检测一次书签文件 mtime，窗口失焦/隐藏时完全停止轮询；Edge 里新增书签后无需重启
- **损坏回退**：书签文件半写入时自动改读 `Bookmarks.bak`；便签文件损坏时按空列表处理并明确提示，不会崩溃

## 写入 Edge 书签的安全性

「收藏到 Edge」会：

1. 把现有 `Bookmarks` 复制到 `%APPDATA%\Lumen\backups\Bookmarks-<毫秒时间戳>.json`
2. 以「临时文件 + 原子替换」的方式写回，不破坏原文件
3. 写入后 0.9 秒回读文件确认条目仍在，并把结果回报到界面

已用真实 Edge 在**一次性临时配置**里验证过：注入条目后 Edge 完整加载了全部 208 个节点（0 丢失），并把注入项保留下来。`checksum` 由 Edge 自己重算，无需我们伪造。

仍有一个已知限制：**Edge 正在运行时**，它可能在下次保存书签时用内存中的树覆盖外部写入。程序会在写入后回读校验，若被覆盖会明确提示「请重启 Edge 后重试」，而不会假装成功。

## 便签存在哪里

`%APPDATA%\Lumen\notes.json`，同样使用「临时文件 + 原子替换」写入。文件损坏时自动降级为空列表并在界面提示，不会丢失其他数据。便签与书签 / VS Code 的缓存与轮询完全独立，互不影响。

## VS Code 数据来自哪里

`%APPDATA%\Code\User\workspaceStorage\<hash>\workspace.json` 每个工作区一份，
`state.vscdb` 的修改时间就是"上次打开时间"；远程会话以 `vscode-remote://` URI 记录，
打开时用 `Code.exe --new-window --folder-uri <uri>` 还原远程目标。

同时识别 `Code - Insiders`。VS Code 自带的 `history.recentlyOpenedPathsList` 经常被裁剪
（部分机器只剩 1 条），所以改用 workspaceStorage 目录扫描。

## 标签页地址是怎么拿到的

Chromium 的 UI Automation 只暴露标签页**标题**，不暴露后台标签页的 URL，而且当前的
`Sessions/Tabs_*` 文件被 Edge 独占锁定、无法读取。所以：

1. **活动标签页**：直接读地址栏（精确）
2. **后台标签页**：把 `History` 数据库复制一份（含 WAL），用「标题 → 最近一次访问 URL」匹配
3. 标题里 Edge 追加的 ` - 已丢弃 - 内存使用率 - 123 MB`、` - 睡眠` 等标注会被剥掉再匹配

所以后台标签页的地址是"按标题推断"的：如果两个标签页标题完全相同，或该页面从未进入过历史记录
（无痕窗口、刚打开还没落库），就会显示「未匹配到地址」，此时点一下该标签页让它成为活动页再刷新即可。

## 界面

侧栏按功能分成三个区：**书签**（全部 / 收藏夹栏 / 其他收藏夹 / 我的收藏 / 最近打开 / 重复链接）、**VSCode**（全部项目 / 远程会话 / 工作区文件）与 **便签**。

浅色暖调界面：芒果色板（OKLCH）、256px 侧栏、40px 导航行高、24px 图标容器（lucide 图标）、激活项左侧 3px 橙色标记、8px 圆角、13px 正文、米白底 + 纯白卡片。样式与组件为本项目独立实现。

## 内存与资源占用（实测参考）

| 配置 | 私有内存 | 说明 |
| --- | --- | --- |
| 默认 WebView2 | 241 – 252 MB | 含独立 GPU 进程 |
| + 低内存参数（当前配置） | 141 – 163 MB | 关 GPU 合成、限制 V8 堆、低端设备模式 |
| 空闲 CPU（窗口失焦常驻） | 约 0.5%（单核） | 失焦/隐藏时完全停止轮询 |

参数在 `src-tauri/tauri.conf.json` 的 `app.windows[0].additionalBrowserArgs`：

```
--disable-features=msWebOOUI,msPdfOOUI,msSmartScreenProtection
--enable-low-end-device-mode --js-flags=--max-old-space-size=64
--disable-gpu --disable-gpu-compositing
```

- 若发现滚动不够顺滑，删掉 `--disable-gpu --disable-gpu-compositing` 两个参数重新打包即可，代价是内存回到 ~240MB。
- 其余进程（6 个 `msedgewebview2` 子进程）是 WebView2 的固有开销，无法消除；想要 20–30MB 级别只有换成原生绘制 UI，但那样就拿不到这套 Web 视觉了。

## 智能输入

搜索框里粘什么都能直接用，不用想它属于哪个工具：

| 输入 | 动作 |
| --- | --- |
| `PROJ-1672` | 打开 Jira 工单（地址在「外观与配色 → 启动器」里改，默认 `http://jira.example.com/browse/`） |
| `D:\work\demo-project` | 资源管理器 / VS Code / 终端 三选一 |
| `https://…` 或 `203.0.113.200:8004/…` | 浏览器打开（裸 IP 自动补 `http`） |
| `dev` / `ssh dev` | SSH 终端，或以 VS Code 远程打开（读 `~/.ssh/config`） |
| `rust book` | 普通搜索，照常过滤列表 |

识别成功时列表首行变成**动作卡**，`Enter` 执行主动作，`Alt+1/2/3` 执行其余动作。

## 界面响应性

侧栏切换曾经偶尔卡顿，原因是几处**阻塞工作跑在 UI 线程上**（Tauri 的同步命令即主线程执行）：

| 工作 | 耗时 | 处理 |
| --- | --- | --- |
| 扫描 VS Code 工作区（~100 个目录） | 96 ms / 次 | 改 `spawn_blocking` + 15 秒结果缓存 |
| 解析书签文件 | 20 ms / 次 | 改 `spawn_blocking` |
| 空闲轮询（每 20 秒） | 完整索引 + 全列表重渲染 | 只查文件指纹（mtime+size），变了才拉全量 |
| 窗口获得焦点时重读标签页 | 起 PowerShell + 复制历史库 | 20 秒节流 |
| 写入书签（含 0.9 秒校验） | ~1 s | 改 `spawn_blocking`，界面不冻结 |

## 快捷键

| 按键 | 动作 |
| --- | --- |
| 直接输入 / `Ctrl+K` / `/` | 聚焦搜索框 |
| `↑` `↓` / `PgUp` `PgDn` | 移动选择 |
| `→` | 展开当前文件夹 / 下移 |
| `←` | 折叠当前文件夹 / 跳到所属文件夹 |
| `Enter` | 打开选中的书签（文件夹则展开/折叠） |
| `Ctrl+Alt+Space` | 全局热键：任意程序里唤起 / 再按收起 |
| `Alt+1` `2` `3` | 执行智能输入动作卡的第 1/2/3 个动作 |
| `Ctrl+D` | 收藏 / 取消收藏（Lumen 内） |
| `Ctrl+S` | 把搜索框里的文字存为便签 |
| `Ctrl+E` | 全部展开 / 全部折叠 |
| `Ctrl+R` | 重新扫描书签 |
| `Shift+Enter` | 用默认浏览器打开（忽略上方开关） |
| `Esc` | 取消编辑 / 清空搜索 → 回到全部 → 关闭窗口 |

鼠标单击行即打开；点击行右侧星标收藏；便签行右侧可复制 / 置顶 / 编辑 / 删除。

## 构建

前置：Rust stable（MSVC 工具链）、Node.js 18+、WebView2 运行时（Win10/11 自带）。

```bash
npm install
npm run tauri build     # 产出 src-tauri/target/release/lumen.exe 与 NSIS 安装包
```

开发调试：

```bash
npm run tauri dev
```

> 不要用 `cargo build --release` 直接出包：那样不会嵌入前端资源，运行时会去连 `localhost:1420` 并显示「拒绝连接」。出包一律用 `npm run tauri build`。

只跑后端解析测试（含真实 Edge 书签的活体测试）：

```bash
npm run build           # 先生成 dist/，Tauri 编译期需要
cd src-tauri && cargo test -- --include-ignored
```

导出索引为 JSON（脚本化用，不开窗口）：

```bash
./src-tauri/target/release/lumen.exe --dump-bookmarks > index.json
./src-tauri/target/release/lumen.exe --dump-notes     # 便签存档同样是 JSON
```

无头校验前端（真实 dist + 桩掉 IPC，用本机 Edge）：

```bash
node scripts/ui_check.mjs index.json
```

## 结构

```
src/                     Vue 3 前端
  lib/search.ts          模糊搜索与打分（书签与便签共用）
  lib/tree.ts            文件夹树构建 / 展开扁平化
  lib/theme.ts           双轴皮肤（配色 × 明暗）
  lib/api.ts             invoke 封装
  components/            TitleBar / Sidebar / BookmarkRow / FolderRow / VscodeRow / NotesRow / CurrentPage / ThemeMenu
src-tauri/src/
  bookmarks.rs           书签发现、解析、去重、mtime 缓存、导出 HTML
  notes.rs               快速便签存储（原子写、损坏回退、置顶排序）
  page.rs                读取 Edge 当前页面、写入书签（备份 + 校验）
  open.rs                调用 msedge.exe 或默认浏览器
  lib.rs                 Tauri 命令注册
src-tauri/scripts/
  edge_tabs.ps1          枚举 Chromium 窗口与标签页
scripts/make_icons.py    无依赖生成图标
```

## 说明

- 书签数据的读取路径可用环境变量 `LUMEN_EDGE_USER_DATA` 覆盖（便于测试或指向别的安装）。
- 便签存储目录可用环境变量 `LUMEN_NOTES_DIR` 覆盖（便于测试）。
- 打开方式 `Edge 原配置` 会以 `--profile-directory=<配置目录>` 启动 Edge；如果书签来自未启用的配置文件，Edge 会照常打开该配置。
- 应用不联网，搜索与索引全部在本机完成。

## License

Apache-2.0，见 [LICENSE](LICENSE)。
