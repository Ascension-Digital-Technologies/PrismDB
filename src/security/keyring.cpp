#include "security/keyring.hpp"
#include "runtime/error.hpp"
#include "runtime/hash.hpp"
#include <chrono>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace prism {
namespace {
struct KeyCacheEntry {
  bool loaded = false;
  bool exists = false;
  std::filesystem::file_time_type mtime{};
  std::string key_id = "uninitialized";
  uint64_t material = 0;
};
struct KeyCache {
  std::mutex mu;
  std::unordered_map<std::string, KeyCacheEntry> entries;
  uint64_t hits = 0;
  uint64_t misses = 0;
  uint64_t loads = 0;
};
static KeyCache& cache() { static KeyCache c; return c; }
static std::string cache_key(const std::filesystem::path& p) { return p.string(); }

static KeyCacheEntry load_key_file(const std::filesystem::path& path) {
  KeyCacheEntry e;
  e.exists = std::filesystem::exists(path);
  if(e.exists) e.mtime = std::filesystem::last_write_time(path);
  if(!e.exists) return e;
  std::ifstream in(path);
  std::string tag, value;
  uint64_t fallback = 0;
  while (in >> tag >> value) {
    if(tag == "dev-key-id") { e.key_id = value; fallback = fnv1a64(value); }
    if(tag == "secret") {
      uint64_t parsed = 0;
      std::stringstream ss;
      ss << std::hex << value;
      ss >> parsed;
      e.material = parsed ? parsed : fnv1a64(value);
    }
  }
  if(e.material == 0) e.material = fallback ? fallback : fnv1a64("prismdb-dev-key-fallback");
  e.loaded = true;
  return e;
}

static KeyCacheEntry cached_key(const std::filesystem::path& path) {
  const auto k = cache_key(path);
  const bool exists = std::filesystem::exists(path);
  const auto mtime = exists ? std::filesystem::last_write_time(path) : std::filesystem::file_time_type{};
  auto& c = cache();
  {
    std::lock_guard<std::mutex> lock(c.mu);
    auto it = c.entries.find(k);
    if(it != c.entries.end() && it->second.exists == exists && (!exists || it->second.mtime == mtime)) {
      ++c.hits;
      return it->second;
    }
    ++c.misses;
  }
  auto loaded = load_key_file(path);
  {
    std::lock_guard<std::mutex> lock(c.mu);
    c.entries[k] = loaded;
    ++c.loads;
  }
  return loaded;
}
}

Keyring::Keyring(std::filesystem::path root) : path_(std::move(root) / "security" / "keyring.dev") {
  std::filesystem::create_directories(path_.parent_path());
}

bool Keyring::initialized() const { return std::filesystem::exists(path_); }

void Keyring::initialize_local_dev_key() {
  if (initialized()) return;
  auto seed = std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count());
  std::ofstream out(path_, std::ios::trunc);
  if (!out) throw Error("could not initialize keyring");
  auto id = hex64(fnv1a64(seed));
  auto secret = hex64(fnv1a64(seed + ":secret:v063"));
  out << "dev-key-id " << id << '\n';
  out << "secret " << secret << '\n';
  out.close();
  invalidate_cache(path_.parent_path().parent_path());
}

std::string Keyring::key_id() const {
  return cached_key(path_).key_id;
}

uint64_t Keyring::key_material() const {
  const auto e = cached_key(path_);
  return e.material ? e.material : fnv1a64("prismdb-dev-key-fallback");
}

std::string Keyring::status() const {
  return std::string("keyring=") + (initialized() ? "initialized" : "missing") + " key_id=" + key_id();
}

KeyringRuntimeStats Keyring::runtime_stats() {
  auto& c = cache();
  std::lock_guard<std::mutex> lock(c.mu);
  return {c.hits, c.misses, c.loads};
}

std::string Keyring::runtime_status() {
  const auto s = runtime_stats();
  std::ostringstream out;
  out << "key_cache=enabled\n";
  out << "key_cache_hits=" << s.cache_hits << "\n";
  out << "key_cache_misses=" << s.cache_misses << "\n";
  out << "key_file_loads=" << s.file_loads << "\n";
  return out.str();
}

void Keyring::invalidate_cache(const std::filesystem::path& root) {
  auto path = root / "security" / "keyring.dev";
  auto& c = cache();
  std::lock_guard<std::mutex> lock(c.mu);
  c.entries.erase(cache_key(path));
}
}
