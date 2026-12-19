#pragma once
#include <Arduino.h>
#include "canvas.h"

// 跨文件共享的全局状态（定义在 homework_epaper.ino）
extern Canvas g_canvas;
extern String g_ipStr;
extern bool provisionMode;         // 配网模式
extern bool imagePullRequested;    // 请求从 PC 渲染服务取图并刷屏
extern size_t g_imgBufLen;         // 最近一次接收的位图字节数
