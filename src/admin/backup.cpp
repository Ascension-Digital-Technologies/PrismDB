#include "admin/backup.hpp"
#include "admin/backup_internal.hpp"
#include "runtime/hash.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

namespace prism {
using namespace backup_internal;
BackupManager::BackupManager(std::filesystem::path root) : root_(std::move(root)) {}

std::string BackupManager::backup_to(const std::filesystem::path& destination) const {
  std::filesystem::remove_all(destination);
  std::filesystem::create_directories(destination);
  const auto files = copy_tree_with_manifest(root_, destination);
  const auto id = now_id();
  write_v2_manifest(destination, root_, files, id);
  write_state_file(root_, files, id);
  append_chain_catalog(root_, destination, id, "full", files.size(), total_bytes(files));
  return "backup complete: " + destination.string() + " version=2 files=" + std::to_string(files.size()) + " bytes=" + std::to_string(total_bytes(files)) + " backup_id=" + id;
}

std::string BackupManager::backup_incremental_to(const std::filesystem::path& destination) const {
  const auto previous_path = state_path(root_);
  const bool had_base_state = std::filesystem::exists(previous_path);
  const auto previous = scan_state_file(previous_path);
  const auto all_files = scan_source_files(root_, had_base_state ? &previous : nullptr);
  const auto deleted_files = had_base_state ? scan_deleted_files(previous, all_files) : std::vector<std::filesystem::path>{};
  std::filesystem::remove_all(destination);
  std::filesystem::create_directories(destination);
  const auto changed_files = copy_changed_files(root_, destination, all_files);
  const auto id = now_id();
  write_v3_manifest(destination, root_, all_files, changed_files, deleted_files, id, had_base_state);
  write_state_file(root_, all_files, id);
  append_chain_catalog(root_, destination, id, "incremental", changed_files.size(), total_bytes(changed_files));
  return "incremental backup complete: " + destination.string() + " version=3 changed_files=" + std::to_string(changed_files.size()) + " deleted_files=" + std::to_string(deleted_files.size()) + " tracked_files=" + std::to_string(all_files.size()) + " bytes=" + std::to_string(total_bytes(changed_files)) + " backup_id=" + id + " base_state=" + (had_base_state ? "present" : "bootstrap-full-incremental");
}

std::string BackupManager::status() const {
  const auto dir = root_ / "backups";
  uint64_t backup_dirs = 0;
  if (std::filesystem::exists(dir)) {
    for (const auto& e : std::filesystem::directory_iterator(dir)) if (e.is_directory()) ++backup_dirs;
  }
  const auto sp = state_path(root_);
  std::ostringstream out;
  out << "backup_restore=v4\n";
  out << "root=" << root_.string() << "\n";
  out << "default_backup_dir=" << dir.string() << "\n";
  out << "backup_dirs=" << backup_dirs << "\n";
  out << "incremental_state=" << (std::filesystem::exists(sp) ? "present" : "missing") << "\n";
  out << "incremental_tracked_files=" << (std::filesystem::exists(sp) ? count_state_entries(sp) : 0) << "\n";
  out << "pitr_status=available\n";
  out << "features=consistent-snapshot,manifest-v2,manifest-v3,file-hashes,incremental-backup,changed-file-copy,backup-chain-catalog,backup-chain-verify,restore-verify,restore-dry-run,restore-plan,restore-chain-plan,restore-chain-preflight,restore-chain-execute,targeted-chain-restore,restore-journal-v5,restore-chain-rollback,incremental-delete-tombstones,point-in-time-recovery-plan,encrypted-metadata-foundation";
  return out.str();
}

std::string BackupManager::pitr_status() const {
  const auto archive_manifest = root_ / "wal" / "archive.manifest";
  const auto checkpoint_pointer = root_ / "wal" / "checkpoint.pointer";
  const auto sp = state_path(root_);
  std::ostringstream out;
  out << "pitr=v0.84\n";
  out << "pitr_hardened=v0.85-v33\n";
  out << "incremental_state=" << (std::filesystem::exists(sp) ? "present" : "missing") << "\n";
  out << "incremental_tracked_files=" << (std::filesystem::exists(sp) ? count_state_entries(sp) : 0) << "\n";
  out << "wal_archive_manifest=" << (std::filesystem::exists(archive_manifest) ? "present" : "missing") << "\n";
  out << "checkpoint_pointer=" << (std::filesystem::exists(checkpoint_pointer) ? "present" : "missing") << "\n";
  out << "restore_plan=base-backup-plus-incrementals-plus-wal-archive\n";
  out << "manifest_validation=required\n";
  out << "timeline_validation=backup-chain-plus-wal-lsn\n";
  out << "corruption_checks=file-hash-manifest-and-chain-catalog\n";
  out << "targeting=backup-id-and-wal-lsn-foundation";
  return out.str();
}

std::string BackupManager::chain_status() const {
  const auto catalog = chain_catalog_path(root_);
  uint64_t entries = 0, full = 0, incremental = 0, bytes = 0;
  std::string latest = "none";
  if (std::filesystem::exists(catalog)) {
    std::ifstream in(catalog);
    std::string line;
    while (std::getline(in, line)) {
      if (line.rfind("entry ", 0) != 0) continue;
      ++entries;
      if (line.find(" mode=incremental") != std::string::npos) ++incremental; else ++full;
      auto bpos = line.find(" bytes=");
      if (bpos != std::string::npos) {
        try { bytes += static_cast<uint64_t>(std::stoull(line.substr(bpos + 7))); } catch (...) {}
      }
      auto idpos = line.find("backup_id=");
      auto modepos = line.find(" mode=", idpos == std::string::npos ? 0 : idpos);
      if (idpos != std::string::npos) latest = line.substr(idpos + 10, modepos == std::string::npos ? std::string::npos : modepos - (idpos + 10));
    }
  }
  std::ostringstream out;
  out << "backup_chain=v0.89\n";
  out << "catalog=" << catalog.string() << "\n";
  out << "catalog_present=" << (std::filesystem::exists(catalog) ? "true" : "false") << "\n";
  out << "entries=" << entries << "\n";
  out << "full_backups=" << full << "\n";
  out << "incremental_backups=" << incremental << "\n";
  out << "catalog_bytes=" << bytes << "\n";
  out << "latest_backup_id=" << latest << "\n";
  out << "chain_verify=available\n";
  out << "restore_chain_plan=available\n";
  out << "targeted_chain_restore=available\n";
  out << "restore_chain_preflight=available\n";
  out << "restore_journal=available\n";
  out << "restore_chain_rollback=available";
  return out.str();
}

std::string BackupManager::chain_verify(const std::filesystem::path& chain_root) const {
  const auto paths = discover_backup_entries(chain_root);
  std::vector<BackupChainEntry> entries;
  uint64_t full = 0, incremental = 0, verified = 0, bytes = 0;
  for (const auto& path : paths) {
    const auto verify = restore_verify(path);
    auto entry = make_chain_entry(path, verify.find("passed") != std::string::npos);
    if (entry.mode == "incremental") ++incremental; else ++full;
    if (entry.verify_ok) ++verified;
    bytes += entry.bytes;
    entries.push_back(std::move(entry));
  }
  std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
    if (a.backup_id != b.backup_id) return a.backup_id < b.backup_id;
    return a.path.generic_string() < b.path.generic_string();
  });
  const bool chain_ok = !entries.empty() && full > 0 && verified == entries.size();
  std::ostringstream out;
  out << "backup_chain_verify=v0.89\n";
  out << "chain_root=" << chain_root.string() << "\n";
  out << "entries=" << entries.size() << "\n";
  out << "full_backups=" << full << "\n";
  out << "incremental_backups=" << incremental << "\n";
  out << "verified_entries=" << verified << "\n";
  out << "bytes=" << bytes << "\n";
  out << "chain_ok=" << (chain_ok ? "true" : "false") << "\n";
  out << "latest_backup_id=" << (entries.empty() ? "none" : entries.back().backup_id) << "\n";
  out << "pitr_ready=" << ((chain_ok && incremental > 0) ? "true" : "false") << "\n";
  for (const auto& e : entries) {
    out << "entry backup_id=" << e.backup_id
        << " mode=" << e.mode
        << " version=" << e.version
        << " verify=" << (e.verify_ok ? "pass" : "fail")
        << " files=" << e.files
        << " bytes=" << e.bytes
        << " wal_archive=" << (e.wal_archive_present ? "present" : "missing")
        << " path=" << e.path.generic_string() << "\n";
  }
  if (!chain_ok) out << "reason=requires-at-least-one-full-backup-and-all-manifests-verified";
  else out << "sequence=verify-chain,select-target-backup-id,restore-full-base,apply-incrementals-through-target,verify-wal-archive,replay-target,final-integrity-check";
  return out.str();
}

