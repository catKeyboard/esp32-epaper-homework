#include "cnfont.h"
#include "font_cn16.h"
#include "font_cn24.h"
#include <pgmspace.h>

namespace {

// 二分查找 unicode 表
int findIdx(const uint16_t *table, int count, int32_t cp) {
  int lo = 0, hi = count - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    uint16_t v = pgm_read_word(&table[mid]);
    if (v == cp) return mid;
    if (v < cp) lo = mid + 1;
    else hi = mid - 1;
  }
  return -1;
}

}  // namespace

namespace cnfont {

int glyph16(int32_t cp, const uint8_t **glyph, int *adv) {
  if (cp < 0x2E80) {  // ASCII / 拉丁
    if (cp >= FONT16_ASCII_FIRST && cp < FONT16_ASCII_FIRST + FONT16_ASCII_COUNT) {
      *glyph = &font16_ascii[(cp - FONT16_ASCII_FIRST) * 16];
      *adv = 8;
      return 1;
    }
    return 0;
  }
  int idx = findIdx(font16_unicode, FONT16_CN_COUNT, cp);
  if (idx < 0) return 0;
  *glyph = &font16_cn[idx * 32];
  *adv = 16;
  return 1;
}

int glyph24(int32_t cp, const uint8_t **glyph, int *adv) {
  if (cp < 0x2E80) {
    if (cp >= FONT24_ASCII_FIRST && cp < FONT24_ASCII_FIRST + FONT24_ASCII_COUNT) {
      *glyph = &font24_ascii[(cp - FONT24_ASCII_FIRST) * 48];
      *adv = 12;
      return 1;
    }
    return 0;
  }
  int idx = findIdx(font24_unicode, FONT24_CN_COUNT, cp);
  if (idx < 0) return 0;
  *glyph = &font24_cn[idx * 72];
  *adv = 24;
  return 1;
}

}  // namespace cnfont
