#include "runtime/tile.hpp"
#include "runtime/tuner.hpp"
#include "runtime/env.hpp"

namespace prism {
namespace {
static std::size_t env_size(const char* name, std::size_t fallback) {
  if (auto v = getenv_string(name)) {
    try { return std::max<std::size_t>(1, std::stoull(*v)); } catch (...) { return fallback; }
  }
  return fallback;
}
}

unsigned TileRuntime::workers() {
  const auto fallback = std::max(1u, std::thread::hardware_concurrency());
  const auto configured = static_cast<unsigned>(env_size("PRISMDB_TILE_WORKERS", fallback));
  return RuntimeTuner::workers(std::max(1u, configured));
}

std::size_t TileRuntime::scan_threshold() { return RuntimeTuner::scan_threshold(env_size("PRISMDB_TILE_SCAN_THRESHOLD", 4096)); }
std::size_t TileRuntime::emit_threshold() { return RuntimeTuner::emit_threshold(env_size("PRISMDB_TILE_EMIT_THRESHOLD", 4096)); }
std::size_t TileRuntime::min_rows_per_tile() { return RuntimeTuner::min_rows_per_tile(env_size("PRISMDB_TILE_MIN_ROWS", 1024)); }

std::vector<TileRange> TileRuntime::ranges(std::size_t size, std::size_t minimum_per_tile) {
  if (size == 0) return {};
  const auto max_workers = static_cast<std::size_t>(workers());
  const auto by_minimum = std::max<std::size_t>(1, (size + minimum_per_tile - 1) / minimum_per_tile);
  const auto count = std::max<std::size_t>(1, std::min(max_workers, by_minimum));
  const auto chunk = (size + count - 1) / count;
  std::vector<TileRange> out;
  out.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    const auto begin = i * chunk;
    const auto end = std::min(size, begin + chunk);
    if (begin < end) out.push_back({begin, end});
  }
  return out;
}

TileRuntimeStats TileRuntime::stats(std::size_t size) {
  return TileRuntimeStats{workers(), scan_threshold(), emit_threshold(), ranges(size).size()};
}
}