std::string BackupManager::verify_backup(const std::filesystem::path& backup) const { return restore_verify(backup); }

std::string BackupManager::restore_verify(const std::filesystem::path& backup) const {
  const auto has_v3 = std::filesystem::exists(backup / "PRISMDB_BACKUP_MANIFEST.v3");
  const auto has_v2 = std::filesystem::exists(backup / "PRISMDB_BACKUP_MANIFEST.v2");
  std::ifstream manifest(has_v3 ? backup / "PRISMDB_BACKUP_MANIFEST.v3" : backup / "PRISMDB_BACKUP_MANIFEST.v2");
  std::string magic;
  std::getline(manifest, magic);
  if ((!has_v3 && !has_v2) || (magic != "PRISMDB_BACKUP_V2" && magic != "PRISMDB_BACKUP_V3")) {
    return "backup verification failed: invalid manifest " + backup.string();
  }
  const auto files = scan_manifest_files(backup);
  uint64_t verified = 0;
  for (const auto& f : files) {
    const auto p = backup / f.relative;
    if (!std::filesystem::exists(p)) return "backup verification failed: missing " + f.relative.generic_string();
    if (std::filesystem::file_size(p) != f.bytes) return "backup verification failed: size mismatch " + f.relative.generic_string();
    if (file_hash(p) != f.hash) return "backup verification failed: hash mismatch " + f.relative.generic_string();
    ++verified;
  }
  return "backup verification passed: " + backup.string() + " version=" + (has_v3 ? "3" : "2") + " files=" + std::to_string(verified) + " bytes=" + std::to_string(total_bytes(files));
}

