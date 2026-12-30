/* meridien_ui.c - the Meridien Web Browser window on Zune.
   One Zune window holds one custom class. The class draws the whole browser (tabs, toolbar, start page, status bar,
   menu) with Cairo and puts the page bitmap from the WebKit engine between the bars. The bars are tinted by the colours at
   the edges of the page, like glass. Open Sans, slightly rounded corners, busy pointer while a page loads. */
#include <exec/types.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <intuition/pointerclass.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <cybergraphx/cybergraphics.h>
#include <devices/inputevent.h>
#include <devices/rawkeycodes.h>
#include <libraries/mui.h>
#include <intuition/classes.h>
#include <intuition/classusr.h>
#include <utility/tagitem.h>
#include <utility/hooks.h>
#include <clib/alib_protos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/cybergraphics.h>
#include <proto/keymap.h>
#include <proto/muimaster.h>
#include <workbench/startup.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/time.h>
#include <math.h>
#include <cairo.h>
#include "meridien_engine.h"
#include "crab_png.h"
#include "errart_png.h"
#include "nazlogo_black_png.h"
#include "nazlogo_white_png.h"
#include "sanplogo_black_png.h"
#include "sanplogo_white_png.h"

#ifndef get
#define get(obj, attr, store) GetAttr(attr, obj, (IPTR *)(store))
#endif
#ifndef set
#define set(obj, attr, value) SetAttrs(obj, attr, value, TAG_DONE)
#endif

struct Library *MUIMasterBase;
struct Library *KeymapBase;

/* ---------------------------------------------------------------- layout */
#define UIS 1.4                       /* the whole interface is drawn this much bigger */
#define TABH 30
#define TBH 50
#define TOPH (TABH + TBH)
#define STATH 25
#define TOPP ((int)(TOPH * UIS + 0.5))   /* the same heights in pixels */
#define STATP ((int)(STATH * UIS + 0.5))
#define BTNW 34
#define BTNH 30

enum { FOCUS_NONE, FOCUS_ADDR, FOCUS_SEARCH };
enum { THEME_LIGHT, THEME_DARK, THEME_AUTO };
enum { HIT_NONE, HIT_BACK, HIT_FWD, HIT_RELOAD, HIT_ADDR, HIT_SHIELD, HIT_MENU, HIT_SEARCH, HIT_THEME0, HIT_THEME1, HIT_THEME2,
       HIT_ZOUT, HIT_ZIN, HIT_ABOUT, HIT_ABOUTCLOSE, HIT_TAB, HIT_NEWTAB, HIT_DOWNLOADS, HIT_INSPECT, HIT_MOUT, HIT_MIN, HIT_MRESET };

typedef struct { int x, y, w, h; } Rect;
static int inr(const Rect *r, int x, int y) { return x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h; }

extern void sanpTrace(const char*);
static struct {
    Object *app, *win, *view;
    struct MUI_CustomClass *mcc;
    struct Task *mainTask; BYTE frameBit; ULONG frameMask;
    int theme, dark;               /* theme choice; dark = effective */
    int startPage;                 /* 1: native start page, 0: the engine's page */
    int zoom;                      /* percent: page zoom (re-lays the page out) */
    int reveal; long long revealStart, revealLen;   /* page reveal: fade in and unblur */
    int mag, magX, magY;           /* magnifier: percent, and the top-left of the part of the page being looked at (page pixels) */
    int panDrag, panX, panY, tabDrag;
    int loading, menuOpen, aboutOpen;
    int fail, canBack, canFwd; char err[240];
    int dlBusy, dlLast, pageDrag, dlOpen, inspect;
    char url[1024], title[96];
    char status[160];
    /* the one text field being edited */
    int focus; char ed[1024]; int edLen, edCaret, edSelAll;
    char searchText[1024]; int searchLen, searchCaret, searchSelAll;
    cairo_surface_t *surf; int sw, sh; unsigned char *buf; int bufStride;
    cairo_surface_t *crab, *errsheet, *nazDark, *nazLight, *sanpDark, *sanpLight;
    int errKind;
    int engineOk, pw, ph;
    unsigned tintTop, tintBot;     /* 0xRRGGBB of the page edges */
    Rect rBack, rFwd, rReload, rAddr, rShield, rMenu, rSearch, rPanel, rTheme[3], rZout, rZin, rAbout, rAboutClose, rTab, rDl, rDlPanel, rInspect, rInspPanel, rMagOut, rMagIn, rMagReset;
    int mouseX, mouseY, hover;
    struct MUI_EventHandlerNode ehn;
    struct Window *busyWin;
} G;

/* ---------------------------------------------------------------- small helpers */
static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static void setc(cairo_t *cr, unsigned rgb, double a) { cairo_set_source_rgba(cr, ((rgb >> 16) & 255) / 255.0, ((rgb >> 8) & 255) / 255.0, (rgb & 255) / 255.0, a); }
static unsigned mix(unsigned a, unsigned b, double t)
{
    int k; unsigned o = 0;
    for (k = 0; k < 3; k++) { double x = (a >> (k * 8)) & 255, y = (b >> (k * 8)) & 255; o |= (unsigned)(x + (y - x) * clamp01(t) + 0.5) << (k * 8); }
    return o;
}
static void rrect(cairo_t *cr, double x, double y, double w, double h, double r)
{
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0); cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI); cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}
static void font(cairo_t *cr, double size, int bold)
{
    cairo_select_font_face(cr, "Open Sans", CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, size);
}
static double textw(cairo_t *cr, const char *s, int len)
{
    char tmp[1100]; cairo_text_extents_t e; if (len > 1090) len = 1090; memcpy(tmp, s, len); tmp[len] = 0;
    cairo_text_extents(cr, tmp, &e); return e.x_advance;
}
/* text at baseline y; clipped to maxw with "..." when too long */
static void text(cairo_t *cr, double x, double y, const char *s, double maxw)
{
    char tmp[1100]; int n = (int)strlen(s); if (n > 1090) n = 1090; memcpy(tmp, s, n); tmp[n] = 0;
    if (maxw > 0 && textw(cr, tmp, n) > maxw) {
        while (n > 1 && textw(cr, tmp, n) + textw(cr, "...", 3) > maxw) { n--; while (n > 1 && (tmp[n] & 0xC0) == 0x80) n--; }
        tmp[n] = 0; strcat(tmp, "...");
    }
    cairo_move_to(cr, x, y); cairo_show_text(cr, tmp);
}

/* ---------------------------------------------------------------- Zune colours decide the Auto theme */
static void update_theme(void)
{
    if (G.theme == THEME_LIGHT) G.dark = 0; else if (G.theme == THEME_DARK) G.dark = 1;
    else if (G.view && _screen(G.view)) {
        /* follows the system (Zune) colours: dark when the interface background is darker than its text */
        struct Screen *scr = _screen(G.view); struct DrawInfo *dri = _dri(G.view); ULONG bg[3] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF }, tx[3] = { 0, 0, 0 };
        if (dri) { GetRGB32(scr->ViewPort.ColorMap, dri->dri_Pens[BACKGROUNDPEN], 1, bg); GetRGB32(scr->ViewPort.ColorMap, dri->dri_Pens[TEXTPEN], 1, tx); }
        G.dark = (((bg[0] >> 24) * 30 + (bg[1] >> 24) * 59 + (bg[2] >> 24) * 11) / 100) < (((tx[0] >> 24) * 30 + (tx[1] >> 24) * 59 + (tx[2] >> 24) * 11) / 100);
    }
    { static int told = -1; if (G.dark != told) { told = G.dark; mrd_engine_set_dark(G.dark); } }  /* pages follow the interface: prefers-color-scheme */
}

/* ---------------------------------------------------------------- the text field being edited */
static char *edbuf(int *len, int *caret, int *sel)
{
    if (G.focus == FOCUS_SEARCH) { *len = G.searchLen; *caret = G.searchCaret; *sel = G.searchSelAll; return G.searchText; }
    *len = G.edLen; *caret = G.edCaret; *sel = G.edSelAll; return G.ed;
}
static void edstore(int len, int caret, int sel)
{
    if (G.focus == FOCUS_SEARCH) { G.searchLen = len; G.searchCaret = caret; G.searchSelAll = sel; }
    else { G.edLen = len; G.edCaret = caret; G.edSelAll = sel; }
}
static int to_page(void) { return G.focus == FOCUS_NONE && !G.startPage && !G.fail; }
static void ed_insert(const char *s, int n)
{
    if (to_page()) { char t[8]; if (n > 6) return; memcpy(t, s, n); t[n] = 0; mrd_engine_text(t); return; }
    int len, caret, sel; char *b = edbuf(&len, &caret, &sel);
    if (sel) { len = 0; caret = 0; }
    if (len + n >= 1000) return;
    memmove(b + caret + n, b + caret, len - caret); memcpy(b + caret, s, n); len += n; caret += n; b[len] = 0;
    edstore(len, caret, 0);
}
static void ed_backspace(void)
{
    if (to_page()) { mrd_engine_text("\b"); return; }
    int len, caret, sel; char *b = edbuf(&len, &caret, &sel);
    if (sel) { len = 0; caret = 0; b[0] = 0; edstore(0, 0, 0); return; }
    if (caret > 0) { int s = caret - 1; while (s > 0 && (b[s] & 0xC0) == 0x80) s--; memmove(b + s, b + caret, len - caret + 1); len -= caret - s; caret = s; }
    edstore(len, caret, 0);
}
static void ed_delete(void)
{
    int len, caret, sel; char *b = edbuf(&len, &caret, &sel);
    if (sel) { b[0] = 0; edstore(0, 0, 0); return; }
    if (caret < len) { int e = caret + 1; while (e < len && (b[e] & 0xC0) == 0x80) e++; memmove(b + caret, b + e, len - e + 1); len -= e - caret; }
    edstore(len, caret, 0);
}
static void ed_move(int dir, int toEnd)
{
    int len, caret, sel; char *b = edbuf(&len, &caret, &sel);
    if (toEnd) caret = dir < 0 ? 0 : len;
    else if (dir < 0) { if (caret > 0) { caret--; while (caret > 0 && (b[caret] & 0xC0) == 0x80) caret--; } }
    else if (caret < len) { caret++; while (caret < len && (b[caret] & 0xC0) == 0x80) caret++; }
    edstore(len, caret, 0);
}
static void focus_addr(void)
{
    G.focus = FOCUS_ADDR; strncpy(G.ed, G.url, sizeof G.ed - 1); G.edLen = (int)strlen(G.ed); G.edCaret = G.edLen; G.edSelAll = 1;
}

/* ---------------------------------------------------------------- tabs */
#define MAXTABS 12
typedef struct { int startPage, fail, canBack, canFwd, loading, errKind; char err[240], url[1024], title[96]; } UiTab;
static UiTab TAB[MAXTABS];
static int ntabs = 1, curtab = 0;
static Rect rTabs[MAXTABS], rTabX[MAXTABS], rNew;
static double tabW = 120;

