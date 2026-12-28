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


////////////////////////////////
// plugin info.
////////////////////////////////
#define PLUGIN_NAME		L"TLショトカ移動2"
#define PLUGIN_VERSION	"v2.33-wip"
#define PLUGIN_AUTHOR	L"σ軸"
#define LEAST_AVIUTL2_VER_STR	"version 2.1.13"
constexpr uint32_t least_aviutl2_ver_num = 2011300;


////////////////////////////////
// globals.
////////////////////////////////
constinit HMODULE dll_hinst = nullptr;
constinit EDIT_HANDLE const* edit_handle = nullptr;
constinit CONFIG_HANDLE* config_handle = nullptr;
constinit struct Settings {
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
		decl_prop(bool, scroll_follows_focus, false);

		constexpr static std::wstring_view section = L"navigation";
	} navigation;

	struct {
		decl_prop_minmax(int, queue_size, 1 << 8, 1 << 4, 1 << 14);
		decl_prop_minmax(double, polling_cooltime, 0.5, 0.0, 10.0);

		constexpr static std::wstring_view section = L"cursor_undo";
	} cursor_undo;

#undef decl_prop_minmax
#undef decl_prop

private:
	static std::wstring ini_path()
	{
		wchar_t buf[MAX_PATH];
		::GetModuleFileNameW(dll_hinst, buf, std::size(buf));
		std::wstring path{ buf };
		auto pos = path.rfind(L'.');
		if (pos != path.npos) {
			path = path.substr(0, pos) + L".ini";
		}
		else {
			path += L".ini";
		}
		return path;
	}
	template<size_t N>
	static std::wstring read_ini_string(std::wstring_view const& section, std::wstring_view const& key, std::wstring_view const& default_value, std::wstring const& path)
	{
		wchar_t buf[N];
		auto len = ::GetPrivateProfileStringW(
			section.data(), key.data(), default_value.data(),
			buf, static_cast<DWORD>(std::size(buf)),
			path.c_str());
		return std::wstring{ buf, len };
	}
	template<size_t N>
	static void write_ini_value(std::wstring_view const& section, std::wstring_view const& key, auto val, wchar_t const* fmt, std::wstring const& path)
	{
		wchar_t buf[N];
		::swprintf_s(buf, fmt, val);
		::WritePrivateProfileStringW(section.data(), key.data(), buf, path.c_str());
	}

