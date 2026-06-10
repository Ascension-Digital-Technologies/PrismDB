#pragma once
#include <filesystem>
#include <string>

namespace prism {
class BackupManager {
public:
  explicit BackupManager(std::filesystem::path root);
  std::string backup_to(const std::filesystem::path& destination) const;
  std::string backup_incremental_to(const std::filesystem::path& destination) const;
  std::string status() const;
  std::string pitr_status() const;
  std::string chain_status() const;
  std::string chain_verify(const std::filesystem::path& chain_root) const;
  std::string verify_backup(const std::filesystem::path& backup) const;
  std::string restore_verify(const std::filesystem::path& backup) const;
  std::string restore_dry_run(const std::filesystem::path& backup) const;
  std::string restore_plan(const std::filesystem::path& backup) const;
  std::string restore_chain_plan(const std::filesystem::path& chain_root, const std::string& target_backup_id = {}) const;
  std::string restore_chain_preflight(const std::filesystem::path& chain_root, const std::string& target_backup_id = {}) const;
  std::string restore_chain_from(const std::filesystem::path& chain_root, const std::string& target_backup_id = {}) const;
  std::string restore_journal_status() const;
  std::string restore_chain_rollback() const;
  std::string restore_from(const std::filesystem::path& source) const;
private:
  std::filesystem::path root_;
};
}
