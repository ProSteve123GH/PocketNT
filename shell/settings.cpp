#include "settings.hpp"

#include "taskbar.hpp"
#include "texts.hpp"
#include "ui.hpp"

#include <windows.h>
#include <commctrl.h>

#include <cwchar>

namespace settings {

static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == 300) {
            const bool dark = IsDlgButtonChecked(hwnd, 102) == BST_CHECKED;
            const bool center = IsDlgButtonChecked(hwnd, 202) == BST_CHECKED;
            ui::keep_theme(dark ? L"dark" : L"light");
            taskbar::set_alignment(center);
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int show() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDPIAware();
    ui::init();

    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"PntSettings";
    RegisterClassW(&wc);

    const int w = ui::px(320), h = ui::px(260);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT frame{0, 0, w, h}, work{};
    AdjustWindowRectExForDpi(&frame, style, FALSE, 0, GetDpiForSystem());
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"PocketNT Settings", style,
                                std::max(work.left, (work.left + work.right - fw) / 2),
                                std::max(work.top, (work.top + work.bottom - fh) / 2), fw, fh, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        CoUninitialize();
        return 1;
    }

    const auto child = [&](const wchar_t *kind, const wchar_t *text, DWORD more, int x, int y, int cx, int cy, int id) {
        HWND c = CreateWindowExW(0, kind, text, WS_CHILD | WS_VISIBLE | more, x, y, cx, cy, hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), wc.hInstance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(ui::font(12)), FALSE);
        return c;
    };

    const int edge = ui::px(12);
    const int line = ui::px(24);
    int y = edge;
    child(L"STATIC", L"Theme", 0, edge, y, ui::px(80), line, 0);
    y += line;
    child(L"BUTTON", L"Light", BS_AUTORADIOBUTTON | WS_GROUP, edge, y, ui::px(120), line, 101);
    y += line;
    child(L"BUTTON", L"Dark", BS_AUTORADIOBUTTON, edge, y, ui::px(120), line, 102);
    y += line + edge;
    child(L"STATIC", L"Taskbar", 0, edge, y, ui::px(80), line, 0);
    y += line;
    child(L"BUTTON", L"Left", BS_AUTORADIOBUTTON | WS_GROUP, edge, y, ui::px(120), line, 201);
    y += line;
    child(L"BUTTON", L"Center", BS_AUTORADIOBUTTON, edge, y, ui::px(120), line, 202);
    y += line + edge;
    child(L"BUTTON", L"Apply", BS_DEFPUSHBUTTON, w - edge - ui::px(88), y, ui::px(88), ui::px(30), 300);

    // Read current theme.
    wchar_t theme[16] = L"";
    DWORD size = sizeof theme;
    RegGetValueW(HKEY_CURRENT_USER, ui::kKey, L"Theme", RRF_RT_REG_SZ, nullptr, theme, &size);
    const bool dark = !wcscmp(theme, L"dark");
    CheckRadioButton(hwnd, 101, 102, dark ? 102 : 101);

    // Read TaskbarAl.
    DWORD v = 0, vsize = sizeof v;
    const bool center = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"TaskbarAl", RRF_RT_REG_DWORD, nullptr, &v, &vsize) == ERROR_SUCCESS && vsize == sizeof v && v == 1;
    CheckRadioButton(hwnd, 201, 202, center ? 202 : 201);

    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    CoUninitialize();
    return 0;
}

}
