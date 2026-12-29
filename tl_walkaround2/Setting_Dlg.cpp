/*
The MIT License (MIT)

Copyright (c) 2026 sigma-axis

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
#include <memory>
#include <vector>
#include <array>
#include <set>
#include <map>
#include <tuple>
#include <string>
#include <ranges>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <CommCtrl.h>
#pragma comment(lib, "comctl32")

#include <config2.h>

#include "Settings.hpp"
#include "Setting_Dlg.hpp"
#include "tl_walkaround2.hpp"

#define ANON_NS_B namespace {
#define ANON_NS_E }


////////////////////////////////
// helper functions.
////////////////////////////////
ANON_NS_B

using tl_walkaround2::Settings;

std::wstring translate(wchar_t const* text)
{
	return config_handle->get_language_text(config_handle, L"Plugin." PLUGIN_NAME, text);
}

template<size_t N>
bool check_window_class(HWND hwnd, wchar_t const(&class_name)[N])
{
	wchar_t buf[N + 1];
	return N - 1 == ::GetClassNameW(hwnd, buf, std::size(buf))
		&& std::wcsncmp(buf, class_name, N - 1) == 0;
}

constexpr int scale_by_dpi(int value, int dpi)
{
	return (value * dpi + 48) / 96;
}

static void remove_messages(HWND hwnd, UINT msg_from, UINT msg_until)
{
	// eliminate messages from the queue.
	for (MSG msg; ::PeekMessageW(&msg, hwnd, msg_from, msg_until, PM_REMOVE) != FALSE; );
}
static void remove_messages(HWND hwnd, UINT message) { remove_messages(hwnd, message, message); }


////////////////////////////////
// core functionalities.
////////////////////////////////
struct ctrl_id {
	enum id : uint32_t {
		page_rate_label = 1001,
		page_rate_edit,
		page_rate_slider,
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
		scroll_focus_label,
		scroll_h_focus_check,
		scroll_v_focus_check,
	};
};

struct Context {
	tl_walkaround2::PluginWindow* src;

	Context(tl_walkaround2::PluginWindow* src) : src{ src } {}
	LRESULT wnd_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);

	bool is_initialized = false; // whether the controls are initialized.
	void create_controls();
	void destroy_controls();
	void update_layout(int width, int height, int dpi);

	// handles for controls and other state variables.
	struct {
		HWND label = nullptr, edit = nullptr, slider = nullptr;
	} page_rate;
	struct {
		HWND label = nullptr, edit = nullptr, spin = nullptr;
	} bpm_div;
	struct {
		HWND label = nullptr, combo = nullptr;
	} ignore_layers;
	HWND suppress_shift = nullptr;
	HWND focus_follows = nullptr;
	struct {
		HWND label = nullptr, edit = nullptr, combo = nullptr;
	} stretch;
	HWND layer_focus = nullptr;
	struct {
		HWND label = nullptr;
		HWND horizontal = nullptr;
		HWND vertical = nullptr;
	} scroll_focus;
	HFONT gui_font = nullptr;
	int label_width = 0;
	int content_height = 0;
	int scroll_y = 0;
	int margin_h = 0;
	int margin_v = 0;

	bool initialized() const { return gui_font != nullptr; }
	void set_font(HWND hwnd) const
	{
		::SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(gui_font), TRUE);
	}
	void sync_page_rate(bool from_slider);
	void sync_bpm_div() const;
	void sync_ignore_layers() const;
	void sync_checks() const;
	void sync_stretch(bool from_combo, bool reset);
	static LRESULT CALLBACK subclass_proc(HWND hwnd, UINT message, WPARAM wparam,
		LPARAM lparam, UINT_PTR id, DWORD_PTR data);
	std::vector<HWND> focusable_controls() const;

	constexpr static wchar_t const* cxt_name = L"cxt";
	void set_cxt() { ::SetPropW(src->hwnd(), cxt_name, reinterpret_cast<HANDLE>(this)); }
	static Context* from_hwnd(HWND hwnd) { return reinterpret_cast<Context*>(::GetPropW(hwnd, cxt_name)); }
};

// private messages.
struct prv_mes {
	enum id : uint32_t {
		request_callback = WM_USER + 64,
		language_changed,
	};
};

void Context::create_controls()
{
	if (is_initialized) return;

	// Create the controls only once. Their positions are assigned by update_layout().
	HWND const root = src->hwnd();
	HINSTANCE const hinst = reinterpret_cast<HINSTANCE>(
		::GetWindowLongPtrW(root, GWLP_HINSTANCE));
	auto id = [](ctrl_id::id value) {
		return reinterpret_cast<HMENU>(static_cast<uintptr_t>(value));
	};
	NONCLIENTMETRICSW ncm{ .cbSize = sizeof(ncm) };
	::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, 0, &ncm, 0);
	gui_font = ::CreateFontIndirectW(&ncm.lfMessageFont);
	if (gui_font == nullptr) return;

	// Page-rate controls.
	page_rate.label = ::CreateWindowExW(
		0, WC_STATICW, translate(L"移動量(%):").c_str(),
		WS_CHILD | WS_VISIBLE | SS_SIMPLE,
		0, 0, 0, 0, root, id(ctrl_id::page_rate_label), hinst, nullptr);
	page_rate.edit = ::CreateWindowExW(
		0, WC_EDITW, L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_RIGHT,
		0, 0, 0, 0, root, id(ctrl_id::page_rate_edit), hinst, nullptr);
	page_rate.slider = ::CreateWindowExW(
		0, TRACKBAR_CLASSW, nullptr,
		WS_CHILD | WS_VISIBLE | TBS_AUTOTICKS | TBS_HORZ | TBS_BOTTOM,
		0, 0, 0, 0, root, id(ctrl_id::page_rate_slider), hinst, nullptr);

	// BPM-grid division controls.
	bpm_div.label = ::CreateWindowExW(
		0, WC_STATICW, translate(L"BPM移動分母:").c_str(),
		WS_CHILD | WS_VISIBLE | SS_SIMPLE,
		0, 0, 0, 0, root, id(ctrl_id::bpm_div_label), hinst, nullptr);
	bpm_div.edit = ::CreateWindowExW(
		0, WC_EDITW, L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_RIGHT | ES_NUMBER,
		0, 0, 0, 0, root, id(ctrl_id::bpm_div_edit), hinst, nullptr);
	bpm_div.spin = ::CreateWindowExW(
		0, UPDOWN_CLASSW, nullptr,
		WS_VISIBLE | WS_CHILD | UDS_ALIGNRIGHT | UDS_AUTOBUDDY |
		UDS_SETBUDDYINT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
		0, 0, 0, 0, root, id(ctrl_id::bpm_div_spin), hinst, nullptr);

	// Ignore-layer control.
	ignore_layers.label = ::CreateWindowExW(
		0, WC_STATICW, translate(L"レイヤー無視:").c_str(),
		WS_CHILD | WS_VISIBLE | SS_SIMPLE,
		0, 0, 0, 0, root, id(ctrl_id::ignore_layers_label), hinst, nullptr);
	ignore_layers.combo = ::CreateWindowExW(
		0, WC_COMBOBOXW, L"",
		WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_HASSTRINGS,
		0, 0, 0, 0, root, id(ctrl_id::ignore_layers_combo), hinst, nullptr);

	// Search behavior checkboxes.
	suppress_shift = ::CreateWindowExW(
		0, WC_BUTTONW, translate(L"範囲選択を抑制").c_str(),
		WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
		0, 0, 0, 0, root, id(ctrl_id::suppress_shift_check), hinst, nullptr);
	focus_follows = ::CreateWindowExW(
		0, WC_BUTTONW, translate(L"選択オブジェクトの追従").c_str(),
		WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
		0, 0, 0, 0, root, id(ctrl_id::focus_follows_check), hinst, nullptr);

	// Time-stretch controls.
	stretch.label = ::CreateWindowExW(
		0, WC_STATICW, translate(L"長さの調整:").c_str(),
		WS_CHILD | WS_VISIBLE | SS_SIMPLE,
		0, 0, 0, 0, root, id(ctrl_id::stretch_label), hinst, nullptr);
	stretch.edit = ::CreateWindowExW(
		0, WC_EDITW, L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_RIGHT,
		0, 0, 0, 0, root, id(ctrl_id::stretch_length_edit), hinst, nullptr);
	stretch.combo = ::CreateWindowExW(
		0, WC_COMBOBOXW, L"",
		WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_HASSTRINGS,
		0, 0, 0, 0, root, id(ctrl_id::stretch_unit_combo), hinst, nullptr);

	// Navigation checkboxes.
	layer_focus = ::CreateWindowExW(
		0, WC_BUTTONW, translate(L"オブジェクト選択時にレイヤーも選択").c_str(),
		WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
		0, 0, 0, 0, root, id(ctrl_id::layer_focus_check), hinst, nullptr);
	scroll_focus.label = ::CreateWindowExW(
		0, WC_STATICW, translate(L"オブジェクト選択時にスクロール追従:").c_str(),
		WS_CHILD | WS_VISIBLE | SS_SIMPLE,
		0, 0, 0, 0, root, id(ctrl_id::scroll_focus_label), hinst, nullptr);
	scroll_focus.horizontal = ::CreateWindowExW(
		0, WC_BUTTONW, translate(L"時間方向").c_str(),
		WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
		0, 0, 0, 0, root, id(ctrl_id::scroll_h_focus_check), hinst, nullptr);
	scroll_focus.vertical = ::CreateWindowExW(
		0, WC_BUTTONW, translate(L"レイヤー方向").c_str(),
		WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
		0, 0, 0, 0, root, id(ctrl_id::scroll_v_focus_check), hinst, nullptr);

	for (HWND control : { page_rate.label, page_rate.edit, page_rate.slider,
		bpm_div.label, bpm_div.edit, bpm_div.spin,
		ignore_layers.label, ignore_layers.combo, suppress_shift, focus_follows,
		stretch.label, stretch.edit, stretch.combo, layer_focus,
		scroll_focus.label, scroll_focus.horizontal, scroll_focus.vertical }) {
		if (control == nullptr) {
			::DeleteObject(gui_font);
			gui_font = nullptr;
			return;
		}
		set_font(control);
	}

	// Set slider, spin-control, combo-box, and checkbox properties.
	::SendMessageW(page_rate.slider, TBM_SETRANGE, TRUE,
		MAKELPARAM(static_cast<int>(src->settings()->search.page_rate_min * 1000), 1000));
	::SendMessageW(page_rate.slider, TBM_SETTICFREQ, 100, 0);
	::SendMessageW(bpm_div.spin, UDM_SETRANGE32,
		src->settings()->search.bpm_grid_div_min,
		src->settings()->search.bpm_grid_div_max);
	for (auto value : { L"なし", L"非表示", L"ロック", L"非表示とロック" })
		::SendMessageW(ignore_layers.combo, CB_ADDSTRING, 0,
			reinterpret_cast<LPARAM>(translate(value).c_str()));
	for (auto value : { L"秒", L"フレーム" })
		::SendMessageW(stretch.combo, CB_ADDSTRING, 0,
			reinterpret_cast<LPARAM>(translate(value).c_str()));

	// Subclass keyboard controls so Tab/Shift+Tab and Enter behave consistently.
	std::array<HWND, 11> controls{
		page_rate.edit, page_rate.slider, bpm_div.edit, ignore_layers.combo,
		suppress_shift, focus_follows, stretch.edit, stretch.combo,
		layer_focus, scroll_focus.horizontal, scroll_focus.vertical
	};
	for (size_t i = 0; i < controls.size(); ++i)
		::SetWindowSubclass(controls[i], subclass_proc,
			reinterpret_cast<UINT_PTR>(this), reinterpret_cast<DWORD_PTR>(this));

	// initialize the controls with the current settings.
	::SendMessageW(page_rate.slider, TBM_SETPOS, TRUE,
		std::lround(src->settings()->search.page_rate * 1000));
	::SendMessageW(bpm_div.spin, UDM_SETPOS32, 0, src->settings()->search.bpm_grid_div);
	::SendMessageW(ignore_layers.combo, CB_SETCURSEL,
		static_cast<WPARAM>(src->settings()->search.ignore_layers), 0);
	::SendMessageW(stretch.combo, CB_SETCURSEL,
		static_cast<WPARAM>(src->settings()->stretch.unit), 0);
	::SendMessageW(suppress_shift, BM_SETCHECK,
		src->settings()->search.suppress_shift ? BST_CHECKED : BST_UNCHECKED, 0);
	::SendMessageW(focus_follows, BM_SETCHECK,
		src->settings()->search.focus_follows ? BST_CHECKED : BST_UNCHECKED, 0);
	::SendMessageW(layer_focus, BM_SETCHECK,
		src->settings()->navigation.layer_follows_focus ? BST_CHECKED : BST_UNCHECKED, 0);
	::SendMessageW(scroll_focus.horizontal, BM_SETCHECK,
		src->settings()->navigation.scroll_h_follows_focus
			? BST_CHECKED : BST_UNCHECKED, 0);
	::SendMessageW(scroll_focus.vertical, BM_SETCHECK,
		src->settings()->navigation.scroll_v_follows_focus
			? BST_CHECKED : BST_UNCHECKED, 0);

	// Perform the initial synchronization after all controls exist.
	is_initialized = true;
	sync_page_rate(true);
	sync_stretch(false, true);
}

void Context::destroy_controls()
{
	if (!is_initialized) return;

	// Destroy the controls and release the font.
	for (HWND* control : {
		&page_rate.label, &page_rate.edit, &page_rate.slider,
		&bpm_div.label, &bpm_div.edit, &bpm_div.spin,
		&ignore_layers.label, &ignore_layers.combo,
		&suppress_shift, &focus_follows,
		&stretch.label, &stretch.edit, &stretch.combo, &layer_focus,
		&scroll_focus.label, &scroll_focus.horizontal, &scroll_focus.vertical
		}) {
		if (*control != nullptr) {
			::DestroyWindow(*control);
			*control = nullptr;
		}
	}
	if (gui_font != nullptr) {
		::DeleteObject(gui_font);
		gui_font = nullptr;
	}
	is_initialized = false;
}

void Context::update_layout(int width, int height, int dpi)
{
	if (!is_initialized) return;

	// Layout coordinates are content coordinates;
	// scroll_y is applied when placing each child control.
	margin_h = scale_by_dpi(6, dpi);
	margin_v = scale_by_dpi(6, dpi);
	int const edit_height = ::GetSystemMetricsForDpi(SM_CYMENUSIZE, dpi);
	int const row_height = std::max(scale_by_dpi(26, dpi), edit_height + 2 * ::GetSystemMetricsForDpi(SM_CYBORDER, dpi));
	int const border = (row_height - edit_height) >> 1;
	int const edit_width = scale_by_dpi(56, dpi);
	HDC dc = ::GetDC(src->hwnd());
	HGDIOBJ old = ::SelectObject(dc, gui_font);
	label_width = 0;
	for (HWND label : { page_rate.label, bpm_div.label,
		ignore_layers.label, stretch.label }) {
		wchar_t text[128];
		::GetWindowTextW(label, text, std::size(text));
		SIZE size{};
		::GetTextExtentPoint32W(dc, text,
			static_cast<int>(wcslen(text)), &size);
		label_width = std::max<int>(label_width, size.cx);
	}
	::SelectObject(dc, old);
	::ReleaseDC(src->hwnd(), dc);
	int const content_width = std::max(
		width, 2 * margin_h + label_width + margin_h + edit_width + margin_h);
	int x = margin_h, y = margin_v;
	auto place = [&](HWND control, int w, int h, int left, int top) {
		::SetWindowPos(control, nullptr, left, top - scroll_y, w, h,
			SWP_NOZORDER | SWP_NOACTIVATE);
	};
	place(page_rate.label, label_width, edit_height, x, y + border);
	place(page_rate.edit, edit_width, edit_height,
		x + label_width + margin_h, y);
	place(page_rate.slider,
		std::max(0, content_width - x - label_width - edit_width - 2 * margin_h),
		scale_by_dpi(32, dpi),
		x + label_width + edit_width + 2 * margin_h, y - margin_v / 2);
	y += row_height;

	place(bpm_div.label, label_width, edit_height, x, y + border);
	place(bpm_div.edit, edit_width - edit_height, edit_height,
		x + label_width + margin_h, y);
	place(bpm_div.spin, edit_height, edit_height,
		x + label_width + margin_h + edit_width - edit_height, y);
	y += row_height;

	place(ignore_layers.label, label_width, edit_height, x, y + border);
	place(ignore_layers.combo,
		std::max(0, content_width - x - label_width - 2 * margin_h),
		edit_height, x + label_width + margin_h, y);
	y += row_height;

	for (HWND control : { suppress_shift, focus_follows }) {
		place(control, std::max(0, content_width - 2 * margin_h),
			edit_height, x, y + border);
		y += row_height;
	}

	place(stretch.label, label_width, edit_height, x, y + border);
	place(stretch.edit, edit_width, edit_height,
		x + label_width + margin_h, y);
	place(stretch.combo, scale_by_dpi(72, dpi), edit_height,
		x + label_width + 2 * margin_h + edit_width, y);
	y += row_height;

	place(layer_focus, std::max(0, content_width - 2 * margin_h),
		edit_height, x, y + border);
	y += row_height;

	place(scroll_focus.label, std::max(0, content_width - 2 * margin_h),
		edit_height, x, y + border);
	int const indent = scale_by_dpi(18, dpi);
	for (HWND control : { scroll_focus.horizontal, scroll_focus.vertical }) {
		y += edit_height;
		place(control, std::max(0, content_width - indent - 2 * margin_h),
			edit_height, x + indent, y + border);
	}
	y += row_height;

	// Update the virtual content size and scrollbar state.
	content_height = y + margin_v;
	::ShowScrollBar(src->hwnd(), SB_VERT, content_height > height);
	SCROLLINFO si{
		.cbSize = sizeof(si),
		.fMask = SIF_RANGE | SIF_PAGE | SIF_POS,
		.nMin = 0,
		.nMax = std::max(0, content_height - 1),
		.nPage = static_cast<UINT>(height),
		.nPos = scroll_y
	};
	::SetScrollInfo(src->hwnd(), SB_VERT, &si, TRUE);
	scroll_y = std::clamp(scroll_y, 0, std::max(0, content_height - height));
}

std::vector<HWND> Context::focusable_controls() const
{
	return {
		page_rate.edit,
		page_rate.slider,
		bpm_div.edit,
		ignore_layers.combo,
		suppress_shift,
		focus_follows,
		stretch.edit,
		stretch.combo,
		layer_focus,
		scroll_focus.horizontal,
		scroll_focus.vertical,
	};
}

void Context::sync_page_rate(bool from_slider)
{
	Settings* settings = src->settings();
	// The slider stores the rate as thousandths; the edit box displays percent.
	if (from_slider) {
		settings->search.page_rate = std::clamp(
			static_cast<double>(::SendMessageW(
				page_rate.slider, TBM_GETPOS, 0, 0)) / 1000,
			settings->search.page_rate_min,
			settings->search.page_rate_max);
		wchar_t text[32];
		::swprintf_s(text, L"%.1f", settings->search.page_rate * 100);
		::SetWindowTextW(page_rate.edit, text);
		return;
	}
	wchar_t text[32];
	::GetWindowTextW(page_rate.edit, text, std::size(text));
	wchar_t* end = nullptr;
	double value = std::wcstod(text, &end);
	if (end == text || *end != L'\0' || !std::isfinite(value)) {
		sync_page_rate(true);
		return;
	}
	settings->search.page_rate = std::clamp(
		value / 100, settings->search.page_rate_min, settings->search.page_rate_max);
	::SendMessageW(page_rate.slider, TBM_SETPOS, TRUE,
		std::lround(settings->search.page_rate * 1000));
	sync_page_rate(true);
}

void Context::sync_bpm_div() const
{
	// Parse and clamp the integer edit-box value,
	// restoring the previous value when parsing fails.
	wchar_t text[32];
	::GetWindowTextW(bpm_div.edit, text, std::size(text));
	wchar_t* end = nullptr;
	long value = std::wcstol(text, &end, 10);
	if (end == text || *end != L'\0') {
		::SetDlgItemInt(src->hwnd(), ctrl_id::bpm_div_edit,
			src->settings()->search.bpm_grid_div, FALSE);
		return;
	}
	src->settings()->search.bpm_grid_div = std::clamp(
		static_cast<int>(value),
		src->settings()->search.bpm_grid_div_min,
		src->settings()->search.bpm_grid_div_max);
	::SetDlgItemInt(src->hwnd(), ctrl_id::bpm_div_edit, src->settings()->search.bpm_grid_div, FALSE);
}

void Context::sync_ignore_layers() const
{
	// Combo-box indices are intentionally identical to ignore_layer values.
	int value = static_cast<int>(::SendMessageW(ignore_layers.combo, CB_GETCURSEL, 0, 0));
	if (value >= 0 && value <= 3)
		src->settings()->search.ignore_layers = static_cast<Settings::ignore_layer>(value);
}
void Context::sync_checks() const
{
	// Synchronize all checkbox-backed settings after a click.
	Settings* s = src->settings();
	s->search.suppress_shift = ::SendMessageW(suppress_shift, BM_GETCHECK, 0, 0) == BST_CHECKED;
	s->search.focus_follows = ::SendMessageW(focus_follows, BM_GETCHECK, 0, 0) == BST_CHECKED;
	s->navigation.layer_follows_focus = ::SendMessageW(layer_focus, BM_GETCHECK, 0, 0) == BST_CHECKED;
	s->navigation.scroll_h_follows_focus =
		::SendMessageW(scroll_focus.horizontal, BM_GETCHECK, 0, 0) == BST_CHECKED;
	s->navigation.scroll_v_follows_focus =
		::SendMessageW(scroll_focus.vertical, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void Context::sync_stretch(bool from_combo, bool reset)
{
	Settings* s = src->settings();
	// Changing the unit converts the stored length using the current edit rate.
	if (from_combo) {
		int value = static_cast<int>(::SendMessageW(
			stretch.combo, CB_GETCURSEL, 0, 0));
		if (value < 0 || value > 1) return;
		if (s->stretch.unit != static_cast<Settings::time_unit>(value)) {
			EDIT_INFO info{};
			edit_handle->get_edit_info(&info, sizeof(info));
			if (value == static_cast<int>(Settings::time_unit::frame)) {
				s->stretch.length = std::round(
					s->stretch.length * info.rate / info.scale);
			}
			else {
				s->stretch.length = std::round(s->stretch.length) *
					info.scale / info.rate;
			}
			s->stretch.unit = static_cast<Settings::time_unit>(value);
		}
		reset = true;
	}
	if (reset) {
		wchar_t text[32];
		if (s->stretch.unit == Settings::time_unit::frame)
			::swprintf_s(text, L"%d", std::lround(s->stretch.length));
		else
			::swprintf_s(text, L"%.3f", s->stretch.length);
		::SetWindowTextW(stretch.edit, text);
		::SendMessageW(stretch.combo, CB_SETCURSEL,
			static_cast<WPARAM>(s->stretch.unit), 0);
		return;
	}
	wchar_t text[32];
	::GetWindowTextW(stretch.edit, text, std::size(text));
	wchar_t* end = nullptr;
	double value = std::wcstod(text, &end);
	if (end == text || *end != L'\0' || !std::isfinite(value)) {
		sync_stretch(false, true);
		return;
	}
	s->stretch.length = std::clamp(
		value, s->stretch.length_min, s->stretch.length_max);
	if (s->stretch.unit == Settings::time_unit::frame)
		::swprintf_s(text, L"%d", std::lround(s->stretch.length));
	else
		::swprintf_s(text, L"%.3f", s->stretch.length);
	::SetWindowTextW(stretch.edit, text);
}

LRESULT CALLBACK Context::subclass_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR subclass_id, DWORD_PTR data)
{
	auto* const that = reinterpret_cast<Context*>(data);
	switch (message) {
	case WM_KEYDOWN:
	{
		// Handle navigation keys locally instead of forwarding them to the host.
		switch (wparam) {
		case VK_ESCAPE:
		{
			::SetFocus(that->src->hwnd());
			return 0;
		}
		case VK_TAB:
		{
			auto controls = that->focusable_controls();
			auto it = std::find(controls.begin(), controls.end(), hwnd);
			if (it != controls.end()) {
				size_t i = static_cast<size_t>(it - controls.begin());
				if (::GetKeyState(VK_SHIFT) < 0)
					i = (i + controls.size() - 1) % controls.size();
				else
					i = (i + 1) % controls.size();
				::SetFocus(controls[i]);

				// eliminate WM_CHAR messages.
				remove_messages(hwnd, WM_CHAR);
				return 0;
			}
			break;
		}
		case VK_RETURN:
		{
			if (hwnd == that->page_rate.edit ||
				hwnd == that->bpm_div.edit ||
				hwnd == that->stretch.edit) {
				::SetFocus(that->src->hwnd());
				::SendMessageW(that->src->hwnd(), WM_COMMAND,
					MAKEWPARAM(::GetDlgCtrlID(hwnd), EN_KILLFOCUS),
					reinterpret_cast<LPARAM>(hwnd));
				return 0;
			}
		}
		break;
		}
		break;
	}
	case WM_SETFOCUS:
	{
		if (hwnd == that->page_rate.edit || hwnd == that->bpm_div.edit ||
			hwnd == that->stretch.edit)
			::PostMessageW(hwnd, EM_SETSEL, 0, -1);
		break;
	}
	case WM_NCDESTROY:
	{
		::RemoveWindowSubclass(hwnd, subclass_proc, subclass_id);
		break;
	}
	default: break;
	}
	return ::DefSubclassProc(hwnd, message, wparam, lparam);
}

LRESULT Context::wnd_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
	switch (message) {
	case WM_NCDESTROY:
	{
		// The window owns the font and saves the bound settings on termination.
		if (gui_font != nullptr) { ::DeleteObject(gui_font); gui_font = nullptr; }
		::RemovePropW(hwnd, cxt_name);
		src->settings()->save();
		break;
	}
	case prv_mes::language_changed:
	{
		if (is_initialized) {
			// Delete all controls and recreate them to update the text.
			RECT rc; ::GetClientRect(hwnd, &rc);

			destroy_controls();
			create_controls();
			update_layout(rc.right - rc.left, rc.bottom - rc.top, ::GetDpiForWindow(hwnd));
		}
		return 0;
	}
	case WM_SIZE:
	{
		if (::IsWindowVisible(hwnd) != FALSE) create_controls();
		if (is_initialized) update_layout(LOWORD(lparam), HIWORD(lparam), ::GetDpiForWindow(hwnd));
		return 0;
	}
	case WM_DPICHANGED:
	{
		if (is_initialized) {
			RECT const* rc = reinterpret_cast<RECT*>(lparam);
			update_layout(rc->right - rc->left, rc->bottom - rc->top,
				LOWORD(wparam));
		}
		break;
	}
	case WM_VSCROLL:
	{
		// Move all controls through update_layout() when the virtual page scrolls.
		if (is_initialized) {
			SCROLLINFO si{ .cbSize = sizeof(si), .fMask = SIF_ALL };
			::GetScrollInfo(hwnd, SB_VERT, &si);
			int pos = si.nPos;
			switch (LOWORD(wparam)) {
			case SB_LINEUP: --pos; break;
			case SB_LINEDOWN: ++pos; break;
			case SB_PAGEUP: pos -= static_cast<int>(si.nPage); break;
			case SB_PAGEDOWN: pos += static_cast<int>(si.nPage); break;
			case SB_THUMBPOSITION: case SB_THUMBTRACK: pos = si.nTrackPos; break;
			case SB_TOP: pos = si.nMin; break;
			case SB_BOTTOM: pos = si.nMax; break;
			default: break;
			}
			RECT rc{};
			::GetClientRect(hwnd, &rc);
			scroll_y = std::clamp(
				pos, 0, std::max<int>(0, content_height - (rc.bottom - rc.top)));
			update_layout(rc.right, rc.bottom, ::GetDpiForWindow(hwnd));
		}
		return 0;
	}
	case WM_MOUSEWHEEL:
	{
		if (is_initialized) {
			int delta = GET_WHEEL_DELTA_WPARAM(wparam);
			::SendMessageW(hwnd, WM_VSCROLL,
				MAKEWPARAM(delta > 0 ? SB_LINEUP : SB_LINEDOWN, 0), 0);
			return 0;
		}
		break;
	}
	case WM_HSCROLL:
	{
		if (is_initialized && reinterpret_cast<HWND>(lparam) == page_rate.slider) {
			sync_page_rate(true);
			return 0;
		}
		break;
	}
	case WM_COMMAND:
	{
		// Synchronize settings in response to child-control notifications.
		if (!is_initialized) break;
		switch (LOWORD(wparam)) {
		case ctrl_id::page_rate_edit:
		{
			if (HIWORD(wparam) == EN_KILLFOCUS) {
				sync_page_rate(false);
				return 0;
			}
			break;
		}
		case ctrl_id::bpm_div_edit:
		{
			if (HIWORD(wparam) == EN_KILLFOCUS) {
				sync_bpm_div();
				return 0;
			}
			break;
		}
		case ctrl_id::ignore_layers_combo:
		{
			if (HIWORD(wparam) == CBN_SELCHANGE) {
				sync_ignore_layers();
				return 0;
			}
			break;
		}
		case ctrl_id::stretch_length_edit:
		{
			if (HIWORD(wparam) == EN_KILLFOCUS) {
				sync_stretch(false, false);
				return 0;
			}
			break;
		}
		case ctrl_id::stretch_unit_combo:
		{
			if (HIWORD(wparam) == CBN_SELCHANGE) {
				sync_stretch(true, false);
				return 0;
			}
			break;
		}
		case ctrl_id::suppress_shift_check:
		case ctrl_id::focus_follows_check:
		case ctrl_id::layer_focus_check:
		case ctrl_id::scroll_h_focus_check:
		case ctrl_id::scroll_v_focus_check:
		{
			if (HIWORD(wparam) == BN_CLICKED) {
				sync_checks();
				return 0;
			}
			break;
			}
		}
		break;
	}
	default: break;
	}
	return ::DefWindowProcW(hwnd, message, wparam, lparam);
}


//////////////////////////////
// wrapping.
//////////////////////////////
using create_cxt = std::pair<HWND*, Context*>;
LRESULT CALLBACK wnd_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
	if (message == WM_CREATE) {
		// Attach the Context to the window before any later messages arrive.
		auto* cs = reinterpret_cast<CREATESTRUCTW const*>(lparam);
		auto* cc = static_cast<create_cxt*>(cs->lpCreateParams);
		*cc->first = hwnd;
		cc->second->set_cxt();
		return 0;
	}
	if (message == prv_mes::request_callback) {
		// Execute callbacks posted from other plugin code on the window thread.
		auto callback = reinterpret_cast<void(*)(uintptr_t)>(lparam);
		if (callback != nullptr) callback(wparam);
		return 0;
	}
	if (message == WM_KEYDOWN || message == WM_KEYUP || message == WM_CHAR ||
		message == WM_SYSKEYDOWN || message == WM_SYSKEYUP ||
		message == WM_SYSCHAR) {
		// Preserve the host's keyboard handling for messages not consumed by a child.
		::PostMessageW(edit_handle->get_host_app_window(), message, wparam, lparam);
		return 0;
	}
	auto* context = Context::from_hwnd(hwnd);
	return context != nullptr
		? context->wnd_proc(hwnd, message, wparam, lparam)
		: ::DefWindowProcW(hwnd, message, wparam, lparam);
}

constexpr wchar_t const* class_name = L"TLWalkaround2Client";
bool register_window_class()
{
	// Register the class only once; the host can recreate the client window.
	constinit static bool registered = false;
	if (registered) return true;
	WNDCLASSEXW wcex{
		.cbSize = sizeof(wcex),
		.lpfnWndProc = &wnd_proc,
		.hInstance = ::GetModuleHandleW(nullptr),
		.hCursor = ::LoadCursorW(nullptr, IDC_ARROW),
		.hbrBackground = ::GetSysColorBrush(COLOR_3DFACE),
		.lpszClassName = class_name
	};
	registered = ::RegisterClassExW(&wcex) != 0;
	return registered;
}

ANON_NS_E


//////////////////////////////
// exports.
//////////////////////////////
namespace tl_walkaround2::PluginWindow_Detail { struct Context : ::Context {}; }

HWND tl_walkaround2::PluginWindow::create(Settings* bind_target)
{
	// The host reparents this popup as its window-client child.
	if (root != nullptr || bind_target == nullptr || !register_window_class()) return root;
	cxt = new Context(this); tgt = bind_target;
	create_cxt cc = std::make_pair(&root, cxt);
	root = ::CreateWindowExW(0, class_name, PLUGIN_NAME,
		WS_POPUP | WS_VSCROLL | WS_TABSTOP,
		CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
		nullptr, nullptr, ::GetModuleHandleW(nullptr), &cc);
	if (root == nullptr) {
		delete cxt;
		cxt = nullptr; tgt = nullptr;
	}
	return root;
}
void tl_walkaround2::PluginWindow::destroy()
{
	// DestroyWindow sends WM_NCDESTROY before the Context is released.
	if (root != nullptr) ::DestroyWindow(root);
	delete cxt;
	root = nullptr; cxt = nullptr; tgt = nullptr;
}
void tl_walkaround2::PluginWindow::post_callback(void(*callback)(uintptr_t), uintptr_t param) const
{
	if (root != nullptr)
		::PostMessageW(root, prv_mes::request_callback, param, reinterpret_cast<LPARAM>(callback));
}
void tl_walkaround2::PluginWindow::language_changed() const
{
	if (root != nullptr)
		::PostMessageW(root, prv_mes::language_changed, 0, 0);
}
