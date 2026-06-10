#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <thread>
#include "runtime/workers.hpp"
#include <type_traits>
#include <utility>
#include <vector>

namespace prism {
struct TileRange { std::size_t begin = 0; std::size_t end = 0; };

struct TileRuntimeStats {
  unsigned workers = 1;
  std::size_t scan_threshold = 4096;
  std::size_t emit_threshold = 4096;
  std::size_t ranges = 1;
};

struct alignas(64) PaddedAtomicCounter {
  std::atomic<std::uint64_t> value{0};
};

class TileRuntime {
public:
  static unsigned workers();
  static std::size_t scan_threshold();
  static std::size_t emit_threshold();
  static std::size_t min_rows_per_tile();
  static std::vector<TileRange> ranges(std::size_t size, std::size_t minimum_per_tile = min_rows_per_tile());
  static TileRuntimeStats stats(std::size_t size = 0);

  template<class Fn>
  static void parallel_for_ranges(std::size_t size, Fn&& fn, std::size_t minimum_per_tile = min_rows_per_tile()) {
    auto parts = ranges(size, minimum_per_tile);
    if (parts.empty()) return;
    if (parts.size() <= 1 || workers() <= 1) {
      fn(parts.front().begin, parts.front().end);
      return;
    }
    std::vector<std::pair<std::size_t, std::size_t>> work;
    work.reserve(parts.size());
    for (auto part : parts) work.push_back({part.begin, part.end});
    WorkerPool::global().parallel_for_ranges(work, std::forward<Fn>(fn));
  }

  template<class T, class Predicate>
  static std::vector<T> filter(const std::vector<T>& input, Predicate&& predicate, std::size_t threshold = scan_threshold()) {
    if (input.size() < threshold || workers() <= 1) {
      std::vector<T> out;
      out.reserve(input.size());
      for (const auto& item : input) if (predicate(item)) out.push_back(item);
      return out;
    }
    auto parts = ranges(input.size());
    std::vector<std::vector<T>> locals(parts.size());
    std::vector<std::pair<std::size_t, std::size_t>> work;
    work.reserve(parts.size());
    for (auto part : parts) work.push_back({part.begin, part.end});
    WorkerPool::global().parallel_for_ranges(work, [&](std::size_t begin, std::size_t end) {
      std::size_t local_index = 0;
      for (; local_index < parts.size(); ++local_index) if (parts[local_index].begin == begin && parts[local_index].end == end) break;
      auto& local = locals[local_index];
      local.reserve(end - begin);
      for (std::size_t i = begin; i < end; ++i) if (predicate(input[i])) local.push_back(input[i]);
    });
    std::size_t total = 0;
    for (const auto& local : locals) total += local.size();
    std::vector<T> out;
    out.reserve(total);
    for (auto& local : locals) out.insert(out.end(), std::make_move_iterator(local.begin()), std::make_move_iterator(local.end()));
    return out;
  }

  template<class T, class Mapper>
  static auto map(const std::vector<T>& input, Mapper&& mapper, std::size_t threshold = emit_threshold()) {
    using Out = std::invoke_result_t<Mapper, const T&>;
    std::vector<Out> out;
    out.resize(input.size());
    if (input.empty()) return out;
    if (input.size() < threshold || workers() <= 1) {
      for (std::size_t i = 0; i < input.size(); ++i) out[i] = mapper(input[i]);
      return out;
    }
    parallel_for_ranges(input.size(), [&](std::size_t begin, std::size_t end) {
      for (std::size_t i = begin; i < end; ++i) out[i] = mapper(input[i]);
    });
    return out;
  }
};
}
