#include "query/simd.hpp"
#include <sstream>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  #include <intrin.h>
#elif defined(__GNUC__) || defined(__clang__)
  #if defined(__x86_64__) || defined(__i386__)
    #include <cpuid.h>
  #endif
#endif

namespace prism {

NumericPredicateOp parse_numeric_op(const std::string& op) {
  if (op == "==") return NumericPredicateOp::Eq;
  if (op == "!=") return NumericPredicateOp::Ne;
  if (op == ">") return NumericPredicateOp::Gt;
  if (op == "<") return NumericPredicateOp::Lt;
  if (op == ">=") return NumericPredicateOp::Ge;
  if (op == "<=") return NumericPredicateOp::Le;
  return NumericPredicateOp::Invalid;
}

const char* numeric_op_name(NumericPredicateOp op) {
  switch (op) {
    case NumericPredicateOp::Eq: return "==";
    case NumericPredicateOp::Ne: return "!=";
    case NumericPredicateOp::Gt: return ">";
    case NumericPredicateOp::Lt: return "<";
    case NumericPredicateOp::Ge: return ">=";
    case NumericPredicateOp::Le: return "<=";
    default: return "invalid";
  }
}

namespace {

static SimdCapabilities detect_caps() {
  SimdCapabilities caps;
#if defined(_WIN32) || defined(_WIN64)
  caps.sse2 = true;
  caps.best_backend = "sse2-scalar-fallback";
#else
  #if defined(__x86_64__) || defined(__i386__)
    caps.sse2 = true;
    unsigned int a = 0, b = 0, c = 0, d = 0;
    #if defined(__GNUC__) || defined(__clang__)
      __cpuid_count(7, 0, a, b, c, d);
      caps.avx2 = (b & (1u << 5)) != 0;
      caps.avx512f = (b & (1u << 16)) != 0;
    #endif
  #endif
  if (caps.avx512f) caps.best_backend = "avx512-detected-avx2-path";
  else if (caps.avx2) caps.best_backend = "avx2";
  else if (caps.sse2) caps.best_backend = "sse2-scalar-fallback";
  else caps.best_backend = "scalar";
#endif
  return caps;
}

}

const SimdCapabilities& simd_capabilities() {
  static const SimdCapabilities caps = detect_caps();
  return caps;
}

std::string simd_status_string() {
  const auto& c = simd_capabilities();
  std::ostringstream out;
  out << "simd capabilities backend=" << c.best_backend
      << " sse2=" << (c.sse2 ? "true" : "false")
      << " avx2=" << (c.avx2 ? "true" : "false")
      << " avx512f=" << (c.avx512f ? "true" : "false");
  return out.str();
}

}
