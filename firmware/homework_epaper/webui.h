#pragma once
#include <WebServer.h>

// Web 界面与 API。会读取/修改 g_model，并置全局 redrawRequested 标志
namespace webui {

void setup(WebServer &server);

}  // namespace webui
