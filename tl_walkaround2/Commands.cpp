/*
The MIT License (MIT)

Copyright (c) 2025-2027 sigma-axis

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

#include "Clipboard.hpp"

#include "plugin2.h"
#include "logging.hpp"
namespace logging = AviUtl2::logging;

#include "Settings.hpp"
#include "Setting_Dlg.hpp"
#include "tl_walkaround2.hpp"
#include "Commands.hpp"
using namespace tl_walkaround2;

#define ANON_NS_B namespace {
#define ANON_NS_E }

ANON_NS_B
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

bool write_key_state(uint8_t vk_code, uint8_t& state)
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

EDIT_INFO get_edit_info()
{
	EDIT_INFO info;
	edit_handle->get_edit_info(&info, sizeof(info));
	return info;
};

std::vector<BPM_INFO> get_bpm_info(EDIT_SECTION* edit)
{
	std::vector<BPM_INFO> ret{};
	ret.resize(edit->get_grid_bpm_list(nullptr, 0, sizeof(BPM_INFO)));
	edit->get_grid_bpm_list(ret.data(), static_cast<int>(ret.size()), sizeof(BPM_INFO));
	return ret;
}
constexpr auto find_bpm_grid_at(std::vector<BPM_INFO>& bpm_list, int frame, int rate, int scale)
{
	double const t = static_cast<double>(frame) * scale / rate;
	return std::partition_point(bpm_list.begin() + 1, bpm_list.end(),
		[T = std::max(bpm_list.front().start, t)](BPM_INFO const& info) { return info.start <= T; }) - 1;
}

std::vector<int> collect_mark_points(EDIT_SECTION* edit)
{
	int const len = edit->get_mark_frame_list(nullptr, 0);
	if (len <= 0) return {}; // empty.
	std::vector<int> ret;
	ret.resize(len);
	edit->get_mark_frame_list(ret.data(), len);
	return ret;
}

std::vector<std::pair<OBJECT_HANDLE, OBJECT_LAYER_FRAME>> get_selected_objects(EDIT_SECTION* edit)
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

// returns the tuple: [layer, frame, do_move_layer, do_move_frame].
std::tuple<int, int, bool, bool> calc_scroll_pos(EDIT_INFO const& curr_info, OBJECT_LAYER_FRAME const& pos)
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
		layer != curr_info.display_layer_start,
		frame != curr_info.display_frame_start,
	};
}

//////////////////////////////
// timeline searching functions.
//////////////////////////////
std::vector<int> find_midpoints(EDIT_SECTION* edit, OBJECT_HANDLE obj)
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

std::tuple<OBJECT_HANDLE, int, int> find_next_obj(EDIT_SECTION* edit, int layer, int frame)
{
	if (frame > edit->info->frame_max) return { nullptr, 0, 0 };

	// firstly find an object from `frame - 1` (whose end frame + 1 might be `frame`).
	auto const obj = edit->find_object(layer, frame - 1);
	if (obj == nullptr) return { nullptr, 0, 0 };

	// if found, then it's the desired one.
	auto const [_, st, ed] = edit->get_object_layer_frame(obj);
	return { obj, st, ed + 1 };
}

std::tuple<OBJECT_HANDLE, int, int> find_prev_obj(EDIT_SECTION* edit, int layer, int frame)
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

size_t find_next_midpoint(std::vector<int> const& midpoints, int frame)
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

size_t find_prev_midpoint(std::vector<int> const& midpoints, int frame)
{
	// find the greatest midpoint which is <= `frame`.
	// `midpoints` is in ascending order, so find by binary search.
	// `frame` is assumed to be contained in the range.
	// returns the index of the found midpoint.
	auto idx = find_next_midpoint(midpoints, frame);
	if (midpoints[idx] > frame) idx--;
	return idx;
}

int find_boundary(EDIT_SECTION* edit, int layer, int frame, bool forward, bool allow_midpt)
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
		, tempo(t), offset(o) {
	}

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
void move_frame_wrap(EDIT_SECTION* edit, int layer, int frame)
{
	frame = std::clamp(frame, 0, edit->info->frame_max);
	int const d_layer = layer - edit->info->layer,
		d_frame = frame - edit->info->frame;
	if (d_layer == 0 && d_frame == 0) return;

	if (auto* queue = tl_walkaround2::Commands::cursor_undo::queues.current(); queue != nullptr)
		queue->check_forward(frame);
	if (settings.search.suppress_shift) {
		// fake keyboard state.
		uint8_t key_state = 0x00;
		if (write_key_state(VK_SHIFT, key_state)) {
			// rewind the key state after the callback returns.
			tl_walkaround2::plugin_window.post_callback([](uintptr_t key_state) static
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
void move_layer_core(EDIT_SECTION* edit, bool forward, bool allow_midpt)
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

void move_scene_core(EDIT_SECTION* edit, bool forward, bool allow_midpt)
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

void move_per_page(EDIT_SECTION* edit, double rate)
{
	// move by page.
	int const delta = std::lround(edit->info->display_frame_num * rate);
	move_frame_wrap(edit, edit->info->layer, edit->info->frame + delta);
}

void move_to_focused(EDIT_SECTION* edit, bool do_layer, bool do_frame)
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

void move_to_timeline_center(EDIT_SECTION* edit)
{
	// move to the center of the timeline view.
	int const next_frame = edit->info->display_frame_start + (edit->info->display_frame_num >> 1);
	move_frame_wrap(edit, edit->info->layer, next_frame);
}


////////////////////////////////
// horizontal scroll functions.
////////////////////////////////
void scroll_horiz_per_page(EDIT_SECTION* edit, double rate)
{
	int const delta = std::lround(edit->info->display_frame_num * rate);
	if (delta != 0)
		edit->set_display_layer_frame(edit->info->display_layer_start, edit->info->display_frame_start + delta);
}

void scroll_horiz_to_start_end(EDIT_SECTION* edit, bool to_start)
{
	int const frame = to_start ? 0 : (edit->info->frame_max - (edit->info->display_frame_num >> 1));
	edit->set_display_layer_frame(edit->info->display_layer_start, frame);
}

void scroll_horiz_to_cursor(EDIT_SECTION* edit)
{
	// scroll so the cursor is centered.
	int const next_frame = edit->info->frame - (edit->info->display_frame_num >> 1);
	if (next_frame != edit->info->display_frame_start)
		edit->set_display_layer_frame(edit->info->display_layer_start, next_frame);
}

void scroll_to_focused(EDIT_SECTION* edit)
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
void scroll_vert_to_top_bottom(EDIT_SECTION* edit, bool to_top)
{
	int const layer = to_top ? 0 : (edit->info->layer_max - (edit->info->display_layer_num >> 1));
	edit->set_display_layer_frame(layer, edit->info->display_frame_start);
}

void scroll_vert_to_selected(EDIT_SECTION* edit)
{
	// scroll so the target layer is centered.
	int const next_layer = edit->info->layer - (edit->info->display_layer_num >> 1);
	if (next_layer != edit->info->display_layer_start)
		edit->set_display_layer_frame(next_layer, edit->info->display_frame_start);
}


////////////////////////////////
// object focus functions.
////////////////////////////////
void focus_left_right_object(EDIT_SECTION* edit, bool right)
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

void focus_above_below_layer_object(EDIT_SECTION* edit, bool below)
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
void move_to_bpm_grid(EDIT_SECTION* edit, int tempo_factor_num, int tempo_factor_den, bool by_measure, bool forward)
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

void shift_bpm_grid_nearest_measure_to_cursor(EDIT_SECTION* edit)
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

void shift_bpm_grid_offset(EDIT_SECTION* edit, int frames)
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
int find_neighbor_mark(std::vector<int> const& marks, int frame, bool forward, int frame_max)
{
	auto it = std::partition_point(marks.begin(), marks.end(),
		[f = forward ? frame + 1 : frame](int m) { return m < f; });
	if (forward)
		return it == marks.end() ? frame_max : *it;
	else
		return it == marks.begin() ? 0 : *(it - 1);
}

void move_to_mark(EDIT_SECTION* edit, bool forward)
{
	int const frame = find_neighbor_mark(collect_mark_points(edit),
		edit->info->frame, forward, edit->info->frame_max);
	move_frame_wrap(edit, edit->info->layer, frame);
}

void move_to_mark_absolute(EDIT_SECTION* edit, int index)
{
	auto const marks = collect_mark_points(edit);
	if (static_cast<size_t>(index) >= marks.size()) return; // invalid.
	move_frame_wrap(edit, edit->info->layer, marks[index]);
}

void scroll_to_mark(EDIT_SECTION* edit, bool forward)
{
	int const half_num = edit->info->display_frame_num >> 1;
	int const frame = find_neighbor_mark(collect_mark_points(edit),
		edit->info->display_frame_start + half_num, forward, edit->info->frame_max);
	edit->set_display_layer_frame(edit->info->display_layer_start, std::max(0, frame - half_num));
}

void scroll_to_mark_absolute(EDIT_SECTION* edit, int index)
{
	auto const marks = collect_mark_points(edit);
	if (static_cast<size_t>(index) >= marks.size()) return; // invalid.
	int const half_num = edit->info->display_frame_num >> 1;
	edit->set_display_layer_frame(edit->info->display_layer_start, std::max(0, marks[index] - half_num));
}

void toggle_unnamed_mark(EDIT_SECTION* edit)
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
void move_selected_objects(EDIT_SECTION* edit, Direction dir)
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
	if (settings.navigation.layer_follows_focus ||
		settings.navigation.scroll_h_follows_focus || settings.navigation.scroll_v_follows_focus) {
		auto const focused = edit->get_focus_object();
		if (std::find_if(targets.begin(), targets.end(), [focused](auto pair) { return pair.first == focused; })
			!= targets.end()) {
			auto const pos = edit->get_object_layer_frame(focused);
			if (settings.navigation.layer_follows_focus) {
				if (pos.layer != edit->info->layer)
					edit->set_cursor_layer_frame(pos.layer, edit->info->frame);
			}
			if (settings.navigation.scroll_h_follows_focus || settings.navigation.scroll_v_follows_focus) {
				auto [layer, frame, do_move_layer, do_move_frame] = calc_scroll_pos(*edit->info, pos);
				if (!settings.navigation.scroll_h_follows_focus) {
					frame = edit->info->display_frame_start;
					do_move_frame = false;
				}
				if (!settings.navigation.scroll_v_follows_focus) {
					layer = edit->info->display_layer_start;
					do_move_layer = false;
				}
				if (do_move_layer || do_move_frame) {
					// scroll in a different edit_section, otherwise infinite loop.
					tl_walkaround2::plugin_window.post_callback([](auto layer_frame) {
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
void duplicate_object_to_right(EDIT_SECTION* edit)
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
int calc_stretched_frame(int frame, double length, EDIT_INFO const* info)
{
	switch (settings.stretch.unit) {
	case Settings::time_unit::second: default:
		return frame + std::lround(length * info->rate / info->scale);
	case Settings::time_unit::frame:
		return frame + std::lround(length);
	}
}

void stretch_selected_objects(EDIT_SECTION* edit, bool forward, int absolute_frame = -1)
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
// midpoint operations.
////////////////////////////////
namespace midpoint
{
	struct range {
		enum id {
			exact,
			backward,
			forward,
			selection,
		};
	};

	std::wstring to_string(std::vector<std::vector<int>> const& points_array, int start_frame)
	{
		std::wstring result{};
		for (auto const& points : points_array) {
			if (points.empty()) [[unlikely]] continue;
			for (bool added = false; auto const& p : points) {
				if (added) result += L", "; else added = true;
				result += std::to_wstring(p - start_frame);
			}
			if (points_array.size() > 1) result += L"\r\n";
		}
		return result;
	}

	// returns empty if failed. returned frames are relative to the start frame.
	std::vector<std::vector<int>> from_string(std::wstring_view str)
	{
		if (str.empty()) return {}; // invalid.

		auto const is_number_char = [](wchar_t c) {
			return c == L'+' || c == L'-' || c == L'.' || (c >= L'0' && c <= L'9');
		};
		std::vector<std::vector<int>> result{};
		for (auto const& line : str | std::views::split(L'\n')) {
			std::vector<int> points{};
			auto st = line.begin(); auto const ed = line.end(), tail = ed - 1;
			for (auto it = st; it != ed; ++it) {
				bool const is_num = is_number_char(*it);
				if (is_num && it != tail) continue;

				auto const token_end = is_num ? ed : it;
				if (st < token_end) {
					wchar_t* ptr_end;
					int const value = std::wcstol(&*st, &ptr_end, 10);
					if (ptr_end != &*token_end  ||
						value == LONG_MAX || value == LONG_MIN ||
						value < 0) return {}; // invalid.
					points.push_back(value);
				}

				st = token_end + 1;
			}
			if (points.empty()) continue;

			//// check consistency of the points.
			//// it must contain at least two points and must be in ascending order.
			//if (points.size() < 2) return {}; // invalid.
			//for (size_t i = 1; i < points.size(); ++i) {
			//	if (points[i] <= points[i - 1]) return {}; // invalid.
			//}

			result.emplace_back(std::move(points));
		}
		return result;
	}
}
void delete_midpoints(EDIT_SECTION* edit, midpoint::range::id range, int curr_frame)
{
	// determine the range of frames.
	int range_start = edit->info->select_range_start, range_end = edit->info->select_range_end;
	if (range_start == -1 || range_end == -1) {
		range_start = 0;
		range_end = edit->info->frame_max;
	}
	switch (range) {
	case midpoint::range::exact:
	{
		range_start = std::max(range_start, curr_frame);
		range_end = std::min(range_end, curr_frame);
		break;
	}
	case midpoint::range::backward:
	{
		range_start = std::max(range_start, 0);
		range_end = std::min(range_end, curr_frame);
		break;
	}
	case midpoint::range::forward:
	{
		range_start = std::max(range_start, curr_frame);
		range_end = std::min(range_end, edit->info->frame_max);
		break;
	}
	default: break; // selection.
	}
	if (range_start > range_end) return; // no operation.

	// get the selected objects.
	auto targets = get_selected_objects(edit);
	if (targets.empty()) return; // no operation.

	// delete the midpoints of each object.
	uint32_t deleted_count = 0;
	for (auto const& [obj, pos] : targets) {
		int const cnt_sections = edit->get_object_section_num(obj);
		if (cnt_sections <= 1) continue; // no midpoints.
		for (int i = cnt_sections - 1; i >= 1; --i) {
			int const mid_frame = edit->get_object_section_frame(obj, i);
			if (mid_frame < range_start) break; // no more midpoints in the range.
			else if (mid_frame <= range_end &&
				edit->delete_object_section(obj, i)) deleted_count++;
		}
	}

	// output an information message.
	if (deleted_count > 0) {
		constexpr std::wstring_view
			pat = L"Deleted %d midpoint(s).";
		constexpr size_t len_num = std::wstring_view{ L"-2147483648" }.size();
		wchar_t buf[std::bit_ceil(pat.size() + (len_num - 2) + 1)];
		auto const len = ::swprintf_s(buf, pat.data(), deleted_count);
		logging::info(buf);
	}
	else logging::info(L"Found no midpoints to delete.");
}

void copy_midpoints(EDIT_SECTION* edit)
{
	// determine the target objects.
	auto targets = get_selected_objects(edit);
	if (targets.empty()) {
		// output an information message.
		logging::info(L"No objects selected so no operation performed.");
		return;
	}

	// sort by layer and frame.
	std::sort(targets.begin(), targets.end(), [](auto const& p1, auto const& p2) -> bool {
		auto const& pos1 = p1.second;
		auto const& pos2 = p2.second;
		return pos1.layer < pos2.layer ||
			(pos1.layer == pos2.layer && pos1.start < pos2.start);
	});

	// collect the midpoints.
	std::vector<std::vector<int>> points_array{};
	int min_frame = -1;
	for (auto const& [obj, pos] : targets) {
		points_array.emplace_back(find_midpoints(edit, obj));
		min_frame = min_frame < 0 ? pos.start : std::min(min_frame, pos.start);
	}

	// prepare the string to copy.
	auto const str = midpoint::to_string(points_array, min_frame);
	[[assume(!str.empty())]];

	// copy to the clipboard.
	if (!W32::set_clipboard_text(str)) {
		// output faiure message.
		logging::warn(L"Failed to copy to the clipboard.");
		return;
	}

	// output an information message.
	{
		size_t N = 0;
		for (auto const& points : points_array) N += points.size();
		[[assume(N >= 2)]];
		constexpr std::wstring_view
			pat = L"Copied %d points of %d object(s) to clipboard.";
		constexpr size_t len_num = std::wstring_view{ L"-2147483648" }.size();
		wchar_t buf[std::bit_ceil(pat.size() + 2 * (len_num - 2) + 1)];
		auto const len = ::swprintf_s(buf, pat.data(),
			static_cast<int>(N), static_cast<int>(targets.size()));
		logging::info(buf);
	}
}

void paste_midpoints(EDIT_SECTION* edit, int origin_frame)
{
	// determine the target object.
	// get the selected objects.
	auto targets = get_selected_objects(edit);
	if (targets.empty()) {
		// output an information message.
		logging::info(L"No objects selected so no operation performed.");
		return;
	}

	// sort by layer and frame.
	std::sort(targets.begin(), targets.end(), [](auto const& p1, auto const& p2) -> bool {
		auto const& pos1 = p1.second;
		auto const& pos2 = p2.second;
		return pos1.layer < pos2.layer ||
			(pos1.layer == pos2.layer && pos1.start < pos2.start);
	});

	// find the left-most frame.
	if (origin_frame < 0) {
		origin_frame = edit->info->frame_max;
		for (auto const& [_, pos] : targets)
			origin_frame = std::min(origin_frame, pos.start);
	}

	// get the midpoints from the clipboard.
	auto const points_array = midpoint::from_string(W32::get_clipboard_text());
	if (points_array.empty()) {
		// output faiure message.
		logging::warn(L"Invalid clipboard format.");
		return;
	}

	// paste the midpoints to each object.
	int add_objects = 0, added_count = 0;
	size_t idx_src = 0;
	for (auto const& [obj, pos] : targets) {
		auto const midpoints = std::set<int>{ std::from_range, find_midpoints(edit, obj) };
		// note that midpoints.back() is one frame beyond the end, but has no effect to below.

		bool added = false;
		for (auto const& pt : points_array[idx_src]) {
			int const midpt = pt + origin_frame;
			if (midpt < pos.start) continue;
			else if (midpt >= pos.end) break;
			else if (!midpoints.contains(midpt) &&
				edit->create_object_section(obj, midpt)) {
				added_count++;
				added = true;
			}
		}
		if (added) add_objects++;
		idx_src = (idx_src + 1) % points_array.size();
	}

	// output an information message.
	if (added_count > 0) {
		constexpr std::wstring_view
			pat = L"Pasted %d midpoint(s) to %d object(s).";
		constexpr size_t len_num = std::wstring_view{ L"-2147483648" }.size();
		wchar_t buf[std::bit_ceil(pat.size() + 2 * (len_num - 2) + 1)];
		auto const len = ::swprintf_s(buf, pat.data(), added_count, add_objects);
		logging::info(buf);
	}
	else logging::info(L"No midpoints pasted.");
}


////////////////////////////////
// layer operations.
////////////////////////////////
void toggle_layer_enable(EDIT_SECTION* edit)
{
	auto targets = std::map<int, bool>{ std::from_range,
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


////////////////////////////////
// define menu items.
////////////////////////////////
constexpr tl_walkaround2::Commands::command edit_menu_items_arr[] = {
#define sub(name) PLUGIN_NAME L"\\" name
	{ sub(L"左の中間点(レイヤー)"), [](EDIT_SECTION* edit)
	{
		move_layer_core(edit, false, true);
	}
	},
	{ sub(L"右の中間点(レイヤー)"), [](EDIT_SECTION* edit)
	{
		move_layer_core(edit, true, true);
	}
	},
	{ sub(L"左の境界(レイヤー)"), [](EDIT_SECTION* edit)
	{
		move_layer_core(edit, false, false);
	}
	},
	{ sub(L"右の境界(レイヤー)"), [](EDIT_SECTION* edit)
	{
		move_layer_core(edit, true, false);
	}
	},
	{ sub(L"左の中間点(シーン)"), [](EDIT_SECTION* edit)
	{
		move_scene_core(edit, false, true);
	}
	},
	{ sub(L"右の中間点(シーン)"), [](EDIT_SECTION* edit)
	{
		move_scene_core(edit, true, true);
	}
	},
	{ sub(L"左の境界(シーン)"), [](EDIT_SECTION* edit)
	{
		move_scene_core(edit, false, false);
	}
	},
	{ sub(L"右の境界(シーン)"), [](EDIT_SECTION* edit)
	{
		move_scene_core(edit, true, false);
	}
	},
	{ sub(L"左のマーク"), [](EDIT_SECTION* edit)
	{
		move_to_mark(edit, false);
	}
	},
	{ sub(L"右のマーク"), [](EDIT_SECTION* edit)
	{
		move_to_mark(edit, true);
	}
	},
	{ sub(L"マークへ移動 (1)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 0); } },
	{ sub(L"マークへ移動 (2)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 1); } },
	{ sub(L"マークへ移動 (3)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 2); } },
	{ sub(L"マークへ移動 (4)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 3); } },
	{ sub(L"マークへ移動 (5)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 4); } },
	{ sub(L"マークへ移動 (6)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 5); } },
	{ sub(L"マークへ移動 (7)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 6); } },
	{ sub(L"マークへ移動 (8)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 7); } },
	{ sub(L"マークへ移動 (9)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 8); } },
	{ sub(L"マークへ移動 (10)"), [](EDIT_SECTION* edit) { move_to_mark_absolute(edit, 9); } },
	{ sub(L"左へ1ページ移動"), [](EDIT_SECTION* edit)
	{
		move_per_page(edit, -1.0);
	}
	},
	{ sub(L"右へ1ページ移動"), [](EDIT_SECTION* edit)
	{
		move_per_page(edit, +1.0);
	}
	},
	{ sub(L"左へ一定量移動"), [](EDIT_SECTION* edit)
	{
		move_per_page(edit, -settings.search.page_rate);
	}
	},
	{ sub(L"右へ一定量移動"), [](EDIT_SECTION* edit)
	{
		move_per_page(edit, +settings.search.page_rate);
	}
	},
	{ sub(L"選択オブジェクトへ移動"), [](EDIT_SECTION* edit)
	{
		move_to_focused(edit, true, true);
	}
	},
	{ sub(L"選択オブジェクトへ移動(フレームのみ)"), [](EDIT_SECTION* edit)
	{
		move_to_focused(edit, false, true);
	}
	},
	{ sub(L"選択オブジェクトへ移動(レイヤーのみ)"), [](EDIT_SECTION* edit)
	{
		move_to_focused(edit, true, false);
	}
	},
	{ sub(L"タイムラインの中央へ移動"), &move_to_timeline_center },

	{ sub(L"左のマークへスクロール"), [](EDIT_SECTION* edit)
	{
		scroll_to_mark(edit, false);
	}
	},
	{ sub(L"右のマークへスクロール"), [](EDIT_SECTION* edit)
	{
		scroll_to_mark(edit, true);
	}
	},
	{ sub(L"マークへスクロール (1)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 0); } },
	{ sub(L"マークへスクロール (2)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 1); } },
	{ sub(L"マークへスクロール (3)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 2); } },
	{ sub(L"マークへスクロール (4)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 3); } },
	{ sub(L"マークへスクロール (5)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 4); } },
	{ sub(L"マークへスクロール (6)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 5); } },
	{ sub(L"マークへスクロール (7)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 6); } },
	{ sub(L"マークへスクロール (8)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 7); } },
	{ sub(L"マークへスクロール (9)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 8); } },
	{ sub(L"マークへスクロール (10)"), [](EDIT_SECTION* edit) { scroll_to_mark_absolute(edit, 9); } },
	{ sub(L"左へ1ページスクロール"), [](EDIT_SECTION* edit)
	{
		scroll_horiz_per_page(edit, -1.0);
	}
	},
	{ sub(L"右へ1ページスクロール"), [](EDIT_SECTION* edit)
	{
		scroll_horiz_per_page(edit, +1.0);
	}
	},
	{ sub(L"左へ一定量スクロール"), [](EDIT_SECTION* edit)
	{
		scroll_horiz_per_page(edit, -settings.search.page_rate);
	}
	},
	{ sub(L"右へ一定量スクロール"), [](EDIT_SECTION* edit)
	{
		scroll_horiz_per_page(edit, +settings.search.page_rate);
	}
	},
	{ sub(L"先頭へスクロール"), [](EDIT_SECTION* edit)
	{
		scroll_horiz_to_start_end(edit, true);
	}
	},
	{ sub(L"最後へスクロール"), [](EDIT_SECTION* edit)
	{
		scroll_horiz_to_start_end(edit, false);
	}
	},
	{ sub(L"カーソル位置へスクロール"), &scroll_horiz_to_cursor },
	{ sub(L"選択オブジェクトへスクロール"), &scroll_to_focused },

	{ sub(L"上へスクロール"), [](EDIT_SECTION* edit)
	{
		edit->set_display_layer_frame(
			edit->info->display_layer_start - 1,
			edit->info->display_frame_start);
	}
	},
	{ sub(L"下へスクロール"), [](EDIT_SECTION* edit)
	{
		edit->set_display_layer_frame(
			edit->info->display_layer_start + 1,
			edit->info->display_frame_start);
	}
	},
	{ sub(L"上へ1ページスクロール"), [](EDIT_SECTION* edit)
	{
		edit->set_display_layer_frame(
			edit->info->display_layer_start - edit->info->display_layer_num,
			edit->info->display_frame_start);
	}
	},
	{ sub(L"下へ1ページスクロール"), [](EDIT_SECTION* edit)
	{
		edit->set_display_layer_frame(
			edit->info->display_layer_start + edit->info->display_layer_num,
			edit->info->display_frame_start);
	}
	},
	{ sub(L"最上端へスクロール"), [](EDIT_SECTION* edit)
	{
		scroll_vert_to_top_bottom(edit, true);
	}
	},
	{ sub(L"最下端へスクロール"), [](EDIT_SECTION* edit)
	{
		scroll_vert_to_top_bottom(edit, false);
	}
	},
	{ sub(L"選択レイヤーへスクロール"), &scroll_vert_to_selected },

	{ sub(L"上のオブジェクトを選択"), [](EDIT_SECTION* edit)
	{
		focus_left_right_object(edit, false);
	}
	},
	{ sub(L"下のオブジェクトを選択"), [](EDIT_SECTION* edit)
	{
		focus_left_right_object(edit, true);
	}
	},
	{ sub(L"オブジェクトの選択を解除"), [](EDIT_SECTION* edit)
	{
		edit->set_focus_object(nullptr);
	}
	},

	{ sub(L"上のレイヤーを選択"), [](EDIT_SECTION* edit)
	{
		edit->set_cursor_layer_frame(edit->info->layer - 1, edit->info->frame);
	}
	},
	{ sub(L"下のレイヤーを選択"), [](EDIT_SECTION* edit)
	{
		edit->set_cursor_layer_frame(edit->info->layer + 1, edit->info->frame);
	}
	},

	{ sub(L"左の小節線へ移動(BPM)"), [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, 1, 1, true, false);
	}
	},
	{ sub(L"右の小節線へ移動(BPM)"), [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, 1, 1, true, true);
	}
	},
	{ sub(L"左の拍数線へ移動(BPM)"), [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, 1, 1, false, false);
	}
	},
	{ sub(L"右の拍数線へ移動(BPM)"), [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, 1, 1, false, true);
	}
	},
	{ sub(L"左に1/N拍移動(BPM)"), [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, settings.search.bpm_grid_div, 1, false, false);
	}
	},
	{ sub(L"右に1/N拍移動(BPM)"), [](EDIT_SECTION* edit)
	{
		move_to_bpm_grid(edit, settings.search.bpm_grid_div, 1, false, true);
	}
	},
	{ sub(L"左にグリッド基準線を移動(BPM)"), [](EDIT_SECTION* edit)
	{
		shift_bpm_grid_offset(edit, -1);
	}
	},
	{ sub(L"右にグリッド基準線を移動(BPM)"), [](EDIT_SECTION* edit)
	{
		shift_bpm_grid_offset(edit, +1);
	}
	},
	{ sub(L"グリッド基準線を現在フレームに(BPM)"), [](EDIT_SECTION* edit)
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
	{ sub(L"最寄りの小節線を現在フレームに(BPM)"), &shift_bpm_grid_nearest_measure_to_cursor },

	// object moving menu items.
	{ sub(L"左に選択オブジェクトを詰める"), [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Left);
	}
	},
	{ sub(L"右に選択オブジェクトを詰める"), [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Right);
	}
	},
	{ sub(L"上に選択オブジェクトを移動"), [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Up);
	}
	},
	{ sub(L"下に選択オブジェクトを移動"), [](EDIT_SECTION* edit)
	{
		move_selected_objects(edit, Direction::Down);
	}
	},

	// object stretching menu items.
	{ sub(L"選択オブジェクトの始点を伸ばす"), [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, false);
	}
	},
	{ sub(L"選択オブジェクトの終点を伸ばす"), [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, true);
	}
	},
	{ sub(L"選択オブジェクトの始点を現在フレームに伸ばす"), [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, false, edit->info->frame);
	}
	},
	{ sub(L"選択オブジェクトの終点を現在フレームに伸ばす"), [](EDIT_SECTION* edit)
	{
		stretch_selected_objects(edit, true, edit->info->frame);
	}
	},

	// midpoint deletion menu items.
	{ sub(L"範囲内の中間点を全て削除"), [](EDIT_SECTION* edit)
	{
		delete_midpoints(edit, midpoint::range::selection, edit->info->frame);
	}
	},
	{ sub(L"左側の中間点を全て削除"), [](EDIT_SECTION* edit)
	{
		delete_midpoints(edit, midpoint::range::backward, edit->info->frame);
	}
	},
	{ sub(L"右側の中間点を全て削除"), [](EDIT_SECTION* edit)
	{
		delete_midpoints(edit, midpoint::range::forward, edit->info->frame);
	}
	},

	// midpoint copy / paste menu items.
	{ sub(L"中間点をコピー"), [](void*)
	{
		edit_handle->call_read_section(&copy_midpoints);
	}
	},
	{ sub(L"中間点貼り付け"), [](EDIT_SECTION* edit)
	{
		paste_midpoints(edit, -1);
	}
	},
	{ sub(L"現在フレームから中間点貼り付け"), [](EDIT_SECTION* edit)
	{
		paste_midpoints(edit, edit->info->frame);
	}
	},

	// object duplication menu items.
	{ sub(L"オブジェクトを右へ複製"), &duplicate_object_to_right },

	// layer operations menu items.
	{ sub(L"選択オブジェクトのレイヤーを表示/非表示"), &toggle_layer_enable },

	// anonymous mark shortcut.
	{ sub(L"無名マークを追加/削除"), &toggle_unnamed_mark },

	// cursor undo menu items.
	{ sub(L"カーソル位置を元に戻す"), &tl_walkaround2::Commands::cursor_undo::undo },
	{ sub(L"カーソル位置をやり直す"), &tl_walkaround2::Commands::cursor_undo::redo },

#undef sub
};
constexpr tl_walkaround2::Commands::command obj_menu_items_arr[] = {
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

	// midpoint deletion menu items.
	{ L"中間点を全て削除", [](EDIT_SECTION* edit)
	{
		delete_midpoints(edit, midpoint::range::selection, edit->info->frame);
	}
	},
	{ L"左側の中間点を全て削除", [](EDIT_SECTION* edit)
	{
		int layer, frame;
		edit->get_mouse_layer_frame(&layer, &frame);
		delete_midpoints(edit, midpoint::range::backward, frame);
	}
	},
	{ L"右側の中間点を全て削除", [](EDIT_SECTION* edit)
	{
		int layer, frame;
		edit->get_mouse_layer_frame(&layer, &frame);
		delete_midpoints(edit, midpoint::range::forward, frame);
	}
	},

	// midpoint copy / paste menu items.
	{ L"中間点をコピー", [](void*)
	{
		edit_handle->call_read_section(&copy_midpoints);
	}
	},
	{ L"中間点貼り付け", [](EDIT_SECTION* edit)
	{
		paste_midpoints(edit, -1);
	}
	},
	{ L"ここから中間点貼り付け", [](EDIT_SECTION* edit)
	{
		int layer, frame;
		edit->get_mouse_layer_frame(&layer, &frame);
		paste_midpoints(edit, frame);
	}
	},

	// object duplication menu items.
	{ L"オブジェクトを右へ複製", &duplicate_object_to_right },

	// layer operations menu items.
	{ L"選択オブジェクトのレイヤーを表示/非表示", &toggle_layer_enable },
};

ANON_NS_E

////////////////////////////////
// exports.
////////////////////////////////

const std::span<const tl_walkaround2::Commands::command>
	tl_walkaround2::Commands::edit_menu_items{ edit_menu_items_arr },
	tl_walkaround2::Commands::obj_menu_items {obj_menu_items_arr };

void tl_walkaround2::Commands::follow_focus(bool layer, bool scroll_time, bool scroll_layer)
{
	if (!layer && !scroll_time && !scroll_layer) return;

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
	std::tuple<int, int, bool, bool> scroll_pos{ curr_info.display_layer_start, curr_info.display_frame_start, false, false };
	if (layer) {
		// selected layer.
		if (curr_info.layer != target.layer) select_layer = target.layer;
	}
	if (scroll_time || scroll_layer) {
		scroll_pos = calc_scroll_pos(curr_info, target);
		if (!scroll_time) {
			std::get<1>(scroll_pos) = curr_info.display_frame_start;
			std::get<3>(scroll_pos) = false;
		}
		if (!scroll_layer) {
			std::get<0>(scroll_pos) = curr_info.display_layer_start;
			std::get<2>(scroll_pos) = false;
		}
	}
	if (select_layer == curr_info.layer && !std::get<2>(scroll_pos) && !std::get<3>(scroll_pos)) return;

	// cannot skip the edit_section.
	// as call_edit_section() cannot be called within this callback, post a window message callback to call it.
	struct data {
		int select_layer;
		decltype(scroll_pos) scroll_pos;
	};
	auto data_ptr = std::make_unique<data>(select_layer, scroll_pos);
	tl_walkaround2::plugin_window.post_callback([](auto pointer) static
	{
		std::unique_ptr<data> ptr{ reinterpret_cast<data*>(pointer) };
		edit_handle->call_edit_section_param(ptr.get(), [](void* pointer, EDIT_SECTION* edit) static
		{
			auto const& ptr = reinterpret_cast<data*>(pointer);
			if (ptr->select_layer != edit->info->layer)
				edit->set_cursor_layer_frame(ptr->select_layer, edit->info->frame);
			if (std::get<2>(ptr->scroll_pos) || std::get<3>(ptr->scroll_pos))
				edit->set_display_layer_frame(std::get<0>(ptr->scroll_pos), std::get<1>(ptr->scroll_pos));
		});
	}, reinterpret_cast<uintptr_t>(data_ptr.release()));
}

void tl_walkaround2::Commands::cursor_undo::on_load_project()
{
	// clear the queue.
	queues.clear();
	logging::verbose(L"Cursor undo buffer cleared.");
}

void tl_walkaround2::Commands::cursor_undo::on_scene_changed()
{
	// prepare the undo history for this scene, if not created yet.
	auto const info = get_edit_info();
	queues.set_key(info.scene_id, info.frame);
	queues.reset_cooltime();
}

void tl_walkaround2::Commands::cursor_undo::on_frame_changed()
{
	// suppress polling for a certain amount of time.
	if (queues.check_cooltime()) return;

	// update the history.
	if (auto* queue = queues.current(); queue != nullptr)
		queue->check_forward(get_edit_info().frame);
}

void tl_walkaround2::Commands::cursor_undo::on_update_object()
{
	if (auto* queue = queues.current(); queue != nullptr) {
		queue->check_forward(get_edit_info().frame);
		queues.reset_cooltime();
	}
}

void tl_walkaround2::Commands::cursor_undo::undo(EDIT_SECTION* edit)
{
	if (auto* queue = queues.current(); queue != nullptr) {
		if (queue->size() <= 1) return;
		queue->check_forward(get_edit_info().frame); // push the current as a redo target.
		move_frame_wrap(edit, edit->info->layer, queue->backward());
		queues.reset_cooltime();
	}
}

void tl_walkaround2::Commands::cursor_undo::redo(EDIT_SECTION* edit)
{
	if (auto* queue = queues.current(); queue != nullptr) {
		queue->check_forward(edit->info->frame);
		if (int next_frame; queue->repush(next_frame)) {
			move_frame_wrap(edit, edit->info->layer, next_frame);
			queues.reset_cooltime();
		}
	}
}
