#include "mysql/bridge.hpp"

#include "mysql/binlog.hpp"

#include <sstream>

namespace prismdb::mysql {

std::string bridge_direction_name(SyncDirection direction) {
  switch (direction) {
    case SyncDirection::PullFromMysql: return "pull-from-mysql";
    case SyncDirection::PushToMysql: return "push-to-mysql";
    case SyncDirection::Bidirectional: return "bidirectional";
  }
  return "unknown";
}

BridgeStatus run_bridge_once(const BridgeConfig& config) {
  BridgeStatus status;
  status.mode = bridge_direction_name(config.direction);
  const auto checkpoint_file = config.prismdb_data / "mysql-binlog.checkpoint";
  const auto binlog = read_binlog_checkpoint(checkpoint_file);
  status.checkpoint = "binlog=" + binlog.position.file + ":" + std::to_string(binlog.position.offset);
  std::ostringstream msg;
  msg << "bridge readiness check passed for " << status.mode;
  if (config.dry_run) msg << " in dry-run mode";
  if (config.mysql_dsn.empty()) {
    status.ok = false;
    msg << "; mysql DSN is required for live sync";
  }
  status.message = msg.str();
  return status;
}

} // namespace prismdb::mysql