static void tab_save(void)
{
    UiTab *t = &TAB[curtab];
    t->startPage = G.startPage; t->fail = G.fail; t->canBack = G.canBack; t->canFwd = G.canFwd; t->loading = G.loading; t->errKind = G.errKind;
    memcpy(t->err, G.err, sizeof t->err); memcpy(t->url, G.url, sizeof t->url); memcpy(t->title, G.title, sizeof t->title);
}
static void tab_load(int i)
{
    UiTab *t = &TAB[i]; curtab = i;
    G.startPage = t->startPage; G.fail = t->fail; G.canBack = t->canBack; G.canFwd = t->canFwd; G.loading = t->loading; G.errKind = t->errKind;
    memcpy(G.err, t->err, sizeof G.err); memcpy(G.url, t->url, sizeof G.url); memcpy(G.title, t->title, sizeof G.title);
    G.focus = FOCUS_NONE; G.menuOpen = 0;
}
#define HOME_URL "https://www.google.com/"
static void navigate(const char *in);
static void new_tab_blank(void)
{
    int idx;
    if (!G.engineOk || ntabs >= MAXTABS) return;
    tab_save();
    idx = mrd_engine_tab_new();
    if (idx < 0 || idx >= MAXTABS) return;
    memset(&TAB[idx], 0, sizeof TAB[idx]); TAB[idx].startPage = 1; strcpy(TAB[idx].title, "New tab");
    ntabs = mrd_engine_tab_count();
    tab_load(idx);
    G.focus = FOCUS_ADDR; G.ed[0] = 0; G.edLen = 0; G.edCaret = 0; G.edSelAll = 0;
}
static void new_tab(void) { new_tab_blank(); }
static void switch_tab(int i)
{
    if (i < 0 || i >= ntabs || i == curtab || !G.engineOk) return;
    tab_save();
    mrd_engine_tab_select(i);
    tab_load(i);
}
static void close_tab(int i)
{
    int k, shown;
    if (i < 0 || i >= ntabs || !G.engineOk) return;
    if (ntabs == 1) { G.startPage = 1; G.fail = 0; G.url[0] = 0; strcpy(G.title, "New tab"); G.focus = FOCUS_NONE; return; }
    tab_save();
    shown = mrd_engine_tab_close(i);
    for (k = i; k < ntabs - 1; k++) TAB[k] = TAB[k + 1];
    ntabs--;
    if (shown < 0 || shown >= ntabs) shown = 0;
    tab_load(shown);
}

/* ---------------------------------------------------------------- navigation */
static void busy(int on)
{
    struct Window *w = NULL; if (G.win) get(G.win, MUIA_Window_Window, &w);
    if (!w) return;
    SetWindowPointer(w, WA_BusyPointer, on ? TRUE : FALSE, TAG_DONE);
}
static const char DEMO[] =
    "<!DOCTYPE html><html><body style='margin:0;background:#fff6ec;font:16px Open Sans,sans-serif;color:#2a1a0e'>"
    "<div style='height:240px;background:#f7b45b;padding:90px 150px 0'><div style='font:bold 13px Open Sans;letter-spacing:2px'>COMPUTING HISTORY</div>"
    "<div style='font:bold 44px Open Sans;margin-top:10px'>A lighthouse for old machines</div></div>"
    "<div style='padding:30px 150px;width:620px;line-height:1.65'><p>This page is drawn by WebKit running inside Meridien on SanpOS.</p>"
    "<p>Scroll with the mouse wheel. The bars above and below take their colour from the edges of the page.</p>"
    "<p style='margin-top:900px'>The end of the page.</p></div></body></html>";
static void navigate(const char *in)
{
    sanpTrace("UI navigate");
    char t[1100]; int n = (int)strlen(in);
    while (n > 0 && in[n - 1] == ' ') n--;
    memcpy(t, in, n); t[n] = 0;
    if (!t[0]) return;
    if (!strcmp(t, "about:start")) { G.startPage = 1; G.url[0] = 0; strcpy(G.title, "New tab"); G.focus = FOCUS_NONE; return; }
    G.startPage = 0; G.focus = FOCUS_NONE; G.fail = 0;
    if (!strcmp(t, "about:demo")) { strcpy(G.url, t); strcpy(G.title, "A lighthouse for old machines"); mrd_engine_load_html(DEMO); }
    else {
        const char *u = t;
        if (!strstr(t, "://") && (strchr(t, '.') && !strchr(t, ' '))) { snprintf(G.url, sizeof G.url, "https://%s", t); u = G.url; }
        else if (!strstr(t, "://")) {
            static const char hx[] = "0123456789ABCDEF"; char q[900]; int qi = 0, k;
            for (k = 0; t[k] && qi < 880; k++) {
                unsigned char ch = (unsigned char)t[k];
                if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~') q[qi++] = (char)ch;
                else if (ch == ' ') q[qi++] = '+';
                else { q[qi++] = '%'; q[qi++] = hx[ch >> 4]; q[qi++] = hx[ch & 15]; }
            }
            q[qi] = 0;
            snprintf(G.url, sizeof G.url, "https://www.google.com/search?q=%s", q); u = G.url;
        }
        else strncpy(G.url, t, sizeof G.url - 1);
        strncpy(G.title, G.url, sizeof G.title - 1); G.title[sizeof G.title - 1] = 0;
        sanpTrace("UI load_url");
        mrd_engine_load_url(u);
        sanpTrace("UI load_url returned");
    }
    snprintf(G.status, sizeof G.status, "Ready");
}

/* ---------------------------------------------------------------- drawing */
static void icon_back(cairo_t *cr, double cx, double cy) { cairo_move_to(cr, cx + 3, cy - 6); cairo_line_to(cr, cx - 3, cy); cairo_line_to(cr, cx + 3, cy + 6); cairo_stroke(cr); }
static void icon_fwd(cairo_t *cr, double cx, double cy) { cairo_move_to(cr, cx - 3, cy - 6); cairo_line_to(cr, cx + 3, cy); cairo_line_to(cr, cx - 3, cy + 6); cairo_stroke(cr); }
static void icon_reload(cairo_t *cr, double cx, double cy) { cairo_arc(cr, cx, cy, 5.5, 0.6, 2 * M_PI - 0.5); cairo_stroke(cr); cairo_move_to(cr, cx + 6.5, cy - 6); cairo_line_to(cr, cx + 6, cy - 1); cairo_line_to(cr, cx + 1.5, cy - 2.5); cairo_stroke(cr); }
static void icon_shield(cairo_t *cr, double cx, double cy) { cairo_move_to(cr, cx, cy - 7); cairo_line_to(cr, cx + 6, cy - 5); cairo_line_to(cr, cx + 6, cy); cairo_curve_to(cr, cx + 6, cy + 4, cx + 3, cy + 6, cx, cy + 8); cairo_curve_to(cr, cx - 3, cy + 6, cx - 6, cy + 4, cx - 6, cy); cairo_line_to(cr, cx - 6, cy - 5); cairo_close_path(cr); cairo_stroke(cr); }
static void icon_menu(cairo_t *cr, double cx, double cy) { int i; for (i = -1; i <= 1; i++) { cairo_move_to(cr, cx - 7, cy + i * 5); cairo_line_to(cr, cx + 7, cy + i * 5); cairo_stroke(cr); } }

static void icon_download(cairo_t *cr, double cx, double cy)
{
    cairo_move_to(cr, cx, cy - 8); cairo_line_to(cr, cx, cy + 3); cairo_stroke(cr);
    cairo_move_to(cr, cx - 5, cy - 2); cairo_line_to(cr, cx, cy + 4); cairo_line_to(cr, cx + 5, cy - 2); cairo_stroke(cr);
    cairo_move_to(cr, cx - 7, cy + 8); cairo_line_to(cr, cx + 7, cy + 8); cairo_stroke(cr);
}
static void button(cairo_t *cr, const Rect *r, int kind, int enabled, unsigned fg, unsigned bg, int pressedLook)
{
    rrect(cr, r->x + 0.5, r->y + 0.5, r->w - 1, r->h - 1, 3);
    setc(cr, pressedLook ? fg : bg, pressedLook ? 1.0 : (G.dark ? 0.55 : 0.7)); cairo_fill_preserve(cr);
    setc(cr, fg, enabled ? 0.35 : 0.2); cairo_set_line_width(cr, 1); cairo_stroke(cr);
    setc(cr, pressedLook ? bg : fg, enabled ? 1.0 : 0.4); cairo_set_line_width(cr, 2); cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    {
        double cx = r->x + r->w / 2.0, cy = r->y + r->h / 2.0;
        switch (kind) { case 0: icon_back(cr, cx, cy); break; case 1: icon_fwd(cr, cx, cy); break; case 2: icon_reload(cr, cx, cy); break; case 3: icon_shield(cr, cx, cy); break; case 4: icon_menu(cr, cx, cy); break; case 5: icon_download(cr, cx, cy); break; }
    }
}

static void field_text(cairo_t *cr, const Rect *r, const char *s, int len, int caret, int sel, int focused, unsigned fg, double size, int placeholder)
{
    double tx = r->x + 12, by = r->y + r->h / 2.0 + size * 0.35; double maxw = r->w - 24;
    cairo_save(cr); cairo_rectangle(cr, r->x + 6, r->y, r->w - 12, r->h); cairo_clip(cr);
    font(cr, size, 0);
    if (focused && sel && len > 0) { double w = textw(cr, s, len); setc(cr, 0x3390ff, 0.35); cairo_rectangle(cr, tx, r->y + 5, w > maxw ? maxw : w, r->h - 10); cairo_fill(cr); }
    setc(cr, fg, placeholder ? 0.6 : 1.0);
    if (len > 0) { cairo_move_to(cr, tx, by); { char tmp[1100]; memcpy(tmp, s, len); tmp[len] = 0; cairo_show_text(cr, tmp); } }
    if (focused && !sel) { double cx = tx + textw(cr, s, caret); setc(cr, fg, 1.0); cairo_set_line_width(cr, 1.5); cairo_move_to(cr, cx, r->y + 7); cairo_line_to(cr, cx, r->y + r->h - 7); cairo_stroke(cr); }
    cairo_restore(cr);
}

static void sample_edges(int pw, int ph)
{
    unsigned char *page = G.buf + (size_t)TOPP * G.bufStride; int x, y, n = 0; unsigned long r = 0, g = 0, b = 0;
    if (ph < 20 || pw < 4) { G.tintTop = G.tintBot = G.dark ? 0x161616 : 0xe9edf2; return; }
    for (y = 0; y < 6; y++) for (x = 0; x < pw; x += 8) { unsigned char *p = page + (size_t)y * G.bufStride + x * 4; b += p[0]; g += p[1]; r += p[2]; n++; }
    G.tintTop = ((r / n) << 16) | ((g / n) << 8) | (b / n);
    r = g = b = 0; n = 0;
    for (y = ph - 6; y < ph; y++) for (x = 0; x < pw; x += 8) { unsigned char *p = page + (size_t)y * G.bufStride + x * 4; b += p[0]; g += p[1]; r += p[2]; n++; }
    G.tintBot = ((r / n) << 16) | ((g / n) << 8) | (b / n);
}

/* the NAZMERTSdev wordmark, centred at cx, top edge y, given width */
static void draw_naz(cairo_t *cr, double cx, double y, double width, double alpha)
{
    cairo_surface_t *s = G.dark ? G.nazLight : G.nazDark;           /* white wordmark on dark, black on light */
    int iw; double sc;
    if (!s || cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) return;
    iw = cairo_image_surface_get_width(s); sc = width / iw;
    cairo_save(cr); cairo_translate(cr, cx - width / 2, y); cairo_scale(cr, sc, sc); cairo_set_source_surface(cr, s, 0, 0); cairo_paint_with_alpha(cr, alpha); cairo_restore(cr);
}

