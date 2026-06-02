#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

static const ULONG_PTR INJECT_TAG = 0x4B4D4952;

static const UINT WM_TRAYICON = WM_APP + 1;
static const UINT ID_TRAY_TOGGLE = 1001;
static const UINT ID_TRAY_EXIT = 1002;
static const wchar_t* APP_NAME = L"KeyboardMirror";
static const wchar_t* WND_CLASS = L"KeyboardMirrorWnd";

static HHOOK g_hook = nullptr;
static HWND g_hwnd = nullptr;
static NOTIFYICONDATAW g_nid = {};
static bool g_enabled = true;

static WORD MapNumpadKey(DWORD vk, DWORD flags)
{
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
        return static_cast<WORD>('0' + (vk - VK_NUMPAD0));
    if (vk == VK_RETURN && (flags & LLKHF_EXTENDED))
        return VK_SPACE;
    return 0;
}

static void SendMainRowKey(WORD vk, bool keyUp)
{
    const WORD scan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));

    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.wScan = scan;
    input.ki.dwFlags = KEYEVENTF_SCANCODE | (keyUp ? KEYEVENTF_KEYUP : 0);
    input.ki.dwExtraInfo = INJECT_TAG;
    SendInput(1, &input, sizeof(INPUT));
}

static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam)
{
    if (nCode != HC_ACTION || !g_enabled)
        return CallNextHookEx(g_hook, nCode, wParam, lParam);

    const KBDLLHOOKSTRUCT* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);

    if (kb->dwExtraInfo == INJECT_TAG)
        return CallNextHookEx(g_hook, nCode, wParam, lParam);

    const WORD mapped = MapNumpadKey(kb->vkCode, kb->flags);
    if (mapped != 0)
    {
        const bool keyUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        SendMainRowKey(mapped, keyUp);
        return 1;
    }

    return CallNextHookEx(g_hook, nCode, wParam, lParam);
}

static void UpdateTrayTip()
{
    wsprintfW(g_nid.szTip, L"%s — %s", APP_NAME, g_enabled ? L"已启用" : L"已停用");
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void ShowTrayMenu(HWND hwnd)
{
    POINT pt;
    GetCursorPos(&pt);

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (g_enabled ? MF_CHECKED : 0), ID_TRAY_TOGGLE, L"启用映射");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"退出");

    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_TRAYICON:
        if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU)
            ShowTrayMenu(hwnd);
        else if (LOWORD(lParam) == WM_LBUTTONDBLCLK)
        {
            g_enabled = !g_enabled;
            UpdateTrayTip();
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case ID_TRAY_TOGGLE:
            g_enabled = !g_enabled;
            UpdateTrayTip();
            return 0;
        case ID_TRAY_EXIT:
            DestroyWindow(hwnd);
            return 0;
        }
        return 0;

    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static bool CreateTrayIcon(HWND hwnd, HINSTANCE hInstance)
{
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wsprintfW(g_nid.szTip, L"%s — %s", APP_NAME, L"已启用");
    return Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int)
{
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"KeyboardMirrorSingleton");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        MessageBoxW(nullptr, L"KeyboardMirror 已在运行（见任务栏右下角托盘图标）。", APP_NAME, MB_ICONINFORMATION);
        return 0;
    }

    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = WND_CLASS;
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(0, WND_CLASS, APP_NAME, 0, 0, 0, 0, 0,
                             HWND_MESSAGE, nullptr, hInstance, nullptr);
    if (!g_hwnd)
    {
        MessageBoxW(nullptr, L"窗口创建失败。", APP_NAME, MB_ICONERROR);
        return 1;
    }

    if (!CreateTrayIcon(g_hwnd, hInstance))
    {
        MessageBoxW(nullptr, L"托盘图标创建失败。", APP_NAME, MB_ICONERROR);
        return 1;
    }

    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hInstance, 0);
    if (!g_hook)
    {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        MessageBoxW(nullptr, L"键盘钩子安装失败。", APP_NAME, MB_ICONERROR);
        return 1;
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    UnhookWindowsHookEx(g_hook);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return 0;
}