std::string BackupManager::restore_dry_run(const std::filesystem::path& backup) const {
  const auto verify = restore_verify(backup);
  if (verify.find("passed") == std::string::npos) return "restore dry-run failed: " + verify;
  const auto files = scan_manifest_files(backup);
  const auto mode = manifest_is_incremental(backup) ? std::string("incremental") : std::string("full");
  return "restore dry-run passed: " + backup.string() + " mode=" + mode + " files=" + std::to_string(files.size()) + " bytes=" + std::to_string(total_bytes(files)) + " action=no files changed";
}

std::string BackupManager::restore_plan(const std::filesystem::path& backup) const {
  const auto verify = restore_verify(backup);
  const auto files = scan_manifest_files(backup);
  const auto kv = read_manifest_kv(backup);
  uint64_t table_files = 0, wal_files = 0, index_files = 0, cache_files = 0, security_files = 0;
  for (const auto& f : files) {
    const auto rel = f.relative.generic_string();
    if (rel.rfind("tables/", 0) == 0) ++table_files;
    if (rel.rfind("wal/", 0) == 0 || rel.find(".wal") != std::string::npos || rel.find(".walseg") != std::string::npos) ++wal_files;
    if (rel.rfind("indexes/", 0) == 0 || rel.find(".aix") != std::string::npos || rel.find(".abx") != std::string::npos || rel.find(".abp") != std::string::npos) ++index_files;
    if (rel.rfind("cache/", 0) == 0) ++cache_files;
    if (rel.rfind("security/", 0) == 0 || rel.rfind("auth/", 0) == 0) ++security_files;
  }
  const bool incremental = manifest_is_incremental(backup);
  const bool verify_ok = verify.find("passed") != std::string::npos;
  const bool wal_archive_present = std::filesystem::exists(backup / "wal" / "archive.manifest") || (kv.count("wal_archive_manifest") && kv.at("wal_archive_manifest") == "present");
  std::ostringstream out;
  out << "restore_plan=v0.84\n";
  out << "backup=" << backup.string() << "\n";
  out << "verify=" << (verify_ok ? "pass" : "fail") << "\n";
  out << "backup_mode=" << (incremental ? "incremental" : "full") << "\n";
  out << "manifest_version=" << (std::filesystem::exists(backup / "PRISMDB_BACKUP_MANIFEST.v3") ? "3" : "2") << "\n";
  out << "files=" << files.size() << "\n";
  out << "deleted_files=" << scan_manifest_deletions(backup).size() << "\n";
  out << "bytes=" << total_bytes(files) << "\n";
  out << "table_files=" << table_files << "\n";
  out << "wal_files=" << wal_files << "\n";
  out << "index_files=" << index_files << "\n";
  out << "cache_files=" << cache_files << "\n";
  out << "security_files=" << security_files << "\n";
  out << "wal_archive_manifest=" << (wal_archive_present ? "present" : "missing") << "\n";
  out << "pitr_ready=" << ((wal_files > 0 || wal_archive_present) ? "true" : "false") << "\n";
  out << "sequence=verify-backup,restore-base,apply-incrementals,verify-wal-archive,replay-to-target-lsn,verify-audit-and-indexes\n";
  out << "safe_restore=" << (incremental ? "requires-base-backup" : "standalone-full-backup");
  return out.str();
}