static void draw_start_page(cairo_t *cr, int w, int ph)
{
    int top = TOPH; double cy = top + ph * 0.34; double logo = ph * 0.34; if (logo > 200) logo = 200; if (logo < 90) logo = 90;
    cairo_pattern_t *bg = cairo_pattern_create_linear(0, top, 0, top + ph);
    if (G.dark) { cairo_pattern_add_color_stop_rgb(bg, 0, 0.09, 0.09, 0.09); cairo_pattern_add_color_stop_rgb(bg, 1, 0.03, 0.03, 0.03); }
    else { cairo_pattern_add_color_stop_rgb(bg, 0, 0.875, 0.90, 0.933); cairo_pattern_add_color_stop_rgb(bg, 0.55, 0.957, 0.965, 0.976); cairo_pattern_add_color_stop_rgb(bg, 1, 0.91, 0.93, 0.953); }
    cairo_set_source(cr, bg); cairo_rectangle(cr, 0, top, w, ph); cairo_fill(cr); cairo_pattern_destroy(bg);
    if (G.crab && cairo_surface_status(G.crab) == CAIRO_STATUS_SUCCESS) {
        double s = logo / 256.0; cairo_save(cr); cairo_translate(cr, w / 2.0 - logo / 2, cy - logo / 2); cairo_scale(cr, s, s); cairo_set_source_surface(cr, G.crab, 0, 0); cairo_paint(cr); cairo_restore(cr);
    }
    {
        double ts = logo * 0.32; font(cr, ts, 1); setc(cr, G.dark ? 0xf2f2f2 : 0x1d232b, 1);
        { cairo_text_extents_t e; cairo_text_extents(cr, "Meridien", &e); cairo_move_to(cr, w / 2.0 - e.x_advance / 2, cy + logo / 2 + ts * 1.05); cairo_show_text(cr, "Meridien"); }
        {
            double sw = w - 80 < 560 ? w - 80 : 560; double sy = cy + logo / 2 + ts * 1.05 + 30;
            G.rSearch.x = (int)(w / 2.0 - sw / 2); G.rSearch.y = (int)sy; G.rSearch.w = (int)sw; G.rSearch.h = 54;
            rrect(cr, G.rSearch.x + 0.5, G.rSearch.y + 0.5, G.rSearch.w - 1, G.rSearch.h - 1, 3);
            setc(cr, G.dark ? 0x0a0a0a : 0xffffff, G.dark ? 0.8 : 1); cairo_fill_preserve(cr);
            setc(cr, G.dark ? 0x9a9a9a : 0xb9c2cd, G.focus == FOCUS_SEARCH ? 1 : 0.8); cairo_set_line_width(cr, G.focus == FOCUS_SEARCH ? 2 : 1); cairo_stroke(cr);
            setc(cr, G.dark ? 0xbdbdbd : 0x5b6672, 1); cairo_set_line_width(cr, 2);
            cairo_arc(cr, G.rSearch.x + 28, G.rSearch.y + 26, 6, 0, 2 * M_PI); cairo_stroke(cr);
            cairo_move_to(cr, G.rSearch.x + 33, G.rSearch.y + 31); cairo_line_to(cr, G.rSearch.x + 39, G.rSearch.y + 37); cairo_stroke(cr);
            { Rect fr = { G.rSearch.x + 34, G.rSearch.y, G.rSearch.w - 34, G.rSearch.h };
              if (G.searchLen == 0 && G.focus != FOCUS_SEARCH) field_text(cr, &fr, "Search Google or type a web address", 35, 0, 0, 0, G.dark ? 0xbdbdbd : 0x66717d, 16, 1);
              else field_text(cr, &fr, G.searchText, G.searchLen, G.searchCaret, G.searchSelAll, G.focus == FOCUS_SEARCH, G.dark ? 0xf2f2f2 : 0x1d232b, 16, 0); }
        }
    }
    {   /* footer: "Meridien Web Browser made by" + the NAZMERTSdev wordmark, and a small black-and-white SanpOS mark at the very bottom */
        const char *msg = "Meridien Web Browser made by"; cairo_text_extents_t e; double lw = 104, gap = 8, total, x0, fy = top + ph - 60, minfy = G.rSearch.y + G.rSearch.h + 24;
        cairo_surface_t *sp = G.dark ? G.sanpLight : G.sanpDark;
        font(cr, 13, 0); setc(cr, G.dark ? 0xdcdcdc : 0x3b4652, 0.85); cairo_text_extents(cr, msg, &e);
        if (fy < minfy) fy = minfy;
        total = e.x_advance + gap + lw; x0 = w / 2.0 - total / 2;
        cairo_move_to(cr, x0, fy + 11); cairo_show_text(cr, msg);
        draw_naz(cr, x0 + e.x_advance + gap + lw / 2, fy + 1, lw, 0.8);
        if (sp && cairo_surface_status(sp) == CAIRO_STATUS_SUCCESS && fy + 30 < top + ph - 14 - 16) {
            double sw = 30, sc = sw / cairo_image_surface_get_width(sp);
            cairo_save(cr); cairo_translate(cr, w / 2.0 - sw / 2, top + ph - 14 - cairo_image_surface_get_height(sp) * sc); cairo_scale(cr, sc, sc);
            cairo_set_source_surface(cr, sp, 0, 0); cairo_paint_with_alpha(cr, 0.75); cairo_restore(cr);
        }
    }
}

static void toggle_inspect(void)
{
    if (!G.engineOk) return;
    G.inspect = !G.inspect; mrd_engine_inspect_set(G.inspect);
}

static void draw_menu(cairo_t *cr, int w)
{
    const double pw = 360; double x = w - pw - 12, y = TOPH + 4; double rowH = 38; double h = 18 + 28 + rowH * 4 + 20 + 30 + 4;
    unsigned fg = G.dark ? 0xe8e8e8 : 0x1d232b, panel = G.dark ? 0x1a1a1a : 0xf6f9fc, border = G.dark ? 0x777777 : 0x5a697d;
    int i; static const char *tn[3] = { "Light", "Dark", "Auto" };
    G.rPanel.x = (int)x; G.rPanel.y = (int)y; G.rPanel.w = (int)pw; G.rPanel.h = (int)h;
    cairo_save(cr); rrect(cr, x + 3, y + 8, pw, h, 4); setc(cr, 0x000000, 0.22); cairo_fill(cr); cairo_restore(cr);
    rrect(cr, x + 0.5, y + 0.5, pw - 1, h - 1, 4); setc(cr, panel, 0.96); cairo_fill_preserve(cr); setc(cr, border, 0.6); cairo_set_line_width(cr, 1); cairo_stroke(cr);
    font(cr, 11, 1); setc(cr, fg, 0.7); cairo_move_to(cr, x + 18, y + 24); cairo_show_text(cr, "SETTINGS");
    y += 34;
    font(cr, 14, 0); setc(cr, fg, 1); cairo_move_to(cr, x + 18, y + 24); cairo_show_text(cr, "Theme");
    for (i = 0; i < 3; i++) {
        Rect *r = &G.rTheme[i]; r->w = 60; r->h = 26; r->x = (int)(x + pw - 18 - 180 + i * 60); r->y = (int)(y + 6);
        cairo_rectangle(cr, r->x + 0.5, r->y + 0.5, r->w - 1, r->h - 1); setc(cr, i == G.theme ? (G.dark ? 0x4a4a4a : 0x2d3742) : (G.dark ? 0x2a2a2a : 0xffffff), i == G.theme ? 1 : 0.7); cairo_fill_preserve(cr);
        setc(cr, border, 0.6); cairo_stroke(cr);
        font(cr, 12, 1); setc(cr, i == G.theme ? 0xffffff : fg, 1);
        { cairo_text_extents_t e; cairo_text_extents(cr, tn[i], &e); cairo_move_to(cr, r->x + r->w / 2.0 - e.x_advance / 2, r->y + 18); cairo_show_text(cr, tn[i]); }
    }
    y += rowH;
    font(cr, 14, 0); setc(cr, fg, 1); cairo_move_to(cr, x + 18, y + 24); cairo_show_text(cr, "Zoom");
    G.rZout.x = (int)(x + pw - 18 - 128); G.rZout.y = (int)(y + 6); G.rZout.w = 34; G.rZout.h = 26;
    G.rZin.x = (int)(x + pw - 18 - 34); G.rZin.y = G.rZout.y; G.rZin.w = 34; G.rZin.h = 26;
    { Rect *rs[2] = { &G.rZout, &G.rZin }; const char *l[2] = { "-", "+" };
      for (i = 0; i < 2; i++) { cairo_rectangle(cr, rs[i]->x + 0.5, rs[i]->y + 0.5, rs[i]->w - 1, rs[i]->h - 1); setc(cr, G.dark ? 0x2a2a2a : 0xffffff, 0.7); cairo_fill_preserve(cr); setc(cr, border, 0.6); cairo_stroke(cr);
        font(cr, 16, 1); setc(cr, fg, 1); { cairo_text_extents_t e; cairo_text_extents(cr, l[i], &e); cairo_move_to(cr, rs[i]->x + rs[i]->w / 2.0 - e.x_advance / 2, rs[i]->y + 19); cairo_show_text(cr, l[i]); } }
      { char z[16]; cairo_text_extents_t e; snprintf(z, sizeof z, "%d%%", G.zoom); font(cr, 13, 1); setc(cr, fg, 1); cairo_text_extents(cr, z, &e);
        cairo_move_to(cr, G.rZout.x + 34 + (60 - e.x_advance) / 2, y + 24); cairo_show_text(cr, z); } }
    y += rowH;
    font(cr, 14, 0); setc(cr, fg, 1); cairo_move_to(cr, x + 18, y + 24); cairo_show_text(cr, "Magnifier");
    G.rMagOut.x = (int)(x + pw - 18 - 188); G.rMagOut.y = (int)(y + 6); G.rMagOut.w = 34; G.rMagOut.h = 26;
    G.rMagIn.x = (int)(x + pw - 18 - 94); G.rMagIn.y = G.rMagOut.y; G.rMagIn.w = 34; G.rMagIn.h = 26;
    G.rMagReset.x = (int)(x + pw - 18 - 54); G.rMagReset.y = G.rMagOut.y; G.rMagReset.w = 54; G.rMagReset.h = 26;
    { Rect *rs[3] = { &G.rMagOut, &G.rMagIn, &G.rMagReset }; const char *l[3] = { "-", "+", "Reset" };
      for (i = 0; i < 3; i++) { cairo_rectangle(cr, rs[i]->x + 0.5, rs[i]->y + 0.5, rs[i]->w - 1, rs[i]->h - 1); setc(cr, G.dark ? 0x2a2a2a : 0xffffff, 0.7); cairo_fill_preserve(cr); setc(cr, border, 0.6); cairo_stroke(cr);
        font(cr, i < 2 ? 16 : 12, 1); setc(cr, fg, 1); { cairo_text_extents_t e; cairo_text_extents(cr, l[i], &e); cairo_move_to(cr, rs[i]->x + rs[i]->w / 2.0 - e.x_advance / 2, rs[i]->y + 19); cairo_show_text(cr, l[i]); } }
      { char z[16]; cairo_text_extents_t e; snprintf(z, sizeof z, "%d%%", G.mag); font(cr, 13, 1); setc(cr, fg, 1); cairo_text_extents(cr, z, &e);
        cairo_move_to(cr, G.rMagOut.x + 34 + (60 - e.x_advance) / 2, y + 24); cairo_show_text(cr, z); } }
    y += rowH;
    setc(cr, border, 0.3); cairo_move_to(cr, x + 8, y + 4.5); cairo_line_to(cr, x + pw - 8, y + 4.5); cairo_stroke(cr);
    y += 10;
    G.rInspect.x = (int)x; G.rInspect.y = (int)y; G.rInspect.w = (int)pw; G.rInspect.h = 34;
    if (G.hover == HIT_INSPECT) { cairo_rectangle(cr, x + 4, y, pw - 8, 34); setc(cr, fg, 0.08); cairo_fill(cr); }
    font(cr, 14, 0); setc(cr, fg, 1); cairo_move_to(cr, x + 18, y + 23); cairo_show_text(cr, G.inspect ? "Stop inspecting  (Ctrl-Shift-I)" : "Inspect element  (Ctrl-Shift-I)");
    y += 34;
    G.rAbout.x = (int)x; G.rAbout.y = (int)y; G.rAbout.w = (int)pw; G.rAbout.h = 34;
    if (G.hover == HIT_ABOUT) { cairo_rectangle(cr, x + 4, y, pw - 8, 34); setc(cr, fg, 0.08); cairo_fill(cr); }
    font(cr, 14, 0); setc(cr, fg, 1); cairo_move_to(cr, x + 18, y + 23); cairo_show_text(cr, "About Meridien");
}

