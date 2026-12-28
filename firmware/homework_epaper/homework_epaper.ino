/*
 * 局域网墨水屏作业备忘录 / 相册终端
 * 硬件: ESP32-C3 + 4.2" 400x300 四色墨水屏(JD79668)
 *
 * 架构（重要）：
 *   电脑是唯一数据源（作业/课程表/相册/天气都在 PC 渲染）
 *   设备只保存本地设置（WiFi、电脑地址、当前页、相册间隔），不保存作业内容
 *
 * 流程：
 *   设备 POST 自己的状态 {page, amin} 给 http://<PC>:8765/render
 *   PC 现场渲染并回传 400x300 2bit 位图 → 设备刷屏
 *
 * 功能：
 *   - 首次上电热点配网（EPD-Setup / 12345678 / 192.168.4.1）
 *   - BOOT 键三态切页：作业 → 课表 → 相册
 *   - 相册页按设定间隔自动换图；作业/课表页每 30 分钟刷新天气
 *   - UDP 8266 广播应答，供电脑端小程序自动发现
 */

#include <SPI.h>
#include <SPIFFS.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiUdp.h>

#include "config.h"
#include "canvas.h"
#include "epd_jd79668.h"
#include "storage.h"
#include "webui.h"
#include "state.h"

Canvas g_canvas;
String g_ipStr;
bool provisionMode = false;
bool imagePullRequested = false;
size_t g_imgBufLen = 0;

static WebServer g_server(80);
static WiFiUDP g_udp;
static uint32_t lastBtnMs = 0;
static uint32_t lastAutoMs = 0;
static uint32_t lastWatchdogMs = 0;
static bool btnPrev = HIGH;

static void handleDiscovery();   // 定义在后；刷屏/取图期间也要应答 UDP 发现

// 刷屏约 25 秒期间继续响应网页请求和 UDP 发现
static void serveDuringBusy() {
  g_server.handleClient();
  handleDiscovery();
  delay(2);
}

// ---------------- 配网提示页 ----------------
static void drawProvisionPage() {
  g_canvas.clear(epd::WHITE);
  const char *lines[] = {"配网模式", "手机连接 WiFi 热点:", AP_SSID, "浏览器打开:", "192.168.4.1"};
  int y = 60;
  for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
    int w = Canvas::width16(lines[i]);
    if (i == 0) {
      int w2 = Canvas::width24(lines[i]);
      g_canvas.text24((EPD_W - w2) / 2, y - 8, lines[i], epd::RED);
      y += 30;
    } else {
      g_canvas.text16((EPD_W - w) / 2, y, lines[i], epd::BLACK);
      y += 26;
    }
  }
  epd::init();
  epd::display((const uint8_t *)g_canvas.buf, sizeof(g_canvas.buf));
  epd::sleep();
}

// ---------------- 向 PC 取图 ----------------
static bool fetchBitmap(const char *body, int *albIdx, int *albCnt) {
  // 取回一张位图到 g_canvas.buf；相册响应带 X-Alb-Idx / X-Alb-Cnt 头
  if (!g_set.pc[0]) {
    Serial.println("[IMG] 未配置电脑地址");
    return false;
  }
  char url[64];
  snprintf(url, sizeof(url), "http://%s:8765/render", g_set.pc);

  WiFiClient client;
  HTTPClient http;
  http.setTimeout(15000);
  http.setConnectTimeout(3000);
  if (!http.begin(client, url)) return false;
  http.addHeader("Content-Type", "text/plain");
  const char *hdrKeys[] = {"X-Alb-Idx", "X-Alb-Cnt"};
  http.collectHeaders(hdrKeys, 2);   // esp32 core 默认不收集自定义响应头
  int code = http.POST((uint8_t *)body, strlen(body));
  if (code != 200) {
    Serial.printf("[IMG] http %d (%s)\n", code, url);
    http.end();
    return false;
  }
  if (albIdx) *albIdx = (int)http.header("X-Alb-Idx").toInt();
  if (albCnt) *albCnt = (int)http.header("X-Alb-Cnt").toInt();
  WiFiClient *stream = http.getStreamPtr();
  size_t got = 0;
  uint32_t t0 = millis();
  while (got < sizeof(g_canvas.buf) && millis() - t0 < 12000) {
    size_t n = stream->readBytes((uint8_t *)g_canvas.buf + got, sizeof(g_canvas.buf) - got);
    if (n == 0 && !http.connected()) break;
    got += n;
  }
  http.end();
  g_imgBufLen = got;
  Serial.printf("[IMG] got %u/%u\n", (unsigned)got, (unsigned)sizeof(g_canvas.buf));
  return got == sizeof(g_canvas.buf);
}

