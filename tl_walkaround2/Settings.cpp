/*
The MIT License (MIT)

Copyright (c) 2025-2027 sigma-axis

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#include <cstdint>
#include <algorithm>
#include <string>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include "logging.hpp"
#include "Settings.hpp"
#include "tl_walkaround2.hpp"

#define ANON_NS_B namespace {
#define ANON_NS_E }


ANON_NS_B
////////////////////////////////
// core functionalities.
////////////////////////////////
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

std::wstring ini_path()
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

ANON_NS_E


////////////////////////////////
// exports.
////////////////////////////////
using namespace tl_walkaround2;
void Settings::load()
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

	read_double(search, page_rate);
	read_int(search, bpm_grid_div);
	read_type(search, ignore_layers, ignore_layer);
	switch (search.ignore_layers) {
	case ignore_layer::none: case ignore_layer::hidden:
	case ignore_layer::locked: case ignore_layer::hidden_or_locked: break;
	default: search.ignore_layers = search.ignore_layers_def; break; // invalid value, revert to default.
	}
	read_bool(search, suppress_shift);
	read_bool(search, focus_follows);

	read_type(stretch, unit, time_unit);
	switch (stretch.unit) {
	case time_unit::second: case time_unit::frame: break;
	default: stretch.unit = stretch.unit_def; break; // invalid value, revert to default.
	}
	read_double(stretch, length);

	read_bool(navigation, layer_follows_focus);
	read_bool(navigation, scroll_h_follows_focus);
	read_bool(navigation, scroll_v_follows_focus);

	read_int(cursor_undo, queue_size);
	read_double(cursor_undo, polling_cooltime);

#undef read_type
#undef read_bool
#undef read_int
#undef read_double

	// logging.
	AviUtl2::logging::verbose(L"Settings loaded.");
}

void Settings::save() const
{
	// save to ini file.
	auto path = ini_path();
#define write_val(sec, key, proj, fmt) write_ini_value<16>(sec.section, sec.key##_key, proj(sec.key), fmt, path)
#define write_int(sec, key) write_val(sec, key, , L"%d")
#define write_bool(sec, key) write_val(sec, key, [](auto x) { return x ? 1 : 0; } , L"%d")

	write_val(search, page_rate, , L"%.3f");
	write_int(search, bpm_grid_div);
	write_val(search, ignore_layers, std::to_underlying, L"%d");
	write_bool(search, suppress_shift);
	write_bool(search, focus_follows);

	write_val(stretch, unit, std::to_underlying, L"%d");
	write_val(stretch, length, , L"%.3f");

	write_bool(navigation, layer_follows_focus);
	write_bool(navigation, scroll_h_follows_focus);
	write_bool(navigation, scroll_v_follows_focus);

	// even though cursor_undo can't change during runtime, save it
	// so missing .ini file will be fully generated.
	write_int(cursor_undo, queue_size);
	write_val(cursor_undo, polling_cooltime, , L"%.3f");

#undef write_bool
#undef write_int
#undef write_val

	// logging.
	AviUtl2::logging::verbose(L"Settings saved.");
}
