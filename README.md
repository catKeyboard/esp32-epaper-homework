# 四色墨水屏作业备忘录 / 相册终端

用一块 4.2 寸四色墨水屏（黑/白/黄/红）做一个放在书桌上的**作业备忘录 + 课程表 + 电子相册**：

- 内容在手机/电脑网页上编辑，一键推送到屏幕
- 服务端负责排版渲染，终端固件零排版逻辑（换内容不用动固件）
- 服务端可以是树莓派（systemd 常驻，全家可用）或一台 Windows 电脑
- **离线可用**：服务端断开后，终端显示最后缓存的作业/课表/相册画面

## 效果预览

| 作业备忘 | 课程表 | 相册（彩色） | 相册（黑白） |
|---|---|---|---|
| ![作业](docs/render_hw.png) | ![课表](docs/render_tt.png) | ![相册-彩色](docs/render_album_color.png) | ![相册-黑白](docs/render_album_mono.png) |

均为 `render.py` 原生 400×300 渲染输出，与屏幕实际显示一致。

## 实物照片

| 整机 | ESP32-C3 主控 | 墨水屏驱动板 |
|---|---|---|
| ![整机](docs/hw_device_photo.jpg) | ![ESP32-C3](docs/hw_esp32c3_board.png) | ![驱动板](docs/hw_driver_board.png) |

## 硬件清单

| 部件 | 说明 |
|---|---|
| 墨水屏 | 4.2" 400×300 四色（黑/白/黄/红），驱动 IC **JD79668**，2bit/像素 |
| 主控 | ESP32-C3（4MB Flash / 400KB SRAM，无 PSRAM 即可） |
| 连接 | 驱动转接板 + 杜邦线 |

### 接线

| ESP32-C3 | 墨水屏 |
|---|---|
| GPIO4 | CLK / SCK |
| GPIO6 | DIN / MOSI |
| GPIO7 | CS |
| GPIO1 | DC |
| GPIO2 | RST |
| GPIO10 | BUSY |
| 3V3 | VCC |
| GND | GND |

> BOOT 键（GPIO9）用于在 作业 → 课表 → 相册 之间手动翻页。

## 系统架构

```
手机 / 电脑浏览器                 树莓派（或任意常开电脑）
     │ 编辑内容、点推送              render.py + data.json + web/ + fonts/ + album/
     ▼                             ▲          │
http://服务器IP:8765/  ──保存/推送──┘          │ 现场渲染成 30000 字节位图
                                             ▼
                              终端 ESP32-C3 POST 状态 → /render 取图
                                             │
                                             ▼
                                   约 25 秒全刷上屏（四色）
```

- 终端只保存**设置**（WiFi、服务器 IP、当前页、相册间隔），不保存任何内容
- 相册切换间隔、当前页可由服务端推送时同步写入终端

## 主要特性

- **三页显示**：作业备忘 / 课程表（当天列高亮）/ 相册轮播
- **推送刷新**：作业/课表页平时不刷屏（墨水屏无闪烁），只有网页点「保存并刷新」才更新
- **相册自动轮播**：切到相册页后按设定间隔自动换图，切走即停；间隔可在网页改并推送同步
- **离线缓存**：三页画面都缓存在终端 SPIFFS，服务器不可达时照常显示（相册继续轮换）
- **设备端管理页**：浏览器打开终端 IP 即可换 WiFi（分信道扫描）、设固定 IP、手动刷屏
- **自动发现**：电脑端 UDP 广播发现终端，推送时自动写入服务器 IP，免手动配对

## 固件烧录

