#include "search.hpp"

#include "programs.hpp"
#include "taskbar.hpp"
#include "ui.hpp"
#include "canvas.hpp"

#include <objbase.h>

#include <windowsx.h>

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

using ui::px;

namespace search {

static HWND g_search = nullptr;
static bool g_shown = false;
static std::vector<programs::Program> *g_list = nullptr;
static std::wstring g_query;
static std::vector<int> g_items;
static int g_selected = -1;
static int g_hover = -1;
static int g_scroll = 0;
static int g_visible = 8;
static bool g_caret = false;

static constexpr int kRow = 44;
static constexpr int kVisibleMax = 8;

static void lower(std::wstring &s) {
    for (wchar_t &c : s) c = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c)));
}

static bool contains_ci(const std::wstring &haystack, const std::wstring &needle) {
    if (needle.empty()) return true;
    std::wstring h = haystack, n = needle;
    lower(h);
    lower(n);
    return h.find(n) != std::wstring::npos;
}

static void hide() {
    if (!g_shown) return;
    g_shown = false;
    g_caret = false;
    if (g_search) {
        DestroyCaret();
        ShowWindow(g_search, SW_HIDE);
    }
}

static void ensure_catalog() {
    if (g_list) return;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    g_list = programs::find();
    if (g_list) {
        std::sort(g_list->begin(), g_list->end(), [](const programs::Program &a, const programs::Program &b) {
            return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0;
        });
    }
    CoUninitialize();
}

static void filter() {
    g_items.clear();
    if (g_list) {
        for (size_t i = 0; i < g_list->size(); i++) {
            const programs::Program &p = (*g_list)[i];
            if (g_query.empty() || contains_ci(p.name, g_query) || contains_ci(p.also, g_query))
                g_items.push_back(static_cast<int>(i));
        }
    }
    if (g_items.empty()) {
        g_selected = -1;
    } else {
        if (g_selected < 0 || g_selected >= static_cast<int>(g_items.size())) g_selected = 0;
    }
    g_scroll = 0;
    g_hover = -1;
}

static int row_at(POINT p) {
    if (g_items.empty()) return -1;
    const int padding = px(12);
    const int fieldH = px(36);
    const int gap = px(8);
    const int headingH = px(24);
    const int rowH = px(kRow);
    const int w = px(360);
    const int listTop = padding + fieldH + gap + headingH;
    if (p.x < px(8) || p.x > w - px(8)) return -1;
    if (p.y < listTop || p.y >= listTop + g_visible * rowH) return -1;
    int vi = (p.y - listTop) / rowH;
    int idx = g_scroll + vi;
    if (idx < 0 || idx >= static_cast<int>(g_items.size())) return -1;
    return idx;
}

