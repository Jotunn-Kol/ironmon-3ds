/* ironmon-3ds: gui.* backend on citro2d. See gui-citro.h.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "gui-citro.h"
#include "bizhawk-shim.h"
#include "image-load.h"
#include "../ctr-gpu.h"

#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <png.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Current draw transform: tracker-space (x, y) -> canvas (curOX + (x - curSrcX) * S, curOY + (y - curSrcY) * S).
// Normally the tracker area at 1.5x; on the Team page, one of the Team View boxes (see _select).
static float curScale = IRONMON_TRACKER_SCALE;
static float curOX = 0, curOY = 0, curSrcX = IRONMON_TRACKER_ORIGIN_X, curSrcY = 0;
#define S curScale
#define CANVAS_TEX 256 // power of two >= 225 x 240
#define CANVAS_W ((int) (IRONMON_TRACKER_W * IRONMON_TRACKER_SCALE))
#define CANVAS_H ((int) (IRONMON_TRACKER_H * IRONMON_TRACKER_SCALE))
#define FONT_PT 24.0f  // size the .bcfnt files were generated at (scripts/build-fonts.sh)
#define MAX_TEX 1024   // 3DS GPU texture limit
#define MAX_IMAGES 768

static void (*logLine)(const char*) = NULL;
static void _finishScreenDump(void);
static bool ready = false;
static bool enabled = false;   // off while the tracker isn't stepping inside a GPU frame
static bool drawing = false;     // canvas scene active this frame
static bool clearPending = false;
static bool everDrawn = false;
static u32 frameNo = 0;

static C3D_Tex canvasTex;
static C3D_RenderTarget* canvas = NULL;
static Tex3DS_SubTexture canvasSub;
static C3D_Tex screenTex;                    // whole-screen capture (testing aid), see below
static C3D_RenderTarget* screenTarget = NULL;

static C2D_Font fontRegular = NULL;
static C2D_Font fontBold = NULL;
static C2D_TextBuf textBuf = NULL;

struct CachedImage {
	char path[192];
	bool failed;
	C3D_Tex tex;
	int width, height; // original image size
	int factor;        // downscale factor applied to fit MAX_TEX
	int texW, texH;
	size_t bytes;
	u32 lastUsed;
};
static struct CachedImage images[MAX_IMAGES];
static int imageCount = 0;
static size_t cacheBytes = 0;
static size_t cacheBudget = 0;

static void _logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void _logf(const char* fmt, ...) {
	if (!logLine) {
		return;
	}
	char line[256];
	va_list args;
	va_start(args, fmt);
	vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	logLine(line);
}

// BizHawk 0xAARRGGBB -> citro2d color
static u32 _c(uint32_t argb) {
	return C2D_Color32((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF, argb >> 24);
}

// Tracker client pixel -> canvas pixel
static float _x(float x) {
	return curOX + (x - curSrcX) * S;
}
static float _y(float y) {
	return curOY + (y - curSrcY) * S;
}

// ---------------------------------------------------------------- Team page (Kol, 2026-12-20)
// The tracker's Team View draws six 65x70 boxes in a band at y 160..230 under the game (BizHawk grows its window).
// The 3DS has no room for that band, so a strip button swaps the canvas to a "Team page": band draws are placed
// box by box into a 3x2 grid filling the tracker area, and tracker-area draws are skipped until it is switched back.
#define TEAM_Y 160
#define TEAM_BOX_W 65
#define TEAM_BOX_H 70
#define TEAM_SCALE ((float) CANVAS_W / (3 * TEAM_BOX_W))
#define TEAM_TOP (((float) CANVAS_H - 2 * TEAM_BOX_H * TEAM_SCALE) / 2)
static bool teamPage = false;

static int _boxOf(int x) {
	int b = x / TEAM_BOX_W;
	return b < 0 ? 0 : b > 5 ? 5 : b;
}

static void _boxTransform(int b) {
	curScale = TEAM_SCALE;
	curSrcX = (float) (b * TEAM_BOX_W);
	curSrcY = TEAM_Y;
	curOX = (b % 3) * TEAM_BOX_W * TEAM_SCALE;
	curOY = TEAM_TOP + (b / 3) * TEAM_BOX_H * TEAM_SCALE;
}

// Picks the transform for a draw starting at tracker (x, y). False = not shown on the current page.
static bool _select(int x, int y) {
	if (!teamPage) {
		curScale = IRONMON_TRACKER_SCALE;
		curOX = curOY = 0;
		curSrcX = IRONMON_TRACKER_ORIGIN_X;
		curSrcY = 0;
		return true;
	}
	if (y < TEAM_Y) {
		return false;
	}
	_boxTransform(_boxOf(x));
	return true;
}

void ironmonGuiSetTeamPage(bool on) {
	if (teamPage != on) {
		teamPage = on;
		clearPending = true;
	}
}

bool ironmonGuiTeamPage(void) {
	return teamPage;
}

bool ironmonGuiTeamPoint(int px, int py, int* tx, int* ty) {
	float lx = (float) px, ly = (float) py - TEAM_TOP;
	if (lx < 0 || ly < 0) {
		return false;
	}
	int col = (int) (lx / (TEAM_BOX_W * TEAM_SCALE)), row = (int) (ly / (TEAM_BOX_H * TEAM_SCALE));
	if (col > 2 || row > 1) {
		return false;
	}
	int b = row * 3 + col;
	*tx = b * TEAM_BOX_W + (int) ((lx - col * TEAM_BOX_W * TEAM_SCALE) / TEAM_SCALE);
	*ty = TEAM_Y + (int) ((ly - row * TEAM_BOX_H * TEAM_SCALE) / TEAM_SCALE);
	return true;
}

extern int ironmonGuiFix;
// citro2d setup for this app. C2D_Prepare turns the depth test ON (GEQUAL, depth writes) and leaves blending as
// it was. Our targets have no usable depth buffer: the canvas has none and mGBA's bottom screen has a DEPTH16
// buffer that is never cleared. On real hardware that memory holds leftover data, so pixels passed or failed at
// random (noise on a New 3DS, 2026-12-20); Azahar zeroes memory, so everything passed there. Depth off, standard
// alpha blending on, every time.
void ironmonC2DPrepare(void) {
	C2D_Prepare();
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
	               GPU_ONE_MINUS_SRC_ALPHA);
}

// Call right after C2D_SceneBegin. ironmonDiagFix bit 64 (test/fix candidate): a real GPU vertex shader unit may still
// hold the previous program's mode/uniforms (mGBA's program has a geometry shader). An off-screen, transparent draw
// makes citro3d apply the citro2d program now; then every vertex-shader uniform is marked dirty so the next draw
// re-sends all of them.
void ironmonC2DSettle(void) {
	if (ironmonGuiFix & (64 | 128 | 256)) {
		C2D_DrawRectSolid(-16, -16, 0, 1, 1, 0);
		C2D_Flush();
	}
	if (ironmonGuiFix & 128) {
		memset(C3D_FVUnifDirty[GPU_VERTEX_SHADER], 1, sizeof(C3D_FVUnifDirty[GPU_VERTEX_SHADER]));
	}
	if (ironmonGuiFix & 256) {
		memset(C3D_IVUnifDirty[GPU_VERTEX_SHADER], 1, sizeof(C3D_IVUnifDirty[GPU_VERTEX_SHADER]));
		C3D_BoolUnifsDirty[GPU_VERTEX_SHADER] = true;
	}
}

// Clears the current citro2d target to transparent black (w x h from its top-left) inside the current GPU command
// list, with an unblended quad, instead of C2D_TargetClear (which splits the GPU frame mid-frame).
void ironmonGuiClearCurrentTarget(int w, int h) {
	C2D_Flush();
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
	C2D_DrawRectSolid(0, 0, 0, w, h, 0);
	C2D_Flush();
	ironmonC2DPrepare();
}

// Starts canvas drawing for this frame if needed. False = drawing is not possible right now.
static bool _begin(void) {
	if (!ready || !enabled) {
		return false;
	}
	if (drawing) {
		return true;
	}
	ctrFlushBatch(); // mGBA's queued quads go out before citro2d takes the pipeline
	ironmonC2DPrepare();
	C2D_SceneBegin(canvas);
	ironmonC2DSettle();
	if (clearPending) {
		ironmonGuiClearCurrentTarget(CANVAS_TEX, CANVAS_TEX);
		clearPending = false;
	}
	drawing = true;
	everDrawn = true;
	return true;
}

// ---------------------------------------------------------------- primitives

// Diagnostics (test aid, set from [ports.3ds] ironmonDiag): bit 0 logs objects drawn per frame for the first
// 600 tracker frames, bit 1 dumps the canvas at fixed frames to /ironmon/canvas-NNNN.png.
int ironmonGuiDiag = 0;
int ironmonGuiFix = 0; // ironmonDiagFix: 8 = skip showing the canvas, 16 = unbind the canvas after the panel,
                       // 32 = explicit cache flush, 64 = re-apply the citro2d program + re-send all VS uniforms
static unsigned diagObjs = 0;

static void _fill(float x, float y, float w, float h, u32 color) {
	++diagObjs;
	if (w > 0 && h > 0) {
		C2D_DrawRectSolid(x, y, 0, w, h, color);
	}
}

// Rect in the current transform. edges: 1 left, 2 right, 4 top, 8 bottom outline pieces to draw.
static void _rectAt(int x, int y, int w, int h, bool hasLine, uint32_t line, bool hasFill, uint32_t fill, int edges, int extra) {
	if (hasFill && (fill >> 24)) {
		_fill(_x(x), _y(y), w * S, h * S, _c(fill));
	}
	if (hasLine && (line >> 24)) {
		u32 c = _c(line);
		// BizHawk's outline covers (w + 1) x (h + 1) pixels; extra = 1 when this piece holds the right edge column
		if (edges & 4) _fill(_x(x), _y(y), (w + extra) * S, S, c);
		if (edges & 8) _fill(_x(x), _y(y + h), (w + extra) * S, S, c);
		if (edges & 1) _fill(_x(x), _y(y), S, (h + 1) * S, c);
		if (edges & 2) _fill(_x(x + w), _y(y), S, (h + 1) * S, c);
	}
}

static void g_rect(void* ctx, int x, int y, int w, int h, bool hasLine, uint32_t line, bool hasFill, uint32_t fill) {
	(void) ctx;
	if (!_begin()) {
		return;
	}
	if (teamPage && y >= TEAM_Y && _boxOf(x) != _boxOf(x + w - 1)) {
		// spans several Team View boxes (e.g. the band's background): one piece per box
		int b;
		for (b = _boxOf(x); b <= _boxOf(x + w - 1); ++b) {
			int x0 = b * TEAM_BOX_W > x ? b * TEAM_BOX_W : x;
			int x1 = (b + 1) * TEAM_BOX_W < x + w ? (b + 1) * TEAM_BOX_W : x + w;
			_boxTransform(b);
			int edges = 4 | 8 | (x0 == x ? 1 : 0) | (x1 == x + w ? 2 : 0);
			_rectAt(x0, y, x1 - x0, h, hasLine, line, hasFill, fill, edges, x1 == x + w ? 1 : 0);
		}
		return;
	}
	if (!_select(x, y)) {
		return;
	}
	_rectAt(x, y, w, h, hasLine, line, hasFill, fill, 1 | 2 | 4 | 8, 1);
}

static void g_line(void* ctx, int x1, int y1, int x2, int y2, uint32_t color) {
	(void) ctx;
	if (!(color >> 24)) {
		return;
	}
	if (!_begin()) {
		return;
	}
	u32 c = _c(color);
	if (x1 == x2 || y1 == y2) {
		int x = x1 < x2 ? x1 : x2, y = y1 < y2 ? y1 : y2;
		g_rect(ctx, x, y, abs(x2 - x1) + 1, abs(y2 - y1) + 1, false, 0, true, color);
		return;
	}
	if (!_select(x1, y1)) {
		return;
	}
	++diagObjs;
	C2D_DrawLine(_x(x1) + S / 2, _y(y1) + S / 2, c, _x(x2) + S / 2, _y(y2) + S / 2, c, S, 0);
}

static void g_pixel(void* ctx, int x, int y, uint32_t color) {
	(void) ctx;
	if (!(color >> 24)) {
		return;
	}
	if (!_begin() || !_select(x, y)) {
		return;
	}
	_fill(_x(x), _y(y), S, S, _c(color));
}

static void g_ellipse(void* ctx, int x, int y, int w, int h, bool hasLine, uint32_t line, bool hasFill, uint32_t fill) {
	(void) ctx;
	if (!_begin() || !_select(x, y)) {
		return;
	}
	if (hasFill && (fill >> 24)) {
		++diagObjs;
		C2D_DrawEllipseSolid(_x(x), _y(y), 0, (w + 1) * S, (h + 1) * S, _c(fill));
	}
	if (hasLine && (line >> 24)) {
		u32 c = _c(line);
		float cx = _x(x) + (w + 1) * S / 2, cy = _y(y) + (h + 1) * S / 2;
		float rx = w * S / 2, ry = h * S / 2;
		const int segments = 32;
		int i;
		for (i = 0; i < segments; ++i) {
			float a0 = 2 * (float) M_PI * i / segments, a1 = 2 * (float) M_PI * (i + 1) / segments;
			++diagObjs;
			C2D_DrawLine(cx + rx * cosf(a0), cy + ry * sinf(a0), c, cx + rx * cosf(a1), cy + ry * sinf(a1), c, S, 0);
		}
	}
}

// ---------------------------------------------------------------- text

static void g_text(void* ctx, int x, int y, const char* utf8, uint32_t fore, bool hasBack, uint32_t back, int size, int style,
                   const float* advances, int nAdvances) {
	(void) ctx;
	C2D_Font font = (style & IRONMON_TEXT_BOLD) && fontBold ? fontBold : fontRegular;
	if (!font || !utf8 || !*utf8) {
		return;
	}
	if (!_begin() || !_select(x, y + size / 2)) { // by the text's middle: Team View names sit on the box's top edge
		return;
	}
	// BizHawk font sizes are pixels; the .bcfnt glyphs were made at FONT_PT
	float scale = size * S / FONT_PT;
	float x0 = _x(x), y0 = _y(y);
	C2D_TextBufClear(textBuf);
	C2D_Text text;
	if (!advances) {
		C2D_TextFontParse(&text, font, textBuf, utf8);
		C2D_TextOptimize(&text);
		float w = 0, h = 0;
		C2D_TextGetDimensions(&text, scale, scale, &w, &h);
		if (hasBack && (back >> 24)) {
			_fill(x0, y0, w, h, _c(back));
		}
		if (fore >> 24) {
			diagObjs += strlen(utf8);
			C2D_DrawText(&text, C2D_WithColor, x0, y0, 0, scale, scale, _c(fore));
		}
		if (fore >> 24 && style & IRONMON_TEXT_UNDERLINE) _fill(x0, y0 + h - S, w, S, _c(fore));
		if (fore >> 24 && style & IRONMON_TEXT_STRIKEOUT) _fill(x0, y0 + h / 2, w, S, _c(fore));
		return;
	}
	// ironmon-3ds: one glyph per cell, cells sized by the tracker's width model (see bizhawk-shim.c
	// _textAdvances). A glyph wider than its cell is squeezed horizontally so neighbours never overlap;
	// a narrower one is centred in it.
	enum { MAX_GLYPHS = IRONMON_TEXT_MAX_ADVANCES };
	static C2D_Text glyphs[MAX_GLYPHS];
	static float cellX[MAX_GLYPHS], glyphSx[MAX_GLYPHS];
	float pen = 0, h = size * S;
	int n = 0;
	const unsigned char* p = (const unsigned char*) utf8;
	while (*p && n < nAdvances && n < MAX_GLYPHS) {
		int len = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : (*p >> 3) == 30 ? 4 : 1;
		char one[5] = { 0 };
		for (int i = 0; i < len && p[i]; ++i) {
			one[i] = (char) p[i];
		}
		p += len;
		C2D_TextFontParse(&glyphs[n], font, textBuf, one);
		float gw = 0, gh = 0;
		C2D_TextGetDimensions(&glyphs[n], scale, scale, &gw, &gh);
		float cell = advances[n] >= 0 ? advances[n] * S : gw;
		glyphSx[n] = gw > cell && gw > 0 ? scale * cell / gw : scale;
		cellX[n] = pen + (gw < cell ? (cell - gw) / 2 : 0); // centre narrow glyphs (tabular digits, "1")
		pen += cell;
		++n;
	}
	if (hasBack && (back >> 24)) {
		_fill(x0, y0, pen, h, _c(back));
	}
	if (!(fore >> 24)) {
		return;
	}
	for (int i = 0; i < n; ++i) {
		C2D_DrawText(&glyphs[i], C2D_WithColor, x0 + cellX[i], y0, 0, glyphSx[i], scale, _c(fore));
	}
	if (style & IRONMON_TEXT_UNDERLINE) _fill(x0, y0 + h - S, pen, S, _c(fore));
	if (style & IRONMON_TEXT_STRIKEOUT) _fill(x0, y0 + h / 2, pen, S, _c(fore));
}

// ---------------------------------------------------------------- images

static int _pow2(int v) {
	int p = 8;
	while (p < v) {
		p <<= 1;
	}
	return p;
}

// Morton (Z-order) offset of (x, y) inside an 8x8 GPU tile
static u32 _tileOffset(u32 x, u32 y) {
	return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

static void _evict(size_t need) {
	while (cacheBytes + need > cacheBudget) {
		int victim = -1, i;
		for (i = 0; i < imageCount; ++i) {
			struct CachedImage* e = &images[i];
			// never free a texture the GPU may still read this frame
			if (!e->failed && e->bytes && e->lastUsed != frameNo && (victim < 0 || e->lastUsed < images[victim].lastUsed)) {
				victim = i;
			}
		}
		if (victim < 0) {
			return;
		}
		C3D_TexDelete(&images[victim].tex);
		cacheBytes -= images[victim].bytes;
		images[victim] = images[--imageCount];
	}
}

static struct CachedImage* _getImage(const char* path) {
	int i;
	for (i = 0; i < imageCount; ++i) {
		if (strcmp(images[i].path, path) == 0) {
			images[i].lastUsed = frameNo;
			return images[i].failed ? NULL : &images[i];
		}
	}
	struct IronmonImage img;
	char err[256];
	bool ok = ironmonImageLoad(path, &img, err, sizeof(err));
	if (!ok) {
		_logf("[gui] image failed: %s", err);
	}
	int factor = 1;
	while (ok && (img.width / factor > MAX_TEX || img.height / factor > MAX_TEX)) {
		++factor;
	}
	int w = ok ? img.width / factor : 0, h = ok ? img.height / factor : 0;
	int texW = _pow2(w), texH = _pow2(h);
	size_t bytes = (size_t) texW * texH * 4;
	if (ok) {
		_evict(bytes);
	}
	if (imageCount == MAX_IMAGES) {
		_evict(cacheBudget); // make room in the table
		if (imageCount == MAX_IMAGES) {
			if (ok) {
				ironmonImageFree(&img);
			}
			return NULL;
		}
	}
	struct CachedImage* e = &images[imageCount++];
	memset(e, 0, sizeof(*e));
	snprintf(e->path, sizeof(e->path), "%s", path);
	e->lastUsed = frameNo;
	if (!ok || !C3D_TexInit(&e->tex, texW, texH, GPU_RGBA8)) {
		if (ok) {
			_logf("[gui] no memory for %dx%d texture: %s", texW, texH, path);
			ironmonImageFree(&img);
		}
		e->failed = true;
		return NULL;
	}
	// Upload: image row r goes to tiled texture row r, and v = 1 samples row 0 (so .top = 1 - sy/texH).
	// Same layout as the canvas render target (see ironmonGuiDebugDump). Writing rows bottom-up instead
	// drew every icon upside down (verified 2026-12-19: Treecko icon and GRASS badge on the main screen).
	// Unused texels stay transparent.
	u32* dst = (u32*) e->tex.data;
	memset(dst, 0, bytes);
	int x, y;
	for (y = 0; y < h; ++y) {
		u32 ty = (u32) y;
		for (x = 0; x < w; ++x) {
			u32 p;
			if (factor == 1) {
				p = img.pixels[y * img.width + x];
			} else { // box-filter downscale
				u32 r = 0, g = 0, b = 0, a = 0;
				int dx, dy;
				for (dy = 0; dy < factor; ++dy) {
					for (dx = 0; dx < factor; ++dx) {
						u32 q = img.pixels[(y * factor + dy) * img.width + x * factor + dx];
						r += q >> 24; g += (q >> 16) & 0xFF; b += (q >> 8) & 0xFF; a += q & 0xFF;
					}
				}
				int n = factor * factor;
				p = ((r / n) << 24) | ((g / n) << 16) | ((b / n) << 8) | (a / n);
			}
			dst[(((ty >> 3) * (texW >> 3) + (x >> 3)) << 6) + _tileOffset(x, ty)] = p;
		}
	}
	C3D_TexFlush(&e->tex);
	C3D_TexSetFilter(&e->tex, GPU_NEAREST, GPU_NEAREST);
	C3D_TexSetWrap(&e->tex, GPU_CLAMP_TO_BORDER, GPU_CLAMP_TO_BORDER);
	e->width = img.width;
	e->height = img.height;
	e->factor = factor;
	e->texW = texW;
	e->texH = texH;
	e->bytes = bytes;
	cacheBytes += bytes;
	ironmonImageFree(&img);
	return e;
}

static void g_image(void* ctx, const char* path, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh) {
	(void) ctx;
	struct CachedImage* e = _getImage(path);
	if (!e) {
		return;
	}
	if (sw < 0) sw = e->width;
	if (sh < 0) sh = e->height;
	if (dw < 0) dw = sw;
	if (dh < 0) dh = sh;
	if (!_begin() || !_select(dx, dy + dh / 2)) {
		return;
	}
	float f = (float) e->factor;
	Tex3DS_SubTexture sub = {
		.width = (u16) (sw / f),
		.height = (u16) (sh / f),
		.left = sx / f / e->texW,
		.top = 1.0f - sy / f / e->texH,
		.right = (sx + sw) / f / e->texW,
		.bottom = 1.0f - (sy + sh) / f / e->texH,
	};
	C2D_Image image = { &e->tex, &sub };
	C2D_DrawParams params = {
		.pos = { _x(dx), _y(dy), dw * S, dh * S },
		.center = { 0, 0 },
		.depth = 0,
		.angle = 0,
	};
	++diagObjs;
	C2D_DrawImage(image, &params, NULL);
}

static void _freeImages(bool keepCurrentFrame) {
	int i = 0;
	while (i < imageCount) {
		struct CachedImage* e = &images[i];
		if (keepCurrentFrame && e->lastUsed == frameNo) {
			++i;
			continue;
		}
		if (!e->failed && e->bytes) {
			C3D_TexDelete(&e->tex);
			cacheBytes -= e->bytes;
		}
		images[i] = images[--imageCount];
	}
}

static void g_clear(void* ctx) {
	(void) ctx;
	if (drawing) {
		ironmonGuiClearCurrentTarget(CANVAS_TEX, CANVAS_TEX);
	} else {
		clearPending = true;
	}
}

static void g_clearImageCache(void* ctx) {
	(void) ctx;
	_freeImages(true);
}

// ---------------------------------------------------------------- pop-up overlay (forms.lua)
// Recorded while the forms layer runs, drawn by the panel straight onto the bottom screen (1:1 pixels).

#define OVERLAY_MAX_OPS 2048
#define OVERLAY_TEXT_POOL 32768
struct OverlayOp {
	bool isText;
	bool bold;
	short x, y, w, h;
	u8 size;
	u32 color;  // citro2d color
	int text;   // offset into overlayText
};
static struct OverlayOp overlayOps[OVERLAY_MAX_OPS];
static int overlayCount = 0;
static char overlayPool[OVERLAY_TEXT_POOL];
static int overlayPoolUsed = 0;
static bool overlayFullLogged = false;

static void g_overlayClear(void* ctx) {
	(void) ctx;
	overlayCount = 0;
	overlayPoolUsed = 0;
}

static struct OverlayOp* _overlayOp(void) {
	if (overlayCount >= OVERLAY_MAX_OPS) {
		if (!overlayFullLogged) {
			_logf("[gui] overlay full (%d ops); rest of the pop-up not drawn", OVERLAY_MAX_OPS);
			overlayFullLogged = true;
		}
		return NULL;
	}
	return &overlayOps[overlayCount++];
}

static void g_overlayRect(void* ctx, int x, int y, int w, int h, uint32_t color) {
	(void) ctx;
	if (w <= 0 || h <= 0) {
		return;
	}
	struct OverlayOp* op = _overlayOp();
	if (op) {
		*op = (struct OverlayOp) { .isText = false, .x = x, .y = y, .w = w, .h = h, .color = _c(color) };
	}
}

static void g_overlayText(void* ctx, int x, int y, const char* utf8, uint32_t color, int size, bool bold) {
	(void) ctx;
	int len = (int) strlen(utf8);
	if (!len || overlayPoolUsed + len + 1 > OVERLAY_TEXT_POOL) {
		return;
	}
	struct OverlayOp* op = _overlayOp();
	if (!op) {
		return;
	}
	memcpy(&overlayPool[overlayPoolUsed], utf8, len + 1);
	*op = (struct OverlayOp) { .isText = true, .bold = bold, .x = x, .y = y, .size = size, .color = _c(color), .text = overlayPoolUsed };
	overlayPoolUsed += len + 1;
}

static float g_measureText(void* ctx, const char* utf8, int size, bool bold) {
	(void) ctx;
	C2D_Font font = bold && fontBold ? fontBold : fontRegular;
	if (!ready || !font || !utf8 || !*utf8) {
		return 0;
	}
	C2D_TextBufClear(textBuf);
	C2D_Text text;
	C2D_TextFontParse(&text, font, textBuf, utf8);
	float w = 0, h = 0;
	C2D_TextGetDimensions(&text, size / FONT_PT, size / FONT_PT, &w, &h);
	return w;
}

bool ironmonGuiPresentOverlay(void) {
	if (!ready || !overlayCount) {
		return false;
	}
	int i;
	for (i = 0; i < overlayCount; ++i) {
		const struct OverlayOp* op = &overlayOps[i];
		if (!op->isText) {
			C2D_DrawRectSolid(op->x, op->y, 0, op->w, op->h, op->color);
			continue;
		}
		C2D_Font font = op->bold && fontBold ? fontBold : fontRegular;
		if (!font) {
			continue;
		}
		C2D_TextBufClear(textBuf);
		C2D_Text text;
		C2D_TextFontParse(&text, font, textBuf, &overlayPool[op->text]);
		float scale = op->size / FONT_PT;
		C2D_DrawText(&text, C2D_WithColor, op->x, op->y, 0, scale, scale, op->color);
	}
	return true;
}

void ironmonGuiPresentStrip(float x0, const char* const* labels, const bool* enabled, int n, int pressed) {
	if (!ready || n <= 0) {
		return;
	}
	const float gap = 6, screenW = 320, screenH = 240;
	float w = screenW - x0 - 2 * gap;
	float h = (screenH - (n + 1) * gap) / n;
	int i;
	for (i = 0; i < n; ++i) {
		float x = x0 + gap, y = gap + i * (h + gap);
		bool on = enabled[i];
		u32 edge = on ? C2D_Color32(0x5C, 0x66, 0x78, 0xFF) : C2D_Color32(0x34, 0x38, 0x40, 0xFF);
		u32 fill = !on ? C2D_Color32(0x1C, 0x1F, 0x24, 0xFF)
		         : (i == pressed ? C2D_Color32(0x34, 0x50, 0x6E, 0xFF) : C2D_Color32(0x2B, 0x31, 0x3C, 0xFF));
		u32 ink = on ? C2D_Color32(0xE8, 0xE8, 0xE8, 0xFF) : C2D_Color32(0x6A, 0x70, 0x78, 0xFF);
		C2D_DrawRectSolid(x, y, 0, w, h, edge);
		C2D_DrawRectSolid(x + 1, y + 1, 0, w - 2, h - 2, fill);
		if (fontBold || fontRegular) {
			C2D_TextBufClear(textBuf);
			C2D_Text text;
			C2D_TextFontParse(&text, fontBold ? fontBold : fontRegular, textBuf, labels[i]);
			float scale = 13 / FONT_PT, tw = 0, th = 0;
			C2D_TextGetDimensions(&text, scale, scale, &tw, &th);
			C2D_DrawText(&text, C2D_WithColor | C2D_AlignCenter, x + w / 2, y + (h - th) / 2, 0, scale, scale, ink);
		}
	}
}

static const struct IronmonGui BACKEND = {
	.ctx = NULL,
	.rect = g_rect,
	.line = g_line,
	.pixel = g_pixel,
	.ellipse = g_ellipse,
	.text = g_text,
	.image = g_image,
	.clear = g_clear,
	.clearImageCache = g_clearImageCache,
	.overlayClear = g_overlayClear,
	.overlayRect = g_overlayRect,
	.overlayText = g_overlayText,
	.measureText = g_measureText,
};

// ---------------------------------------------------------------- lifecycle

bool ironmonGuiInit(void (*log)(const char* line)) {
	logLine = log;
	if (ready) {
		return true;
	}
	if (!C3D_TexInitVRAM(&canvasTex, CANVAS_TEX, CANVAS_TEX, GPU_RGBA8)) {
		_logf("[gui] no VRAM for the canvas");
		return false;
	}
	C3D_TexSetFilter(&canvasTex, GPU_NEAREST, GPU_NEAREST);
	canvas = C3D_RenderTargetCreateFromTex(&canvasTex, GPU_TEXFACE_2D, 0, -1);
	if (!canvas) {
		C3D_TexDelete(&canvasTex);
		_logf("[gui] could not create the canvas render target");
		return false;
	}
	canvasSub = (Tex3DS_SubTexture) {
		.width = CANVAS_W,
		.height = CANVAS_H,
		.left = 0,
		.top = 1.0f,
		.right = (float) CANVAS_W / CANVAS_TEX,
		.bottom = 1.0f - (float) CANVAS_H / CANVAS_TEX,
	};
	textBuf = C2D_TextBufNew(4096);
	fontRegular = C2D_FontLoad(IRONMON_FONT_REGULAR);
	fontBold = C2D_FontLoad(IRONMON_FONT_BOLD);
	if (!fontRegular) {
		_logf("[gui] font missing: " IRONMON_FONT_REGULAR " (text will not draw)");
	}
	// Texture cache budget: a quarter of the linear memory free right now, capped at 32 MB
	cacheBudget = linearSpaceFree() / 4;
	if (cacheBudget > 32u << 20) {
		cacheBudget = 32u << 20;
	}
	_logf("[gui] ready; image cache budget %u KB (linear free %u KB)", (unsigned) (cacheBudget >> 10),
	      (unsigned) (linearSpaceFree() >> 10));
	clearPending = true;
	ready = true;
	return true;
}

void ironmonGuiDeinit(void) {
	if (!ready) {
		return;
	}
	_freeImages(false);
	if (fontRegular) C2D_FontFree(fontRegular);
	if (fontBold) C2D_FontFree(fontBold);
	fontRegular = fontBold = NULL;
	C2D_TextBufDelete(textBuf);
	textBuf = NULL;
	if (screenTarget) {
		C3D_RenderTargetDelete(screenTarget);
		C3D_TexDelete(&screenTex);
		screenTarget = NULL;
	}
	C3D_RenderTargetDelete(canvas);
	canvas = NULL;
	C3D_TexDelete(&canvasTex);
	ready = false;
	everDrawn = false;
}

const struct IronmonGui* ironmonGuiBackend(void) {
	return ready ? &BACKEND : NULL;
}

void ironmonGuiEndFrame(void) {
	if ((ironmonGuiDiag & 1) && frameNo < 600 && diagObjs) {
		_logf("[diag] frame %u: %u objects", (unsigned) frameNo, diagObjs);
	}
	diagObjs = 0;
	++frameNo;
	if (!drawing) {
		return;
	}
	C2D_Flush();
	ironmonGuiFlushLinear("canvas");
	ctrRestoreState();
	drawing = false;
}

void ironmonGuiSetEnabled(bool on) {
	enabled = on;
}

void ironmonGuiReset(void) {
	clearPending = true;
	everDrawn = false;
}

void ironmonGuiDebugDump(void) {
	_finishScreenDump();
	if ((ironmonGuiDiag & 2) && ready && everDrawn) {
		static const u32 at[] = { 10, 20, 30, 45, 60, 75, 90, 120, 150, 180, 240, 360, 600 };
		size_t i;
		for (i = 0; i < sizeof(at) / sizeof(*at); ++i) {
			if (frameNo == at[i]) {
				char path[48];
				snprintf(path, sizeof(path), "/ironmon/canvas-%04u.png", (unsigned) frameNo);
				ironmonGuiDumpCanvas(path);
			}
		}
	}
	// Checking the SD card every frame is wasteful; once a second is plenty for a debug trigger
	if (!ready || !everDrawn || frameNo % 60) {
		return;
	}
	struct stat st;
	if (stat(IRONMON_DUMP_TRIGGER, &st) != 0) {
		return;
	}
	remove(IRONMON_DUMP_TRIGGER);
	ironmonGuiDumpCanvas(IRONMON_DUMP_PATH);
}

// Writes the top-left w x h of a tiled RGBA8 render-target texture as a PNG. Render targets store rows
// top-down (verified 2026-12-19: bottom-up gave an upside-down dump).
static bool _writeTargetPng(const C3D_Tex* tex, int w, int h, const char* path) {
	uint8_t* rgba = malloc(w * h * 4);
	if (!rgba) {
		_logf("[gui] dump: out of memory");
		return false;
	}
	const u32* src = (const u32*) tex->data;
	int x, y;
	for (y = 0; y < h; ++y) {
		for (x = 0; x < w; ++x) {
			u32 p = src[(((y >> 3) * (tex->width >> 3) + (x >> 3)) << 6) + _tileOffset(x, y)];
			uint8_t* o = &rgba[(y * w + x) * 4];
			o[0] = p >> 24;
			o[1] = (p >> 16) & 0xFF;
			o[2] = (p >> 8) & 0xFF;
			o[3] = p & 0xFF;
		}
	}
	png_image img;
	memset(&img, 0, sizeof(img));
	img.version = PNG_IMAGE_VERSION;
	img.width = w;
	img.height = h;
	img.format = PNG_FORMAT_RGBA;
	bool ok = png_image_write_to_file(&img, path, 0, rgba, 0, NULL);
	if (ok) {
		_logf("[gui] dump: wrote %s", path);
	} else {
		_logf("[gui] dump failed: %s", img.message);
	}
	free(rgba);
	return ok;
}

// Same, for an RGB565 target (16-bit tiled texels).
static bool _writeTargetPng565(const C3D_Tex* tex, int w, int h, const char* path) {
	uint8_t* rgba = malloc(w * h * 4);
	if (!rgba) {
		_logf("[gui] dump: out of memory");
		return false;
	}
	const u16* src = (const u16*) tex->data;
	int x, y;
	for (y = 0; y < h; ++y) {
		for (x = 0; x < w; ++x) {
			u16 p = src[(((y >> 3) * (tex->width >> 3) + (x >> 3)) << 6) + _tileOffset(x, y)];
			uint8_t* o = &rgba[(y * w + x) * 4];
			o[0] = ((p >> 11) & 0x1F) * 255 / 31;
			o[1] = ((p >> 5) & 0x3F) * 255 / 63;
			o[2] = (p & 0x1F) * 255 / 31;
			o[3] = 0xFF;
		}
	}
	png_image img;
	memset(&img, 0, sizeof(img));
	img.version = PNG_IMAGE_VERSION;
	img.width = w;
	img.height = h;
	img.format = PNG_FORMAT_RGBA;
	bool ok = png_image_write_to_file(&img, path, 0, rgba, 0, NULL);
	_logf(ok ? "[gui] dump: wrote %s" : "[gui] dump failed: %s", ok ? path : img.message);
	free(rgba);
	return ok;
}

bool ironmonGuiDumpCanvas(const char* path) {
	if (!ready || !everDrawn) {
		return false;
	}
	return _writeTargetPng(&canvasTex, CANVAS_W, CANVAS_H, path);
}

// ---- whole bottom-screen capture (testing aid): the panel draws its frame a second time into this
// off-screen target; the PNG is written at the start of the next frame, once the GPU has finished.
#define SCREEN_W 320
#define SCREEN_H 240
static char screenDumpPath[64];
static enum { SCREEN_DUMP_NONE, SCREEN_DUMP_REQUESTED, SCREEN_DUMP_RENDERED } screenDumpState = SCREEN_DUMP_NONE;

void ironmonGuiRequestScreenDump(const char* path) {
	snprintf(screenDumpPath, sizeof(screenDumpPath), "%s", path);
	screenDumpState = SCREEN_DUMP_REQUESTED;
	_logf("[gui] screen dump requested: %s", path);
}

C3D_RenderTarget* ironmonGuiScreenDumpTarget(void) {
	if (!ready || screenDumpState != SCREEN_DUMP_REQUESTED) {
		return NULL;
	}
	if (!screenTarget) {
		// RGB565 (256 KB), not RGBA8 (512 KB): mGBA leaves under 512 KB of VRAM free (seen in Azahar), and
		// citro3d render targets must be in VRAM (a linear-memory texture failed). Colours lose a few bits.
		if (!C3D_TexInitVRAM(&screenTex, 512, 256, GPU_RGB565)) {
			_logf("[gui] screen dump: no VRAM (%u bytes free)", (unsigned) vramSpaceFree());
			screenDumpState = SCREEN_DUMP_NONE;
			return NULL;
		}
		screenTarget = C3D_RenderTargetCreateFromTex(&screenTex, GPU_TEXFACE_2D, 0, -1);
		if (!screenTarget) {
			_logf("[gui] screen dump: could not create render target");
			C3D_TexDelete(&screenTex);
			screenDumpState = SCREEN_DUMP_NONE;
			return NULL;
		}
	}
	screenDumpState = SCREEN_DUMP_RENDERED;
	return screenTarget;
}

static void _finishScreenDump(void) {
	if (screenDumpState != SCREEN_DUMP_RENDERED || !screenTarget) {
		return;
	}
	_writeTargetPng565(&screenTex, SCREEN_W, SCREEN_H, screenDumpPath);
	// Kept for the next capture and freed in ironmonGuiDeinit: this runs inside a GPU frame, where
	// C3D_RenderTargetDelete panics (citro3d checks inFrame; deleting here froze the app in Azahar).
	screenDumpState = SCREEN_DUMP_NONE;
}

bool ironmonGuiPresent(float x, float y) {
	if (!ready || !everDrawn) {
		return false;
	}
	if (ironmonGuiFix & 8) { // test: never sample the canvas
		return true;
	}
	C2D_Image image = { &canvasTex, &canvasSub };
	C2D_DrawImageAt(image, x, y, 0, NULL, 1.0f, 1.0f);
	return true;
}

// Test/fix candidate (ironmonDiagFix bit 16): after the panel has drawn, bind a small dummy texture to unit 0 so the
// canvas is not the bound texture when the tracker next renders into it.
static C3D_Tex dummyTex;
static bool dummyReady = false;
extern u32 __ctru_linear_heap, __ctru_linear_heap_size;
// Test/fix candidate (ironmonDiagFix bit 32): write the CPU cache back for the whole linear heap right after
// citro2d has written its vertices, with the kernel call (no GSP size limits). Logs the first results.
void ironmonGuiFlushLinear(const char* where) {
	if (!(ironmonGuiFix & 32)) {
		return;
	}
	static int logged = 0;
	Result r = svcFlushProcessDataCache(CUR_PROCESS_HANDLE, __ctru_linear_heap, __ctru_linear_heap_size);
	if (logged < 2) {
		Result g = GSPGPU_FlushDataCache((const void*) __ctru_linear_heap, __ctru_linear_heap_size);
		_logf("[diag] flush at %s: linear heap 0x%08lX size %lu KB, svc result 0x%08lX, GSP result 0x%08lX", where,
		      (unsigned long) __ctru_linear_heap, (unsigned long) (__ctru_linear_heap_size >> 10), (unsigned long) r,
		      (unsigned long) g);
		++logged;
	}
}

void ironmonGuiUnbindCanvas(void) {
	if (!(ironmonGuiFix & 16)) {
		return;
	}
	if (!dummyReady) {
		if (!C3D_TexInit(&dummyTex, 8, 8, GPU_RGBA8)) {
			return;
		}
		memset(dummyTex.data, 0, dummyTex.size);
		C3D_TexFlush(&dummyTex);
		dummyReady = true;
	}
	C3D_TexBind(0, &dummyTex);
}
