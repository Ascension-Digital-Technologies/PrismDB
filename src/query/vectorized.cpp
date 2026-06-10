#include "query/vectorized.hpp"
#include "query/simd.hpp"
#include "runtime/asm.hpp"
#include <algorithm>

namespace prism {
namespace {
inline bool cmp_scalar(double a, NumericPredicateOp op, double b) {
  switch (op) {
    case NumericPredicateOp::Eq: return a == b;
    case NumericPredicateOp::Ne: return a != b;
    case NumericPredicateOp::Gt: return a > b;
    case NumericPredicateOp::Lt: return a < b;
    case NumericPredicateOp::Ge: return a >= b;
    case NumericPredicateOp::Le: return a <= b;
    default: return false;
  }
}

inline bool value_to_double(const Value& value, double& out) {
  if (const auto* v = std::get_if<int64_t>(&value)) { out = static_cast<double>(*v); return true; }
  if (const auto* v = std::get_if<double>(&value)) { out = *v; return true; }
  if (const auto* v = std::get_if<bool>(&value)) { out = *v ? 1.0 : 0.0; return true; }
  return false;
}

inline void filter_scalar_unrolled(const std::vector<uint64_t>& row_ids,
                                   const std::vector<double>& values,
                                   NumericPredicateOp op,
                                   double rhs,
                                   std::vector<uint64_t>& out,
                                   uint64_t& chunks,
                                   uint64_t& tail) {
  constexpr std::size_t chunk = 8;
  const auto n = values.size();
  std::size_t i = 0;
  for (; i + chunk <= n; i += chunk) {
    const auto pf = i + asmopt::scan_prefetch_distance();
    if (pf < n) {
      asmopt::prefetch_read(values.data() + pf);
      asmopt::prefetch_read(row_ids.data() + pf);
    }
    if (cmp_scalar(values[i + 0], op, rhs)) out.push_back(row_ids[i + 0]);
    if (cmp_scalar(values[i + 1], op, rhs)) out.push_back(row_ids[i + 1]);
    if (cmp_scalar(values[i + 2], op, rhs)) out.push_back(row_ids[i + 2]);
    if (cmp_scalar(values[i + 3], op, rhs)) out.push_back(row_ids[i + 3]);
    if (cmp_scalar(values[i + 4], op, rhs)) out.push_back(row_ids[i + 4]);
    if (cmp_scalar(values[i + 5], op, rhs)) out.push_back(row_ids[i + 5]);
    if (cmp_scalar(values[i + 6], op, rhs)) out.push_back(row_ids[i + 6]);
    if (cmp_scalar(values[i + 7], op, rhs)) out.push_back(row_ids[i + 7]);
  }
  chunks = static_cast<uint64_t>(i / chunk);
  tail = static_cast<uint64_t>(n - i);
  for (; i < n; ++i) {
    if (cmp_scalar(values[i], op, rhs)) out.push_back(row_ids[i]);
  }
}
}

std::vector<Row> VectorizedProjector::project_columns(const std::vector<Row>& rows,
                                                      const std::vector<size_t>& column_indexes,
                                                      VectorizedScanStats* stats) {
  std::vector<Row> out;
  out.reserve(rows.size());
  constexpr std::size_t batch = 1024;
  uint64_t batches = 0;
  for (std::size_t base = 0; base < rows.size(); base += batch) {
    ++batches;
    const auto end = std::min(rows.size(), base + batch);
    for (std::size_t i = base; i < end; ++i) {
      Row projected;
      projected.values.reserve(column_indexes.size());
      for (auto idx : column_indexes) {
        if (idx < rows[i].values.size()) projected.values.push_back(rows[i].values[idx]);
        else projected.values.push_back(std::monostate{});
      }
      out.push_back(std::move(projected));
    }
  }
  if (stats) {
    stats->projection_fetch_rows = static_cast<uint64_t>(rows.size());
    stats->projection_batches = batches;
    stats->result_chunks = out.empty() ? 0 : (static_cast<uint64_t>(out.size()) + stats->scan_batch_size - 1) / stats->scan_batch_size;
    if (stats->mode == "idle") stats->mode = "vectorized-projection";
  }
  return out;
}

VectorizedAggregateResult VectorizedAggregator::numeric_summary(const std::vector<Value>& values,
                                                                VectorizedScanStats* stats) {
  VectorizedAggregateResult result;
  result.rows_seen = static_cast<uint64_t>(values.size());
  constexpr std::size_t batch = 1024;
  uint64_t batches = 0;
  for (std::size_t base = 0; base < values.size(); base += batch) {
    ++batches;
    const auto end = std::min(values.size(), base + batch);
    for (std::size_t i = base; i < end; ++i) {
      const auto pf = i + asmopt::scan_prefetch_distance();
      if (pf < end) asmopt::prefetch_read(&values[pf]);
      double x = 0.0;
      if (!value_to_double(values[i], x)) {
        if (std::holds_alternative<std::monostate>(values[i])) ++result.null_values;
        else ++result.non_numeric_values;
        continue;
      }
      if (!result.has_value) {
        result.min = x;
        result.max = x;
        result.has_value = true;
      } else {
        result.min = std::min(result.min, x);
        result.max = std::max(result.max, x);
      }
      result.sum += x;
      ++result.numeric_values;
    }
  }
  if (stats) {
    stats->aggregate_batches = batches;
    stats->aggregate_values = result.numeric_values;
    if (stats->mode == "idle") stats->mode = "vectorized-aggregate";
  }
  return result;
}

bool VectorizedFilter::supports_operator(const std::string& op) {
  return parse_numeric_op(op) != NumericPredicateOp::Invalid;
}

std::vector<uint64_t> VectorizedFilter::filter_numeric(const std::vector<uint64_t>& row_ids,
                                                       const std::vector<double>& values,
                                                       const std::string& op_text,
                                                       double rhs,
                                                       VectorizedScanStats* stats) {
  std::vector<uint64_t> out;
  const auto n = values.size();
  out.reserve(std::min<std::size_t>(n, n / 4 + 64));
  const auto op = parse_numeric_op(op_text);

  if (stats) {
    stats->numeric_path = true;
    stats->numeric_values = static_cast<uint64_t>(n);
    stats->simd_used = false;
    stats->mode = "scalar-unrolled+asm-prefetch";
    stats->vector_chunks = 0;
    stats->scalar_tail = static_cast<uint64_t>(n);
  }

  if (op == NumericPredicateOp::Invalid || row_ids.size() != values.size()) {
    if (stats) stats->matched_rows = 0;
    return out;
  }

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386) || defined(_M_IX86)
  const auto& caps = simd_capabilities();
  if (caps.avx2 && n >= 16) {
    uint64_t chunks = 0;
    uint64_t tail = 0;
    if (filter_numeric_avx2(row_ids, values, op, rhs, out, chunks, tail)) {
      const std::size_t processed = static_cast<std::size_t>(chunks) * 4;
      for (std::size_t i = processed; i < n; ++i) {
        if (cmp_scalar(values[i], op, rhs)) out.push_back(row_ids[i]);
      }
      if (stats) {
        stats->simd_used = true;
        stats->mode = "avx2-runtime-dispatch+asm-prefetch";
        stats->vector_chunks = chunks;
        stats->scalar_tail = tail;
        stats->matched_rows = static_cast<uint64_t>(out.size());
      }
      return out;
    }
  }
#endif

  uint64_t chunks = 0;
  uint64_t tail = 0;
  filter_scalar_unrolled(row_ids, values, op, rhs, out, chunks, tail);
  if (stats) {
    stats->mode = "scalar-unrolled+asm-prefetch";
    stats->vector_chunks = chunks;
    stats->scalar_tail = tail;
    stats->matched_rows = static_cast<uint64_t>(out.size());
  }
  return out;
}

}