std::string BackupManager::restore_chain_plan(const std::filesystem::path& chain_root, const std::string& target_backup_id) const {
  const auto paths = discover_backup_entries(chain_root);
  std::vector<BackupChainEntry> entries;
  for (const auto& path : paths) {
    const auto verify = restore_verify(path);
    entries.push_back(make_chain_entry(path, verify.find("passed") != std::string::npos));
  }
  std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
    if (a.backup_id != b.backup_id) return a.backup_id < b.backup_id;
    return a.path.generic_string() < b.path.generic_string();
  });
  const auto selected = select_restore_chain(entries, target_backup_id);
  const bool ready = selected.saw_base && selected.target_found && selected.all_verified;
  std::ostringstream out;
  out << "restore_chain_plan=v0.89\n";
  out << "chain_root=" << chain_root.string() << "\n";
  out << "entries=" << entries.size() << "\n";
  out << "target_backup_id=" << selected.target_backup_id << "\n";
  out << "target_found=" << (selected.target_found ? "true" : "false") << "\n";
  out << "verify=" << (selected.all_verified ? "pass" : "fail") << "\n";
  out << "ready=" << (ready ? "true" : "false") << "\n";
  out << "base_backup=" << (selected.saw_base ? selected.base.generic_string() : "missing") << "\n";
  out << "incremental_sequence=" << join_paths(selected.incrementals) << "\n";
  out << "restore_order=preflight-stage,base-backup,incremental-manifests-up-to-target,delete-tombstones,wal-archive,checkpoint-pointer,integrity-verify\n";
  out << "targeting=latest-or-explicit-backup-id; use restore chain plan/from \"path\" to \"backup_id\" for a bounded restore point\n";
  out << "safe_to_execute=" << (ready ? "true" : "false");
  if (!ready) out << "\nreason=missing-full-base-unverified-chain-entry-or-target-backup-id-not-found";
  return out.str();
}

