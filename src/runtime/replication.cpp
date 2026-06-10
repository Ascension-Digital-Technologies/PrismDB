#include "runtime/replication.hpp"
#include <algorithm>
#include <fstream>
#include <mutex>
#include <sstream>

namespace prism {
namespace {
std::mutex g_mu;
ReplicationConfig g_cfg;
std::filesystem::path cfg_path(const std::filesystem::path& root) { return root / "replication" / "replication.cfg"; }
std::filesystem::path stream_path(const std::filesystem::path& root) { return root / "replication" / "wal-stream.meta"; }
std::string trim(std::string s){ while(!s.empty() && (s.back()=='\n'||s.back()=='\r'||s.back()==' '||s.back()=='\t')) s.pop_back(); while(!s.empty() && (s.front()==' '||s.front()=='\t')) s.erase(s.begin()); return s; }
uint64_t parse_u64(const std::string& v){ try { return static_cast<uint64_t>(std::stoull(v)); } catch(...) { return 0; } }
uint64_t latest_wal_lsn(const std::filesystem::path& root) {
  std::ifstream in(root / "wal" / "commit.meta");
  std::string tok;
  uint64_t last = 0;
  while (in >> tok) {
    auto p = tok.find("last_lsn=");
    if (p != std::string::npos) last = std::max(last, parse_u64(tok.substr(p + 9)));
  }
  return last;
}
uint64_t segment_count(const std::filesystem::path& root) {
  auto dir = root / "wal" / "segments";
  if(!std::filesystem::exists(dir)) return 0;
  uint64_t n = 0;
  for(auto& e : std::filesystem::directory_iterator(dir)) if(e.is_regular_file() && e.path().extension()==".walseg") ++n;
  return n;
}
}

void ReplicationManager::load(const std::filesystem::path& root) {
  std::lock_guard<std::mutex> lock(g_mu);
  g_cfg = {};
  std::ifstream in(cfg_path(root));
  std::string line;
  while(std::getline(in,line)){
    auto p=line.find(':'); if(p==std::string::npos) continue;
    auto k=trim(line.substr(0,p)); auto v=trim(line.substr(p+1));
    if(k=="role") g_cfg.role=v;
    else if(k=="follow_target") g_cfg.follow_target=v;
    else if(k=="read_only") g_cfg.read_only=(v=="true"||v=="1");
    else if(k=="applied_lsn") g_cfg.applied_lsn=parse_u64(v);
    else if(k=="source_lsn") g_cfg.source_lsn=parse_u64(v);
  }
  if(g_cfg.role.empty()) g_cfg.role="primary";
}

void ReplicationManager::save(const std::filesystem::path& root) {
  std::lock_guard<std::mutex> lock(g_mu);
  std::filesystem::create_directories(cfg_path(root).parent_path());
  std::ofstream out(cfg_path(root), std::ios::trunc);
  out << "role: " << g_cfg.role << "\n";
  out << "follow_target: " << g_cfg.follow_target << "\n";
  out << "read_only: " << (g_cfg.read_only ? "true" : "false") << "\n";
  out << "applied_lsn: " << g_cfg.applied_lsn << "\n";
  out << "source_lsn: " << g_cfg.source_lsn << "\n";
}

std::string ReplicationManager::status(const std::filesystem::path& root) {
  load(root);
  const auto cfg = config();
  const auto latest = latest_wal_lsn(root);
  const auto lag = latest > cfg.applied_lsn ? latest - cfg.applied_lsn : 0;
  std::ostringstream out;
  out << "replication=v1.1-v33\n";
  out << "role=" << cfg.role << "\n";
  out << "read_only=" << (cfg.read_only ? "true" : "false") << "\n";
  out << "follow_target=" << (cfg.follow_target.empty()?"none":cfg.follow_target) << "\n";
  out << "latest_local_lsn=" << latest << "\n";
  out << "applied_lsn=" << cfg.applied_lsn << "\n";
  out << "source_lsn=" << cfg.source_lsn << "\n";
  out << "replica_lag_lsn=" << lag << "\n";
  out << "wal_segments=" << segment_count(root) << "\n";
  out << "streaming=wal-segment-metadata-foundation\n";
  out << "snapshot_shipping=metadata-foundation\n";
  out << "read_replica_mode=" << (cfg.role == "replica" && cfg.read_only ? "enabled" : "disabled") << "\n";
  out << "features=primary-to-replica-wal-stream,snapshot-shipping-foundation,read-only-replica,promote,lag-metrics\n";
  return out.str();
}

std::string ReplicationManager::follow(const std::filesystem::path& root, const std::string& target) {
  load(root);
  { std::lock_guard<std::mutex> lock(g_mu); g_cfg.role="replica"; g_cfg.follow_target=target; g_cfg.read_only=true; g_cfg.source_lsn=latest_wal_lsn(root); }
  save(root);
  return "replica following " + target;
}

std::string ReplicationManager::promote(const std::filesystem::path& root) {
  load(root);
  { std::lock_guard<std::mutex> lock(g_mu); g_cfg.role="primary"; g_cfg.follow_target.clear(); g_cfg.read_only=false; g_cfg.applied_lsn=latest_wal_lsn(root); g_cfg.source_lsn=g_cfg.applied_lsn; }
  save(root);
  return "replica promoted to primary";
}

std::string ReplicationManager::mark_wal_stream(const std::filesystem::path& root, uint64_t last_lsn, uint64_t records, uint64_t bytes) {
  std::filesystem::create_directories(stream_path(root).parent_path());
  std::ofstream out(stream_path(root), std::ios::app);
  out << "wal_stream last_lsn=" << last_lsn << " records=" << records << " bytes=" << bytes << "\n";
  return "wal stream metadata recorded";
}

bool ReplicationManager::read_only_replica() { return config().read_only && config().role == "replica"; }
ReplicationConfig ReplicationManager::config() { std::lock_guard<std::mutex> lock(g_mu); return g_cfg; }
}
