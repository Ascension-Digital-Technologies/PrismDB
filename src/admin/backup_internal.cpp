#include "admin/backup_internal.hpp"
#include "runtime/hash.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

namespace prism::backup_internal {
bool should_skip(const std::filesystem::path& rel) {
  const auto s = rel.generic_string();
  return s == "PRISMDB_BACKUP_MANIFEST.txt" ||
         s == "PRISMDB_BACKUP_MANIFEST.v2" ||
         s == "PRISMDB_BACKUP_MANIFEST.v3" ||
         s.rfind("backups/", 0) == 0;
}

std::filesystem::path state_path(const std::filesystem::path& root) {
  return root / "backups" / "incremental-state.v3";
}

std::filesystem::path chain_catalog_path(const std::filesystem::path& root) {
  return root / "backups" / "chain-catalog.v4";
}

std::filesystem::path restore_ops_dir(const std::filesystem::path& root) {
  const auto name = root.filename().empty() ? std::string("prismdb") : root.filename().string();
  return root.parent_path() / (name + ".restore-ops");
}

std::filesystem::path restore_journal_path(const std::filesystem::path& root) {
  return restore_ops_dir(root) / "restore-journal.v5";
}

std::filesystem::path restore_rollback_path(const std::filesystem::path& root) {
  return restore_ops_dir(root) / "last-rollback";
}

std::vector<uint8_t> read_file_bytes(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string file_hash(const std::filesystem::path& p) {
  const auto bytes = read_file_bytes(p);
  return hex64(fnv1a64(std::span<const uint8_t>(bytes.data(), bytes.size())));
}

BackupState scan_state_file(const std::filesystem::path& file) {
  BackupState out;
  std::ifstream in(file);
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("file=", 0) != 0) continue;
    auto bpos = line.find(" bytes=");
    auto hpos = line.find(" hash=");
    if (bpos == std::string::npos || hpos == std::string::npos) continue;
    BackupFileInfo info;
    info.relative = line.substr(5, bpos - 5);
    info.bytes = static_cast<uint64_t>(std::stoull(line.substr(bpos + 7, hpos - (bpos + 7))));
    auto end_hash = line.find(' ', hpos + 6);
    info.hash = line.substr(hpos + 6, end_hash == std::string::npos ? std::string::npos : end_hash - (hpos + 6));
    out[info.relative.generic_string()] = info;
  }
  return out;
}

std::map<std::string, std::string> read_manifest_kv(const std::filesystem::path& backup) {
  std::map<std::string, std::string> kv;
  const auto v3 = backup / "PRISMDB_BACKUP_MANIFEST.v3";
  const auto v2 = backup / "PRISMDB_BACKUP_MANIFEST.v2";
  std::ifstream in(std::filesystem::exists(v3) ? v3 : v2);
  std::string line;
  while (std::getline(in, line)) {
    const auto eq = line.find('=');
    if (eq == std::string::npos || line.rfind("file=", 0) == 0) continue;
    kv[line.substr(0, eq)] = line.substr(eq + 1);
  }
  return kv;
}

std::vector<BackupFileInfo> scan_source_files(const std::filesystem::path& from, const BackupState* previous) {
  std::vector<BackupFileInfo> files;
  if (!std::filesystem::exists(from)) return files;
  for (auto& e : std::filesystem::recursive_directory_iterator(from)) {
    const auto rel = std::filesystem::relative(e.path(), from);
    if (should_skip(rel) || !e.is_regular_file()) continue;
    BackupFileInfo info;
    info.relative = rel;
    info.bytes = std::filesystem::file_size(e.path());
    info.hash = file_hash(e.path());
    if (previous) {
      auto it = previous->find(info.relative.generic_string());
      info.changed = it == previous->end() || it->second.bytes != info.bytes || it->second.hash != info.hash;
    }
    files.push_back(std::move(info));
  }
  std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
    return a.relative.generic_string() < b.relative.generic_string();
  });
  return files;
}

