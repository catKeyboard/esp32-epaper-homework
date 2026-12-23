# 更新日志

## 2026-12-23

### 修复：运行一段时间后服务端「发现设备」找不到终端

发现机制为服务端发 UDP 广播、终端应答。之前终端在长时间窗口内不处理 UDP，
且服务端只广播一次、只监听 2 秒，撞上忙碌窗口即判定失联；WiFi 看门狗重连后
UDP 绑定失效还会导致广播发现永久失联。改动：

- 固件 `homework_epaper.ino`
  - 刷屏等待期间（busy hook）同时处理 UDP 发现，约 25 秒的刷屏窗口内也能应答
  - 相册离线缓存补拉循环（可达数分钟）同样处理 UDP 发现
  - 网络看门狗重连 WiFi 成功后重新绑定 UDP 端口，避免广播发现从此失联
- 固件 `webui.cpp`
  - `/api/state` 新增 `up`（运行秒数）/`heap`（空闲堆内存）/`rssi`（信号强度）诊断字段
- 服务端 `render.py`
  - `discover()` 改为约每秒广播一轮、总监听 4 秒；同时补发子网定向广播，
    覆盖多网卡时受限广播地址走错网卡的情况
- 服务端 `epd_studio.py`
  - 小程序发现调用改用新的监听窗口

已验证：刷屏进行中发起发现仍可立即应答；UDP 发现、推送取图均正常。

### 修复：设备页「固定局域网 IP」设置不生效

原设计把固定 IP 与「更换 WiFi」耦合在同一接口，且存在多处静默失败：
页面不回填 WiFi 密码、IP 三项不全时静默清空配置照常重启、前端不检查服务端响应。
改动：

- 固件 `webui.cpp`
  - 新增独立接口 `POST /api/setip`，只接收 IP/网关/掩码三项，与 WiFi 凭据完全解耦；
    三项全空 = 恢复 DHCP 自动获取；IP 格式非法返回 400 且不重启
  - `/api/setup` 改为只管理 WiFi 凭据，不再携带 IP 字段
  - 设备页固定 IP 卡片增加独立「保存固定 IP」按钮，全程无需重填 WiFi 密码
  - 保存固定 IP / 更换 WiFi 均检查服务端响应并提示真实结果；更换 WiFi 强制要求填写密码

已验证：固定 IP 写入后重启生效、UDP 发现正常；非法 IP 被拒绝且不影响已存配置。

### 涉及文件

- `firmware/homework_epaper/homework_epaper.ino`
- `firmware/homework_epaper/webui.cpp`
- `tools/render.py`
- `tools/epd_studio.py`
