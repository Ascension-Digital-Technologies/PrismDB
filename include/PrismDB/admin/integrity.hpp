#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace prism {
class IntegrityManager {
public:
  explicit IntegrityManager(std::filesystem::path root);
  std::string check_database() const;
  std::string check_table(const std::string& table) const;
  std::string check_indexes() const;
  std::string repair_plan() const;
private:
  std::filesystem::path root_;
};
}
