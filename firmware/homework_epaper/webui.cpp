#include "webui.h"
#include "storage.h"
#include "state.h"
#include <WiFi.h>
#include <ArduinoJson.h>

static WebServer *g_server = nullptr;

static void sendHtml(PGM_P html) {
  WebServer &sv = *g_server;
  sv.send(200, "text/html", FPSTR(html));
}

// ============ 状态页（设备上唯一页面：状态 + 切页 + 相册间隔）============
static const char PAGE_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>墨水屏终端</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:system-ui,sans-serif;background:#f4f4f5;color:#222;padding-bottom:20px}
header{background:#c62828;color:#fff;padding:12px 16px;font-size:19px;font-weight:700}
.card{background:#fff;border-radius:10px;padding:14px;margin:12px;box-shadow:0 1px 3px rgba(0,0,0,.07)}
h2{font-size:15px;margin-bottom:10px;color:#333}
.seg{display:flex;gap:8px}
.seg button{flex:1;border:1px solid #ddd;background:#fff;border-radius:8px;padding:11px 0;font-size:15px;color:#444}
.seg button.on{background:#c62828;border-color:#c62828;color:#fff;font-weight:700}
input[type=number]{width:100%;border:1px solid #ddd;border-radius:7px;padding:10px;font-size:16px}
input[type=text],input[type=password]{width:100%;border:1px solid #ddd;border-radius:7px;padding:10px;font-size:15px;box-sizing:border-box}
label{display:block;font-size:13px;color:#666;margin:10px 0 4px}
.wbtn{border:1px solid #ddd;background:#fff;border-radius:8px;padding:10px 16px;font-size:15px;color:#444}
.wlist{margin-top:8px}
.witem{display:flex;justify-content:space-between;padding:10px 12px;border:1px solid #eee;border-radius:8px;margin-bottom:6px;font-size:15px;background:#fafafa;cursor:pointer}
.witem span{color:#999;font-size:12px}
.btn{display:block;text-align:center;text-decoration:none;background:#c62828;color:#fff;border-radius:9px;padding:13px;font-size:16px;font-weight:700;margin-top:10px}
.btn.gray{background:#eee;color:#333;font-weight:400}
.kv{font-size:14px;color:#555;line-height:2}
.kv b{color:#111}
.hint{font-size:12px;color:#999;margin-top:8px;line-height:1.6}
#toast{position:fixed;top:18%;left:50%;transform:translateX(-50%);background:rgba(0,0,0,.78);color:#fff;padding:10px 20px;border-radius:9px;display:none;font-size:15px}
</style></head><body>
<header>墨水屏终端</header>
<div class="card">
  <div class="kv">设备 IP：<b id="ip" style="color:#1565c0"></b></div>
  <div class="kv">服务端IP：<b id="pc" style="color:#c62828"></b></div>
  <a class="btn" id="editLink" href="#">编辑内容</a>
  <div class="hint">作业、课程表、相册图片都在电脑端编辑，保存后点推送即可上屏。</div>
</div>
<div class="card">
  <h2>屏幕显示</h2>
  <div class="seg" id="pageSeg">
    <button data-p="0">作业</button>
    <button data-p="1">课程表</button>
    <button data-p="2">相册</button>
  </div>
</div>
<div class="card">
  <h2>相册自动切换间隔（分钟，1~120）</h2>
  <input type="number" id="amin" min="1" max="120">
  <a class="btn gray" href="#" onclick="saveAmin();return false">保存间隔</a>
</div>
<div class="card">
  <h2>更换 WiFi</h2>
  <button class="wbtn" onclick="scan()">扫描 WiFi</button>
  <div class="wlist" id="wlist"></div>
  <label>WiFi 名称（可手动输入或点扫描结果）</label>
  <input type="text" id="ssid">
  <label>WiFi 密码</label>
  <input type="password" id="pass">
  <a class="btn" href="#" onclick="saveWifi();return false">保存并重启连接</a>
  <div class="hint">保存后终端重启并连接新 WiFi，IP 可能变化，请用新地址访问本页。</div>
</div>
<div class="card">
  <h2>固定局域网 IP（可选）</h2>
  <input type="text" id="sip" placeholder="IP 地址，如 192.168.1.88（留空三项 = 恢复自动获取）">
  <input type="text" id="gw" placeholder="默认网关，如 192.168.1.1">
  <input type="text" id="sn" placeholder="子网掩码，如 255.255.255.0">
  <a class="btn gray" href="#" onclick="saveIp();return false">保存固定 IP</a>
  <div class="hint">无需重填 WiFi 密码；改完后终端重启，请用新 IP 访问本页。</div>
</div>
<div class="card">
  <a class="btn gray" href="#" onclick="pull();return false">立即刷新屏幕</a>
  <a class="btn gray" href="#" onclick="reboot();return false">重启终端</a>
</div>
<div id="toast"></div>
<script>
let S={};
const $=id=>document.getElementById(id);
function toast(m){let t=$('toast');t.textContent=m;t.style.display='block';clearTimeout(t._h);t._h=setTimeout(()=>t.style.display='none',2200)}
function esc(s){return String(s==null?'':s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/"/g,'&quot;')}
// 输入框内容只在首次载入时回填；之后每 8 秒只刷新纯展示字段，
// 避免轮询把正在输入或已输入未保存的内容冲掉
let filled=false;
async function load(){
  S=await (await fetch('/api/state')).json();
  $('ip').textContent=S.ip||'';
  $('pc').textContent=S.pc||'未配置';
  if(!filled){
    filled=true;
    $('amin').value=S.amin||10;
    $('sip').value=S.sip||'';
    $('gw').value=S.gw||'';
    $('sn').value=S.sn||'';
  }
  if(S.pc)$('editLink').href='http://'+S.pc+':8765/';
  document.querySelectorAll('#pageSeg button').forEach(b=>b.classList.toggle('on',+b.dataset.p===S.page));
}
document.querySelectorAll('#pageSeg button').forEach(b=>b.onclick=async()=>{
  await fetch('/api/setpage',{method:'POST',headers:{'Content-Type':'text/plain'},body:b.dataset.p});
  toast('已切换，正在刷新屏幕…'); load();
});
async function saveAmin(){
  await fetch('/api/setamin',{method:'POST',headers:{'Content-Type':'text/plain'},body:$('amin').value});
  toast('间隔已保存'); load();
}
async function scan(){
  const w=$('wlist');
  const merged={};
  for(let ch=1; ch<=13; ch++){
    w.innerHTML='<div class="hint">扫描中… 信道 '+ch+'/13</div>';
    for(let t=0; t<3; t++){          // 扫描会让 WiFi 短暂离开主信道，偶发丢包，自动重试
      try{
        const d=await (await fetch('/api/scan?ch='+ch)).json();
        if(Array.isArray(d)){
          d.forEach(n=>{ if(n.s && (!merged[n.s] || merged[n.s].q<n.q)) merged[n.s]={s:n.s,q:n.q}; });
          break;
        }
      }catch(e){}
      await new Promise(r=>setTimeout(r,300));
    }
    await new Promise(r=>setTimeout(r,150));
  }
  const arr=Object.values(merged).sort((a,b)=>b.q-a.q);
  w.innerHTML=arr.length?arr.map(n=>`<div class="witem" data-s="${esc(n.s)}" onclick="document.getElementById('ssid').value=this.dataset.s"><b>${esc(n.s)}</b><span>${n.q} dBm</span></div>`).join(''):'<div class="hint">没扫到网络，可手动输入名称</div>';
}
async function saveWifi(){
  if(!$('ssid').value){ toast('请填写 WiFi 名称'); return; }
  if(!$('pass').value){ toast('请填写 WiFi 密码'); return; }
  toast('保存中，终端即将重启连接新 WiFi…');
  const r=await fetch('/api/setup',{method:'POST',headers:{'Content-Type':'application/json'},
    body:JSON.stringify({ssid:$('ssid').value,pass:$('pass').value})});
  toast(r.ok?'已保存，终端重启中':'保存失败，请重试');
}
async function saveIp(){
  const b={sip:$('sip').value.trim(),gw:$('gw').value.trim(),sn:$('sn').value.trim()};
  const r=await fetch('/api/setip',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b)});
  if(r.ok){
    toast(b.sip?('固定 IP 已保存，终端重启中，请稍后用 '+b.sip+' 访问'):'已恢复自动获取 IP，终端重启中');
  }else{
    toast('保存失败：请检查 IP / 网关 / 掩码格式');
  }
}
async function pull(){ await fetch('/api/pull',{method:'POST'}); toast('已通知取图，约 30 秒上屏'); }
async function reboot(){ await fetch('/api/reboot',{method:'POST'}); toast('重启中…'); }
load(); setInterval(load,8000);</script></body></html>)html";

// ============ 配网页 ============
static const char SETUP_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>终端配网</title>
<style>
body{font-family:system-ui,sans-serif;background:#f4f4f5;margin:0}
header{background:#c62828;color:#fff;padding:12px 16px;font-size:19px;font-weight:700}
.card{background:#fff;border-radius:10px;padding:16px;margin:12px;box-shadow:0 1px 3px rgba(0,0,0,.07)}
label{display:block;font-size:14px;color:#666;margin:12px 0 4px}
input{width:100%;border:1px solid #ddd;border-radius:7px;padding:11px;font-size:16px}
button{width:100%;border:0;background:#c62828;color:#fff;border-radius:9px;padding:14px;font-size:16px;font-weight:700;margin-top:16px}
button.gray{background:#eee;color:#333;font-weight:400;margin-top:10px}
p{font-size:12px;color:#999;margin-top:10px;line-height:1.7}
#toast{position:fixed;top:18%;left:50%;transform:translateX(-50%);background:rgba(0,0,0,.78);color:#fff;padding:10px 20px;border-radius:9px;display:none;font-size:15px}
</style></head><body>
<header>终端配网</header>
<div class="card">
  <label>WiFi 名称</label><input id="ssid">
  <label>WiFi 密码</label><input id="pass">
  <label>服务器 IP（渲染服务所在电脑/树莓派，如 192.168.1.66）</label><input id="pc" placeholder="192.168.1.66">
  <button onclick="go()">连接并重启</button>
  <button class="gray" onclick="retry()">已存过 WiFi？重启重试</button>
  <p>热点为开放网络（无密码），连上后打开 192.168.4.1 填写本页。连接成功后屏幕会显示作业页；内容编辑在电脑上进行（http://电脑IP:8765/）。</p>
</div>
<div id="toast"></div>
<script>
function toast(m){let t=document.getElementById('toast');t.textContent=m;t.style.display='block'}
async function retry(){await fetch('/api/reboot',{method:'POST'});toast('重启中…')}
async function go(){
  toast('连接中…');
  let r=await fetch('/api/setup',{method:'POST',headers:{'Content-Type':'text/plain'},
   body:JSON.stringify({ssid:ssid.value,pass:pass.value,pc:pc.value})});
  if(r.ok)toast('已保存，重启中');else toast('失败，请重试');
}
</script></body></html>)html";

namespace webui {

void setup(WebServer &server) {
  g_server = &server;

  if (provisionMode) {
    server.on("/", HTTP_GET, [] { sendHtml(SETUP_HTML); });
    server.on("/api/setup", HTTP_POST, [] {
      WebServer &sv = *g_server;
      JsonDocument doc;
      DeserializationError err = deserializeJson(doc, sv.arg("plain"));
      if (err) {
        sv.send(400, "application/json", "{\"ok\":0}");
        return;
      }
      String s = doc["ssid"] | "";
      String p = doc["pass"] | "";
      String c = doc["pc"] | "";
      s.trim();
      c.trim();
      if (!s.length()) {
        sv.send(400, "application/json", "{\"ok\":0}");
        return;
      }
      strlcpy(g_set.ssid, s.c_str(), sizeof(g_set.ssid));
      strlcpy(g_set.pass, p.c_str(), sizeof(g_set.pass));
      if (c.length() >= 7) strlcpy(g_set.pc, c.c_str(), sizeof(g_set.pc));
      g_set.save();
      Serial.printf("[CFG] saved ssid=%s pc=%s\n", g_set.ssid, g_set.pc);
      sv.send(200, "application/json", "{\"ok\":1}");
      delay(500);
      ESP.restart();
    });
    server.on("/api/reboot", HTTP_POST, [] {
      g_server->send(200, "application/json", "{\"ok\":1}");
      delay(300);
      ESP.restart();
    });
  } else {
    server.on("/", HTTP_GET, [] { sendHtml(PAGE_HTML); });

    server.on("/api/state", HTTP_GET, [] {
      String j = "{\"ip\":\"" + g_ipStr + "\",\"pc\":\"" + String(g_set.pc) + "\",";
      j += "\"page\":" + String(g_set.page) + ",\"amin\":" + String(g_set.amin) + ",";
      j += "\"sip\":\"" + String(g_set.sip) + "\",\"gw\":\"" + String(g_set.gw) +
           "\",\"sn\":\"" + String(g_set.sn) + "\",";
      // 诊断字段：运行秒数 / 空闲堆 / 信号强度
      j += "\"up\":" + String(millis() / 1000UL) +
           ",\"heap\":" + String(ESP.getFreeHeap()) +
           ",\"rssi\":" + String(WiFi.RSSI()) + "}";
      g_server->send(200, "application/json", j);
    });

    // 换 WiFi：只管 WiFi 凭据（IP 字段不再从这里传入）
    server.on("/api/setup", HTTP_POST, [] {
      WebServer &sv = *g_server;
      JsonDocument doc;
      if (deserializeJson(doc, sv.arg("plain"))) {
        sv.send(400, "application/json", "{\"ok\":0}");
        return;
      }
      String s = doc["ssid"] | "";
      String p = doc["pass"] | "";
      s.trim();
      if (!s.length()) {
        sv.send(400, "application/json", "{\"ok\":0}");
        return;
      }
      strlcpy(g_set.ssid, s.c_str(), sizeof(g_set.ssid));
      strlcpy(g_set.pass, p.c_str(), sizeof(g_set.pass));
      g_set.save();
      Serial.printf("[CFG] wifi updated ssid=%s\n", g_set.ssid);
      sv.send(200, "application/json", "{\"ok\":1}");
      delay(500);
      ESP.restart();
    });

    // 固定 IP：与 WiFi 凭据解耦的独立接口；三项全空 = 恢复 DHCP
    server.on("/api/setip", HTTP_POST, [] {
      WebServer &sv = *g_server;
      JsonDocument doc;
      if (deserializeJson(doc, sv.arg("plain"))) {
        sv.send(400, "application/json", "{\"ok\":0}");
        return;
      }
      String si = doc["sip"] | "";
      String gw = doc["gw"] | "";
      String snm = doc["sn"] | "";
      si.trim();
      gw.trim();
      snm.trim();
      if (si.length() || gw.length() || snm.length()) {
        IPAddress ip, g, m;
        if (!(ip.fromString(si) && g.fromString(gw) && m.fromString(snm))) {
          Serial.printf("[CFG] bad fixed ip: %s/%s/%s\n", si.c_str(), gw.c_str(), snm.c_str());
          sv.send(400, "application/json", "{\"ok\":0,\"err\":\"ip\"}");
          return;
        }
        strlcpy(g_set.sip, si.c_str(), sizeof(g_set.sip));
        strlcpy(g_set.gw, gw.c_str(), sizeof(g_set.gw));
        strlcpy(g_set.sn, snm.c_str(), sizeof(g_set.sn));
        Serial.printf("[CFG] fixed ip=%s gw=%s sn=%s\n", g_set.sip, g_set.gw, g_set.sn);
      } else {
        g_set.sip[0] = 0;
        g_set.gw[0] = 0;
        g_set.sn[0] = 0;
        Serial.println("[CFG] fixed ip cleared (DHCP)");
      }
      g_set.save();
      sv.send(200, "application/json", "{\"ok\":1}");
      delay(500);
      ESP.restart();
    });

    server.on("/api/setpage", HTTP_POST, [] {
      int p = g_server->arg("plain").toInt();
      if (p < 0 || p > 2) p = 0;
      g_set.page = p;
      g_set.save();
      imagePullRequested = true;
      g_server->send(200, "application/json", "{\"ok\":1}");
    });

    server.on("/api/setamin", HTTP_POST, [] {
      int m = g_server->arg("plain").toInt();
      if (m < 1) m = 1;
      if (m > 120) m = 120;
      g_set.amin = m;
      g_set.save();
      g_server->send(200, "application/json", "{\"ok\":1}");
    });

    server.on("/api/pull", HTTP_POST, [] {
      imagePullRequested = true;
      g_server->send(200, "application/json", "{\"ok\":1}");
    });

    // 电脑端自动发现后把自己地址写进来，免去手工填写
    server.on("/api/setpc", HTTP_POST, [] {
      String ip = g_server->arg("plain");
      ip.trim();
      if (ip.length()) {
        strlcpy(g_set.pc, ip.c_str(), sizeof(g_set.pc));
        g_set.save();
      }
      g_server->send(200, "application/json", "{\"ok\":1}");
    });

    server.on("/api/scan", HTTP_GET, [] {
      // 分信道同步扫描：单信道仅约 150ms，请求快速返回，不会长时间阻塞 HTTP
      // （全信道异步扫描会因信道跳频导致设备与路由器连接断续、网页请求超时）
      int ch = (int)g_server->arg("ch").toInt();
      if (ch < 1 || ch > 13) ch = 0;   // 0 = 全信道（兼容旧行为，较慢）
      int n = -1;
      for (int t = 0; t < 4 && n < 0; t++) {
        // 连续扫描时驱动偶发启动失败，失败自动重试
        WiFi.scanDelete();
        n = WiFi.scanNetworks(false, false, false, 120, (uint8_t)ch);
        if (n < 0) delay(250);
      }
      Serial.printf("[SCAN] ch=%d n=%d\n", ch, n);
      String out = "[";
      for (int i = 0; i < n; i++) {
        if (i) out += ",";
        String s = WiFi.SSID(i);
        s.replace("\\", "\\\\");
        s.replace("\"", "\\\"");
        out += "{\"s\":\"" + s + "\",\"q\":" + String(WiFi.RSSI(i)) + "}";
      }
      out += "]";
      if (n <= 0) out = "[]";   // 0 张结果 / 扫描失败都要返回合法 JSON
      WiFi.scanDelete();
      delay(120);   // 等待 STA 回到主信道稳定后再响应，否则响应字节易丢失导致 JSON 截断
      g_server->send(200, "application/json", out);
    });

    server.on("/api/reboot", HTTP_POST, [] {
      g_server->send(200, "application/json", "{\"ok\":1}");
      delay(300);
      ESP.restart();
    });
  }

  server.onNotFound([] { g_server->send(404, "text/plain", "not found"); });
  server.begin();
}

}  // namespace webui
