#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace prismdb::mysql {

struct BinlogPosition {
  std::string file{"mysql-bin.000001"};
  std::uint64_t offset{4};
  std::string gtid;
};

struct BinlogConfig {
  std::string host{"127.0.0.1"};
  std::uint16_t port{3306};
  std::string user{"root"};
  std::string database;
  std::uint32_t server_id{6606};
  std::filesystem::path checkpoint_file{"data/mysql-binlog.checkpoint"};
  bool dry_run{true};
};

struct BinlogEventSummary {
  std::string type;
  std::string database;
  std::string table;
  std::uint64_t position{0};
  std::string summary;
};

struct BinlogFollowerState {
  BinlogPosition position;
  std::vector<BinlogEventSummary> events;
  std::string warning;
};

struct BinlogDecodeStatus {
  bool ok{true};
  std::string message;
  std::vector<BinlogEventSummary> events;
};

BinlogFollowerState read_binlog_checkpoint(const std::filesystem::path& checkpoint_file);
void write_binlog_checkpoint(const std::filesystem::path& checkpoint_file, const BinlogPosition& position);
BinlogPosition advance_binlog_position(BinlogPosition position, std::uint64_t bytes, std::string gtid = {});
BinlogDecodeStatus decode_mock_row_events(const std::filesystem::path& event_file);
BinlogFollowerState run_binlog_follower_once(const BinlogConfig& config);
std::string render_binlog_state(const BinlogFollowerState& state);
std::string render_binlog_config(const BinlogConfig& config);

} // namespace prismdb::mysql
