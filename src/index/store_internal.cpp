#include "index/store_internal.hpp"
#include "runtime/env.hpp"
#include "runtime/error.hpp"
#include "runtime/hash.hpp"
#include <algorithm>
#include <fstream>
#include <limits>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace prism::index_store_internal {
static constexpr uint64_t DEFAULT_BRANCH_FANOUT = 128;

struct BlockMeta {
  std::string min_key;
  std::string max_key;
  uint32_t count = 0;
  uint64_t payload_offset = 0;
  uint64_t payload_len = 0;
  uint64_t checksum = 0;
};

struct CachedBlockFile {
  std::filesystem::file_time_type mtime{};
  uint64_t file_size = 0;
  uint64_t block_size = 0;
  uint64_t total_entries = 0;
  std::vector<BlockMeta> blocks;
};

struct CachedPayload {
  std::vector<IndexEntry> entries;
  uint64_t checksum = 0;
};

struct IndexBlockCacheStats {
  uint64_t directory_hits = 0;
  uint64_t directory_misses = 0;
  uint64_t payload_hits = 0;
  uint64_t payload_misses = 0;
  uint64_t invalidations = 0;
};

uint32_t read_u32(std::ifstream& in);
uint64_t read_u64(std::ifstream& in);
uint64_t entry_checksum(const std::string& key, uint64_t row_id);
uint64_t block_checksum(const std::vector<IndexEntry>& entries, size_t begin, size_t end);

class IndexBlockCache {
public:
  static IndexBlockCache& instance() {
    static IndexBlockCache cache;
    return cache;
  }

  CachedBlockFile directory(const std::filesystem::path& path) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto key = path.string();
    const auto size = std::filesystem::exists(path) ? std::filesystem::file_size(path) : 0;
    const auto mtime = std::filesystem::exists(path) ? std::filesystem::last_write_time(path) : std::filesystem::file_time_type{};
    auto it = directories_.find(key);
    if (it != directories_.end() && it->second.file_size == size && it->second.mtime == mtime) {
      ++stats_.directory_hits;
      return it->second;
    }
    if (it != directories_.end()) {
      ++stats_.invalidations;
      erase_payloads_for_locked(key);
    }
    ++stats_.directory_misses;
    CachedBlockFile parsed = parse_directory_unlocked(path, size, mtime);
    directories_[key] = parsed;
    return parsed;
  }

  CachedPayload payload(const std::filesystem::path& path, size_t block_index, const BlockMeta& meta) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto file_key = path.string();
    const auto size = std::filesystem::exists(path) ? std::filesystem::file_size(path) : 0;
    const auto mtime = std::filesystem::exists(path) ? std::filesystem::last_write_time(path) : std::filesystem::file_time_type{};
    auto dit = directories_.find(file_key);
    if (dit != directories_.end() && (dit->second.file_size != size || dit->second.mtime != mtime)) {
      ++stats_.invalidations;
      directories_.erase(dit);
      erase_payloads_for_locked(file_key);
    }
    const auto key = file_key + "#" + std::to_string(block_index);
    auto it = payloads_.find(key);
    if (it != payloads_.end() && it->second.checksum == meta.checksum) {
      ++stats_.payload_hits;
      return it->second;
    }
    ++stats_.payload_misses;
    auto parsed = parse_payload_unlocked(path, meta);
    if (payloads_.size() >= max_payload_blocks_) payloads_.erase(payloads_.begin());
    payloads_[key] = parsed;
    return parsed;
  }

  void invalidate(const std::filesystem::path& path) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto key = path.string();
    directories_.erase(key);
    erase_payloads_for_locked(key);
    ++stats_.invalidations;
  }

  IndexBlockCacheStats stats() const {
    std::lock_guard<std::mutex> lock(mu_);
    return stats_;
  }

  std::string status() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::ostringstream ss;
    ss << "index_block_cache=v2 enabled\n"
       << "directory_entries=" << directories_.size() << "\n"
       << "payload_blocks=" << payloads_.size() << "\n"
       << "payload_block_limit=" << max_payload_blocks_ << "\n"
       << "directory_hits=" << stats_.directory_hits << "\n"
       << "directory_misses=" << stats_.directory_misses << "\n"
       << "payload_hits=" << stats_.payload_hits << "\n"
       << "payload_misses=" << stats_.payload_misses << "\n"
       << "invalidations=" << stats_.invalidations << "\n";
    return ss.str();
  }

