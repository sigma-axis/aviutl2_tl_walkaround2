/*
The MIT License (MIT)

Copyright (c) 2026 sigma-axis

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#include <cstdint>
#include <algorithm>
#include <cmath>
#include <array>
#include <string>
#include <cwchar>
#include <ranges>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <CommCtrl.h>
#pragma comment(lib, "comctl32")

#include <config2.h>

#include "tl_walkaround2.hpp"
#include "Jump_Dlg.hpp"
using namespace tl_walkaround2;

#define ANON_NS_B namespace {
#define ANON_NS_E }


////////////////////////////////
// helper functions.
////////////////////////////////
ANON_NS_B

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

constexpr std::wstring_view title = L"移動先を指定",
	label_texts[] = { L"秒", L"フレーム", L"割合 (%)" };

struct ctrl_id {
	enum id : uint32_t {
		second_label = 1001,
		second_edit,
		frame_label,
		frame_edit,
		rate_label,
		rate_edit,
		cancel,
	};

	constexpr static std::array<id, std::size(label_texts)> labels{
		second_label, frame_label, rate_label
	}, edits{
		second_edit, frame_edit, rate_edit
	};
};

struct Context {
	Jump_Dlg::dlg_result result;
	int frame_max;
	int frame_rate, frame_scale;
	int active;
	bool updating = false;
	HFONT font = nullptr;

	Context(EDIT_INFO const* info, Jump_Dlg::dlg_result const& initial)
		: result(initial)
		, frame_max(info->frame_max)
		, frame_rate(info->rate)
		, frame_scale(info->scale)
		, active(std::clamp(static_cast<int>(initial.kind), 0, static_cast<int>(std::size(ctrl_id::edits) - 1))) {}
	~Context()
	{
		if (font != nullptr) ::DeleteObject(font);
	}

	void update_labels(HWND dialog) const;
	void set_values(HWND dialog, int skip = -1);
	void sync_from(HWND dialog, int kind);
	static LRESULT CALLBACK wnd_proc(HWND, UINT, WPARAM, LPARAM);
	static LRESULT CALLBACK edit_proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
};

constexpr wchar_t dialog_class[] = L"tl_walkaround2_jump_dialog";
constexpr UINT message_focus_changed = WM_APP + 1;

void Context::update_labels(HWND dialog) const
{
	for (auto [i, id] : ctrl_id::labels | std::views::enumerate)
		::EnableWindow(::GetDlgItem(dialog, id), static_cast<int>(i) == active);
}

void Context::set_values(HWND dialog, int skip)
{
	int const milli_secs = frame_rate == 0 ? 0 :
		(1000LL * frame_scale * result.frame + (frame_rate >> 1)) / frame_rate;
	double const rate = frame_max == 0 ? 0.0 :
		100.0 * result.frame / frame_max;
	wchar_t text[32];
	std::swprintf(text, std::size(text), L"%.3f", milli_secs / 1000.0);
	std::wstring second{text};
	std::swprintf(text, std::size(text), L"%d", result.frame + 1); // shift by 1 for display.
	std::wstring frame{text};
	int const percentage_digits = frame_max > 0
		? std::max(1, static_cast<int>(std::ceil(
			std::log10(static_cast<double>(frame_max) / 100))))
		: 1;
	std::swprintf(text, std::size(text), L"%.*f", percentage_digits, rate);
	std::wstring percentage{text};
	std::wstring const* strings[]{ &second, &frame, &percentage };
	updating = true;
	for (size_t i = 0; i < std::size(ctrl_id::edits); ++i) {
		if (static_cast<int>(i) != skip)
			::SetDlgItemTextW(dialog, ctrl_id::edits[i], strings[i]->c_str());
	}
	updating = false;
}

void Context::sync_from(HWND dialog, int kind)
{
	wchar_t text[64];
	::GetDlgItemTextW(dialog, ctrl_id::edits[kind], text, std::size(text));
	wchar_t* end = nullptr;
	double value = std::wcstod(text, &end);
	if (end == text || *end != L'\0' || !std::isfinite(value)) {
		set_values(dialog, kind);
		return;
	}
	double frame = 0.0;
	if (kind == Jump_Dlg::time_kind::second) {
		frame = frame_scale == 0 ? 0.0 :
			value * frame_rate / frame_scale;
	}
	else if (kind == Jump_Dlg::time_kind::frame) {
		frame = value - 1; // shift by 1 for display.
	}
	else {
		frame = frame_max == 0 ? 0.0 : value * frame_max / 100.0;
	}
	result.frame = std::clamp(static_cast<int>(std::lround(frame)), 0, frame_max);
	set_values(dialog, kind);
}

LRESULT CALLBACK Context::edit_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam,
	UINT_PTR id, DWORD_PTR)
{
	if ((message == WM_GETDLGCODE || message == WM_KEYDOWN || message == WM_SYSKEYDOWN) &&
		wparam == VK_ESCAPE) {
		::SendMessageW(::GetParent(hwnd), WM_CLOSE, 0, 0);
		return 0;
	}
	if (message == WM_SETFOCUS) {
		::PostMessageW(::GetParent(hwnd), message_focus_changed, 0,
			reinterpret_cast<LPARAM>(hwnd));
	}
	if (message == WM_NCDESTROY)
		::RemoveWindowSubclass(hwnd, edit_proc, id);
	return ::DefSubclassProc(hwnd, message, wparam, lparam);
}

LRESULT CALLBACK Context::wnd_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
	auto* that = reinterpret_cast<Context*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	if (message == WM_NCCREATE) {
		auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
		that = reinterpret_cast<Context*>(cs->lpCreateParams);
		::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(that));
	}
	if (that == nullptr) return ::DefWindowProcW(hwnd, message, wparam, lparam);
	switch (message) {
	case WM_SHOWWINDOW:
	{
		if (wparam != FALSE) {
			// set focus to the edit control and select all text.
			auto const edit_id = ctrl_id::edits[std::clamp(that->active, 0,
				static_cast<int>(std::size(ctrl_id::edits) - 1))];
			auto const edit = ::GetDlgItem(hwnd, edit_id);
			::SetFocus(edit);
			::SendMessageW(edit, EM_SETSEL, 0, -1);
		}
		break;
	}
	case WM_COMMAND:
	{
		if (LOWORD(wparam) == IDOK && HIWORD(wparam) == BN_CLICKED) {
			that->result.confirmed = true;
			that->result.kind = static_cast<Jump_Dlg::time_kind::id>(that->active);
			that->result.frame = std::clamp(that->result.frame, 0, that->frame_max);
			::DestroyWindow(hwnd);
			return 0;
		}
		else if (LOWORD(wparam) == ctrl_id::cancel && HIWORD(wparam) == BN_CLICKED) {
			::DestroyWindow(hwnd);
			return 0;
		}
		else if (HIWORD(wparam) == EN_CHANGE && !that->updating) {
			for (auto const [i, id] : ctrl_id::edits | std::views::enumerate) {
				if (LOWORD(wparam) == id) {
					that->active = static_cast<int>(i);
					that->update_labels(hwnd);
					that->sync_from(hwnd, static_cast<int>(i));
					return 0;
				}
			}
		}
	}
	case message_focus_changed:
	{
		if (!that->updating) {
			for (auto const [i, id] : ctrl_id::edits | std::views::enumerate) {
				if (LOWORD(wparam) == id) {
					that->active = static_cast<int>(i);
					that->update_labels(hwnd);
					break;
				}
			}
		}
		return 0;
	}
	case WM_CLOSE:
	case WM_KEYDOWN:
	case WM_SYSCOMMAND:
	case WM_GETDLGCODE:
	{
		if (message == WM_KEYDOWN && wparam != VK_ESCAPE) break;
		if (message == WM_SYSCOMMAND && wparam != SC_CLOSE) break;
		if (message == WM_GETDLGCODE && wparam != VK_ESCAPE) break;

		that->result.confirmed = false;
		::DestroyWindow(hwnd);
		return 0;
	}
	case WM_DESTROY:
	{
		::PostQuitMessage(0);
		return 0;
	}
	default:
		break;
	}
	return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

void register_dialog_class()
{
	static bool registered = false;
	if (registered) return;

	WNDCLASSEXW const wc{
		.cbSize = sizeof(wc), .style = CS_HREDRAW | CS_VREDRAW,
		.lpfnWndProc = Context::wnd_proc, .hInstance = dll_hinst,
		.hCursor = ::LoadCursorW(nullptr, IDC_ARROW),
		.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_3DFACE + 1),
		.lpszClassName = dialog_class,
	};
	::RegisterClassExW(&wc);
	registered = true;
}

HWND create_dialog(HWND parent, Context& context)
{
	register_dialog_class();

	int const dpi = static_cast<int>(::GetDpiForWindow(parent));

	// prepare the font for controls.
	NONCLIENTMETRICSW ncm{ .cbSize = sizeof(ncm) };
	::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, 0, &ncm, 0);
	context.font = ::CreateFontIndirectW(&ncm.lfMessageFont);
	if (context.font == nullptr) return nullptr;

	// measure the text width.
	std::wstring const translated_names[]{
		translate(label_texts[0].data()),
		translate(label_texts[1].data()),
		translate(label_texts[2].data()),
	};
	int label_width = 0;
	{
		HDC dc = ::GetDC(parent != nullptr ? parent : nullptr);
		HGDIOBJ old = ::SelectObject(dc, context.font);
		for (auto const& text : translated_names) {
			SIZE size{};
			::GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.length()), &size);
			label_width = std::max(label_width, static_cast<int>(size.cx));
		}
		::SelectObject(dc, old);
		::ReleaseDC(parent != nullptr ? parent : nullptr, dc);
	}

	// layout constants.
	int const margin = scale_by_dpi(8, dpi);
	int const gap = scale_by_dpi(8, dpi);
	int const edit_width = scale_by_dpi(160, dpi);
	int const edit_height = ::GetSystemMetricsForDpi(SM_CYMENUSIZE, dpi);
	int const border = ::GetSystemMetricsForDpi(SM_CYBORDER, dpi);
	int const row_height = edit_height + 2 * border;

	int const content_width = margin * 3 + label_width + edit_width;
	int const button_width = scale_by_dpi(88, dpi);
	int const button_gap = scale_by_dpi(8, dpi);
	int const button_row = std::max(edit_height, scale_by_dpi(24, dpi));
	int const content_height = margin * 2 + row_height * 3 + gap + button_row;
	int const ok_rect_left = content_width - margin - button_width * 2 - button_gap,
		button_top = margin + row_height * 3 + gap;

	// calculate the position of the window.
	constexpr DWORD window_style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
		window_ex_style = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST;

	RECT window_rect{ 0, 0, content_width, content_height };
	::AdjustWindowRectExForDpi(&window_rect, window_style, FALSE, window_ex_style, dpi);
	int const window_width = window_rect.right - window_rect.left;
	int const window_height = window_rect.bottom - window_rect.top;
	int x = window_rect.left, y = window_rect.top;
	if (POINT cursor_pos{}; ::GetCursorPos(&cursor_pos) != FALSE) {
		[[assume(button_width > 0 && button_row > 0)]];
		x += cursor_pos.x - (ok_rect_left + button_width / 2);
		y += cursor_pos.y - (button_top + button_row / 2);

		HMONITOR const monitor = ::MonitorFromWindow(parent, MONITOR_DEFAULTTONEAREST);
		MONITORINFO monitor_info{ .cbSize = sizeof(monitor_info) };
		if (::GetMonitorInfoW(monitor, &monitor_info) != FALSE) {
			x = std::clamp<int>(x, monitor_info.rcWork.left,
				std::max(monitor_info.rcWork.left, monitor_info.rcWork.right - window_width));
			y = std::clamp<int>(y, monitor_info.rcWork.top,
				std::max(monitor_info.rcWork.top, monitor_info.rcWork.bottom - window_height));
		}
	}

	// create the dialog window.
	context.updating = true;
	HWND const dialog = ::CreateWindowExW(
		window_ex_style, dialog_class,
		translate(title.data()).c_str(), window_style,
		x, y, window_width, window_height, parent, nullptr, dll_hinst, &context);
	if (dialog == nullptr) return nullptr;

	// create child controls.
	for (size_t i = 0; i < std::size(label_texts); ++i) {
		HMENU const label_id = reinterpret_cast<HMENU>(ctrl_id::labels[i]);
		HMENU const edit_id = reinterpret_cast<HMENU>(ctrl_id::edits[i]);
		int const row_y = margin + row_height * static_cast<int>(i);
		HWND label = ::CreateWindowExW(0, WC_STATICW, translated_names[i].c_str(),
			WS_CHILD | WS_VISIBLE | SS_LEFT, margin, row_y + border,
			label_width, edit_height, dialog, label_id, dll_hinst, nullptr);
		HWND edit = ::CreateWindowExW(0, WC_EDITW, L"",
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_RIGHT,
			margin * 2 + label_width, row_y, edit_width, edit_height, dialog,
			edit_id, dll_hinst, nullptr);

		::SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(context.font), TRUE);
		::SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(context.font), TRUE);
		::SetWindowSubclass(edit, Context::edit_proc, reinterpret_cast<UINT_PTR>(&context), {});
	}

	HWND ok = ::CreateWindowExW(0, WC_BUTTONW, translate(L"OK").c_str(),
		WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
		ok_rect_left, button_top, button_width, button_row,
		dialog, reinterpret_cast<HMENU>(IDOK), dll_hinst, nullptr);
	HWND cancel = ::CreateWindowExW(0, WC_BUTTONW, translate(L"キャンセル").c_str(),
		WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
		content_width - margin - button_width, margin + row_height * 3 + gap,
		button_width, button_row, dialog, reinterpret_cast<HMENU>(ctrl_id::cancel), dll_hinst, nullptr);
	::SendMessageW(ok, WM_SETFONT, reinterpret_cast<WPARAM>(context.font), TRUE);
	::SendMessageW(cancel, WM_SETFONT, reinterpret_cast<WPARAM>(context.font), TRUE);

	context.set_values(dialog);
	context.update_labels(dialog);

	context.updating = false;
	return dialog;
}

ANON_NS_E


//////////////////////////////
// exports.
//////////////////////////////

Jump_Dlg::dlg_result Jump_Dlg::show(HWND parent, EDIT_INFO const* edit_info, dlg_result init_state)
{
	[[assume(edit_info != nullptr)]];

	if (edit_info == nullptr) return init_state;
	Context context{ edit_info, init_state };

	// disable the parent.
	::EnableWindow(parent, FALSE);

	if (HWND const hwnd = create_dialog(parent, context);
		hwnd != nullptr) {
		// show the dialog window.
		::ShowWindow(hwnd, SW_SHOW);
		::UpdateWindow(hwnd);

		// message loop for modal dialog.
		MSG msg;
		while (::GetMessageW(&msg, nullptr, 0, 0) && msg.message != WM_QUIT) {
			if (!::IsDialogMessageW(hwnd, &msg)) {
				::TranslateMessage(&msg);
				::DispatchMessageW(&msg);
			}
		}
	}

	// cleanup.
	::EnableWindow(parent, TRUE);
	::SetForegroundWindow(parent);

	return context.result;
}