public:
	void load()
	{
		// load from ini file.
		auto path = ini_path();
	#define read_double(sec, key) \
		do { \
			auto raw = read_ini_string<32>(sec.section, sec.key##_key, L"", path); \
			wchar_t* e; double v; \
			sec.key = raw.size() > 0 && (v = std::wcstod(raw.c_str(), &e), *e == L'\0') ? v : sec.key##_def; \
			sec.key = std::clamp(sec.key, sec.key##_min, sec.key##_max); \
		} while (false)
	#define read_int(sec, key) \
		do { \
			sec.key = ::GetPrivateProfileIntW(sec.section.data(), sec.key##_key.data(), sec.key##_def, path.c_str()); \
			sec.key = std::clamp(sec.key, sec.key##_min, sec.key##_max); \
		} while (false)
	#define read_bool(sec, key) sec.key = ::GetPrivateProfileIntW(sec.section.data(), sec.key##_key.data(), sec.key##_def ? 1 : 0, path.c_str()) != 0
	#define read_type(sec, key, type) sec.key = static_cast<type>(::GetPrivateProfileIntW(sec.section.data(), sec.key##_key.data(), static_cast<int>(sec.key##_def), path.c_str()))

		read_double	(search, page_rate);
		read_int	(search, bpm_grid_div);
		read_type	(search, ignore_layers, ignore_layer);
		switch (search.ignore_layers) {
		case ignore_layer::none: case ignore_layer::hidden:
		case ignore_layer::locked: case ignore_layer::hidden_or_locked: break;
		default: search.ignore_layers = search.ignore_layers_def; break; // invalid value, revert to default.
		}
		read_bool	(search, suppress_shift);
		read_bool	(search, focus_follows);

		read_type	(stretch, unit, time_unit);
		switch (stretch.unit) {
		case time_unit::second: case time_unit::frame: break;
		default: stretch.unit = stretch.unit_def; break; // invalid value, revert to default.
		}
		read_double	(stretch, length);

		read_bool	(navigation, layer_follows_focus);
		read_bool	(navigation, scroll_follows_focus);

		read_int	(cursor_undo, queue_size);
		read_double	(cursor_undo, polling_cooltime);

	#undef read_type
	#undef read_bool
	#undef read_int
	#undef read_double

		// logging.
		logging::verbose(L"Settings loaded.");
	}

	void save() const
	{
		// save to ini file.
		auto path = ini_path();
	#define write_val(sec, key, proj, fmt) write_ini_value<16>(sec.section, sec.key##_key, proj(sec.key), fmt, path)
	#define write_int(sec, key) write_val(sec, key, , L"%d")
	#define write_bool(sec, key) write_val(sec, key, [](auto x) { return x ? 1 : 0; } , L"%d")

		write_val	(search, page_rate, , L"%.3f");
		write_int	(search, bpm_grid_div);
		write_val	(search, ignore_layers, std::to_underlying, L"%d");
		write_bool	(search, suppress_shift);
		write_bool	(search, focus_follows);

		write_val	(stretch, unit, std::to_underlying, L"%d");
		write_val	(stretch, length, , L"%.3f");

		write_bool	(navigation, layer_follows_focus);
		write_bool	(navigation, scroll_follows_focus);

		// even though cursor_undo can't change during runtime, save it
		// so missing .ini file will be fully generated.
		write_int	(cursor_undo, queue_size);
		write_val	(cursor_undo, polling_cooltime, , L"%.3f");

	#undef write_bool
	#undef write_int
	#undef write_val

		// logging.
		logging::verbose(L"Settings saved.");
	}
} settings{};

template<class T>
struct undo_history {
	size_t size() const { return n; }
	size_t max_size() const { return N; }
	void forward(T v)
	{
		n++;
		if (n > N) {
			i0 = (i0 + n) % N;
			n = N;
		}
		size_t i = (i0 + n - 1) % N;
		vals[i] = v;
		m = n;
	}
	bool check_forward(T v)
	{
		if (v == peek()) return false;
		forward(v);
		return true;
	}
	bool repush(T& v)
	{
		if (m <= n) return false;
		n++;
		size_t i = (i0 + n - 1) % N;
		v = vals[i];
		return true;
	}
	T peek() const
	{
		if (n == 0) return T{};
		size_t i = (i0 + n - 1) % N;
		return vals[i];
	}
	T backward()
	{
		if (n == 0) return T{};
		else if (n > 1) n--;
		size_t i = (i0 + n - 1) % N;
		return vals[i];
	}
	void clear(T v)
	{
		i0 = n = m = 0;
		forward(v);
	}
	constexpr undo_history(size_t N) : N{ N }, i0{ 0 }, n{ 0 }, m{ 0 }
	{
		vals = std::make_unique_for_overwrite<int[]>(N);
	}
private:
	size_t i0, n, m, N;
	std::unique_ptr<T[]> vals;
};
template<class KeyT, class ValT>
struct undo_bundle {
private:
	size_t max_len;
	std::map<KeyT, undo_history<ValT>> queues{};
	undo_history<ValT>* curr = nullptr;

public:
	void set_key(KeyT const& key, ValT const& init)
	{
		auto p = queues.try_emplace(key, max_len);
		if (p.second) p.first->second.clear(init);
		curr = &p.first->second;
	}
	void clear()
	{
		queues.clear();
		curr = nullptr;
	}
	undo_history<ValT>* current() const { return curr; }
	undo_bundle(size_t max_len) : max_len{ max_len }, queues{} {}
};

template<class KeyT, class ValT>
struct cooltime_undo_bundle : undo_bundle<KeyT, ValT> {
private:
	uint64_t last_poll_time = 0;

public:
	bool is_cooltime(uint64_t curr_time) const
	{
		if (last_poll_time > 0 && (curr_time - last_poll_time) * 0.001 < settings.cursor_undo.polling_cooltime)
			return true;
		return false;
	}
	void set_cooltime(uint64_t curr_time)
	{
		last_poll_time = curr_time;
	}
	static uint64_t get_curr_polltime()
	{
		return ::GetTickCount64();
	}

	bool check_cooltime()
	{
		if (auto const t = get_curr_polltime();
			is_cooltime(t)) return true;
		else set_cooltime(t);
		return false;
	}
	void reset_cooltime()
	{
		set_cooltime(0);
	}

	cooltime_undo_bundle(size_t max_len) : undo_bundle<KeyT, ValT>{ max_len } {};
};

cooltime_undo_bundle<int, int> cursor_undo_queues{ 0 };

template<class CharT>
struct string_pool {
	std::vector<std::basic_string<CharT>> pool{};
	CharT const* operator()(std::basic_string<CharT>&& str)
	{
		return pool.emplace_back(std::move(str)).c_str();
	}
};

string_pool<wchar_t> wstr_pool{};


////////////////////////////////
// helper functions.
////////////////////////////////
template<std::signed_integral IntT>
constexpr IntT normal_modulo(IntT a, IntT b)
{
	// returns a mod b in [0, b).
	// assumes b > 0.
	a %= b;
	if (a < 0) a += b;
	return a;
}

template<size_t N>
bool check_window_class(HWND hwnd, wchar_t const(&class_name)[N])
{
	wchar_t buf[N + 1];
	return N - 1 == ::GetClassNameW(hwnd, buf, std::size(buf))
		&& std::wcsncmp(buf, class_name, N - 1) == 0;
}

static bool write_key_state(uint8_t vk_code, uint8_t& state)
{
	// changes the key state and returns true if changed.
	// state is updated to the previous state.
	uint8_t keystates[256];
	std::ignore = ::GetKeyboardState(keystates);
	if (keystates[vk_code] == state) return false; // no change.

	std::swap(keystates[vk_code], state);
	::SetKeyboardState(keystates);
	return true; // changed.
}

static void remove_messages(HWND hwnd, UINT msg_from, UINT msg_until)
{
	// eliminate messages from the queue.
	for (MSG msg; ::PeekMessageW(&msg, hwnd, msg_from, msg_until, PM_REMOVE) != FALSE; );
}
static void remove_messages(HWND hwnd, UINT message) { remove_messages(hwnd, message, message); }

static EDIT_INFO get_edit_info()
{
	EDIT_INFO info;
	edit_handle->get_edit_info(&info, sizeof(info));
	return info;
};

static std::vector<BPM_INFO> get_bpm_info(EDIT_SECTION* edit)
{
	std::vector<BPM_INFO> ret{};
	ret.resize(edit->get_grid_bpm_list(nullptr, 0, sizeof(BPM_INFO)));
	edit->get_grid_bpm_list(ret.data(), static_cast<int>(ret.size()), sizeof(BPM_INFO));
	return ret;
}
static constexpr auto find_bpm_grid_at(std::vector<BPM_INFO>& bpm_list, int frame, int rate, int scale)
{
	double const t = static_cast<double>(frame) * scale / rate;
	return std::partition_point(bpm_list.begin() + 1, bpm_list.end(),
		[T = std::max(bpm_list.front().start, t)](BPM_INFO const& info) { return info.start <= T; }) - 1;
}

static std::vector<int> collect_mark_points(EDIT_SECTION* edit)
{
	int const len = edit->get_mark_frame_list(nullptr, 0);
	if (len <= 0) return {}; // empty.
	std::vector<int> ret;
	ret.resize(len);
	edit->get_mark_frame_list(ret.data(), len);
	return ret;
}

static wchar_t const* translate(wchar_t const* text, wchar_t const* section = nullptr)
{
	return config_handle->get_language_text(config_handle,
		section != nullptr ? section :
		(L"Plugin." PLUGIN_NAME), text);
}

static std::vector<std::pair<OBJECT_HANDLE, OBJECT_LAYER_FRAME>> get_selected_objects(EDIT_SECTION* edit)
{
	std::vector<std::pair<OBJECT_HANDLE, OBJECT_LAYER_FRAME>> ret{};
	if (int const n = edit->get_selected_object_num(); n > 0) {
		for (int i = 0; i < n; i++)
			ret.emplace_back(edit->get_selected_object(i), OBJECT_LAYER_FRAME{});
	}
	else if (auto const obj = edit->get_focus_object(); obj != nullptr)
		ret.emplace_back(obj, OBJECT_LAYER_FRAME{});
	for (auto& [obj, pos] : ret)
		pos = edit->get_object_layer_frame(obj);
	return ret;
}

// returns the tuple: [layer, frame, do_move].
static std::tuple<int, int, bool> calc_scroll_pos(EDIT_INFO const& curr_info, OBJECT_LAYER_FRAME const& pos)
{
	// calculates the scroll destination so the specified position will be in view.
	int layer = curr_info.display_layer_start, frame = curr_info.display_frame_start;

	// adjust layer-wise.
	if (curr_info.display_layer_start > pos.layer) layer = pos.layer;
	else if (curr_info.display_layer_start + curr_info.display_layer_num - 1 < pos.layer)
		layer = pos.layer - curr_info.display_layer_num + 1;

	// adjust frame-wise.
	if (curr_info.display_frame_start > pos.end)
		frame = std::max(pos.end - (curr_info.display_frame_num >> 1), 0);
	else if (curr_info.display_frame_start + curr_info.display_frame_num - 1 < pos.start)
		frame = std::max(pos.start - (curr_info.display_frame_num >> 1), 0);

	return { layer, frame,
		layer != curr_info.display_layer_start ||
		frame != curr_info.display_frame_start };
}

////////////////////////////////
// window message handler.
////////////////////////////////
extern struct PluginWindow plugin_window;
constinit struct PluginWindow {
	HWND root = nullptr;

private:
	static constexpr std::wstring_view
		class_name = L"TLWalkaround2Client";
	struct ctrl_ids {
		enum id : uint32_t {
			page_rate_label = 1001,
			page_rate_slider,
			page_rate_edit,

			bpm_div_label,
			bpm_div_edit,
			bpm_div_spin,

			ignore_layers_label,
			ignore_layers_combo,
			suppress_shift_check,
			focus_follows_check,

			stretch_label,
			stretch_length_edit,
			stretch_unit_combo,

			layer_focus_check,
			scroll_focus_check,
		};
	};
	struct prv_mes {
		enum id : uint32_t {
			request_callback = WM_USER + 64,
		};
	};
	struct {
		struct {
			HWND label = nullptr;
			HWND slider = nullptr;
			HWND edit = nullptr;

			constexpr static int slider_resolution = 1000, slider_tick_count = 10;
		} page_rate{};
		struct {
			HWND label = nullptr;
			HWND edit = nullptr;
			HWND spin = nullptr;
		} bpm_div{};
		struct {
			HWND label = nullptr;
			HWND combo = nullptr;
		} ignore_layers{};
		struct {
			HWND check = nullptr;
		} suppress_shift{};
		struct {
			HWND check = nullptr;
		} focus_follows{};
		struct {
			HWND label = nullptr;
			HWND edit = nullptr;
			HWND combo = nullptr;
		} stretch;
		struct {
			HWND layer_focus_check = nullptr;
			HWND scroll_focus_check = nullptr;
		} navigation{};
		HFONT gui_font = nullptr;
		int label_width = -1;
		bool initialized() const { return gui_font != nullptr; }

		void layout(HWND root)
		{
			constexpr int margin_0 = 6,
				slider_height_0 = 32,
				unit_height_0 = 26,
				edit_width_0 = 56;

			auto const dpi = ::GetDpiForWindow(root);
			RECT client; ::GetClientRect(root, &client);
			int const pad_y = ::GetSystemMetricsForDpi(SM_CYBORDER, dpi) + 1;
			int const edit_height = font_height(root) + 2 * pad_y;

			auto rescale = [dpi](int x) -> int { return x * dpi / 96; };
			auto repos = [](HWND ctrl, int w, int h, int x, int y) -> int
			{
				::SetWindowPos(ctrl, nullptr, x, y, w, h,
					SWP_NOZORDER | SWP_NOACTIVATE);
				return w;
			};
			margin_1 = rescale(margin_0);
			int const
				unit_height_1 = rescale(unit_height_0),
				slider_height_1 = rescale(slider_height_0),
				edit_width_1 = rescale(edit_width_0);

			// page-rate controls.
			int X = margin_1, Y = margin_1;
			X += repos(page_rate.label, label_width, edit_height - pad_y, X, Y + pad_y) + margin_1;
			X += repos(page_rate.edit, edit_width_1, edit_height, X, Y) + margin_1;
			pos_slider.left = X; pos_slider.top = Y - margin_1 / 2;
			pos_slider.right = client.right - margin_1;
			pos_slider.bottom = pos_slider.top + slider_height_1;
			repos(page_rate.slider, pos_slider.right - pos_slider.left, pos_slider.bottom - pos_slider.top,
				pos_slider.left, pos_slider.top);

			// bpm-grid-division controls.
			X = margin_1; Y += unit_height_1;
			X += repos(bpm_div.label, label_width, edit_height - pad_y, X, Y + pad_y) + margin_1;
			X += repos(bpm_div.edit, edit_width_1 - edit_height, edit_height, X, Y);
			repos(bpm_div.spin, edit_height, edit_height, X, Y);

			// ignore-layers controls.
			X = margin_1; Y += unit_height_1;
			X += repos(ignore_layers.label, label_width, edit_height - pad_y, X, Y + pad_y) + margin_1;
			pos_layer_combo.left = X; pos_layer_combo.top = Y;
			pos_layer_combo.right = pos_slider.right;
			pos_layer_combo.bottom = pos_layer_combo.top + edit_height;
			X += repos(ignore_layers.combo, pos_layer_combo.right - pos_layer_combo.left,
				pos_layer_combo.bottom - pos_layer_combo.top, pos_layer_combo.left, pos_layer_combo.top);

			// suppress-shift control.
			X = margin_1; Y += unit_height_1;
			X += repos(suppress_shift.check, client.right - 2 * margin_1, edit_height, X, Y);

			// focus-follows control.
			X = margin_1; Y += unit_height_1;
			X += repos(focus_follows.check, client.right - 2 * margin_1, edit_height, X, Y);

			// time-stretching controls.
			X = margin_1; Y += unit_height_1;
			X += repos(stretch.label, label_width, edit_height - pad_y, X, Y + pad_y) + margin_1;
			X += repos(stretch.edit, edit_width_1, edit_height, X, Y) + margin_1;
			X += repos(stretch.combo, edit_width_1, edit_height, X, Y);

			// layer-focus control.
			X = margin_1; Y += unit_height_1;
			X += repos(navigation.layer_focus_check, client.right - 2 * margin_1, edit_height, X, Y);

			// scroll-focus control.
			X = margin_1; Y += unit_height_1;
			X += repos(navigation.scroll_focus_check, client.right - 2 * margin_1, edit_height, X, Y);
		}
		void size_changed(int width, int height)
		{
			// resize the slider w.r.t. the window size.
			pos_slider.right = pos_layer_combo.right = width - margin_1;
			::SetWindowPos(page_rate.slider, nullptr,
				pos_slider.left, pos_slider.top,
				pos_slider.right - pos_slider.left, pos_slider.bottom - pos_slider.top,
				SWP_NOZORDER | SWP_NOACTIVATE);
			::SetWindowPos(ignore_layers.combo, nullptr,
				pos_layer_combo.left, pos_layer_combo.top,
				pos_layer_combo.right - pos_layer_combo.left, pos_layer_combo.bottom - pos_layer_combo.top,
				SWP_NOZORDER | SWP_NOACTIVATE);
		}

	private:
		int font_height(HWND root) const
		{
			auto dc = ::GetDC(root);
			auto old_font = ::SelectObject(dc, gui_font);
			TEXTMETRICW tm; ::GetTextMetricsW(dc, &tm);
			::SelectObject(dc, old_font);
			::ReleaseDC(root, dc);
			return tm.tmHeight;
		}

		int margin_1 = {};
		RECT pos_slider = {};
		RECT pos_layer_combo = {};
	} ctrl{};

	void create_window_content()
	{
		if (ctrl.initialized()) return;

		HINSTANCE const hinst = reinterpret_cast<HINSTANCE>(::GetWindowLongPtrW(root, GWLP_HINSTANCE));
		constexpr auto id = [](ctrl_ids::id id) -> HMENU
		{
			return reinterpret_cast<HMENU>(static_cast<uintptr_t>(id));
		};

		NONCLIENTMETRICSW ncm{ .cbSize = sizeof(ncm) };
		::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, 0, &ncm, 0);
		ctrl.gui_font = ::CreateFontIndirectW(&ncm.lfCaptionFont);

		struct text_measurer {
			HWND root; HFONT font;
			HDC dc; HGDIOBJ old_font;
			int& max_width;
			text_measurer(HWND root, HFONT font, int& max_width) : root{ root }, font{ font }, max_width{ max_width }
			{
				dc = ::GetDC(root);
				old_font = ::SelectObject(dc, font);
			}
			~text_measurer()
			{
				::SelectObject(dc, old_font);
				::ReleaseDC(root, dc);
			}

			wchar_t const* operator()(wchar_t const* text) const
			{
				auto text2 = translate(text);
				SIZE sz;
				::GetTextExtentPoint32W(dc, text2, static_cast<int>(wcslen(text2)), &sz);
				if (sz.cx > max_width) max_width = sz.cx;
				return text2;
			}
		};
		text_measurer tm{ root, ctrl.gui_font, ctrl.label_width };

		// create controls.
		// page-rate controls.
		ctrl.page_rate.label = ::CreateWindowExW(
			0, WC_STATICW, tm(L"移動量(%):"),
			WS_VISIBLE | WS_CHILD | SS_SIMPLE,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::page_rate_label), hinst, nullptr);
		ctrl.page_rate.edit = ::CreateWindowExW(
			0, WC_EDITW, L"",
			WS_VISIBLE | WS_CHILD | WS_BORDER | ES_RIGHT/* | ES_NUMBER*/, // ES_NUMBER blocks decimal point.
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::page_rate_edit), hinst, nullptr);
		ctrl.page_rate.slider = ::CreateWindowExW(
			0, TRACKBAR_CLASSW, nullptr,
			WS_VISIBLE | WS_CHILD | TBS_TRANSPARENTBKGND | TBS_AUTOTICKS | TBS_HORZ | TBS_BOTTOM,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::page_rate_slider), hinst, nullptr);

		// bpm-grid-division controls.
		ctrl.bpm_div.label = ::CreateWindowExW(
			0, WC_STATICW, tm(L"BPM移動分母:"),
			WS_VISIBLE | WS_CHILD | SS_SIMPLE,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::bpm_div_label), hinst, nullptr);
		ctrl.bpm_div.edit = ::CreateWindowExW(
			0, WC_EDITW, L"",
			WS_VISIBLE | WS_CHILD | WS_BORDER | ES_RIGHT | ES_NUMBER,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::bpm_div_edit), hinst, nullptr);
		ctrl.bpm_div.spin = ::CreateWindowExW(
			0, UPDOWN_CLASSW, nullptr,
			WS_VISIBLE | WS_CHILD | UDS_ALIGNRIGHT | UDS_AUTOBUDDY | UDS_SETBUDDYINT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::bpm_div_spin), hinst, nullptr);

		// ignore-layers control.
		ctrl.ignore_layers.label = ::CreateWindowExW(
			0, WC_STATICW, tm(L"レイヤー無視:"),
			WS_VISIBLE | WS_CHILD | SS_SIMPLE,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::ignore_layers_label), hinst, nullptr);
		ctrl.ignore_layers.combo = ::CreateWindowExW(
			0, WC_COMBOBOXW, L"",
			WS_VISIBLE | WS_CHILD | CBS_DROPDOWNLIST | CBS_HASSTRINGS,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::ignore_layers_combo), hinst, nullptr);

		// suppress-shift control.
		ctrl.suppress_shift.check = ::CreateWindowExW(
			0, WC_BUTTONW, translate(L"範囲選択を抑制"),
			WS_VISIBLE | WS_CHILD | BS_CHECKBOX | BS_AUTOCHECKBOX,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::suppress_shift_check), hinst, nullptr);

		// focus-follows control.
		ctrl.focus_follows.check = ::CreateWindowExW(
			0, WC_BUTTONW, translate(L"選択オブジェクトの追従"),
			WS_VISIBLE | WS_CHILD | BS_CHECKBOX | BS_AUTOCHECKBOX,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::focus_follows_check), hinst, nullptr);

		// time-stretch controls.
		ctrl.stretch.label = ::CreateWindowExW(
			0, WC_STATICW, tm(L"長さの調整:"),
			WS_VISIBLE | WS_CHILD | SS_SIMPLE,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::stretch_label), hinst, nullptr);
		ctrl.stretch.edit = ::CreateWindowExW(
			0, WC_EDITW, L"",
			WS_VISIBLE | WS_CHILD | WS_BORDER | ES_RIGHT,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::stretch_length_edit), hinst, nullptr);
		ctrl.stretch.combo = ::CreateWindowExW(
			0, WC_COMBOBOXW, L"",
			WS_VISIBLE | WS_CHILD | CBS_DROPDOWNLIST | CBS_HASSTRINGS,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::stretch_unit_combo), hinst, nullptr);

		// layer-focus control.
		ctrl.navigation.layer_focus_check = ::CreateWindowExW(
			0, WC_BUTTONW, translate(L"オブジェクト選択時にレイヤーも選択"),
			WS_VISIBLE | WS_CHILD | BS_CHECKBOX | BS_AUTOCHECKBOX,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::layer_focus_check), hinst, nullptr);

		// scroll-focus control.
		ctrl.navigation.scroll_focus_check = ::CreateWindowExW(
			0, WC_BUTTONW, translate(L"オブジェクト選択時にスクロール追従"),
			WS_VISIBLE | WS_CHILD | BS_CHECKBOX | BS_AUTOCHECKBOX,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			root, id(ctrl_ids::scroll_focus_check), hinst, nullptr);

		// set slider properties.
		::SendMessageW(ctrl.page_rate.slider, TBM_SETRANGE, TRUE, MAKELPARAM(
			static_cast<int>(settings.search.page_rate_min * ctrl.page_rate.slider_resolution),
			ctrl.page_rate.slider_resolution));
		::SendMessageW(ctrl.page_rate.slider, TBM_SETTICFREQ,
			ctrl.page_rate.slider_resolution / ctrl.page_rate.slider_tick_count, 0);
		::SendMessageW(ctrl.page_rate.slider, TBM_SETPOS, TRUE,
			std::lround(settings.search.page_rate * ctrl.page_rate.slider_resolution));

		// set spin properties.
		::SendMessageW(ctrl.bpm_div.spin, UDM_SETRANGE32, settings.search.bpm_grid_div_min, settings.search.bpm_grid_div_max);
		::SendMessageW(ctrl.bpm_div.spin, UDM_SETPOS32, 0, settings.search.bpm_grid_div);

		// set checkbox state.
		::SendMessageW(ctrl.suppress_shift.check, BM_SETCHECK, settings.search.suppress_shift ? BST_CHECKED : BST_UNCHECKED, 0);
		::SendMessageW(ctrl.focus_follows.check, BM_SETCHECK, settings.search.focus_follows ? BST_CHECKED : BST_UNCHECKED, 0);
		::SendMessageW(ctrl.navigation.layer_focus_check, BM_SETCHECK, settings.navigation.layer_follows_focus ? BST_CHECKED : BST_UNCHECKED, 0);
		::SendMessageW(ctrl.navigation.scroll_focus_check, BM_SETCHECK, settings.navigation.scroll_follows_focus ? BST_CHECKED : BST_UNCHECKED, 0);

		// set combo box items and selection.
		::SendMessageW(ctrl.ignore_layers.combo, CB_ADDSTRING, {}, reinterpret_cast<LPARAM>(translate(L"なし")));
		::SendMessageW(ctrl.ignore_layers.combo, CB_ADDSTRING, {}, reinterpret_cast<LPARAM>(translate(L"非表示")));
		::SendMessageW(ctrl.ignore_layers.combo, CB_ADDSTRING, {}, reinterpret_cast<LPARAM>(translate(L"ロック")));
		::SendMessageW(ctrl.ignore_layers.combo, CB_ADDSTRING, {}, reinterpret_cast<LPARAM>(translate(L"非表示とロック")));
		::SendMessageW(ctrl.ignore_layers.combo, CB_SETCURSEL, static_cast<WPARAM>(settings.search.ignore_layers), 0);

		::SendMessageW(ctrl.stretch.combo, CB_ADDSTRING, {}, reinterpret_cast<LPARAM>(translate(L"秒")));
		::SendMessageW(ctrl.stretch.combo, CB_ADDSTRING, {}, reinterpret_cast<LPARAM>(translate(L"フレーム")));
		::SendMessageW(ctrl.stretch.combo, CB_SETCURSEL, static_cast<WPARAM>(settings.stretch.unit), 0);

		// set fonts.
		for (HWND control : {
			ctrl.page_rate.label,
			ctrl.page_rate.edit,
			ctrl.bpm_div.label,
			ctrl.bpm_div.edit,
			ctrl.ignore_layers.label,
			ctrl.ignore_layers.combo,
			ctrl.suppress_shift.check,
			ctrl.focus_follows.check,
			ctrl.stretch.label,
			ctrl.stretch.combo,
			ctrl.stretch.edit,
			ctrl.navigation.layer_focus_check,
			ctrl.navigation.scroll_focus_check,
		}) ::SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(ctrl.gui_font), TRUE);

		// set subclass procedures for tab-navigation.
		for (HWND control : {
			ctrl.page_rate.edit,
			ctrl.page_rate.slider,
			ctrl.bpm_div.edit,
			ctrl.ignore_layers.combo,
			ctrl.suppress_shift.check,
			ctrl.focus_follows.check,
			ctrl.stretch.edit,
			ctrl.stretch.combo,
			ctrl.navigation.layer_focus_check,
			ctrl.navigation.scroll_focus_check,
		}) ::SetWindowSubclass(control, tab_navigation_proc, reinterpret_cast<UINT_PTR>(this), {});

		// initialize the layout.
		ctrl.layout(root);

		// first sync.
		sync_page_rate(true);
		sync_stretch_time(false, true);

		// logging.
		logging::verbose(L"Created controls on the client window.");
	}

