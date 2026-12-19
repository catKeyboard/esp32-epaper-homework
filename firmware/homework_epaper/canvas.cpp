#include "canvas.h"
#include "cnfont.h"
#include <pgmspace.h>

void Canvas::clear(uint8_t color) {
  uint8_t packed = (uint8_t)((color << 6) | (color << 4) | (color << 2) | color);
  memset(buf, packed, sizeof(buf));
}

void Canvas::px(int x, int y, uint8_t color) {
  if ((unsigned)x >= W || (unsigned)y >= H) return;
  uint8_t *p = &buf[y][x >> 2];
  int shift = 6 - ((x & 3) << 1);
  *p = (uint8_t)((*p & ~(0x3 << shift)) | ((color & 0x3) << shift));
}

void Canvas::fillRect(int x, int y, int w, int h, uint8_t color) {
  int x1 = x + w, y1 = y + h;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  uint8_t packed = (uint8_t)((color << 6) | (color << 4) | (color << 2) | color);
  for (int j = y; j < y1; j++) {
    for (int i = x; i < x1; i++) {
      uint8_t *p = &buf[j][i >> 2];
      int shift = 6 - ((i & 3) << 1);
      *p = (uint8_t)((*p & ~(0x3 << shift)) | (packed & (0x3 << shift)));
    }
  }
}

void Canvas::rect(int x, int y, int w, int h, uint8_t color) {
  hline(x, y, w, color);
  hline(x, y + h - 1, w, color);
  vline(x, y, h, color);
  vline(x + w - 1, y, h, color);
}

void Canvas::hline(int x, int y, int w, uint8_t color) {
  for (int i = 0; i < w; i++) px(x + i, y, color);
}

void Canvas::vline(int x, int y, int h, uint8_t color) {
  for (int j = 0; j < h; j++) px(x, y + j, color);
}

int Canvas::nextCp(const char *s, int32_t *cp) {
  const uint8_t *p = (const uint8_t *)s;
  if (*p == 0) { *cp = -1; return 0; }
  if (*p < 0x80) { *cp = *p; return 1; }
  if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
    *cp = ((*p & 0x1F) << 6) | (p[1] & 0x3F);
    return 2;
  }
  if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
    *cp = ((*p & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    return 3;
  }
  if ((*p & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 &&
      (p[3] & 0xC0) == 0x80) {
    *cp = ((*p & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
    return 4;
  }
  *cp = *p;  // 非法字节按 ASCII 透传
  return 1;
}

// 绘制单个码点字模。返回前进宽度。找不到字模返回 0
static int drawGlyph16(Canvas &cv, int x, int y, int32_t cp, uint8_t color, int bg) {
  const uint8_t *glyph;
  int adv;
  if (cnfont::glyph16(cp, &glyph, &adv) == 0) return 0;
  int bytes = adv / 8;
  for (int row = 0; row < 16; row++) {
    for (int col = 0; col < adv; col++) {
      int byte = col >> 3, bit = 7 - (col & 7);
      bool on = pgm_read_byte(&glyph[row * bytes + byte]) & (1 << bit);
      if (on) cv.px(x + col, y + row, color);
      else if (bg >= 0) cv.px(x + col, y + row, (uint8_t)bg);
    }
  }
  return adv;
}

static int drawGlyph24(Canvas &cv, int x, int y, int32_t cp, uint8_t color, int bg) {
  const uint8_t *glyph;
  int adv;
  if (cnfont::glyph24(cp, &glyph, &adv) == 0) return 0;
  int bytes = adv / 8;
  for (int row = 0; row < 24; row++) {
    for (int col = 0; col < adv; col++) {
      int byte = col >> 3, bit = 7 - (col & 7);
      bool on = pgm_read_byte(&glyph[row * bytes + byte]) & (1 << bit);
      if (on) cv.px(x + col, y + row, color);
      else if (bg >= 0) cv.px(x + col, y + row, (uint8_t)bg);
    }
  }
  return adv;
}

void Canvas::text16(int x, int y, const char *utf8, uint8_t color, int bg) {
  const char *s = utf8;
  int32_t cp;
  while (*s) {
    int n = nextCp(s, &cp);
    if (cp == '\n') break;
    int adv = drawGlyph16(*this, x, y, cp, color, bg);
    if (adv == 0) adv = 8;  // 缺字方块占位
    x += adv;
    s += n;
  }
}

void Canvas::text24(int x, int y, const char *utf8, uint8_t color, int bg) {
  const char *s = utf8;
  int32_t cp;
  while (*s) {
    int n = nextCp(s, &cp);
    if (cp == '\n') break;
    int adv = drawGlyph24(*this, x, y, cp, color, bg);
    if (adv == 0) adv = 12;
    x += adv;
    s += n;
  }
}

static int cpWidth16(int32_t cp) { return cp < 0x2000 ? 8 : 16; }

int Canvas::width16(const char *utf8) {
  int w = 0;
  const char *s = utf8;
  int32_t cp;
  while (*s) {
    int n = nextCp(s, &cp);
    if (cp == '\n') break;
    w += cpWidth16(cp);
    s += n;
  }
  return w;
}

int Canvas::width24(const char *utf8) {
  int w = 0;
  const char *s = utf8;
  int32_t cp;
  while (*s) {
    int n = nextCp(s, &cp);
    if (cp == '\n') break;
    w += (cp < 0x2000) ? 12 : 24;
    s += n;
  }
  return w;
}

int Canvas::text16Wrap(int firstX, int restX, int y, int boxW, int lineH,
                       const char *utf8, uint8_t color, int maxLines) {
  const char *s = utf8;
  int32_t cp;
  int x = firstX;
  int x0 = firstX;
  int lines = 0;
  while (*s && lines < maxLines) {
    int n = nextCp(s, &cp);
    if (cp == '\n') {
      y += lineH; lines++; x = restX; x0 = restX; s += n;
      continue;
    }
    int adv = (cp < 0x2000) ? 8 : 16;
    if (x + adv > x0 + boxW) {  // 换行
      y += lineH; lines++; x = restX; x0 = restX;
      if (lines >= maxLines) break;
    }
    int d = drawGlyph16(*this, x, y, cp, color, -1);
    x += d ? d : adv;
    s += n;
  }
  return y + lineH;
}
