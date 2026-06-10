#pragma once

#include <chrono>
#include <filesystem>
#include <string>

namespace prismdb::mysql {

enum class SyncDirection { PullFromMysql, PushToMysql, Bidirectional };

struct BridgeConfig {
  std::string mysql_dsn;
  std::filesystem::path prismdb_data{"data"};
  SyncDirection direction{SyncDirection::PullFromMysql};
  std::chrono::milliseconds poll_interval{1000};
  bool once{true};
  bool dry_run{true};
};

struct BridgeStatus {
  bool ok{true};
  std::string mode;
  std::string checkpoint;
  std::string message;
};

BridgeStatus run_bridge_once(const BridgeConfig& config);
std::string bridge_direction_name(SyncDirection direction);

} // namespace prismdb::mysql