public:
	bool create_register_window(HOST_APP_TABLE* host, wchar_t const* caption) const
	{
		WNDCLASSEXW wcex = {
			.cbSize = sizeof(wcex),
			.lpfnWndProc = [](auto... args)
			{
				return plugin_window.wnd_proc(args...);
			},
			.hInstance = ::GetModuleHandleW(nullptr),
			.hCursor = ::LoadCursorW(nullptr, IDC_ARROW),
			.hbrBackground = ::GetSysColorBrush(COLOR_3DFACE),
			.lpszClassName = class_name.data(),
		};
		if (::RegisterClassExW(&wcex) == 0) return false;
		::CreateWindowExW(0, wcex.lpszClassName, caption,
			WS_POPUP,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);

		host->register_window_client(caption, root);

		// logging.
		logging::verbose(L"Created the client window.");
		return true;
	}
	template<class ParamT> requires(sizeof(ParamT) == sizeof(uintptr_t))
	void post_callback(void(*callback)(ParamT), ParamT param) const
	{
		post_callback(reinterpret_cast<void(*)(uintptr_t)>(callback), std::bit_cast<uintptr_t>(param));
	}
	void post_callback(void(*callback)(uintptr_t), uintptr_t param) const
	{
		::PostMessageW(root, prv_mes::request_callback, param, reinterpret_cast<LPARAM>(callback));
	}
	void destroy() const
	{
		if (root != nullptr) ::DestroyWindow(root);
	}

