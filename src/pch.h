#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <d3d11.h>
#include <dxgi1_4.h>
#include <wrl.h>
#include <string>
#include <memory>
#include <vector>
#include <map>
#include <string_view>

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>

#include <nlohmann/json.hpp>

#include "Logger.h"
#include "ConfigManager.h"
#include "EventManager.h"

#define IMGUI_IMPL_OPENGL_LOADER_GLOBALS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif