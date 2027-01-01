/*
The MIT License (MIT)

Copyright (c) 2025-2027 sigma-axis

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

namespace W32
{
	bool set_clipboard_text(std::wstring_view const& text)
	{
		if (::OpenClipboard(nullptr) == FALSE) return false;

		::EmptyClipboard();
		auto const len = (text.size() + 1) * sizeof(wchar_t);
		auto const hmem = ::GlobalAlloc(GMEM_MOVEABLE, len);
		if (hmem == nullptr) {
			::CloseClipboard();
			return false;
		}
		auto const ptr = ::GlobalLock(hmem);
		if (ptr == nullptr) {
			::GlobalFree(hmem);
			::CloseClipboard();
			return false;
		}

		std::memcpy(ptr, text.data(), len);
		::GlobalUnlock(hmem);
		if (::SetClipboardData(CF_UNICODETEXT, hmem) == nullptr) {
			::GlobalFree(hmem);
			::CloseClipboard();
			return false;
		}

		return ::CloseClipboard() != FALSE;
	}

	// returns empty string if failed.
	std::wstring get_clipboard_text()
	{
		if (::OpenClipboard(nullptr) == FALSE) return {};

		auto const hmem = ::GetClipboardData(CF_UNICODETEXT);
		if (hmem == nullptr) {
			::CloseClipboard();
			return {};
		}

		auto const ptr = ::GlobalLock(hmem);
		if (ptr == nullptr) {
			::CloseClipboard();
			return {};
		}

		std::wstring text{ static_cast<wchar_t const*>(ptr) };
		::GlobalUnlock(hmem);
		::CloseClipboard();

		return text;
	}
}