// 服务器不可达时：按当前页显示本地缓存
// 作业/课表 = 最后在线时推送的画面（日期/天气停留在缓存时刻）；相册继续轮换
static int s_offIdx = -1;          // 离线相册轮换位置
static int s_offShownPage = -1;    // 当前屏幕已显示缓存的页号（作业/课表去重，避免无意义重刷）
static bool showOfflinePage() {
  if (g_set.page == 2) {           // 相册：从缓存轮换
    int total = albTotal();
    if (total <= 0) return false;
    for (int k = 0; k < total; k++) {
      int idx = (s_offIdx < 0 ? 0 : s_offIdx + 1 + k) % total;
      if (!albLoad(idx, (uint8_t *)g_canvas.buf, sizeof(g_canvas.buf))) continue;
      s_offIdx = idx;
      epd::init();
      epd::display((const uint8_t *)g_canvas.buf, sizeof(g_canvas.buf));
      epd::sleep();
      Serial.printf("[MAIN] 离线相册 #%d/%d\n", idx + 1, total);
      return true;
    }
    return false;
  }
  if (s_offShownPage == g_set.page) return false;   // 屏幕已是该页缓存画面
  const char *file = (g_set.page == 0) ? "/hw.bin" : "/tt.bin";
  if (!pgLoad(file, (uint8_t *)g_canvas.buf, sizeof(g_canvas.buf))) return false;
  s_offShownPage = g_set.page;
  epd::init();
  epd::display((const uint8_t *)g_canvas.buf, sizeof(g_canvas.buf));
  epd::sleep();
  Serial.println(g_set.page == 0 ? "[MAIN] 离线显示作业缓存" : "[MAIN] 离线显示课表缓存");
  return true;
}

// 相册页取图成功后，把服务器上还没缓存的图补拉齐（每张约 30KB，LAN 秒级）
static void syncAlbumCache(int cnt) {
  if (cnt <= 0) return;
  albPrune(cnt);
  for (int i = 0; i < cnt && i < ALB_CACHE_MAX; i++) {
    char p[16];
    snprintf(p, sizeof(p), "/a%03d.bin", i);
    if (SPIFFS.exists(p)) continue;
    char body[40];
    snprintf(body, sizeof(body), "{\"page\":2,\"alb\":%d}", i);
    int idx = -1, c = -1;
    if (!fetchBitmap(body, &idx, &c)) {
      Serial.printf("[CACHE] 补拉 #%d 失败，下次继续\n", i);
      return;
    }
    albSave(i, (const uint8_t *)g_canvas.buf, sizeof(g_canvas.buf), c > 0 ? c : cnt);
    Serial.printf("[CACHE] 已缓存 #%d/%d\n", i + 1, c > 0 ? c : cnt);
    g_server.handleClient();   // 补拉期间保持设备网页可用
    handleDiscovery();         // 补拉可达数分钟，期间仍要应答 UDP 发现
    delay(20);
  }
  Serial.println("[CACHE] 相册缓存已全部同步");
}