private:
  IndexBlockCache() {
    if (auto env = getenv_string("PRISMDB_INDEX_BLOCK_CACHE_MAX")) {
      try { max_payload_blocks_ = std::max<size_t>(1, static_cast<size_t>(std::stoull(*env))); } catch (...) {}
    }
  }

  void erase_payloads_for_locked(const std::string& file_key) {
    for (auto it = payloads_.begin(); it != payloads_.end();) {
      if (it->first.rfind(file_key + "#", 0) == 0) it = payloads_.erase(it);
      else ++it;
    }
  }

  CachedBlockFile parse_directory_unlocked(const std::filesystem::path& path, uint64_t size, std::filesystem::file_time_type mtime) const {
    CachedBlockFile out;
    out.file_size = size;
    out.mtime = mtime;
    if (!std::filesystem::exists(path)) return out;
    std::ifstream in(path, std::ios::binary);
    char magic[MAGIC_LEN]{};
    in.read(magic, MAGIC_LEN);
    if (std::string(magic, MAGIC_LEN) != BLOCK_MAGIC) throw Error("bad index block magic");
    out.block_size = read_u64(in);
    out.total_entries = read_u64(in);
    while (in) {
      uint32_t min_len = read_u32(in);
      if (!in) break;
      if (min_len > 1024u * 1024u) throw Error("index block min key too large");
      BlockMeta meta;
      meta.min_key.resize(min_len);
      in.read(meta.min_key.data(), min_len);
      uint32_t max_len = read_u32(in);
      if (max_len > 1024u * 1024u) throw Error("index block max key too large");
      meta.max_key.resize(max_len);
      in.read(meta.max_key.data(), max_len);
      meta.count = read_u32(in);
      meta.payload_len = read_u64(in);
      meta.payload_offset = static_cast<uint64_t>(in.tellg());
      in.seekg(static_cast<std::streamoff>(meta.payload_len), std::ios::cur);
      meta.checksum = read_u64(in);
      if (!in) throw Error("truncated index block directory");
      out.blocks.push_back(std::move(meta));
    }
    return out;
  }

  CachedPayload parse_payload_unlocked(const std::filesystem::path& path, const BlockMeta& meta) const {
    CachedPayload out;
    out.checksum = meta.checksum;
    std::ifstream in(path, std::ios::binary);
    in.seekg(static_cast<std::streamoff>(meta.payload_offset), std::ios::beg);
    out.entries.reserve(meta.count);
    for (uint32_t i = 0; i < meta.count; ++i) {
      uint32_t n = read_u32(in);
      if (n > 1024u * 1024u) throw Error("index block key too large");
      std::string key(n, '\0');
      in.read(key.data(), n);
      auto row_id = read_u64(in);
      auto checksum = read_u64(in);
      if (!in) throw Error("truncated index block entry");
      if (entry_checksum(key, row_id) != checksum) throw Error("index block entry checksum mismatch");
      out.entries.push_back(IndexEntry{std::move(key), row_id});
    }
    if (block_checksum(out.entries, 0, out.entries.size()) != meta.checksum) throw Error("index block checksum mismatch");
    return out;
  }

  mutable std::mutex mu_;
  size_t max_payload_blocks_ = 256;
  std::unordered_map<std::string, CachedBlockFile> directories_;
  std::unordered_map<std::string, CachedPayload> payloads_;
  IndexBlockCacheStats stats_{};
};

std::string sanitize(const std::string& input) {
  std::string out;
  out.reserve(input.size());
  for (char ch : input) {
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') out.push_back(ch);
    else out.push_back('_');
  }
  return out;
}

void write_u32(std::ofstream& out, uint32_t v) { out.write(reinterpret_cast<const char*>(&v), sizeof(v)); }
void write_u64(std::ofstream& out, uint64_t v) { out.write(reinterpret_cast<const char*>(&v), sizeof(v)); }
uint32_t read_u32(std::ifstream& in) { uint32_t v = 0; in.read(reinterpret_cast<char*>(&v), sizeof(v)); return v; }
uint64_t read_u64(std::ifstream& in) { uint64_t v = 0; in.read(reinterpret_cast<char*>(&v), sizeof(v)); return v; }

