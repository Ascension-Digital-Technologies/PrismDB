#pragma once
#include "record/value.hpp"
#include "schema/schema.hpp"
#include <cstdint>
#include <vector>

namespace prism {
struct alignas(64) WritePipelineStats {
  uint64_t rows = 0;
  uint64_t encoded_bytes = 0;
  uint64_t encode_tiles = 0;
  uint64_t wal_records = 0;
  uint64_t table_rows = 0;
  uint64_t index_entries = 0;
};

struct EncodedWriteBatch {
  std::vector<std::vector<uint8_t>> payloads;
  WritePipelineStats stats;
};

class WritePipeline {
public:
  static EncodedWriteBatch encode_rows(const TableSchema& schema, const std::vector<Row>& rows);
};
}
