/*
The MIT License (MIT)

Copyright (c) 2025-2026 sigma-axis

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#include <cstdint>
#include <algorithm>
#include <utility>
#include <cmath>
#include <limits>
#include <bit>
#include <concepts>
#include <memory>
#include <vector>
#include <set>
#include <map>
#include <tuple>
#include <string>
#include <string_view>
#include <ranges>
#include <cassert>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <CommCtrl.h>
#pragma comment(lib, "comctl32")

#include "plugin2.h"
#include "config2.h"
#include "logging.hpp"
namespace logging = AviUtl2::logging;

#include "Settings.hpp"
#include "Setting_Dlg.hpp"
#include "Commands.hpp"
#include "tl_walkaround2.hpp"
using namespace tl_walkaround2;

////////////////////////////////
// DLL main.
////////////////////////////////
BOOL APIENTRY DllMain(HMODULE hModule, DWORD  ul_reason_for_call, LPVOID lpReserved)
{
	switch (ul_reason_for_call) {
	case DLL_PROCESS_ATTACH:
	{
		dll_hinst = hModule;
		::DisableThreadLibraryCalls(hModule);
		break;
	}
	case DLL_THREAD_ATTACH:
	case DLL_THREAD_DETACH:
		break;
	case DLL_PROCESS_DETACH:
	{
		if (lpReserved != nullptr) break; // do not cleanup if process is terminating.

		// destroy the plugin window before unloading the DLL, to avoid crashes.
		tl_walkaround2::plugin_window.destroy();
		break;
	}
	}
	return TRUE;
}


////////////////////////////////
// exported functions.
////////////////////////////////

// get config handle.
extern "C" __declspec(dllexport) void InitializeConfig(CONFIG_HANDLE* config)
{
	config_handle = config;
}

// least version (since AviUtl2 beta33).
extern "C" __declspec(dllexport) DWORD RequiredVersion()
{
	return least_aviutl2_ver_num;
}

// least version (in case of AviUtl2 before beta33).
extern "C" __declspec(dllexport) bool InitializePlugin(DWORD version)
{
	if (version >= least_aviutl2_ver_num) return true;

	if (logging::logger != nullptr)
		logging::error(L"Requires AviUtl ExEdit2 " LEAST_AVIUTL2_VER_STR L" or later!");
	::MessageBoxW(nullptr,
		PLUGIN_NAME L" は AviUtl ExEdit2 " LEAST_AVIUTL2_VER_STR L" 以降のバージョンが必要です！ "
		L"AviUtl2 の最新版を確認してください．\n"
		PLUGIN_NAME L" requires AviUtl ExEdit2 " LEAST_AVIUTL2_VER_STR L" or later! "
		L"Make sure your AviUtl2 is the latest.",
		PLUGIN_NAME, MB_OK | MB_ICONERROR);
	return false;
}

#define PLUGIN_INFO_FMT(name, ver, author)	(name " " ver " by " author)
#define PLUGIN_INFO		PLUGIN_INFO_FMT(PLUGIN_NAME, PLUGIN_VERSION, PLUGIN_AUTHOR)
constinit COMMON_PLUGIN_TABLE plugin_table = {
	.name = PLUGIN_NAME,
	.information = PLUGIN_INFO_FMT(PLUGIN_NAME, PLUGIN_VERSION, PLUGIN_AUTHOR),
};

// information.
extern "C" __declspec(dllexport) COMMON_PLUGIN_TABLE* GetCommonPluginTable()
{
	return &plugin_table;
}

// register.
extern "C" __declspec(dllexport) void RegisterPlugin(HOST_APP_TABLE* host)
{
	// load settings from .ini.
	settings.load();
	Commands::cursor_undo::queues = { static_cast<size_t>(settings.cursor_undo.queue_size) };

	// 編集ハンドルを作成
	edit_handle = host->create_edit_handle();

	// create and register plugin window.
	tl_walkaround2::plugin_window.create(&settings);
	host->register_window_client(PLUGIN_NAME, tl_walkaround2::plugin_window.hwnd());

	// register menu items.
	for (auto const& item : Commands::edit_menu_items) {
		if (item.callback != nullptr)
			host->register_edit_menu(item.name, item.callback);
		else
			host->register_edit_menu_param(item.name, item.param, item.callback_param);
	}
	for (auto const& item : Commands::obj_menu_items) {
		if (item.callback != nullptr)
			host->register_object_menu(item.name, item.callback);
		else
			host->register_object_menu_param(item.name, item.param, item.callback_param);
	}

	// register event callbacks.
	host->register_project_load_handler([](PROJECT_FILE* project) static {
		Commands::cursor_undo::on_load_project();
	});
	host->register_event_listener(EVENT_TYPE::CHANGE_EDIT_SCENE, nullptr, [](void* param) static {
		Commands::cursor_undo::on_scene_changed();
	});
	host->register_event_listener(EVENT_TYPE::CHANGE_EDIT_FRAME, nullptr, [](void* param) static {
		Commands::cursor_undo::on_frame_changed();
	});
	host->register_event_listener(EVENT_TYPE::UPDATE_OBJECT, nullptr, [](void* param) static {
		Commands::cursor_undo::on_update_object();
	});
	host->register_event_listener(EVENT_TYPE::CHANGE_FOCUS_OBJECT, nullptr, [](void* param) static {
		Commands::follow_focus(
			settings.navigation.layer_follows_focus,
			settings.navigation.scroll_h_follows_focus,
			settings.navigation.scroll_v_follows_focus);
	});
	host->register_event_listener(EVENT_TYPE::RELOAD_LANGUAGE, nullptr, [](void* param) static {
		plugin_window.language_changed();
	});
}
