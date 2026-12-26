# Lumen Native（C++20 / Win32 / Direct2D）

Lumen 的原生 Windows 实现：单个 `lumen.exe`，**不依赖 WebView2 / Rust / .NET**，用 Direct2D 1.0 + DirectWrite 自绘全部界面。

界面采用 [Pulse](https://github.com/jimmgreen/pulse) 的 Fluent 视觉语言（令牌取自其 `src/ui/FluentTokens.h`）：

- 标题条（`#1A1A1A` 深 / `#F1F3EE` 浅）盖在共享 sheet（`#202020` / `#F7F8F4`）之上，侧栏 224px 直接坐在 sheet 上，无竖分隔线
- 内容区是带 1px 描边的圆角窗格卡片（`#272727` / `#FFFFFF`），卡内 40px 标题行 + 细分隔线 + 列表，滚动条细到 3px、悬停 6px
- 选中行用「左侧强调色指示条 + 向右渐隐的强调色渐变」，悬停行/按钮用 5–8% 的中性填充；黄色 Fluent 文件夹图标
- 搜索框带 `Ctrl+K` 键帽；工具栏是实心强调色主按钮 + 带图标幽灵按钮 + 右侧摘要；底部 24px 状态栏左侧信息、右侧快捷键提示
- 侧栏底部为卡片式「Edge · N 个配置文件 / 打开书签目录」入口；弹窗/下拉/主题面板为 `surface_flyout` 圆角浮层 + 双层柔和阴影
- 5 种强调色（蓝 `#0067C0` 默认 / 绿 / 紫 / 橙 / 玫红），深色下文字图标使用提亮后的 accent ink 保证可读性

## 构建

需要 VS2022（MSVC v143）与 CMake ≥ 3.25（Ninja 或 MSBuild 均可）：

```powershell
# 在 "x64 Native Tools Command Prompt for VS 2022" 或已加载 vcvars64 的终端里
cmake -S D:\WorkSpace\Lumen\native -B D:\WorkSpace\Lumen\native\build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build D:\WorkSpace\Lumen\native\build
```

产物：`native\build\Lumen.exe`（约 1.7 MB，静态 CRT；附带 `Lumen.pdb` 便于定位崩溃）。图标为 `assets\lumen.ico`（由 `assets\lumen-icon.svg` 生成：Fluent 蓝色渐变圆角底 + 白色圆角 L 与金色星芒），资源脚本同时写入图标、清单和版本信息。

## 安装版（Setup）

仓库自带 NSIS 脚本 `native\installer\Lumen.nsi`，产物在 `native\dist\Lumen-Setup-1.0.0.exe`（按用户安装，无需管理员权限）：

```powershell
# 需要 NSIS 3.10+ 的 makensis.exe（绿色版解压即用）
cmake --build D:\WorkSpace\Lumen\native\build
cd D:\WorkSpace\Lumen\native\installer
makensis.exe Lumen.nsi
```

- 默认安装到 `%LOCALAPPDATA%\Programs\Lumen`，自动创建开始菜单快捷方式，可选桌面快捷方式与「开机自动启动」
- 写入当前用户卸载项（设置 → 应用 中可见「Lumen 流明启动器」）、`App Paths\Lumen.exe`，自带 `Uninstall.exe`（`/S` 静默卸载；可选择保留设置；书签备份始终保留）
- 静默安装：`Lumen-Setup-1.0.0.exe /S`

## 功能（与 Tauri 版对齐）

- **书签**：全部 / 收藏夹栏 / 其他收藏夹 / 我的收藏 / 最近打开 / 重复链接，树形目录展开折叠、全部展开（`Ctrl+E`）、模糊子序列搜索与命中高亮（空格分词）
- **书签 CRUD**：新建 / 编辑 / 移动 / 删除书签，新建 / 重命名 / 删除文件夹；每次写入前把原 `Bookmarks` 备份到 `%APPDATA%\Lumen\backups\Bookmarks-<profile>-<ms>.json`，临时文件 + 原子替换写入，0.9 秒后回读校验（Edge 运行时可能覆盖外部写入，此时会明确提示）
- **Edge 打开的页面**：内置 PowerShell + UIA 脚本枚举 Chromium 窗口标签页，后台标签页用 `History`（`winsqlite3.dll` 动态加载）按标题回填 URL；可过滤、复制链接、一键「收藏到 Edge」（可选择/新建目标文件夹）
- **VS Code 项目**：读取 `workspaceStorage` 与 `state.vscdb` 修改时间，列出最近工作区 / 文件夹 / 远程会话；行尾动作：复制路径 / 打开目录 / 在终端打开
- **Winc 项目**：读取 `%LOCALAPPDATA%\winc\state.json`（便携版为 `winc.exe` 旁 `data\state.json`），合并 recent / recentFolderOpened / sessions / last 去重排序
- **git 状态**：直接读 `.git/HEAD` 得分支；未提交数由后台线程调用 `git status --porcelain` 异步补齐
- **智能输入**：Jira 单号（`PROJ-123`，前缀可配置）、`http(s)://` 链接、主机名 / IP、本地路径（资源管理器 / VS Code / 终端）、SSH 主机（读取 `~/.ssh/config`）
- **外观**：Pulse 风格主题面版：三种模式（浅色 / 深色 / 跟随系统）+ 5 种强调色（蓝 / 绿 / 紫 / 橙 / 玫红），弹窗内还有「选中后自动收起窗口」与 Jira 地址设置
- **全局热键 `Ctrl+Alt+Space`** 唤起/隐藏；单实例互斥，重复启动会激活已有窗口；无边框圆角窗口、系统按钮最大化/还原/最小化、边缘缩放、DPI 感知
- **系统托盘**：左键切换窗口显示/隐藏；右键菜单：显示 Lumen / 开机自动启动（勾选）/ 打开书签目录 / 退出
- **开机自动启动**：外观面板「启动器」区与托盘菜单均可切换，写入当前用户 `Run` 注册表项
- **快速操作**：标题栏 `?` 或 `Ctrl+/` 打开快捷键速查浮层；`Alt+1…9` 直接打开列表第 1–9 项；`Ctrl+C` 复制所选书签链接或项目路径（搜索框有选中文本时仍复制文本）
- **持久化**：`%APPDATA%\Lumen\settings.json`（强调色、模式、自动收起、Jira 地址、打开方式、收藏、最近打开、展开状态）

## 快捷键

| 键 | 作用 |
| --- | --- |
| `Ctrl+K` / `/` | 聚焦搜索框（打开的页面视图聚焦卡内过滤框） |
| `↑` `↓` / `PgUp` `PgDn` | 移动选择 / 翻页 |
| `←` `→` | 折叠 / 展开（或跳到父 / 子文件夹） |
| `Enter` | 打开所选（`Shift+Enter` 用默认浏览器；标签页行可打开；项目行打开工程） |
| `Alt+1…9` | 打开当前列表第 1–9 项（出现智能输入卡片时 `Alt+1–3` 执行卡片动作） |
| `Ctrl+C` | 复制所选书签链接 / 标签页链接 / 项目路径 |
| `Ctrl+D` | 收藏 / 取消收藏当前书签 |
| `Ctrl+N` | 新建书签 |
| `Ctrl+E` | 全部展开 / 全部折叠 |
| `Ctrl+R` | 重新扫描当前视图 |
| `Ctrl+/` | 打开 / 关闭快捷键速查浮层（标题栏 `?` 同理） |
| `Esc` | 关闭浮层 → 清空搜索 → 回到全部书签 → 隐藏窗口 |
| `Ctrl+Alt+Space` | 全局唤起 / 隐藏（自动清空搜索并聚焦搜索框） |

> 说明：`F1` 与 `Ctrl+1` 在部分机器上被截图工具（如 Snow Shot）注册为全局截图热键，因此帮助和快速打开分别改用 `Ctrl+/` 与 `Alt+1…9`，避免冲突。

## 目录结构

```
native/
  CMakeLists.txt
  assets/
    lumen-icon.svg   品牌图标矢量源（蓝色圆角底 + 白色 L + 星芒）
    lumen.ico        多尺寸图标（exe、窗口、托盘、安装程序共用）
    lumen-32.png / lumen-128.png
  installer/
    Lumen.nsi        NSIS 安装/卸载脚本（输出到 native\dist）
  src/
    main.cpp          WinMain、无边框窗口过程、热键、托盘图标与菜单、单实例
    app.h / app.cpp   App 状态机：导航、搜索、树、检测、弹窗、输入、后台工作线程
    render.cpp        全部界面绘制（titlebar / sidebar / header / rows / tabs / popup / dialog / toast）及 EDIT 子控件定位
    ui.h / ui.cpp     Direct2D + DirectWrite 封装：渲染目标、圆角矩形、水平渐变、SVG 路径图标、文本布局与命中高亮
    data.h / data.cpp 书签扫描与合并、导出 HTML、VS Code / Winc 扫描、git、打开动作、Edge 标签页与历史
    data_crud.cpp     书签/文件夹写入（备份、原子替换、回读校验）
    theme.h / theme.cpp Pulse FluentTokens 配色、强调色派生与几何令牌
    util.h / util.cpp 文件、字符串、UTF-8/16、进程、注册表、时间等工具
    json.h            轻量 JSON 解析/序列化（保序）
    icons_generated.h 由 @lucide/vue 提取的矢量图标路径
    edge_tabs_ps1.inc 内嵌的 UIA 标签页脚本
    lumen.rc.in / lumen.manifest / lumen.rc 资源与清单
```

## 内存

原生版使用 Direct2D 软件光栅化（故意不创建硬件渲染目标，避免把 100+ MB 的显卡用户态驱动映射进进程）与系统 EDIT 控件（输入法、剪贴板、撤销均由系统处理），进程为单进程、无 WebView2 子进程。本机实测（125% 缩放，1590×1080 窗口）：

| 指标 | 原生版 | Tauri/WebView2 版 |
| --- | --- | --- |
| 私有提交（Private Bytes） | 约 31–33 MB | 141–163 MB |
| 专用工作集（任务管理器「内存」） | 约 22 MB | 130 MB 以上 |
| 进程数 | 1 | 主进程 + 6 个 `msedgewebview2` 子进程 |
| 空闲 CPU | 0%（无轮询、无常驻动画） | 约 0.5% |

窗口收起（`Esc` / 自动收起 / 热键切换）时会调用 `SetProcessWorkingSetSizeEx` 释放常驻页，再次唤起在重绘时按需换入。

## 已知说明

- 后台标签页 URL 来自历史库标题匹配，与 Tauri 版一致：未进过历史库或标题重复时显示「未匹配到地址」，切到该标签页后点刷新即可。
- Edge 运行期间写入书签可能被 Edge 用内存中的书签树覆盖；写入后回读校验会如实提示结果，原文件已备份在 `%APPDATA%\Lumen\backups`。
