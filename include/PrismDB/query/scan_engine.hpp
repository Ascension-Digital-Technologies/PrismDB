#pragma once
#include "query/vectorized.hpp"
#include <cstdint>
#include <string>

namespace prism {
struct ScanEngineStatus {
  uint64_t row_id_source_rows = 0;
  uint64_t column_decode_batches = 0;
  uint64_t predicate_batches = 0;
  uint64_t projection_fetch_rows = 0;
  uint64_t result_chunks = 0;
  uint64_t batch_size = 0;
  bool used_match_mask = false;
  bool used_simd = false;
  std::string mode = "idle";
};

class ScanEngine {
public:
  static constexpr uint64_t default_batch_size = 4096;
  static std::string status_text(const VectorizedScanStats& stats);
};
}
