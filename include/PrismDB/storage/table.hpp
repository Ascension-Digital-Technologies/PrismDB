#pragma once
#include "record/value.hpp"
#include "query/vectorized.hpp"
#include "schema/schema.hpp"
#include <cstdint>
#include <filesystem>
#include <set>
#include <vector>
#include <string>
#include <optional>

namespace prism {
struct StoredRow { uint64_t row_id = 0; uint64_t tx_id = 0; Row row; };
struct RowVersionMeta { uint64_t row_id = 0; uint64_t tx_id = 0; uint8_t kind = 0; };
struct CompactionResult { uint64_t old_row_versions = 0; uint64_t old_tombstones = 0; uint64_t live_rows = 0; uint64_t removed_versions = 0; std::vector<StoredRow> compacted_rows; };
struct ScanResult { std::vector<uint64_t> row_ids; VectorizedScanStats stats; };

class TableFile{
public:
  TableFile(std::filesystem::path root,std::string name);
  void append(const TableSchema& s,const Row& r);
  void append_tx(const TableSchema& s,const Row& r,uint64_t tx_id);
  uint64_t append_encoded(const std::vector<uint8_t>& payload);
  uint64_t append_encoded_tx(const std::vector<uint8_t>& payload,uint64_t tx_id);
  uint64_t append_encoded_tx(const TableSchema& s,const std::vector<uint8_t>& payload,uint64_t tx_id);
  std::vector<uint64_t> append_encoded_batch_tx(const std::vector<std::vector<uint8_t>>& payloads,uint64_t tx_id);
  std::vector<uint64_t> append_encoded_batch_tx(const TableSchema& s,const std::vector<std::vector<uint8_t>>& payloads,uint64_t tx_id);
  void tombstone(uint64_t row_id) const;
  void tombstone_tx(uint64_t row_id,uint64_t tx_id) const;
  void tombstone_many_tx(const std::vector<uint64_t>& row_ids,uint64_t tx_id) const;
  bool is_live(uint64_t row_id) const;
  bool is_live_committed(uint64_t row_id,const std::set<uint64_t>& committed_tx_ids) const;
  std::vector<StoredRow> read_all_with_ids(const TableSchema& s) const;
  std::vector<StoredRow> read_all_with_ids_committed(const TableSchema& s,const std::set<uint64_t>& committed_tx_ids) const;
  std::vector<Row> read_all(const TableSchema& s) const;
  std::vector<Row> read_all_committed(const TableSchema& s,const std::set<uint64_t>& committed_tx_ids) const;
  std::vector<uint64_t> scan_matching_row_ids_committed(const TableSchema& s,size_t column_index,const std::string& op,const Value& value,const std::set<uint64_t>& committed_tx_ids) const;
  ScanResult scan_matching_row_ids_vectorized_committed(const TableSchema& s,size_t column_index,const std::string& op,const Value& value,const std::set<uint64_t>& committed_tx_ids) const;
  std::vector<Row> read_rows(const TableSchema& s, const std::vector<uint64_t>& row_ids) const;
  std::vector<Row> read_rows_committed(const TableSchema& s, const std::vector<uint64_t>& row_ids,const std::set<uint64_t>& committed_tx_ids) const;
  std::optional<StoredRow> read_one_with_id_committed(const TableSchema& s, uint64_t row_id,const std::set<uint64_t>& committed_tx_ids) const;
  std::optional<StoredRow> read_latest_live_with_ids_committed(const TableSchema& s, const std::vector<uint64_t>& row_ids,const std::set<uint64_t>& committed_tx_ids) const;
  std::vector<StoredRow> read_rows_with_ids(const TableSchema& s, const std::vector<uint64_t>& row_ids) const;
  std::vector<StoredRow> read_rows_with_ids_committed(const TableSchema& s, const std::vector<uint64_t>& row_ids,const std::set<uint64_t>& committed_tx_ids) const;
  uint64_t count_rows() const;
  bool verify_transaction_metadata() const;
  uint64_t row_version_count() const;
  uint64_t tombstone_count() const;
  CompactionResult compact_committed(const TableSchema& s,const std::set<uint64_t>& committed_tx_ids) const;
  static std::string cache_status();
  static void reset_cache_stats();
private:
  std::filesystem::path root_;
  std::filesystem::path path_;
  std::filesystem::path tombstone_path_;
  std::filesystem::path meta_path_;
  std::filesystem::path offsets_path_;
  std::filesystem::path count_path_;
  std::vector<std::pair<uint64_t,uint64_t>> tombstones() const;
  std::vector<RowVersionMeta> row_meta() const;
  uint64_t tx_for_row(uint64_t row_id) const;
  uint64_t reserve_row_id() const;
  void write_row_count(uint64_t count) const;
  void rebuild_offsets_and_count() const;
  std::vector<uint64_t> row_offsets() const;
  std::vector<uint8_t> protect_payload(const TableSchema& s,const std::vector<uint8_t>& payload,uint64_t row_id) const;
  std::vector<uint8_t> unprotect_payload(const TableSchema& s,const std::vector<uint8_t>& payload,uint64_t row_id) const;
  static bool tx_committed(uint64_t tx_id,const std::set<uint64_t>& committed_tx_ids);
};
}
