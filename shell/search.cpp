#include "search.hpp"

#include "programs.hpp"
#include "taskbar.hpp"
#include "ui.hpp"
#include "canvas.hpp"

#include <objbase.h>

#include <windowsx.h>

#include <algorithm>
#include <string>
#include <vector>

using ui::px;

namespace search {

static HWND g_search = nullptr;
static bool g_shown = false;
static std::vector<programs::Program> *g_list = nullptr;
static int g_hover = -1;

static constexpr int kRow = 26;

static void hide() {
    if (!g_shown) return;
    g_shown = false;
    if (g_search) ShowWindow(g_search, SW_HIDE);
}

static void draw_search() {
    if (!g_search || !g_list) return;
    const int w = px(360);
    const int row = px(kRow);
    int n = static_cast<int>(g_list->size());
    if (n > 30) n = 30;
    int h = px(8) + n * row + px(8);
    if (n == 0) h = px(40);
    Canvas c(w, h);
    c.fill({0, 0, w, h}, ui::kPanel);
    for (int i = 0; i < n; i++) {
        RECT r{px(8), px(8) + i * row, w - px(8), px(8) + (i + 1) * row};
        if (i == g_hover) c.fill(r, ui::kHover);
        c.text((*g_list)[i].name.c_str(), {r.left + px(4), r.top, r.right, r.bottom}, ui::kText, ui::font(12),
               DT_VCENTER | DT_SINGLELINE);
    }
    c.panel(px(8), ui::kBorder);

    RECT sr = taskbar::search_rect();
    int x = sr.left;
    int y = sr.top - h - px(8);
    RECT work = ui::work_area();
    x = std::clamp<int>(x, work.left + px(8), work.right - w - px(8));
    y = std::clamp<int>(y, work.top + px(8), work.bottom - h - px(8));
    c.show(g_search, x, y);
}

static LRESULT CALLBACK search_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_shown) hide();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) hide();
            return 0;
        case WM_MOUSEMOVE: {
            POINT p = Canvas::pointer(w, lp);
            int idx = (p.y - px(8)) / px(kRow);
            int n = g_list ? static_cast<int>(g_list->size()) : 0;
            if (n > 30) n = 30;
            if (idx < 0 || idx >= n) idx = -1;
            if (idx != g_hover) {
                g_hover = idx;
                draw_search();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT p = Canvas::pointer(w, lp);
            int idx = (p.y - px(8)) / px(kRow);
            int n = g_list ? static_cast<int>(g_list->size()) : 0;
            if (n > 30) n = 30;
            if (idx >= 0 && idx < n) {
                programs::start((*g_list)[idx]);
                hide();
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            EndPaint(w, &ps);
            draw_search();
            return 0;
        }
        case WM_CLOSE:
            hide();
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

void init() {
    g_search = ui::popup(L"PntSearch", search_proc);
}

void toggle() {
    if (g_shown) {
        hide();
    } else {
        g_shown = true;
        if (!g_list) {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            g_list = programs::find();
            if (g_list) {
                std::sort(g_list->begin(), g_list->end(), [](const programs::Program &a, const programs::Program &b) {
                    return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0;
                });
            }
            CoUninitialize();
        }
        g_hover = -1;
        draw_search();
        if (g_search) {
            ShowWindow(g_search, SW_SHOW);
            SetForegroundWindow(g_search);
        }
    }
}

bool shown() { return g_shown; }

} // namespace search
