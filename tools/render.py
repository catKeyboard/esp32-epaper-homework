# -*- coding: utf-8 -*-
"""
墨水屏渲染与数据服务（PC 端）

职责：
  1. 数据源：tools/data.json（作业 / 课表 / 设置），网页与小程序都改这里
  2. 渲染：400x300 原生 1:1 绘制；小字号用文泉驿点阵字体（tools/fonts/*.pcf）
     配合 fontmode="1" 二值栅格化，大字号用微软雅黑；页面硬阈值量化，
     相册照片用 Atkinson 抖动量化到四色/黑白
  3. 服务：
       GET  /                   单页网页（作业/课程表/相册/设置）
       GET  /preview.png        预览图（page=hw|tt|album, fs, style）
       GET  /api/data           读取数据
       POST /api/data           保存数据
       GET  /api/album          相册列表
       POST /api/album/upload   上传图片（multipart）
       POST /api/album/delete   删除图片
       POST /render             设备取图（body 为设备状态 JSON），返回 30000 字节位图
       GET  /page.bin           上次渲染的位图（调试用）

用法：
  python tools\\render.py --serve                  # 常驻服务（默认端口 8765）
  python tools\\render.py --render hw --out a.png  # 本地渲染一张图看效果
"""

import argparse
import hashlib
import io
import json
import math
import os
import re
import socket
import tempfile
import threading
import time
import urllib.parse
import urllib.request
from datetime import datetime

from PIL import Image, ImageDraw, ImageEnhance, ImageFont, ImageOps

BASE = os.path.dirname(os.path.abspath(__file__))
DATA_FILE = os.path.join(BASE, "data.json")
ALBUM_DIR = os.path.join(BASE, "album")
WEB_FILE = os.path.join(BASE, "web", "index.html")
PORT = 8765

W, H = 400, 300
S = 1  # 1:1 原生渲染；超采样再缩放会把细笔画糊成灰边

PALETTE = [(0, 0, 0), (255, 255, 255), (232, 176, 12), (184, 28, 32)]
BLACK, WHITE, YELLOW, RED = 0, 1, 2, 3
RGB = {BLACK: PALETTE[0], WHITE: PALETTE[1], YELLOW: PALETTE[2], RED: PALETTE[3]}
MONO_PALETTE = [(0, 0, 0), (255, 255, 255)]

WEEK_CN = ["一", "二", "三", "四", "五", "六", "日"]

FONT_FILES = [
    (r"C:\Windows\Fonts\msyhbd.ttc", r"C:\Windows\Fonts\msyh.ttc"),
    (r"C:\Windows\Fonts\msyh.ttc", r"C:\Windows\Fonts\msyh.ttc"),
    (r"C:\Windows\Fonts\simhei.ttf", r"C:\Windows\Fonts\simhei.ttf"),
    # Linux（树莓派）：fonts-noto-cjk / fonts-wqy-microhei
    (r"/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
     r"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"),
    (r"/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
     r"/usr/share/fonts/truetype/wqy/wqy-microhei.ttc"),
]


# ---------------- 字体 ----------------
def _pick_fonts():
    for bold, reg in FONT_FILES:
        if os.path.exists(bold) and os.path.exists(reg):
            return bold, reg
    raise SystemExit("找不到中文字体（msyh.ttc / simhei.ttf）")


BOLD_FILE, REG_FILE = _pick_fonts()
_font_cache = {}

# 点阵字体（思路来自 inksight）：小字号用文泉驿点阵 PCF，按设计像素 1:1 载入，
# 配合 fontmode="1" 二值栅格化，笔画不糊、不丢。缺字体时自动退回矢量字体。
PCF_DIR = os.path.join(BASE, "fonts")
PCF_FONTS = [  # (设计像素, 文件名)
    (12, "wenquanyi_9pt.pcf"),
    (13, "wenquanyi_10pt.pcf"),
    (15, "wenquanyi_11pt.pcf"),
    (16, "wenquanyi_12pt.pcf"),
]
PCF_MAX_REQUEST = 17   # 请求字号小于此值时优先点阵
PCF_MAX_DELTA = 3      # 设计像素与请求字号相差超过此值就不用


