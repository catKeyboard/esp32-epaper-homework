/*
 * 4.2 寸 400x300 四色墨水屏（JD79668）四色验收测试
 *
 * 接线（ESP32-C3 -> 转接板）:
 *   GPIO4  SCK    GPIO6  DIN    GPIO7  CS
 *   GPIO1  DC     GPIO2  RST    GPIO10 BUSY
 *   3V3 VCC      GND GND
 *
 * 已确认事项：
 *   - Flash 引导模式必须 DIO（QIO 无法启动，曾导致"固件不运行"假象）
 *   - BUSY 极性：低电平=忙，高电平=空闲（等变高）
 *   - V1 初始化序列可用（实测能刷新）
 *
 * 数据格式: 2bit/像素，1 字节 4 像素，高 2 位为左边像素；0黑 1白 2黄 3红
 */

#include <SPI.h>
#include <WiFi.h>

static const int PIN_SCK  = 4;
static const int PIN_MOSI = 6;
static const int PIN_CS   = 7;
static const int PIN_DC   = 1;
static const int PIN_RST  = 2;
static const int PIN_BUSY = 10;

static const int EPD_W = 400;
static const int EPD_H = 300;
static const int EPD_ROW_BYTES = EPD_W / 4;
static const int EPD_BUF_SIZE  = EPD_ROW_BYTES * EPD_H;

enum EpdColor : uint8_t { EPD_BLACK = 0, EPD_WHITE = 1, EPD_YELLOW = 2, EPD_RED = 3 };

static uint8_t frame[EPD_BUF_SIZE];

// ---------------- 底层 ----------------
static void epdCmd(uint8_t c) {
  digitalWrite(PIN_DC, LOW);
  digitalWrite(PIN_CS, LOW);
  SPI.transfer(c);
  digitalWrite(PIN_CS, HIGH);
}

static void epdData(uint8_t d) {
  digitalWrite(PIN_DC, HIGH);
  digitalWrite(PIN_CS, LOW);
  SPI.transfer(d);
  digitalWrite(PIN_CS, HIGH);
}

// BUSY 极性: 低=忙。等待变高(空闲)。返回 false=超时
static bool epdWaitIdle(const char *tag, uint32_t timeout_ms = 40000) {
  uint32_t t0 = millis();
  while (digitalRead(PIN_BUSY) == LOW) {
    if (millis() - t0 > timeout_ms) {
      Serial.printf("[EPD] waitIdle(%s) TIMEOUT, BUSY stuck LOW\n", tag);
      return false;
    }
    delay(5);
  }
  Serial.printf("[EPD] waitIdle(%s) ok, %lu ms\n", tag, (unsigned long)(millis() - t0));
  return true;
}

static void epdReset() {
  digitalWrite(PIN_RST, HIGH); delay(100);
  digitalWrite(PIN_RST, LOW);  delay(20);
  digitalWrite(PIN_RST, HIGH); delay(100);
}

static void epdInit() {
  epdReset();
  epdCmd(0x4D); epdData(0x78);
  epdCmd(0x00); epdData(0x0F); epdData(0x29);
  epdCmd(0x06);
  epdData(0x0D); epdData(0x12); epdData(0x24); epdData(0x25);
  epdData(0x12); epdData(0x29); epdData(0x10);
  epdCmd(0x30); epdData(0x08);
  epdCmd(0x50); epdData(0x37);
  epdCmd(0x61);
  epdData(EPD_W / 256); epdData(EPD_W % 256);
  epdData(EPD_H / 256); epdData(EPD_H % 256);
  epdCmd(0xAE); epdData(0xCF);
  epdCmd(0xB0); epdData(0x13);
  epdCmd(0xBD); epdData(0x07);
  epdCmd(0xBE); epdData(0xFE);
  epdCmd(0xE9); epdData(0x01);
  epdCmd(0x04);                 // power on
  epdWaitIdle("power-on");
  Serial.printf("[EPD] after init, BUSY=%d (1=idle)\n", digitalRead(PIN_BUSY));
}

static void epdSendFrame() {
  epdCmd(0x10);
  digitalWrite(PIN_DC, HIGH);
  digitalWrite(PIN_CS, LOW);
  SPI.transfer(frame, EPD_BUF_SIZE);
  digitalWrite(PIN_CS, HIGH);
}

static bool epdRefresh() {
  epdSendFrame();
  epdCmd(0x12);
  epdData(0x00);
  // 等 300ms 让面板拉低 BUSY，再等它变高（刷新结束）
  delay(300);
  int busyDuring = digitalRead(PIN_BUSY);
  bool ok = epdWaitIdle("refresh");
  Serial.printf("[EPD] refresh %s, BUSY during=%d after=%d\n",
                ok ? "done" : "TIMEOUT", busyDuring, digitalRead(PIN_BUSY));
  return ok;
}

static void epdSleep() {
  epdCmd(0x02); epdData(0x00);
  epdWaitIdle("power-off");
  epdCmd(0x07); epdData(0xA5);
  Serial.println("[EPD] sleep");
}

// ---------------- 绘制 ----------------
static inline void putPixel(int x, int y, uint8_t color) {
  if (x < 0 || x >= EPD_W || y < 0 || y >= EPD_H) return;
  uint8_t *p = &frame[y * EPD_ROW_BYTES + (x >> 2)];
  int shift = 6 - ((x & 3) << 1);
  *p = (uint8_t)((*p & ~(0x3 << shift)) | ((color & 0x3) << shift));
}

static void fillScreen(uint8_t color) {
  uint8_t packed = (uint8_t)((color << 6) | (color << 4) | (color << 2) | color);
  memset(frame, packed, EPD_BUF_SIZE);
}