static void fmt_size(char *o, size_t n, long long b)
{
    if (b < 0) { snprintf(o, n, "unknown size"); return; }
    if (b < 1024) snprintf(o, n, "%lld B", b);
    else if (b < 1024 * 1024) snprintf(o, n, "%.0f KB", b / 1024.0);
    else if (b < 1024LL * 1024 * 1024) snprintf(o, n, "%.1f MB", b / 1048576.0);
    else snprintf(o, n, "%.2f GB", b / 1073741824.0);
}
static void draw_downloads(cairo_t *cr, int w)
{
    const double pw = 420, rowH = 58; double x = w - pw - 12, y = TOPH + 4, h; int n = mrd_engine_download_count(), shown = n > 7 ? 7 : n, i;
    unsigned fg = G.dark ? 0xe8e8e8 : 0x1d232b, panel = G.dark ? 0x1a1a1a : 0xf6f9fc, border = G.dark ? 0x777777 : 0x5a697d;
    h = 40 + (shown ? rowH * shown : 56) + 8;
    G.rDlPanel.x = (int)x; G.rDlPanel.y = (int)y; G.rDlPanel.w = (int)pw; G.rDlPanel.h = (int)h;
    cairo_save(cr); rrect(cr, x + 3, y + 8, pw, h, 4); setc(cr, 0x000000, 0.22); cairo_fill(cr); cairo_restore(cr);
    rrect(cr, x + 0.5, y + 0.5, pw - 1, h - 1, 4); setc(cr, panel, 0.96); cairo_fill_preserve(cr); setc(cr, border, 0.6); cairo_set_line_width(cr, 1); cairo_stroke(cr);
    font(cr, 11, 1); setc(cr, fg, 0.7); cairo_move_to(cr, x + 18, y + 24); cairo_show_text(cr, "DOWNLOADS");
    if (!shown) { font(cr, 14, 0); setc(cr, fg, 0.7); cairo_move_to(cr, x + 18, y + 40 + 32); cairo_show_text(cr, "Nothing downloaded yet."); return; }
    for (i = 0; i < shown; i++) {
        char nm[160], a[40], b[40], line[120]; long long got = 0, total = -1; int st = mrd_engine_download_item(n - 1 - i, nm, sizeof nm, &got, &total);
        double ry = y + 40 + i * rowH, bw = pw - 36;
        font(cr, 14, 1); setc(cr, fg, 1); cairo_save(cr); cairo_rectangle(cr, x + 18, ry, bw, 22); cairo_clip(cr); cairo_move_to(cr, x + 18, ry + 16); cairo_show_text(cr, nm[0] ? nm : "Download"); cairo_restore(cr);
        fmt_size(a, sizeof a, got); fmt_size(b, sizeof b, total);
        if (st == 1) { if (total > 0) snprintf(line, sizeof line, "Downloading  %d%%  -  %s of %s", (int)(got * 100 / total), a, b); else snprintf(line, sizeof line, "Downloading  -  %s", a); }
        else if (st == 2) snprintf(line, sizeof line, "Saved to SYS:Downloads  -  %s", a);
        else snprintf(line, sizeof line, "Download failed");
        font(cr, 12, 0); setc(cr, st == 3 ? 0xd9534f : fg, st == 3 ? 1 : 0.75); cairo_move_to(cr, x + 18, ry + 36); cairo_show_text(cr, line);
        cairo_rectangle(cr, x + 18, ry + 44, bw, 3); setc(cr, fg, 0.15); cairo_fill(cr);
        if (st == 1 && total > 0) { cairo_rectangle(cr, x + 18, ry + 44, bw * (double)got / (double)total, 3); setc(cr, 0x35c4b5, 1); cairo_fill(cr); }
        else if (st == 1) { double ph = (double)((int)((got / 8192) % 20)) / 20.0; cairo_rectangle(cr, x + 18 + (bw - 60) * ph, ry + 44, 60, 3); setc(cr, 0x35c4b5, 1); cairo_fill(cr); }
        else if (st == 2) { cairo_rectangle(cr, x + 18, ry + 44, bw, 3); setc(cr, 0x35c4b5, 0.9); cairo_fill(cr); }
        if (i + 1 < shown) { setc(cr, border, 0.25); cairo_move_to(cr, x + 12, ry + rowH - 3.5); cairo_line_to(cr, x + pw - 12, ry + rowH - 3.5); cairo_set_line_width(cr, 1); cairo_stroke(cr); }
    }
}

static void draw_inspector(cairo_t *cr, int w, int h)
{
    const double ph = 200; double x = 0, y = h - STATH - ph; unsigned fg = G.dark ? 0xe8e8e8 : 0x1d232b, panel = G.dark ? 0x141414 : 0xf6f9fc, border = G.dark ? 0x777777 : 0x5a697d;
    char info[3000], *p, *e; int row = 0;
    G.rInspPanel.x = (int)x; G.rInspPanel.y = (int)y; G.rInspPanel.w = w; G.rInspPanel.h = (int)ph;
    cairo_rectangle(cr, x, y, w, ph); setc(cr, panel, 0.95); cairo_fill(cr);
    setc(cr, border, 0.6); cairo_set_line_width(cr, 1); cairo_move_to(cr, 0, y + 0.5); cairo_line_to(cr, w, y + 0.5); cairo_stroke(cr);
    font(cr, 11, 1); setc(cr, 0x35c4b5, 1); cairo_move_to(cr, 16, y + 22); cairo_show_text(cr, "INSPECT");
    font(cr, 12, 0); setc(cr, fg, 0.65); cairo_move_to(cr, 92, y + 22); cairo_show_text(cr, "Hover to highlight, click to select an element.  Ctrl-Shift-I closes.");
    mrd_engine_inspect_info(info, sizeof info);
    if (!info[0]) { font(cr, 13, 0); setc(cr, fg, 0.6); cairo_move_to(cr, 16, y + 58); cairo_show_text(cr, "No element selected yet."); return; }
    for (p = info; *p && row < 8; p = e + 1, row++) {
        char line[512]; size_t n; e = strchr(p, '\n'); if (!e) e = p + strlen(p);
        n = (size_t)(e - p); if (n > sizeof line - 1) n = sizeof line - 1; memcpy(line, p, n); line[n] = 0;
        font(cr, 12, row == 0 ? 1 : 0); setc(cr, row == 0 ? 0x35c4b5 : fg, row == 0 ? 1 : 0.9);
        cairo_save(cr); cairo_rectangle(cr, 16, y + 34 + row * 20, w - 32, 20); cairo_clip(cr); cairo_move_to(cr, 16, y + 50 + row * 20); cairo_show_text(cr, line); cairo_restore(cr);
        if (!*e) break;
    }
}

static void draw_about(cairo_t *cr, int w, int h)
{
    double bw = 460, bh = 330, x = (w - bw) / 2, y = (h - bh) / 2; unsigned fg = G.dark ? 0xf2f2f2 : 0x1d232b;
    cairo_rectangle(cr, 0, 0, w, h); setc(cr, 0x000000, 0.35); cairo_fill(cr);
    rrect(cr, x, y, bw, bh, 4); setc(cr, G.dark ? 0x1a1a1a : 0xf6f9fc, 0.97); cairo_fill_preserve(cr); setc(cr, G.dark ? 0x777777 : 0x5a697d, 0.6); cairo_set_line_width(cr, 1); cairo_stroke(cr);
    if (G.crab && cairo_surface_status(G.crab) == CAIRO_STATUS_SUCCESS) { cairo_save(cr); cairo_translate(cr, w / 2.0 - 48, y + 22); cairo_scale(cr, 96 / 256.0, 96 / 256.0); cairo_set_source_surface(cr, G.crab, 0, 0); cairo_paint(cr); cairo_restore(cr); }
    {
        cairo_text_extents_t e; const char *l1 = "Meridien Web Browser", *l2 = "Pages are drawn by WebKit, ported to SanpOS.", *l3 = "Made together with Claude (Anthropic) by";
        font(cr, 24, 1); setc(cr, fg, 1); cairo_text_extents(cr, l1, &e); cairo_move_to(cr, w / 2.0 - e.x_advance / 2, y + 156); cairo_show_text(cr, l1);
        font(cr, 14, 0); setc(cr, fg, 0.85); cairo_text_extents(cr, l2, &e); cairo_move_to(cr, w / 2.0 - e.x_advance / 2, y + 196); cairo_show_text(cr, l2);
        cairo_text_extents(cr, l3, &e); cairo_move_to(cr, w / 2.0 - e.x_advance / 2, y + 222); cairo_show_text(cr, l3);
        draw_naz(cr, w / 2.0, y + 236, 230, 1.0);
    }
    G.rAboutClose.x = (int)(w / 2.0 - 50); G.rAboutClose.y = (int)(y + bh - 56); G.rAboutClose.w = 100; G.rAboutClose.h = 34;
    rrect(cr, G.rAboutClose.x + 0.5, G.rAboutClose.y + 0.5, 99, 33, 3); setc(cr, 0x2d3742, 1); cairo_fill(cr);
    { cairo_text_extents_t e; font(cr, 14, 1); setc(cr, 0xffffff, 1); cairo_text_extents(cr, "Close", &e); cairo_move_to(cr, w / 2.0 - e.x_advance / 2, G.rAboutClose.y + 22); cairo_show_text(cr, "Close"); }
}

/* The engine reports address, title and load state; the interface follows it. */
extern void sanpTrace(const char*);
static long long ui_now_ms(void) { struct timeval tv; gettimeofday(&tv, NULL); return (long long)tv.tv_sec * 1000 + tv.tv_usec / 1000; }

static void poll_engine(void)
{
    sanpTrace("UI poll_engine enter");
    char url[1024], title[96], err[240]; int cb = 0, cf = 0, st;
    if (G.engineOk) {
        char dn[160]; int pct = -1, ds = mrd_engine_download_status(dn, sizeof dn, &pct);
        if ((ds == 1) != G.dlBusy) { G.dlBusy = (ds == 1); busy(G.loading || G.dlBusy); }
        if (ds == 1) { if (pct >= 0) snprintf(G.status, sizeof G.status, "Downloading %s - %d%%", dn, pct); else snprintf(G.status, sizeof G.status, "Downloading %s", dn); }
        else if (ds != G.dlLast) { if (ds == 2) snprintf(G.status, sizeof G.status, "Saved %s to SYS:Downloads", dn); else if (ds == 3) snprintf(G.status, sizeof G.status, "Download failed"); }
        G.dlLast = ds;
    }
    if (G.engineOk) {
        char nu[1100];
        if (mrd_engine_pending_tab(nu, sizeof nu)) { new_tab_blank(); navigate(nu); }
    }
    if (!G.engineOk || G.startPage) return;
    st = mrd_engine_status(url, sizeof url, title, sizeof title, err, sizeof err, &cb, &cf);
    sanpTrace("UI poll_engine got status");
    G.canBack = cb; G.canFwd = cf;
    if (url[0] && G.focus != FOCUS_ADDR) { strncpy(G.url, url, sizeof G.url - 1); G.url[sizeof G.url - 1] = 0; }
    if (title[0]) strcpy(G.title, title); else if (st == 1 && url[0]) { strncpy(G.title, url, sizeof G.title - 1); G.title[sizeof G.title - 1] = 0; }
    G.fail = (st == 2);
    if (G.fail) { strncpy(G.err, err, sizeof G.err - 1); G.err[sizeof G.err - 1] = 0; G.errKind = mrd_engine_error_kind(); }
    sanpTrace("UI poll_engine before busy");
    if ((st == 1) != G.loading) { G.loading = (st == 1); busy(G.loading || G.dlBusy); }
    sanpTrace("UI poll_engine done");
}

