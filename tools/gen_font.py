# -*- coding: utf-8 -*-
"""
生成墨水屏点阵字库头文件：
  font_cn16.h : 16x16 GB2312 一级汉字(3755个, 按Unicode排序供二分查找) + 8x16 ASCII
  font_cn24.h : 24x24 标题汉字子集 + 12x24 ASCII
用法: python gen_font.py [输出目录]
"""
import sys
import os
from PIL import Image, ImageFont, ImageDraw

OUT_DIR = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "..", "firmware", "homework_epaper")

# Windows 中文字体候选（按优先级）
FONT_CANDIDATES = [
    r"C:\Windows\Fonts\simhei.ttf",   # 黑体
    r"C:\Windows\Fonts\msyh.ttc",     # 微软雅黑
    r"C:\Windows\Fonts\simsun.ttc",   # 宋体
    r"C:\Windows\Fonts\msyhbd.ttc",
]

TITLE_CHARS = (
    "0123456789"
    "年月日周星期一二三四五六七八九十第"
    "作业课程表备忘录"
    "语数英文体美科信劳德心法音书综心理"
    "今明后天阴阳晴雨雪多云转雷阵雾霾沙尘"
    "小大中暴雨风级无休息℃度"
    "到：:.、，,-—~()()空"
    "配网模式手机连接热点浏览器打开"
    "设置保存成功失败重启设备城市密码名称"
    "屏显切换页扫等待连上已存试"
)


def load_font(px):
    for p in FONT_CANDIDATES:
        if os.path.exists(p):
            return ImageFont.truetype(p, px)
    raise RuntimeError("未找到中文字体，请安装黑体/微软雅黑")


