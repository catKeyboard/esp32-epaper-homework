#pragma once
#include <stdint.h>

// 点阵字库访问（数据在 font_cn16.h / font_cn24.h，PROGMEM）
namespace cnfont {

// 返回 1 找到；0 未找到（子集外汉字）。glyph=字模指针(PROGMEM)，adv=前进宽度(像素)
int glyph16(int32_t cp, const uint8_t **glyph, int *adv);
int glyph24(int32_t cp, const uint8_t **glyph, int *adv);

}  // namespace cnfont
