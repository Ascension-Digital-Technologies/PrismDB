#include "storage/io.hpp"
#include "runtime/error.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <sstream>

#if defined(__unix__) || defined(__APPLE__)
  #include <fcntl.h>
  #include <sys/mman.h>
  #include <sys/stat.h>
  #include <unistd.h>
#endif

namespace prism {
namespace {
std::atomic<IoMode> g_mode{IoMode::Buffered};
struct IoCounters {
  std::atomic<uint64_t> buffered_scans{0};
  std::atomic<uint64_t> mmap_scans{0};
  std::atomic<uint64_t> direct_scans{0};
  std::atomic<uint64_t> pread_scans{0};
  std::atomic<uint64_t> sequential_scans{0};
  std::atomic<uint64_t> scan_bytes{0};
  std::atomic<uint64_t> scan_calls{0};
  std::atomic<uint64_t> fallbacks{0};
};
IoCounters& counters() { static IoCounters c; return c; }

std::string name_for(IoMode mode) {
  switch(mode) {
    case IoMode::Buffered: return "buffered";
    case IoMode::MMap: return "mmap";
    case IoMode::Direct: return "direct";
    case IoMode::PRead: return "pread";
    case IoMode::Sequential: return "sequential";
  }
  return "buffered";
}
IoMode parse_mode(const std::string& mode) {
  if(mode == "buffered") return IoMode::Buffered;
  if(mode == "mmap") return IoMode::MMap;
  if(mode == "direct") return IoMode::Direct;
  if(mode == "pread") return IoMode::PRead;
  if(mode == "sequential") return IoMode::Sequential;
  throw Error("unknown io mode: " + mode);
}

void record(IoMode mode, uint64_t bytes) {
  auto& c = counters();
  ++c.scan_calls;
  c.scan_bytes += bytes;
  switch(mode) {
    case IoMode::Buffered: ++c.buffered_scans; break;
    case IoMode::MMap: ++c.mmap_scans; break;
    case IoMode::Direct: ++c.direct_scans; break;
    case IoMode::PRead: ++c.pread_scans; break;
    case IoMode::Sequential: ++c.sequential_scans; break;
  }
}

std::vector<uint8_t> read_buffered(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if(!in) throw Error("could not open file for buffered read: " + path.string());
  in.seekg(0, std::ios::end);
  const auto size = static_cast<std::size_t>(in.tellg());
  in.seekg(0, std::ios::beg);
  std::vector<uint8_t> out(size);
  if(size) in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
  return out;
}

#if defined(__unix__) || defined(__APPLE__)
std::vector<uint8_t> read_mmap_unix(const std::filesystem::path& path) {
  int fd = ::open(path.c_str(), O_RDONLY);
  if(fd < 0) throw Error("could not open file for mmap read: " + path.string());
  struct stat st{};
  if(::fstat(fd, &st) != 0) { ::close(fd); throw Error("could not stat mmap file: " + path.string()); }
  if(st.st_size <= 0) { ::close(fd); return {}; }
  void* mapped = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
  if(mapped == MAP_FAILED) { ::close(fd); throw Error("mmap failed: " + path.string()); }
  std::vector<uint8_t> out(static_cast<size_t>(st.st_size));
  std::copy_n(static_cast<const uint8_t*>(mapped), out.size(), out.data());
  ::munmap(mapped, static_cast<size_t>(st.st_size));
  ::close(fd);
  return out;
}
std::vector<uint8_t> read_pread_unix(const std::filesystem::path& path, bool sequential_hint) {
  int fd = ::open(path.c_str(), O_RDONLY);
  if(fd < 0) throw Error("could not open file for pread read: " + path.string());
  struct stat st{};
  if(::fstat(fd, &st) != 0) { ::close(fd); throw Error("could not stat pread file: " + path.string()); }
  if(sequential_hint) {
#if defined(POSIX_FADV_SEQUENTIAL)
    (void)::posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);
#endif
  }
  std::vector<uint8_t> out(static_cast<size_t>(std::max<off_t>(0, st.st_size)));
  size_t offset = 0;
  while(offset < out.size()) {
    const auto n = ::pread(fd, out.data() + offset, out.size() - offset, static_cast<off_t>(offset));
    if(n < 0) { ::close(fd); throw Error("pread failed: " + path.string()); }
    if(n == 0) break;
    offset += static_cast<size_t>(n);
  }
  ::close(fd);
  out.resize(offset);
  return out;
}
#endif
}