1. 安装 [Arduino CLI](https://arduino.github.io/arduino-cli/) 及 esp32 平台，或使用 Arduino IDE
2. 修改 `firmware/homework_epaper/config.h` 中的 AP 热点名（可选）
3. 编译参数（**必须**，否则起不来）：
   - Board: `esp32c3`，Flash Mode: `DIO`，Flash Freq: `40MHz`
   - Partition Scheme: `no_ota`，USB CDC On Boot: `default`
4. 一键编译+烧录（Windows，串口按实际修改）：

```powershell
powershell -File tools\build.ps1 flash          # 默认串口见脚本
powershell -File tools\build.ps1 flash COM5     # 指定串口
```

5. 首次上电终端会开热点 `EPD-Panel`（开放网络），手机连接后访问 `192.168.4.1`
   填写 WiFi 与服务器 IP；之后终端自动连上家庭 WiFi。

## 服务端部署

### Windows（适合调试）

```powershell
pip install pillow
python tools\render.py --serve        # 端口 8765
# 或直接双击 启动墨水屏.bat
```

### 树莓派（推荐，常驻）

```bash
sudo apt install -y python3-pil fonts-noto-cjk fonts-wqy-microhei
mkdir -p ~/epd/web ~/epd/fonts ~/epd/album
# 把 render.py、web/index.html、fonts/*.pcf 拷到 ~/epd/ 对应目录
```

创建 `/etc/systemd/system/epd.service`：

```ini
[Unit]
Description=EPaper content server (render.py)
After=network-online.target
Wants=network-online.target

[Service]
User=pi
WorkingDirectory=/home/pi/epd
ExecStart=/usr/bin/python3 /home/pi/epd/render.py --serve
Restart=always
RestartSec=5

[Install]
WantedBy=multi-user.target
```

```bash
sudo systemctl enable --now epd.service
```

> 建议在路由器上给树莓派绑定静态 DHCP 租约，终端里填一次服务器 IP 即可长期使用。
> Windows 电脑上另有 `tools/epd_studio.py`（tkinter 桌面小程序），功能与网页版一致。

## 日常使用

1. 浏览器打开 `http://服务器IP:8765/`，编辑作业/课表，相册页可上传图片
2. 点「保存并刷新屏幕」→ 当前页签内容约 25 秒后上屏
3. 按终端 BOOT 键翻页：作业 → 课表 → 相册
4. 浏览器打开 `http://终端IP/`：查看状态、改相册间隔、换 WiFi、固定 IP、立即刷屏

### 刷新策略

| 页面 | 刷新时机 |
|---|---|
| 作业 / 课表 | 仅服务端推送或手动切页时刷屏（无定时刷新，不闪屏） |
| 相册 | 进入相册页后按设定间隔自动轮播（在线取服务器图，离线轮本地缓存） |
| 离线 | 三页均显示最后缓存的画面，恢复联网自动更新 |

## 接口一览

终端（`http://终端IP/`）：`GET /api/state`、`POST /api/setpage`、`POST /api/setamin`、
`POST /api/setpc`、`POST /api/pull`、`GET /api/scan`、`POST /api/setup`、`POST /api/reboot`；
UDP 8266 端口回复 `EPD?` 广播。

服务端（`http://服务器IP:8765/`）：`GET /`、`GET /preview.png`、`GET/POST /api/data`、
`GET /api/album`、`POST /api/album/upload`、`POST /api/album/delete`、`POST /api/push`、
`POST /render`（设备取图）。

## 目录结构

```
firmware/homework_epaper/   ESP32-C3 固件（JD79668 驱动 / 配网 / 取图 / 离线缓存）
firmware/test_colorbars/    屏幕色条测试 sketch（验证排线与驱动）
tools/render.py             渲染 + 数据源 + HTTP 服务（核心）
tools/web/index.html        编辑网页
tools/epd_studio.py         Windows 桌面小程序（可选）
tools/gen_font.py           点阵字库生成（仅换字体时需要）
tools/build.ps1             编译/烧录脚本
tools/data.json.example     数据文件示例（复制为 data.json 使用）
tools/album/                相册图片目录（内置 3 张示例图）
tools/fonts/                文泉驿点阵字体（小字号清晰渲染用）
docs/                       硬件照片与示例渲染图
```

## 已知限制

- 四色屏显示照片是海报化效果（仅四色 + 抖动），黑白风格细节更好，可在网页切换
- 全刷约 25 秒，无局部刷新（JD79668 四色屏特性）
- ESP32-C3 仅 10 个 TCP socket，正常浏览器使用无影响
- 小字号中文渲染依赖 `tools/fonts/` 内的文泉驿点阵字体，请随 render.py 一起部署
