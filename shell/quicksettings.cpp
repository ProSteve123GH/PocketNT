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
static int g_focus = 0;

// Wi-Fi
static bool g_wifi_status_known = false;
static bool g_wifi_available = false;
static bool g_wifi_on = false;
static int g_wifi_signal = -1;
static std::wstring g_wifi_ssid;
static bool g_wifi_perm = false;

// Bluetooth
static bool g_bt_status_known = false;
static bool g_bt_available = false;
static bool g_bt_on = false;
static int g_bt_devices = 0;
static bool g_bt_perm = false;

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

static void draw_quick();

void refresh() {
    // Snapshot the last known values so we can tell whether anything actually changed.
    bool owk = g_wifi_status_known;
    bool owav = g_wifi_available;
    bool owon = g_wifi_on;
    int owSig = g_wifi_signal;
    std::wstring owSsid = g_wifi_ssid;
    bool owPerm = g_wifi_perm;
    bool obk = g_bt_status_known;
    bool obav = g_bt_available;
    bool obon = g_bt_on;
    int obDev = g_bt_devices;
    bool obPerm = g_bt_perm;
    bool obatP = g_battery_present;
    int obatPct = g_battery_percent;
    bool obatC = g_battery_charging;

    std::wstring result;

    // Wi-Fi
    if (ui::query_android(L"wifi_status", L"", result)) {
        g_wifi_status_known = true;
        auto parts = split(result, L'\t');
        bool on = g_wifi_on;
        bool avail = g_wifi_available;
        int sig = g_wifi_signal;
        std::wstring ssid = g_wifi_ssid;
        bool perm = g_wifi_perm;
        if (parts.size() >= 1) {
            if (parts[0] == L"1") { on = true; avail = true; }
            else if (parts[0] == L"0") { on = false; avail = true; }
            else { on = false; avail = false; }
        }
        if (parts.size() >= 2) sig = to_int(parts[1], -1);
        if (parts.size() >= 3) ssid = parts[2];
        if (parts.size() >= 4) perm = parts[3] == L"1";
        if (!avail) { on = false; sig = -1; ssid.clear(); }
        if (!on) { sig = -1; ssid.clear(); }
        g_wifi_on = on;
        g_wifi_available = avail;
        g_wifi_signal = sig;
        g_wifi_ssid = ssid;
        g_wifi_perm = perm;
    } else {
        g_wifi_status_known = false;
        g_wifi_available = false;
        g_wifi_on = false;
        g_wifi_signal = -1;
        g_wifi_ssid.clear();
        g_wifi_perm = false;
    }

    // Bluetooth
    if (ui::query_android(L"bt_status", L"", result)) {
        g_bt_status_known = true;
        auto parts = split(result, L'\t');
        bool on = g_bt_on;
        bool avail = g_bt_available;
        bool perm = g_bt_perm;
        int count = g_bt_devices;
        if (parts.size() >= 1) {
            if (parts[0] == L"1") { on = true; avail = true; }
            else if (parts[0] == L"0") { on = false; avail = true; }
            else { on = false; avail = false; }
        }
        if (parts.size() >= 2) perm = parts[1] == L"1";
        if (parts.size() >= 3) count = to_int(parts[2], 0);
        if (count < 0) count = 0;
        if (!avail) { on = false; count = 0; }
        if (!on) { count = 0; }
        g_bt_on = on;
        g_bt_available = avail;
        g_bt_perm = perm;
        g_bt_devices = on ? count : 0;
    } else {
        g_bt_status_known = false;
        g_bt_available = false;
        g_bt_on = false;
        g_bt_perm = false;
        g_bt_devices = 0;
    }

    // Battery (local; always known when the call succeeds)
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        g_battery_present = (sps.BatteryFlag & 128) == 0;
        if (sps.BatteryLifePercent != 255) g_battery_percent = sps.BatteryLifePercent;
        else g_battery_percent = 0;
        g_battery_charging = g_battery_present && (sps.BatteryFlag & 8) != 0;
        if (sps.ACLineStatus == 1 && g_battery_present) g_battery_charging = true;
    }

    bool changed = (g_wifi_status_known != owk) || (g_wifi_available != owav) || (g_wifi_on != owon) || (g_wifi_signal != owSig) ||
                   (g_wifi_ssid != owSsid) || (g_wifi_perm != owPerm) ||
                   (g_bt_status_known != obk) || (g_bt_available != obav) || (g_bt_on != obon) || (g_bt_devices != obDev) || (g_bt_perm != obPerm) ||
                   (g_battery_present != obatP) || (g_battery_percent != obatPct) || (g_battery_charging != obatC);

    if (changed) {
        if (g_shown) draw_quick();
        taskbar::changed();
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
    g_focus = 0;
    if (g_quick) ShowWindow(g_quick, SW_HIDE);
}

