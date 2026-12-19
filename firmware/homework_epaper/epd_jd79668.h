#pragma once
#include <stdint.h>
#include <stddef.h>

// JD79668 4.2" 400x300 四色墨水屏驱动（实测确认参数）
namespace epd {

enum Color : uint8_t {
  BLACK = 0,
  WHITE = 1,
  YELLOW = 2,
  RED = 3,
};

// 初始化（含复位与上电）。返回 false=BUSY 超时
bool init();
// 设置刷新等待期间的回调（例如继续处理 HTTP 请求），nullptr 取消
void setBusyHook(void (*fn)());
// 将 frame 全量写入并触发刷新，阻塞至刷新完成（约 25s）
bool display(const uint8_t *frame, size_t len);
// 进入深度睡眠（刷新后调用；下次显示前需重新 init）
void sleep();
// 唤醒准备（等价 init）
inline void wake() { init(); }

}  // namespace epd
