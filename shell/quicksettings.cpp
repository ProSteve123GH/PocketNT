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
static int page = 0;

// Wi-Fi
static bool g_wifi_on = false;
static int g_wifi_signal = -1;
static std::wstring g_wifi_ssid;
static bool g_wifi_perm = false;

struct WifiNetwork { std::wstring ssid; int signal; bool secure; };
static std::vector<WifiNetwork> wifi_networks;

// Bluetooth
static bool g_bt_on = false;
static int g_bt_devices = 0;

struct BtDevice { std::wstring name; std::wstring mac; bool connected; };
static std::vector<BtDevice> g_bt_list;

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

static int to_int(const std::wstring &s, int fallback = 0) {
    if (s.empty()) return fallback;
    wchar_t *end = nullptr;
    long v = std::wcstol(s.c_str(), &end, 10);
    if (end == s.c_str() || *end != L'\0') return fallback;
    return static_cast<int>(v);
}

void refresh() {
    std::wstring result;
    if (ui::query_android(L"wifi_status", L"", result)) {
        auto parts = split(result, L'\t');
        if (parts.size() >= 1) g_wifi_on = parts[0] == L"1";
        if (parts.size() >= 2) g_wifi_signal = to_int(parts[1], -1);
        if (parts.size() >= 3) g_wifi_ssid = parts[2];
        if (parts.size() >= 4) g_wifi_perm = parts[3] == L"1";
        if (!g_wifi_on) { g_wifi_signal = -1; g_wifi_ssid.clear(); }
    }
    if (ui::query_android(L"wifi_networks", L"", result)) {
        auto parts = split(result, L'\t');
        wifi_networks.clear();
        if (!parts.empty()) {
            int count = to_int(parts[0], 0);
            if (count < 0) count = 0;
            size_t idx = 1;
            for (int i = 0; i < count && idx + 2 < parts.size(); i++) {
                WifiNetwork n;
                n.ssid = parts[idx];
                n.signal = to_int(parts[idx + 1], 0);
                n.secure = parts[idx + 2] == L"1";
                wifi_networks.push_back(n);
                idx += 3;
            }
        }
    }
    if (ui::query_android(L"bt_status", L"", result)) {
        auto parts = split(result, L'\t');
        if (parts.size() >= 1) g_bt_on = parts[0] == L"1";
        int count = 0;
        if (parts.size() >= 3) count = to_int(parts[2], 0);
        if (count < 0) count = 0;
        g_bt_devices = g_bt_on ? count : 0;
        g_bt_list.clear();
        if (g_bt_on) {
            size_t idx = 3;
            for (int i = 0; i < count && idx + 2 < parts.size(); i++) {
                BtDevice d;
                d.name = parts[idx];
                d.mac = parts[idx + 1];
                d.connected = parts[idx + 2] == L"1";
                g_bt_list.push_back(d);
                idx += 3;
            }
        }
        if (!g_bt_on) { g_bt_devices = 0; g_bt_list.clear(); }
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
    page = 0;
    if (g_quick) ShowWindow(g_quick, SW_HIDE);
}

static void draw_quick() {
    if (!g_quick) return;
    int w = px(300);
    int rows_count = 4;
    if (page == 1) rows_count = 1 + 1 + 1 + static_cast<int>(wifi_networks.size()) + 1;
    else if (page == 2) rows_count = 1 + 1 + static_cast<int>(g_bt_list.size()) + 1;
    int h = px(8) + rows_count * px(48) + px(8);
    Canvas c(w, h);
    c.fill({0, 0, w, h}, ui::kPanel);

    int y0 = px(8);
    int rowH = px(48);
    auto R = [&](int i) { return RECT{px(8), y0 + i * rowH, w - px(8), y0 + (i + 1) * rowH}; };

    if (page == 0) {
        struct Row { const wchar_t *label; wchar_t glyph; } rows[4] = {
            {L"Wi-Fi", wifi_glyph()},
            {L"Bluetooth", bt_glyph()},
            {L"Battery", battery_glyph()},
            {L"All settings", 0xE713},
        };
        for (int i = 0; i < 4; i++) {
            RECT r = R(i);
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
    } else if (page == 1) {
        // title / back
        {
            RECT r = R(0);
            c.symbol(0xE72B, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"Wi-Fi", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
        }
        // on/off toggle
        {
            RECT r = R(1);
            c.symbol(wifi_glyph(), {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"Wi-Fi", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
            std::wstring s = g_wifi_on ? (g_wifi_ssid.empty() ? L"On" : g_wifi_ssid) : L"Off";
            c.text(s.c_str(), {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        // scan
        {
            RECT r = R(2);
            c.symbol(0xE72C, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"Scan", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
        }
        // networks
        for (size_t i = 0; i < wifi_networks.size(); i++) {
            RECT r = R(3 + static_cast<int>(i));
            const WifiNetwork &net = wifi_networks[i];
            bool connected = g_wifi_on && !g_wifi_ssid.empty() && net.ssid == g_wifi_ssid;
            c.text(net.ssid.empty() ? L"<hidden>" : net.ssid.c_str(),
                   {r.left + px(36), r.top, r.right - px(80), r.bottom}, ui::kText, ui::font(13), DT_VCENTER | DT_SINGLELINE);
            wchar_t buf[32];
            wsprintfW(buf, L"%d", net.signal);
            c.text(buf, {r.right - px(72), r.top, r.right - px(44), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            if (connected) c.symbol(0xE73E, {r.right - px(36), r.top, r.right - px(4), r.bottom}, ui::kAccent, 14);
        }
        // all settings
        {
            int last = 3 + static_cast<int>(wifi_networks.size());
            RECT r = R(last);
            c.symbol(0xE713, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"All settings", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
        }
    } else if (page == 2) {
        // title / back
        {
            RECT r = R(0);
            c.symbol(0xE72B, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"Bluetooth", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
        }
        // on/off toggle
        {
            RECT r = R(1);
            c.symbol(bt_glyph(), {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"Bluetooth", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
            wchar_t buf[64];
            wsprintfW(buf, g_bt_on ? L"%d devices" : L"Off", g_bt_devices);
            c.text(buf, {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        // devices
        for (size_t i = 0; i < g_bt_list.size(); i++) {
            RECT r = R(2 + static_cast<int>(i));
            const BtDevice &d = g_bt_list[i];
            c.text(d.name.empty() ? L"Unknown" : d.name.c_str(),
                   {r.left + px(36), r.top, r.right - px(44), r.bottom}, ui::kText, ui::font(13), DT_VCENTER | DT_SINGLELINE);
            if (d.connected) c.symbol(0xE73E, {r.right - px(36), r.top, r.right - px(4), r.bottom}, ui::kAccent, 14);
        }
        // all settings
        {
            int last = 2 + static_cast<int>(g_bt_list.size());
            RECT r = R(last);
            c.symbol(0xE713, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"All settings", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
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
            int rowH = px(48);
            int top = px(8);
            int row = (p.y - top) / rowH;
            if (page == 0) {
                if (row == 0) { page = 1; refresh(); draw_quick(); return 0; }
                else if (row == 1) { page = 2; refresh(); draw_quick(); }
                else if (row == 3) ui::to_android(L"menu", L"");
                // row == 2: no-op
            } else if (page == 1) {
                if (row == 0) page = 0;
                else if (row == 1) ui::to_android(L"wifi", L"toggle");
                else if (row == 2) ui::to_android(L"wifi", L"scan");
                else if (row >= 3 && row < 3 + static_cast<int>(wifi_networks.size())) {
                    int i = row - 3;
                    if (i >= 0 && i < static_cast<int>(wifi_networks.size())) {
                        std::wstring cmd = L"connect\t" + wifi_networks[i].ssid;
                        ui::to_android(L"wifi", cmd.c_str());
                    }
                } else if (row == 3 + static_cast<int>(wifi_networks.size())) {
                    ui::to_android(L"wifi", L"settings");
                }
            } else if (page == 2) {
                if (row == 0) page = 0;
                else if (row == 1) ui::to_android(L"bt", L"toggle");
                else if (row >= 2 && row < 2 + static_cast<int>(g_bt_list.size())) {
                    // paired device row: open Bluetooth settings for connect
                } else if (row == 2 + static_cast<int>(g_bt_list.size())) {
                    ui::to_android(L"bt", L"settings");
                }
            }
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
        page = 0;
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