static const char *const err_title[23] = {
    "This connection isn't secure.", "This connection is blocked.", "Bad request.", "Sign-in required.", "Access forbidden.", "Page not found.", "This page is gone.", "Too many requests.",
    "The server had an error.", "Bad gateway.", "Service unavailable.", "Gateway timed out.", "This page crashed.", "Dangerous site blocked.", "Download failed.", "This page isn't responding.",
    "Invalid address.", "Out of memory.", "Too many redirects.", "The server took too long.", "Secure connection failed.", "Can't reach this server.", "Can't display this file." };
static const char *const err_text[23] = {
    "The site's security certificate can't be trusted.", "A proxy or firewall stopped the request.", "The server couldn't understand the request.", "You need to log in to see this page.",
    "You don't have permission to open this page.", "The site is there, but this page isn't.", "It was removed and won't be coming back.", "Slow down and try again in a little while.",
    "It's a problem on the site's side, not yours.", "A server between you and the site sent a bad reply.", "The site is overloaded or down for maintenance.", "A server upstream took too long to answer.",
    "Reload it to try again.", "This address is known to cause harm.", "The file couldn't be saved. Check space and connection.", "A script is stuck. Wait, or close the tab.",
    "Check the address for typing mistakes.", "This page is too big for the memory available.", "This page keeps sending you in circles.", "It did not respond in time. Try again in a moment.",
    "Meridien and the site couldn't agree on encryption.", "The site refused or dropped the connection.", "Meridien doesn't know this file type yet." };

static void draw_error_page(cairo_t *cr, int w, int ph)
{
    int top = TOPH, k = G.errKind; double cx = w / 2.0, aw = w * 0.8, cy, ah; cairo_text_extents_t e;
    unsigned fg = G.dark ? 0xe8e8e8 : 0x2d3742;
    if (k < 0 || k > 22) k = 21;
    setc(cr, G.dark ? 0x0d0d0d : 0xf4f6f9, 1); cairo_rectangle(cr, 0, top, w, ph); cairo_fill(cr);
    if (aw > 520) aw = 520; if (aw < 240) aw = 240;
    ah = aw * 195.0 / 600.0; cy = top + ph * 0.5 - (ah + 150) / 2; if (cy < top + 10) cy = top + 10;
    if (G.errsheet && cairo_surface_status(G.errsheet) == CAIRO_STATUS_SUCCESS) {
        double sc = aw / 600.0;
        cairo_save(cr); cairo_translate(cr, cx - aw / 2, cy); rrect(cr, 0, 0, aw, ah, 4); cairo_clip(cr);
        cairo_scale(cr, sc, sc); cairo_set_source_surface(cr, G.errsheet, -(k % 4) * 600.0, -(k / 4) * 195.0); cairo_paint(cr); cairo_restore(cr);
    }
    cy += ah + 34;
    font(cr, 26, 1); setc(cr, fg, 1); cairo_text_extents(cr, err_title[k], &e); cairo_move_to(cr, cx - e.x_advance / 2, cy); cairo_show_text(cr, err_title[k]);
    font(cr, 14, 0); setc(cr, fg, 0.8); cairo_text_extents(cr, err_text[k], &e); cairo_move_to(cr, cx - e.x_advance / 2, cy + 30); cairo_show_text(cr, err_text[k]);
    font(cr, 13, 0); setc(cr, fg, 0.6); cairo_text_extents(cr, G.url, &e); cairo_move_to(cr, cx - e.x_advance / 2, cy + 58); cairo_show_text(cr, G.url);
    cairo_text_extents(cr, G.err, &e); cairo_move_to(cr, cx - e.x_advance / 2, cy + 82); cairo_show_text(cr, G.err);
}

/* the card that appears in the middle of the window when a download starts */
static void draw_download_anim(cairo_t *cr, int w, int h)
{
    char name[160], shown[64]; int pct = -1, st, t = mrd_engine_download_anim(), i, n;
    double a, k, sc, cx = w / 2.0, cy = h / 2.0, cw = 310, ch = 178, ry = -34, p, e, yoff, aa; cairo_text_extents_t ex; cairo_pattern_t *gr;
    if (t < 0) return;
    st = mrd_engine_download_status(name, sizeof name, &pct);
    a = t < 220 ? t / 220.0 : 1.0; if (t > 2250) a *= (2650 - t) / 400.0; if (a < 0) a = 0;
    k = t < 280 ? t / 280.0 : 1.0; sc = 0.88 + 0.12 * (1 - (1 - k) * (1 - k));
    cairo_save(cr); cairo_translate(cr, cx, cy); cairo_scale(cr, sc, sc);
    for (i = 8; i >= 1; i--) { rrect(cr, -cw / 2 - i, -ch / 2 - i + 8, cw + 2 * i, ch + 2 * i, 4 + i); setc(cr, 0x000000, 0.045 * a); cairo_fill(cr); }
    rrect(cr, -cw / 2, -ch / 2, cw, ch, 4);
    gr = cairo_pattern_create_linear(0, -ch / 2, 0, ch / 2);
    cairo_pattern_add_color_stop_rgba(gr, 0, 0.26, 0.28, 0.33, 0.80 * a); cairo_pattern_add_color_stop_rgba(gr, 1, 0.07, 0.08, 0.10, 0.90 * a);
    cairo_set_source(cr, gr); cairo_fill_preserve(cr); cairo_pattern_destroy(gr);
    setc(cr, 0xffffff, 0.22 * a); cairo_set_line_width(cr, 1); cairo_stroke(cr);
    setc(cr, 0xffffff, 0.30 * a); cairo_move_to(cr, -cw / 2 + 5, -ch / 2 + 1.5); cairo_line_to(cr, cw / 2 - 5, -ch / 2 + 1.5); cairo_stroke(cr);
    /* ripples */
    for (i = 0; i < 2; i++) {
        p = fmod((t + i * 600) / 1200.0, 1.0);
        cairo_arc(cr, 0, ry, 30 + p * 40, 0, 2 * M_PI); setc(cr, 0x5fd1c4, (1 - p) * 0.35 * a); cairo_set_line_width(cr, 2); cairo_stroke(cr);
    }
    cairo_arc(cr, 0, ry, 30, 0, 2 * M_PI); setc(cr, 0xffffff, 0.16 * a); cairo_set_line_width(cr, 3.5); cairo_stroke(cr);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    if (st == 2) { cairo_arc(cr, 0, ry, 30, 0, 2 * M_PI); setc(cr, 0x5fd1c4, a); cairo_set_line_width(cr, 3.5); cairo_stroke(cr); }
    else if (pct >= 0) { cairo_arc(cr, 0, ry, 30, -M_PI / 2, -M_PI / 2 + pct * M_PI / 50.0); setc(cr, 0x5fd1c4, a); cairo_set_line_width(cr, 3.5); cairo_stroke(cr); }
    else { double r0 = t / 450.0; cairo_arc(cr, 0, ry, 30, r0, r0 + 1.6); setc(cr, 0x5fd1c4, a); cairo_set_line_width(cr, 3.5); cairo_stroke(cr); }
    setc(cr, 0xffffff, a); cairo_set_line_width(cr, 2.6);
    if (st == 2) { cairo_move_to(cr, -10, ry + 1); cairo_line_to(cr, -3, ry + 8); cairo_line_to(cr, 11, ry - 8); cairo_stroke(cr); }
    else {
        p = fmod(t / 800.0, 1.0); e = 1 - (1 - p) * (1 - p); yoff = -12 + 17 * e; aa = p < 0.75 ? 1.0 : (1 - p) / 0.25; setc(cr, 0xffffff, a * aa);
        cairo_move_to(cr, 0, ry + yoff - 10); cairo_line_to(cr, 0, ry + yoff + 7); cairo_stroke(cr);
        cairo_move_to(cr, -7, ry + yoff); cairo_line_to(cr, 0, ry + yoff + 8); cairo_line_to(cr, 7, ry + yoff); cairo_stroke(cr);
        setc(cr, 0xffffff, a); cairo_move_to(cr, -12, ry + 11); cairo_line_to(cr, -12, ry + 17); cairo_line_to(cr, 12, ry + 17); cairo_line_to(cr, 12, ry + 11); cairo_stroke(cr);
    }
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    font(cr, 16, 1); setc(cr, 0xffffff, a);
    { const char *head = st == 2 ? "Saved to Downloads" : st == 3 ? "Download failed" : "Downloading"; cairo_text_extents(cr, head, &ex); cairo_move_to(cr, -ex.x_advance / 2, 36); cairo_show_text(cr, head); }
    n = (int)strlen(name); if (n > 38) { memcpy(shown, name, 35); strcpy(shown + 35, "..."); } else strcpy(shown, name);
    font(cr, 12, 0); setc(cr, 0xd6dae0, 0.85 * a); cairo_text_extents(cr, shown, &ex); cairo_move_to(cr, -ex.x_advance / 2, 58); cairo_show_text(cr, shown);
    cairo_restore(cr);
}

