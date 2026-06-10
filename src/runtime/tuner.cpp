#include "runtime/tuner.hpp"
#include <algorithm>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

namespace prism {
namespace {
std::mutex g_mutex;
TunerConfig g_config;

std::filesystem::path config_path(const std::filesystem::path& root) {
  return root / "runtime" / "tuner.cfg";
}

static std::string trim(std::string s) {
  while (!s.empty() && (s.back()=='\r' || s.back()=='\n' || s.back()==' ' || s.back()=='\t')) s.pop_back();
  while (!s.empty() && (s.front()==' ' || s.front()=='\t')) s.erase(s.begin());
  return s;
}

static std::size_t to_size(const std::string& value, std::size_t fallback) {
  try { return std::max<std::size_t>(1, std::stoull(value)); } catch (...) { return fallback; }
}

static unsigned to_unsigned(const std::string& value, unsigned fallback) {
  try { return std::max(1u, static_cast<unsigned>(std::stoul(value))); } catch (...) { return fallback; }
}

static void apply_profile_defaults(TunerConfig& c) {
  const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
  if (c.profile == "throughput") {
    c.workers = std::max(1u, hw);
    c.scan_threshold = 2048;
    c.emit_threshold = 4096;
    c.min_rows_per_tile = 512;
    c.write_batch_size = 4096;
    c.compaction_threshold_rows = 50000;
    c.wal_group_interval_ms = 5;
  } else if (c.profile == "latency") {
    c.workers = std::max(1u, std::min(hw, 4u));
    c.scan_threshold = 8192;
    c.emit_threshold = 8192;
    c.min_rows_per_tile = 2048;
    c.write_batch_size = 256;
    c.compaction_threshold_rows = 20000;
    c.wal_group_interval_ms = 0;
  } else {
    c.profile = "balanced";
    c.workers = std::max(1u, hw > 1 ? hw - 1 : hw);
    c.scan_threshold = 4096;
    c.emit_threshold = 4096;
    c.min_rows_per_tile = 1024;
    c.write_batch_size = 1000;
    c.compaction_threshold_rows = 30000;
    c.wal_group_interval_ms = 2;
  }
}

static uint64_t count_history_rows(const std::filesystem::path& root) {
  std::ifstream in(root / "reports" / "benchmark-history.csv");
  std::string line;
  uint64_t lines = 0;
  while (std::getline(in, line)) if (!line.empty()) ++lines;
  return lines > 0 ? lines - 1 : 0;
}

static std::string latest_history_line(const std::filesystem::path& root) {
  std::ifstream in(root / "reports" / "benchmark-history.csv");
  std::string line, last;
  while (std::getline(in, line)) if (!line.empty()) last = line;
  return last;
}
}

void RuntimeTuner::load(const std::filesystem::path& root) {
  std::lock_guard<std::mutex> guard(g_mutex);
  TunerConfig cfg;
  apply_profile_defaults(cfg);
  std::ifstream in(config_path(root));
  std::string line;
  while (std::getline(in, line)) {
    line = trim(line);
    if (line.empty() || line.front() == '#') continue;
    auto p = line.find(':');
    if (p == std::string::npos) continue;
    auto key = trim(line.substr(0, p));
    auto value = trim(line.substr(p + 1));
    if (key == "enabled") cfg.enabled = (value == "true" || value == "1" || value == "yes");
    else if (key == "profile") { cfg.profile = value; apply_profile_defaults(cfg); }
    else if (key == "workers") cfg.workers = to_unsigned(value, cfg.workers);
    else if (key == "scan_threshold") cfg.scan_threshold = to_size(value, cfg.scan_threshold);
    else if (key == "emit_threshold") cfg.emit_threshold = to_size(value, cfg.emit_threshold);
    else if (key == "min_rows_per_tile") cfg.min_rows_per_tile = to_size(value, cfg.min_rows_per_tile);
    else if (key == "write_batch_size") cfg.write_batch_size = to_size(value, cfg.write_batch_size);
    else if (key == "compaction_threshold_rows") cfg.compaction_threshold_rows = to_size(value, cfg.compaction_threshold_rows);
    else if (key == "wal_group_interval_ms") cfg.wal_group_interval_ms = to_size(value, cfg.wal_group_interval_ms);
  }
  g_config = cfg;
}

void RuntimeTuner::save(const std::filesystem::path& root) {
  std::lock_guard<std::mutex> guard(g_mutex);
  std::filesystem::create_directories(config_path(root).parent_path());
  std::ofstream out(config_path(root), std::ios::trunc);
  out << "enabled: " << (g_config.enabled ? "true" : "false") << "\n";
  out << "profile: " << g_config.profile << "\n";
  out << "workers: " << g_config.workers << "\n";
  out << "scan_threshold: " << g_config.scan_threshold << "\n";
  out << "emit_threshold: " << g_config.emit_threshold << "\n";
  out << "min_rows_per_tile: " << g_config.min_rows_per_tile << "\n";
  out << "write_batch_size: " << g_config.write_batch_size << "\n";
  out << "compaction_threshold_rows: " << g_config.compaction_threshold_rows << "\n";
  out << "wal_group_interval_ms: " << g_config.wal_group_interval_ms << "\n";
}

std::string RuntimeTuner::status(const std::filesystem::path& root) {
  const auto cfg = config();
  std::ostringstream out;
  out << "tuner=enabled\n";
  out << "active=" << (cfg.enabled ? "true" : "false") << "\n";
  out << "profile=" << cfg.profile << "\n";
  out << "workers=" << cfg.workers << "\n";
  out << "scan_threshold=" << cfg.scan_threshold << "\n";
  out << "emit_threshold=" << cfg.emit_threshold << "\n";
  out << "min_rows_per_tile=" << cfg.min_rows_per_tile << "\n";
  out << "write_batch_size=" << cfg.write_batch_size << "\n";
  out << "compaction_threshold_rows=" << cfg.compaction_threshold_rows << "\n";
  out << "wal_group_interval_ms=" << cfg.wal_group_interval_ms << "\n";
  out << "history_entries=" << count_history_rows(root) << "\n";
  const auto latest = latest_history_line(root);
  if (!latest.empty()) out << "latest_history=" << latest << "\n";
  out << "note=values are used as runtime defaults unless explicit PRISMDB_* environment overrides are set";
  return out.str();
}

std::string RuntimeTuner::enable(const std::filesystem::path& root, bool value) {
  { std::lock_guard<std::mutex> guard(g_mutex); g_config.enabled = value; }
  save(root);
  return std::string("tuner ") + (value ? "enabled" : "disabled");
}

std::string RuntimeTuner::set_profile(const std::filesystem::path& root, const std::string& profile) {
  if (profile != "throughput" && profile != "latency" && profile != "balanced") return "unknown tuner profile: " + profile;
  { std::lock_guard<std::mutex> guard(g_mutex); g_config.profile = profile; apply_profile_defaults(g_config); }
  save(root);
  return "tuner profile set to " + profile;
}

unsigned RuntimeTuner::workers(unsigned fallback) { auto c=config(); return c.enabled ? c.workers : fallback; }
std::size_t RuntimeTuner::scan_threshold(std::size_t fallback) { auto c=config(); return c.enabled ? c.scan_threshold : fallback; }
std::size_t RuntimeTuner::emit_threshold(std::size_t fallback) { auto c=config(); return c.enabled ? c.emit_threshold : fallback; }
std::size_t RuntimeTuner::min_rows_per_tile(std::size_t fallback) { auto c=config(); return c.enabled ? c.min_rows_per_tile : fallback; }
std::size_t RuntimeTuner::write_batch_size(std::size_t fallback) { auto c=config(); return c.enabled ? c.write_batch_size : fallback; }
std::size_t RuntimeTuner::compaction_threshold_rows(std::size_t fallback) { auto c=config(); return c.enabled ? c.compaction_threshold_rows : fallback; }
std::size_t RuntimeTuner::wal_group_interval_ms(std::size_t fallback) { auto c=config(); return c.enabled ? c.wal_group_interval_ms : fallback; }
TunerConfig RuntimeTuner::config() { std::lock_guard<std::mutex> guard(g_mutex); return g_config; }
}
