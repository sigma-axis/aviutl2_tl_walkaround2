/*
The MIT License (MIT)

Copyright (c) 2025-2027 sigma-axis

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#pragma once

#include <cstdint>
#include <span>

#include "UndoHistory.hpp"


struct EDIT_SECTION;
namespace tl_walkaround2::Commands
{
	struct command {
		wchar_t const* name;
		void (*callback)(EDIT_SECTION* edit) = nullptr;
		void (*callback_param)(void* param) = nullptr;
		void* param = nullptr;

		constexpr command(wchar_t const* name, void(*callback)(EDIT_SECTION*))
			: name{ name }, callback{ callback } {}
		constexpr command(wchar_t const* name, void(*callback)(void*), void* param = nullptr)
			: name{ name }
			, callback_param{ callback }
			, param{ param } {}
	};

	extern const std::span<const command> edit_menu_items, obj_menu_items;
	void follow_focus(bool layer, bool scroll_time, bool scroll_layer);

	namespace cursor_undo
	{
		inline cooltime_undo_bundle<int, int> queues{ 0 };
		void on_load_project();
		void on_scene_changed();
		void on_frame_changed();
		void on_update_object();
		void undo(EDIT_SECTION* edit);
		void redo(EDIT_SECTION* edit);
	}
}
