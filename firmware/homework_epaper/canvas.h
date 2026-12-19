#pragma once
#include "config.h"
#include "epd_jd79668.h"
#include <stdint.h>
#include <string.h>

// 400x300 2bit 帧缓冲画布（四色），UTF-8 中英混排文字
class Canvas {
 public:
  static const int W = EPD_W;
  static const int H = EPD_H;

  void clear(uint8_t color);
  void px(int x, int y, uint8_t color);
  void fillRect(int x, int y, int w, int h, uint8_t color);
  void rect(int x, int y, int w, int h, uint8_t color);
  void hline(int x, int y, int w, uint8_t color);
  void vline(int x, int y, int h, uint8_t color);

  // UTF-8 文字（中英混排）。color=前景, bg=背景色, bg 传 -1 表示透明
  void text16(int x, int y, const char *utf8, uint8_t color, int bg = -1);
  void text24(int x, int y, const char *utf8, uint8_t color, int bg = -1);
  // 文本宽度（像素）
  static int width16(const char *utf8);
  static int width24(const char *utf8);
  // 自动换行绘制，返回结束 y。boxW 为排版宽度；首行从 firstX 起，后续行从 restX 起
  int text16Wrap(int firstX, int restX, int y, int boxW, int lineH,
                 const char *utf8, uint8_t color, int maxLines = 100);

  // 遍历 UTF-8：取下一个码点，返回字节数；cp=-1 结束
  static int nextCp(const char *s, int32_t *cp);

  uint8_t buf[EPD_H][EPD_W / 4];
};
