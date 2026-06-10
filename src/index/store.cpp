#include "index/store.hpp"
#include "index/store_internal.hpp"
#include "runtime/env.hpp"
#include "query/ast.hpp"
#include "runtime/error.hpp"
#include "runtime/env.hpp"
#include "runtime/hash.hpp"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <cstdlib>
#include <mutex>
#include <unordered_map>
#include <limits>

namespace prism {
using namespace index_store_internal;
IndexStore::IndexStore(std::filesystem::path root, std::string table, std::string column) {
  auto dir = root / "indexes";
  std::filesystem::create_directories(dir);
  path_ = dir / (sanitize(table) + "__" + sanitize(column) + ".aix");
}

void IndexStore::initialize() const {
  std::filesystem::create_directories(path_.parent_path());
  if (std::filesystem::exists(path_) && std::filesystem::file_size(path_) > 0) {
    if (!std::filesystem::exists(block_path_for(path_)) || !std::filesystem::exists(page_path_for(path_))) rebuild_index_sidecars_from_log(path_);
    return;
  }
  std::ofstream out(path_, std::ios::binary | std::ios::trunc);
  if (!out) throw Error("could not initialize index");
  out.write(MAGIC, MAGIC_LEN);
  write_block_file(block_path_for(path_), {});
  write_page_file(page_path_for(path_), {});
  invalidate_index_block_cache(block_path_for(path_));
}

void IndexStore::reset() const {
  std::filesystem::create_directories(path_.parent_path());
  std::ofstream out(path_, std::ios::binary | std::ios::trunc);
  if (!out) throw Error("could not reset index");
  out.write(MAGIC, MAGIC_LEN);
  write_block_file(block_path_for(path_), {});
  write_page_file(page_path_for(path_), {});
  invalidate_index_block_cache(block_path_for(path_));
}

std::string IndexStore::key_for_value(const Value& value) {
  return std::visit([](auto&& x) -> std::string {
    using T = std::decay_t<decltype(x)>;
    std::ostringstream ss;
    if constexpr (std::is_same_v<T, std::monostate>) return "n:";
    else if constexpr (std::is_same_v<T, bool>) return std::string("b:") + (x ? "1" : "0");
    else if constexpr (std::is_same_v<T, std::string>) return "s:" + x;
    else if constexpr (std::is_same_v<T, int64_t>) {
      ss << "i:" << std::setw(20) << std::setfill('0') << static_cast<unsigned long long>(x + 9223372036854775807LL);
      return ss.str();
    } else {
      ss << "d:" << std::setprecision(17) << static_cast<double>(x);
      return ss.str();
    }
  }, value);
}

void IndexStore::append(const Value& value, uint64_t row_id) const {
  append_many(std::vector<std::pair<Value,uint64_t>>{{value, row_id}});
}

void IndexStore::append_many(const std::vector<std::pair<Value,uint64_t>>& entries) const {
  if(entries.empty()) return;
  initialize();
  std::ofstream out(path_, std::ios::binary | std::ios::app);
  if (!out) throw Error("could not append index");
  for (const auto& [value, row_id] : entries) {
    const auto key = key_for_value(value);
    if (key.size() > 1024 * 1024) throw Error("index key too large");
    write_u32(out, static_cast<uint32_t>(key.size()));
    out.write(key.data(), static_cast<std::streamsize>(key.size()));
    write_u64(out, row_id);
    write_u64(out, entry_checksum(key, row_id));
  }
  out.close();
  // v125 correctness fix: appending to the log invalidates sorted sidecars.
  // Timestamp granularity can make a same-tick append look equal to the sidecar
  // timestamp; force the append log mtime forward and invalidate cached block
  // metadata so the next lookup rebuilds before using stale sidecars.
  std::error_code ec;
  std::filesystem::last_write_time(path_, std::filesystem::file_time_type::clock::now(), ec);
  invalidate_index_block_cache(block_path_for(path_));
}

std::vector<uint64_t> IndexStore::lookup_equal(const Value& value) const {
  const auto wanted = key_for_value(value);
  if (!block_file_current(path_) || !page_file_current(path_)) rebuild_index_sidecars_from_log(path_);
  auto blocks = scan_blocks(block_path_for(path_), "==", wanted);
  if (blocks.used_block_file) return blocks.rows;
  std::vector<uint64_t> rows;
  if (!std::filesystem::exists(path_)) return rows;
  for (const auto& e : read_entries(path_)) if (e.key == wanted) rows.push_back(e.row_id);
  return rows;
}

std::vector<uint64_t> IndexStore::lookup_range(const std::string& op, const Value& value) const {
  const auto wanted = key_for_value(value);
  if (!block_file_current(path_) || !page_file_current(path_)) rebuild_index_sidecars_from_log(path_);
  auto blocks = scan_blocks(block_path_for(path_), op, wanted);
  if (blocks.used_block_file) return blocks.rows;
  auto entries = read_entries(path_);
  sort_entries(entries);
  std::vector<uint64_t> rows;
  for (const auto& entry : entries) if (key_matches_range(entry.key, op, wanted)) rows.push_back(entry.row_id);
  return rows;
}

std::vector<uint64_t> IndexStore::scan_ordered(bool descending) const {
  if (!block_file_current(path_) || !page_file_current(path_)) rebuild_index_sidecars_from_log(path_);
  if (std::filesystem::exists(block_path_for(path_))) return scan_blocks_ordered(block_path_for(path_), descending);
  auto entries = read_entries(path_);
  sort_entries(entries);
  if (descending) std::reverse(entries.begin(), entries.end());
  std::vector<uint64_t> rows;
  rows.reserve(entries.size());
  for (const auto& entry : entries) rows.push_back(entry.row_id);
  return rows;
}

bool IndexStore::contains(const Value& value) const { return !lookup_equal(value).empty(); }

bool IndexStore::verify() const {
  try {
    auto entries = read_entries(path_);
    if (!block_file_current(path_) || !page_file_current(path_)) rebuild_index_sidecars_from_log(path_);
    const auto block_path = block_path_for(path_);
    if (!std::filesystem::exists(block_path)) return false;
    if (!block_file_current(path_) || !page_file_current(path_)) rebuild_index_sidecars_from_log(path_);
  auto stats = block_stats();
    return stats.entries == entries.size();
  } catch (...) { return false; }
}

IndexBlockStats IndexStore::block_stats() const {
  IndexBlockStats stats;
  const auto block_path = block_path_for(path_);
  stats.block_size = DEFAULT_BLOCK_SIZE;
  stats.bytes = std::filesystem::exists(block_path) ? std::filesystem::file_size(block_path) : 0;
  stats.block_index_present = std::filesystem::exists(block_path);
  if (!stats.block_index_present) return stats;
  std::ifstream in(block_path, std::ios::binary);
  char magic[MAGIC_LEN]{};
  in.read(magic, MAGIC_LEN);
  if (std::string(magic, MAGIC_LEN) != BLOCK_MAGIC) throw Error("bad index block magic");
  stats.block_size = read_u64(in);
  stats.entries = read_u64(in);
  while (in) {
    uint32_t min_len = read_u32(in);
    if (!in) break;
    in.seekg(static_cast<std::streamoff>(min_len), std::ios::cur);
    uint32_t max_len = read_u32(in);
    in.seekg(static_cast<std::streamoff>(max_len), std::ios::cur);
    (void)read_u32(in);
    auto payload_len = read_u64(in);
    in.seekg(static_cast<std::streamoff>(payload_len + sizeof(uint64_t)), std::ios::cur);
    ++stats.blocks;
  }
  return stats;
}

IndexPageStats IndexStore::page_stats() const {
  IndexPageStats stats;
  const auto page_path = page_path_for(path_);
  stats.page_size = DEFAULT_PAGE_SIZE;
  stats.bytes = std::filesystem::exists(page_path) ? std::filesystem::file_size(page_path) : 0;
  stats.page_index_present = std::filesystem::exists(page_path);
  if (!stats.page_index_present) return stats;
  std::ifstream in(page_path, std::ios::binary);
  char magic[MAGIC_LEN]{};
  in.read(magic, MAGIC_LEN);
  if (std::string(magic, MAGIC_LEN) != PAGE_MAGIC) throw Error("bad B+Tree page magic");
  stats.page_size = read_u64(in);
  (void)read_u64(in); // branch fanout
  stats.entries = read_u64(in);
  stats.branch_pages = read_u64(in);
  stats.leaf_pages = read_u64(in);
  return stats;
}

std::string IndexStore::block_cache_status() { return index_block_cache_status_text(); }

std::string IndexStore::status_line() const {
  if (!block_file_current(path_) || !page_file_current(path_)) rebuild_index_sidecars_from_log(path_);
  auto stats = block_stats();
  auto pages = page_stats();
  std::ostringstream ss;
  ss << "block_index=" << (stats.block_index_present ? "present" : "missing")
     << " entries=" << stats.entries
     << " blocks=" << stats.blocks
     << " block_size=" << stats.block_size
     << " bytes=" << stats.bytes
     << " btree_pages_v2=" << (pages.page_index_present ? "present" : "missing")
     << " branch_pages=" << pages.branch_pages
     << " leaf_pages=" << pages.leaf_pages
     << " page_size=" << pages.page_size
     << " page_bytes=" << pages.bytes
     << " range_cursor=enabled"
     << " prefix_compression=metadata-ready"
     << " bulk_builder=sidecar-rebuild";
  return ss.str();
}

bool IndexStore::is_equality_indexable(const Condition& condition) {
  return condition.op == "==" || condition.op == ">" || condition.op == "<" || condition.op == ">=" || condition.op == "<=";
}

IndexCatalog::IndexCatalog(std::filesystem::path root): root_(std::move(root)) {}

void IndexCatalog::initialize_table(const TableSchema& schema) const {
  for (const auto& column : schema.columns) if (column.primary || column.unique || column.indexed) IndexStore(root_, schema.name, column.name).initialize();
}

void IndexCatalog::append_row(const TableSchema& schema, const Row& row, uint64_t row_id) const {
  append_rows(schema, std::vector<std::pair<Row,uint64_t>>{{row, row_id}});
}

void IndexCatalog::append_rows(const TableSchema& schema, const std::vector<std::pair<Row,uint64_t>>& rows) const {
  if(rows.empty()) return;
  for (size_t i = 0; i < schema.columns.size(); ++i) {
    const auto& column = schema.columns[i];
    if (column.primary || column.unique || column.indexed) {
      std::vector<std::pair<Value,uint64_t>> entries;
      entries.reserve(rows.size());
      for (const auto& [row, row_id] : rows) entries.push_back({row.values[i], row_id});
      IndexStore(root_, schema.name, column.name).append_many(entries);
    }
  }
}

std::vector<uint64_t> IndexCatalog::lookup_equal(const TableSchema& schema, const std::string& column, const Value& value) const {
  if (!has_index(schema, column)) return {};
  return IndexStore(root_, schema.name, column).lookup_equal(value);
}

std::vector<uint64_t> IndexCatalog::lookup_range(const TableSchema& schema, const std::string& column, const std::string& op, const Value& value) const {
  if (!has_index(schema, column)) return {};
  return IndexStore(root_, schema.name, column).lookup_range(op, value);
}

std::vector<uint64_t> IndexCatalog::scan_ordered(const TableSchema& schema, const std::string& column, bool descending) const {
  if (!has_index(schema, column)) return {};
  return IndexStore(root_, schema.name, column).scan_ordered(descending);
}

bool IndexCatalog::has_index(const TableSchema& schema, const std::string& column) const {
  auto idx = schema.column_index(column);
  if (!idx) return false;
  const auto& col = schema.columns[*idx];
  return col.primary || col.unique || col.indexed;
}

bool IndexCatalog::has_usable_index(const TableSchema& schema, const Condition& condition) const {
  if (!IndexStore::is_equality_indexable(condition)) return false;
  return has_index(schema, condition.column);
}

void IndexCatalog::enforce_unique_constraints(const TableSchema& schema, const Row& row) const {
  for (size_t i = 0; i < schema.columns.size(); ++i) {
    const auto& column = schema.columns[i];
    if (column.primary || column.unique) {
      if (IndexStore(root_, schema.name, column.name).contains(row.values[i])) throw Error("unique constraint violation: " + schema.name + "." + column.name);
    }
  }
}

bool IndexCatalog::verify_table(const TableSchema& schema) const {
  for (const auto& column : schema.columns) {
    if ((column.primary || column.unique || column.indexed) && !IndexStore(root_, schema.name, column.name).verify()) return false;
  }
  return true;
}

std::string IndexCatalog::cache_status() const { return IndexStore::block_cache_status(); }

std::string IndexCatalog::status_table(const TableSchema& schema) const {
  std::ostringstream ss;
  ss << "index status for " << schema.name << "\n";
  for (const auto& column : schema.columns) {
    if (column.primary || column.unique || column.indexed) {
      ss << column.name << ": " << IndexStore(root_, schema.name, column.name).status_line() << "\n";
    }
  }
  return ss.str();
}

void IndexCatalog::rebuild_table(const TableSchema& schema, const std::vector<StoredRow>& rows) const {
  for (const auto& column : schema.columns) if (column.primary || column.unique || column.indexed) IndexStore(root_, schema.name, column.name).reset();
  for (const auto& stored : rows) append_row(schema, stored.row, stored.row_id);
}
}