static bool displayFromPC() {
  char body[128];
  snprintf(body, sizeof(body), "{\"page\":%d,\"amin\":%d}", g_set.page, g_set.amin);
  int albIdx = -1, albCnt = -1;
  if (!fetchBitmap(body, &albIdx, &albCnt)) {
    Serial.println("[MAIN] 取图失败，尝试离线缓存");
    showOfflinePage();
    return false;
  }
  // 在线取图成功：顺带更新本地缓存（三页都缓存，供离线显示）
  if (g_set.page == 2 && albIdx >= 0 && albCnt > 0) {
    albSave(albIdx, (const uint8_t *)g_canvas.buf, sizeof(g_canvas.buf), albCnt);
  } else if (g_set.page == 0) {
    pgSave("/hw.bin", (const uint8_t *)g_canvas.buf, sizeof(g_canvas.buf));
  } else if (g_set.page == 1) {
    pgSave("/tt.bin", (const uint8_t *)g_canvas.buf, sizeof(g_canvas.buf));
  }
  s_offShownPage = -1;
  epd::init();
  epd::display((const uint8_t *)g_canvas.buf, sizeof(g_canvas.buf));
  epd::sleep();
  Serial.println("[MAIN] 已刷屏");
  if (g_set.page == 2 && albCnt > 0) syncAlbumCache(albCnt);
  return true;
}

// 启动后网络偶发短暂不通（路由器 ARP/漫游抖动，约 1 分钟内自愈），
// 第一次取图失败时按 10s/30s/50s 延迟重试，避免重启后一直停在缓存画面
static uint32_t s_retryAtMs = 0;
static int s_bootRetries = 0;

// ---------------- WiFi ----------------
static bool connectSTA() {
  if (!g_set.ssid[0]) return false;
  Serial.printf("[WiFi] connecting to %s\n", g_set.ssid);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  if (g_set.sip[0]) {
    IPAddress ip, gw, sn;
    ip.fromString(g_set.sip);
    gw.fromString(g_set.gw);
    sn.fromString(g_set.sn);
    WiFi.config(ip, gw, sn, IPAddress(223, 5, 5, 5));
  } else {
    WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE);
  }
  WiFi.begin(g_set.ssid, g_set.pass);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < WIFI_RETRY_SECONDS * 1000UL) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    g_ipStr = WiFi.localIP().toString();
    Serial.printf("[WiFi] connected, ip=%s\n", g_ipStr.c_str());
    return true;
  }
  WiFi.disconnect(true, true);
  return false;
}

static void startProvision() {
  provisionMode = true;
  Serial.println("[WiFi] provision mode");
  WiFi.persistent(false);
  WiFi.disconnect(true, true);
  WiFi.mode(WIFI_OFF);
  delay(300);
  WiFi.mode(WIFI_AP);
  delay(200);
  // 显式配置 AP 网段：不这么做时 C3 上常出现客户端一直「获取 IP」拿不到地址
  IPAddress apIP(192, 168, 4, 1), apMask(255, 255, 255, 0);
  WiFi.softAPConfig(apIP, apIP, apMask);
  WiFi.setSleep(false);  // AP 模式下必须关省电，否则手机可能连不上
  bool ok = AP_PASSWORD[0] ? WiFi.softAP(AP_SSID, AP_PASSWORD, 1, 0, 4)
                           : WiFi.softAP(AP_SSID, NULL, 1, 0, 4);
  delay(400);
  IPAddress apip = WiFi.softAPIP();
  Serial.printf("[WiFi] softAP=%d ssid=%s open=%d ip=%s mac=%s\n", ok, AP_SSID,
                AP_PASSWORD[0] ? 0 : 1, apip.toString().c_str(),
                WiFi.softAPmacAddress().c_str());
  if (!ok || apip == IPAddress(0, 0, 0, 0)) {
    Serial.println("[WiFi] softAP retry as open network");
    WiFi.softAPdisconnect(true);
    delay(200);
    ok = WiFi.softAP(AP_SSID, NULL, 1, 0, 4);
    delay(400);
    apip = WiFi.softAPIP();
    Serial.printf("[WiFi] softAP(open)=%d ip=%s\n", ok, apip.toString().c_str());
  }
  g_ipStr = apip.toString();
  webui::setup(g_server);
  drawProvisionPage();
}

