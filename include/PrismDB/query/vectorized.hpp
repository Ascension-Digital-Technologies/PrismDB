#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "record/value.hpp"

namespace prism {

struct VectorizedScanStats {
  uint64_t rows_seen = 0;
  uint64_t numeric_values = 0;
  uint64_t matched_rows = 0;
  uint64_t vector_chunks = 0;
  uint64_t scalar_tail = 0;
  uint64_t row_id_source_rows = 0;
  uint64_t column_decode_batches = 0;
  uint64_t predicate_batches = 0;
  uint64_t projection_fetch_rows = 0;
  uint64_t result_chunks = 0;
  uint64_t projection_batches = 0;
  uint64_t aggregate_batches = 0;
  uint64_t aggregate_values = 0;
  uint64_t scan_batch_size = 4096;
  bool match_mask_used = false;
  bool numeric_path = false;
  bool simd_used = false;
  std::string mode = "idle";
};


struct VectorizedAggregateResult {
  uint64_t rows_seen = 0;
  uint64_t numeric_values = 0;
  double sum = 0.0;
  double min = 0.0;
  double max = 0.0;
  uint64_t null_values = 0;
  uint64_t non_numeric_values = 0;
  bool has_value = false;

  double avg() const { return numeric_values == 0 ? 0.0 : sum / static_cast<double>(numeric_values); }
};

class VectorizedProjector {
public:
  static std::vector<Row> project_columns(const std::vector<Row>& rows,
                                          const std::vector<size_t>& column_indexes,
                                          VectorizedScanStats* stats = nullptr);
};

class VectorizedAggregator {
public:
  static VectorizedAggregateResult numeric_summary(const std::vector<Value>& values,
                                                   VectorizedScanStats* stats = nullptr);
};

class VectorizedFilter {
public:
  static bool supports_operator(const std::string& op);
  static std::vector<uint64_t> filter_numeric(const std::vector<uint64_t>& row_ids,
                                              const std::vector<double>& values,
                                              const std::string& op,
                                              double rhs,
                                              VectorizedScanStats* stats = nullptr);
};

}
