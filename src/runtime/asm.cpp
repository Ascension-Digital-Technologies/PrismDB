#include "runtime/asm.hpp"
#include <cstring>
#include <sstream>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  #include <intrin.h>
#endif

namespace prism::asmopt {
namespace {
constexpr bool is_x86_build() {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386) || defined(_M_IX86)
  return true;
#else
  return false;
#endif
}
constexpr bool is_x64_build() {
#if defined(__x86_64__) || defined(_M_X64)
  return true;
#else
  return false;
#endif
}
constexpr bool has_inline_asm() {
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386))
  return true;
#else
  return false;
#endif
}

Capabilities detect() {
  Capabilities c;
  c.x86 = is_x86_build();
  c.x64 = is_x64_build();
  c.inline_asm = has_inline_asm();
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386))
  c.rep_movsb = true;
  c.rdtsc = true;
  c.prefetch = true;
  c.backend = "x86-inline-asm-rep-movsb-rdtsc-prefetch";
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  c.rdtsc = true;
  c.prefetch = true;
  c.backend = "msvc-intrinsics-rdtsc-prefetch-memcpy";
#else
  c.backend = "portable-cpp-memcpy";
#endif
  return c;
}
}

const Capabilities& capabilities() {
  static const Capabilities c = detect();
  return c;
}

std::string status() {
  const auto& c = capabilities();
  std::ostringstream out;
  out << "asmopt backend=" << c.backend
      << " x86=" << (c.x86 ? "true" : "false")
      << " x64=" << (c.x64 ? "true" : "false")
      << " inline_asm=" << (c.inline_asm ? "true" : "false")
      << " rep_movsb=" << (c.rep_movsb ? "true" : "false")
      << " rdtsc=" << (c.rdtsc ? "true" : "false")
      << " prefetch=" << (c.prefetch ? "true" : "false")
      << " prefetch_distance=" << scan_prefetch_distance();
  return out.str();
}

uint64_t read_cycles() {
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386))
  uint32_t lo = 0, hi = 0;
  asm volatile("rdtsc" : "=a"(lo), "=d"(hi));
  return (static_cast<uint64_t>(hi) << 32) | lo;
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  return __rdtsc();
#else
  return 0;
#endif
}

void prefetch_read(const void* p) noexcept {
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386))
  asm volatile("prefetcht0 (%0)" :: "r"(p));
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  _mm_prefetch(reinterpret_cast<const char*>(p), _MM_HINT_T0);
#else
  (void)p;
#endif
}

void copy_bytes(void* dst, const void* src, std::size_t n) noexcept {
#if (defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)
  if (n >= 64) {
    void* d = dst;
    const void* s = src;
    std::size_t count = n;
    asm volatile("rep movsb"
                 : "+D"(d), "+S"(s), "+c"(count)
                 :
                 : "memory");
    return;
  }
#endif
  std::memcpy(dst, src, n);
}

std::size_t scan_prefetch_distance() noexcept { return 64; }

}