uint64_t entry_checksum(const std::string& key, uint64_t row_id) {
  std::vector<uint8_t> bytes(key.begin(), key.end());
  for (size_t i = 0; i < sizeof(row_id); ++i) bytes.push_back(static_cast<uint8_t>((row_id >> (i * 8)) & 0xff));
  return fnv1a64(bytes);
}

uint64_t block_checksum(const std::vector<IndexEntry>& entries, size_t begin, size_t end) {
  std::vector<uint8_t> bytes;
  bytes.reserve((end - begin) * 24);
  for (size_t i = begin; i < end; ++i) {
    const auto& e = entries[i];
    bytes.insert(bytes.end(), e.key.begin(), e.key.end());
    for (size_t j = 0; j < sizeof(e.row_id); ++j) bytes.push_back(static_cast<uint8_t>((e.row_id >> (j * 8)) & 0xff));
  }
  return fnv1a64(bytes);
}

std::filesystem::path block_path_for(const std::filesystem::path& path) {
  auto out = path;
  out.replace_extension(".abx");
  return out;
}

std::filesystem::path page_path_for(const std::filesystem::path& path) {
  auto out = path;
  out.replace_extension(".abp");
  return out;
}

bool block_file_current(const std::filesystem::path& path) {
  const auto block_path = block_path_for(path);
  if (!std::filesystem::exists(path) || !std::filesystem::exists(block_path)) return false;
  return std::filesystem::last_write_time(block_path) >= std::filesystem::last_write_time(path);
}

bool page_file_current(const std::filesystem::path& path) {
  const auto page_path = page_path_for(path);
  if (!std::filesystem::exists(path) || !std::filesystem::exists(page_path)) return false;
  return std::filesystem::last_write_time(page_path) >= std::filesystem::last_write_time(path);
}

std::vector<IndexEntry> read_entries(const std::filesystem::path& path) {
  std::vector<IndexEntry> entries;
  if (!std::filesystem::exists(path)) return entries;
  std::ifstream in(path, std::ios::binary);
  char magic[MAGIC_LEN]{};
  in.read(magic, MAGIC_LEN);
  if (std::string(magic, MAGIC_LEN) != MAGIC) throw Error("bad index magic");
  while (in) {
    uint32_t n = read_u32(in);
    if (!in) break;
    if (n > 1024u * 1024u) throw Error("index key too large");
    std::string key(n, '\0');
    in.read(key.data(), n);
    auto row_id = read_u64(in);
    auto checksum = read_u64(in);
    if (!in) throw Error("truncated index entry");
    if (entry_checksum(key, row_id) != checksum) throw Error("index checksum mismatch");
    entries.push_back({std::move(key), row_id});
  }
  return entries;
}

void sort_entries(std::vector<IndexEntry>& entries) {
  std::stable_sort(entries.begin(), entries.end(), [](const IndexEntry& a, const IndexEntry& b) {
    if (a.key == b.key) return a.row_id < b.row_id;
    return a.key < b.key;
  });
}

bool key_matches_range(const std::string& key, const std::string& op, const std::string& wanted) {
  if (op == ">") return key > wanted;
  if (op == "<") return key < wanted;
  if (op == ">=") return key >= wanted;
  if (op == "<=") return key <= wanted;
  if (op == "==") return key == wanted;
  if (op == "!=") return key != wanted;
  return false;
}

bool block_can_match(const std::string& min_key, const std::string& max_key, const std::string& op, const std::string& wanted) {
  if (op == "==") return wanted >= min_key && wanted <= max_key;
  if (op == ">") return max_key > wanted;
  if (op == ">=") return max_key >= wanted;
  if (op == "<") return min_key < wanted;
  if (op == "<=") return min_key <= wanted;
  if (op == "!=") return true;
  return true;
}