std::vector<std::filesystem::path> scan_deleted_files(const BackupState& previous, const std::vector<BackupFileInfo>& current) {
  std::map<std::string, bool> present;
  for (const auto& f : current) present[f.relative.generic_string()] = true;
  std::vector<std::filesystem::path> deleted;
  for (const auto& [rel, info] : previous) {
    if (!present.count(rel)) deleted.push_back(info.relative);
  }
  std::sort(deleted.begin(), deleted.end(), [](const auto& a, const auto& b) {
    return a.generic_string() < b.generic_string();
  });
  return deleted;
}

std::vector<BackupFileInfo> copy_tree_with_manifest(const std::filesystem::path& from, const std::filesystem::path& to) {
  auto files = scan_source_files(from);
  std::filesystem::create_directories(to);
  for (const auto& f : files) {
    const auto src = from / f.relative;
    const auto dst = to / f.relative;
    std::filesystem::create_directories(dst.parent_path());
    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing);
  }
  return files;
}

std::vector<BackupFileInfo> copy_changed_files(const std::filesystem::path& from, const std::filesystem::path& to, const std::vector<BackupFileInfo>& files) {
  std::vector<BackupFileInfo> changed;
  std::filesystem::create_directories(to);
  for (const auto& f : files) {
    if (!f.changed) continue;
    const auto src = from / f.relative;
    const auto dst = to / f.relative;
    std::filesystem::create_directories(dst.parent_path());
    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing);
    changed.push_back(f);
  }
  return changed;
}

std::vector<BackupFileInfo> scan_manifest_files(const std::filesystem::path& backup) {
  const auto v3 = backup / "PRISMDB_BACKUP_MANIFEST.v3";
  const auto v2 = backup / "PRISMDB_BACKUP_MANIFEST.v2";
  std::ifstream in(std::filesystem::exists(v3) ? v3 : v2);
  std::vector<BackupFileInfo> out;
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("file=", 0) != 0) continue;
    auto bpos = line.find(" bytes=");
    auto hpos = line.find(" hash=");
    if (bpos == std::string::npos || hpos == std::string::npos) continue;
    BackupFileInfo info;
    info.relative = line.substr(5, bpos - 5);
    info.bytes = static_cast<uint64_t>(std::stoull(line.substr(bpos + 7, hpos - (bpos + 7))));
    auto cpos = line.find(" changed=", hpos + 6);
    info.hash = line.substr(hpos + 6, cpos == std::string::npos ? std::string::npos : cpos - (hpos + 6));
    if (cpos != std::string::npos) info.changed = line.substr(cpos + 9) != "false";
    out.push_back(std::move(info));
  }
  return out;
}

std::vector<std::filesystem::path> scan_manifest_deletions(const std::filesystem::path& backup) {
  const auto v3 = backup / "PRISMDB_BACKUP_MANIFEST.v3";
  std::ifstream in(v3);
  std::vector<std::filesystem::path> out;
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("deleted_file=", 0) == 0) out.emplace_back(line.substr(13));
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    return a.generic_string() < b.generic_string();
  });
  return out;
}

std::string now_id() {
  std::atomic<uint64_t> last{0};
  const auto ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
  uint64_t prev = last.load(std::memory_order_relaxed);
  uint64_t next = ms;
  do {
    next = std::max(ms, prev + 1);
  } while (!last.compare_exchange_weak(prev, next, std::memory_order_relaxed, std::memory_order_relaxed));
  return std::to_string(next);
}

uint64_t total_bytes(const std::vector<BackupFileInfo>& files) {
  uint64_t n = 0;
  for (const auto& f : files) n += f.bytes;
  return n;
}

void write_state_file(const std::filesystem::path& root, const std::vector<BackupFileInfo>& files, const std::string& backup_id) {
  const auto path = state_path(root);
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::trunc);
  out << "PRISMDB_INCREMENTAL_STATE_V3\n";
  out << "last_backup_id=" << backup_id << "\n";
  out << "tracked_files=" << files.size() << "\n";
  for (const auto& f : files) {
    out << "file=" << f.relative.generic_string() << " bytes=" << f.bytes << " hash=" << f.hash << "\n";
  }
}

