#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace prism {
struct PermissionRule {
  std::string role;
  std::string action;
  std::string table;
  std::string column;
};

class AccessManager {
public:
  explicit AccessManager(std::filesystem::path root);
  void grant(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column = std::nullopt);
  void revoke(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column = std::nullopt);
  bool allowed(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column = std::nullopt) const;
  std::vector<PermissionRule> rules() const;
  std::string status() const;
private:
  std::filesystem::path path_;
  static std::string normalize_action(std::string action);
  static std::string normalize_column(const std::optional<std::string>& column);
  void write_rules(const std::vector<PermissionRule>& rules) const;
};
}