static void mag_clamp(void);
static void draw_all(int w, int h)
{
    cairo_t *cr; int pw = w, ph = h - TOPP - STATP, lw, lh, lph; unsigned base, fg, barTop, barBot;
    if (w < 100 || ph < 40) return;
    lw = (int)(w / UIS + 0.999); lh = (int)(h / UIS + 0.999); lph = (int)(ph / UIS + 0.999);
    if (!G.surf || G.sw != w || G.sh != h) {
        if (G.surf) cairo_surface_destroy(G.surf);
        G.surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h); G.sw = w; G.sh = h;
        G.buf = cairo_image_surface_get_data(G.surf); G.bufStride = cairo_image_surface_get_stride(G.surf);
        if (G.engineOk && (pw != G.pw || ph != G.ph)) { mrd_engine_resize(pw, ph); G.pw = pw; G.ph = ph; }
    }
    update_theme();
    cr = cairo_create(G.surf);
    fg = G.dark ? 0xe8e8e8 : 0x2d3742;
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_GRAY);
    /* the page first: the bars are tinted by what is at its edges */
    if (G.startPage || G.fail) {
        cairo_save(cr); cairo_rectangle(cr, 0, TOPP, w, ph); cairo_clip(cr); cairo_scale(cr, UIS, UIS);
        if (G.startPage) draw_start_page(cr, lw, lph); else draw_error_page(cr, lw, lph);
        cairo_restore(cr);
    }
    else { if (!mrd_engine_copy_frame(G.buf + (size_t)TOPP * G.bufStride, G.bufStride, pw, ph)) { setc(cr, G.dark ? 0x0d0d0d : 0xffffff, 1); cairo_rectangle(cr, 0, TOPP, w, ph); cairo_fill(cr); } }
    cairo_surface_flush(G.surf); cairo_surface_mark_dirty(G.surf);
    { static int pm = -1, px = -1, py = -1; int m = (G.startPage || G.fail) ? 100 : G.mag; mag_clamp();
      int mx = m > 100 ? G.magX : 0, my = m > 100 ? G.magY : 0;
      if (m != pm || mx != px || my != py) { pm = m; px = mx; py = my; mrd_engine_set_magnifier(m, mx, my); } }
    sample_edges(pw, ph);
    cairo_scale(cr, UIS, UIS); w = lw; h = lh;
    base = G.dark ? 0x1a1a1a : 0xecf1f7;
    barTop = mix(base, G.tintTop, G.dark ? 0.35 : 0.5); barBot = mix(base, G.tintBot, G.dark ? 0.35 : 0.5);
    /* top bars */
    setc(cr, barTop, 1); cairo_rectangle(cr, 0, 0, w, TOPH); cairo_fill(cr);
    setc(cr, G.dark ? 0x000000 : 0xffffff, G.dark ? 0.2 : 0.35); cairo_rectangle(cr, 0, TABH, w, TBH); cairo_fill(cr);
    setc(cr, fg, 0.3); cairo_set_line_width(cr, 1); cairo_move_to(cr, 0, TOPH - 0.5); cairo_line_to(cr, w, TOPH - 0.5); cairo_stroke(cr);
    /* the tabs */
    {
        int n = ntabs, i; double avail = w - 10 - 44, tw = avail / n;
        if (tw > 230) tw = 230; if (tw < 90) tw = 90;
        tabW = tw;
        for (i = 0; i < n; i++) {
            Rect *r = &rTabs[i]; int act = (i == curtab); char tt[96]; const char *title;
            r->x = (int)(10 + i * (tw + 2)); r->y = 4; r->w = (int)tw; r->h = TABH - 4;
            rTabX[i].x = r->x + r->w - 22; rTabX[i].y = r->y + 2; rTabX[i].w = 18; rTabX[i].h = r->h - 4;
            cairo_rectangle(cr, r->x + 0.5, r->y + 0.5, r->w - 1, r->h);
            if (act) setc(cr, G.dark ? 0x3a3a3a : 0xffffff, G.dark ? 0.7 : 0.78); else setc(cr, G.dark ? 0x000000 : 0xffffff, G.dark ? 0.25 : 0.3);
            cairo_fill_preserve(cr); setc(cr, fg, 0.3); cairo_stroke(cr);
            { unsigned char ic[1024]; int has = (!(act ? G.startPage : TAB[i].startPage)) && mrd_engine_tab_icon(i, ic);
              if (has) { cairo_surface_t *is = cairo_image_surface_create_for_data(ic, CAIRO_FORMAT_ARGB32, 16, 16, 64); cairo_set_source_surface(cr, is, r->x + 8, r->y + 7); cairo_paint(cr); cairo_surface_destroy(is); }
              else if (G.crab && cairo_surface_status(G.crab) == CAIRO_STATUS_SUCCESS) { cairo_save(cr); cairo_translate(cr, r->x + 8, r->y + 7); cairo_scale(cr, 16 / 256.0, 16 / 256.0); cairo_set_source_surface(cr, G.crab, 0, 0); cairo_paint(cr); cairo_restore(cr); } }
            if (act) title = G.startPage ? "New tab" : G.title;
            else if (TAB[i].startPage) title = "New tab";
            else { tt[0] = 0; mrd_engine_tab_info(i, tt, sizeof tt, NULL, 0); title = tt[0] ? tt : TAB[i].title; }
            font(cr, 12, act); setc(cr, G.dark ? 0xf2f2f2 : 0x1d232b, act ? 1 : 0.75); text(cr, r->x + 30, r->y + 19, title, r->w - 54);
            setc(cr, fg, (G.hover == 300 + i) ? 1 : 0.55); cairo_set_line_width(cr, 1.4);
            { double cx = rTabX[i].x + 9, cy = rTabX[i].y + rTabX[i].h / 2.0;
              cairo_move_to(cr, cx - 3.5, cy - 3.5); cairo_line_to(cr, cx + 3.5, cy + 3.5); cairo_move_to(cr, cx + 3.5, cy - 3.5); cairo_line_to(cr, cx - 3.5, cy + 3.5); cairo_stroke(cr); }
        }
        rNew.x = (int)(10 + n * (tw + 2) + 4); rNew.y = 5; rNew.w = 24; rNew.h = TABH - 6;
        setc(cr, fg, (G.hover == HIT_NEWTAB) ? 1 : 0.7); cairo_set_line_width(cr, 1.6);
        cairo_move_to(cr, rNew.x + 6, rNew.y + rNew.h / 2.0); cairo_line_to(cr, rNew.x + 18, rNew.y + rNew.h / 2.0);
        cairo_move_to(cr, rNew.x + 12, rNew.y + rNew.h / 2.0 - 6); cairo_line_to(cr, rNew.x + 12, rNew.y + rNew.h / 2.0 + 6); cairo_stroke(cr);
    }
    /* toolbar */
    G.rBack.x = 12; G.rFwd.x = 54; G.rReload.x = 96; G.rBack.y = G.rFwd.y = G.rReload.y = TABH + 8; G.rBack.w = G.rFwd.w = G.rReload.w = BTNW; G.rBack.h = G.rFwd.h = G.rReload.h = BTNH;
    G.rMenu.x = w - 12 - BTNW; G.rShield.x = G.rMenu.x - 8 - BTNW; G.rMenu.y = G.rShield.y = TABH + 8; G.rMenu.w = G.rShield.w = BTNW; G.rMenu.h = G.rShield.h = BTNH;
    G.rAddr.x = 138; G.rAddr.y = TABH + 8; G.rDl.x = G.rShield.x - 8 - BTNW; G.rDl.y = TABH + 8; G.rDl.w = BTNW; G.rDl.h = BTNH; G.rAddr.w = G.rDl.x - 8 - 138; G.rAddr.h = BTNH;
    button(cr, &G.rBack, 0, G.canBack, fg, 0xffffff, 0); button(cr, &G.rFwd, 1, G.canFwd, fg, 0xffffff, 0); button(cr, &G.rReload, 2, 1, fg, 0xffffff, 0);
    button(cr, &G.rDl, 5, 1, fg, 0xffffff, G.dlOpen); if (G.dlBusy) { setc(cr, 0x35c4b5, 1); cairo_arc(cr, G.rDl.x + G.rDl.w - 7, G.rDl.y + 7, 3.5, 0, 6.2832); cairo_fill(cr); }
    button(cr, &G.rShield, 3, 0, fg, 0xffffff, 0); button(cr, &G.rMenu, 4, 1, fg, 0xffffff, G.menuOpen);
    rrect(cr, G.rAddr.x + 0.5, G.rAddr.y + 0.5, G.rAddr.w - 1, G.rAddr.h - 1, 3); setc(cr, G.dark ? 0x050505 : 0xffffff, G.dark ? 0.6 : 0.88); cairo_fill_preserve(cr);
    setc(cr, fg, G.focus == FOCUS_ADDR ? 0.9 : 0.4); cairo_set_line_width(cr, G.focus == FOCUS_ADDR ? 2 : 1); cairo_stroke(cr);
    if (G.focus == FOCUS_ADDR) field_text(cr, &G.rAddr, G.ed, G.edLen, G.edCaret, G.edSelAll, 1, G.dark ? 0xf2f2f2 : 0x1d232b, 13, 0);
    else if (G.url[0]) field_text(cr, &G.rAddr, G.url, (int)strlen(G.url), 0, 0, 0, G.dark ? 0xdcdcdc : 0x3b4652, 13, 0);
    else field_text(cr, &G.rAddr, "Search or enter address", 23, 0, 0, 0, G.dark ? 0xdcdcdc : 0x4d5864, 13, 1);
    /* status bar */
    setc(cr, barBot, 1); cairo_rectangle(cr, 0, h - STATH, w, STATH); cairo_fill(cr);
    setc(cr, fg, 0.3); cairo_move_to(cr, 0, h - STATH + 0.5); cairo_line_to(cr, w, h - STATH + 0.5); cairo_stroke(cr);
    font(cr, 12, 0); setc(cr, fg, 1); text(cr, 14, h - 8, G.loading ? "Loading..." : G.status, w - 200);
    { char z[32]; cairo_text_extents_t e; if (G.mag > 100) snprintf(z, sizeof z, "Zoom %d%%   Magnifier %d%%", G.zoom, G.mag); else snprintf(z, sizeof z, "Zoom %d%%", G.zoom); cairo_text_extents(cr, z, &e); cairo_move_to(cr, w - 14 - e.x_advance, h - 8); cairo_show_text(cr, z); }
    if (G.menuOpen) draw_menu(cr, w);
    if (G.inspect) draw_inspector(cr, w, h);
    if (G.dlOpen) draw_downloads(cr, w);
    if (G.aboutOpen) draw_about(cr, w, h);
    draw_download_anim(cr, w, h);
    cairo_destroy(cr); cairo_surface_flush(G.surf);
}

/* ---------------------------------------------------------------- the Zune class */
static void paint(Object *obj)
{
    int w = _mwidth(obj), h = _mheight(obj);
    if (w < 100 || h < TOPP + STATP + 40) return;
    mrd_engine_lock(); draw_all(w, h); mrd_engine_unlock();
    if (G.surf) WritePixelArray(G.buf, 0, 0, G.bufStride, _rp(obj), _mleft(obj), _mtop(obj), w, h, RECTFMT_BGRA32);
}
static void redraw(void) { if (G.view) MUI_Redraw(G.view, MADF_DRAWOBJECT); }

static int hit(int x, int y)
{
    if (G.aboutOpen) return inr(&G.rAboutClose, x, y) ? HIT_ABOUTCLOSE : HIT_NONE;
    if (G.menuOpen && inr(&G.rPanel, x, y)) {
        int i; for (i = 0; i < 3; i++) if (inr(&G.rTheme[i], x, y)) return HIT_THEME0 + i;
        if (inr(&G.rZout, x, y)) return HIT_ZOUT; if (inr(&G.rZin, x, y)) return HIT_ZIN; if (inr(&G.rMagOut, x, y)) return HIT_MOUT; if (inr(&G.rMagIn, x, y)) return HIT_MIN; if (inr(&G.rMagReset, x, y)) return HIT_MRESET; if (inr(&G.rAbout, x, y)) return HIT_ABOUT; if (inr(&G.rInspect, x, y)) return HIT_INSPECT;
        return HIT_NONE + 100;                        /* inside the panel, on nothing */
    }
    if (G.dlOpen && inr(&G.rDlPanel, x, y)) return HIT_NONE + 100;
    if (inr(&G.rDl, x, y)) return HIT_DOWNLOADS;
    if (inr(&G.rMenu, x, y)) return HIT_MENU; if (inr(&G.rAddr, x, y)) return HIT_ADDR; if (inr(&G.rReload, x, y)) return HIT_RELOAD;
    if (inr(&G.rBack, x, y)) return HIT_BACK; if (inr(&G.rFwd, x, y)) return HIT_FWD; if (inr(&G.rShield, x, y)) return HIT_SHIELD;
    { int i; for (i = 0; i < ntabs; i++) { if (inr(&rTabX[i], x, y)) return 300 + i; if (inr(&rTabs[i], x, y)) return 200 + i; } }
    if (inr(&rNew, x, y)) return HIT_NEWTAB;
    if (G.startPage && inr(&G.rSearch, x, y)) return HIT_SEARCH;
    return HIT_NONE;
}
static void set_zoom(int z) { if (z < 30) z = 30; if (z > 300) z = 300; G.zoom = z; mrd_engine_zoom(z); }
/* ---- magnifier: looks closer at the rendered page like a magnifying glass; page zoom above re-lays the page out instead */
static void mag_clamp(void)
{
    int pw = G.sw, ph = G.sh - TOPP - STATP, mx, my;
    if (G.mag < 100) G.mag = 100; if (G.mag > 800) G.mag = 800;
    mx = pw - pw * 100 / G.mag; my = ph - ph * 100 / G.mag;
    if (G.magX > mx) G.magX = mx; if (G.magY > my) G.magY = my;
    if (G.magX < 0) G.magX = 0; if (G.magY < 0) G.magY = 0;
}
static void mag_set(int m, int ax, int ay)        /* keeps the page point under (ax, ay) where it is */
{
    double px = G.magX + ax * 100.0 / G.mag, py = G.magY + ay * 100.0 / G.mag;
    if (m < 100) m = 100; if (m > 800) m = 800;
    G.mag = m; G.magX = (int)(px - ax * 100.0 / m); G.magY = (int)(py - ay * 100.0 / m);
    mag_clamp();
}
static int mag_step(int m, int dir) { static const int st[] = { 100, 125, 150, 200, 300, 400, 600, 800 }; int i; if (dir > 0) { for (i = 0; i < 8; i++) if (st[i] > m) return st[i]; return 800; } for (i = 7; i >= 0; i--) if (st[i] < m) return st[i]; return 100; }
static void page_mouse(int t, int x, int yy)
{
    if (G.mag > 100) { x = G.magX + x * 100 / G.mag; yy = G.magY + yy * 100 / G.mag; }
    mrd_engine_mouse(t, x, yy);
}

