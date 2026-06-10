#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace prism::asmopt {

struct Capabilities {
  bool x86 = false;
  bool x64 = false;
  bool inline_asm = false;
  bool rep_movsb = false;
  bool rdtsc = false;
  bool prefetch = false;
  std::string backend = "portable-cpp";
};

const Capabilities& capabilities();
std::string status();

uint64_t read_cycles();
void prefetch_read(const void* p) noexcept;
void copy_bytes(void* dst, const void* src, std::size_t n) noexcept;
std::size_t scan_prefetch_distance() noexcept;

}
