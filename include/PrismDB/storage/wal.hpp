#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <set>
#include <vector>
#include <mutex>
#include <fstream>
#include <memory>

namespace prism {
struct WalRecord {
  std::string table;
  std::vector<uint8_t> payload;
  uint64_t checksum = 0;
};

struct WalTransactionSummary {
  uint64_t begins = 0;
  uint64_t commits = 0;
  uint64_t rollbacks = 0;
  uint64_t commit_intents = 0;
  std::vector<uint64_t> interrupted_commit_intents;
  std::set<uint64_t> committed_tx_ids;
  std::set<uint64_t> rolled_back_tx_ids;
};

struct WalRuntimeStats {
  uint64_t append_calls = 0;
  uint64_t group_batches = 0;
  uint64_t records = 0;
  uint64_t bytes = 0;
  uint64_t flushes = 0;
  uint64_t next_lsn = 1;
  uint64_t last_lsn = 0;
  uint64_t commit_queue_enqueues = 0;
  uint64_t commit_queue_drains = 0;
  uint64_t queued_records = 0;
  uint64_t group_interval_ms = 0;
  uint64_t latency_samples = 0;
  uint64_t latency_total_us = 0;
  uint64_t latency_min_us = 0;
  uint64_t latency_max_us = 0;
  uint64_t segment_writes = 0;
  uint64_t segment_bytes = 0;
  uint64_t replay_cursor_lsn = 0;
  uint64_t corrupted_records = 0;
  uint64_t persistent_stream_opens = 0;
  uint64_t persistent_stream_reuses = 0;
  uint64_t commit_meta_writes = 0;
};

class WriteAheadLog {
public:
  explicit WriteAheadLog(std::filesystem::path root);
  void append(const std::string& table, const std::vector<uint8_t>& payload);
  void append_many(const std::string& table, const std::vector<std::vector<uint8_t>>& payloads);
  void append_event(const std::string& event, const std::string& detail);
  void set_durability_mode(const std::string& mode);
  std::string durability_mode() const;
  void flush();
  WalRuntimeStats stats() const;
  std::string status() const;
  std::string commit_status() const;
  std::string replay_status() const;
  std::string archive_status() const;
  std::string replay_verify() const;
  std::string recover_database() const;
  std::string checkpoint_pointer_status() const;
  bool verify() const;
  std::vector<WalRecord> records() const;
  WalTransactionSummary transaction_summary() const;
  const std::filesystem::path& path() const { return path_; }

private:
  std::filesystem::path root_;
  std::filesystem::path path_;
  std::filesystem::path segments_dir_;
  std::filesystem::path pointer_path_;
  mutable std::mutex mutex_;
  std::string durability_mode_ = "strict";
  WalRuntimeStats stats_{};
  mutable std::unique_ptr<std::ofstream> wal_stream_;
  mutable std::unique_ptr<std::ofstream> commit_meta_stream_;
};
}