// ---------------- UDP 发现 ----------------
static void handleDiscovery() {
  int size = g_udp.parsePacket();
  if (size <= 0) return;
  char buf[32] = {0};
  int n = g_udp.read(buf, sizeof(buf) - 1);
  if (n <= 0) return;
  if (strncmp(buf, "EPD?", 4) != 0) return;
  char reply[64];
  snprintf(reply, sizeof(reply), "EPD:%s:%s", g_ipStr.c_str(), HOSTNAME);
  g_udp.beginPacket(g_udp.remoteIP(), g_udp.remotePort());
  g_udp.write((const uint8_t *)reply, strlen(reply));
  g_udp.endPacket();
  Serial.printf("[UDP] replied %s\n", reply);
}

// ---------------- 网络自愈看门狗 ----------------
// 场景：WiFi 显示已连接、广播还能收发，但 ARP/TCP 单播全部失效
// （路由器/无线状态卡死，运行数天后偶发）。表现为推送永远到不了设备。
// 策略：定期探测网关 TCP；网关不通才动手（服务器停机不影响，仍走离线缓存）
static bool gwProbe() {
  IPAddress gw = WiFi.gatewayIP();
  if (gw == IPAddress(0, 0, 0, 0)) return false;
  WiFiClient c;
  c.setTimeout(2000);
  bool ok = c.connect(gw, 80);
  c.stop();
  return ok;
}

static uint32_t lastNetProbeMs = 0;
static int s_gwFails = 0;
static uint32_t s_downSinceMs = 0;   // WiFi 掉线开始时刻，0=在线
static bool s_retriedReconnect = false;

// 重连成功后的公共收尾：关闭省电 + 重建 UDP 绑定
// （ESP32 重连后原 UDP 端口绑定可能失效，不重绑会导致广播发现从此失联）
static void afterReconnected() {
  WiFi.setSleep(false);
  g_udp.begin(8266);
  Serial.printf("[NET] UDP rebind, ip=%s\n", g_ipStr.c_str());
}

static void netWatchdog() {
  if (provisionMode) return;

  // ---- 掉线自愈 ----
  // 不能只依赖库的 autoReconnect：路由器重启、长时间弱信号等场景下它常静默放弃，
  // 表现为设备永久从局域网消失、只能断电恢复
  if (WiFi.status() != WL_CONNECTED) {
    if (s_downSinceMs == 0) {
      s_downSinceMs = millis();
      s_retriedReconnect = false;
      Serial.println("[NET] WiFi 掉线，先等库自动重连");
      return;
    }
    bool down30s = (int32_t)(millis() - s_downSinceMs) >= 30000;
    if (!down30s) return;              // 掉线 30 秒内让 autoReconnect 先试
    if (!s_retriedReconnect) {
      s_retriedReconnect = true;
      Serial.println("[NET] 库重连无效，主动重连 WiFi 自愈");
      WiFi.disconnect(true, true);
      delay(500);
      if (connectSTA()) {
        s_downSinceMs = 0;
        afterReconnected();
      }
      return;
    }
    // 主动重连后仍不上线 → 掉线满约 5 分钟整机重启兜底
    if ((int32_t)(millis() - s_downSinceMs) >= 330000UL) {
      Serial.println("[NET] 掉线超时无法恢复，重启设备自愈");
      delay(100);
      ESP.restart();
    }
    return;
  }
  if (s_downSinceMs) {
    s_downSinceMs = 0;
    Serial.println("[NET] WiFi 恢复在线");
  }

  if (millis() - lastNetProbeMs < 300000UL) return;   // 每 5 分钟探测一次
  lastNetProbeMs = millis();
  if (gwProbe()) {
    if (s_gwFails) Serial.println("[NET] 网关恢复");
    s_gwFails = 0;
    return;
  }
  s_gwFails++;
  Serial.printf("[NET] 网关探测失败 x%d, heap=%u\n", s_gwFails, ESP.getFreeHeap());
  if (s_gwFails == 2) {              // 连续两次失败 → 重连 WiFi 刷新无线状态
    Serial.println("[NET] 重连 WiFi 自愈");
    WiFi.disconnect(true, true);
    delay(500);
    if (connectSTA()) afterReconnected();
  } else if (s_gwFails >= 4) {       // 重连后仍不通 → 重启设备（最坏约 15 分钟内恢复）
    Serial.println("[NET] 重连无效，重启设备自愈");
    delay(100);
    ESP.restart();
  }
}

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== EPD board boot ===");

  pinMode(PIN_EPD_CS, OUTPUT);
  pinMode(PIN_EPD_DC, OUTPUT);
  pinMode(PIN_EPD_RST, OUTPUT);
  pinMode(PIN_EPD_BUSY, INPUT);
  pinMode(PIN_BTN_PAGE, INPUT_PULLUP);
  digitalWrite(PIN_EPD_CS, HIGH);
  digitalWrite(PIN_EPD_DC, HIGH);
  digitalWrite(PIN_EPD_RST, HIGH);

  SPI.begin(PIN_EPD_SCK, -1, PIN_EPD_MOSI, PIN_EPD_CS);
  SPI.setDataMode(SPI_MODE0);
  SPI.setBitOrder(MSBFIRST);
  SPI.setFrequency(8000000);

  g_set.load();
  albBegin();   // 挂载 SPIFFS（相册离线缓存，不存在则格式化）

  bool connected = false;
  if (g_set.ssid[0]) {
    for (int attempt = 1; attempt <= 3 && !connected; attempt++) {
      Serial.printf("[WiFi] attempt %d/3\n", attempt);
      connected = connectSTA();
    }
  } else {
    Serial.println("[WiFi] 无已存 WiFi，直接进配网");
  }

  if (connected) {
    WiFi.setSleep(false);
    webui::setup(g_server);
    epd::setBusyHook(serveDuringBusy);
    g_udp.begin(8266);
    if (!displayFromPC()) {
      s_bootRetries = 3;
      s_retryAtMs = millis() + 10000;
    }
    lastAutoMs = millis();
  } else {
    startProvision();
  }
  Serial.printf("[MAIN] ready, heap=%u\n", ESP.getFreeHeap());
}

