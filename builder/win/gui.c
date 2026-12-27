/* SonicCompilationN64-Builder.exe: the window around the builder. Plain Windows API, nothing to install. */
#ifndef UNICODE
#define UNICODE
#endif
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "../core.h"
#include "../payload.h"
#include "resource.h"

unsigned char *stbi_load_from_memory(const unsigned char *buffer, int len, int *x, int *y, int *n, int want);

#define NAME L"Sonic Compilation for Nintendo 64 - ROM builder"
#define WM_LOADED (WM_APP + 1)
#define WM_STEP (WM_APP + 2)
#define WM_BUILT (WM_APP + 3)
#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

/* ------------------------------------------------------------ what is shown */
enum { S_GAMES, S_SONIC1, S_SONIC2, S_BEAN, S_TITLE, S_MENU, S_START, S_LOGO, S_TEAM, S_PAD, NSLOT, FIRST_EXTRA = S_TITLE };
enum { I_ROM, I_TITLE, I_MENU, I_START, I_LOGO, I_TEAM, I_PAD, I_CHECK, I_WARN, NICON };

static const struct { const wchar_t *title, *empty; int icon; enum rom_kind kind; enum extra extra; } about[NSLOT] = {
	[S_GAMES]  = {L"Sonic Compilation ROM", L"Drop the ROM of the 3-in-1 cartridge here, or choose it. The file name does not matter, and it may be inside a ZIP file.", I_ROM, ROM_COMPILATION, 0},
	[S_SONIC1] = {L"Sonic the Hedgehog", L"Drop the ROM here.\nVersion: USA, Europe", I_ROM, ROM_SONIC1, 0},
	[S_SONIC2] = {L"Sonic the Hedgehog 2", L"Drop the ROM here.\nVersion: World, Rev A", I_ROM, ROM_SONIC2, 0},
	[S_BEAN]   = {L"Mean Bean Machine", L"Drop the ROM here.\nVersion: USA", I_ROM, ROM_BEAN, 0},
	[S_TITLE]  = {L"Title screen music", L"MP3, WAV, OGG or FLAC. Without it, a tune from Sonic 2 plays.", I_TITLE, 0, X_TITLE},
	[S_MENU]   = {L"Game select music", L"MP3, WAV, OGG or FLAC. Without it, the original tune plays.", I_MENU, 0, X_MENU},
	[S_START]  = {L"Start sound", L"Plays when Start is pressed on the title screen. Without it, there is no sound.", I_START, 0, X_START},
	[S_LOGO]   = {L"Opening logo", L"Slides in when the console starts. Without it, this scene is left out.", I_LOGO, 0, X_LOGO},
	[S_TEAM]   = {L"Sonic Team screen", L"A picture for it is included. You can use your own or leave the screen out.", I_TEAM, 0, X_TEAM},
	[S_PAD]    = {L"Controller picture", L"For the screen with the controls. Without it, a drawing is shown.", I_PAD, 0, X_PAD},
};

struct load {                           /* a file that is being read */
	int slot, turn, dropped, batch;
	wchar_t path[MAX_PATH * 4];
	struct media media;
	struct rom rom;
	const char *why;
};

static struct slot {
	RECT r;                         /* in units of 1/96 inch */
	int full, busy, turn;           /* has its file; is reading one; number of the newest request */
	wchar_t name[MAX_PATH], info[200], why[260];
	struct media media;
	struct rom rom;
	double loop[2];
	u8 *look; int lw, lh;           /* a small picture, RGBA */
	float wave[26];
	HWND pick, drop, more;
} slot[NSLOT];

enum { ID_PICK = 1000, ID_DROP = 1100, ID_MORE = 1200, ID_BUILD = 1300, ID_SHOW, ID_ONE, ID_THREE };
enum { K_PLAIN, K_MAIN, K_LINK, K_TAB };

static HINSTANCE inst;
static HWND wnd, build_button, show_button, tab[2];
static int scale = 96, three, no_team, building, percent, finished, closing;
static const char *step_text;
static wchar_t result[MAX_PATH * 4], message[600];
static int message_bad;
static struct job job;
static u8 *icons; static int icons_w, icons_h;

#define PX(v) MulDiv(v, scale, 96)
#define WIDE 880
#define HIGH 644

/* ------------------------------------------------------------ colours: dark, whatever Windows is set to, apart from high contrast */
static struct {
	u32 page, card, line, text, dim;        /* the window, its boxes and their edges; text, less important text */
	u32 blue, blue2, on;                    /* filled things, the same while they are pressed, and what is written on them */
	u32 ink, button, soft;                  /* symbols and links; small buttons, the same under the mouse and behind symbols */
	u32 gold, good, bad, head1, head2;
	int system;                             /* 1: high contrast, the colours are those of Windows */
} c;
static void colours(void)
{
	HIGHCONTRASTW h = {.cbSize = sizeof h};
	c.system = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof h, &h, 0) && h.dwFlags & HCF_HIGHCONTRASTON;
	if (c.system) {
		#define SYS(i) (GetRValue(GetSysColor(i)) << 16 | GetGValue(GetSysColor(i)) << 8 | GetBValue(GetSysColor(i)))
		c.page = c.card = c.button = c.soft = c.head1 = c.head2 = SYS(COLOR_WINDOW); c.line = c.text = c.dim = c.good = c.bad = c.gold = SYS(COLOR_WINDOWTEXT);
		c.blue = c.blue2 = SYS(COLOR_HIGHLIGHT); c.on = SYS(COLOR_HIGHLIGHTTEXT); c.ink = SYS(COLOR_HOTLIGHT);
		return;
	}
	c.page = 0x10141F; c.card = 0x1A2032; c.line = 0x35405D; c.text = 0xEEF2FC; c.dim = 0xA3AFCA;
	c.blue = 0x2F66F0; c.blue2 = 0x2450C4; c.on = 0xFFFFFF;
	c.ink = 0x86ABFF; c.button = 0x222A41; c.soft = 0x2A3551;
	c.gold = 0xFFD12E; c.good = 0x4CD787; c.bad = 0xFF8078; c.head1 = 0x2050D6; c.head2 = 0x0B1538;
}
static COLORREF ref(u32 v) { return RGB(v >> 16 & 255, v >> 8 & 255, v & 255); }

/* What Windows draws itself. The two calls into uxtheme are not documented, but many programs rely on them; without them the windows for
 * choosing files stay bright. */
