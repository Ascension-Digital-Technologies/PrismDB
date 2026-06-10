#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace prism {
enum class IoMode { Buffered, MMap, Direct, PRead, Sequential };

struct IoRuntimeStats {
  uint64_t buffered_scans = 0;
  uint64_t mmap_scans = 0;
  uint64_t direct_scans = 0;
  uint64_t pread_scans = 0;
  uint64_t sequential_scans = 0;
  uint64_t scan_bytes = 0;
  uint64_t scan_calls = 0;
  uint64_t fallbacks = 0;
};

class IoRuntime {
public:
  static IoMode mode();
  static std::string mode_name();
  static std::string set_mode(const std::string& mode);
  static std::vector<uint8_t> read_file(const std::filesystem::path& path, IoMode forced = mode());
  static std::string status();
  static std::string benchmark(const std::filesystem::path& root);
  static IoRuntimeStats stats();
};
}