private:
	bool sync_page_rate(bool from_slider) const
	{
		if (from_slider) {
			// page rate slider changed.
			int pos = static_cast<int>(::SendMessageW(ctrl.page_rate.slider, TBM_GETPOS, 0, 0));
			double rate = std::clamp(static_cast<double>(pos) / ctrl.page_rate.slider_resolution,
				settings.search.page_rate_min, settings.search.page_rate_max);

			// update edit box.
			wchar_t buf[16]; ::swprintf_s(buf, L"%.1f", 100 * rate);
			::SetWindowTextW(ctrl.page_rate.edit, buf);

			// update settings.
			settings.search.page_rate = rate;

			// logging.
			logging::verbose(L"Settings synchronized: settings.search.page_rate.");
			return true;
		}
		else {
			// page rate edit changed.
			wchar_t buf[16]; wchar_t* buf_end;
			::GetWindowTextW(ctrl.page_rate.edit, buf, static_cast<int>(std::size(buf)));
			double val = std::wcstod(buf, &buf_end);
			if (*buf_end != L'\0' || std::isinf(val)) {
				// parsing failed.
				sync_page_rate(true);
				return false;
			}
			val /= 100;
			val = std::clamp(val, settings.search.page_rate_min, settings.search.page_rate_max);

			// update slider.
			::SendMessageW(ctrl.page_rate.slider, TBM_SETPOS, TRUE,
				std::lround(val * ctrl.page_rate.slider_resolution));

			// re-format the text.
			sync_page_rate(true);
			return true;
		}
	}

	bool sync_bpm_div() const
	{
		// bpm grid division edit changed.
		wchar_t buf[16];
		::GetWindowTextW(ctrl.bpm_div.edit, buf, static_cast<int>(std::size(buf)));
		int val = std::wcstol(buf, nullptr, 10);
		if (val == 0 || val == LONG_MAX) {
			// parsing failed.
			::swprintf_s(buf, L"%d", settings.search.bpm_grid_div);
			::SetWindowTextW(ctrl.bpm_div.edit, buf);
			return false;
		}

		val = std::clamp(val, settings.search.bpm_grid_div_min, settings.search.bpm_grid_div_max);
		settings.search.bpm_grid_div = val;

		// logging.
		logging::verbose(L"Settings synchronized: settings.search.bpm_grid_div.");
		return true;
	}

	void sync_ignore_layers() const
	{
		// ignore layers combo box changed.
		auto sel = static_cast<Settings::ignore_layer>(::SendMessageW(ctrl.ignore_layers.combo, CB_GETCURSEL, 0, 0));
		switch (sel) {
		case Settings::ignore_layer::none: case Settings::ignore_layer::hidden:
		case Settings::ignore_layer::locked: case Settings::ignore_layer::hidden_or_locked: break;
		default: sel = settings.search.ignore_layers; break; // invalid selection, revert to previous.
		}
		settings.search.ignore_layers = sel;

		// logging.
		logging::verbose(L"Settings synchronized: settings.search.ignore_layers.");
	}

	void sync_suppress_shift() const
	{
		// suppress shift checkbox changed.
		settings.search.suppress_shift =
			::SendMessageW(ctrl.suppress_shift.check, BM_GETCHECK, 0, 0) == BST_CHECKED;

		// logging.
		logging::verbose(L"Settings synchronized: settings.search.suppress_shift.");
	}

	void sync_focus_follows() const
	{
		// focus follows checkbox changed.
		settings.search.focus_follows =
			::SendMessageW(ctrl.focus_follows.check, BM_GETCHECK, 0, 0) == BST_CHECKED;

		// logging.
		logging::verbose(L"Settings synchronized: settings.search.focus_follows.");
	}

	void sync_stretch_time(bool from_combo, bool reset) const
	{
		if (reset) {
			// set the controls to the current setting value.
			wchar_t buf[16];
			switch (settings.stretch.unit) {
			case Settings::time_unit::second: default:
			{
				::swprintf_s(buf, L"%.3f", settings.stretch.length);
				break;
			}
			case Settings::time_unit::frame:
			{
				::swprintf_s(buf, L"%d", std::lround(settings.stretch.length));
				break;
			}
			}

			// update edit box and combo box.
			::SetWindowTextW(ctrl.stretch.edit, buf);
			::SendMessageW(ctrl.stretch.combo, CB_SETCURSEL, static_cast<WPARAM>(settings.stretch.unit), 0);
		}
		else if (from_combo) {
			// time unit combo box changed.
			auto sel = static_cast<Settings::time_unit>(::SendMessageW(ctrl.stretch.combo, CB_GETCURSEL, 0, 0));
			switch (sel) {
			case Settings::time_unit::second: case Settings::time_unit::frame: break;
			default: sel = settings.stretch.unit; break; // invalid selection, revert to previous.
			}
			if (sel != settings.stretch.unit) {
				settings.stretch.unit = sel;

				// convert time units.
				auto const info = get_edit_info();
				switch (settings.stretch.unit) {
				case Settings::time_unit::second: default:
				{
					// frame->second conversion.
					settings.stretch.length = std::round(settings.stretch.length) * info.scale / info.rate;
					break;
				}
				case Settings::time_unit::frame:
				{
					// second->frame conversion.
					settings.stretch.length = std::round(settings.stretch.length * info.rate / info.scale);
				}
				}

				// update the controls.
				sync_stretch_time(false, true);

				// logging.
				logging::verbose(L"Settings synchronized: settings.stretch.unit.");
			}
		}
		else {
			// time-stretching edit changed.
			wchar_t buf[16]; wchar_t* buf_end;
			::GetWindowTextW(ctrl.stretch.edit, buf, static_cast<int>(std::size(buf)));
			double val = std::wcstod(buf, &buf_end);
			if (*buf_end != L'\0' || std::isinf(val)) {
				// parsing failed.
				sync_stretch_time(false, true);
				return;
			}

			val = std::clamp(val, settings.stretch.length_min, settings.stretch.length_max);
			settings.stretch.length = val;

			// logging.
			logging::verbose(L"Settings synchronized: settings.stretch.length.");
		}
	}

	void sync_layer_focus() const
	{
		settings.navigation.layer_follows_focus =
			::SendMessageW(ctrl.navigation.layer_focus_check, BM_GETCHECK, 0, 0) == BST_CHECKED;

		// logging.
		logging::verbose(L"Settings synchronized: settings.navigation.layer_follows_focus.");
	}

	void sync_scroll_focus() const
	{
		settings.navigation.scroll_follows_focus =
			::SendMessageW(ctrl.navigation.scroll_focus_check, BM_GETCHECK, 0, 0) == BST_CHECKED;

		// logging.
		logging::verbose(L"Settings synchronized: settings.navigation.scroll_follows_focus.");
	}

	static LRESULT CALLBACK tab_navigation_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR data)
	{
		PluginWindow* const that = reinterpret_cast<PluginWindow*>(id);

		switch (message) {
		case WM_KEYDOWN:
		{
			// for tab key, move to the next element.
			switch (wparam) {
			case VK_TAB:
			{
				HWND const controls[] = {
					that->ctrl.page_rate.edit,
					that->ctrl.page_rate.slider,
					that->ctrl.bpm_div.edit,
					that->ctrl.ignore_layers.combo,
					that->ctrl.suppress_shift.check,
					that->ctrl.focus_follows.check,
					that->ctrl.stretch.edit,
					that->ctrl.stretch.combo,
					that->ctrl.navigation.layer_focus_check,
					that->ctrl.navigation.scroll_focus_check,
				};
				size_t i = std::find(std::begin(controls), std::end(controls), hwnd) - std::begin(controls);
				if (i >= std::size(controls)) [[unlikely]] break; // not found.

				// determine the next control.
				i += ::GetKeyState(VK_SHIFT) < 0 ? std::size(controls) - 1 : 1;
				i %= std::size(controls);
				::SetFocus(controls[i]);

				// eliminate WM_CHAR messages.
				remove_messages(hwnd, WM_CHAR);
				return 0;
			}
			case VK_RETURN:
			{
				if (!check_window_class(hwnd, WC_EDITW)) break;

				// confirm the input of the text box,
				// by sending a fake EN_KILLFOCUS notification message.
				::SendMessageW(that->root, WM_COMMAND,
					MAKEWPARAM(::GetDlgCtrlID(hwnd), EN_KILLFOCUS),
					reinterpret_cast<LPARAM>(hwnd));

				// eliminate WM_CHAR messages.
				remove_messages(hwnd, WM_CHAR);
				return 0;
			}
			case VK_ESCAPE:
			{
				// set focus to the parent.
				::SetFocus(that->root);

				// eliminate WM_CHAR messages.
				remove_messages(hwnd, WM_CHAR);
				break;
			}
			}
			break;
		}
		case WM_SETFOCUS:
		{
			// select all text if it's an edit control.
			if (check_window_class(hwnd, WC_EDITW))
				::PostMessageW(hwnd, EM_SETSEL, 0, -1);
			break;
		}
		case WM_DESTROY:
		{
			::RemoveWindowSubclass(hwnd, tab_navigation_proc, id);
			break;
		}
		}
		return ::DefSubclassProc(hwnd, message, wparam, lparam);
	}

	LRESULT wnd_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
	{
		switch (message) {
		case WM_CREATE:
		{
			root = hwnd;
			return 0;
		}
		case WM_NCDESTROY:
		{
			// delete the font.
			if (ctrl.initialized()) {
				::DeleteObject(ctrl.gui_font);
				ctrl.gui_font = nullptr;
			}

			// save the setting on terminating.
			settings.save();

			// disable this object.
			root = nullptr;
			break;
		}
		// initialize and re-layout controls.
		case WM_SIZE:
		{
			if (::IsWindowVisible(root) != FALSE)
				create_window_content();

			if (ctrl.initialized())
				ctrl.size_changed(LOWORD(lparam), HIWORD(lparam));
			return 0;
		}
		case WM_DPICHANGED:
		{
			if (ctrl.initialized()) ctrl.layout(root);
			break;
		}
		// messages from children.
		case WM_HSCROLL:
		{
			if (!ctrl.initialized()) break;

			if (reinterpret_cast<HWND>(lparam) == ctrl.page_rate.slider) {
				sync_page_rate(true);
				return 0;
			}
			break;
		}
		case WM_COMMAND:
		{
			if (!ctrl.initialized()) break;

			// synchronize setting values with the controls.
			HWND src = reinterpret_cast<HWND>(lparam);
			switch (auto id_cmd = LOWORD(wparam)) {
			case ctrl_ids::page_rate_edit:
			{
				switch (HIWORD(wparam)) {
				case EN_KILLFOCUS:
				{
					if (sync_page_rate(false)) return 0;
					break;
				}
				}
				break;
			}
			case ctrl_ids::bpm_div_edit:
			{
				switch (HIWORD(wparam)) {
				case EN_KILLFOCUS:
				{
					if (sync_bpm_div()) return 0;
					break;
				}
				}
				break;
			}
			case ctrl_ids::ignore_layers_combo:
			{
				switch (HIWORD(wparam)) {
				case CBN_SELCHANGE:
				{
					sync_ignore_layers();
					return 0;
				}
				}
				break;
			}
			case ctrl_ids::suppress_shift_check:
			{
				switch (HIWORD(wparam)) {
				case BN_CLICKED:
				{
					sync_suppress_shift();
					return 0;
				}
				}
				break;
			}
			case ctrl_ids::focus_follows_check:
			{
				switch (HIWORD(wparam)) {
				case BN_CLICKED:
				{
					sync_focus_follows();
					return 0;
				}
				}
				break;
			}
			case ctrl_ids::stretch_length_edit:
			{
				switch (HIWORD(wparam)) {
				case EN_KILLFOCUS:
				{
					sync_stretch_time(false, false);
					return 0;
				}
				}
				break;
			}
			case ctrl_ids::stretch_unit_combo:
			{
				switch (HIWORD(wparam)) {
				case CBN_SELCHANGE:
				{
					sync_stretch_time(true, false);
					return 0;
				}
				}
				break;
			}
			case ctrl_ids::layer_focus_check:
			{
				switch (HIWORD(wparam)) {
				case BN_CLICKED:
				{
					sync_layer_focus();
					return 0;
				}
				}
				break;
			}
			case ctrl_ids::scroll_focus_check:
			{
				switch (HIWORD(wparam)) {
				case BN_CLICKED:
				{
					sync_scroll_focus();
					return 0;
				}
				}
				break;
			}
			}
			break;
		}
		// private messages.
		case prv_mes::request_callback:
		{
			// call the requested function.
			auto const callback = reinterpret_cast<void(*)(uintptr_t)>(lparam);
			if (callback != nullptr) callback(wparam);
			return 0;
		}
		case WM_KEYDOWN:
		case WM_KEYUP:
		case WM_CHAR:
		case WM_SYSKEYDOWN:
		case WM_SYSKEYUP:
		case WM_SYSCHAR:
		{
			// transfer to the host window.
			::PostMessageW(edit_handle->get_host_app_window(), message, wparam, lparam);
			return 0;
		}
		default:
			break;
		}
		return ::DefWindowProcW(hwnd, message, wparam, lparam);
	}
} plugin_window{};


////////////////////////////////
// timeline searching functions.
////////////////////////////////
static std::vector<int> find_midpoints(EDIT_SECTION* edit, OBJECT_HANDLE obj)
{
	auto const [_, start, end] = edit->get_object_layer_frame(obj);
	int const sz = std::max(edit->get_object_section_num(obj), 1);
	std::vector<int> ret{}; ret.reserve(static_cast<size_t>(sz + 1));

	ret.push_back(start);
	for (int i = 1; i < sz; i++)
		ret.push_back(edit->get_object_section_frame(obj, i));
	ret.push_back(end + 1);
	return ret;
}

static std::tuple<OBJECT_HANDLE, int, int> find_next_obj(EDIT_SECTION* edit, int layer, int frame)
{
	if (frame > edit->info->frame_max) return { nullptr, 0, 0 };

	// firstly find an object from `frame - 1` (whose end frame + 1 might be `frame`).
	auto const obj = edit->find_object(layer, frame - 1);
	if (obj == nullptr) return { nullptr, 0, 0 };

	// if found, then it's the desired one.
	auto const [_, st, ed] = edit->get_object_layer_frame(obj);
	return { obj, st, ed + 1 };
}

static std::tuple<OBJECT_HANDLE, int, int> find_prev_obj(EDIT_SECTION* edit, int layer, int frame)
{
	if (frame < 0) return { nullptr, 0, 0 };

	// firstly find an object from `frame`.
	auto const obj_r = edit->find_object(layer, frame);
	if (obj_r != nullptr) {
		// see if it starts before that frame.
		auto const [_, start, end] = edit->get_object_layer_frame(obj_r);
		if (start <= frame)
			return { obj_r, start, end + 1 };
	}

	// secondly, search from the beginning.
	auto const obj_l = edit->find_object(layer, 0);
	if (obj_l == nullptr || obj_l == obj_r) return { nullptr, 0, 0 };
	// see if it's relevant to the desired frame.
	auto I = edit->get_object_layer_frame(obj_l);
	std::tuple<OBJECT_HANDLE, int, int> ret = { obj_l, I.start, I.end + 1 };
	if (I.end + 1 >= frame) return ret;

	// then perform binary search.
	int frame_l = std::get<2>(ret), frame_r = frame;
	while (frame_l + 1 < frame_r) {
		int frame_m = (frame_l + frame_r) >> 1;
		auto obj_m = edit->find_object(layer, frame_m);
		if (obj_m == obj_r) frame_r = frame_m;
		else {
			// obj_m must be different from both std::get<0>(ret) and obj_r.
			I = edit->get_object_layer_frame(obj_m);
			ret = { obj_m, I.start, I.end + 1 };
			if (I.end + 1 >= frame) break;

			frame_l = std::get<2>(ret);
		}
	}
	return ret;
}

static size_t find_next_midpoint(std::vector<int> const& midpoints, int frame)
{
	// find the least midpoint which is >= `frame`.
	// `midpoints` is in ascending order, so find by binary search.
	// `frame` is assumed to be contained in the range.
	// returns the index of the found midpoint.
	int l = -1, r = static_cast<int>(midpoints.size());
	while (l + 1 < r) {
		int m = (l + r) >> 1;
		if (midpoints[m] >= frame) r = m;
		else l = m;
	}
	assert(r != static_cast<int>(midpoints.size()));
	return r;
}

static size_t find_prev_midpoint(std::vector<int> const& midpoints, int frame)
{
	// find the greatest midpoint which is <= `frame`.
	// `midpoints` is in ascending order, so find by binary search.
	// `frame` is assumed to be contained in the range.
	// returns the index of the found midpoint.
	auto idx = find_next_midpoint(midpoints, frame);
	if (midpoints[idx] > frame) idx--;
	return idx;
}