static std::wstring wifi_status_text() {
    if (!g_wifi_status_known) return L"Unknown";
    if (!g_wifi_available) return L"Unavailable";
    if (!g_wifi_on) return L"Off";
    std::wstring base = g_wifi_ssid.empty() ? L"On" : g_wifi_ssid;
    if (!g_wifi_perm) base += L" (limited)";
    return base;
}

static std::wstring bt_status_text() {
    if (!g_bt_status_known) return L"Unknown";
    if (!g_bt_available) return L"Unavailable";
    if (!g_bt_on) return L"Off";
    wchar_t buf[64];
    wsprintfW(buf, L"%d devices", g_bt_devices);
    std::wstring result = buf;
    if (!g_bt_perm) result += L" (limited)";
    return result;
}

static void draw_quick() {
    if (!g_quick) return;
    int w = px(300);
    int rows_count = 4;
    if (page == 1) rows_count = 3;
    else if (page == 2) rows_count = 3;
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
            if (i == g_focus) c.fill(R(i), ui::kHover);
            RECT r = R(i);
            c.symbol(rows[i].glyph, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(rows[i].label, {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
            if (i == 0) {
                std::wstring s = wifi_status_text();
                c.text(s.c_str(), {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            } else if (i == 1) {
                std::wstring s = bt_status_text();
                c.text(s.c_str(), {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            } else if (i == 2 && g_battery_present) {
                wchar_t buf[64];
                wsprintfW(buf, L"%d%%", g_battery_percent);
                c.text(buf, {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
        }
    } else if (page == 1) {
        // title / back
        {
            if (0 == g_focus) c.fill(R(0), ui::kHover);
            RECT r = R(0);
            c.symbol(0xE72B, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"Wi-Fi", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
        }
        // on/off toggle
        {
            if (1 == g_focus) c.fill(R(1), ui::kHover);
            RECT r = R(1);
            c.symbol(wifi_glyph(), {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"Wi-Fi", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
            std::wstring s = wifi_status_text();
            c.text(s.c_str(), {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        // all settings
        {
            if (2 == g_focus) c.fill(R(2), ui::kHover);
            RECT r = R(2);
            c.symbol(0xE713, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"All settings", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
        }
    } else if (page == 2) {
        // title / back
        {
            if (0 == g_focus) c.fill(R(0), ui::kHover);
            RECT r = R(0);
            c.symbol(0xE72B, {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"Bluetooth", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
        }
        // on/off toggle
        {
            if (1 == g_focus) c.fill(R(1), ui::kHover);
            RECT r = R(1);
            c.symbol(bt_glyph(), {r.left, r.top, r.left + px(32), r.bottom}, ui::kText, 16);
            c.text(L"Bluetooth", {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13));
            std::wstring s = bt_status_text();
            c.text(s.c_str(), {r.left + px(36), r.top, r.right - px(8), r.bottom}, ui::kFaint, ui::font(11), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        // all settings
        {
            if (2 == g_focus) c.fill(R(2), ui::kHover);
            RECT r = R(2);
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

static int row_count() {
    if (page == 0) return 4;
    return 3;
}

static void activate(int row) {
    if (row < 0 || row >= row_count()) {
        // still allow out-of-range? no
    }
    if (page == 0) {
        if (row == 0) { page = 1; g_focus = 0; }
        else if (row == 1) { page = 2; g_focus = 0; }
        else if (row == 3) ui::to_android(L"menu", L"");
        // row 2: no-op
    } else if (page == 1) {
        if (row == 0) page = 0;
        else if (row == 1) ui::to_android(L"wifi", L"toggle");
        else if (row == 2) ui::to_android(L"wifi", L"settings");
    } else if (page == 2) {
        if (row == 0) page = 0;
        else if (row == 1) ui::to_android(L"bt", L"toggle");
        else if (row == 2) ui::to_android(L"bt", L"settings");
    }
    int rc = row_count();
    if (g_focus < 0) g_focus = 0;
    if (g_focus >= rc) g_focus = rc - 1;
    refresh();
    draw_quick();
}

static LRESULT CALLBACK quick_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_shown) hide();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { hide(); return 0; }
            if (wp == VK_TAB) {
                int rc = row_count();
                if (GetKeyState(VK_SHIFT) < 0) g_focus = (g_focus - 1 + rc) % rc;
                else g_focus = (g_focus + 1) % rc;
                draw_quick();
                return 0;
            }
            if (wp == VK_UP || wp == VK_LEFT) {
                int rc = row_count();
                g_focus = (g_focus - 1 + rc) % rc;
                draw_quick();
                return 0;
            }
            if (wp == VK_DOWN || wp == VK_RIGHT) {
                int rc = row_count();
                g_focus = (g_focus + 1) % rc;
                draw_quick();
                return 0;
            }
            if (wp == VK_RETURN || wp == VK_SPACE) {
                activate(g_focus);
                return 0;
            }
            return 0;
        case WM_LBUTTONUP: {
            POINT p = Canvas::pointer(w, lp);
            int rowH = px(48);
            int top = px(8);
            int row = (p.y - top) / rowH;
            g_focus = row;
            activate(row);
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
        g_focus = 0;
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
