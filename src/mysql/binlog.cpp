#include "mysql/binlog.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace prismdb::mysql {
namespace {
std::string trim(std::string s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.erase(s.begin());
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
  return s;
}

std::vector<std::string> split_pipe(const std::string& line) {
  std::vector<std::string> parts;
  std::string cur;
  for (char c : line) {
    if (c == '|') { parts.push_back(trim(cur)); cur.clear(); }
    else cur.push_back(c);
  }
  parts.push_back(trim(cur));
  return parts;
}
} // namespace

BinlogFollowerState read_binlog_checkpoint(const std::filesystem::path& checkpoint_file) {
  BinlogFollowerState state;
  std::ifstream in(checkpoint_file);
  if (!in) {
    state.warning = "checkpoint not found; follower will start from default position";
    return state;
  }
  std::string key;
  while (in >> key) {
    if (key == "file") in >> state.position.file;
    else if (key == "offset") in >> state.position.offset;
    else if (key == "gtid") in >> state.position.gtid;
  }
  return state;
}

void write_binlog_checkpoint(const std::filesystem::path& checkpoint_file, const BinlogPosition& position) {
  std::filesystem::create_directories(checkpoint_file.parent_path().empty() ? std::filesystem::path{"."} : checkpoint_file.parent_path());
  std::ofstream out(checkpoint_file, std::ios::trunc);
  out << "file " << position.file << '\n';
  out << "offset " << position.offset << '\n';
  if (!position.gtid.empty()) out << "gtid " << position.gtid << '\n';
}

BinlogPosition advance_binlog_position(BinlogPosition position, std::uint64_t bytes, std::string gtid) {
  position.offset += bytes;
  if (!gtid.empty()) position.gtid = std::move(gtid);
  return position;
}

BinlogDecodeStatus decode_mock_row_events(const std::filesystem::path& event_file) {
  BinlogDecodeStatus status;
  std::ifstream in(event_file);
  if (!in) {
    status.ok = false;
    status.message = "could not open binlog event file: " + event_file.string();
    return status;
  }
  std::string line;
  std::uint64_t pos = 4;
  while (std::getline(in, line)) {
    line = trim(line);
    if (line.empty() || line[0] == '#') continue;
    const auto parts = split_pipe(line);
    if (parts.size() < 3) {
      status.ok = false;
      status.message = "invalid mock binlog row event; expected TYPE|DATABASE|TABLE|SUMMARY";
      return status;
    }
    BinlogEventSummary event;
    event.type = parts[0];
    event.database = parts[1];
    event.table = parts[2];
    event.position = pos += static_cast<std::uint64_t>(line.size() + 1);
    event.summary = parts.size() >= 4 ? parts[3] : "row event decoded";
    if (event.type == "QUERY_EVENT" || event.type == "TABLE_MAP" || event.type == "WRITE_ROWS" || event.type == "UPDATE_ROWS" || event.type == "DELETE_ROWS" || event.type == "ROTATE_EVENT" || event.type == "GTID_EVENT" || event.type == "XID_EVENT") {
      // Supported compatibility event family for the v61 follower adapter.
    } else {
      event.summary += " (unknown event family retained for checkpoint safety)";
    }
    status.events.push_back(std::move(event));
  }
  status.message = "decoded " + std::to_string(status.events.size()) + " mock binlog row event(s)";
  return status;
}

BinlogFollowerState run_binlog_follower_once(const BinlogConfig& config) {
  auto state = read_binlog_checkpoint(config.checkpoint_file);
  state.warning.clear();
  BinlogEventSummary rotate;
  rotate.type = "HEARTBEAT";
  rotate.database = config.database;
  rotate.table = "";
  rotate.position = state.position.offset;
  rotate.summary = config.dry_run ? "dry-run follower heartbeat; no live MySQL socket opened" : "live follower socket handshake remains external-client gated in v61";
  state.events.push_back(std::move(rotate));
  const auto next = advance_binlog_position(state.position, 1);
  write_binlog_checkpoint(config.checkpoint_file, next);
  state.position = next;
  return state;
}

std::string render_binlog_state(const BinlogFollowerState& state) {
  std::ostringstream out;
  out << "file: " << state.position.file << '\n';
  out << "offset: " << state.position.offset << '\n';
  if (!state.position.gtid.empty()) out << "gtid: " << state.position.gtid << '\n';
  if (!state.warning.empty()) out << "warning: " << state.warning << '\n';
  out << "events: " << state.events.size() << '\n';
  for (const auto& event : state.events) {
    out << "event: " << event.type << " db=" << event.database << " table=" << event.table << " pos=" << event.position;
    if (!event.summary.empty()) out << " summary=" << event.summary;
    out << '\n';
  }
  return out.str();
}

std::string render_binlog_config(const BinlogConfig& config) {
  std::ostringstream out;
  out << "host: " << config.host << '\n';
  out << "port: " << config.port << '\n';
  out << "user: " << config.user << '\n';
  out << "database: " << config.database << '\n';
  out << "server_id: " << config.server_id << '\n';
  out << "checkpoint: " << config.checkpoint_file.string() << '\n';
  out << "mode: " << (config.dry_run ? "dry-run" : "live-placeholder") << '\n';
  return out.str();
}

} // namespace prismdb::mysql
