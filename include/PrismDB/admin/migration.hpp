#pragma once
#include <filesystem>
#include <string>

namespace prism {
class MigrationManager {
public:
  explicit MigrationManager(std::filesystem::path root);
  std::string create(const std::string& name);
  std::string status() const;
  std::string apply();
  std::string rollback();
private:
  std::filesystem::path root_;
  std::filesystem::path dir() const { return root_ / "migrations"; }
  std::filesystem::path state_path() const { return dir() / "schema.version"; }
};
}