static int find_boundary(EDIT_SECTION* edit, int layer, int frame, bool forward, bool allow_midpt)
{
	if (forward) {
		// search forward
		auto const [obj, obj_start, obj_end] = find_next_obj(edit, layer, frame);
		if (obj == nullptr) return edit->info->frame_max; // no more object
		else if (allow_midpt && frame > obj_start) {
			// see if there is a midpoint on the found object.
			auto const midpoints = find_midpoints(edit, obj);
			[[assume(midpoints.size() >= 2)]];
			if (midpoints.size() > 2) {
				auto const idx = find_next_midpoint(midpoints, frame);
				return midpoints[idx];
			}
		}
		return frame <= obj_start ? obj_start : obj_end;
	}
	else {
		// search backward
		auto const [obj, obj_start, obj_end] = find_prev_obj(edit, layer, frame);
		if (obj == nullptr) return 0; // no more object
		else if (allow_midpt && obj_end > frame) {
			// see if there is a midpoint on the found object.
			auto const midpoints = find_midpoints(edit, obj);
			[[assume(midpoints.size() >= 2)]];
			if (midpoints.size() > 2) {
				auto const idx = find_prev_midpoint(midpoints, frame);
				return midpoints[idx];
			}
		}
		return obj_end <= frame ? obj_end : obj_start;
	}
}


////////////////////////////////
// BPM calculation helpers.
////////////////////////////////
struct Timeline_calc {
	int rate, scale; // numerator and denominator of framerate.
	constexpr Timeline_calc(int r, int s) : rate(r), scale(s) {}
	constexpr double frame_to_second(double frame_num) const
	{
		return frame_num * scale / rate;
	}
	constexpr double second_to_frame(double second_num) const
	{
		return second_num * rate / scale;
	}
};
struct BPM_grid_calc : Timeline_calc {
	double tempo; double offset;
	constexpr BPM_grid_calc(float t, double o, int r, int s)
		: Timeline_calc{ r, s }
		, tempo(t), offset(o) {}

	constexpr double beat_to_frame(double beat_num) const
	{
		//return second_to_frame(beat_to_second(beat_num));
		//return 60 * rate * beat_num / (tempo * scale) + rate * offset / scale;
		return (60 * beat_num + tempo * offset) * rate / (tempo * scale);
	}
	int beat_to_frame_int(double beat_num) const
	{
		// rounding is upward.
		return static_cast<int>(std::ceil(beat_to_frame(beat_num)));
	}
	constexpr double frame_to_beat(double frame_num) const
	{
		//return second_to_beat(frame_to_second(frame_num));
		//return (frame_num * scale / rate - offset) * tempo / 60.0;
		return (tempo * scale * frame_num - tempo * rate * offset) / (60.0 * rate);
	}

	constexpr double beat_to_second(double beat_num) const
	{
		return 60.0 * beat_num / tempo + offset;
	}
	constexpr double second_to_beat(double second_num) const
	{
		return (second_num - offset) * tempo / 60.0;
	}
};


////////////////////////////////
// moving cursor functions.
////////////////////////////////
static void move_frame_wrap(EDIT_SECTION* edit, int layer, int frame)
{
	frame = std::clamp(frame, 0, edit->info->frame_max);
	int const d_layer = layer - edit->info->layer,
		d_frame = frame - edit->info->frame;
	if (d_layer == 0 && d_frame == 0) return;

	if (auto* queue = cursor_undo_queues.current(); queue != nullptr)
		queue->check_forward(frame);
	if (settings.search.suppress_shift) {
		// fake keyboard state.
		uint8_t key_state = 0x00;
		if (write_key_state(VK_SHIFT, key_state)) {
			// rewind the key state after the callback returns.
			plugin_window.post_callback([](uintptr_t key_state) static
			{
				uint8_t state = static_cast<uint8_t>(key_state);
				write_key_state(VK_SHIFT, state);
			}, key_state);
		}
	}
	edit->set_cursor_layer_frame(layer, frame);

	// let the focus follow the cursor.
	if (d_frame != 0 && settings.search.focus_follows) {
		auto const obj = edit->get_focus_object();
		if (obj != nullptr) {
			auto pos = edit->get_object_layer_frame(obj);
			if (frame < pos.start || pos.end < frame) {
				auto const tgt = edit->find_object(pos.layer, frame);
				if (tgt != nullptr && tgt != obj) {
					pos = edit->get_object_layer_frame(tgt);
					if (pos.start <= frame && frame <= pos.end) {
						edit->set_focus_object(tgt);
					}
				}
			}
		}
	}
}
static void move_layer_core(EDIT_SECTION* edit, bool forward, bool allow_midpt)
{
	// move to the next point of the layer the focused object is on.
	// (if there's no focused object, fallback to the currently selected layer.)
	auto const obj = edit->get_focus_object();
	int const frame = edit->info->frame + (forward ? +1 : -1),
		layer = obj != nullptr ?
			edit->get_object_layer_frame(obj).layer :
			edit->info->layer;
	int next_frame = find_boundary(edit, layer, frame, forward, allow_midpt);
	move_frame_wrap(edit, edit->info->layer, next_frame);
}

static void move_scene_core(EDIT_SECTION* edit, bool forward, bool allow_midpt)
{
	// move to the next point of the entire scene.
	int const frame = edit->info->frame + (forward ? +1 : -1);
	int next_frame = forward ? edit->info->frame_max : 0;
	for (int layer = edit->info->layer_max; layer >= 0; layer--) {
		if ((settings.search.ignore_layers == Settings::ignore_layer::hidden ||
			settings.search.ignore_layers == Settings::ignore_layer::hidden_or_locked)
			&& !edit->get_layer_enable(layer)) continue;
		if ((settings.search.ignore_layers == Settings::ignore_layer::locked ||
			settings.search.ignore_layers == Settings::ignore_layer::hidden_or_locked)
			&& edit->get_layer_lock(layer)) continue;

		auto f = find_boundary(edit, layer, frame, forward, allow_midpt);
		next_frame = (next_frame > f) == forward ? f : next_frame;
	}
	move_frame_wrap(edit, edit->info->layer, next_frame);
}

static void move_per_page(EDIT_SECTION* edit, double rate)
{
	// move by page.
	int const delta = std::lround(edit->info->display_frame_num * rate);
	move_frame_wrap(edit, edit->info->layer, edit->info->frame + delta);
}

static void move_to_focused(EDIT_SECTION* edit, bool do_layer, bool do_frame)
{
	if (!do_layer && !do_frame) return;

	// move to the start or end of the focused object, if the cursor is out of the range.
	auto const obj = edit->get_focus_object();
	if (obj != nullptr) {
		auto const [layer, start, end] = edit->get_object_layer_frame(obj);
		int next_frame = edit->info->frame;
		if (next_frame < start) next_frame = start;
		else if (next_frame > end) next_frame = end;
		move_frame_wrap(edit,
			do_layer ? layer : edit->info->layer,
			do_frame ? next_frame : edit->info->frame);
	}
}

static void move_to_timeline_center(EDIT_SECTION* edit)
{
	// move to the center of the timeline view.
	int const next_frame = edit->info->display_frame_start + (edit->info->display_frame_num >> 1);
	move_frame_wrap(edit, edit->info->layer, next_frame);
}


////////////////////////////////
// horizontal scroll functions.
////////////////////////////////
static void scroll_horiz_per_page(EDIT_SECTION* edit, double rate)
{
	int const delta = std::lround(edit->info->display_frame_num * rate);
	if (delta != 0)
		edit->set_display_layer_frame(edit->info->display_layer_start, edit->info->display_frame_start + delta);
}

static void scroll_horiz_to_start_end(EDIT_SECTION* edit, bool to_start)
{
	int const frame = to_start ? 0 : (edit->info->frame_max - (edit->info->display_frame_num >> 1));
	edit->set_display_layer_frame(edit->info->display_layer_start, frame);
}

static void scroll_horiz_to_cursor(EDIT_SECTION* edit)
{
	// scroll so the cursor is centered.
	int const next_frame = edit->info->frame - (edit->info->display_frame_num >> 1);
	if (next_frame != edit->info->display_frame_start)
		edit->set_display_layer_frame(edit->info->display_layer_start, next_frame);
}

static void scroll_to_focused(EDIT_SECTION* edit)
{
	// scroll so the focused object is centered.
	auto const obj = edit->get_focus_object();
	if (obj != nullptr) {
		auto [layer, start, end] = edit->get_object_layer_frame(obj);
		int next_frame = edit->info->display_frame_start, next_layer = edit->info->display_layer_start;
		if (int const center_frame = edit->info->display_frame_start + (edit->info->display_frame_num >> 1);
			end < center_frame || center_frame < start) {
			// move so the nearest edge is centered.
			next_frame = (end < center_frame ? end : start) - (edit->info->display_frame_num >> 1);
		}
		// move so the target layer is centered.
		next_layer = layer - (edit->info->display_layer_num >> 1);

		// then scroll.
		if (next_frame != edit->info->display_frame_start || next_layer != edit->info->display_layer_start)
			edit->set_display_layer_frame(next_layer, next_frame);
	}
}


////////////////////////////////
// vertical scroll functions.
////////////////////////////////
static void scroll_vert_to_top_bottom(EDIT_SECTION* edit, bool to_top)
{
	int const layer = to_top ? 0 : (edit->info->layer_max - (edit->info->display_layer_num >> 1));
	edit->set_display_layer_frame(layer, edit->info->display_frame_start);
}

static void scroll_vert_to_selected(EDIT_SECTION* edit)
{
	// scroll so the target layer is centered.
	int const next_layer = edit->info->layer - (edit->info->display_layer_num >> 1);
	if (next_layer != edit->info->display_layer_start)
		edit->set_display_layer_frame(next_layer, edit->info->display_frame_start);
}


////////////////////////////////
// object focus functions.
////////////////////////////////
static void focus_left_right_object(EDIT_SECTION* edit, bool right)
{
	OBJECT_HANDLE target_obj;
	auto const curr_obj = edit->get_focus_object();
	if (curr_obj == nullptr) {
		// focus the object at the current layer/frame position.
		target_obj = edit->find_object(edit->info->layer, edit->info->frame);
	}
	else {
		auto const [layer, start, end] = edit->get_object_layer_frame(curr_obj);
		target_obj = right ? edit->find_object(layer, end + 1) :
			std::get<0>(find_prev_obj(edit, layer, start - 1));
	}

	if (target_obj != nullptr) edit->set_focus_object(target_obj);
}

static void focus_above_below_layer_object(EDIT_SECTION* edit, bool below)
{
	int const layer_end = below ? edit->info->layer_max + 1 : -1, layer_delta = below ? +1 : -1;
	auto const curr_obj = edit->get_focus_object();
	if (curr_obj == nullptr) return;

	// find the nearest object to the mid_frame.
	auto const [curr_layer, start, end] = edit->get_object_layer_frame(curr_obj);
	int const mid_frame = (start + end) >> 1;
	std::pair<OBJECT_HANDLE, int> minimum = { nullptr, std::numeric_limits<int>::max() }; // (obj, distance)
	for (int layer = curr_layer + layer_delta; minimum.first == nullptr && layer != layer_end; layer += layer_delta) {
		// make the list of candidate objects, which has intersection with the [start, end] range.
		for (int frame = start; frame <= mid_frame; ) {
			auto const obj = edit->find_object(layer, frame);
			if (obj == nullptr) break;
			auto const [_, obj_start, obj_end] = edit->get_object_layer_frame(obj);
			if (obj_start > end) break; // no more intersection

			// measure the distance to the mid_frame.
			int const distance = std::max({ 0, obj_start - mid_frame, mid_frame - obj_end });
			if (distance < minimum.second) minimum = { obj, distance };
			frame = obj_end + 1;
		}
	}

	// then set the focus.
	if (minimum.first != nullptr)
		edit->set_focus_object(minimum.first);
}


