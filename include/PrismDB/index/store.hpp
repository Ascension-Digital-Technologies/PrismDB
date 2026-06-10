#pragma once
#include "query/ast.hpp"
#include "record/value.hpp"
#include "schema/schema.hpp"
#include "storage/table.hpp"
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace prism {

struct IndexEntry {
  std::string key;
  uint64_t row_id = 0;
};

struct IndexBlockStats {
  uint64_t entries = 0;
  uint64_t blocks = 0;
  uint64_t block_size = 0;
  uint64_t bytes = 0;
  bool block_index_present = false;
};

struct IndexPageStats {
  uint64_t entries = 0;
  uint64_t branch_pages = 0;
  uint64_t leaf_pages = 0;
  uint64_t page_size = 0;
  uint64_t bytes = 0;
  bool page_index_present = false;
};

class IndexStore {
public:
  IndexStore(std::filesystem::path root, std::string table, std::string column);

  void initialize() const;
  void reset() const;
  void append(const Value& value, uint64_t row_id) const;
  void append_many(const std::vector<std::pair<Value,uint64_t>>& entries) const;
  std::vector<uint64_t> lookup_equal(const Value& value) const;
  std::vector<uint64_t> lookup_range(const std::string& op, const Value& value) const;
  std::vector<uint64_t> scan_ordered(bool descending = false) const;
  bool contains(const Value& value) const;
  bool verify() const;
  IndexBlockStats block_stats() const;
  IndexPageStats page_stats() const;
  std::string status_line() const;

  static std::string block_cache_status();
  static bool is_equality_indexable(const Condition& condition);
  static std::string key_for_value(const Value& value);

private:
  std::filesystem::path path_;
};

class IndexCatalog {
public:
  explicit IndexCatalog(std::filesystem::path root);

  void initialize_table(const TableSchema& schema) const;
  void append_row(const TableSchema& schema, const Row& row, uint64_t row_id) const;
  void append_rows(const TableSchema& schema, const std::vector<std::pair<Row,uint64_t>>& rows) const;
  std::vector<uint64_t> lookup_equal(const TableSchema& schema, const std::string& column, const Value& value) const;
  std::vector<uint64_t> lookup_range(const TableSchema& schema, const std::string& column, const std::string& op, const Value& value) const;
  std::vector<uint64_t> scan_ordered(const TableSchema& schema, const std::string& column, bool descending = false) const;
  bool has_usable_index(const TableSchema& schema, const Condition& condition) const;
  bool has_index(const TableSchema& schema, const std::string& column) const;
  void enforce_unique_constraints(const TableSchema& schema, const Row& row) const;
  bool verify_table(const TableSchema& schema) const;
  std::string status_table(const TableSchema& schema) const;
  std::string cache_status() const;
  void rebuild_table(const TableSchema& schema, const std::vector<StoredRow>& rows) const;

private:
  std::filesystem::path root_;
};

}
