// Meridien engine interface: the WebKit (WebCore) page runs on its own thread; the user interface talks to it
// through this plain C interface, so UI code never needs WebKit headers.
#ifndef MERIDIEN_ENGINE_H
#define MERIDIEN_ENGINE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*MrdFrameCallback)(void* arg);

// Starts the engine thread and waits until it is ready. The callback is called (from the engine thread) whenever
// a new frame is available. Returns 0 on success.
int mrd_engine_start(int width, int height, MrdFrameCallback callback, void* callbackArg);

void mrd_engine_load_html(const char* utf8Html);
void mrd_engine_load_url(const char* url);
void mrd_engine_zoom(int percent);
void mrd_engine_set_dark(int dark);
void mrd_engine_pulse(int ms);
void mrd_engine_set_magnifier(int percent, int x, int y);
// type: 0 move, 1 left button down, 2 left button up; coordinates inside the page area
void mrd_engine_mouse(int type, int x, int y);
// text typed into the focused page element ("\b" = backspace, "\n" = new line)
void mrd_engine_text(const char* utf8);
// direction: -1 back, 1 forward, 0 reload, 2 stop
void mrd_engine_go(int direction);
// Returns the load state: 0 idle, 1 loading, 2 failed (error holds the reason). Strings are copied.
int mrd_engine_status(char* url, int urlSize, char* title, int titleSize, char* error, int errorSize, int* canBack, int* canForward);
// The page bitmap and the user interface share the graphics libraries: hold this while drawing with them.
void mrd_engine_lock(void);
void mrd_engine_unlock(void);
void mrd_engine_resize(int width, int height);
void mrd_engine_scroll(int dx, int dy);

// Copies the last painted frame (BGRA, premultiplied) into dst. Returns 1 if a frame was copied.
int mrd_engine_copy_frame(unsigned char* dst, int dstStride, int dstWidth, int dstHeight);

/* a real key press (down, character, up) for the page: vk = Windows virtual key code, ch = text of the character event or NULL */
void mrd_engine_key(int vk, const char *key, const char *ident, const char *ch);
/* a link asked for a new window: returns 1 and fills url when the interface should open it in a new tab */
int mrd_engine_pending_tab(char *url, int len);
/* every download of this session (oldest first): state 1 downloading, 2 saved, 3 failed */
void mrd_engine_inspect_set(int on);                   /* inspect mode: hover highlights, a click selects an element */
int mrd_engine_inspect_info(char *buf, int len);       /* text about the selected element, lines separated by \n */
int mrd_engine_download_count(void);
int mrd_engine_download_item(int index, char *name, int nameSize, long long *got, long long *total);
/* 1 when a text field (or editable area) of the page has the focus */
int mrd_engine_text_focus(void);
/* which error illustration fits the last failed load (0..22, row * 4 + column on the artwork sheet) */
int mrd_engine_error_kind(void);
/* orderly shutdown: stops the page loads, the engine thread and the network thread (call once, before the program ends) */
void mrd_engine_stop(void);

/* downloads: files go to the Downloads drawer (SYS:Downloads, created if missing, left alone if it exists) */
int mrd_engine_download_status(char* name, int nameSize, int* percent);   /* 0 none yet, 1 downloading, 2 finished, 3 failed (of the latest download) */
int mrd_engine_download_anim(void);                                       /* milliseconds since the latest download started, -1 when the start animation is over */

/* tabs: every tab has its own page, history and load state; the other calls act on the shown tab */
int mrd_engine_tab_count(void);
int mrd_engine_tab_active(void);
int mrd_engine_tab_new(void);                 /* opens an empty tab and shows it; returns its index */
void mrd_engine_tab_select(int index);
int mrd_engine_tab_close(int index);          /* never closes the last tab; returns the index of the shown tab */
int mrd_engine_tab_icon(int index, unsigned char* bgra);   /* 16x16 BGRA favicon of a tab; 0 when it has none */
int mrd_engine_tab_move(int from, int to);   /* reorders the strip; returns the index of the shown tab */
int mrd_engine_tab_info(int index, char* title, int titleSize, char* url, int urlSize); /* 0 idle, 1 loading, 2 failed, -1 none */

#ifdef __cplusplus
}
#endif
#endif
