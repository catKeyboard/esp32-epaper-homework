#include "epd_jd79668.h"
#include "config.h"
#include <Arduino.h>
#include <SPI.h>

namespace epd {

static const int ROW_BYTES = EPD_W / 4;  // 100

static void cmd(uint8_t c) {
  digitalWrite(PIN_EPD_DC, LOW);
  digitalWrite(PIN_EPD_CS, LOW);
  SPI.transfer(c);
  digitalWrite(PIN_EPD_CS, HIGH);
}

static void data(uint8_t d) {
  digitalWrite(PIN_EPD_DC, HIGH);
  digitalWrite(PIN_EPD_CS, LOW);
  SPI.transfer(d);
  digitalWrite(PIN_EPD_CS, HIGH);
}

// 刷新等待期间的回调（用于继续处理 Web 请求），未设置时为空
static void (*s_busyHook)() = nullptr;

// BUSY 低=忙：等待变高（空闲）
static bool waitIdle(uint32_t timeout_ms) {
  uint32_t t0 = millis();
  while (digitalRead(PIN_EPD_BUSY) == LOW) {
    if (millis() - t0 > timeout_ms) return false;
    if (s_busyHook) s_busyHook(); else delay(5);
  }
  return true;
}

static void reset() {
  digitalWrite(PIN_EPD_RST, HIGH); delay(100);
  digitalWrite(PIN_EPD_RST, LOW);  delay(20);
  digitalWrite(PIN_EPD_RST, HIGH); delay(100);
}

void setBusyHook(void (*fn)()) { s_busyHook = fn; }

bool init() {
  reset();
  cmd(0x4D); data(0x78);
  cmd(0x00); data(0x0F); data(0x29);
  cmd(0x06);
  data(0x0D); data(0x12); data(0x24); data(0x25);
  data(0x12); data(0x29); data(0x10);
  cmd(0x30); data(0x08);
  cmd(0x50); data(0x37);
  cmd(0x61);
  data(EPD_W / 256); data(EPD_W % 256);
  data(EPD_H / 256); data(EPD_H % 256);
  cmd(0xAE); data(0xCF);
  cmd(0xB0); data(0x13);
  cmd(0xBD); data(0x07);
  cmd(0xBE); data(0xFE);
  cmd(0xE9); data(0x01);
  cmd(0x04);
  if (!waitIdle(5000)) return false;
  return true;
}

bool display(const uint8_t *frame, size_t len) {
  cmd(0x10);
  digitalWrite(PIN_EPD_DC, HIGH);
  digitalWrite(PIN_EPD_CS, LOW);
  SPI.transferBytes(frame, nullptr, len);
  digitalWrite(PIN_EPD_CS, HIGH);

  cmd(0x12);
  data(0x00);
  delay(300);          // 等面板拉低 BUSY
  if (!waitIdle(REFRESH_FULL_MS)) return false;
  return true;
}

void sleep() {
  cmd(0x02); data(0x00);
  waitIdle(3000);
  cmd(0x07); data(0xA5);
}

}  // namespace epd