static int lastMX, lastMY;
static void on_key(struct IntuiMessage *im)
{
    static int ctrlDown;
    UWORD code = im->Code; UWORD q = im->Qualifier;
    if ((code & ~IECODE_UP_PREFIX) == 0x63) { ctrlDown = (code & IECODE_UP_PREFIX) ? 0 : 1; return; }       /* the Control key itself */
    if (code & IECODE_UP_PREFIX) return;
    if (ctrlDown) q |= IEQUALIFIER_CONTROL;
    if (code == RAWKEY_NM_WHEEL_UP || code == RAWKEY_NM_WHEEL_DOWN) {
        if ((q & IEQUALIFIER_CONTROL) && !G.startPage && !G.fail && !G.menuOpen && !G.aboutOpen) {       /* Ctrl + wheel: magnifier around the pointer */
            int ay = lastMY - TOPP; if (ay < 0) ay = 0;
            mag_set(mag_step(G.mag, code == RAWKEY_NM_WHEEL_UP ? 1 : -1), lastMX, ay); redraw(); return;
        }
        if (!G.startPage && !G.menuOpen && !G.aboutOpen) mrd_engine_scroll(0, code == RAWKEY_NM_WHEEL_UP ? -60 : 60);
        return;
    }
    if (G.mag > 100 && (q & IEQUALIFIER_CONTROL) && code >= 0x4C && code <= 0x4F) {       /* Ctrl + arrows move around the magnified page */
        int stp = 80 * 100 / G.mag + 10;
        if (code == 0x4C) G.magY -= stp; else if (code == 0x4D) G.magY += stp; else if (code == 0x4F) G.magX -= stp; else G.magX += stp;
        mag_clamp(); redraw(); return;
    }
    if (G.aboutOpen) { if (code == 0x45) G.aboutOpen = 0; redraw(); return; }
    if (G.dlOpen && code == 0x45) { G.dlOpen = 0; redraw(); return; }
    if (code == 0x6F || ((q & IEQUALIFIER_CONTROL) && (q & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) && code == 0x17)) { toggle_inspect(); redraw(); return; }       /* F12, Ctrl-Shift-I */
    if ((q & IEQUALIFIER_CONTROL) && code == 0x26) { G.dlOpen = !G.dlOpen; G.menuOpen = 0; redraw(); return; }       /* Ctrl-J */
    if ((q & IEQUALIFIER_CONTROL) && code == 0x28) { focus_addr(); redraw(); return; }          /* Ctrl-L */
    if ((q & IEQUALIFIER_CONTROL) && code == 0x14) { new_tab(); redraw(); return; }             /* Ctrl-T */
    if ((q & IEQUALIFIER_CONTROL) && code == 0x11) { close_tab(curtab); redraw(); return; }     /* Ctrl-W */
    if ((q & IEQUALIFIER_CONTROL) && code == 0x42) { switch_tab((curtab + ((q & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) ? ntabs - 1 : 1)) % ntabs); redraw(); return; }   /* Ctrl-Tab */
    if (G.focus == FOCUS_NONE) {
        if (G.startPage || G.fail) return;
        if ((code == 0x4C || code == 0x4D) && !mrd_engine_text_focus()) { mrd_engine_scroll(0, code == 0x4D ? 60 : -60); return; }
        switch (code) {                                  /* real key presses for the page */
        case 0x44: case 0x43: mrd_engine_key(13, "Enter", "Enter", "\r"); return;
        case 0x41: mrd_engine_key(8, "Backspace", "U+0008", NULL); return;
        case 0x46: mrd_engine_key(46, "Delete", "U+007F", NULL); return;
        case 0x42: mrd_engine_key(9, "Tab", "U+0009", NULL); return;
        case 0x45: mrd_engine_key(27, "Escape", "U+001B", NULL); return;
        case 0x4F: mrd_engine_key(37, "ArrowLeft", "Left", NULL); return;
        case 0x4E: mrd_engine_key(39, "ArrowRight", "Right", NULL); return;
        case 0x4C: mrd_engine_key(38, "ArrowUp", "Up", NULL); return;
        case 0x4D: mrd_engine_key(40, "ArrowDown", "Down", NULL); return;
        default: break;
        }
    }
    switch (code) {
    case 0x44: case 0x43: {                              /* Return, Enter */
        if (to_page()) { mrd_engine_text("\n"); break; }
        int len, caret, sel; char *b = edbuf(&len, &caret, &sel);
        if (len > 0) { char t[1100]; strcpy(t, b); if (G.focus == FOCUS_SEARCH) { G.searchLen = 0; G.searchCaret = 0; G.searchText[0] = 0; } navigate(t); }
        break; }
    case 0x45: if (G.focus == FOCUS_ADDR) { G.focus = FOCUS_NONE; } else { G.focus = FOCUS_NONE; } break;     /* Esc */
    case 0x41: ed_backspace(); break;
    case 0x46: ed_delete(); break;
    case 0x4F: ed_move(-1, 0); break;
    case 0x4E: ed_move(1, 0); break;
    case 0x4C: ed_move(-1, 1); break;                    /* up: to the start */
    case 0x4D: ed_move(1, 1); break;                     /* down: to the end */
    default: {
        struct InputEvent ie; char buf[16]; LONG n;
        memset(&ie, 0, sizeof ie); ie.ie_Class = IECLASS_RAWKEY; ie.ie_Code = code; ie.ie_Qualifier = q & ~IEQUALIFIER_CONTROL; ie.ie_EventAddress = NULL;
        if ((q & IEQUALIFIER_CONTROL) && code == 0x20) { int len, caret, sel; edbuf(&len, &caret, &sel); edstore(len, len, 1); break; }       /* Ctrl-A */
        if (!KeymapBase) break;
        n = MapRawKey(&ie, buf, sizeof buf, NULL);
        if (n > 0 && (unsigned char)buf[0] >= 32 && (unsigned char)buf[0] != 127) {
            if ((unsigned char)buf[0] >= 0x80) { char u[2]; u[0] = (char)(0xC0 | ((unsigned char)buf[0] >> 6)); u[1] = (char)(0x80 | ((unsigned char)buf[0] & 63)); ed_insert(u, 2); }
            else ed_insert(buf, 1);
        }
        break; }
    }
    redraw();
}
static int in_page(int x, int y)
{
    if (G.dlOpen && inr(&G.rDlPanel, (int)(x / UIS), (int)(y / UIS))) return 0;
    if (G.inspect && inr(&G.rInspPanel, (int)(x / UIS), (int)(y / UIS))) return 0;
    return !G.startPage && !G.fail && !G.menuOpen && !G.aboutOpen && y >= TOPP && y < G.sh - STATP && x >= 0 && x < G.sw;
}
static void on_mouse(struct IntuiMessage *im, int x, int y)
{
    int hv;
    lastMX = x; lastMY = y;
    if (im->Class == IDCMP_MOUSEBUTTONS && im->Code == SELECTUP && (G.panDrag || G.tabDrag >= 0)) { G.panDrag = 0; G.tabDrag = -1; return; }
    if (im->Class == IDCMP_MOUSEMOVE && G.panDrag) { G.magX -= (x - G.panX) * 100 / G.mag; G.magY -= (y - G.panY) * 100 / G.mag; G.panX = x; G.panY = y; mag_clamp(); redraw(); return; }
    if (im->Class == IDCMP_MOUSEBUTTONS && im->Code == SELECTDOWN && G.mag > 100 && (im->Qualifier & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) && in_page(x, y)) { G.panDrag = 1; G.panX = x; G.panY = y; return; }
    if (im->Class == IDCMP_MOUSEMOVE && G.tabDrag >= 0) {
        int to = (int)(((x / UIS) - 10) / (tabW + 2)); if (to < 0) to = 0; if (to >= ntabs) to = ntabs - 1;
        if (to != G.tabDrag && G.tabDrag == curtab) {
            UiTab mv; int k; tab_save(); mv = TAB[G.tabDrag];
            if (to > G.tabDrag) for (k = G.tabDrag; k < to; k++) TAB[k] = TAB[k + 1]; else for (k = G.tabDrag; k > to; k--) TAB[k] = TAB[k - 1];
            TAB[to] = mv; mrd_engine_tab_move(G.tabDrag, to); G.tabDrag = to; curtab = to; redraw();
        }
        return;
    }
    if (im->Class == IDCMP_MOUSEBUTTONS && im->Code == SELECTUP) { if (G.pageDrag) { G.pageDrag = 0; page_mouse(2, x, y - TOPP); } else if (in_page(x, y)) page_mouse(2, x, y - TOPP); return; }
    if (im->Class == IDCMP_MOUSEMOVE && G.pageDrag) { int yy = y - TOPP; if (yy < 0) yy = 0; if (yy > G.sh - STATP - TOPP - 1) yy = G.sh - STATP - TOPP - 1; page_mouse(0, x < 0 ? 0 : (x >= G.sw ? G.sw - 1 : x), yy); return; }
    if (im->Class == IDCMP_MOUSEMOVE && in_page(x, y)) { page_mouse(0, x, y - TOPP); if (G.hover != HIT_NONE) G.hover = HIT_NONE; return; }
    if (im->Class == IDCMP_MOUSEBUTTONS && im->Code == SELECTDOWN) { char tb[80]; sprintf(tb, "UI click %d,%d inpage=%d", x, y, in_page(x, y)); sanpTrace(tb); }
    if (im->Class == IDCMP_MOUSEBUTTONS && im->Code == SELECTDOWN && in_page(x, y)) { G.focus = FOCUS_NONE; G.dlOpen = 0; G.pageDrag = 1; page_mouse(1, x, y - TOPP); redraw(); return; }
    x = (int)(x / UIS); y = (int)(y / UIS);                  /* from here on the interface is in its own (unscaled) units */
    if (im->Class == IDCMP_MOUSEMOVE) { hv = hit(x, y); if (hv != G.hover) { G.hover = hv; if (G.menuOpen) redraw(); } return; }
    if (im->Code != SELECTDOWN) return;
    hv = hit(x, y);
    if (G.aboutOpen) { if (hv == HIT_ABOUTCLOSE) G.aboutOpen = 0; redraw(); return; }
    if (G.dlOpen) { if (hv == HIT_DOWNLOADS) { G.dlOpen = 0; redraw(); return; } if (hv == HIT_NONE + 100) return; G.dlOpen = 0; }
    if (G.menuOpen) {
        if (hv >= HIT_THEME0 && hv <= HIT_THEME2) { G.theme = hv - HIT_THEME0; redraw(); return; }
        if (hv == HIT_ZOUT) { set_zoom(G.zoom - 10); redraw(); return; }
        if (hv == HIT_ZIN) { set_zoom(G.zoom + 10); redraw(); return; }
        if (hv == HIT_MOUT) { mag_set(mag_step(G.mag, -1), G.sw / 2, (G.sh - TOPP - STATP) / 2); redraw(); return; }
        if (hv == HIT_MIN) { mag_set(mag_step(G.mag, 1), G.sw / 2, (G.sh - TOPP - STATP) / 2); redraw(); return; }
        if (hv == HIT_MRESET) { G.mag = 100; G.magX = G.magY = 0; redraw(); return; }
        if (hv == HIT_ABOUT) { G.menuOpen = 0; G.aboutOpen = 1; redraw(); return; }
        if (hv == HIT_INSPECT) { G.menuOpen = 0; toggle_inspect(); redraw(); return; }
        if (hv != HIT_NONE + 100) { G.menuOpen = 0; if (hv != HIT_MENU) { /* click elsewhere closes the menu and acts */ } else { redraw(); return; } }
        else return;
    }
    if (hv >= 300 && hv < 300 + MAXTABS) { close_tab(hv - 300); redraw(); return; }
    if (hv >= 200 && hv < 200 + MAXTABS) { switch_tab(hv - 200); G.tabDrag = curtab; redraw(); return; }
    if (hv == HIT_NEWTAB) { new_tab(); redraw(); return; }
    switch (hv) {
    case HIT_MENU: G.menuOpen = !G.menuOpen; G.dlOpen = 0; break;
    case HIT_DOWNLOADS: G.dlOpen = 1; G.menuOpen = 0; break;
    case HIT_ADDR: focus_addr(); break;
    case HIT_SEARCH: G.focus = FOCUS_SEARCH; G.searchCaret = G.searchLen; G.searchSelAll = 0; break;
    case HIT_RELOAD: if (!G.startPage && G.url[0]) { if (!strcmp(G.url, "about:demo")) { char t[1100]; strcpy(t, G.url); navigate(t); } else if (G.fail) { char t[1100]; strcpy(t, G.url); navigate(t); } else mrd_engine_go(G.loading ? 2 : 0); } break;
    case HIT_BACK: if (!G.startPage && G.canBack) mrd_engine_go(-1); break;
    case HIT_FWD: if (!G.startPage && G.canFwd) mrd_engine_go(1); break;
    default: if (G.focus != FOCUS_NONE && hv == HIT_NONE) G.focus = FOCUS_NONE; break;
    }
    redraw();
}

