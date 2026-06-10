#pragma once
#include <filesystem>
#include <string>

namespace prism {
class AuditLog {
public:
  explicit AuditLog(std::filesystem::path root);
  void append(const std::string& action, const std::string& object, const std::string& detail);
  bool verify() const;
  std::string status() const;

private:
  std::filesystem::path path_;
};
}