void write_v2_manifest(const std::filesystem::path& destination, const std::filesystem::path& source, const std::vector<BackupFileInfo>& files, const std::string& id) {
  std::ofstream manifest(destination / "PRISMDB_BACKUP_MANIFEST.v2", std::ios::trunc);
  manifest << "PRISMDB_BACKUP_V2\n";
  manifest << "backup_id=" << id << "\n";
  manifest << "source=" << source.string() << "\n";
  manifest << "files=" << files.size() << "\n";
  manifest << "bytes=" << total_bytes(files) << "\n";
  manifest << "encrypted_metadata=true\n";
  manifest << "incremental_manifest=foundation\n";
  manifest << "point_in_time_recovery=foundation\n";
  for (const auto& f : files) {
    manifest << "file=" << f.relative.generic_string() << " bytes=" << f.bytes << " hash=" << f.hash << "\n";
  }
  std::ofstream legacy(destination / "PRISMDB_BACKUP_MANIFEST.txt", std::ios::trunc);
  legacy << "PRISMDB_BACKUP_V2\nfiles=" << files.size() << "\nsource=" << source.string() << "\n";
}

void write_v3_manifest(const std::filesystem::path& destination, const std::filesystem::path& source, const std::vector<BackupFileInfo>& all_files, const std::vector<BackupFileInfo>& changed_files, const std::vector<std::filesystem::path>& deleted_files, const std::string& id, bool had_base_state) {
  const auto archive_manifest = source / "wal" / "archive.manifest";
  std::ofstream manifest(destination / "PRISMDB_BACKUP_MANIFEST.v3", std::ios::trunc);
  manifest << "PRISMDB_BACKUP_V3\n";
  manifest << "backup_id=" << id << "\n";
  manifest << "backup_mode=incremental\n";
  manifest << "source=" << source.string() << "\n";
  manifest << "files=" << changed_files.size() << "\n";
  manifest << "tracked_files=" << all_files.size() << "\n";
  manifest << "changed_files=" << changed_files.size() << "\n";
  manifest << "deleted_files=" << deleted_files.size() << "\n";
  manifest << "bytes=" << total_bytes(changed_files) << "\n";
  manifest << "base_state=" << (had_base_state ? "present" : "bootstrap-full-incremental") << "\n";
  manifest << "wal_archive_manifest=" << (std::filesystem::exists(archive_manifest) ? "present" : "absent") << "\n";
  manifest << "point_in_time_recovery=v0.84\n";
  manifest << "restore_plan=required-for-incremental\n";
  for (const auto& f : changed_files) {
    manifest << "file=" << f.relative.generic_string() << " bytes=" << f.bytes << " hash=" << f.hash << " changed=true\n";
  }
  for (const auto& rel : deleted_files) {
    manifest << "deleted_file=" << rel.generic_string() << "\n";
  }
}

bool manifest_is_incremental(const std::filesystem::path& backup) {
  auto kv = read_manifest_kv(backup);
  auto it = kv.find("backup_mode");
  return it != kv.end() && it->second == "incremental";
}

uint64_t parse_u64_or_zero(const std::map<std::string, std::string>& kv, const std::string& key) {
  auto it = kv.find(key);
  if (it == kv.end()) return 0;
  try { return static_cast<uint64_t>(std::stoull(it->second)); } catch (...) { return 0; }
}

bool has_backup_manifest(const std::filesystem::path& p) {
  return std::filesystem::exists(p / "PRISMDB_BACKUP_MANIFEST.v2") ||
         std::filesystem::exists(p / "PRISMDB_BACKUP_MANIFEST.v3");
}