static void fillRect(int x, int y, int w, int h, uint8_t color) {
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) putPixel(i, j, color);
}

static void drawRect(int x, int y, int w, int h, uint8_t color) {
  for (int i = x; i < x + w; i++) { putPixel(i, y, color); putPixel(i, y + h - 1, color); }
  for (int j = y; j < y + h; j++) { putPixel(x, j, color); putPixel(x + w - 1, j, color); }
}

struct Glyph5x7 { char c; uint8_t col[5]; };
static const Glyph5x7 FONT5X7[] = {
  {'A', {0x7C, 0x12, 0x11, 0x12, 0x7C}},
  {'B', {0x7F, 0x49, 0x49, 0x49, 0x36}},
  {'C', {0x3E, 0x41, 0x41, 0x41, 0x22}},
  {'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}},
  {'E', {0x7F, 0x49, 0x49, 0x49, 0x41}},
  {'H', {0x7F, 0x08, 0x08, 0x08, 0x7F}},
  {'I', {0x00, 0x41, 0x7F, 0x41, 0x00}},
  {'K', {0x7F, 0x08, 0x14, 0x22, 0x41}},
  {'L', {0x7F, 0x40, 0x40, 0x40, 0x40}},
  {'O', {0x3E, 0x41, 0x41, 0x41, 0x3E}},
  {'R', {0x7F, 0x09, 0x19, 0x29, 0x46}},
  {'T', {0x01, 0x01, 0x7F, 0x01, 0x01}},
  {'W', {0x3F, 0x40, 0x38, 0x40, 0x3F}},
  {'Y', {0x07, 0x08, 0x70, 0x08, 0x07}},
  {' ', {0x00, 0x00, 0x00, 0x00, 0x00}},
};

static const uint8_t *findGlyph(char c) {
  for (size_t i = 0; i < sizeof(FONT5X7) / sizeof(FONT5X7[0]); i++)
    if (FONT5X7[i].c == c) return FONT5X7[i].col;
  return FONT5X7[0].col;
}

static void drawText(int x, int y, const char *s, uint8_t color, int scale) {
  for (; *s; s++) {
    const uint8_t *g = findGlyph(*s);
    for (int col = 0; col < 5; col++)
      for (int row = 0; row < 7; row++)
        if (g[col] & (1 << row))
          fillRect(x + col * scale, y + row * scale, scale, scale, color);
    x += 6 * scale;
  }
}

static void drawTestPattern() {
  fillScreen(EPD_WHITE);
  fillRect(0,   0,   200, 150, EPD_BLACK);   // 左上 黑
  fillRect(200, 0,   200, 150, EPD_RED);     // 右上 红
  fillRect(0,   150, 200, 150, EPD_YELLOW);  // 左下 黄

  drawText(16,  16,  "BLACK",  EPD_WHITE, 4);
  drawText(216, 16,  "RED",    EPD_WHITE, 4);
  drawText(16,  166, "YELLOW", EPD_BLACK, 4);
  drawText(216, 166, "WHITE",  EPD_RED,   4);

  // 右下白区：四色小色块
  for (int i = 0; i < 4; i++)
    fillRect(216 + i * 44, 200, 40, 40, (uint8_t)i);
  drawRect(216, 200, 176, 40, EPD_BLACK);

  // 字节打包校验条：每 4 像素一组 黑/白/红/黄
  for (int x = 200; x < 396; x += 4) {
    putPixel(x,     270, EPD_BLACK);
    putPixel(x + 1, 270, EPD_WHITE);
    putPixel(x + 2, 270, EPD_RED);
    putPixel(x + 3, 270, EPD_YELLOW);
    putPixel(x,     276, EPD_RED);
    putPixel(x + 1, 276, EPD_YELLOW);
    putPixel(x + 2, 276, EPD_BLACK);
    putPixel(x + 3, 276, EPD_WHITE);
  }

  // 1px 细线
  for (int y = 0; y < 150; y += 2) putPixel(100, y, EPD_RED);
  for (int x = 200; x < 400; x += 2) putPixel(x, 75, EPD_BLACK);

  drawRect(0, 0, EPD_W, EPD_H, EPD_BLACK);
  drawRect(1, 1, EPD_W - 2, EPD_H - 2, EPD_BLACK);
}

void setup() {
  Serial.begin(115200);
  delay(400);

  pinMode(PIN_CS, OUTPUT);
  pinMode(PIN_DC, OUTPUT);
  pinMode(PIN_RST, OUTPUT);
  pinMode(PIN_BUSY, INPUT);
  digitalWrite(PIN_CS, HIGH);
  digitalWrite(PIN_DC, HIGH);
  digitalWrite(PIN_RST, HIGH);

  SPI.begin(PIN_SCK, -1, PIN_MOSI, PIN_CS);
  SPI.setDataMode(SPI_MODE0);
  SPI.setBitOrder(MSBFIRST);
  SPI.setFrequency(8000000);

  WiFi.mode(WIFI_AP);
  WiFi.softAP("EPD-PROBE");

  Serial.println();
  Serial.println("=== EPD 4-color acceptance test (busy active-LOW) ===");
  Serial.printf("[SYS] heap=%u, ip=%s, BUSY idle=%d\n", ESP.getFreeHeap(),
                WiFi.softAPIP().toString().c_str(), digitalRead(PIN_BUSY));

  epdInit();
  drawTestPattern();
  epdRefresh();
  epdSleep();
  Serial.println("[SYS] test done");
}

void loop() {
  delay(5000);
  Serial.printf("[SYS] alive, BUSY=%d (1=idle)\n", digitalRead(PIN_BUSY));
}
