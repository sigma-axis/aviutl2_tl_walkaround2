/*
The MIT License (MIT)

Copyright (c) 2026 sigma-axis

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#pragma once

#include <cstdint>
#include <string>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include "plugin2.h"
#include "config2.h"


////////////////////////////////
// plugin info.
////////////////////////////////
#define PLUGIN_NAME		L"TLショトカ移動2"
#define PLUGIN_VERSION	"v2.33-wip"
#define PLUGIN_AUTHOR	L"σ軸"
#define LEAST_AVIUTL2_VER_STR	"version 2.1.22"
constexpr uint32_t least_aviutl2_ver_num = 2012200;


////////////////////////////////
// globals.
////////////////////////////////
inline constinit HMODULE dll_hinst = nullptr;
inline constinit EDIT_HANDLE const* edit_handle = nullptr;
inline constinit CONFIG_HANDLE* config_handle = nullptr;
