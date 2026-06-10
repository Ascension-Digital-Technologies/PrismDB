#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace prism {

enum class NumericPredicateOp : uint8_t { Eq, Ne, Gt, Lt, Ge, Le, Invalid };

NumericPredicateOp parse_numeric_op(const std::string& op);
const char* numeric_op_name(NumericPredicateOp op);

struct SimdCapabilities {
  bool sse2 = false;
  bool avx2 = false;
  bool avx512f = false;
  std::string best_backend = "scalar";
};

const SimdCapabilities& simd_capabilities();
std::string simd_status_string();

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386) || defined(_M_IX86)
bool filter_numeric_avx2(const std::vector<uint64_t>& row_ids,
                         const std::vector<double>& values,
                         NumericPredicateOp op,
                         double rhs,
                         std::vector<uint64_t>& out,
                         uint64_t& chunks,
                         uint64_t& tail);
#endif

}
