#pragma once
#include <Arduino.h>

// 相册离线缓存（SPIFFS：/aNN.bin 原始位图，最多 ALB_CACHE_MAX 张；
// no_ota 分区 SPIFFS 约 1.9MB，30 张 × 30KB + 作业/课表缓存留足余量）
#define ALB_CACHE_MAX 30
bool albBegin();                                                // 挂载 SPIFFS（必要时格式化）
bool albSave(int idx, const uint8_t *data, size_t len, int cnt); // 存一张并记录服务器端总数
int  albTotal();                                                // 服务器端相册总数
bool albLoad(int idx, uint8_t *buf, size_t len);
bool albHasAny();
void albPrune(int cnt);                                         // 删除 >= cnt 的过期缓存

// 作业/课表离线缓存（SPIFFS /hw.bin /tt.bin，最后在线时推送的画面）
bool pgSave(const char *name, const uint8_t *data, size_t len);
bool pgLoad(const char *name, uint8_t *buf, size_t len);

// 设备只保存本地设置：WiFi 凭据、PC 地址、当前页、相册间隔
// 作业 / 课表 / 城市等内容全部存放在电脑端，设备不保存
struct Settings {
  char ssid[33];
  char pass[65];
  char sip[16];   // 静态 IP（空=DHCP）
  char gw[16];
  char sn[16];
  char pc[16];    // 电脑渲染服务地址
  int page;       // 0=作业 1=课表 2=相册
  int amin;       // 相册切换间隔（分钟）

  void defaults();
  bool load();
  bool save();
};

extern Settings g_set;