////////////////////////////////
// BPM grid operations.
////////////////////////////////
static void move_to_bpm_grid(EDIT_SECTION* edit, int tempo_factor_num, int tempo_factor_den, bool by_measure, bool forward)
{
	Timeline_calc const tl_calc{
		edit->info->rate,
		edit->info->scale
	};

	int const curr_frame = edit->info->frame;
	double const curr_time = tl_calc.frame_to_second(curr_frame);
	auto bpm_list = get_bpm_info(edit);
	auto it_bpm = find_bpm_grid_at(bpm_list, curr_frame, tl_calc.rate, tl_calc.scale);
	if (!forward &&
		static_cast<int>(std::ceil(tl_calc.second_to_frame(it_bpm->start))) >= curr_frame &&
		it_bpm != bpm_list.begin()) it_bpm--;

	// find the nearest BPM grid point.
	BPM_grid_calc const bpm_calc{
		it_bpm->tempo * tempo_factor_num / (tempo_factor_den * (by_measure ? it_bpm->beat : 1)),
		it_bpm->start + it_bpm->offset,
		tl_calc.rate, tl_calc.scale
	};

	int next_frame;
	if (forward) {
		// calculate from the next frame.
		double const target_beat = std::max(
			std::floor(bpm_calc.frame_to_beat(curr_frame)) + 1,
			std::floor(bpm_calc.frame_to_beat(curr_frame + 1)));
		next_frame = bpm_calc.beat_to_frame_int(target_beat);

		// stop at the boundary of BPM grid settings.
		if (it_bpm != bpm_list.end() - 1) {
			auto const it_next = it_bpm + 1;
			int const cand = static_cast<int>(std::ceil(
				it_next->start * edit->info->rate / edit->info->scale));
			if (cand > curr_frame) next_frame = std::min(next_frame, cand);
		}
	}
	else {
		// calculate from the previous frame.
		double const target_beat =
			std::floor(bpm_calc.frame_to_beat(curr_frame - 1));
		next_frame = bpm_calc.beat_to_frame_int(target_beat);

		// stop at the boundary of BPM grid settings.
		int const cand = static_cast<int>(std::ceil(
			it_bpm->start * edit->info->rate / edit->info->scale));
		if (cand < curr_frame) next_frame = std::max(next_frame, cand);
	}

	// then move to the BPM grid.
	move_frame_wrap(edit, edit->info->layer, next_frame);
}

static void shift_bpm_grid_nearest_measure_to_cursor(EDIT_SECTION* edit)
{
	Timeline_calc const tl_calc{
		edit->info->rate,
		edit->info->scale
	};

	int const curr_frame = edit->info->frame;
	double const curr_time = tl_calc.frame_to_second(curr_frame);
	auto bpm_list = get_bpm_info(edit);
	auto const it_bpm = find_bpm_grid_at(bpm_list, curr_frame, tl_calc.rate, tl_calc.scale);

	// shift the BPM grid offset so that the nearest measure line is on the cursor.
	BPM_grid_calc const bpm_calc{
		it_bpm->tempo / it_bpm->beat,
		it_bpm->start + it_bpm->offset,
		tl_calc.rate, tl_calc.scale
	};

	// find the nearest measure.
	double const measure = std::round(bpm_calc.frame_to_beat(curr_frame));

	// calculate the frame at that measure.
	int const measure_frame = bpm_calc.beat_to_frame_int(measure);

	// then move the BPM grid.
	it_bpm->offset = static_cast<float>(it_bpm->offset + curr_time - bpm_calc.frame_to_second(measure_frame));
	edit->set_grid_bpm_list(bpm_list.data(), static_cast<int>(bpm_list.size()), sizeof(BPM_INFO));
}

static void shift_bpm_grid_offset(EDIT_SECTION* edit, int frames)
{
	Timeline_calc const tl_calc{
		edit->info->rate,
		edit->info->scale
	};

	int const curr_frame = edit->info->frame;
	auto bpm_list = get_bpm_info(edit);
	auto const it_bpm = find_bpm_grid_at(bpm_list, curr_frame, tl_calc.rate, tl_calc.scale);

	// move the BPM grid.
	it_bpm->offset = static_cast<float>(it_bpm->offset + tl_calc.frame_to_second(frames));
	edit->set_grid_bpm_list(bpm_list.data(), static_cast<int>(bpm_list.size()), sizeof(BPM_INFO));
}


////////////////////////////////
// marker navigation.
////////////////////////////////
static int find_neighbor_mark(std::vector<int> const& marks, int frame, bool forward, int frame_max)
{
	auto it = std::partition_point(marks.begin(), marks.end(),
		[f = forward ? frame + 1 : frame](int m) { return m < f; });
	if (forward)
		return it == marks.end() ? frame_max : *it;
	else
		return it == marks.begin() ? 0 : *(it - 1);
}

static void move_to_mark(EDIT_SECTION* edit, bool forward)
{
	int const frame = find_neighbor_mark(collect_mark_points(edit),
		edit->info->frame, forward, edit->info->frame_max);
	move_frame_wrap(edit, edit->info->layer, frame);
}

static void move_to_mark_absolute(EDIT_SECTION* edit, int index)
{
	auto const marks = collect_mark_points(edit);
	if (static_cast<size_t>(index) >= marks.size()) return; // invalid.
	move_frame_wrap(edit, edit->info->layer, marks[index]);
}

static void scroll_to_mark(EDIT_SECTION* edit, bool forward)
{
	int const half_num = edit->info->display_frame_num >> 1;
	int const frame = find_neighbor_mark(collect_mark_points(edit),
		edit->info->display_frame_start + half_num, forward, edit->info->frame_max);
	edit->set_display_layer_frame(edit->info->display_layer_start, std::max(0, frame - half_num));
}

static void scroll_to_mark_absolute(EDIT_SECTION* edit, int index)
{
	auto const marks = collect_mark_points(edit);
	if (static_cast<size_t>(index) >= marks.size()) return; // invalid.
	int const half_num = edit->info->display_frame_num >> 1;
	edit->set_display_layer_frame(edit->info->display_layer_start, std::max(0, marks[index] - half_num));
}

static void toggle_unnamed_mark(EDIT_SECTION* edit)
{
	auto const marks = collect_mark_points(edit);
	int const frame = edit->info->frame;
	auto const it = std::partition_point(marks.begin(), marks.end(), [f = frame](int m) { return m < f; });

	int state;
	if (it != marks.end() && *it == frame) {
		auto const name = edit->get_mark_frame_memo(frame);
		if (name == nullptr || *name == L'\0') {
			edit->clear_mark_frame(frame);
			state = 1;
		}
		else state = 2;
	}
	else {
		edit->set_mark_frame(frame, nullptr);
		state = 0;
	}

	// output an information message.
	constexpr std::wstring_view pats[] = {
		L"Created an unnamed mark at %d F.",
		L"Removed an unnamed mark at %d F.",
		L"Cannot remove the mark at %d F, because it has a valid name.",
	};
	constexpr size_t len_num = std::wstring_view{ L"-2147483648" }.size();
	wchar_t buf[std::bit_ceil(std::max({ pats[0].size(), pats[1].size(), pats[2].size(), }) + (len_num - 2) + 1)];
	auto const len = ::swprintf_s(buf, pats[state].data(), frame);
	logging::info(buf);
}


////////////////////////////////
// repositioning objects.
////////////////////////////////
enum class Direction {
	Left, Right, Up, Down,
};
static void move_selected_objects(EDIT_SECTION* edit, Direction dir)
{
	auto targets = get_selected_objects(edit);
	if (targets.empty()) return; // no operation.

	// get their positions and min/max of the range.
	std::set<OBJECT_HANDLE> target_set{};
	int layer_min = edit->info->layer_max,
		layer_max = 0,
		frame_min = edit->info->frame_max,
		frame_max = 0;
	for (auto const& [obj, pos] : targets) {
		layer_min = std::min(layer_min, pos.layer);
		layer_max = std::max(layer_max, pos.layer);
		frame_min = std::min(frame_min, pos.start);
		frame_max = std::max(frame_max, pos.end);
		target_set.emplace(obj);
	}

	// sort these objects by layer, and then by frame.
	std::sort(targets.begin(), targets.end(), [](auto const& p1, auto const& p2) -> bool {
		auto const& pos1 = p1.second;
		auto const& pos2 = p2.second;
		return pos1.layer < pos2.layer ||
			(pos1.layer == pos2.layer && pos1.start < pos2.start);
	});

	// then move.
	uint32_t moved_count = 0, left_behind = 0;
	int const supposed_current = edit->info->frame + (edit->info->frame == edit->info->frame_max ? 1 : 0);
	switch (dir) {
	case Direction::Left:
	{
		int offset = frame_min;

		// find the maximum offset that each object does not collide with others,
		// or the point that fits to the current frame.
		for (auto const& [_, pos] : targets) {
			// compare with the current frame.
			if (pos.start > supposed_current)
				offset = std::min(offset, pos.start - supposed_current);
			else if (pos.end + 1 > supposed_current)
				offset = std::min(offset, pos.end + 1 - supposed_current);

			// compare with the adjacent object.
			auto const [o, _0, e] = find_prev_obj(edit, pos.layer, pos.start - 1);
			if (o == nullptr) continue;
			if (target_set.contains(o)) continue; // ignore target objects.
			offset = std::min(offset, pos.start - e);
		}

		if (offset == 0 && frame_min > 0) {
			// if no space is found, "jump over" the objects to left
			// and find the nearest possible space.
			for (int ofs = 2, prev = ofs; ofs <= frame_min; prev = ofs) {
				for (auto const& [_, pos] : targets) {
					for (int f = pos.start - ofs; f <= pos.end - ofs; ) {
						auto const o = edit->find_object(pos.layer, f);
						if (o == nullptr) break;
						auto const [_, st, ed] = edit->get_object_layer_frame(o);
						f = ed + 1;
						if (target_set.contains(o)) continue; // ignore target objects.
						if (std::max(pos.start - ofs, st) <= std::min(pos.end - ofs, ed)) {
							// objects will overlap. find the next candidate.
							ofs = pos.end + 1 - st;
							break;
						}
					}
				}
				if (prev == ofs) {
					offset = ofs;
					break;
				}
			}
		}

		// move left if suitable space is found.
		if (offset > 0) {
			for (auto const& [obj, pos] : targets) {
				if (edit->move_object(obj, pos.layer, pos.start - offset))
					moved_count++;
			}
			left_behind = static_cast<uint32_t>(targets.size()) - moved_count;
		}
		break;
	}
	case Direction::Right:
	{
		std::reverse(targets.begin(), targets.end());
		int offset = edit->info->frame_max - frame_min + 1;

		// find the maximum offset that each object does not collide with others,
		// or the point that fits to the current frame.
		for (auto const& [_, pos] : targets) {
			// compare with the current frame.
			if (pos.end + 1 < supposed_current)
				offset = std::min(offset, supposed_current - pos.end - 1);
			else if (pos.start < supposed_current)
				offset = std::min(offset, supposed_current - pos.start);

			// compare with the adjacent object.
			auto const o = edit->find_object(pos.layer, pos.end + 1);
			if (o == nullptr) continue;
			if (target_set.contains(o)) continue; // ignore target objects.
			auto const s = edit->get_object_layer_frame(o).start;
			offset = std::min(offset, s - pos.end - 1);
		}

		if (offset == 0) {
			// if no space is found, "jump over" the objects to right
			// and find the nearest possible space.
			for (int ofs = 2, prev = ofs; ; prev = ofs) {
				for (auto const& [_, pos] : targets) {
					for (int f = pos.start + ofs; f <= pos.end + ofs; ) {
						auto const o = edit->find_object(pos.layer, f);
						if (o == nullptr) break;
						auto const [_, st, ed] = edit->get_object_layer_frame(o);
						f = ed + 1;
						if (target_set.contains(o)) continue; // ignore target objects.
						if (std::max(pos.start + ofs, st) <= std::min(pos.end + ofs, ed)) {
							// objects will overlap. find the next candidate.
							ofs = ed + 1 - pos.start;
							// keep searching.
						}
					}
				}
				if (prev == ofs) {
					offset = ofs;
					break;
				}
			}
		}
		else if (offset + frame_min > edit->info->frame_max)
			// if no objects are on the way,
			// move to the right-most of the timeline.
			offset = edit->info->frame_max - frame_max;

		// move right if suitable space is found.
		if (offset > 0) {
			for (auto const& [obj, pos] : targets) {
				if (edit->move_object(obj, pos.layer, pos.start + offset))
					moved_count++;
			}
			left_behind = static_cast<uint32_t>(targets.size()) - moved_count;
		}
		break;
	}
	case Direction::Up:
	case Direction::Down:
	{
		int const d = dir == Direction::Up ? -1 : +1;
		if (d > 0) std::reverse(targets.begin(), targets.end());

		// step by 1 layer and check for collisions.
		int diff = d;
		for (; diff + layer_min >= 0; diff += d) {
			for (auto const& [_, pos] : targets) {
				for (int f = pos.start; f <= pos.end;) {
					auto const o = edit->find_object(pos.layer + diff, f);
					if (o == nullptr) break;
					auto const [_, st, ed] = edit->get_object_layer_frame(o);
					f = ed + 1;
					if (target_set.contains(o)) continue; // ignore target objects.
					if (std::max(pos.start, st) <= std::min(pos.end, ed))
						goto found_collision_v;
				}
			}
			break;
		found_collision_v:;
		}

		// move up or down if no collision found.
		if (diff + layer_min >= 0) {
			for (auto const& [obj, pos] : targets) {
				if (edit->move_object(obj, pos.layer + diff, pos.start))
					moved_count++;
			}
			left_behind = static_cast<uint32_t>(targets.size()) - moved_count;
		}
		break;
	}
	}

	// change the selected layer or adjust the scroll if focused object moved.
	if (settings.navigation.layer_follows_focus || settings.navigation.scroll_follows_focus) {
		auto const focused = edit->get_focus_object();
		if (std::find_if(targets.begin(), targets.end(), [focused](auto pair) { return pair.first == focused; })
			!= targets.end()) {
			auto const pos = edit->get_object_layer_frame(focused);
			if (settings.navigation.layer_follows_focus) {
				if (pos.layer != edit->info->layer)
					edit->set_cursor_layer_frame(pos.layer, edit->info->frame);
			}
			if (settings.navigation.scroll_follows_focus) {
				auto const [layer, frame, do_move] = calc_scroll_pos(*edit->info, pos);
				if (do_move) {
					// scroll in a different edit_section, otherwise infinite loop.
					plugin_window.post_callback([](auto layer_frame) {
						edit_handle->call_edit_section_param(&layer_frame, [](void* param, EDIT_SECTION* edit) {
							uint64_t const& layer_frame = *static_cast<uint64_t*>(param);
							int32_t const layer = static_cast<int>(layer_frame & 0xffffffff),
							frame = static_cast<int>((layer_frame >> 32) & 0xffffffff);
							edit->set_display_layer_frame(layer, frame);
						});
					}, static_cast<uint32_t>(layer) | (static_cast<uint64_t>(frame) << 32));
				}
			}
		}
	}

	// output an information message.
	if (moved_count + left_behind > 0) {
		constexpr std::wstring_view
			pat1 = L"Moved %d object(s).", pat2 = L" (%d left behind.)";
		constexpr size_t len_num = std::wstring_view{ L"-2147483648" }.size();
		wchar_t buf[std::bit_ceil(pat1.size() + pat2.size() + 2 * (len_num - 2) + 1)];
		auto const len = ::swprintf_s(buf, pat1.data(), moved_count);
		if (left_behind > 0) {
			::swprintf_s(buf + len, std::size(buf) - len, pat2.data(), left_behind);
			logging::warn(buf);
		}
		else logging::info(buf);
	}
	else logging::info(L"Found no space to move the object(s).");
}