def render_char(font, ch, box, mono_width=None):
    """渲染单字到 boxx box 灰度图，返回 list[bytes] 每行 row_bytes 字节，MSB=最左"""
    w, h = box
    row_bytes = (w + 7) // 8
    img = Image.new("L", (w * 2, h * 2), 0)
    d = ImageDraw.Draw(img)
    d.text((w // 2, h // 2), ch, font=font, fill=255)
    bbox = img.getbbox()
    glyph = Image.new("L", (w, h), 0)
    if bbox:
        # 水平居中，垂直居中
        gw, gh = bbox[2] - bbox[0], bbox[3] - bbox[1]
        x0 = max(0, (w - gw) // 2 - (bbox[0] - w // 2))
        y0 = max(0, (h - gh) // 2 - (bbox[1] - h // 2))
        glyph.paste(img.crop(bbox), (min(x0, w - gw), min(y0, h - gh)))
    threshold = 128
    rows = []
    for y in range(h):
        bits = 0
        for x in range(w):
            bits = (bits << 1) | (1 if glyph.getpixel((x, y)) >= threshold else 0)
        row = bits.to_bytes(row_bytes, "big")
        rows.append(row)
    return rows


def gb2312_level1():
    """返回 GB2312 一级汉字列表（区位 16-55），按区位序"""
    chars = []
    for qu in range(16, 56):
        for wei in range(1, 95):
            try:
                ch = bytes([0xA0 + qu, 0xA0 + wei]).decode("gb2312")
                chars.append(ch)
            except UnicodeDecodeError:
                pass
    return chars


def gen_font16():
    font = load_font(16)
    cn_chars = gb2312_level1()
    entries = []  # (unicode, rows)
    for ch in cn_chars:
        rows = render_char(font, ch, (16, 16))
        entries.append((ord(ch), rows))
    # ASCII 8x16
    ascii_entries = []
    f_ascii = ImageFont.truetype(FONT_CANDIDATES[0], 14) if os.path.exists(FONT_CANDIDATES[0]) else font
    for code in range(32, 127):
        ch = chr(code)
        rows = render_char(f_ascii, ch, (8, 16))
        ascii_entries.append(rows)
    # 按 unicode 排序（二分查找）
    entries.sort(key=lambda e: e[0])

    lines = []
    lines.append("// 自动生成 by gen_font.py — 请勿手改")
    lines.append("#pragma once")
    lines.append("#include <pgmspace.h>")
    lines.append("")
    lines.append("#define FONT16_CN_COUNT %d" % len(entries))
    lines.append("#define FONT16_ASCII_FIRST 32")
    lines.append("#define FONT16_ASCII_COUNT %d" % len(ascii_entries))
    lines.append("")
    # unicode 索引表
    lines.append("static const uint16_t font16_unicode[FONT16_CN_COUNT] PROGMEM = {")
    for i in range(0, len(entries), 12):
        chunk = entries[i:i + 12]
        lines.append("  " + ",".join("0x%04X" % e[0] for e in chunk) + ",")
    lines.append("};")
    lines.append("")
    # 字模 32 字节/字
    lines.append("static const uint8_t font16_cn[FONT16_CN_COUNT * 32] PROGMEM = {")
    for uni, rows in entries:
        hexs = ",".join("0x%02X" % b for row in rows for b in row)
        lines.append("  %s,  // U+%04X %s" % (hexs, uni, chr(uni)))
    lines.append("};")
    lines.append("")
    # ASCII 8x16: 16 字节/字
    lines.append("static const uint8_t font16_ascii[FONT16_ASCII_COUNT * 16] PROGMEM = {")
    for rows in ascii_entries:
        hexs = ",".join("0x%02X" % b for row in rows for b in row)
        lines.append("  %s," % hexs)
    lines.append("};")
    return "\n".join(lines)


def gen_font24():
    font = load_font(24)
    seen = set()
    cn_entries = []  # (unicode, rows)
    for ch in TITLE_CHARS:
        if ch in seen or ord(ch) < 128:
            continue
        seen.add(ch)
        try:
            rows = render_char(font, ch, (24, 24))
            cn_entries.append((ord(ch), rows))
        except Exception:
            pass
    ascii_entries = []
    for code in range(32, 127):
        rows = render_char(font, chr(code), (12, 24))
        ascii_entries.append(rows)
    cn_entries.sort(key=lambda e: e[0])

    lines = []
    lines.append("// 自动生成 by gen_font.py — 请勿手改")
    lines.append("#pragma once")
    lines.append("#include <pgmspace.h>")
    lines.append("")
    lines.append("#define FONT24_CN_COUNT %d" % len(cn_entries))
    lines.append("#define FONT24_ASCII_FIRST 32")
    lines.append("#define FONT24_ASCII_COUNT %d" % len(ascii_entries))
    lines.append("")
    lines.append("static const uint16_t font24_unicode[FONT24_CN_COUNT] PROGMEM = {")
    for i in range(0, len(cn_entries), 12):
        chunk = cn_entries[i:i + 12]
        lines.append("  " + ",".join("0x%04X" % e[0] for e in chunk) + ",")
    lines.append("};")
    lines.append("")
    lines.append("static const uint8_t font24_cn[FONT24_CN_COUNT * 72] PROGMEM = {")
    for uni, rows in cn_entries:
        hexs = ",".join("0x%02X" % b for row in rows for b in row)
        lines.append("  %s,  // U+%04X %s" % (hexs, uni, chr(uni)))
    lines.append("};")
    lines.append("")
    lines.append("static const uint8_t font24_ascii[FONT24_ASCII_COUNT * 48] PROGMEM = {")
    for rows in ascii_entries:
        hexs = ",".join("0x%02X" % b for row in rows for b in row)
        lines.append("  %s," % hexs)
    lines.append("};")
    return "\n".join(lines)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    print("生成 16x16 字库（GB2312 一级 3755 字 + ASCII）...")
    data = gen_font16()
    p1 = os.path.join(OUT_DIR, "font_cn16.h")
    with open(p1, "w", encoding="utf-8") as f:
        f.write(data)
    print("  ->", p1, os.path.getsize(p1), "bytes")

    print("生成 24x24 标题子集字库...")
    data = gen_font24()
    p2 = os.path.join(OUT_DIR, "font_cn24.h")
    with open(p2, "w", encoding="utf-8") as f:
        f.write(data)
    print("  ->", p2, os.path.getsize(p2), "bytes")


if __name__ == "__main__":
    main()
