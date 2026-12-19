#include "storage.h"
#include <Preferences.h>
#include <SPIFFS.h>
#include <ArduinoJson.h>

Settings g_set;

namespace {
Preferences prefs;
const char *NS = "epdcfg";

// 旧版本把设置和内容一起存在 /data.json，这里做一次性迁移（只取 WiFi 与电脑地址）
void migrateFromSpiffs(Settings &s) {
  if (!SPIFFS.begin(false)) return;
  if (!SPIFFS.exists("/data.json")) return;
  File f = SPIFFS.open("/data.json", "r");
  if (!f) return;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f.readString());
  f.close();
  if (err) return;
  strlcpy(s.ssid, doc["ssid"] | "", sizeof(s.ssid));
  strlcpy(s.pass, doc["pass"] | "", sizeof(s.pass));
  strlcpy(s.sip, doc["sip"] | "", sizeof(s.sip));
  strlcpy(s.gw, doc["gw"] | "", sizeof(s.gw));
  strlcpy(s.sn, doc["sn"] | "", sizeof(s.sn));
  strlcpy(s.pc, doc["pc"] | "", sizeof(s.pc));
  s.page = doc["page"] | 0;
  Serial.println("[CFG] migrated from /data.json");
}
}  // namespace

void Settings::defaults() {
  ssid[0] = 0;
  pass[0] = 0;
  sip[0] = 0;
  gw[0] = 0;
  sn[0] = 0;
  pc[0] = 0;
  page = 0;
  amin = 10;
}

bool Settings::load() {
  defaults();
  if (!prefs.begin(NS, true)) return false;
  String s = prefs.getString("ssid", "");
  strlcpy(ssid, s.c_str(), sizeof(ssid));
  s = prefs.getString("pass", "");
  strlcpy(pass, s.c_str(), sizeof(pass));
  s = prefs.getString("sip", "");
  strlcpy(sip, s.c_str(), sizeof(sip));
  s = prefs.getString("gw", "");
  strlcpy(gw, s.c_str(), sizeof(gw));
  s = prefs.getString("sn", "");
  strlcpy(sn, s.c_str(), sizeof(sn));
  s = prefs.getString("pc", "");
  strlcpy(pc, s.c_str(), sizeof(pc));
  page = prefs.getInt("page", 0);
  amin = prefs.getInt("amin", 10);
  prefs.end();
  if (amin < 1) amin = 1;
  if (amin > 120) amin = 120;
  if (page < 0 || page > 2) page = 0;

  if (!ssid[0]) {          // NVS 里没有 WiFi：尝试从旧 /data.json 迁移
    migrateFromSpiffs(*this);
    if (ssid[0]) save();
  }
  return true;
}

bool Settings::save() {
  if (!prefs.begin(NS, false)) return false;
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  prefs.putString("sip", sip);
  prefs.putString("gw", gw);
  prefs.putString("sn", sn);
  prefs.putString("pc", pc);
  prefs.putInt("page", page);
  prefs.putInt("amin", amin);
  prefs.end();
  return true;
}

// ================= 相册离线缓存（SPIFFS） =================
// 服务器推送相册时，设备把 30000 字节原始位图按序号存到 /aNN.bin，
// 服务器关机时从缓存轮换显示。总张数（服务器端）记在 NVS "albcnt"。

static String albPath(int idx) {
  char p[16];
  snprintf(p, sizeof(p), "/a%03d.bin", idx);
  return String(p);
}

bool albBegin() {
  return SPIFFS.begin(true);   // 不存在则格式化
}

bool albSave(int idx, const uint8_t *data, size_t len, int cnt) {
  if (idx < 0 || idx >= ALB_CACHE_MAX) return false;
  File f = SPIFFS.open(albPath(idx), "w");
  if (!f) return false;
  size_t w = f.write(data, len);
  f.close();
  if (w != len) {
    SPIFFS.remove(albPath(idx));
    return false;
  }
  if (prefs.begin(NS, false)) {
    prefs.putInt("albcnt", cnt);
    prefs.end();
  }
  return true;
}

int albTotal() {
  if (!prefs.begin(NS, true)) return 0;
  int n = prefs.getInt("albcnt", 0);
  prefs.end();
  return n;
}

bool albLoad(int idx, uint8_t *buf, size_t len) {
  File f = SPIFFS.open(albPath(idx), "r");
  if (!f) return false;
  size_t r = f.read(buf, len);
  f.close();
  return r == len;
}

bool albHasAny() {
  for (int i = 0; i < ALB_CACHE_MAX; i++) {
    if (SPIFFS.exists(albPath(i))) return true;
  }
  return false;
}

void albPrune(int cnt) {
  for (int i = cnt; i < ALB_CACHE_MAX; i++) {
    String p = albPath(i);
    if (SPIFFS.exists(p)) SPIFFS.remove(p);
  }
}

// ================= 作业/课表离线缓存 =================
bool pgSave(const char *name, const uint8_t *data, size_t len) {
  File f = SPIFFS.open(name, "w");
  if (!f) return false;
  size_t w = f.write(data, len);
  f.close();
  if (w != len) {
    SPIFFS.remove(name);
    return false;
  }
  return true;
}

bool pgLoad(const char *name, uint8_t *buf, size_t len) {
  File f = SPIFFS.open(name, "r");
  if (!f) return false;
  size_t r = f.read(buf, len);
  f.close();
  return r == len;
}
