/*
The MIT License (MIT)

Copyright (c) 2025-2027 sigma-axis

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#pragma once

#include <cstdint>
#include <memory>
#include <vector>
#include <map>

namespace tl_walkaround2
{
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
}