BOOPSI_DISPATCHER(IPTR, ViewDisp, cl, obj, msg)
{
    switch (msg->MethodID) {
    case MUIM_AskMinMax: {
        struct MUIP_AskMinMax *m = (struct MUIP_AskMinMax *)msg; IPTR r = DoSuperMethodA(cl, obj, msg);
        m->MinMaxInfo->MinWidth += 640; m->MinMaxInfo->DefWidth += 1100; m->MinMaxInfo->MaxWidth += 10000;
        m->MinMaxInfo->MinHeight += 420; m->MinMaxInfo->DefHeight += 700; m->MinMaxInfo->MaxHeight += 10000;
        return r; }
    case MUIM_Setup: {
        IPTR r = DoSuperMethodA(cl, obj, msg); if (!r) return r;
        G.ehn.ehn_Priority = 0; G.ehn.ehn_Flags = MUI_EHF_ALWAYSKEYS; G.ehn.ehn_Object = obj; G.ehn.ehn_Class = cl;
        G.ehn.ehn_Events = IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY;
        DoMethod(_win(obj), MUIM_Window_AddEventHandler, (IPTR)&G.ehn);
        return r; }
    case MUIM_Cleanup:
        DoMethod(_win(obj), MUIM_Window_RemEventHandler, (IPTR)&G.ehn);
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_Draw: {
        IPTR r = DoSuperMethodA(cl, obj, msg);
        if (((struct MUIP_Draw *)msg)->flags & (MADF_DRAWOBJECT | MADF_DRAWUPDATE)) paint(obj);
        return r; }
    case MUIM_HandleEvent: {
        struct MUIP_HandleEvent *m = (struct MUIP_HandleEvent *)msg;
        if (!m->imsg) return 0;
        if (m->imsg->Class == IDCMP_RAWKEY) { on_key(m->imsg); return MUI_EventHandlerRC_Eat; }
        { int x = m->imsg->MouseX - _mleft(obj), y = m->imsg->MouseY - _mtop(obj);
          if (x < 0 || y < 0 || x >= _mwidth(obj) || y >= _mheight(obj)) return 0;
          if (m->imsg->Class == IDCMP_MOUSEBUTTONS && m->imsg->Code != SELECTDOWN && m->imsg->Code != SELECTUP) return 0;
          on_mouse(m->imsg, x, y); return MUI_EventHandlerRC_Eat; } }
    }
    return DoSuperMethodA(cl, obj, msg);
}
BOOPSI_DISPATCHER_END

typedef struct { const unsigned char *d; unsigned n, pos; } PngReader;
static cairo_status_t png_read(void *c, unsigned char *data, unsigned len)
{
    PngReader *r = (PngReader *)c; if (r->pos + len > r->n) return CAIRO_STATUS_READ_ERROR;
    memcpy(data, r->d + r->pos, len); r->pos += len; return CAIRO_STATUS_SUCCESS;
}
static void frame_ready(void *arg) { (void)arg; Signal(G.mainTask, G.frameMask); }

int mrd_ui_main(int argc, char **argv)
{
    ULONG sigs = 0; LONG id; int first = 1;
    char startArg[900]; startArg[0] = 0;
    /* a page to open: a web address or a file given on the command line, or the first icon dropped on Meridien from Workbench */
    if (argc > 1 && argv && argv[1] && argv[1][0]) { strncpy(startArg, argv[1], sizeof startArg - 1); startArg[sizeof startArg - 1] = 0; }
    else if (argc == 0 && argv) {
        struct WBStartup *wbs = (struct WBStartup *)argv;
        if (wbs->sm_NumArgs > 1 && wbs->sm_ArgList[1].wa_Lock) {
            char dir[700];
            if (NameFromLock(wbs->sm_ArgList[1].wa_Lock, (STRPTR)dir, sizeof dir)) {
                strncpy(startArg, dir, sizeof startArg - 1); startArg[sizeof startArg - 1] = 0;
                if (wbs->sm_ArgList[1].wa_Name && wbs->sm_ArgList[1].wa_Name[0]) AddPart((STRPTR)startArg, (STRPTR)wbs->sm_ArgList[1].wa_Name, sizeof startArg);
            }
        }
    }
    if (startArg[0] && !strstr(startArg, "://") && strchr(startArg, ':')) {       /* a file path ("Work:Pages/a.html"): make it a file:// address */
        static const char hx[] = "0123456789ABCDEF"; char u[900]; int ui = 0, k;
        strcpy(u, "file:///"); ui = 8;
        for (k = 0; startArg[k] && ui < 880; k++) {
            unsigned char ch = (unsigned char)startArg[k];
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~' || ch == '/' || ch == ':') u[ui++] = (char)ch;
            else { u[ui++] = '%'; u[ui++] = hx[ch >> 4]; u[ui++] = hx[ch & 15]; }
        }
        u[ui] = 0; strcpy(startArg, u);
    }
    MUIMasterBase = OpenLibrary((CONST_STRPTR)"muimaster.library", 19);
    if (!MUIMasterBase) { printf("Meridien needs muimaster.library (Zune).\n"); return 20; }
    KeymapBase = OpenLibrary((CONST_STRPTR)"keymap.library", 0);
    G.mainTask = FindTask(NULL); G.frameBit = AllocSignal(-1); G.frameMask = 1UL << G.frameBit;
    G.mag = 100; G.tabDrag = -1; G.zoom = 100; G.theme = THEME_AUTO; G.startPage = 1; strcpy(G.status, "Ready");
    if (mrd_engine_start(1000, 560, frame_ready, NULL)) { printf("Meridien: the web engine did not start.\n"); return 20; }
    G.engineOk = 1; G.pw = 1000; G.ph = 560;
    { PngReader rd; rd.d = crab_png; rd.n = crab_png_len; rd.pos = 0; G.crab = cairo_image_surface_create_from_png_stream(png_read, &rd); }
    { PngReader rd; rd.d = errart_png; rd.n = errart_png_len; rd.pos = 0; G.errsheet = cairo_image_surface_create_from_png_stream(png_read, &rd); }
    { PngReader rd; rd.d = nazlogo_black_png; rd.n = nazlogo_black_png_len; rd.pos = 0; G.nazDark = cairo_image_surface_create_from_png_stream(png_read, &rd); }
    { PngReader rd; rd.d = sanplogo_black_png; rd.n = sanplogo_black_png_len; rd.pos = 0; G.sanpDark = cairo_image_surface_create_from_png_stream(png_read, &rd); }
    { PngReader rd; rd.d = sanplogo_white_png; rd.n = sanplogo_white_png_len; rd.pos = 0; G.sanpLight = cairo_image_surface_create_from_png_stream(png_read, &rd); }
    { PngReader rd; rd.d = nazlogo_white_png; rd.n = nazlogo_white_png_len; rd.pos = 0; G.nazLight = cairo_image_surface_create_from_png_stream(png_read, &rd); }
    G.mcc = MUI_CreateCustomClass(NULL, (ClassID)MUIC_Area, NULL, sizeof(int), (APTR)ViewDisp);
    if (!G.mcc) return 20;
    G.view = NewObject(G.mcc->mcc_Class, NULL, MUIA_Frame, MUIV_Frame_None, MUIA_FillArea, FALSE, TAG_DONE);
    G.win = MUI_NewObject(MUIC_Window, MUIA_Window_Title, (IPTR)"Meridien Web Browser", MUIA_Window_ID, MAKE_ID('M','R','D','N'),
        MUIA_Window_RootObject, (IPTR)G.view, MUIA_Window_Activate, TRUE, TAG_DONE);
    G.app = MUI_NewObject(MUIC_Application, MUIA_Application_Title, (IPTR)"Meridien Web Browser", MUIA_Application_Version, (IPTR)"$VER: Meridien 1.0 (28.12.2026)",
        MUIA_Application_Description, (IPTR)"Web browser", MUIA_Application_Base, (IPTR)"MERIDIEN", MUIA_Application_Window, (IPTR)G.win, TAG_DONE);
    if (!G.app) { printf("Meridien: could not create the Zune window.\n"); return 20; }
    DoMethod(G.win, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, (IPTR)G.app, 2, MUIM_Application_ReturnID, MUIV_Application_ReturnID_Quit);
    set(G.win, MUIA_Window_Open, TRUE);
    navigate(startArg[0] ? startArg : HOME_URL);
    while ((id = (LONG)DoMethod(G.app, MUIM_Application_NewInput, (IPTR)&sigs)) != MUIV_Application_ReturnID_Quit) {
        if (sigs) {
            sigs = Wait(sigs | G.frameMask | SIGBREAKF_CTRL_C);
            if (sigs & SIGBREAKF_CTRL_C) break;
            if (sigs & G.frameMask) { poll_engine(); redraw(); }
        }
        if (first) { first = 0; redraw(); }
    }
    set(G.win, MUIA_Window_Open, FALSE);
    mrd_engine_stop();
    MUI_DisposeObject(G.app);
    MUI_DeleteCustomClass(G.mcc);
    if (G.surf) cairo_surface_destroy(G.surf);
    if (G.crab) cairo_surface_destroy(G.crab);
    if (G.errsheet) cairo_surface_destroy(G.errsheet);
    if (G.nazDark) cairo_surface_destroy(G.nazDark);
    if (G.nazLight) cairo_surface_destroy(G.nazLight);
    if (G.sanpDark) cairo_surface_destroy(G.sanpDark);
    if (G.sanpLight) cairo_surface_destroy(G.sanpLight);
    FreeSignal(G.frameBit);
    if (KeymapBase) CloseLibrary(KeymapBase);
    CloseLibrary(MUIMasterBase);
    return 0;
}