IoMode IoRuntime::mode() { return g_mode.load(std::memory_order_relaxed); }
std::string IoRuntime::mode_name() { return name_for(mode()); }
std::string IoRuntime::set_mode(const std::string& mode) {
  const auto parsed = parse_mode(mode);
  g_mode.store(parsed, std::memory_order_relaxed);
  return "io mode set to " + name_for(parsed);
}

std::vector<uint8_t> IoRuntime::read_file(const std::filesystem::path& path, IoMode forced) {
  if(!std::filesystem::exists(path)) return {};
  std::vector<uint8_t> out;
  try {
    switch(forced) {
      case IoMode::Buffered: out = read_buffered(path); break;
      case IoMode::MMap:
#if defined(__unix__) || defined(__APPLE__)
        out = read_mmap_unix(path);
#else
        ++counters().fallbacks; out = read_buffered(path);
#endif
        break;
      case IoMode::PRead:
#if defined(__unix__) || defined(__APPLE__)
        out = read_pread_unix(path, false);
#else
        ++counters().fallbacks; out = read_buffered(path);
#endif
        break;
      case IoMode::Sequential:
#if defined(__unix__) || defined(__APPLE__)
        out = read_pread_unix(path, true);
#else
        ++counters().fallbacks; out = read_buffered(path);
#endif
        break;
      case IoMode::Direct:
        // v0.66 keeps direct I/O experimental. Correct O_DIRECT alignment is workload/filesystem-specific,
        // so the first safe implementation records a fallback while preserving the mode surface.
        ++counters().fallbacks;
        out = read_buffered(path);
        break;
    }
  } catch (...) {
    if(forced != IoMode::Buffered) { ++counters().fallbacks; out = read_buffered(path); }
    else throw;
  }
  record(forced, static_cast<uint64_t>(out.size()));
  return out;
}

IoRuntimeStats IoRuntime::stats() {
  auto& c = counters();
  return {c.buffered_scans.load(), c.mmap_scans.load(), c.direct_scans.load(), c.pread_scans.load(), c.sequential_scans.load(), c.scan_bytes.load(), c.scan_calls.load(), c.fallbacks.load()};
}

std::string IoRuntime::status() {
  const auto s = stats();
  std::ostringstream out;
  out << "io_runtime=v0.66.0\n";
  out << "mode=" << mode_name() << "\n";
#if defined(__unix__) || defined(__APPLE__)
  out << "mmap_available=true\n";
  out << "pread_available=true\n";
  out << "sequential_hints=true\n";
#else
  out << "mmap_available=false\n";
  out << "pread_available=false\n";
  out << "sequential_hints=false\n";
#endif
  out << "direct_available=experimental-fallback\n";
  out << "buffered_scans=" << s.buffered_scans << "\n";
  out << "mmap_scans=" << s.mmap_scans << "\n";
  out << "direct_scans=" << s.direct_scans << "\n";
  out << "pread_scans=" << s.pread_scans << "\n";
  out << "sequential_scans=" << s.sequential_scans << "\n";
  out << "scan_calls=" << s.scan_calls << "\n";
  out << "scan_bytes=" << s.scan_bytes << "\n";
  out << "fallbacks=" << s.fallbacks;
  return out.str();
}

std::string IoRuntime::benchmark(const std::filesystem::path& root) {
  namespace chrono = std::chrono;
  const auto probe = root / "io-probe.bin";
  std::filesystem::create_directories(root);
  if(!std::filesystem::exists(probe) || std::filesystem::file_size(probe) < 256 * 1024) {
    std::ofstream out(probe, std::ios::binary | std::ios::trunc);
    for(uint64_t i=0;i<256*1024/8;++i) out.write(reinterpret_cast<const char*>(&i), sizeof(i));
  }
  std::ostringstream report;
  report << "io benchmark\n";
  for(auto m : {IoMode::Buffered, IoMode::MMap, IoMode::PRead, IoMode::Sequential, IoMode::Direct}) {
    const auto t0 = chrono::steady_clock::now();
    auto bytes = read_file(probe, m);
    const auto t1 = chrono::steady_clock::now();
    const auto secs = chrono::duration<double>(t1 - t0).count();
    report << name_for(m) << " bytes=" << bytes.size() << " seconds=" << secs;
    if(secs > 0.0) report << " mb_per_sec=" << (static_cast<double>(bytes.size()) / 1024.0 / 1024.0 / secs);
    report << "\n";
  }
  report << status();
  return report.str();
}
}