static void draw_search() {
    if (!g_search) return;
    const int w = px(360);
    const int padding = px(12);
    const int fieldH = px(36);
    const int gap = px(8);
    const int headingH = px(24);
    const int rowH = px(kRow);

    int count = static_cast<int>(g_items.size());
    bool noMatch = (!g_query.empty() && g_items.empty());
    if (noMatch) count = 1;
    if (count < 1) count = 1;

    RECT work = ui::work_area();
    int availH = (work.bottom - work.top) - 2 * padding - fieldH - gap - headingH - padding;
    int maxRows = std::max(1, availH / rowH);
    if (maxRows > kVisibleMax) maxRows = kVisibleMax;
    int visible = std::min(count, maxRows);
    if (visible < 1) visible = 1;
    g_visible = visible;

    int listH = visible * rowH + px(4);
    int h = padding + fieldH + gap + headingH + listH + padding;

    Canvas c(w, h);
    c.fill({0, 0, w, h}, ui::kPanel);

    // Search field
    RECT field{padding, padding, w - padding, padding + fieldH};
    c.round(field, px(18), ui::kBorder);
    c.round({field.left + 1, field.top + 1, field.right - 1, field.bottom - 1}, px(17), ui::kField);
    c.symbol(0xE721, {field.left + px(8), field.top, field.left + px(36), field.bottom}, ui::kFaint, 14);
    RECT textRect{field.left + px(38), field.top, field.right - px(10), field.bottom};
    const wchar_t *showText = g_query.empty() ? ui::word(ui::Word::SearchHint) : g_query.c_str();
    COLORREF textCol = g_query.empty() ? ui::kFaint : ui::kText;
    c.text(showText, textRect, textCol, ui::font(13));

    // Apps heading
    int headingY = field.bottom + gap;
    c.text(ui::word(ui::Word::Apps), {padding, headingY, w - padding, headingY + headingH}, ui::kText, ui::font(12, true));

    // List
    int listTop = headingY + headingH;
    int maxScroll = std::max(0, static_cast<int>(g_items.size()) - visible);
    if (g_items.empty()) maxScroll = 0;
    if (g_scroll > maxScroll) g_scroll = maxScroll;
    if (g_scroll < 0) g_scroll = 0;

    if (noMatch) {
        RECT r{padding, listTop, w - padding, listTop + rowH};
        c.text(ui::word(ui::Word::NoMatch), r, ui::kFaint, ui::font(12), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        for (int vi = 0; vi < visible; vi++) {
            int idx = g_scroll + vi;
            if (idx >= static_cast<int>(g_items.size())) break;
            int itemIndex = g_items[idx];
            const programs::Program &p = g_list ? (*g_list)[itemIndex] : programs::Program{};
            RECT row{px(8), listTop + vi * rowH + px(2), w - px(8), listTop + (vi + 1) * rowH - px(2)};
            if (idx == g_selected) c.round(row, px(6), ui::kActive);
            else if (idx == g_hover) c.round(row, px(6), ui::kHover);
            c.icon(p.icon, row.left + px(8), (row.top + row.bottom - px(24)) / 2, px(24));
            c.text(p.name.c_str(), {row.left + px(40), row.top, row.right - px(8), row.bottom}, ui::kText, ui::font(12));
        }
    }

    // Scrollbar
    if (!noMatch && static_cast<int>(g_items.size()) > visible) {
        int trackH = visible * rowH;
        int thumbH = std::max(px(20), trackH * visible / static_cast<int>(g_items.size()));
        int maxScr = std::max(1, static_cast<int>(g_items.size()) - visible);
        int thumbY = listTop + (trackH - thumbH) * g_scroll / maxScr;
        c.round({w - px(6), thumbY, w - px(3), thumbY + thumbH}, px(1), ui::kFaint, 160);
    }

    c.panel(px(8), ui::kBorder);

    // Placement
    RECT sr = taskbar::search_rect();
    int x = sr.left;
    int y = sr.top - h - px(8);
    x = std::clamp<int>(x, work.left + px(8), work.right - w - px(8));
    y = std::clamp<int>(y, work.top + px(8), work.bottom - h - px(8));

    // Caret position
    HFONT f = ui::font(13);
    SelectObject(c.dc, f);
    SIZE typed{};
    GetTextExtentPoint32W(c.dc, g_query.c_str(), static_cast<int>(g_query.size()), &typed);
    int at = field.left + px(38) + static_cast<int>(typed.cx);
    if (at > field.right - px(10)) at = field.right - px(10);
    SetCaretPos(Canvas::from_right ? w - 1 - at : at, field.top + px(9));

    c.show(g_search, x, y);
}

static LRESULT CALLBACK search_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_shown) hide();
            return 0;
        case WM_SETFOCUS:
            if (!g_caret) {
                g_caret = true;
                CreateCaret(w, nullptr, 1, px(18));
                ShowCaret(w);
            }
            draw_search();
            return 0;
        case WM_KILLFOCUS:
            if (g_caret) {
                g_caret = false;
                DestroyCaret();
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                hide();
                return 0;
            }
            if (wp == VK_RETURN) {
                if (g_selected >= 0 && g_selected < static_cast<int>(g_items.size())) {
                    int itemIndex = g_items[g_selected];
                    if (g_list) programs::start((*g_list)[itemIndex]);
                    hide();
                }
                return 0;
            }
            if (wp == VK_UP) {
                if (!g_items.empty()) {
                    if (g_selected <= 0) g_selected = 0;
                    else g_selected--;
                    if (g_selected < g_scroll) g_scroll = g_selected;
                    if (g_selected >= g_scroll + g_visible) g_scroll = g_selected - g_visible + 1;
                    int maxScroll = std::max(0, static_cast<int>(g_items.size()) - g_visible);
                    g_scroll = std::clamp(g_scroll, 0, maxScroll);
                    draw_search();
                }
                return 0;
            }
            if (wp == VK_DOWN) {
                if (!g_items.empty()) {
                    if (g_selected < 0) g_selected = 0;
                    else if (g_selected < static_cast<int>(g_items.size()) - 1) g_selected++;
                    if (g_selected < g_scroll) g_scroll = g_selected;
                    if (g_selected >= g_scroll + g_visible) g_scroll = g_selected - g_visible + 1;
                    int maxScroll = std::max(0, static_cast<int>(g_items.size()) - g_visible);
                    g_scroll = std::clamp(g_scroll, 0, maxScroll);
                    draw_search();
                }
                return 0;
            }
            return 0;
        case WM_CHAR:
            if (wp == VK_BACK) {
                if (!g_query.empty()) g_query.pop_back();
            } else if (wp >= 32) {
                g_query += static_cast<wchar_t>(wp);
            } else {
                return 0;
            }
            filter();
            draw_search();
            return 0;
        case WM_MOUSEMOVE: {
            POINT p = Canvas::pointer(w, lp);
            int idx = row_at(p);
            if (idx != g_hover) {
                g_hover = idx;
                if (idx >= 0) g_selected = idx;
                draw_search();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT p = Canvas::pointer(w, lp);
            int idx = row_at(p);
            if (idx >= 0 && idx < static_cast<int>(g_items.size())) {
                int itemIndex = g_items[idx];
                if (g_list) programs::start((*g_list)[itemIndex]);
                hide();
                return 0;
            }
            // Focus the search field if clicked outside rows.
            SetFocus(w);
            if (!g_caret) {
                g_caret = true;
                CreateCaret(w, nullptr, 1, px(18));
                ShowCaret(w);
            }
            draw_search();
            return 0;
        }
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            int rows = -delta / WHEEL_DELTA * 3;
            int maxScroll = std::max(0, static_cast<int>(g_items.size()) - g_visible);
            g_scroll += rows;
            g_scroll = std::clamp(g_scroll, 0, maxScroll);
            draw_search();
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
        ensure_catalog();
        g_query.clear();
        filter();
        g_selected = g_items.empty() ? -1 : 0;
        g_scroll = 0;
        g_hover = -1;
        g_caret = true;
        draw_search();
        g_shown = true;
        if (g_search) {
            ShowWindow(g_search, SW_SHOW);
            SetForegroundWindow(g_search);
            SetFocus(g_search);
            CreateCaret(g_search, nullptr, 1, px(18));
            ShowCaret(g_search);
            draw_search();
        }
    }
}

bool shown() { return g_shown; }

} // namespace search
