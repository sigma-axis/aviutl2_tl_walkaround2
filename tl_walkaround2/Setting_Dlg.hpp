/*
The MIT License (MIT)

Copyright (c) 2025-2027 sigma-axis

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#pragma once

#include <cstdint>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include "Settings.hpp"

namespace tl_walkaround2
{
	namespace PluginWindow_Detail
	{
		struct Context;
	}
	inline constinit struct PluginWindow {
	private:
		HWND root = nullptr;
		using Context = PluginWindow_Detail::Context;
		Context* cxt = nullptr;
		Settings* tgt = nullptr;

	public:
		HWND hwnd() const { return root; }
		Settings* settings() const { return tgt; }
		HWND create(Settings* bind_target);
		void destroy();
		template<class ParamT> requires(sizeof(ParamT) == sizeof(uintptr_t))
			void post_callback(void(*callback)(ParamT), ParamT param) const
		{
			post_callback(reinterpret_cast<void(*)(uintptr_t)>(callback), std::bit_cast<uintptr_t>(param));
		}
		void post_callback(void(*callback)(uintptr_t), uintptr_t param) const;
		void language_changed() const;

		~PluginWindow() { destroy(); }
	} plugin_window{};
}