def _pcf_font(size):
    best = None
    for px, name in PCF_FONTS:
        path = os.path.join(PCF_DIR, name)
        if not os.path.exists(path):
            continue
        if best is None or abs(px - size) < abs(best[0] - size):
            best = (px, path)
    if best is None or abs(best[0] - size) > PCF_MAX_DELTA:
        return None
    try:
        return ImageFont.truetype(best[1], best[0])
    except Exception:
        return None


def font(size, bold=False):
    key = (size, bold)
    if key not in _font_cache:
        f = None if bold else _pcf_font(size)
        if f is None:
            f = ImageFont.truetype(BOLD_FILE if bold else REG_FILE, size * S)
        _font_cache[key] = f
    return _font_cache[key]


def tw(text, f):
    return f.getlength(text) / S


# ---------------- 天气（Open-Meteo，免 key）----------------
WMO = {
    0: "晴", 1: "晴间多云", 2: "多云", 3: "阴", 45: "雾", 48: "雾凇",
    51: "毛毛雨", 53: "毛毛雨", 55: "毛毛雨", 56: "冻雨", 57: "冻雨",
    61: "小雨", 63: "中雨", 65: "大雨", 66: "冻雨", 67: "冻雨",
    71: "小雪", 73: "中雪", 75: "大雪", 77: "米雪",
    80: "阵雨", 81: "阵雨", 82: "强阵雨", 85: "阵雪", 86: "阵雪",
    95: "雷阵雨", 96: "雷阵雨伴冰雹", 99: "雷阵雨伴冰雹",
}
WIND_CN = ["北", "东北", "东", "东南", "南", "西南", "西", "西北"]