std::vector<std::filesystem::path> discover_backup_entries(const std::filesystem::path& chain_root) {
  std::vector<std::filesystem::path> out;
  if (has_backup_manifest(chain_root)) out.push_back(chain_root);
  if (std::filesystem::exists(chain_root) && std::filesystem::is_directory(chain_root)) {
    for (const auto& e : std::filesystem::directory_iterator(chain_root)) {
      if (e.is_directory() && has_backup_manifest(e.path())) out.push_back(e.path());
    }
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    return a.generic_string() < b.generic_string();
  });
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

void append_chain_catalog(const std::filesystem::path& root, const std::filesystem::path& backup_path, const std::string& id, const std::string& mode, uint64_t files, uint64_t bytes) {
  const auto path = chain_catalog_path(root);
  std::filesystem::create_directories(path.parent_path());
  const bool fresh = !std::filesystem::exists(path);
  std::ofstream out(path, std::ios::app);
  if (fresh) out << "PRISMDB_BACKUP_CHAIN_CATALOG_V4\n";
  out << "entry backup_id=" << id
      << " mode=" << mode
      << " path=" << backup_path.generic_string()
      << " files=" << files
      << " bytes=" << bytes << "\n";
}

BackupChainEntry make_chain_entry(const std::filesystem::path& path, bool verify_ok) {
  const auto kv = read_manifest_kv(path);
  BackupChainEntry e;
  e.path = path;
  e.backup_id = kv.count("backup_id") ? kv.at("backup_id") : path.filename().generic_string();
  e.mode = (kv.count("backup_mode") && kv.at("backup_mode") == "incremental") ? "incremental" : "full";
  e.version = std::filesystem::exists(path / "PRISMDB_BACKUP_MANIFEST.v3") ? "3" : (std::filesystem::exists(path / "PRISMDB_BACKUP_MANIFEST.v2") ? "2" : "unknown");
  e.files = parse_u64_or_zero(kv, "files");
  e.bytes = parse_u64_or_zero(kv, "bytes");
  e.verify_ok = verify_ok;
  e.wal_archive_present = std::filesystem::exists(path / "wal" / "archive.manifest") || (kv.count("wal_archive_manifest") && kv.at("wal_archive_manifest") == "present");
  return e;
}

RestoreChainSelection select_restore_chain(const std::vector<BackupChainEntry>& sorted_entries, const std::string& requested_target) {
  RestoreChainSelection selected;
  selected.all_verified = !sorted_entries.empty();
  if (sorted_entries.empty()) return selected;
  selected.target_backup_id = requested_target.empty() ? sorted_entries.back().backup_id : requested_target;

  for (const auto& e : sorted_entries) {
    if (e.mode == "full") {
      selected.base = e.path;
      selected.saw_base = true;
      selected.incrementals.clear();
      selected.all_verified = e.verify_ok;
    } else if (selected.saw_base) {
      selected.incrementals.push_back(e.path);
      selected.all_verified = selected.all_verified && e.verify_ok;
    }

    if (e.backup_id == selected.target_backup_id) {
      selected.target_found = true;
      break;
    }
  }

  if (requested_target.empty()) selected.target_found = selected.saw_base;
  return selected;
}

std::string join_paths(const std::vector<std::filesystem::path>& paths) {
  if (paths.empty()) return "none";
  std::ostringstream out;
  for (std::size_t i = 0; i < paths.size(); ++i) {
    if (i) out << ",";
    out << paths[i].generic_string();
  }
  return out.str();
}

FileCount count_tree(const std::filesystem::path& root) {
  FileCount out;
  if (!std::filesystem::exists(root)) return out;
  for (const auto& e : std::filesystem::recursive_directory_iterator(root)) {
    if (e.is_regular_file()) {
      ++out.files;
      out.bytes += std::filesystem::file_size(e.path());
    }
  }
  return out;
}

void move_directory_contents(const std::filesystem::path& from, const std::filesystem::path& to) {
  std::filesystem::create_directories(to);
  if (!std::filesystem::exists(from)) return;
  for (auto& e : std::filesystem::directory_iterator(from)) {
    const auto dst = to / e.path().filename();
    std::filesystem::remove_all(dst);
    std::filesystem::rename(e.path(), dst);
  }
}