void write_block_file(const std::filesystem::path& block_path, std::vector<IndexEntry> entries) {
  sort_entries(entries);
  std::filesystem::create_directories(block_path.parent_path());
  std::ofstream out(block_path, std::ios::binary | std::ios::trunc);
  if (!out) throw Error("could not write index block file");
  out.write(BLOCK_MAGIC, MAGIC_LEN);
  write_u64(out, DEFAULT_BLOCK_SIZE);
  write_u64(out, static_cast<uint64_t>(entries.size()));
  for (size_t begin = 0; begin < entries.size(); begin += DEFAULT_BLOCK_SIZE) {
    const size_t end = std::min(entries.size(), begin + static_cast<size_t>(DEFAULT_BLOCK_SIZE));
    const auto& min_key = entries[begin].key;
    const auto& max_key = entries[end - 1].key;
    write_u32(out, static_cast<uint32_t>(min_key.size()));
    out.write(min_key.data(), static_cast<std::streamsize>(min_key.size()));
    write_u32(out, static_cast<uint32_t>(max_key.size()));
    out.write(max_key.data(), static_cast<std::streamsize>(max_key.size()));
    write_u32(out, static_cast<uint32_t>(end - begin));

    std::ostringstream payload(std::ios::binary);
    for (size_t i = begin; i < end; ++i) {
      const auto& e = entries[i];
      const auto n = static_cast<uint32_t>(e.key.size());
      payload.write(reinterpret_cast<const char*>(&n), sizeof(n));
      payload.write(e.key.data(), static_cast<std::streamsize>(e.key.size()));
      payload.write(reinterpret_cast<const char*>(&e.row_id), sizeof(e.row_id));
      const auto cs = entry_checksum(e.key, e.row_id);
      payload.write(reinterpret_cast<const char*>(&cs), sizeof(cs));
    }
    const auto payload_str = payload.str();
    write_u64(out, static_cast<uint64_t>(payload_str.size()));
    out.write(payload_str.data(), static_cast<std::streamsize>(payload_str.size()));
    write_u64(out, block_checksum(entries, begin, end));
  }
}

void write_page_file(const std::filesystem::path& page_path, std::vector<IndexEntry> entries) {
  sort_entries(entries);
  std::filesystem::create_directories(page_path.parent_path());
  std::ofstream out(page_path, std::ios::binary | std::ios::trunc);
  if (!out) throw Error("could not write B+Tree page metadata file");
  out.write(PAGE_MAGIC, MAGIC_LEN);
  write_u64(out, DEFAULT_PAGE_SIZE);
  write_u64(out, DEFAULT_BRANCH_FANOUT);
  write_u64(out, static_cast<uint64_t>(entries.size()));

  const uint64_t leaf_pages = entries.empty() ? 0 : (static_cast<uint64_t>(entries.size()) + DEFAULT_BLOCK_SIZE - 1) / DEFAULT_BLOCK_SIZE;
  const uint64_t branch_pages = leaf_pages <= 1 ? 0 : (leaf_pages + DEFAULT_BRANCH_FANOUT - 1) / DEFAULT_BRANCH_FANOUT;
  write_u64(out, branch_pages);
  write_u64(out, leaf_pages);

  // Branch directory: one separator per leaf. This is a metadata-only B+Tree v2 surface;
  // leaves still reference the sorted block sidecar for payloads.
  for (size_t begin = 0, leaf = 0; begin < entries.size(); begin += DEFAULT_BLOCK_SIZE, ++leaf) {
    const size_t end = std::min(entries.size(), begin + static_cast<size_t>(DEFAULT_BLOCK_SIZE));
    const auto& min_key = entries[begin].key;
    const auto& max_key = entries[end - 1].key;
    write_u64(out, static_cast<uint64_t>(leaf));
    write_u32(out, static_cast<uint32_t>(min_key.size()));
    out.write(min_key.data(), static_cast<std::streamsize>(min_key.size()));
    write_u32(out, static_cast<uint32_t>(max_key.size()));
    out.write(max_key.data(), static_cast<std::streamsize>(max_key.size()));
    write_u64(out, static_cast<uint64_t>(begin));
    write_u64(out, static_cast<uint64_t>(end - begin));
    write_u64(out, block_checksum(entries, begin, end));
  }
}

