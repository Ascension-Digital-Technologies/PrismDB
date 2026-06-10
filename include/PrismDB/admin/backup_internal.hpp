#pragma once
#include "admin/backup.hpp"
#include <map>
#include <vector>
#include <filesystem>

namespace prism::backup_internal {
struct BackupFileInfo { std::filesystem::path relative; uint64_t bytes = 0; std::string hash; bool changed = true; };
using BackupState = std::map<std::string, BackupFileInfo>;
struct BackupChainEntry { std::filesystem::path path; std::string backup_id; std::string mode = "full"; std::string version = "unknown"; uint64_t files = 0; uint64_t bytes = 0; bool verify_ok = false; bool wal_archive_present = false; };
struct RestoreChainSelection { std::string target_backup_id = "latest"; bool target_found = false; bool saw_base = false; bool all_verified = false; std::filesystem::path base; std::vector<std::filesystem::path> incrementals; };
struct RestorePreflightStats { uint64_t stage_files = 0; uint64_t stage_bytes = 0; uint64_t would_write_files = 0; uint64_t would_delete_files = 0; uint64_t tombstones = 0; };
struct FileCount { uint64_t files = 0; uint64_t bytes = 0; };

bool should_skip(const std::filesystem::path& rel);
std::filesystem::path state_path(const std::filesystem::path& root);
std::filesystem::path chain_catalog_path(const std::filesystem::path& root);
std::filesystem::path restore_ops_dir(const std::filesystem::path& root);
std::filesystem::path restore_journal_path(const std::filesystem::path& root);
std::filesystem::path restore_rollback_path(const std::filesystem::path& root);
std::vector<uint8_t> read_file_bytes(const std::filesystem::path& p);
std::string file_hash(const std::filesystem::path& p);
BackupState scan_state_file(const std::filesystem::path& file);
std::map<std::string, std::string> read_manifest_kv(const std::filesystem::path& backup);
std::vector<BackupFileInfo> scan_source_files(const std::filesystem::path& from, const BackupState* previous = nullptr);
std::vector<std::filesystem::path> scan_deleted_files(const BackupState& previous, const std::vector<BackupFileInfo>& current);
std::vector<BackupFileInfo> copy_tree_with_manifest(const std::filesystem::path& from, const std::filesystem::path& to);
std::vector<BackupFileInfo> copy_changed_files(const std::filesystem::path& from, const std::filesystem::path& to, const std::vector<BackupFileInfo>& files);
std::vector<BackupFileInfo> scan_manifest_files(const std::filesystem::path& backup);
std::vector<std::filesystem::path> scan_manifest_deletions(const std::filesystem::path& backup);
std::string now_id();
uint64_t total_bytes(const std::vector<BackupFileInfo>& files);
void write_state_file(const std::filesystem::path& root, const std::vector<BackupFileInfo>& files, const std::string& backup_id);
void write_v2_manifest(const std::filesystem::path& destination, const std::filesystem::path& source, const std::vector<BackupFileInfo>& files, const std::string& id);
void write_v3_manifest(const std::filesystem::path& destination, const std::filesystem::path& source, const std::vector<BackupFileInfo>& all_files, const std::vector<BackupFileInfo>& changed_files, const std::vector<std::filesystem::path>& deleted_files, const std::string& id, bool had_base_state);
bool manifest_is_incremental(const std::filesystem::path& backup);
uint64_t parse_u64_or_zero(const std::map<std::string, std::string>& kv, const std::string& key);
bool has_backup_manifest(const std::filesystem::path& p);
std::vector<std::filesystem::path> discover_backup_entries(const std::filesystem::path& chain_root);
void append_chain_catalog(const std::filesystem::path& root, const std::filesystem::path& backup_path, const std::string& id, const std::string& mode, uint64_t files, uint64_t bytes);
BackupChainEntry make_chain_entry(const std::filesystem::path& path, bool verify_ok);
RestoreChainSelection select_restore_chain(const std::vector<BackupChainEntry>& sorted_entries, const std::string& requested_target);
std::string join_paths(const std::vector<std::filesystem::path>& paths);
FileCount count_tree(const std::filesystem::path& root);
void move_directory_contents(const std::filesystem::path& from, const std::filesystem::path& to);
void write_restore_journal(const std::filesystem::path& root, const std::string& status, const std::string& phase, const std::filesystem::path& chain_root, const RestoreChainSelection& selected, uint64_t files, uint64_t bytes, bool rollback_available);
std::map<std::string, std::string> read_restore_journal(const std::filesystem::path& root);
uint64_t count_state_entries(const std::filesystem::path& file);
void apply_backup_payload_to_stage(const std::filesystem::path& backup, const std::filesystem::path& stage);
RestorePreflightStats compare_restore_stage(const std::filesystem::path& root, const std::filesystem::path& stage, const RestoreChainSelection& selected);
FileCount replace_directory_contents_with_rollback(const std::filesystem::path& target, const std::filesystem::path& staged);
}