void write_restore_journal(const std::filesystem::path& root,
                                  const std::string& status,
                                  const std::string& phase,
                                  const std::filesystem::path& chain_root,
                                  const RestoreChainSelection& selected,
                                  uint64_t files,
                                  uint64_t bytes,
                                  bool rollback_available) {
  const auto ops = restore_ops_dir(root);
  std::filesystem::create_directories(ops);
  std::ofstream out(restore_journal_path(root), std::ios::trunc);
  out << "PRISMDB_RESTORE_JOURNAL_V5\n";
  out << "status=" << status << "\n";
  out << "phase=" << phase << "\n";
  out << "chain_root=" << chain_root.generic_string() << "\n";
  out << "target_backup_id=" << selected.target_backup_id << "\n";
  out << "base_backup=" << (selected.saw_base ? selected.base.generic_string() : "missing") << "\n";
  out << "incrementals=" << selected.incrementals.size() << "\n";
  out << "files=" << files << "\n";
  out << "bytes=" << bytes << "\n";
  out << "rollback_available=" << (rollback_available ? "true" : "false") << "\n";
  out << "rollback_path=" << restore_rollback_path(root).generic_string() << "\n";
}

std::map<std::string, std::string> read_restore_journal(const std::filesystem::path& root) {
  std::map<std::string, std::string> kv;
  std::ifstream in(restore_journal_path(root));
  std::string line;
  while (std::getline(in, line)) {
    const auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    kv[line.substr(0, eq)] = line.substr(eq + 1);
  }
  return kv;
}


uint64_t count_state_entries(const std::filesystem::path& file) {
  return static_cast<uint64_t>(scan_state_file(file).size());
}

void apply_backup_payload_to_stage(const std::filesystem::path& backup, const std::filesystem::path& stage) {
  const auto files = scan_manifest_files(backup);
  for (const auto& f : files) {
    const auto src = backup / f.relative;
    const auto dst = stage / f.relative;
    if (!std::filesystem::exists(src)) continue;
    std::filesystem::create_directories(dst.parent_path());
    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing);
  }
  for (const auto& rel : scan_manifest_deletions(backup)) {
    std::filesystem::remove_all(stage / rel);
  }
}


RestorePreflightStats compare_restore_stage(const std::filesystem::path& root, const std::filesystem::path& stage, const RestoreChainSelection& selected) {
  RestorePreflightStats stats;
  const auto staged = scan_source_files(stage);
  const auto current = scan_source_files(root);
  std::map<std::string, BackupFileInfo> current_map;
  std::map<std::string, bool> staged_map;
  for (const auto& f : current) current_map[f.relative.generic_string()] = f;
  for (const auto& f : staged) {
    staged_map[f.relative.generic_string()] = true;
    ++stats.stage_files;
    stats.stage_bytes += f.bytes;
    auto it = current_map.find(f.relative.generic_string());
    if (it == current_map.end() || it->second.bytes != f.bytes || it->second.hash != f.hash) ++stats.would_write_files;
  }
  for (const auto& f : current) {
    if (!staged_map.count(f.relative.generic_string())) ++stats.would_delete_files;
  }
  stats.tombstones += scan_manifest_deletions(selected.base).size();
  for (const auto& inc : selected.incrementals) stats.tombstones += scan_manifest_deletions(inc).size();
  return stats;
}

FileCount replace_directory_contents_with_rollback(const std::filesystem::path& target, const std::filesystem::path& staged) {
  const auto rollback = restore_rollback_path(target);
  const auto old_current = restore_ops_dir(target) / "previous-current";
  std::filesystem::create_directories(restore_ops_dir(target));
  std::filesystem::remove_all(old_current);
  std::filesystem::remove_all(rollback);
  std::filesystem::create_directories(rollback);
  if (std::filesystem::exists(target)) move_directory_contents(target, rollback);
  std::filesystem::create_directories(target);
  move_directory_contents(staged, target);
  return count_tree(rollback);
}
} // namespace prism::backup_internal