////////////////////////////////
// duplicating objects.
////////////////////////////////
static void duplicate_object_to_right(EDIT_SECTION* edit)
{
	auto targets = get_selected_objects(edit);
	if (targets.empty()) return; // no operation.
	auto focused = edit->get_focus_object();

	// get their positions.
	int cand_offset = 0;
	bool contains_focused = false;
	for (auto const& [obj, pos] : targets) {
		cand_offset = std::max(cand_offset, pos.end + 1 - pos.start);

		if (obj == focused) contains_focused = true;
	}
	if (!contains_focused) {
		// assume the top-left object takes the focus.
		focused = std::min_element(targets.begin(), targets.end(), [](auto const& l, auto const& r) {
			return l.second.layer < r.second.layer ||
				(l.second.layer == r.second.layer && l.second.start < r.second.start);
		})->first;
	}

	// check collisions.
	while (true) {
		for (auto const& [_, pos] : targets) {
			auto const other = edit->find_object(pos.layer, pos.start + cand_offset);
			if (other == nullptr) continue;
			auto const [_0, st, ed] = edit->get_object_layer_frame(other);
			if (st <= pos.end + cand_offset) {
				cand_offset = ed + 1 - pos.start;
				goto fail;
			}
		}
		break;
	fail:
	}

	// duplicate objects with the found offset.
	for (auto const& [obj, pos] : targets) {
		std::string const alias = edit->get_object_alias(obj);
		auto const new_obj = edit->create_object_from_alias(alias.c_str(),
			pos.layer, pos.start + cand_offset, pos.end - pos.start + 1);

		// move the focus if the original is focused.
		if (obj == focused && new_obj != nullptr)
			edit->set_focus_object(new_obj);
	}
}

////////////////////////////////
// time stretching operations.
////////////////////////////////
static int calc_stretched_frame(int frame, double length, EDIT_INFO const* info)
{
	switch (settings.stretch.unit) {
	case Settings::time_unit::second: default:
		return frame + std::lround(length * info->rate / info->scale);
	case Settings::time_unit::frame:
		return frame + std::lround(length);
	}
}

static void stretch_selected_objects(EDIT_SECTION* edit, bool forward, int absolute_frame = -1)
{
	auto targets = get_selected_objects(edit);
	if (targets.empty()) return; // no operation.

	// then move the starting and ending positions.
	uint32_t stretched_count = 0;
	for (auto const& [obj, pos] : targets) {
		int const cnt_sections = edit->get_object_section_num(obj);

		// stretch the edge.
		if (forward) {
			int new_end = std::max(
				absolute_frame >= 0 ? absolute_frame :
				calc_stretched_frame(pos.end + 1, settings.stretch.length, edit->info),
				cnt_sections <= 1 ? pos.start + 1 :
				edit->get_object_section_frame(obj, cnt_sections - 1) + 2);

			// hit-test with other objects.
			auto const [o, s, e] = find_next_obj(edit, pos.layer, pos.end + 2);
			if (o != nullptr && s < new_end) new_end = s;

			// stretch the end.
			if (new_end - 1 != pos.end &&
				edit->move_object_section(obj, cnt_sections, new_end - 1)) stretched_count++;
		}
		else {
			int new_start = std::max(std::min(
				absolute_frame >= 0 ? absolute_frame :
				calc_stretched_frame(pos.start, -settings.stretch.length, edit->info),
				cnt_sections <= 1 ? pos.end :
				edit->get_object_section_frame(obj, 1) - 1), 0);

			// hit-test with other objects.
			auto const [o, s, e] = find_prev_obj(edit, pos.layer, pos.start - 1);
			if (o != nullptr && e > new_start) new_start = e;

			// stretch the start.
			if (new_start != pos.start &&
				edit->move_object_section(obj, 0, new_start)) stretched_count++;
		}
	}

	// output an information message.
	if (stretched_count > 0) {
		constexpr std::wstring_view
			pat = L"Stretched %d object(s).";
		constexpr size_t len_num = std::wstring_view{ L"-2147483648" }.size();
		wchar_t buf[std::bit_ceil(pat.size() + (len_num - 2) + 1)];
		auto const len = ::swprintf_s(buf, pat.data(), stretched_count);
		logging::info(buf);
	}
	else logging::info(L"Found no space to stretch the object(s).");
}


////////////////////////////////
// cursor undo operations.
////////////////////////////////
namespace cursor_undo
{
	static void on_load_project()
	{
		// clear the queue.
		cursor_undo_queues.clear();
		logging::verbose(L"Cursor undo buffer cleared.");
	}

	static void on_scene_changed()
	{
		// prepare the undo history for this scene, if not created yet.
		auto const info = get_edit_info();
		cursor_undo_queues.set_key(info.scene_id, info.frame);
		cursor_undo_queues.reset_cooltime();
	}

	static void on_frame_changed()
	{
		// suppress polling for a certain amount of time.
		if (cursor_undo_queues.check_cooltime()) return;

		// update the history.
		if (auto* queue = cursor_undo_queues.current(); queue != nullptr)
			queue->check_forward(get_edit_info().frame);
	}

	static void on_update_object()
	{
		if (auto* queue = cursor_undo_queues.current(); queue != nullptr) {
			queue->check_forward(get_edit_info().frame);
			cursor_undo_queues.reset_cooltime();
		}
	}

	static void undo(EDIT_SECTION* edit)
	{
		if (auto* queue = cursor_undo_queues.current(); queue != nullptr) {
			if (queue->size() <= 1) return;
			queue->check_forward(get_edit_info().frame); // push the current as a redo target.
			move_frame_wrap(edit, edit->info->layer, queue->backward());
			cursor_undo_queues.reset_cooltime();
		}
	}

	static void redo(EDIT_SECTION* edit)
	{
		if (auto* queue = cursor_undo_queues.current(); queue != nullptr) {
			queue->check_forward(edit->info->frame);
			if (int next_frame; queue->repush(next_frame)) {
				move_frame_wrap(edit, edit->info->layer, next_frame);
				cursor_undo_queues.reset_cooltime();
			}
		}
	}
}

////////////////////////////////
// layer operations.
////////////////////////////////
static void toggle_layer_enable(EDIT_SECTION* edit)
{
	auto targets =std::map<int, bool>{ std::from_range,
		get_selected_objects(edit)
		| std::views::transform([](auto const& p) { return std::make_pair(p.second.layer, false); }) };
	if (targets.empty()) return; // no operation.
	bool result_state = true;
	for (auto& [layer, state] : targets) {
		state = edit->get_layer_enable(layer);
		result_state &= !state;
	}
	for (auto& [layer, _] : targets)
		edit->set_layer_enable(layer, result_state);
}

static void follow_focus()
{
	if (!settings.navigation.layer_follows_focus && !settings.navigation.scroll_follows_focus) return;

	// as changing the selected layer causes an extra rendering, suppress it if possible.
	// retrieve the current state.
	auto const curr_info = get_edit_info();
	OBJECT_LAYER_FRAME target = {
		.layer = curr_info.layer,
		.start = curr_info.display_frame_start,
		.end = curr_info.display_frame_start + curr_info.display_frame_num - 1,
	};
	edit_handle->call_read_section_param(&target, [](void* p_ret, EDIT_SECTION* edit) static
	{
		// retrieve the layer of the focused object.
		auto const obj = edit->get_focus_object();
		if (obj == nullptr) return;
		auto& ret = *static_cast<OBJECT_LAYER_FRAME*>(p_ret);
		ret = edit->get_object_layer_frame(obj);
	});

	// check if edit_section is required.
	int select_layer = curr_info.layer;
	std::tuple<int, int, bool> scroll_pos{ curr_info.display_layer_start, curr_info.display_frame_start, false };
	if (settings.navigation.layer_follows_focus) {
		// selected layer.
		if (curr_info.layer != target.layer) select_layer = target.layer;
	}
	if (settings.navigation.scroll_follows_focus)
		scroll_pos = calc_scroll_pos(curr_info, target);
	if (select_layer == curr_info.layer && !std::get<2>(scroll_pos)) return;

	// cannot skip the edit_section.
	// as call_edit_section() cannot be called within this callback, post a window message callback to call it.
	struct data {
		int select_layer;
		decltype(scroll_pos) scroll_pos;
	};
	auto data_ptr = std::make_unique<data>(select_layer, scroll_pos);
	plugin_window.post_callback([](auto pointer) static
	{
		std::unique_ptr<data> ptr{ reinterpret_cast<data*>(pointer) };
		edit_handle->call_edit_section_param(ptr.get(), [](void* pointer, EDIT_SECTION* edit) static
		{
			auto const& ptr = reinterpret_cast<data*>(pointer);
			if (ptr->select_layer != edit->info->layer)
				edit->set_cursor_layer_frame(ptr->select_layer, edit->info->frame);
			if (std::get<2>(ptr->scroll_pos))
				edit->set_display_layer_frame(std::get<0>(ptr->scroll_pos), std::get<1>(ptr->scroll_pos));
		});
	}, reinterpret_cast<uintptr_t>(data_ptr.release()));
}


////////////////////////////////
// other plugin callbacks.
////////////////////////////////
static void on_load_project(PROJECT_FILE* project)
{
	cursor_undo::on_load_project();
}

static void on_scene_changed(void* param)
{
	cursor_undo::on_scene_changed();
}

static void on_frame_changed(void* param)
{
	cursor_undo::on_frame_changed();
}

static void on_update_object(void* param)
{
	cursor_undo::on_update_object();
}

static void on_change_focus_object(void* param)
{
	follow_focus();
}


