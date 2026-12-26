// Window, message loop, tray icon and input plumbing for the native Lumen.
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <chrono>
#include <string>

#include "app.h"
#include "util.h"

namespace {
App* g_app = nullptr;
constexpr int kHotkeyId = 1;
constexpr UINT_PTR kTimerPoll = 1;
constexpr UINT_PTR kTimerToast = 2;
constexpr UINT_PTR kTimerTabsRetry = 3;
constexpr wchar_t kClassName[] = L"LumenNativeWindow";
constexpr UINT kTrayMsg = WM_APP + 10;
constexpr UINT kTrayIconId = 1;
enum TrayCommand : UINT { kTrayShow = 4301, kTrayAutostart, kTrayOpenFolder, kTrayExit };

void toggle_window(HWND hwnd);

NOTIFYICONDATAW tray_data(HWND hwnd) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = kTrayIconId;
    return nid;
}

void tray_add(HWND hwnd) {
    NOTIFYICONDATAW nid = tray_data(hwnd);
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kTrayMsg;
    HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    if (!icon) icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    nid.hIcon = icon;
    lstrcpynW(nid.szTip, L"Lumen · 流明启动器 — Ctrl+Alt+Space 唤起", ARRAYSIZE(nid.szTip));
    Shell_NotifyIconW(NIM_ADD, &nid);
}

void tray_remove(HWND hwnd) {
    NOTIFYICONDATAW nid = tray_data(hwnd);
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void tray_menu(HWND hwnd, App* app) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, kTrayShow, L"显示 Lumen");
    AppendMenuW(menu, MF_STRING | (app && app->autostart_state() ? MF_CHECKED : 0), kTrayAutostart,
                L"开机自动启动");
    AppendMenuW(menu, MF_STRING, kTrayOpenFolder, L"打开书签目录");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayExit, L"退出");
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    UINT cmd = (UINT)TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    if (cmd == kTrayShow) {
        toggle_window(hwnd);
    } else if (cmd == kTrayAutostart) {
        if (app) app->toggle_autostart();
    } else if (cmd == kTrayOpenFolder) {
        if (app) {
            ShowWindow(hwnd, SW_SHOW);
            app->open_bookmarks_folder();
        }
    } else if (cmd == kTrayExit) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
}

float dpi_scale(HWND hwnd) { return (float)GetDpiForWindow(hwnd) / 96.0f; }

RECT window_rect(HWND hwnd) {
    RECT r{};
    GetWindowRect(hwnd, &r);
    return r;
}

void toggle_window(HWND hwnd) {
    if (IsWindowVisible(hwnd) && GetForegroundWindow() == hwnd) {
        ShowWindow(hwnd, SW_HIDE);
        // Release resident pages while the launcher is parked in the background.
        SetProcessWorkingSetSizeEx(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1, 0);
        return;
    }
    ShowWindow(hwnd, SW_SHOW);
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    if (g_app) g_app->on_hotkey_summon();
}