void rebuild_index_sidecars_from_log(const std::filesystem::path& path) {
  auto entries = read_entries(path);
  auto copy = entries;
  write_block_file(block_path_for(path), std::move(entries));
  write_page_file(page_path_for(path), std::move(copy));
}

BlockScanResult scan_blocks(const std::filesystem::path& block_path, const std::string& op, const std::string& wanted, bool descending) {
  BlockScanResult result;
  if (!std::filesystem::exists(block_path)) return result;
  auto directory = IndexBlockCache::instance().directory(block_path);
  result.used_block_file = true;
  result.rows.reserve(static_cast<size_t>(std::min<uint64_t>(directory.total_entries, 4096)));

  auto lower = size_t{0};
  auto upper = directory.blocks.size();
  if (op == "==") {
    lower = static_cast<size_t>(std::lower_bound(directory.blocks.begin(), directory.blocks.end(), wanted,
      [](const BlockMeta& meta, const std::string& key) { return meta.max_key < key; }) - directory.blocks.begin());
    upper = static_cast<size_t>(std::upper_bound(directory.blocks.begin(), directory.blocks.end(), wanted,
      [](const std::string& key, const BlockMeta& meta) { return key < meta.min_key; }) - directory.blocks.begin());
  } else if (op == ">" || op == ">=") {
    lower = static_cast<size_t>(std::lower_bound(directory.blocks.begin(), directory.blocks.end(), wanted,
      [op](const BlockMeta& meta, const std::string& key) { return op == ">" ? meta.max_key <= key : meta.max_key < key; }) - directory.blocks.begin());
  } else if (op == "<" || op == "<=") {
    upper = static_cast<size_t>(std::upper_bound(directory.blocks.begin(), directory.blocks.end(), wanted,
      [op](const std::string& key, const BlockMeta& meta) { return op == "<" ? key <= meta.min_key : key < meta.min_key; }) - directory.blocks.begin());
  }
  upper = std::min(upper, directory.blocks.size());

  for (size_t i = lower; i < upper; ++i) {
    const auto& meta = directory.blocks[i];
    if (!block_can_match(meta.min_key, meta.max_key, op, wanted)) continue;
    auto payload = IndexBlockCache::instance().payload(block_path, i, meta);
    // Payload entries are sorted by key. Narrow equality scans with binary search.
    if (op == "==") {
      auto first = std::lower_bound(payload.entries.begin(), payload.entries.end(), wanted,
        [](const IndexEntry& entry, const std::string& key) { return entry.key < key; });
      for (auto it = first; it != payload.entries.end() && it->key == wanted; ++it) result.rows.push_back(it->row_id);
      continue;
    }
    for (const auto& e : payload.entries) {
      if (key_matches_range(e.key, op, wanted)) result.rows.push_back(e.row_id);
    }
  }
  if (descending) std::reverse(result.rows.begin(), result.rows.end());
  return result;
}

std::vector<uint64_t> scan_blocks_ordered(const std::filesystem::path& block_path, bool descending) {
  std::vector<uint64_t> rows;
  if (!std::filesystem::exists(block_path)) return rows;
  auto directory = IndexBlockCache::instance().directory(block_path);
  rows.reserve(static_cast<size_t>(std::min<uint64_t>(directory.total_entries, static_cast<uint64_t>(std::numeric_limits<size_t>::max()))));
  if (!descending) {
    for (size_t i = 0; i < directory.blocks.size(); ++i) {
      auto payload = IndexBlockCache::instance().payload(block_path, i, directory.blocks[i]);
      for (const auto& e : payload.entries) rows.push_back(e.row_id);
    }
  } else {
    for (size_t i = directory.blocks.size(); i-- > 0;) {
      auto payload = IndexBlockCache::instance().payload(block_path, i, directory.blocks[i]);
      for (auto it = payload.entries.rbegin(); it != payload.entries.rend(); ++it) rows.push_back(it->row_id);
    }
  }
  return rows;
}

void invalidate_index_block_cache(const std::filesystem::path& block_path) {
  IndexBlockCache::instance().invalidate(block_path);
}

std::string index_block_cache_status_text() {
  return IndexBlockCache::instance().status();
}
} // namespace prism::index_store_internal
