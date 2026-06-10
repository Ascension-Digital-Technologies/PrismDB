#include "runtime/write_pipeline.hpp"
#include "record/codec.hpp"
#include "runtime/tile.hpp"
#include "runtime/workers.hpp"

namespace prism {
EncodedWriteBatch WritePipeline::encode_rows(const TableSchema& schema, const std::vector<Row>& rows) {
  EncodedWriteBatch batch;
  batch.payloads.resize(rows.size());
  batch.stats.rows = static_cast<uint64_t>(rows.size());
  if (rows.empty()) return batch;

  const auto ranges = TileRuntime::ranges(rows.size());
  batch.stats.encode_tiles = static_cast<uint64_t>(ranges.size());
  std::vector<uint64_t> local_bytes(ranges.size(), 0);

  if (ranges.size() <= 1 || TileRuntime::workers() <= 1) {
    for (std::size_t i = 0; i < rows.size(); ++i) {
      auto payload = Codec::encode(schema, rows[i]);
      local_bytes[0] += static_cast<uint64_t>(payload.size());
      batch.payloads[i] = std::move(payload);
    }
  } else {
    std::vector<std::pair<std::size_t, std::size_t>> work;
    work.reserve(ranges.size());
    for (const auto& range : ranges) work.push_back({range.begin, range.end});
    WorkerPool::global().parallel_for_ranges(work, [&](std::size_t begin, std::size_t end) {
      std::size_t r = 0;
      for (; r < ranges.size(); ++r) if (ranges[r].begin == begin && ranges[r].end == end) break;
      uint64_t bytes = 0;
      for (std::size_t i = begin; i < end; ++i) {
        auto payload = Codec::encode(schema, rows[i]);
        bytes += static_cast<uint64_t>(payload.size());
        batch.payloads[i] = std::move(payload);
      }
      local_bytes[r] = bytes;
    });
  }

  uint64_t bytes = 0;
  for (const auto local : local_bytes) bytes += local;
  batch.stats.encoded_bytes = bytes;
  return batch;
}
}