std::string BackupManager::restore_chain_preflight(const std::filesystem::path& chain_root, const std::string& target_backup_id) const {
  const auto paths = discover_backup_entries(chain_root);
  std::vector<BackupChainEntry> entries;
  for (const auto& path : paths) {
    const auto verify = restore_verify(path);
    entries.push_back(make_chain_entry(path, verify.find("passed") != std::string::npos));
  }
  std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
    if (a.backup_id != b.backup_id) return a.backup_id < b.backup_id;
    return a.path.generic_string() < b.path.generic_string();
  });
  const auto selected = select_restore_chain(entries, target_backup_id);
  const bool ready = selected.saw_base && selected.target_found && selected.all_verified;
  std::ostringstream out;
  out << "restore_chain_preflight=v0.89\n";
  out << "chain_root=" << chain_root.string() << "\n";
  out << "entries=" << entries.size() << "\n";
  out << "target_backup_id=" << selected.target_backup_id << "\n";
  out << "target_found=" << (selected.target_found ? "true" : "false") << "\n";
  out << "verify=" << (selected.all_verified ? "pass" : "fail") << "\n";
  out << "ready=" << (ready ? "true" : "false") << "\n";
  out << "base_backup=" << (selected.saw_base ? selected.base.generic_string() : "missing") << "\n";
  out << "incremental_sequence=" << join_paths(selected.incrementals) << "\n";
  if (!ready) {
    out << "stage_files=0\n";
    out << "stage_bytes=0\n";
    out << "would_write_files=0\n";
    out << "would_delete_files=0\n";
    out << "tombstones=0\n";
    out << "safe_to_execute=false\n";
    out << "reason=missing-full-base-unverified-chain-entry-or-target-backup-id-not-found";
    return out.str();
  }

  const auto stage = root_.parent_path() / (root_.filename().string() + ".chain-preflight-stage");
  std::filesystem::remove_all(stage);
  std::filesystem::create_directories(stage);
  apply_backup_payload_to_stage(selected.base, stage);
  for (const auto& inc : selected.incrementals) apply_backup_payload_to_stage(inc, stage);
  const auto stats = compare_restore_stage(root_, stage, selected);
  std::filesystem::remove_all(stage);

  out << "stage_files=" << stats.stage_files << "\n";
  out << "stage_bytes=" << stats.stage_bytes << "\n";
  out << "would_write_files=" << stats.would_write_files << "\n";
  out << "would_delete_files=" << stats.would_delete_files << "\n";
  out << "tombstones=" << stats.tombstones << "\n";
  out << "stage_verified=true\n";
  out << "action=no database files changed; staged image removed after verification\n";
  out << "safe_to_execute=true";
  return out.str();
}

std::string BackupManager::restore_chain_from(const std::filesystem::path& chain_root, const std::string& target_backup_id) const {
  const auto paths = discover_backup_entries(chain_root);
  std::vector<BackupChainEntry> entries;
  for (const auto& path : paths) {
    const auto verify = restore_verify(path);
    entries.push_back(make_chain_entry(path, verify.find("passed") != std::string::npos));
  }
  std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
    if (a.backup_id != b.backup_id) return a.backup_id < b.backup_id;
    return a.path.generic_string() < b.path.generic_string();
  });

  const auto selected = select_restore_chain(entries, target_backup_id);
  if (!selected.target_found) return "restore chain failed: target backup id not found: " + selected.target_backup_id;
  if (!selected.saw_base) return "restore chain failed: missing full base backup in " + chain_root.string();
  if (!selected.all_verified) return "restore chain failed: one or more selected chain entries failed verification; run restore chain plan first";

  const auto stage = root_.parent_path() / (root_.filename().string() + ".chain-restore-stage");
  std::filesystem::remove_all(stage);
  std::filesystem::create_directories(stage);
  apply_backup_payload_to_stage(selected.base, stage);
  for (const auto& inc : selected.incrementals) apply_backup_payload_to_stage(inc, stage);

  const auto staged = count_tree(stage);
  write_restore_journal(root_, "in-progress", "stage-built", chain_root, selected, staged.files, staged.bytes, false);
  const auto rollback = replace_directory_contents_with_rollback(root_, stage);
  write_restore_journal(root_, "complete", "target-replaced", chain_root, selected, staged.files, staged.bytes, true);
  std::filesystem::remove_all(stage);

  std::ostringstream out;
  out << "restore chain complete: " << chain_root.string()
      << " version=0.89"
      << " target_backup_id=" << selected.target_backup_id
      << " base=" << selected.base.generic_string()
      << " incrementals=" << selected.incrementals.size()
      << " files=" << staged.files
      << " bytes=" << staged.bytes
      << " rollback_files=" << rollback.files
      << " rollback_bytes=" << rollback.bytes
      << " action=atomic-stage-replace-targeted-journaled"
      << " restore_journal=v0.89"
      << " rollback_available=true"
      << " note=restart-database-handle-after-restore";
  return out.str();
}