void loop() {
  g_server.handleClient();

  if (provisionMode) {
    static int lastStations = -1;
    int n = WiFi.softAPgetStationNum();
    if (n != lastStations) {
      Serial.printf("[WiFi] stations=%d\n", n);
      lastStations = n;
    }
  } else {
    handleDiscovery();
  }
  netWatchdog();

  // BOOT 键：作业 → 课表 → 相册 → 作业
  bool btn = digitalRead(PIN_BTN_PAGE);
  if (btn == LOW && btnPrev == HIGH && millis() - lastBtnMs > 800) {
    lastBtnMs = millis();
    g_set.page = (g_set.page + 1) % 3;
    g_set.save();
    imagePullRequested = true;
    Serial.printf("[MAIN] button: page=%d\n", g_set.page);
  }
  btnPrev = btn;

  if (imagePullRequested && !provisionMode) {
    imagePullRequested = false;
    displayFromPC();
    lastAutoMs = millis();
  }

  // 启动取图失败后的延迟重试
  if (s_bootRetries > 0 && (int32_t)(millis() - s_retryAtMs) >= 0) {
    s_bootRetries--;
    s_retryAtMs = millis() + 20000;
    Serial.printf("[MAIN] 启动重试取图 x%d\n", 3 - s_bootRetries);
    if (displayFromPC()) s_bootRetries = 0;
  }

  // 自动轮换：仅相册页按 amin 分钟轮播；
  // 作业/课表不设定时刷新，只有服务端推送或手动切页时才取图刷屏
  if (!provisionMode && g_set.page == 2) {
    if (millis() - lastAutoMs > (uint32_t)g_set.amin * 60000UL) {
      lastAutoMs = millis();
      imagePullRequested = true;
    }
  }

  // 清理已断开的残留连接
  if (millis() - lastWatchdogMs > 3000) {
    lastWatchdogMs = millis();
    WiFiClient c = g_server.client();
    if (c && !c.connected()) g_server.close();
  }

  delay(10);
}