static FARPROC system_call(const wchar_t *dll, LPCSTR name)
{
	HMODULE m = LoadLibraryExW(dll, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
	return m ? GetProcAddress(m, name) : NULL;
}
static void dark_dialogs(void)
{
	OSVERSIONINFOW v = {.dwOSVersionInfoSize = sizeof v};
	LONG (WINAPI *version)(OSVERSIONINFOW *) = (void *)system_call(L"ntdll.dll", "RtlGetVersion");
	if (!version || version(&v) || v.dwBuildNumber < 17763 || c.system) return;
	int (WINAPI *mode)(int) = (void *)system_call(L"uxtheme.dll", MAKEINTRESOURCEA(135));
	void (WINAPI *flush)(void) = (void *)system_call(L"uxtheme.dll", MAKEINTRESOURCEA(136));
	if (mode) mode(v.dwBuildNumber < 18362 ? 1 : 2);        /* the first version only knew yes and no, then came 2: always dark */
	if (mode && flush) flush();
}
static void dark_frame(HWND h, u32 caption)
{
	static HRESULT (WINAPI *set)(HWND, DWORD, LPCVOID, DWORD);
	if (!set) set = (void *)system_call(L"dwmapi.dll", "DwmSetWindowAttribute");
	if (!set) return;
	BOOL on = !c.system;
	COLORREF back = on ? ref(caption) : 0xFFFFFFFF, ink = on ? ref(c.on) : 0xFFFFFFFF;       /* all bits: the usual colour */
	if (set(h, 20, &on, sizeof on)) set(h, 19, &on, sizeof on);     /* dark title bar; 19 was its number before Windows 10 2004 */
	set(h, 35, &back, sizeof back); set(h, 36, &ink, sizeof ink);   /* its colours, from Windows 11 on */
}

/* ------------------------------------------------------------ drawing with soft edges */
struct canvas { HDC dc; HBITMAP bmp; HGDIOBJ old; u32 *px; int w, h; };

static int canvas_open(struct canvas *v, HDC like, int w, int h)
{
	BITMAPINFO b = {{sizeof b.bmiHeader, w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0}, {{0}}};
	memset(v, 0, sizeof *v);
	v->dc = CreateCompatibleDC(like);
	v->bmp = CreateDIBSection(like, &b, DIB_RGB_COLORS, (void **)&v->px, NULL, 0);
	if (!v->dc || !v->bmp) { if (v->dc) DeleteDC(v->dc); if (v->bmp) DeleteObject(v->bmp); return 0; }
	v->old = SelectObject(v->dc, v->bmp); v->w = w; v->h = h;
	SetBkMode(v->dc, TRANSPARENT);
	return 1;
}
static void canvas_close(struct canvas *v) { SelectObject(v->dc, v->old); DeleteObject(v->bmp); DeleteDC(v->dc); }

static void blend(struct canvas *v, int x, int y, u32 col, float a)
{
	if (x < 0 || y < 0 || x >= v->w || y >= v->h || a <= 0) return;
	u32 *p = &v->px[y * v->w + x], o = *p, r = 0;
	if (a > 1) a = 1;
	for (int s = 0; s < 24; s += 8) { float f = o >> s & 255, g = col >> s & 255; r |= (u32)(f + (g - f) * a + .5f) << s; }
	*p = r;
}
static void rect(struct canvas *v, int x, int y, int w, int h, u32 col)
{
	for (int j = y < 0 ? 0 : y; j < y + h && j < v->h; j++) for (int i = x < 0 ? 0 : x; i < x + w && i < v->w; i++) v->px[j * v->w + i] = col;
}
/* a box with round corners; soft > 0: a shadow of this width around it instead */
static void box(struct canvas *v, float x, float y, float w, float h, float r, u32 col, float alpha, float soft)
{
	for (int j = (int)(y - soft); j <= (int)(y + h + soft); j++) for (int i = (int)(x - soft); i <= (int)(x + w + soft); i++) {
		float dx = fmaxf(fmaxf(x + r - i - .5f, i + .5f - x - w + r), 0), dy = fmaxf(fmaxf(y + r - j - .5f, j + .5f - y - h + r), 0);
		float in = fminf(fminf(i + .5f - x, x + w - i - .5f), fminf(j + .5f - y, y + h - j - .5f));
		float d = dx > 0 && dy > 0 ? sqrtf(dx * dx + dy * dy) - r : -in;
		if (soft > 0) { if (d < soft) { float k = d < 0 ? 1 : 1 - d / soft; blend(v, i, j, col, alpha * k * k); } }
		else if (d < .5f) blend(v, i, j, col, alpha * (d < -.5f ? 1 : .5f - d));
	}
}
static void framed(struct canvas *v, float x, float y, float w, float h, float r, u32 fill, u32 line, float t) { box(v, x, y, w, h, r, line, 1, 0); box(v, x + t, y + t, w - 2 * t, h - 2 * t, r - t, fill, 1, 0); }

/* one of the symbols, reduced to the size that is needed */
static void icon(struct canvas *v, int n, int x, int y, int size, u32 col)
{
	if (!icons) return;
	float k = (float)icons_h / size;
	for (int j = 0; j < size; j++) for (int i = 0; i < size; i++) {
		float s = 0, t = 0;
		for (int b = (int)(j * k); b < (j + 1) * k && b < icons_h; b++) for (int a = (int)(i * k); a < (i + 1) * k && a < icons_h; a++) {
			float f = (fminf((j + 1) * k, b + 1) - fmaxf(j * k, b)) * (fminf((i + 1) * k, a + 1) - fmaxf(i * k, a));
			s += f * icons[(b * icons_w + n * icons_h + a) * 4]; t += f;
		}
		if (t > 0) blend(v, x + i, y + j, col, s / t / 255);
	}
}
/* a picture, reduced to fit; line: pixels from one line to the next */
static void picture(struct canvas *v, const u8 *p, int line, int pw, int ph, int x, int y, int w, int h)
{
	float k = fmaxf((float)pw / w, (float)ph / h);
	int ow = (int)(pw / k), oh = (int)(ph / k);
	x += (w - ow) / 2; y += (h - oh) / 2;
	for (int j = 0; j < oh; j++) for (int i = 0; i < ow; i++) {
		float t[4] = {0}, n = 0;
		int a0 = (int)(i * k), a1 = (int)ceilf((i + 1) * k), b0 = (int)(j * k), b1 = (int)ceilf((j + 1) * k);
		for (int b = b0; b < b1 && b < ph; b++) for (int a = a0; a < a1 && a < pw; a++) {
			const u8 *q = p + ((size_t)b * line + a) * 4;
			for (int s = 0; s < 3; s++) t[s] += q[s] * q[3] / 255.f;
			t[3] += q[3] / 255.f; n++;
		}
		if (t[3] > 0) blend(v, x + i, y + j, (u32)(t[0] / t[3]) << 16 | (u32)(t[1] / t[3]) << 8 | (u32)(t[2] / t[3]), t[3] / n);
	}
}

/* ------------------------------------------------------------ text */
enum { F_NAME, F_HEAD, F_BOLD, F_TEXT, F_SMALL, NFONT };
static HFONT font[NFONT];
static void fonts(void)
{
	static const struct { const wchar_t *face; int size, weight; } f[NFONT] = {{L"Segoe UI Black", 29, 900}, {L"Segoe UI Semibold", 18, 600}, {L"Segoe UI Semibold", 15, 600}, {L"Segoe UI", 13, 400}, {L"Segoe UI", 12, 400}};
	for (int i = 0; i < NFONT; i++) {
		if (font[i]) DeleteObject(font[i]);
		font[i] = CreateFontW(-PX(f[i].size), 0, 0, 0, f[i].weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, f[i].face);
	}
}
/* in units of 1/96 inch; returns the height */
static int write(struct canvas *v, int f, u32 col, int x, int y, int w, int h, const wchar_t *s, UINT how)
{
	RECT r = {PX(x), PX(y), PX(x + w), PX(y + h)};
	SelectObject(v->dc, font[f]);
	SetTextColor(v->dc, ref(col));
	return DrawTextW(v->dc, s, -1, &r, how | DT_NOPREFIX);
}

/* ------------------------------------------------------------ buttons: real ones, but drawn here */
struct button { int kind; const wchar_t *shown; u32 back; int hot; WNDPROC was; };

static LRESULT CALLBACK button_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
	struct button *b = (struct button *)GetWindowLongPtrW(h, GWLP_USERDATA);
	WNDPROC was = b->was;
	switch (m) {
	case WM_MOUSEMOVE:
		if (!b->hot) { TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0}; b->hot = 1; TrackMouseEvent(&t); InvalidateRect(h, NULL, FALSE); }
		break;
	case WM_MOUSELEAVE: b->hot = 0; InvalidateRect(h, NULL, FALSE); break;
	case WM_SETCURSOR: SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_HAND)); return TRUE;
	case WM_ERASEBKGND: return 1;
	case WM_GETDLGCODE: if (w == VK_RETURN) return DLGC_BUTTON | DLGC_WANTMESSAGE; break;
	case WM_KEYDOWN: if (w == VK_RETURN) { if (!(l & 1 << 30)) PostMessageW(h, BM_CLICK, 0, 0); return 0; } break;
	case WM_CHAR: if (w == VK_RETURN) return 0; break;
	case WM_NCDESTROY: SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)was); free(b); break;
	}
	return CallWindowProcW(was, h, m, w, l);
}

