#include "quicksettings.hpp"

#include "taskbar.hpp"
#include "ui.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

using ui::px;

namespace quicksettings {

static HWND g_quick = nullptr;
static bool g_shown = false;

// Wi-Fi
static bool g_wifi_on = false;
static int g_wifi_signal = -1;
static std::wstring g_wifi_ssid;
static bool g_wifi_perm = false;

// Bluetooth
static bool g_bt_on = false;
static int g_bt_devices = 0;

// Battery
static bool g_battery_present = false;
static int g_battery_percent = 0;
static bool g_battery_charging = false;

static std::vector<std::wstring> split(const std::wstring &s, wchar_t delim) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == delim) { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}

void refresh() {
    std::wstring result;
    if (ui::query_android(L"wifi_status", L"", result)) {
        auto parts = split(result, L'\t');
        if (parts.size() >= 1) g_wifi_on = parts[0] == L"1";
        if (parts.size() >= 2) {
            wchar_t *end = nullptr;
            long v = std::wcstol(parts[1].c_str(), &end, 10);
            g_wifi_signal = (end != parts[1].c_str() && *end == L'\0') ? static_cast<int>(v) : -1;
        }
        if (parts.size() >= 3) g_wifi_ssid = parts[2];
        if (parts.size() >= 4) g_wifi_perm = parts[3] == L"1";
        if (!g_wifi_on) { g_wifi_signal = -1; g_wifi_ssid.clear(); }
    }
    if (ui::query_android(L"bt_status", L"", result)) {
        auto parts = split(result, L'\t');
        if (parts.size() >= 1) g_bt_on = parts[0] == L"1";
        if (parts.size() >= 2) {
            // perm field; ignore for device count
        }
        if (parts.size() >= 3) {
            wchar_t *end = nullptr;
            long v = std::wcstol(parts[2].c_str(), &end, 10);
            g_bt_devices = (end != parts[2].c_str() && *end == L'\0') ? static_cast<int>(v) : 0;
        } else {
            g_bt_devices = 0;
        }
        if (!g_bt_on) g_bt_devices = 0;
    }
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        g_battery_present = (sps.BatteryFlag & 128) == 0;
        if (sps.BatteryLifePercent != 255) g_battery_percent = sps.BatteryLifePercent;
        else g_battery_percent = 0;
        g_battery_charging = g_battery_present && (sps.BatteryFlag & 8) != 0;
        if (sps.ACLineStatus == 1 && g_battery_present) g_battery_charging = true;
    }
}

bool wifi_on() { return g_wifi_on; }
int wifi_signal() { return g_wifi_signal; }
std::wstring wifi_ssid() { return g_wifi_ssid; }
bool bt_on() { return g_bt_on; }
int bt_devices() { return g_bt_devices; }
bool battery_present() { return g_battery_present; }
int battery_percent() { return g_battery_percent; }
bool battery_charging() { return g_battery_charging; }

wchar_t wifi_glyph() { return g_wifi_on ? 0xE701 : 0xE700; }
wchar_t bt_glyph() { return 0xE702; }
wchar_t battery_glyph() { return 0xEBA0; }

static void hide() {
    if (!g_shown) return;
    g_shown = false;
    if (g_quick) ShowWindow(g_quick, SW_HIDE);
}

static void draw_quick() {
    if (!g_quick) return;
    int w = px(300), h = px(8 + 4 * 48 + 8);
    Canvas c(w, h);
    c.fill({0, 0, w, h}, ui::kPanel);

    struct Row { const wchar_t *label; wchar_t glyph; } rows[4] = {
        {L"Wi-Fi", wifi_glyph()},
        {L"Bluetooth", bt_glyph()},
        {L"Battery", battery_glyph()},
        {L"All settings", 0xE713},
    };
    for (int i = 0; i < 4; i++) {
        RECT r{px(8), px(8) + i * px(48), w - px(8), px(8) + (i + 1) * px(48)};
        c.symbol(rows[i].glyph, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
        c.text(rows[i].label, {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
        if (i == 0) {
            std::wstring s = g_wifi_on ? (g_wifi_ssid.empty() ? L"On" : g_wifi_ssid) : L"Off";
            c.text(s.c_str(), {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        } else if (i == 1) {
            wchar_t buf[64];
            wsprintfW(buf, g_bt_on ? L"%d devices" : L"Off", g_bt_devices);
            c.text(buf, {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        } else if (i == 2 && g_battery_present) {
            wchar_t buf[64];
            wsprintfW(buf, L"%d%%", g_battery_percent);
            c.text(buf, {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    c.panel(px(8), ui::kBorder);

    RECT qr = taskbar::quick_rect();
    int x = qr.left + (qr.right - qr.left) / 2 - w / 2;
    int y = qr.top - h - px(8);
    RECT work = ui::work_area();
    x = std::clamp<int>(x, work.left + px(8), work.right - w - px(8));
    y = std::clamp<int>(y, work.top + px(8), work.bottom - h - px(8));
    c.show(g_quick, x, y);
}

static LRESULT CALLBACK quick_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_shown) hide();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) hide();
            return 0;
        case WM_LBUTTONUP: {
            POINT p = Canvas::pointer(w, lp);
            int row = (p.y - px(8)) / px(48);
            if (row == 0) ui::to_android(L"wifi", L"toggle");
            else if (row == 1) ui::to_android(L"bt", L"toggle");
            else if (row == 2) ui::to_android(L"menu", L"");
            else if (row == 3) ui::to_android(L"menu", L"");
            refresh();
            draw_quick();
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            EndPaint(w, &ps);
            draw_quick();
            return 0;
        }
        case WM_CLOSE:
            hide();
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

void init() {
    g_quick = ui::popup(L"PntQuickSettings", quick_proc);
}

void toggle() {
    if (g_shown) {
        hide();
    } else {
        refresh();
        draw_quick();
        g_shown = true;
        if (g_quick) {
            ShowWindow(g_quick, SW_SHOW);
            SetForegroundWindow(g_quick);
        }
    }
}

bool shown() { return g_shown; }

} // namespace quicksettings