LRESULT hit_test(HWND hwnd, LPARAM lparam) {
    POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    if (IsZoomed(hwnd)) return HTCLIENT;
    RECT wr = window_rect(hwnd);
    UINT dpi = GetDpiForWindow(hwnd);
    int border = (int)(8.0f * dpi / 96.0f);
    bool left = pt.x < wr.left + border;
    bool right = pt.x >= wr.right - border;
    bool top = pt.y < wr.top + border;
    bool bottom = pt.y >= wr.bottom - border;
    if (top && left) return HTTOPLEFT;
    if (top && right) return HTTOPRIGHT;
    if (bottom && left) return HTBOTTOMLEFT;
    if (bottom && right) return HTBOTTOMRIGHT;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    if (top) return HTTOP;
    if (bottom) return HTBOTTOM;
    return HTCLIENT;
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    App* app = g_app;
    switch (msg) {
        case WM_NCCREATE:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)app);
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        case WM_NCCALCSIZE: {
            if (wparam) {
                if (IsZoomed(hwnd)) {
                    auto* params = (NCCALCSIZE_PARAMS*)lparam;
                    UINT dpi = GetDpiForWindow(hwnd);
                    int border = (int)((GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER)) * dpi / 96.0f);
                    params->rgrc[0].left += border;
                    params->rgrc[0].right -= border;
                    params->rgrc[0].top += border;
                    params->rgrc[0].bottom -= border;
                }
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }
        case WM_NCHITTEST:
            return hit_test(hwnd, lparam);
        case WM_GETMINMAXINFO: {
            auto* info = (MINMAXINFO*)lparam;
            UINT dpi = GetDpiForWindow(hwnd);
            info->ptMinTrackSize.x = MulDiv(780, dpi, 96);
            info->ptMinTrackSize.y = MulDiv(520, dpi, 96);
            return 0;
        }
        case WM_SIZE: {
            if (app) app->on_size(LOWORD(lparam), HIWORD(lparam), (float)GetDpiForWindow(hwnd));
            return 0;
        }
        case WM_DPICHANGED: {
            auto* suggested = (RECT*)lparam;
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            if (app) app->on_dpi_changed((float)HIWORD(wparam));
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            if (app) app->paint();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEMOVE: {
            if (!app) return 0;
            TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            float s = 96.0f / (float)GetDpiForWindow(hwnd);
            app->on_mouse_move(GET_X_LPARAM(lparam) * s, GET_Y_LPARAM(lparam) * s);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (app) app->on_leave();
            return 0;
        case WM_LBUTTONDOWN: {
            if (!app) return 0;
            float s = 96.0f / (float)GetDpiForWindow(hwnd);
            app->on_click(GET_X_LPARAM(lparam) * s, GET_Y_LPARAM(lparam) * s, false);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            if (!app) return 0;
            float s = 96.0f / (float)GetDpiForWindow(hwnd);
            app->on_click(GET_X_LPARAM(lparam) * s, GET_Y_LPARAM(lparam) * s, true);
            return 0;
        }
        case WM_LBUTTONUP:
            if (app) app->on_mouse_up();
            return 0;
        case WM_MOUSEWHEEL:
            if (app) app->on_wheel(GET_WHEEL_DELTA_WPARAM(wparam));
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (!app) return 0;
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            app->on_key((int)wparam, ctrl, shift, alt);
            return 0;
        }
        case WM_HOTKEY:
            if ((int)wparam == kHotkeyId) toggle_window(hwnd);
            return 0;
        case kTrayMsg: {
            UINT ev = LOWORD(lparam);
            if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK) {
                toggle_window(hwnd);
            } else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
                tray_menu(hwnd, app);
            }
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(wparam) != WA_INACTIVE && app) app->on_activate();
            return 0;
        case WM_SETTINGCHANGE:
            if (app && lparam && wcscmp((const wchar_t*)lparam, L"ImmersiveColorSet") == 0) app->on_settings_changed();
            return 0;
        case WM_TIMER:
            if (app) app->on_timer(wparam);
            return 0;
        case WM_COMMAND: {
            if (!app) return 0;
            WORD code = HIWORD(wparam);
            HWND edit = (HWND)lparam;
            if (code == EN_CHANGE) app->on_edit_change(edit);
            else if (code == EN_SETFOCUS) app->on_edit_focus(edit);
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            if (!app) return DefWindowProcW(hwnd, msg, wparam, lparam);
            HDC hdc = (HDC)wparam;
            SetTextColor(hdc, app->edit_text_color());
            SetBkColor(hdc, app->edit_bg_color());
            return (LRESULT)app->edit_brush();
        }
        case WM_APP_TABS_READY: {
            auto* msg_data = (TabsMsg*)lparam;
            if (app && msg_data) app->on_tabs_ready(&msg_data->result, msg_data->edge_up);
            delete msg_data;
            return 0;
        }
        case WM_APP_PROJECTS_READY: {
            auto* msg_data = (ProjectsMsg*)lparam;
            if (app && msg_data) app->on_projects_ready(&msg_data->vscode, &msg_data->winc);
            delete msg_data;
            return 0;
        }
        case WM_APP_DIRTY_READY: {
            auto* msg_data = (DirtyMsg*)lparam;
            if (app && msg_data) app->on_dirty_ready(&msg_data->vscode, &msg_data->winc);
            delete msg_data;
            return 0;
        }
        case WM_APP_TABS_SAVED: {
            auto* msg_data = (SaveMsg*)lparam;
            if (app) app->on_tabs_saved(msg_data);
            else delete msg_data;
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            tray_remove(hwnd);
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_cmd) {
    // Single instance guard: focus the running copy instead.
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Lumen.Native.SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(kClassName, nullptr)) {
            ShowWindow(other, SW_SHOW);
            SetForegroundWindow(other);
        }
        return 0;
    }
    SetEnvironmentVariableW(L"GIT_OPTIONAL_LOCKS", L"0");

    App app;
    g_app = &app;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    DWORD style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
    DWORD ex_style = WS_EX_APPWINDOW;
    UINT dpi = GetDpiForSystem();
    int w = MulDiv(1060, dpi, 96), h = MulDiv(720, dpi, 96);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    HWND hwnd = CreateWindowExW(ex_style, kClassName, L"Lumen · 流明启动器", style, (sw - w) / 2, (sh - h) / 2, w, h,
                                nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;

    // Rounded corners + subtle border for the frameless window.
    DWORD corner = 2 /* DWMWCP_ROUND */;
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof corner);

    app.attach(hwnd);
    app.on_size(w, h, (float)GetDpiForWindow(hwnd));
    ShowWindow(hwnd, show_cmd ? show_cmd : SW_SHOW);
    UpdateWindow(hwnd);
    tray_add(hwnd);
    RegisterHotKey(hwnd, kHotkeyId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_SPACE);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    UnregisterHotKey(hwnd, kHotkeyId);
    app.shutdown();
    if (mutex) CloseHandle(mutex);
    return (int)msg.wParam;
}