def wind_text(deg, kmh):
    d = WIND_CN[int((deg + 22.5) // 45) % 8]
    ms = kmh / 3.6
    lv = 0 if ms < 0.3 else min(17, int(round(math.pow(ms / 0.836, 2 / 3))))
    return f"{d}风{lv}级"


def http_json(url, timeout=8):
    req = urllib.request.Request(url, headers={"User-Agent": "epd-homework/2.0"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read().decode("utf-8"))


def ip_locate():
    try:
        g = http_json("http://ip-api.com/json/?lang=zh-CN&fields=status,city,lat,lon", timeout=6)
        if g.get("status") == "success":
            return g["city"], g["lat"], g["lon"]
    except Exception:
        pass
    return None, None, None


def get_weather(city, lat=None, lon=None, cache_min=30):
    cache = os.path.join(tempfile.gettempdir(), "epd_weather.json")
    if os.path.exists(cache) and time.time() - os.path.getmtime(cache) < cache_min * 60:
        try:
            return json.load(open(cache, encoding="utf-8"))
        except Exception:
            pass
    try:
        if not city and (not lat or not lon):
            city, lat, lon = ip_locate()
        if lat is None or lon is None:
            if not city:
                return None
            g = http_json("https://geocoding-api.open-meteo.com/v1/search?"
                          + urllib.parse.urlencode({"name": city, "count": 1,
                                                    "language": "zh", "format": "json"}))
            if not g.get("results"):
                return None
            lat, lon = g["results"][0]["latitude"], g["results"][0]["longitude"]
        f = http_json("https://api.open-meteo.com/v1/forecast?" + urllib.parse.urlencode({
            "latitude": lat, "longitude": lon, "timezone": "auto", "forecast_days": 1,
            "daily": "weather_code,temperature_2m_max,temperature_2m_min,"
                     "wind_speed_10m_max,wind_direction_10m_dominant",
        }))
        d = f["daily"]
        wx = {
            "code": d["weather_code"][0],
            "text": WMO.get(d["weather_code"][0], "阴"),
            "tmin": int(round(d["temperature_2m_min"][0])),
            "tmax": int(round(d["temperature_2m_max"][0])),
            "wind": wind_text(d["wind_direction_10m_dominant"][0], d["wind_speed_10m_max"][0]),
            "city": city or "",
        }
        json.dump(wx, open(cache, "w", encoding="utf-8"), ensure_ascii=False)
        return wx
    except Exception as e:
        print(f"[WX] 天气获取失败: {e}")
        return None


# ---------------- 数据 ----------------
DEFAULT_DATA = {
    "hw": [
        {"s": "语文", "t": "1.预习第9课字词\n2.朗读课文两遍"},
        {"s": "数学", "t": "口算一页\n配套练习第30页"},
        {"s": "英语", "t": "抄写单词表第3单元\n听读课文15分钟"},
    ],
    "tt": [
        ["语文", "数学", "英语", "科学", "语文"],
        ["数学", "语文", "数学", "语文", "英语"],
        ["英语", "体育", "科学", "美术", "语文"],
        ["体育", "英语", "语文", "信息", "数学"],
        ["美术", "数学", "体育", "劳动", "美术"],
        ["科学", "音乐", "语文", "德法", "科学"],
        ["综合", "德法", "书法", "心理", "音乐"],
        ["班队", "", "音乐", "体育", "体育"],
    ],
    "city": "",
    "fs": 16,          # 作业正文字号 14/16/18/20
    "amin": 10,        # 相册切换间隔（分钟）
    "albumStyle": "color",   # color / mono
    "albumIndex": 0,
    "page": 0,
}

_data_lock = threading.Lock()


def load_data():
    try:
        with open(DATA_FILE, encoding="utf-8") as f:
            d = json.load(f)
    except Exception:
        d = {}
    for k, v in DEFAULT_DATA.items():
        d.setdefault(k, v)
    return d


def save_data(d):
    with _data_lock:
        json.dump(d, open(DATA_FILE, "w", encoding="utf-8"),
                  ensure_ascii=False, indent=1)


# ---------------- 画布封装 ----------------
class Page:
    def __init__(self, w=W, h=H):
        self.img = Image.new("RGB", (w * S, h * S), "white")
        self.d = ImageDraw.Draw(self.img)
        self.d.fontmode = "1"   # 文字二值栅格化，不开抗锯齿（墨水屏只有纯色像素）

    def text(self, x, y, s, f, color=BLACK, anchor="la"):
        self.d.text((x * S, y * S), s, font=f, fill=RGB[color], anchor=anchor)

    def rect(self, x, y, w, h, color=BLACK, fill=False, width=1):
        box = [x * S, y * S, (x + w) * S - 1, (y + h) * S - 1]
        if fill:
            self.d.rectangle(box, fill=RGB[color])
        else:
            self.d.rectangle(box, outline=RGB[color], width=width * S if width > 1 else 1)

    def rrect(self, x, y, w, h, color, r=4):
        self.d.rounded_rectangle([x * S, y * S, (x + w) * S, (y + h) * S],
                                 radius=r * S, fill=RGB[color])

    def hline(self, x, y, w, color=BLACK, width=1):
        self.d.rectangle([x * S, y * S, (x + w) * S - 1, y * S + width * S - 1], fill=RGB[color])

    def dotted(self, x, y, w, color=BLACK, dash=2, gap=3):
        """点状分隔线：1px 高，虚线段比实线轻，不抢正文"""
        x, w = int(x), int(w)
        for i in range(0, w, dash + gap):
            seg = min(i + dash, w)
            self.d.rectangle([(x + i) * S, y * S, (x + seg) * S - 1, y * S + S - 1],
                             fill=RGB[color])

    def wrap(self, text, f, max_w):
        out = []
        for para in str(text).replace("\r", "").split("\n"):
            if not para:
                out.append("")
                continue
            line = ""
            for ch in para:
                if tw(line + ch, f) <= max_w:
                    line += ch
                    continue
                # 英文/数字不拆词：把行尾那个整词一起挪到下一行
                if (ch.isascii() and ch.isalnum()
                        and line and line[-1].isascii() and line[-1].isalnum()):
                    k = len(line)
                    while k > 0 and line[k - 1].isascii() and line[k - 1].isalnum():
                        k -= 1
                    word = line[k:]
                    if k > 0 and tw(word + ch, f) <= max_w:
                        out.append(line[:k])
                        line = word + ch
                        continue
                if line:
                    out.append(line)
                line = ch
            out.append(line)
        return out


# ---------------- 作业页 ----------------
BODY_TOP, BODY_BOTTOM = 68, 268
# 放不下时先收行距/块间距，最后才降字号；这样每个字号都能看出差别
FIT_STEPS = ((1.40, 9), (1.35, 6), (1.30, 3), (1.25, 0))


def _layout_hw(data, fs):
    """返回 (行列表, 实际字号, 行高, 块间距)"""
    items = [it for it in (data.get("hw") or []) if (it.get("s") or it.get("t"))]
    rows = []
    for size in (fs, fs - 2, 12, 11, 10):
        f_body = font(size)
        for mul, gap in FIT_STEPS:
            lh = int(round(size * mul))
            rows, total = [], 0
            for it in items:
                lines = Page().wrap(str(it.get("t", "")).strip(), f_body, W - 13 - 83)
                rows.append((it.get("s", "").strip(), lines))
                total += max(1, len(lines)) * lh + gap
            if total <= BODY_BOTTOM - BODY_TOP:
                return rows, size, lh, gap
    return rows, 10, 15, 4


def render_homework(data, wx, now):
    p = Page()
    M = 13
    p.text(M, 7, f"{now.year}年{now.month}月{now.day}日", font(26, True), RED)

    wd = f"星期{WEEK_CN[now.weekday()]}"
    p.text(M, 37, wd, font(16, True), RED)
    week_s = f"第{now.isocalendar()[1]}周"
    p.rrect(M + tw(wd, font(16, True)) + 10, 39, tw(week_s, font(13)) + 14, 19, YELLOW, r=3)
    p.text(M + tw(wd, font(16, True)) + 17, 41, week_s, font(13), BLACK)

    if wx:
        tx = W - M - 62
        p.text(tx, 6, f'{wx["tmin"]}~{wx["tmax"]}℃', font(15, True), BLACK)
        p.text(tx, 26, wx["text"], font(14), BLACK)
        p.text(tx, 44, wx["wind"], font(11), BLACK)
    else:
        p.text(W - M, 20, "天气未获取", font(13), BLACK, anchor="ra")

    p.hline(M, 60, W - 2 * M, RED, 2)

    rows, size, lh, gap = _layout_hw(data, int(data.get("fs") or 16))
    f_sub, f_body = font(max(15, size + 1), True), font(size)
    base = f_body.getmetrics()[0]   # 正文首行基线，科目名按同一基线画，左右才齐
    y = BODY_TOP
    for i, (sub, lines) in enumerate(rows):
        if y + lh > BODY_BOTTOM:
            break
        if i and gap >= 5:
            p.dotted(M, y - max(3, gap // 2), W - 2 * M)
        p.text(M, y + base, sub, f_sub, RED, anchor="ls")
        for j, ln in enumerate(lines):
            if y + j * lh > BODY_BOTTOM:
                break
            p.text(M + 70, y + j * lh, ln, f_body, BLACK)
        y += max(1, len(lines)) * lh + gap

    if not rows:
        p.text(W / 2, 150, "暂无作业，请在电脑上添加", font(16), BLACK, anchor="mm")

    p.hline(M, 274, W - 2 * M, BLACK)
    p.text(M, 281, f"更新 {now.strftime('%H:%M')}", font(11), BLACK)
    p.text(W - M, 281, data.get("ip", ""), font(11), BLACK, anchor="ra")
    return p.img


# ---------------- 课程表页 ----------------
def render_timetable(data, wx, now):
    p = Page()
    M = 12
    label_w = 30
    col_w = (W - 2 * M - label_w) / 5.0
    row_h = 27
    y0 = 10
    head_h = 25

    p.text(W / 2, -1, f"课程表　第{now.isocalendar()[1]}周", font(12, True), BLACK, anchor="ma")

    gy = y0 + 10
    p.rect(M, gy, label_w, head_h, YELLOW, fill=True)
    p.text(M + label_w / 2, gy + head_h / 2, "节", font(13, True), BLACK, anchor="mm")
    for c in range(5):
        x = M + label_w + c * col_w
        today = (c == now.weekday())
        p.rect(x, gy, col_w, head_h, YELLOW if today else RED, fill=True)
        p.text(x + col_w / 2, gy + head_h / 2, f"周{WEEK_CN[c]}", font(13, True),
               BLACK if today else WHITE, anchor="mm")

    tt = data.get("tt") or []
    for r in range(8):
        y = gy + head_h + r * row_h
        p.rect(M, y, label_w, row_h, BLACK)
        p.text(M + label_w / 2, y + row_h / 2, str(r + 1), font(12), BLACK, anchor="mm")
        for c in range(5):
            x = M + label_w + c * col_w
            txt = ""
            if r < len(tt) and c < len(tt[r]):
                txt = (tt[r][c] or "").strip()
            today = (c == now.weekday())
            if today:
                p.rect(x, y, col_w, row_h, YELLOW, fill=True)
            p.rect(x, y, col_w, row_h, BLACK)
            if txt:
                f = font(12, today) if tw(txt, font(12, today)) <= col_w - 6 else font(10, today)
                p.text(x + col_w / 2, y + row_h / 2, txt, f, RED if today else BLACK, anchor="mm")

    p.rect(M, gy, label_w + col_w * 5, head_h + row_h * 8, BLACK, width=2)

    p.hline(M, 276, W - 2 * M, BLACK)
    p.text(M, 282, now.strftime("%Y-%m-%d"), font(11), BLACK)
    p.text(W / 2, 282, f'{wx["text"]} {wx["tmin"]}~{wx["tmax"]}℃' if wx else "",
           font(11), BLACK, anchor="ma")
    p.text(W - M, 282, data.get("ip", ""), font(11), BLACK, anchor="ra")
    return p.img


# ---------------- 相册页（全屏，无日期天气）----------------
IMG_EXT = (".jpg", ".jpeg", ".png", ".bmp", ".webp")


def album_files():
    if not os.path.isdir(ALBUM_DIR):
        os.makedirs(ALBUM_DIR, exist_ok=True)
    return sorted(f for f in os.listdir(ALBUM_DIR) if f.lower().endswith(IMG_EXT))


def render_album(index, style="color"):
    files = album_files()
    if not files:
        p = Page()
        p.text(W / 2, H / 2 - 12, "相册为空", font(22, True), BLACK, anchor="mm")
        p.text(W / 2, H / 2 + 22, "把图片放进 tools/album/", font(13), BLACK, anchor="mm")
        return p.img, ""
    name = files[index % len(files)]
    try:
        im = Image.open(os.path.join(ALBUM_DIR, name)).convert("RGB")
    except Exception:
        p = Page()
        p.text(W / 2, H / 2, "图片读取失败", font(18, True), BLACK, anchor="mm")
        return p.img, name
    im = ImageOps.fit(im, (W * S, H * S), method=Image.LANCZOS, centering=(0.5, 0.5))
    im = ImageEnhance.Color(im).enhance(1.6 if style == "color" else 0.0)
    im = ImageOps.autocontrast(im, cutoff=1)
    im = ImageEnhance.Sharpness(im).enhance(1.8)
    return im, name


# ---------------- 量化与打包 ----------------
def quantize(img, palette):
    """照片用：最近色 + Atkinson 抖动（适合图片，但会让黑字边缘泛红）"""
    img = img.convert("RGB")
    px = img.load()
    w, h = img.size
    n = len(palette)
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            best, bd = 0, 1e18
            for i in range(n):
                pr, pg, pb = palette[i]
                d = (r - pr) ** 2 * 0.3 + (g - pg) ** 2 * 0.59 + (b - pb) ** 2 * 0.11
                if d < bd:
                    bd, best = d, i
            px[x, y] = palette[best]
    # Atkinson 抖动
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            best, bd = 0, 1e18
            for i in range(n):
                pr, pg, pb = palette[i]
                d = (r - pr) ** 2 * 0.3 + (g - pg) ** 2 * 0.59 + (b - pb) ** 2 * 0.11
                if d < bd:
                    bd, best = d, i
            pr, pg, pb = palette[best]
            px[x, y] = (pr, pg, pb)
            er, eg, eb = (r - pr) / 8.0, (g - pg) / 8.0, (b - pb) / 8.0
            for dx, dy in ((1, 0), (2, 0), (-1, 1), (0, 1), (1, 1), (0, 2)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < w and 0 <= ny < h:
                    rr, gg, bb = px[nx, ny]
                    px[nx, ny] = (max(0, min(255, int(rr + er))),
                                  max(0, min(255, int(gg + eg))),
                                  max(0, min(255, int(bb + eb))))
    return img


def quantize_page(img):
    """页面用：无彩像素只走黑/白（阈值），彩色像素才在黑/黄/红里取最近色。
    不做误差扩散，避免抗锯齿灰边被拉成红棕色。"""
    img = img.convert("RGB")
    px = img.load()
    w, h = img.size
    colors = (PALETTE[BLACK], PALETTE[WHITE], PALETTE[YELLOW], PALETTE[RED])
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            chroma = max(r, g, b) - min(r, g, b)
            if chroma < 45:
                lum = 0.299 * r + 0.587 * g + 0.114 * b
                px[x, y] = colors[BLACK] if lum < 128 else colors[WHITE]
                continue
            best, bd = BLACK, 1e18
            for i in (BLACK, YELLOW, RED):
                pr, pg, pb = colors[i]
                d = (r - pr) ** 2 * 0.3 + (g - pg) ** 2 * 0.59 + (b - pb) ** 2 * 0.11
                if d < bd:
                    bd, best = d, i
            px[x, y] = colors[best]
    return img


IDX4 = {PALETTE[i]: i for i in range(4)}
IDX2 = {MONO_PALETTE[i]: i for i in range(2)}


def pack(img, mono=False):
    img = img.convert("RGB")
    px = img.load()
    table = IDX2 if mono else IDX4
    out = bytearray()
    for y in range(H):
        for x in range(0, W, 4):
            byte = 0
            for k in range(4):
                v = table.get(px[x + k, y], 1)
                if mono:
                    v = 0 if v == 0 else 1   # 0=黑 1=白（设备色码同值）
                byte = (byte << 2) | v
            out.append(byte)
    return bytes(out)


def build_image(data, page="hw", style=None, index=None, now=None):
    """返回 (300x300 像素图, 是否单色)"""
    now = now or datetime.now()
    wx = None if page == "album" else get_weather(
        data.get("city", ""), data.get("lat") or None, data.get("lon") or None)
    if page == "tt":
        return render_timetable(data, wx, now), False, {}
    if page == "album":
        st = style or data.get("albumStyle", "color")
        im, name = render_album(int(index if index is not None else data.get("albumIndex", 0)), st)
        return im, st == "mono", {"file": name}
    return render_homework(data, wx, now), False, {"wx": wx}


def render_raw(data, page="hw", style=None, index=None):
    im, mono, extra = build_image(data, page, style, index)
    small = im.resize((W, H), Image.LANCZOS)
    if page == "album":
        q = quantize(small, MONO_PALETTE if mono else PALETTE)
    else:
        q = quantize_page(small)
    return pack(q, mono), q, extra


_THUMB_CACHE = {}


def thumb(name, w=200):
    path = os.path.join(ALBUM_DIR, name)
    key = (name, w, os.path.getmtime(path))
    if key not in _THUMB_CACHE:
        im = Image.open(path).convert("RGB")
        im.thumbnail((w, w * 3 // 4), Image.LANCZOS)
        buf = io.BytesIO()
        im.save(buf, "JPEG", quality=80)
        _THUMB_CACHE.clear()
        _THUMB_CACHE[key] = buf.getvalue()
    return _THUMB_CACHE[key]


# ---------------- 设备通信 ----------------
def _post_plain(ip, path, body=b"{}", timeout=6):
    try:
        req = urllib.request.Request(f"http://{ip}{path}", data=body, method="POST",
                                     headers={"Content-Type": "text/plain"})
        urllib.request.urlopen(req, timeout=timeout).read()
        return True
    except Exception:
        return False


def trigger_pull(ip, page=None, wait=40):
    """通知设备取图；顺便把本机地址和相册间隔写进设备（免手工配置）

    page: 0/1/2 时先切页（设备切页后自动取图）；None=保持当前页
    """
    local = local_ip_towards(ip)
    _post_plain(ip, "/api/setpc", local.encode())
    try:
        amin = str(int(load_data().get("amin") or 10))
        _post_plain(ip, "/api/setamin", amin.encode())
    except Exception:
        pass
    if page in (0, 1, 2):
        _post_plain(ip, "/api/setpage", str(page).encode())  # 设备切页后自动取图
    else:
        _post_plain(ip, "/api/pull")
    return True


def fetch_device_state(ip, timeout=4):
    with urllib.request.urlopen(f"http://{ip}/api/state", timeout=timeout) as r:
        return json.loads(r.read().decode("utf-8"))


# ---------------- HTTP 服务 ----------------
_state = {"last_raw": b"", "lock": threading.Lock()}


def make_handler():
    from http.server import BaseHTTPRequestHandler

    class H(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def _send(self, code, ctype, body, extra=None):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            try:
                self.wfile.write(body)
            except Exception:
                pass

        def _json(self, obj, code=200):
            self._send(code, "application/json", json.dumps(obj, ensure_ascii=False).encode("utf-8"))

        # ---------- GET ----------
        def do_GET(self):
            u = urllib.parse.urlparse(self.path)
            qs = urllib.parse.parse_qs(u.query)
            p = u.path

            if p in ("/", "/index.html"):
                try:
                    body = open(WEB_FILE, "rb").read()
                except Exception:
                    body = b"<h1>web/index.html missing</h1>"
                return self._send(200, "text/html; charset=utf-8", body)

            if p == "/preview.png":
                data = load_data()
                page = (qs.get("page") or ["hw"])[0]
                style = (qs.get("style") or [None])[0]
                fs = (qs.get("fs") or [None])[0]
                if fs:
                    data["fs"] = int(fs)
                idx = (qs.get("index") or [None])[0]
                _, qimg, _ = render_raw(data, page, style, int(idx) if idx else None)
                buf = io.BytesIO()
                qimg.save(buf, "PNG")
                return self._send(200, "image/png", buf.getvalue(),
                                  {"Access-Control-Allow-Origin": "*"})

            if p == "/api/data":
                d = load_data()
                d["albumCount"] = len(album_files())
                return self._json(d)

            if p == "/api/discover":
                return self._json({"devices": discover()})

            if p == "/api/album":
                return self._json({"files": album_files()})

            if p == "/thumb":
                name = (qs.get("name") or [""])[0]
                if not name or name not in album_files():
                    return self._json({"ok": 0}, 404)
                return self._send(200, "image/jpeg", thumb(name))

            if p == "/page.bin":
                with _state["lock"]:
                    return self._send(200, "application/octet-stream", _state["last_raw"])

            return self._json({"ok": 0, "err": "not found"}, 404)

        # ---------- POST ----------
        def do_POST(self):
            u = urllib.parse.urlparse(self.path)
            n = int(self.headers.get("Content-Length") or 0)
            body = self.rfile.read(n) if n else b""
            p = u.path

            if p == "/api/data":
                try:
                    incoming = json.loads(body.decode("utf-8"))
                except Exception:
                    return self._json({"ok": 0, "err": "bad json"}, 400)
                d = load_data()
                for k in ("hw", "tt", "city", "fs", "amin", "albumStyle", "page"):
                    if k in incoming:
                        d[k] = incoming[k]
                save_data(d)
                return self._json({"ok": 1})

            if p == "/api/push":
                try:
                    j = json.loads(body.decode("utf-8"))
                    ip = j.get("ip", "")
                    page = j.get("page")
                except Exception:
                    ip, page = "", None
                if ip:
                    trigger_pull(ip, page if page in (0, 1, 2) else None)
                return self._json({"ok": 1 if ip else 0})

            if p == "/api/album/upload":
                saved = self._save_upload(body, self.headers.get("Content-Type", ""))
                return self._json({"ok": 1, "saved": saved})

            if p == "/api/album/delete":
                try:
                    name = json.loads(body.decode("utf-8")).get("name", "")
                except Exception:
                    return self._json({"ok": 0}, 400)
                path = os.path.join(ALBUM_DIR, os.path.basename(name))
                if os.path.exists(path):
                    os.remove(path)
                return self._json({"ok": 1})

            if p == "/render":
                # 设备上报本地状态（page/amin/pc），PC 合并后现场渲染
                try:
                    st = json.loads(body.decode("utf-8")) if body else {}
                except Exception:
                    st = {}
                d = load_data()
                page_no = int(st.get("page", d.get("page", 0)))
                d["page"] = page_no
                data = dict(d)
                data["ip"] = self.client_address[0]
                if page_no == 1:
                    page = "tt"
                elif page_no == 2:
                    page = "album"
                else:
                    page = "hw"
                if page == "album":
                    cnt = len(album_files())
                    if st.get("alb") is not None and cnt:
                        # 设备离线缓存补拉：取指定序号，不推进轮换
                        idx = max(0, min(int(st["alb"]), cnt - 1))
                        rotate = False
                    else:
                        idx = int(d.get("albumIndex", 0))
                        if cnt:
                            idx %= cnt  # 设备按序号缓存，必须传归一化序号
                        rotate = True
                    raw, _, extra = render_raw(data, "album", None, idx)
                    if rotate:
                        d["albumIndex"] = idx + 1
                        save_data(d)
                    print(f"[RENDER] 相册 {extra.get('file', '')} style={d.get('albumStyle')} "
                          f"idx={idx}/{cnt}{' cache' if not rotate else ''}")
                    with _state["lock"]:
                        _state["last_raw"] = raw
                    return self._send(200, "application/octet-stream", raw,
                                      {"X-Alb-Idx": str(idx), "X-Alb-Cnt": str(cnt)})
                else:
                    raw, _, _ = render_raw(data, page)
                    print(f"[RENDER] {page} fs={data.get('fs')}")
                with _state["lock"]:
                    _state["last_raw"] = raw
                return self._send(200, "application/octet-stream", raw)

            return self._json({"ok": 0, "err": "not found"}, 404)

        def _save_upload(self, body, ctype):
            m = re.search(r"boundary=(.+)", ctype or "")
            if not m:
                return []
            boundary = m.group(1).strip().strip('"').encode()
            parts = body.split(b"--" + boundary)
            saved = []
            for part in parts:
                if b"filename=" not in part:
                    continue
                head, _, data = part.partition(b"\r\n\r\n")
                fm = re.search(rb'filename="([^"]+)"', head)
                if not fm:
                    continue
                name = fm.group(1).decode("utf-8", "ignore")
                name = os.path.basename(name)
                if not name.lower().endswith(IMG_EXT):
                    continue
                data = data.rstrip(b"\r\n-")
                os.makedirs(ALBUM_DIR, exist_ok=True)
                with open(os.path.join(ALBUM_DIR, name), "wb") as f:
                    f.write(data)
                saved.append(name)
            return saved

        def log_message(self, *a):
            pass

    return H


def start_server(port=PORT):
    from http.server import ThreadingHTTPServer
    srv = ThreadingHTTPServer(("0.0.0.0", port), make_handler())
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def local_ip_towards(ip):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect((ip, 80))
        return s.getsockname()[0]
    finally:
        s.close()


def discover(timeout=4.0):
    """UDP 广播发现局域网内的终端

    终端刷屏/取图期间仍会应答（busy hook），但单次广播仍可能撞上极短窗口；
    因此循环广播（约每秒一轮）并延长监听，同时补发子网定向广播，
    覆盖 Windows 多网卡时 255.255.255.255 走错网卡的情况。
    """
    found = {}
    targets = ["255.255.255.255"]
    try:
        for ip in socket.gethostbyname_ex(socket.gethostname())[2]:
            t = ip.rsplit(".", 1)[0] + ".255"
            if t not in targets:
                targets.append(t)
    except Exception:
        pass
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    s.settimeout(0.5)
    try:
        t0 = time.time()
        next_send = 0.0
        while time.time() - t0 < timeout:
            if time.time() >= next_send:
                for t in targets:
                    try:
                        s.sendto(b"EPD?", (t, 8266))
                    except OSError:
                        pass
                next_send = time.time() + 1.0
            try:
                data, addr = s.recvfrom(128)
                txt = data.decode("utf-8", "ignore")
                if txt.startswith("EPD:"):
                    _, ip, name = (txt.split(":") + ["", ""])[:3]
                    if ip:
                        found[ip] = name or ip
            except socket.timeout:
                continue
    finally:
        s.close()
    return found


def main():
    ap = argparse.ArgumentParser(description="墨水屏渲染与数据服务")
    ap.add_argument("--serve", action="store_true", help="常驻服务")
    ap.add_argument("--port", type=int, default=PORT)
    ap.add_argument("--render", choices=["hw", "tt", "album"], help="本地渲染一张图")
    ap.add_argument("--out", default=os.path.join(tempfile.gettempdir(), "epd_preview.png"))
    args = ap.parse_args()

    if args.render:
        d = load_data()
        raw, q, _ = render_raw(d, args.render)
        q.save(args.out)
        print(f"[RENDER] {args.render} {len(raw)} bytes -> {args.out}")
        return

    start_server(args.port)
    print(f"[SERVE] http://0.0.0.0:{args.port}  (Ctrl+C 退出)")
    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