////////////////////////////////
// define menu items.
////////////////////////////////
constexpr struct {
	wchar_t const* name;
	void (*callback)(EDIT_SECTION* edit);
} edit_menu_items[] = {
	{ L"左の中間点(レイヤー)", [](EDIT_SECTION* edit)
	{
		move_layer_core(edit, false, true);
	}
	},
	{ L"右の中間点(レイヤー)", [](EDIT_SECTION* edit)
	{
		move_layer_core(edit, true, true);
	}
	},
	{ L"左の境界(レイヤー)", [](EDIT_SECTION* edit)
	{
		move_layer_core(edit, false, false);
	}
	},
	{ L"右の境界(レイヤー)", [](EDIT_SECTION* edit)
	{
		move_layer_core(edit, true, false);
	}
	},
	{ L"左の中間点(シーン)", [](EDIT_SECTION* edit)
	{
		move_scene_core(edit, false, true);
	}
	},
	{ L"右の中間点(シーン)", [](EDIT_SECTION* edit)
	{
		move_scene_core(edit, true, true);
	}
	},
	{ L"左の境界(シーン)", [](EDIT_SECTION* edit)
	{
		move_scene_core(edit, false, false);
	}
	},
	{ L"右の境界(シーン)", [](EDIT_SECTION* edit)
	{
		move_scene_core(edit, true, false);
	}
	},
	{ L"左のマーク", [](EDIT_SECTION* edit)
	{
		move_to_mark(edit, false);
	}
	},
	{ L"右のマーク", [](EDIT_SECTION* edit)
	{
		move_to_mark(edit, true);
	}
	},
	{ L"マークへ移動 (1)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 0); } },
	{ L"マークへ移動 (2)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 1); } },
	{ L"マークへ移動 (3)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 2); } },
	{ L"マークへ移動 (4)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 3); } },
	{ L"マークへ移動 (5)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 4); } },
	{ L"マークへ移動 (6)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 5); } },
	{ L"マークへ移動 (7)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 6); } },
	{ L"マークへ移動 (8)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 7); } },
	{ L"マークへ移動 (9)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 8); } },
	{ L"マークへ移動 (10)", [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 9); } },
	{ L"左へ1ページ移動", [](EDIT_SECTION* edit)
	{
		move_per_page(edit, -1.0);
	}
	},
	{ L"右へ1ページ移動", [](EDIT_SECTION* edit)
	{
		move_per_page(edit, +1.0);
	}
	},
	{ L"左へ一定量移動", [](EDIT_SECTION* edit)
	{
		move_per_page(edit, -settings.search.page_rate);
	}
	},
	{ L"右へ一定量移動", [](EDIT_SECTION* edit)
	{
		move_per_page(edit, +settings.search.page_rate);
	}
	},
	{ L"選択オブジェクトへ移動", [](EDIT_SECTION* edit)
	{
		move_to_focused(edit, true, true);
	}
	},
	{ L"選択オブジェクトへ移動(フレームのみ)", [](EDIT_SECTION* edit)
	{
		move_to_focused(edit, false, true);
	}
	},
	{ L"選択オブジェクトへ移動(レイヤーのみ)", [](EDIT_SECTION* edit)
	{
		move_to_focused(edit, true, false);
	}
	},
	{ L"タイムラインの中央へ移動", &move_to_timeline_center },

	{ L"左のマークへスクロール", [](EDIT_SECTION* edit)
	{
		scroll_to_mark(edit, false);
	}
	},
	{ L"右のマークへスクロール", [](EDIT_SECTION* edit)
	{
		scroll_to_mark(edit, true);
	}
	},
	{ L"マークへスクロール (1)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 0); } },
	{ L"マークへスクロール (2)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 1); } },
	{ L"マークへスクロール (3)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 2); } },
	{ L"マークへスクロール (4)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 3); } },
	{ L"マークへスクロール (5)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 4); } },
	{ L"マークへスクロール (6)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 5); } },
	{ L"マークへスクロール (7)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 6); } },
	{ L"マークへスクロール (8)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 7); } },
	{ L"マークへスクロール (9)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 8); } },
	{ L"マークへスクロール (10)", [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 9); } },
	{ L"左へ1ページスクロール", [](EDIT_SECTION* edit)
	{
		scroll_horiz_per_page(edit, -1.0);
	}
	},
	{ L"右へ1ページスクロール", [](EDIT_SECTION* edit)
	{
		scroll_horiz_per_page(edit, +1.0);
	}
	},
	{ L"左へ一定量スクロール", [](EDIT_SECTION* edit)
	{
		scroll_horiz_per_page(edit, -settings.search.page_rate);
	}
	},
	{ L"右へ一定量スクロール", [](EDIT_SECTION* edit)
	{
		scroll_horiz_per_page(edit, +settings.search.page_rate);
	}
	},
	{ L"先頭へスクロール", [](EDIT_SECTION* edit)
	{
		scroll_horiz_to_start_end(edit, true);
	}
	},
	{ L"最後へスクロール", [](EDIT_SECTION* edit)
	{
		scroll_horiz_to_start_end(edit, false);
	}
	},
	{ L"カーソル位置へスクロール", &scroll_horiz_to_cursor },
	{ L"選択オブジェクトへスクロール", &scroll_to_focused },

	{ L"上へスクロール", [](EDIT_SECTION* edit)
	{
		edit->set_display_layer_frame(
			edit->info->display_layer_start - 1,
			edit->info->display_frame_start);
	}
	},
	{ L"下へスクロール", [](EDIT_SECTION* edit)
	{
		edit->set_display_layer_frame(
			edit->info->display_layer_start + 1,
			edit->info->display_frame_start);
	}
	},
	{ L"上へ1ページスクロール", [](EDIT_SECTION* edit)
	{
		edit->set_display_layer_frame(
			edit->info->display_layer_start - edit->info->display_layer_num,
			edit->info->display_frame_start);
	}
	},
	{ L"下へ1ページスクロール", [](EDIT_SECTION* edit)
	{
		edit->set_display_layer_frame(
			edit->info->display_layer_start + edit->info->display_layer_num,
			edit->info->display_frame_start);
	}
	},
	{ L"最上端へスクロール", [](EDIT_SECTION* edit)
	{
		scroll_vert_to_top_bottom(edit, true);
	}
	},
	{ L"最下端へスクロール", [](EDIT_SECTION* edit)
	{
		scroll_vert_to_top_bottom(edit, false);
	}
	},
	{ L"選択レイヤーへスクロール", &scroll_vert_to_selected },

	{ L"左のオブジェクトを選択", [](EDIT_SECTION* edit)
	{
		focus_left_right_object(edit, false);
	}
	},
	{ L"右のオブジェクトを選択", [](EDIT_SECTION* edit)
	{
		focus_left_right_object(edit, true);
	}
	},
	{ L"上のオブジェクトを選択", [](EDIT_SECTION* edit)
	{
		focus_above_below_layer_object(edit, false);
	}
	},
	{ L"下のオブジェクトを選択", [](EDIT_SECTION* edit)
	{
		focus_above_below_layer_object(edit, true);
	}
	},
	{ L"オブジェクトの選択を解除", [](EDIT_SECTION* edit)
	{
		edit->set_focus_object(nullptr);
	}
	},

	{ L"上のレイヤーを選択", [](EDIT_SECTION* edit)
	{
		edit->set_cursor_layer_frame(edit->info->layer - 1, edit->info->frame);
	}
	},
	{ L"下のレイヤーを選択", [](EDIT_SECTION* edit)
	{
		edit->set_cursor_layer_frame(edit->info->layer + 1, edit->info->frame);
	}
	},

	{ L"左の小節線へ移動(BPM)", [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, 1, 1, true, false);
	}
	},
	{ L"右の小節線へ移動(BPM)", [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, 1, 1, true, true);
	}
	},
	{ L"左の拍数線へ移動(BPM)", [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, 1, 1, false, false);
	}
	},
	{ L"右の拍数線へ移動(BPM)", [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, 1, 1, false, true);
	}
	},
	{ L"左に1/N拍移動(BPM)", [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, settings.search.bpm_grid_div, 1, false, false);
	}
	},
	{ L"右に1/N拍移動(BPM)", [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, settings.search.bpm_grid_div, 1, false, true);
	}
	},
	{ L"左にグリッド基準線を移動(BPM)", [](EDIT_SECTION* edit)
	{
		shift_bpm_grid_offset(edit, -1);
	}
	},
	{ L"右にグリッド基準線を移動(BPM)", [](EDIT_SECTION* edit)
	{
		shift_bpm_grid_offset(edit, +1);
	}
	},
	{ L"グリッド基準線を現在フレームに(BPM)", [](EDIT_SECTION* edit)
	{
		Timeline_calc const tl_calc{
			edit->info->rate,
			edit->info->scale
		};

		int const curr_frame = edit->info->frame;
		double const curr_time = tl_calc.frame_to_second(curr_frame);
		auto bpm_list = get_bpm_info(edit);
		auto const it_bpm = find_bpm_grid_at(bpm_list, curr_frame, tl_calc.rate, tl_calc.scale);

		it_bpm->offset = static_cast<float>(curr_time - it_bpm->start);
		edit->set_grid_bpm_list(bpm_list.data(), static_cast<int>(bpm_list.size()), sizeof(BPM_INFO));
	}
	},
	{ L"最寄りの小節線を現在フレームに(BPM)", &shift_bpm_grid_nearest_measure_to_cursor },

	// object moving menu items.
	{ L"左に選択オブジェクトを詰める", [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Left);
	}
	},
	{ L"右に選択オブジェクトを詰める", [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Right);
	}
	},
	{ L"上に選択オブジェクトを移動", [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Up);
	}
	},
	{ L"下に選択オブジェクトを移動", [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Down);
	}
	},

	// object stretching menu items.
	{ L"選択オブジェクトの始点を伸ばす", [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, false);
	}
	},
	{ L"選択オブジェクトの終点を伸ばす", [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, true);
	}
	},
	{ L"選択オブジェクトの始点を現在フレームに伸ばす", [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, false, edit->info->frame);
	}
	},
	{ L"選択オブジェクトの終点を現在フレームに伸ばす", [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, true, edit->info->frame);
	}
	},

	// object duplication menu items.
	{ L"オブジェクトを右へ複製", &duplicate_object_to_right },

	// layer operations menu items.
	{ L"選択オブジェクトのレイヤーを表示/非表示", &toggle_layer_enable },

	// anonymous mark shortcut.
	{ L"無名マークを追加/削除", &toggle_unnamed_mark },

	// cursor undo menu items.
	{ L"カーソル位置を元に戻す", &cursor_undo::undo },
	{ L"カーソル位置をやり直す", &cursor_undo::redo },
},
obj_menu_items[] = {
	// object moving menu items.
	{ L"左に選択オブジェクトを詰める", [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Left);
	}
	},
	{ L"右に選択オブジェクトを詰める", [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Right);
	}
	},

	// object stretching menu items.
	{ L"選択オブジェクトの始点を伸ばす", [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, false);
	}
	},
	{ L"選択オブジェクトの終点を伸ばす", [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, true);
	}
	},
	{ L"選択オブジェクトの始点を現在フレームに伸ばす", [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, false, edit->info->frame);
	}
	},
	{ L"選択オブジェクトの終点を現在フレームに伸ばす", [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, true, edit->info->frame);
	}
	},

	// object duplication menu items.
	{ L"オブジェクトを右へ複製", &duplicate_object_to_right },

	// layer operations menu items.
	{ L"選択オブジェクトのレイヤーを表示/非表示", &toggle_layer_enable },
};
#undef NAME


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
		plugin_window.destroy();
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
	cursor_undo_queues = { static_cast<size_t>(settings.cursor_undo.queue_size) };

	// 編集ハンドルを作成
	edit_handle = host->create_edit_handle();

	// create and register plugin window.
	plugin_window.create_register_window(host, PLUGIN_NAME);

	// register menu items.
	std::wstring const plugin_name = translate(PLUGIN_NAME, L"Menu");
	for (auto const& item : edit_menu_items)
		host->register_edit_menu(wstr_pool(plugin_name + L"\\" + translate(item.name)), item.callback);
	for (auto const& item : obj_menu_items)
		host->register_object_menu(wstr_pool(translate(item.name)), item.callback);

	// register event callbacks.
	host->register_project_load_handler(&on_load_project);
	host->register_event_listener(EVENT_TYPE::CHANGE_EDIT_SCENE, nullptr, &on_scene_changed);
	host->register_event_listener(EVENT_TYPE::CHANGE_EDIT_FRAME, nullptr, &on_frame_changed);
	host->register_event_listener(EVENT_TYPE::UPDATE_OBJECT, nullptr, &on_update_object);
	host->register_event_listener(EVENT_TYPE::CHANGE_FOCUS_OBJECT, nullptr, &on_change_focus_object);
}