static HWND own_button(HWND h, int kind, const wchar_t *shown)
{
	struct button *b = calloc(1, sizeof *b);
	b->kind = kind; b->shown = shown;
	SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)b);
	b->was = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)button_proc);
	return h;
}
/* name: what a screen reader says; shown: what is written on it */
static HWND make_button(int id, int kind, const wchar_t *shown, const wchar_t *name)
{
	return own_button(CreateWindowExW(0, L"BUTTON", name, WS_CHILD | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 10, 10, wnd, (HMENU)(INT_PTR)id, inst, NULL), kind, shown);
}

static void draw_button(const DRAWITEMSTRUCT *d)
{
	struct button *b = (struct button *)GetWindowLongPtrW(d->hwndItem, GWLP_USERDATA);
	struct canvas v;
	int w = d->rcItem.right, h = d->rcItem.bottom, off = d->itemState & ODS_DISABLED, down = d->itemState & ODS_SELECTED, focus = d->itemState & ODS_FOCUS && !(d->itemState & ODS_NOFOCUSRECT);
	if (!b || !canvas_open(&v, d->hDC, w, h)) return;
	int id = d->CtlID, link = b->kind == K_LINK, on = b->kind == K_TAB && (id == ID_THREE) == !!three;
	int plain = id == ID_BUILD || id == ID_SHOW || id == IDOK || id == IDCANCEL || b->kind == K_TAB;
	u32 back = plain ? c.page : c.card, ink = c.ink;
	float t = (float)scale / 96, r = 6 * t;
	rect(&v, 0, 0, w, h, back);
	if (b->kind == K_MAIN) {
		box(&v, 0, 0, w, h, 8 * t, off ? c.button : down ? c.blue2 : c.blue, 1, 0);
		if (b->hot && !off && !down) box(&v, 0, 0, w, h, 8 * t, c.on, .1f, 0);
		ink = off ? c.dim : c.on;
	} else if (b->kind == K_TAB) {
		if (on) box(&v, 0, 0, w, h, r, c.blue, 1, 0);
		else framed(&v, 0, 0, w, h, r, b->hot ? c.soft : c.button, c.line, t);
		ink = on ? c.on : c.text;
	} else if (!link) {
		framed(&v, 0, 0, w, h, r, down ? c.line : b->hot && !off ? c.soft : c.button, off ? c.line : b->hot ? c.ink : c.line, t);
		if (off) ink = c.dim;
	} else if (off) ink = c.dim;
	if (focus) {
		if (link) framed(&v, 0, 0, w, h, 4 * t, back, c.ink, t);
		else framed(&v, 2 * t, 2 * t, w - 4 * t, h - 4 * t, r - 2 * t, b->kind == K_MAIN || on ? c.blue : c.button, b->kind == K_MAIN || on ? c.on : c.ink, t);
	}
	RECT q = {0, 0, w, h};
	SelectObject(v.dc, font[id == ID_BUILD ? F_HEAD : F_TEXT]);
	SetTextColor(v.dc, ref(ink));
	if (link && b->hot && !off) {                           /* underlined under the mouse */
		SIZE s;
		GetTextExtentPoint32W(v.dc, b->shown, (int)wcslen(b->shown), &s);
		rect(&v, (w - s.cx) / 2, (h + s.cy) / 2 - PX(1), s.cx, PX(1) ? PX(1) : 1, ink);
	}
	DrawTextW(v.dc, b->shown, -1, &q, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
	BitBlt(d->hDC, 0, 0, w, h, v.dc, 0, 0, SRCCOPY);
	canvas_close(&v);
}

static struct { u8 px[320 * 224 * 4]; int x, y, w, h; } team;    /* the picture that comes with the builder; the part that is not black */
static void load_team(void)
{
	blob b = payload_get("sonicteam", -1, NULL);
	const u8 *d = b.p;
	if (b.n > 35840 + 136 && d[0] == 1 && d[1] == 64 && d[3] == 224 && (d[5] & 31) == 8) {
		int x0 = 320, x1 = -1, y0 = 224, y1 = -1;
		const u8 *pal = d + (d[35852] << 24 | d[35853] << 16 | d[35854] << 8 | d[35855]);
		for (int i = 0; i < 320 * 224; i++) {
			int k = d[8 + i / 2] >> (i & 1 ? 0 : 4) & 15, q = pal + k * 2 + 1 < d + b.n ? pal[k * 2] << 8 | pal[k * 2 + 1] : 0;
			u8 *o = team.px + i * 4;
			o[0] = (q >> 11) * 255 / 31; o[1] = (q >> 6 & 31) * 255 / 31; o[2] = (q >> 1 & 31) * 255 / 31; o[3] = 255;
			if (o[0] + o[1] + o[2] > 60) {
				int x = i % 320, y = i / 320;
				if (x < x0) x0 = x;
				if (x > x1) x1 = x;
				if (y < y0) y0 = y;
				if (y > y1) y1 = y;
			}
		}
		if (x0 <= x1) { team.x = x0; team.y = y0; team.w = x1 - x0 + 1; team.h = y1 - y0 + 1; }
	}
	blob_free(&b);
}

/* ------------------------------------------------------------ the page */
static int visible(int i) { return i >= FIRST_EXTRA || (i == S_GAMES) == !three; }
static int is_music(int i) { return i == S_TITLE || i == S_MENU; }

static void draw_slot(struct canvas *v, int i)
{
	struct slot *s = &slot[i];
	int x = s->r.left, y = s->r.top, w = s->r.right - x, h = s->r.bottom - y, small = i >= S_SONIC1 && i <= S_BEAN, ix = x + 12, iw = small ? 36 : 56, tx = ix + iw + 12;
	float t = (float)scale / 96;
	int full = s->full, left_out = i == S_TEAM && no_team;
	if (!c.system) box(v, PX(x), PX(y) + 2 * t, PX(w), PX(h), 10 * t, 0, .3f, 5 * t);
	framed(v, PX(x), PX(y), PX(w), PX(h), 10 * t, c.card, s->why[0] ? c.bad : full ? c.good : c.line, s->why[0] || full ? 1.5f * t : t);
	/* the symbol or a small picture */
	int iy = y + (h - iw) / 2, own = i == S_TEAM && !full && !no_team && team.w, dark = (full && (i == S_LOGO || i == S_TEAM)) || own;
	box(v, PX(ix), PX(iy), PX(iw), PX(iw), 8 * t, dark ? 0x05070F : c.soft, 1, 0);
	if (full && s->look) picture(v, s->look, s->lw, s->lw, s->lh, PX(ix + 3), PX(iy + 3), PX(iw - 6), PX(iw - 6));
	else if (own) picture(v, team.px + (team.y * 320 + team.x) * 4, 320, team.w, team.h, PX(ix + 3), PX(iy + 3), PX(iw - 6), PX(iw - 6));
	else if (full && about[i].kind == ROM_UNKNOWN) {
		for (int k = 0; k < 26; k++) {
			float a = s->wave[k] * (iw / 2 - 6) + .8f;
			box(v, PX(ix) + (4.5f + k * 1.8f) * t, PX(iy) + (iw / 2 - a) * t, 1.1f * t, 2 * a * t, .5f * t, c.ink, 1, 0);
		}
	} else icon(v, full ? I_CHECK : about[i].icon, PX(ix + iw / 5), PX(iy + iw / 5), PX(iw - iw / 5 * 2), full ? c.good : left_out ? c.dim : c.ink);
	/* the words */
	const wchar_t *text = about[i].empty;
	u32 ink = c.dim;
	int right = small ? 12 : 116, two = 0;
	wchar_t both[MAX_PATH + 210];
	if (s->busy) text = L"Reading the file\x2026";
	else if (s->why[0]) { text = s->why; ink = c.bad; }
	else if (full) { text = both; two = 1; }
	else if (left_out) text = L"This screen is left out.";
	if (two) {
		write(v, F_BOLD, c.text, tx, y + (small ? 10 : h / 2 - 29), w - (tx - x) - right, 20, about[i].title, DT_SINGLELINE | DT_END_ELLIPSIS);
		write(v, F_TEXT, c.text, tx, y + (small ? 31 : h / 2 - 8), w - (tx - x) - right, 18, s->name, DT_SINGLELINE | DT_END_ELLIPSIS);
		write(v, F_SMALL, about[i].kind ? c.good : c.dim, tx, y + (small ? 51 : h / 2 + 11), w - (tx - x) - (small ? 90 : right), 17, s->info, DT_SINGLELINE | DT_END_ELLIPSIS);
	} else {
		write(v, F_BOLD, c.text, tx, y + (small ? 10 : h / 2 - 30), w - (tx - x) - right, 20, about[i].title, DT_SINGLELINE | DT_END_ELLIPSIS);
		write(v, F_SMALL, ink, tx, y + (small ? 32 : h / 2 - 9), w - (tx - x) - (small ? 88 : right), 34, text, DT_WORDBREAK | DT_END_ELLIPSIS | DT_EDITCONTROL);
	}
}

static void number(struct canvas *v, int n, int y, const wchar_t *head, const wchar_t *more)
{
	wchar_t s[2] = {(wchar_t)(L'0' + n), 0};
	box(v, PX(24), PX(y), PX(24), PX(24), PX(12), c.blue, 1, 0);
	write(v, F_BOLD, c.on, 24, y, 24, 24, s, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	write(v, F_HEAD, c.text, 57, y - 1, 200, 25, head, DT_VCENTER | DT_SINGLELINE);
	SIZE z = {0, 0};
	SelectObject(v->dc, font[F_HEAD]);
	GetTextExtentPoint32W(v->dc, head, (int)wcslen(head), &z);
	write(v, F_TEXT, c.dim, 57 + MulDiv(z.cx, 96, scale) + 12, y, 560, 25, more, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void draw_page(struct canvas *v)
{
	float t = (float)scale / 96;
	rect(v, 0, 0, v->w, v->h, c.page);
	/* the head: blue, with a checkerboard that fades in from the left, and a golden line */
	int hh = PX(84), sq = PX(14);
	for (int y = 0; y < hh; y++) {
		float k = (float)y / hh;
		u32 col = 0;
		for (int s = 0; s < 24; s += 8) { float a = c.head1 >> s & 255, b = c.head2 >> s & 255; col |= (u32)(a + (b - a) * k + .5f) << s; }
		for (int x = 0; x < v->w; x++) v->px[y * v->w + x] = col;
		if (!c.system) for (int x = v->w * 45 / 100; x < v->w; x++) if ((x / sq + y / sq) & 1) { float a = (float)(x - v->w * 45 / 100) / (v->w * 55 / 100); blend(v, x, y, 0xFFFFFF, a * a * .13f); }
	}
	rect(v, 0, hh, v->w, PX(4), c.gold);
	write(v, F_NAME, c.system ? c.text : 0xFFFFFF, 24, 9, 600, 42, L"Sonic Compilation", DT_SINGLELINE);
	write(v, F_TEXT, c.system ? c.text : 0xDCE6FF, 26, 51, 700, 20, L"ROM builder for the Nintendo 64  \x00B7  port by BlindAmbition", DT_SINGLELINE);

	number(v, 1, 102, three ? L"Your ROMs" : L"Your ROM", tab[0] ? L"" : L"The builder needs the ROM of your own cartridge. Everything stays on this computer.");
	for (int i = 0; i < NSLOT; i++) if (visible(i)) draw_slot(v, i);
	number(v, 2, 236, L"Extras", L"Optional: your own music and pictures. Drop files onto a box, or choose them.");
	number(v, 3, 530, L"Build", L"");

	/* what the builder is doing, or the result */
	int x = 292, w = WIDE - 24 - x;
	if (building) {
		wchar_t s[120];
		_snwprintf(s, 120, L"%hs\x2026", step_text ? step_text : "Starting");
		s[119] = 0;
		write(v, F_BOLD, c.text, x, 563, w, 20, s, DT_SINGLELINE | DT_END_ELLIPSIS);
		box(v, PX(x), PX(589), PX(w), PX(8), 4 * t, c.soft, 1, 0);
		if (percent > 0) box(v, PX(x), PX(589), fmaxf(8 * t, PX(w) * percent / 100.f), PX(8), 4 * t, c.ink, 1, 0);
	} else if (message[0]) {
		int k = 24;
		icon(v, message_bad ? I_WARN : I_CHECK, PX(x), PX(573), PX(k), message_bad ? c.bad : c.good);
		RECT q = {0, 0, PX(w - k - 10 - (finished ? 130 : 0)), PX(38)};
		SelectObject(v->dc, font[F_TEXT]);
		int tall = MulDiv(DrawTextW(v->dc, message, -1, &q, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL), 96, scale);
		write(v, F_TEXT, message_bad ? c.bad : c.text, x + k + 10, 585 - (tall < 38 ? tall : 38) / 2, w - k - 10 - (finished ? 130 : 0), 38, message, DT_WORDBREAK | DT_END_ELLIPSIS | DT_EDITCONTROL);
	} else {
		int ready = 1;
		for (int i = 0; i < FIRST_EXTRA; i++) if (visible(i) && !slot[i].full) ready = 0;
		write(v, F_TEXT, c.dim, x, 575, w, 20, ready ? L"Ready. This takes only a few seconds." : three ? L"The three ROMs are needed first." : L"The ROM is needed first.", DT_SINGLELINE);
	}
	write(v, F_SMALL, c.dim, 24, 618, WIDE - 48, 18, L"This program contains no ROMs and sends nothing over the internet. A fan project, not affiliated with SEGA or Nintendo.", DT_SINGLELINE | DT_CENTER | DT_END_ELLIPSIS);
}

/* ------------------------------------------------------------ where everything is */
static void place(HWND h, int x, int y, int w, int hh, int show)
{
	if (!h) return;
	SetWindowPos(h, NULL, PX(x), PX(y), PX(w), PX(hh), SWP_NOZORDER | SWP_NOACTIVATE | (show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
	InvalidateRect(h, NULL, FALSE);
}
static void set_shown(HWND h, const wchar_t *s) { struct button *b = (struct button *)GetWindowLongPtrW(h, GWLP_USERDATA); b->shown = s; InvalidateRect(h, NULL, FALSE); }

static void arrange(void)
{
	int ready = 1, reading = 0;
	for (int i = 0; i < NSLOT; i++) {
		struct slot *s = &slot[i];
		int x, y, w, h, repeats = s->full && is_music(i) && !s->media.ready.p;
		if (i == S_GAMES) x = 24, y = 134, w = WIDE - 48, h = 86;
		else if (i < FIRST_EXTRA) x = 24 + (i - 1) * 281, y = 134, w = 270, h = 86;
		else x = i < S_LOGO ? 24 : 448, y = 268 + (i - FIRST_EXTRA) % 3 * 84, w = 408, h = 76;
		SetRect(&s->r, x, y, x + w, y + h);
		int see = visible(i), small = i >= S_SONIC1 && i <= S_BEAN;
		/* two buttons above each other at the right; in the small boxes there is only room for one */
		int bx = x + w - 104;
		if (small) { place(s->pick, x + w - 84, y + h - 32, 72, 24, see); place(s->drop, x + w - 84, y + h - 32, 0, 0, 0); }
		else {
			int links = s->full || i == S_TEAM;
			place(s->pick, bx, links ? y + h / 2 - 29 : y + h / 2 - 15, 92, 30, see);
			place(s->drop, repeats ? bx + 46 : bx + 13, y + h / 2 + 5, repeats ? 54 : 66, 22, see && links);
			place(s->more, bx - 8, y + h / 2 + 5, 54, 22, see && repeats);
		}
		set_shown(s->pick, s->full ? L"Change\x2026" : L"Choose\x2026");
		if (i == S_TEAM) set_shown(s->drop, s->full ? L"Remove" : no_team ? L"Show it" : L"Leave out");
		EnableWindow(s->pick, !building); EnableWindow(s->drop, !building);
		if (s->more) EnableWindow(s->more, !building);
		if (see && i < FIRST_EXTRA && !s->full) ready = 0;
		if (s->busy) reading = 1;
	}
	for (int i = 0; i < 2; i++) if (tab[i]) { place(tab[i], i ? 430 : 180, 99, i ? 250 : 242, 28, 1); EnableWindow(tab[i], !building); }
	place(build_button, 24, 562, 244, 46, 1);
	EnableWindow(build_button, ready && !building && !reading);
	place(show_button, WIDE - 24 - 116, 571, 116, 30, finished && !building);
	InvalidateRect(wnd, NULL, FALSE);
}

static void resize(int dpi)
{
	/* on small screens everything is drawn a little smaller */
	RECT area = {0, 0, 1920, 1080}, r;
	MONITORINFO m = {.cbSize = sizeof m};
	if (GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST), &m)) area = m.rcWork;
	DWORD style = (DWORD)GetWindowLongPtrW(wnd, GWL_STYLE);
	for (scale = dpi; scale > 72; scale -= 4) {
		SetRect(&r, 0, 0, PX(WIDE), PX(HIGH));
		AdjustWindowRectEx(&r, style, FALSE, 0);
		if (r.right - r.left <= area.right - area.left && r.bottom - r.top <= area.bottom - area.top) break;
	}
	fonts();
	RECT now;
	GetWindowRect(wnd, &now);
	int w = r.right - r.left, h = r.bottom - r.top, x = now.left, y = now.top;
	if (x + w > area.right) x = area.right - w;
	if (y + h > area.bottom) y = area.bottom - h;
	if (x < area.left) x = area.left;
	if (y < area.top) y = area.top;
	SetWindowPos(wnd, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
	GetClientRect(wnd, &r);                                 /* the frame may be larger than it was expected */
	if (r.right != PX(WIDE) || r.bottom != PX(HIGH)) SetWindowPos(wnd, NULL, x, y, w + PX(WIDE) - r.right, h + PX(HIGH) - r.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
	arrange();
}

/* ------------------------------------------------------------ reading files, in the background */
static void utf8(char *out, int n, const wchar_t *s) { if (!WideCharToMultiByte(CP_UTF8, 0, s, -1, out, n, NULL, NULL)) out[0] = 0; }
static const wchar_t *base(const wchar_t *p) { const wchar_t *b = p; for (; *p; p++) if (*p == L'\\' || *p == L'/') b = p + 1; return b; }

/* where a file belongs that was dropped somewhere: by its name */
static int guess(const wchar_t *path, int sound)
{
	static const struct { const wchar_t *word; int slot; } t[] = {{L"title", S_TITLE}, {L"menu", S_MENU}, {L"select", S_MENU}, {L"accept", S_START}, {L"start", S_START}, {L"confirm", S_START},
		{L"logo", S_LOGO}, {L"n64", S_LOGO}, {L"team", S_TEAM}, {L"control", S_PAD}, {L"pad", S_PAD}, {L"joypad", S_PAD}};
	wchar_t s[MAX_PATH];
	lstrcpynW(s, base(path), MAX_PATH);
	CharLowerW(s);
	for (size_t i = 0; i < sizeof t / sizeof *t; i++) if ((t[i].slot <= S_START) == sound && wcsstr(s, t[i].word)) return t[i].slot;
	return -1;
}
static int sounds_like(blob b)          /* is it a sound file? */
{
	if (b.n < 16) return 0;
	return !memcmp(b.p, "PCM1", 4) || (!memcmp(b.p, "RIFF", 4) && !memcmp(b.p + 8, "WAVE", 4)) || !memcmp(b.p, "OggS", 4) || !memcmp(b.p, "fLaC", 4) || !memcmp(b.p, "ID3", 3)
		|| !memcmp(b.p, "MThd", 4) || !memcmp(b.p + 4, "ftypM4A", 7) || (b.p[0] == 0xFF && (b.p[1] & 0xE0) == 0xE0 && b.p[1] != 0xFF && b.p[1] != 0xD8);
}

#define NO_BOX -2                       /* a ROM, but it is not clear for which box */
static DWORD WINAPI load_thread(void *p)
{
	struct load *l = p;
	char path[MAX_PATH * 4 * 3];
	utf8(path, sizeof path, l->path);
	blob b = file_read(path);
	if (!b.p) { l->why = "This file cannot be opened."; if (l->dropped && l->slot < 0) l->slot = three ? S_SONIC1 : S_GAMES; }
	else {
		int rom = l->dropped && rom_looks_like(b);
		if (rom) { if (l->slot < 0 || l->slot >= FIRST_EXTRA) l->slot = three ? NO_BOX : S_GAMES; }     /* wherever it was dropped */
		else if (l->dropped) {
			int sound = sounds_like(b), over = l->slot, g;
			if (over < FIRST_EXTRA || (over <= S_START) != sound || l->dropped > 1) { g = guess(l->path, sound); if (g >= 0) over = g; }
			if (over < 0 && l->dropped > 1) l->why = "";
			l->slot = over;
		}
		if (l->slot < 0 && !rom) l->why = "";
		else if (l->slot < FIRST_EXTRA) {
			rom_identify(&l->rom, b);
			if (l->rom.kind == ROM_SONIC1) l->slot = S_SONIC1;
			else if (l->rom.kind == ROM_SONIC2) l->slot = S_SONIC2;
			else if (l->rom.kind == ROM_BEAN) l->slot = S_BEAN;
			else if (l->rom.kind == ROM_COMPILATION) l->slot = S_GAMES;
			if (!l->rom.usable) l->why = l->rom.note;
		} else l->why = media_read(&l->media, b, X_IS_SOUND(about[l->slot].extra));
		blob_free(&b);
	}
	if (closing || !PostMessageW(wnd, WM_LOADED, 0, (LPARAM)l)) { media_free(&l->media); blob_free(&l->rom.data); free(l); }
	return 0;
}

static int batch;                               /* counts how often files came; several can come together */
static void load(const wchar_t *path, int to, int dropped)
{
	static int turn;
	struct load *l = calloc(1, sizeof *l);
	if (!l) return;
	l->slot = to; l->dropped = dropped; l->turn = ++turn; l->batch = batch;
	lstrcpynW(l->path, path, MAX_PATH * 4);
	if (to >= 0 && !dropped) { slot[to].busy = 1; slot[to].turn = l->turn; slot[to].why[0] = 0; arrange(); }
	HANDLE h = CreateThread(NULL, 8 << 20, load_thread, l, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
	if (h) CloseHandle(h);
	else { if (to >= 0) slot[to].busy = 0; free(l); }
}

static void clock_text(wchar_t *s, int n, double t) { _snwprintf(s, n, L"%d:%02d", (int)(t + .5) / 60, (int)(t + .5) % 60); s[n - 1] = 0; }

static void describe(int i)
{
	struct slot *s = &slot[i];
	wchar_t a[32], b[32], d[32];
	const struct media *m = &s->media;
	clock_text(a, 32, m->seconds);
	if (is_music(i)) {
		clock_text(b, 32, s->loop[0]); clock_text(d, 32, s->loop[1] > 0 ? s->loop[1] : m->seconds);
		if (s->loop[0] < .01 && (s->loop[1] <= 0 || s->loop[1] > m->seconds - .01)) _snwprintf(s->info, 200, L"%ls long, repeats from the start", a);
		else if (s->loop[1] <= 0 || s->loop[1] > m->seconds - .05) _snwprintf(s->info, 200, L"%ls long, repeats from %ls", a, b);
		else _snwprintf(s->info, 200, L"%ls long, repeats %ls to %ls", a, b, d);
	} else if (m->is_sound) _snwprintf(s->info, 200, L"%.1f seconds", m->seconds);
	else _snwprintf(s->info, 200, L"%d x %d pixels", m->w, m->h);
	s->info[199] = 0;
}

static void empty(int i)
{
	struct slot *s = &slot[i];
	media_free(&s->media); blob_free(&s->rom.data); free(s->look);
	s->look = NULL; s->full = 0; s->why[0] = s->name[0] = s->info[0] = 0; s->loop[0] = s->loop[1] = 0;
}

static void forget_result(void) { finished = 0; message[0] = 0; }

/* of files that came together, the first problem stays on the screen, unless a later file solves it */
static int message_batch, message_slot;
static int keeps(const struct load *l) { return message_bad && message[0] && message_batch == l->batch; }
static void complain(const struct load *l, const char *why)
{
	if (keeps(l)) return;
	forget_result();
	message_bad = 1; message_batch = l->batch; message_slot = l->slot;
	if (why) _snwprintf(message, 600, L"%ls: %hs", base(l->path), why);
	else wcscpy(message, L"Please drop music and pictures onto the box where they belong.");
	message[599] = 0;
}

static void loaded(struct load *l)
{
	struct slot *s = l->slot >= 0 ? &slot[l->slot] : NULL;
	/* the box from which the request came may be another one */
	for (int i = 0; i < NSLOT; i++) if (slot[i].busy && slot[i].turn == l->turn) slot[i].busy = 0;
	if (!s || building) {
		if (!s && l->dropped) complain(l, l->slot == NO_BOX ? l->rom.note : NULL);
		media_free(&l->media); blob_free(&l->rom.data);
	} else {
		if (!keeps(l) || (!l->why && message_slot == l->slot)) forget_result();
		if (l->slot < FIRST_EXTRA && (l->slot == S_GAMES) != !three) {
			if (l->slot == S_GAMES || build_supports(about[l->slot].kind)) three = l->slot != S_GAMES;
			else { s = &slot[S_GAMES]; l->slot = S_GAMES; }
		}
		if (l->why) {
			/* a wrong file does not take away a good one */
			wchar_t w[260];
			_snwprintf(w, 260, L"%hs", l->why); w[259] = 0;
			int small = l->slot >= S_SONIC1 && l->slot <= S_BEAN;   /* no room for a long message */
			if (s->full || small) complain(l, l->why);
			if (!s->full) wcscpy(s->why, small ? L"This ROM does not fit, see below." : w);
			media_free(&l->media); blob_free(&l->rom.data);
		} else {
			empty(l->slot);
			s->media = l->media; s->rom = l->rom; s->full = 1;
			lstrcpynW(s->name, base(l->path), MAX_PATH);
			if (l->slot == S_GAMES) _snwprintf(s->info, 200, L"%hs: this is the right one.", s->rom.name);
			else if (l->slot < FIRST_EXTRA) wcscpy(s->info, L"Right version");
			else {
				const struct media *m = &s->media;
				if (l->slot == S_TEAM) no_team = 0;
				if (m->loop0 >= 0 && m->is_sound) { s->loop[0] = m->loop0; s->loop[1] = m->loop1; }
				describe(l->slot);
				if (m->px) s->look = media_fit(m, about[l->slot].extra, &s->lw, &s->lh);
				float top = 0;
				memset(s->wave, 0, sizeof s->wave);
				if (m->s) for (int k = 0; k < 26; k++) {
					size_t a = (size_t)m->n * k / 26, b = (size_t)m->n * (k + 1) / 26, step = (b - a) / 2000 + 1;
					double e = 0; int n = 0;
					for (size_t j = a; j < b; j += step, n++) e += m->s[j * m->ch] * m->s[j * m->ch];
					s->wave[k] = n ? (float)sqrt(e / n) : 0;
					if (s->wave[k] > top) top = s->wave[k];
				} else for (int k = 0; k < 26; k++) s->wave[k] = .25f + .55f * fabsf(sinf(k * .9f) * cosf(k * .37f)), top = 1;
				if (top > 0) for (int k = 0; k < 26; k++) s->wave[k] /= top;
			}
		}
	}
	free(l);
	arrange();
}

static void choose(int i)
{
	static wchar_t path[MAX_PATH * 4];
	static const wchar_t *const kinds[3] = {
		L"Mega Drive ROMs (*.bin, *.md, *.gen, *.smd, *.zip)\0*.bin;*.md;*.gen;*.smd;*.68k;*.sgd;*.com;*.zip\0All files\0*.*\0",
		L"Sounds (*.mp3, *.wav, *.ogg, *.flac, *.pcm)\0*.mp3;*.wav;*.ogg;*.flac;*.pcm\0All files\0*.*\0",
		L"Pictures (*.png, *.jpg, *.gif, *.bmp)\0*.png;*.jpg;*.jpeg;*.gif;*.bmp\0All files\0*.*\0"};
	OPENFILENAMEW o = {.lStructSize = sizeof o, .hwndOwner = wnd, .lpstrFile = path, .nMaxFile = MAX_PATH * 4, .Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER | OFN_NOCHANGEDIR};
	path[0] = 0;
	o.lpstrFilter = kinds[i < FIRST_EXTRA ? 0 : i <= S_START ? 1 : 2];
	o.lpstrTitle = about[i].title;
	if (GetOpenFileNameW(&o)) { batch++; load(path, i, 0); }
}

static void dropped(HDROP d)
{
	POINT p;
	int over = -1, n = DragQueryFileW(d, 0xFFFFFFFF, NULL, 0);
	DragQueryPoint(d, &p);
	for (int i = 0; i < NSLOT; i++) {
		RECT r = {PX(slot[i].r.left), PX(slot[i].r.top), PX(slot[i].r.right), PX(slot[i].r.bottom)};
		if (visible(i) && PtInRect(&r, p)) over = i;
	}
	batch++;
	if (!building) for (int i = 0; i < n && i < 16; i++) {
		wchar_t path[MAX_PATH * 4];
		if (DragQueryFileW(d, i, path, MAX_PATH * 4)) load(path, over, n > 1 ? 2 : 1);
	}
	DragFinish(d);
}

/* ------------------------------------------------------------ small windows, as dark as the large one */
static int hint_bad;

static INT_PTR dialog_look(HWND h, UINT m, WPARAM w, LPARAM l)
{
	static HBRUSH page, field;
	switch (m) {
	case WM_INITDIALOG: {
		RECT a, b;
		GetWindowRect(wnd, &a); GetWindowRect(h, &b);
		SetWindowPos(h, NULL, (a.left + a.right - b.right + b.left) / 2, (a.top + a.bottom - b.bottom + b.top) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
		dark_frame(h, c.card);
		if (page) { DeleteObject(page); DeleteObject(field); }
		page = CreateSolidBrush(ref(c.page)); field = CreateSolidBrush(ref(c.card));
		hint_bad = 0;
		SendMessageW(h, DM_SETDEFID, IDOK, 0);
		return TRUE;
	}
	case WM_ERASEBKGND: {
		RECT r;
		struct canvas v;
		GetClientRect(h, &r);
		if (!canvas_open(&v, (HDC)w, r.right, r.bottom)) return FALSE;
		rect(&v, 0, 0, r.right, r.bottom, c.page);
		for (int id = IDC_FROM; id <= IDC_TO; id++) {   /* the edges of the two fields */
			HWND e = GetDlgItem(h, id);
			float t = (float)scale / 96;
			if (!e) continue;
			GetWindowRect(e, &r); MapWindowPoints(NULL, h, (POINT *)&r, 2);
			framed(&v, r.left - 6 * t, r.top - 4 * t, r.right - r.left + 12 * t, r.bottom - r.top + 8 * t, 5 * t, c.card, GetFocus() == e ? c.ink : c.line, t);
		}
		BitBlt((HDC)w, 0, 0, v.w, v.h, v.dc, 0, 0, SRCCOPY);
		canvas_close(&v);
		SetWindowLongPtrW(h, DWLP_MSGRESULT, 1);
		return TRUE;
	}
	case WM_CTLCOLORDLG: return (INT_PTR)page;
	case WM_CTLCOLORSTATIC:
		SetTextColor((HDC)w, ref(hint_bad && GetDlgCtrlID((HWND)l) == IDC_HINT ? c.bad : c.text)); SetBkColor((HDC)w, ref(c.page));
		return (INT_PTR)page;
	case WM_CTLCOLOREDIT: SetTextColor((HDC)w, ref(c.text)); SetBkColor((HDC)w, ref(c.card)); return (INT_PTR)field;
	case WM_DRAWITEM: draw_button((const DRAWITEMSTRUCT *)l); return TRUE;
	}
	return FALSE;
}

/* a question with two answers; the second one is the careful one */
static HWND asking;
static INT_PTR CALLBACK ask_dialog(HWND h, UINT m, WPARAM w, LPARAM l)
{
	if (m == WM_INITDIALOG) {
		const wchar_t *const *s = (const wchar_t *const *)l;
		SetDlgItemTextW(h, IDC_HINT, s[0]);
		SetDlgItemTextW(h, IDOK, s[1]); SetDlgItemTextW(h, IDCANCEL, s[2]);
		own_button(GetDlgItem(h, IDOK), K_PLAIN, s[1]); own_button(GetDlgItem(h, IDCANCEL), K_MAIN, s[2]);
		dialog_look(h, m, w, l);
		SendMessageW(h, DM_SETDEFID, IDCANCEL, 0); SetFocus(GetDlgItem(h, IDCANCEL));
		asking = h;
		return FALSE;                                   /* the focus is where it should be */
	}
	if (m == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) { asking = NULL; EndDialog(h, LOWORD(w)); return TRUE; }
	return dialog_look(h, m, w, l);
}
static int ask(const wchar_t *question, const wchar_t *yes, const wchar_t *no)
{
	const wchar_t *s[3] = {question, yes, no};
	return DialogBoxParamW(inst, MAKEINTRESOURCEW(IDD_ASK), wnd, ask_dialog, (LPARAM)s) == IDOK;
}

/* where the music repeats */
static INT_PTR CALLBACK loop_dialog(HWND h, UINT m, WPARAM w, LPARAM l)
{
	static struct slot *s;
	wchar_t t[120];
	switch (m) {
	case WM_INITDIALOG:
		s = &slot[l];
		own_button(GetDlgItem(h, IDOK), K_MAIN, L"OK"); own_button(GetDlgItem(h, IDCANCEL), K_PLAIN, L"Cancel");
		_snwprintf(t, 120, L"The music is %.2f seconds long.", s->media.seconds); SetDlgItemTextW(h, IDC_HINT, t);
		_snwprintf(t, 120, L"%.3f", s->loop[0]); SetDlgItemTextW(h, IDC_FROM, t);
		if (s->loop[1] > 0) { _snwprintf(t, 120, L"%.3f", s->loop[1]); SetDlgItemTextW(h, IDC_TO, t); }
		break;
	case WM_COMMAND:
		if (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS) InvalidateRect(h, NULL, TRUE);
		if (LOWORD(w) == IDCANCEL) EndDialog(h, 0);
		if (LOWORD(w) == IDOK) {
			double v[2];
			for (int i = 0; i < 2; i++) {
				GetDlgItemTextW(h, i ? IDC_TO : IDC_FROM, t, 64);
				for (wchar_t *q = t; *q; q++) if (*q == L',') *q = L'.';
				v[i] = wcstod(t, NULL);
			}
			if (v[0] < 0 || v[0] >= s->media.seconds || (v[1] > 0 && v[1] < v[0] + .1)) {
				hint_bad = 1;
				_snwprintf(t, 120, v[0] < 0 || v[0] >= s->media.seconds ? L"It has to repeat from a point inside the music (0 to %.2f seconds)." : L"The end has to come after the point from which it repeats.", s->media.seconds);
				t[119] = 0;
				SetDlgItemTextW(h, IDC_HINT, t);
				SetFocus(GetDlgItem(h, v[0] < 0 || v[0] >= s->media.seconds ? IDC_FROM : IDC_TO));
				return TRUE;
			}
			s->loop[0] = v[0]; s->loop[1] = v[1] >= s->media.seconds ? 0 : v[1];
			EndDialog(h, 1);
		}
		return TRUE;
	}
	return dialog_look(h, m, w, l);
}

/* ------------------------------------------------------------ building, in the background */
static void step(void *ctx, int p, const char *what) { (void)ctx; PostMessageW(wnd, WM_STEP, p, (LPARAM)what); }

static DWORD WINAPI build_thread(void *p)
{
	char path[MAX_PATH * 4 * 3];
	(void)p;
	int ok = build(&job);
	if (ok) {
		utf8(path, sizeof path, result);
		if (!file_write(path, job.rom)) {
			ok = 0;
			snprintf(job.error, sizeof job.error, "The ROM could not be saved. Is the file in use, or is the drive full or write-protected?");
		}
	}
	PostMessageW(wnd, WM_BUILT, ok, 0);
	return 0;
}

static void start_build(void)
{
	OPENFILENAMEW o = {.lStructSize = sizeof o, .hwndOwner = wnd, .lpstrFile = result, .nMaxFile = MAX_PATH * 4, .Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER | OFN_NOCHANGEDIR,
		.lpstrFilter = L"Nintendo 64 ROM (*.z64)\0*.z64\0", .lpstrDefExt = L"z64", .lpstrTitle = L"Save the ROM"};
	if (!result[0]) wcscpy(result, L"SonicCompilationN64.z64");
	if (!GetSaveFileNameW(&o)) return;
	memset(&job, 0, sizeof job);
	if (three) { job.sonic1 = &slot[S_SONIC1].rom; job.sonic2 = &slot[S_SONIC2].rom; job.bean = &slot[S_BEAN].rom; }
	else job.compilation = &slot[S_GAMES].rom;
	for (int i = FIRST_EXTRA; i < NSLOT; i++) if (slot[i].full) job.extra[about[i].extra] = &slot[i].media;
	for (int i = 0; i < 2; i++) for (int k = 0; k < 2; k++) job.loop[i][k] = slot[S_TITLE + i].loop[k];
	job.no_team = no_team; job.progress = step;
	building = 1; percent = 0; step_text = NULL; forget_result();
	arrange();
	HANDLE h = CreateThread(NULL, 8 << 20, build_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
	if (h) CloseHandle(h);
	else { building = 0; message_bad = 1; wcscpy(message, L"There is not enough memory."); arrange(); }
}

static void built(int ok)
{
	building = 0;
	message_bad = !ok; finished = ok;
	if (asking) PostMessageW(asking, WM_COMMAND, IDCANCEL, 0);      /* "not finished yet" is no longer true */
	if (ok) _snwprintf(message, 600, L"Done: %ls (%.1f MB)", base(result), job.rom.n / 1048576.);
	else _snwprintf(message, 600, L"%hs", job.error);
	message[599] = 0;
	blob_free(&job.rom);
	arrange();
	if (GetForegroundWindow() != wnd) FlashWindow(wnd, TRUE);
	if (finished) SetFocus(show_button);
}

/* ------------------------------------------------------------ the window */
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
	switch (m) {
	case WM_PAINT: {
		PAINTSTRUCT p;
		RECT r;
		struct canvas v;
		HDC dc = BeginPaint(h, &p);
		GetClientRect(h, &r);
		if (r.right > 0 && r.bottom > 0 && canvas_open(&v, dc, r.right, r.bottom)) {
			draw_page(&v);
			BitBlt(dc, 0, 0, r.right, r.bottom, v.dc, 0, 0, SRCCOPY);
			canvas_close(&v);
		}
		EndPaint(h, &p);
		return 0;
	}
	case WM_ERASEBKGND: return 1;
	case WM_DRAWITEM: draw_button((const DRAWITEMSTRUCT *)l); return TRUE;
	case WM_COMMAND: {
		int id = LOWORD(w), i = id % 100;
		if (HIWORD(w) != BN_CLICKED || building) break;
		if (id >= ID_PICK && id < ID_PICK + NSLOT) choose(i);
		else if (id >= ID_DROP && id < ID_DROP + NSLOT) {
			if (i == S_TEAM && !slot[i].full) { no_team = !no_team; slot[i].why[0] = 0; }
			else empty(i);
			forget_result(); arrange();
			SetFocus(slot[i].pick);
		} else if (id >= ID_MORE && id < ID_MORE + NSLOT) {
			if (DialogBoxParamW(inst, MAKEINTRESOURCEW(IDD_LOOP), h, loop_dialog, i) > 0) { describe(i); forget_result(); arrange(); }
		} else if (id == ID_BUILD) start_build();
		else if (id == ID_ONE || id == ID_THREE) { three = id == ID_THREE; forget_result(); arrange(); }
		else if (id == ID_SHOW) {
			wchar_t s[MAX_PATH * 4 + 20];
			_snwprintf(s, MAX_PATH * 4 + 20, L"/select,\"%ls\"", result);
			ShellExecuteW(h, NULL, L"explorer.exe", s, NULL, SW_SHOWNORMAL);
		}
		return 0;
	}
	case WM_DROPFILES: dropped((HDROP)w); return 0;
	case WM_LOADED: loaded((struct load *)l); return 0;
	case WM_STEP: if ((int)w != percent || (const char *)l != step_text) { percent = (int)w; step_text = (const char *)l; RECT r = {PX(280), PX(555), PX(WIDE), PX(612)}; InvalidateRect(h, &r, FALSE); } return 0;
	case WM_BUILT: built((int)w); return 0;
	case WM_DPICHANGED: SetWindowPos(h, NULL, ((RECT *)l)->left, ((RECT *)l)->top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); resize(HIWORD(w)); return 0;
	case WM_SYSCOLORCHANGE: case WM_SETTINGCHANGE: colours(); dark_frame(h, c.head1); InvalidateRect(h, NULL, TRUE); break;
	case WM_CLOSE:
		if (building && !ask(L"The ROM is not finished yet. Close the builder anyway?", L"Close", L"Go on")) return 0;
		break;
	case WM_DESTROY: closing = 1; PostQuitMessage(0); return 0;
	}
	return DefWindowProcW(h, m, w, l);
}

static void load_icons(void)
{
	HRSRC r = FindResourceW(inst, MAKEINTRESOURCEW(IDR_ICONS), (LPCWSTR)RT_RCDATA);
	int n;
	if (r) icons = stbi_load_from_memory(LockResource(LoadResource(inst, r)), (int)SizeofResource(inst, r), &icons_w, &icons_h, &n, 4);
}

static int dpi_of(HWND h)
{
	typedef UINT(WINAPI *get)(HWND);
	get f = (get)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
	if (f && f(h)) return f(h);
	HDC dc = GetDC(h);
	int d = GetDeviceCaps(dc, LOGPIXELSX);
	ReleaseDC(h, dc);
	return d;
}

int WINAPI WinMain(HINSTANCE me, HINSTANCE prev, LPSTR line, int show)
{
	(void)prev; (void)line;
	inst = me;
	colours(); dark_dialogs(); load_icons(); load_team();
	WNDCLASSEXW k = {.cbSize = sizeof k, .lpfnWndProc = proc, .hInstance = me, .hIcon = LoadIconW(me, MAKEINTRESOURCEW(IDI_APP)), .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW), .lpszClassName = L"SonicCompilationN64Builder"};
	k.hIconSm = LoadImageW(me, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
	RegisterClassExW(&k);
	wnd = CreateWindowExW(WS_EX_ACCEPTFILES, k.lpszClassName, NAME, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, WIDE, HIGH, NULL, NULL, me, NULL);
	if (!wnd) return 1;
	dark_frame(wnd, c.head1);
	if (build_supports(ROM_SONIC1)) {
		tab[0] = make_button(ID_ONE, K_TAB, L"Sonic Compilation (3 in 1)", L"I have the Sonic Compilation ROM");
		tab[1] = make_button(ID_THREE, K_TAB, L"Three separate games", L"I have the ROMs of the three separate games");
	}
	for (int i = 0; i < NSLOT; i++) {
		wchar_t s[120];
		_snwprintf(s, 120, L"Choose a file: %ls", about[i].title); slot[i].pick = make_button(ID_PICK + i, K_PLAIN, L"Choose\x2026", s);
		if (is_music(i)) { _snwprintf(s, 120, L"Where it repeats: %ls", about[i].title); slot[i].more = make_button(ID_MORE + i, K_LINK, L"Repeat", s); }
		_snwprintf(s, 120, L"Remove: %ls", about[i].title); slot[i].drop = make_button(ID_DROP + i, K_LINK, L"Remove", s);
	}
	build_button = make_button(ID_BUILD, K_MAIN, L"Build the ROM", L"Build the ROM");
	show_button = make_button(ID_SHOW, K_PLAIN, L"Show in folder", L"Show the finished ROM in its folder");
	resize(dpi_of(wnd));
	ShowWindow(wnd, show);
	UpdateWindow(wnd);
	/* files that were dropped onto the program's icon */
	int n = 0;
	LPWSTR *a = CommandLineToArgvW(GetCommandLineW(), &n);
	for (int i = 1; a && i < n && i < 17; i++) load(a[i], -1, 2);
	LocalFree(a);
	MSG m;
	while (GetMessageW(&m, NULL, 0, 0) > 0) if (!IsDialogMessageW(wnd, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
	return 0;
}
