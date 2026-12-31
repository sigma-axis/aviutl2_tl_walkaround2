/*
The MIT License (MIT)

Copyright (c) 2025-2027 sigma-axis

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#pragma once

#include <cstdint>

namespace tl_walkaround2
{
	inline struct Settings {
	#define decl_prop(type, name, def)	\
		type name = name##_def; \
		constexpr static type name##_def = (def); \
		constexpr static std::wstring_view name##_key = L## #name
	#define decl_prop_minmax(type, name, def, min, max)	\
		decl_prop(type, name, def); \
		constexpr static type name##_min = (min), name##_max = (max)

		enum class ignore_layer : uint32_t {
			none = 0,
			hidden = 1,
			locked = 2,
			hidden_or_locked = 3,
		};
		struct {
			decl_prop_minmax(double, page_rate, 0.25, 0.01, 1.0);
			decl_prop_minmax(int, bpm_grid_div, 4, 1, 16);
			decl_prop(ignore_layer, ignore_layers, ignore_layer::none);
			decl_prop(bool, suppress_shift, false);
			decl_prop(bool, focus_follows, false);

			constexpr static std::wstring_view section = L"search";
		} search{};

		enum class time_unit : uint32_t {
			second = 0,
			frame = 1,
		};
		struct {
			decl_prop(time_unit, unit, time_unit::second);
			decl_prop_minmax(double, length, 1.0, -1'000'000, +1'000'000);

			constexpr static std::wstring_view section = L"stretch";
		} stretch;

		struct {
			decl_prop(bool, layer_follows_focus, false);
			decl_prop(bool, scroll_h_follows_focus, false);
			decl_prop(bool, scroll_v_follows_focus, false);

			constexpr static std::wstring_view section = L"navigation";
		} navigation;

		struct {
			decl_prop_minmax(int, queue_size, 1 << 8, 1 << 4, 1 << 14);
			decl_prop_minmax(double, polling_cooltime, 0.5, 0.0, 10.0);

			constexpr static std::wstring_view section = L"cursor_undo";
		} cursor_undo;

	#undef decl_prop_minmax
	#undef decl_prop

	public:
		void load();

		void save() const;
	} settings{};
}
