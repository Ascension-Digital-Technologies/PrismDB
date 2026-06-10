#include "query/simd.hpp"
#include "runtime/asm.hpp"

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386) || defined(_M_IX86)
  #include <immintrin.h>
#endif

namespace prism {

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386) || defined(_M_IX86)
bool filter_numeric_avx2(const std::vector<uint64_t>& row_ids,
                         const std::vector<double>& values,
                         NumericPredicateOp op,
                         double rhs,
                         std::vector<uint64_t>& out,
                         uint64_t& chunks,
                         uint64_t& tail) {
#if defined(__AVX2__)
  constexpr std::size_t lane = 4;
  const std::size_t n = values.size();
  const __m256d rhs_vec = _mm256_set1_pd(rhs);
  std::size_t i = 0;
  for (; i + lane <= n; i += lane) {
    const auto pf = i + prism::asmopt::scan_prefetch_distance();
    if (pf < n) {
      prism::asmopt::prefetch_read(values.data() + pf);
      prism::asmopt::prefetch_read(row_ids.data() + pf);
    }
    const __m256d x = _mm256_loadu_pd(values.data() + i);
    __m256d m;
    switch (op) {
      case NumericPredicateOp::Gt: m = _mm256_cmp_pd(x, rhs_vec, _CMP_GT_OQ); break;
      case NumericPredicateOp::Lt: m = _mm256_cmp_pd(x, rhs_vec, _CMP_LT_OQ); break;
      case NumericPredicateOp::Ge: m = _mm256_cmp_pd(x, rhs_vec, _CMP_GE_OQ); break;
      case NumericPredicateOp::Le: m = _mm256_cmp_pd(x, rhs_vec, _CMP_LE_OQ); break;
      case NumericPredicateOp::Eq: m = _mm256_cmp_pd(x, rhs_vec, _CMP_EQ_OQ); break;
      case NumericPredicateOp::Ne: m = _mm256_cmp_pd(x, rhs_vec, _CMP_NEQ_OQ); break;
      default: return false;
    }
    const int mask = _mm256_movemask_pd(m);
    if (mask & 1) out.push_back(row_ids[i + 0]);
    if (mask & 2) out.push_back(row_ids[i + 1]);
    if (mask & 4) out.push_back(row_ids[i + 2]);
    if (mask & 8) out.push_back(row_ids[i + 3]);
  }
  chunks = static_cast<uint64_t>(i / lane);
  tail = static_cast<uint64_t>(n - i);
  return true;
#else
  (void)row_ids; (void)values; (void)op; (void)rhs; (void)out; chunks = 0; tail = values.size(); return false;
#endif
}
#endif

}
