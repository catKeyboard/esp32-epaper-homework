# -*- coding: utf-8 -*-
"""
墨水屏终端 · 桌面小程序（tkinter，零额外依赖）

功能：
  - 自动发现局域网终端（UDP 广播）或手动填 IP
  - 编辑作业（含正文字号）/ 课程表 / 相册
  - 实时预览（本地渲染，和屏幕上完全一致）
  - 一键推送：保存到 tools/data.json 后通知终端取图

运行：python tools\\epd_studio.py
"""

import io
import json
import os
import shutil
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

from PIL import Image, ImageTk

import render as R

CFG_FILE = os.path.join(R.BASE, "studio.json")
FS_OPTIONS = [12, 14, 16, 18, 20]

_devices = {}      # ip -> name
_active_ip = None


def load_cfg():
    try:
        return json.load(open(CFG_FILE, encoding="utf-8"))
    except Exception:
        return {"devices": [], "ip": ""}


def save_cfg(cfg):
    json.dump(cfg, open(CFG_FILE, "w", encoding="utf-8"), ensure_ascii=False, indent=1)


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("墨水屏终端 · 编辑与推送")
        self.geometry("980x680")
        self.cfg = load_cfg()
        self.data = R.load_data()
        self._photo = None

        self._build_top()
        self.nb = ttk.Notebook(self)
        self.nb.pack(fill="both", expand=True, padx=10, pady=(0, 8))
        self._build_hw()
        self._build_tt()
        self._build_album()
        self._build_set()
        self.nb.bind("<<NotebookTabChanged>>", lambda e: self.refresh_preview())

        bar = tk.Frame(self)
        bar.pack(fill="x", padx=10, pady=(0, 10))
        tk.Button(bar, text="保存并推送", bg="#c62828", fg="white",
                  font=("Microsoft YaHei", 11, "bold"), command=self.save_and_push
                  ).pack(side="left", ipadx=18, ipady=6)
        tk.Button(bar, text="仅保存", command=self.save_only
                  ).pack(side="left", padx=8, ipadx=10, ipady=6)
        tk.Button(bar, text="预览", command=self.refresh_preview
                  ).pack(side="left", ipadx=10, ipady=6)
        self.status = tk.StringVar(value="就绪")
        tk.Label(bar, textvariable=self.status, fg="#666").pack(side="right")

    # ---------- 顶部：设备 ----------
    def _build_top(self):
        top = tk.Frame(self)
        top.pack(fill="x", padx=10, pady=8)
        tk.Label(top, text="终端：", font=("Microsoft YaHei", 10)).pack(side="left")
        self.dev_box = ttk.Combobox(top, width=32, state="readonly")
        self.dev_box.pack(side="left")
        self.dev_box.bind("<<ComboboxSelected>>", self._on_dev)
        tk.Button(top, text="自动发现", command=self.discover).pack(side="left", padx=6)
        self.manual = tk.Entry(top, width=16)
        self.manual.pack(side="left", padx=(12, 4))
        tk.Button(top, text="添加 IP", command=self.add_manual).pack(side="left")
        known = self.cfg.get("devices") or []
        for ip in known:
            _devices[ip] = ip
        self._refresh_dev_box(self.cfg.get("ip", ""))

    def _refresh_dev_box(self, pick=None):
        global _active_ip
        items = [f"{ip}  {name}" for ip, name in _devices.items()]
        self.dev_box["values"] = items
        if not items:
            self.dev_box.set("")
            return
        target = pick or self.cfg.get("ip") or list(_devices)[0]
        for i, (ip, name) in enumerate(_devices.items()):
            if ip == target:
                self.dev_box.current(i)
                _active_ip = ip
        if _active_ip is None:
            self.dev_box.current(0)
            _active_ip = list(_devices)[0]

    def _on_dev(self, _e):
        global _active_ip
        idx = self.dev_box.current()
        ip = list(_devices)[0 if idx < 0 else idx]
        _active_ip = ip
        self.cfg["ip"] = ip
        save_cfg(self.cfg)
        self.status.set(f"当前终端：{ip}")

    def discover(self):
        self.status.set("正在搜索局域网终端…")

        def work():
            found = R.discover(2.0)
            def done():
                if not found:
                    self.status.set("没发现终端（确认终端已联网、与电脑同一 WiFi）")
                    return
                _devices.update(found)
                self.cfg["devices"] = list(_devices)
                save_cfg(self.cfg)
                self._refresh_dev_box(list(found)[0])
                self.status.set(f"发现 {len(found)} 台终端")
            self.after(0, done)

        threading.Thread(target=work, daemon=True).start()

    def add_manual(self):
        ip = self.manual.get().strip()
        if not ip:
            return
        _devices[ip] = ip
        self.cfg["devices"] = list(_devices)
        save_cfg(self.cfg)
        self._refresh_dev_box(ip)
        self.status.set(f"已添加 {ip}")

    # ---------- 作业 ----------
    def _build_hw(self):
        f = tk.Frame(self.nb)
        self.nb.add(f, text="  作业  ")

        fsbar = tk.Frame(f)
        fsbar.pack(fill="x", padx=8, pady=6)
        tk.Label(fsbar, text="正文字号：").pack(side="left")
        self.fs_var = tk.IntVar(value=int(self.data.get("fs") or 16))
        for s in FS_OPTIONS:
            tk.Radiobutton(fsbar, text=f"{s}px", value=s, variable=self.fs_var,
                           command=self.refresh_preview).pack(side="left")
        tk.Label(fsbar, text="（日期/天气固定，不随此设置变化）", fg="#999").pack(side="left", padx=8)

        canvas = tk.Canvas(f, highlightthickness=0)
        sb = ttk.Scrollbar(f, orient="vertical", command=canvas.yview)
        self.hw_frame = tk.Frame(canvas)
        self.hw_frame.bind("<Configure>", lambda e: canvas.configure(scrollregion=canvas.bbox("all")))
        canvas.create_window((0, 0), window=self.hw_frame, anchor="nw")
        canvas.configure(yscrollcommand=sb.set)
        canvas.pack(side="left", fill="both", expand=True, padx=(8, 0), pady=4)
        sb.pack(side="left", fill="y", pady=4)

        tk.Button(f, text="+ 添加科目", command=self.add_subj).pack(side="bottom", fill="x", padx=8, pady=6)
        self._render_hw_rows()

    def _render_hw_rows(self):
        for w in self.hw_frame.winfo_children():
            w.destroy()
        hw = self.data.setdefault("hw", [])
        for i, it in enumerate(hw):
            row = tk.Frame(self.hw_frame, pady=3)
            row.pack(fill="x")
            e = tk.Entry(row, width=10)
            e.insert(0, it.get("s", ""))
            e.pack(side="left")
            e.bind("<KeyRelease>", lambda ev, i=i, w=e: self.data["hw"][i].update(s=w.get()))
            t = tk.Text(row, height=2, width=60, font=("Microsoft YaHei", 10))
            t.insert("1.0", it.get("t", ""))
            t.pack(side="left", padx=6, fill="x", expand=True)
            t.bind("<KeyRelease>", lambda ev, i=i, w=t: self.data["hw"][i].update(t=w.get("1.0", "end-1c")))
            tk.Button(row, text="✕", command=lambda i=i: self.del_subj(i)).pack(side="left")

    def add_subj(self):
        hw = self.data.setdefault("hw", [])
        if len(hw) >= 8:
            messagebox.showinfo("提示", "最多 8 个科目")
            return
        hw.append({"s": "", "t": ""})
        self._render_hw_rows()

    def del_subj(self, i):
        self.data["hw"].pop(i)
        self._render_hw_rows()

    # ---------- 课程表 ----------
    def _build_tt(self):
        f = tk.Frame(self.nb)
        self.nb.add(f, text="  课程表  ")
        tk.Label(f, text="当天那一列会自动黄底红字；只含周一~周五 8 节",
                 fg="#999").pack(anchor="w", padx=10, pady=6)
        grid = tk.Frame(f)
        grid.pack(padx=10, pady=4)
        self.tt_cells = []
        heads = ["节"] + [f"周{x}" for x in "一二三四五"]
        for c, h in enumerate(heads):
            tk.Label(grid, text=h, width=8, bg="#c62828", fg="white",
                     font=("Microsoft YaHei", 10, "bold")).grid(row=0, column=c, padx=1, pady=1, sticky="nsew")
        tt = self.data.get("tt") or [[ "" ] * 5 for _ in range(8)]
        for r in range(8):
            tk.Label(grid, text=str(r + 1), width=8, bg="#f2f2f2").grid(row=r + 1, column=0, padx=1, pady=1, sticky="nsew")
            rowcells = []
            for c in range(5):
                e = tk.Entry(grid, width=10, justify="center", font=("Microsoft YaHei", 10))
                e.insert(0, tt[r][c] if r < len(tt) and c < len(tt[r]) else "")
                e.grid(row=r + 1, column=c + 1, padx=1, pady=1, sticky="nsew")
                rowcells.append(e)
            self.tt_cells.append(rowcells)

    def _collect_tt(self):
        self.data["tt"] = [[e.get() for e in row] for row in self.tt_cells]

    # ---------- 相册 ----------
    def _build_album(self):
        f = tk.Frame(self.nb)
        self.nb.add(f, text="  相册  ")
        bar = tk.Frame(f)
        bar.pack(fill="x", padx=10, pady=8)
        tk.Label(bar, text="风格：").pack(side="left")
        self.style_var = tk.StringVar(value=self.data.get("albumStyle", "color"))
        tk.Radiobutton(bar, text="彩色（四色抖动）", value="color",
                       variable=self.style_var, command=self.refresh_preview).pack(side="left")
        tk.Radiobutton(bar, text="黑白（更清晰）", value="mono",
                       variable=self.style_var, command=self.refresh_preview).pack(side="left")
        tk.Label(bar, text="  间隔(分钟)：").pack(side="left", padx=(16, 4))
        self.amin = tk.Spinbox(bar, from_=1, to=120, width=5)
        self.amin.delete(0, "end")
        self.amin.insert(0, str(self.data.get("amin", 10)))
        self.amin.pack(side="left")
        tk.Button(bar, text="添加图片…", command=self.add_images).pack(side="left", padx=12)
        tk.Button(bar, text="打开相册文件夹", command=lambda: os.startfile(R.ALBUM_DIR)).pack(side="left")

        self.album_list = tk.Listbox(f, height=14)
        self.album_list.pack(fill="both", expand=True, padx=10, pady=(0, 4))
        bottom = tk.Frame(f)
        bottom.pack(fill="x", padx=10, pady=(0, 8))
        tk.Button(bottom, text="删除选中", command=self.del_image).pack(side="left")
        self.album_list.bind("<<ListboxSelect>>", lambda e: self.refresh_preview())
        self._reload_album()

    def _reload_album(self):
        self.album_list.delete(0, "end")
        for n in R.album_files():
            self.album_list.insert("end", n)

    def add_images(self):
        files = filedialog.askopenfilenames(title="选择图片",
                                            filetypes=[("图片", "*.jpg *.jpeg *.png *.bmp *.webp")])
        for p in files:
            try:
                shutil.copy2(p, os.path.join(R.ALBUM_DIR, os.path.basename(p)))
            except Exception as e:
                messagebox.showerror("复制失败", f"{p}\n{e}")
        self._reload_album()
        self.refresh_preview()

    def del_image(self):
        sel = self.album_list.curselection()
        if not sel:
            return
        name = self.album_list.get(sel[0])
        os.remove(os.path.join(R.ALBUM_DIR, name))
        self._reload_album()
        self.refresh_preview()

    # ---------- 设置 ----------
    def _build_set(self):
        f = tk.Frame(self.nb)
        self.nb.add(f, text="  设置  ")
        box = tk.Frame(f)
        box.pack(anchor="w", padx=14, pady=14)
        tk.Label(box, text="天气城市（留空按公网 IP 自动定位）").grid(row=0, column=0, sticky="w")
        self.city = tk.Entry(box, width=30)
        self.city.insert(0, self.data.get("city", ""))
        self.city.grid(row=1, column=0, pady=(2, 14), sticky="w")
        tk.Label(box, text="说明", font=("Microsoft YaHei", 10, "bold")).grid(row=2, column=0, sticky="w")
        tk.Label(box, justify="left", fg="#666", text=(
            "· 作业 / 课程表 / 相册都保存在电脑上（tools/data.json）\n"
            "· 终端只负责取图显示，断电重启后会自动向电脑要画面\n"
            "· 手机也能编辑：浏览器打开 http://电脑IP:8765/\n"
            "· 相册间隔在终端网页上也能改"
        )).grid(row=3, column=0, sticky="w", pady=(4, 0))

    # ---------- 预览 ----------
    def _current_tab(self):
        return self.nb.index(self.nb.select())

    def refresh_preview(self):
        try:
            self._collect_tt()
            self.data["fs"] = int(self.fs_var.get())
            self.data["albumStyle"] = self.style_var.get()
            self.data["amin"] = int(self.amin.get() or 10)
            self.data["city"] = self.city.get()
        except Exception:
            pass
        tab = self._current_tab()
        page = {0: "hw", 1: "tt", 2: "album", 3: "hw"}[tab]
        idx = None
        if page == "album":
            sel = self.album_list.curselection()
            idx = sel[0] if sel else 0
        im, mono, _ = R.build_image(self.data, page, None, idx)
        small = im.resize((R.W, R.H), Image.LANCZOS)
        q = R.quantize(small, R.MONO_PALETTE if mono else R.PALETTE)
        self._show_image(q)

    def _show_image(self, qimg):
        win = tk.Toplevel(self)
        win.title("屏幕预览（400×300 实际效果）")
        big = qimg.resize((R.W * 2, R.H * 2), Image.NEAREST)
        self._photo = ImageTk.PhotoImage(big)
        tk.Label(win, image=self._photo).pack(padx=8, pady=8)

    # ---------- 保存 / 推送 ----------
    def _collect_all(self):
        self._collect_tt()
        self.data["fs"] = int(self.fs_var.get())
        self.data["albumStyle"] = self.style_var.get()
        self.data["amin"] = int(self.amin.get() or 10)
        self.data["city"] = self.city.get()

    def save_only(self):
        self._collect_all()
        R.save_data(self.data)
        self.status.set("已保存到 tools/data.json")

    def save_and_push(self):
        self._collect_all()
        R.save_data(self.data)
        ip = _active_ip or self.cfg.get("ip")
        if not ip:
            messagebox.showwarning("没有终端", "请先「自动发现」或手动添加终端 IP")
            return
        self.status.set(f"正在通知 {ip} 取图…")

        def work():
            R.trigger_pull(ip)
            self.after(0, lambda: self.status.set(f"已通知 {ip}，约 30 秒后上屏"))

        threading.Thread(target=work, daemon=True).start()


if __name__ == "__main__":
    os.makedirs(R.ALBUM_DIR, exist_ok=True)
    App().mainloop()