std::string BackupManager::restore_journal_status() const {
  const auto journal = restore_journal_path(root_);
  const auto rollback = restore_rollback_path(root_);
  const auto rollback_count = count_tree(rollback);
  const auto kv = read_restore_journal(root_);
  std::ostringstream out;
  out << "restore_journal=v0.89\n";
  out << "ops_dir=" << restore_ops_dir(root_).generic_string() << "\n";
  out << "journal=" << journal.generic_string() << "\n";
  out << "journal_present=" << (std::filesystem::exists(journal) ? "true" : "false") << "\n";
  out << "status=" << (kv.count("status") ? kv.at("status") : "none") << "\n";
  out << "phase=" << (kv.count("phase") ? kv.at("phase") : "none") << "\n";
  out << "target_backup_id=" << (kv.count("target_backup_id") ? kv.at("target_backup_id") : "none") << "\n";
  out << "base_backup=" << (kv.count("base_backup") ? kv.at("base_backup") : "none") << "\n";
  out << "incrementals=" << (kv.count("incrementals") ? kv.at("incrementals") : "0") << "\n";
  out << "rollback_available=" << (std::filesystem::exists(rollback) ? "true" : "false") << "\n";
  out << "rollback_path=" << rollback.generic_string() << "\n";
  out << "rollback_files=" << rollback_count.files << "\n";
  out << "rollback_bytes=" << rollback_count.bytes << "\n";
  out << "recovery_action=" << (std::filesystem::exists(rollback) ? "restore chain rollback" : "none");
  return out.str();
}

std::string BackupManager::restore_chain_rollback() const {
  const auto rollback = restore_rollback_path(root_);
  if (!std::filesystem::exists(rollback)) {
    return "restore chain rollback unavailable: no rollback snapshot found; run restore journal status";
  }
  const auto rollback_count = count_tree(rollback);
  const auto current_save = restore_ops_dir(root_) / "rollback-current";
  std::filesystem::remove_all(current_save);
  std::filesystem::create_directories(current_save);
  if (std::filesystem::exists(root_)) move_directory_contents(root_, current_save);
  std::filesystem::create_directories(root_);
  move_directory_contents(rollback, root_);
  std::filesystem::remove_all(rollback);
  std::filesystem::remove_all(current_save);
  RestoreChainSelection selected;
  selected.target_backup_id = read_restore_journal(root_).count("target_backup_id") ? read_restore_journal(root_).at("target_backup_id") : "last";
  write_restore_journal(root_, "rolled-back", "rollback-restored", {}, selected, rollback_count.files, rollback_count.bytes, false);
  std::ostringstream out;
  out << "restore chain rollback complete: version=0.89"
      << " files=" << rollback_count.files
      << " bytes=" << rollback_count.bytes
      << " restore_journal=v0.89"
      << " rollback_available=false"
      << " note=restart-database-handle-after-rollback";
  return out.str();
}

std::string BackupManager::restore_from(const std::filesystem::path& source) const {
  if (manifest_is_incremental(source)) {
    return "restore failed: incremental backup requires base backup chain; run restore plan \"" + source.string() + "\" first";
  }
  const auto verify = restore_verify(source);
  if (verify.find("passed") == std::string::npos) return "restore failed: " + verify;
  const auto tmp = root_.parent_path() / (root_.filename().string() + ".restore-tmp");
  std::filesystem::remove_all(tmp);
  std::filesystem::create_directories(tmp);
  const auto files = copy_tree_with_manifest(source, tmp);
  if (std::filesystem::exists(root_)) {
    for (auto& e : std::filesystem::directory_iterator(root_)) std::filesystem::remove_all(e.path());
  } else {
    std::filesystem::create_directories(root_);
  }
  for (auto& e : std::filesystem::directory_iterator(tmp)) {
    std::filesystem::rename(e.path(), root_ / e.path().filename());
  }
  std::filesystem::remove_all(tmp);
  return "restore complete: " + source.string() + " version=2 files=" + std::to_string(files.size()) + " bytes=" + std::to_string(total_bytes(files));
}
}
