#pragma once
// ============ 硬件与全局配置 ============

// ---- 引脚（实测确认）----
#define PIN_EPD_SCK   4
#define PIN_EPD_MOSI  6
#define PIN_EPD_CS    7
#define PIN_EPD_DC    1
#define PIN_EPD_RST   2
#define PIN_EPD_BUSY  10   // 低电平=忙
#define PIN_BTN_PAGE  9    // BOOT 键：切换作业/课表页

// ---- 屏幕 ----
#define EPD_W 400
#define EPD_H 300

// ---- WiFi / 配网 ----
#define AP_SSID      "EPD-Panel"
#define AP_PASSWORD  ""          // 空字符串=开放热点（配网用，免密码避免手机连不上）
#define WIFI_RETRY_SECONDS 15     // STA 连接超时，超过后进配网模式
#define HOSTNAME     "epd-homework"

// ---- 刷新策略 ----
#define REFRESH_FULL_MS   30000   // 全刷超时
#define WEATHER_INTERVAL_MS (30UL * 60UL * 1000UL)  // 天气 30 分钟
#define NTP_INTERVAL_MS     (6UL * 3600UL * 1000UL) // 校时 6 小时

// ---- 时区 ----
#define TZ_INFO "CST-8"           // UTC+8

// ---- 默认城市（配网页可改）----
#define DEFAULT_CITY "上海"
