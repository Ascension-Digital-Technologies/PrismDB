#include "security/access.hpp"
#include "runtime/error.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace prism {
AccessManager::AccessManager(std::filesystem::path root) : path_(std::move(root) / "security" / "permissions.auth") {
  std::filesystem::create_directories(path_.parent_path());
}

std::string AccessManager::normalize_action(std::string action) {
  std::transform(action.begin(), action.end(), action.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
  if(action != "select" && action != "insert" && action != "update" && action != "delete" && action != "create") throw Error("unknown permission action: " + action);
  return action;
}

std::string AccessManager::normalize_column(const std::optional<std::string>& column) {
  return column && !column->empty() ? *column : "*";
}

std::vector<PermissionRule> AccessManager::rules() const {
  std::vector<PermissionRule> out;
  if(!std::filesystem::exists(path_)) return out;
  std::ifstream in(path_);
  std::string line;
  while(std::getline(in, line)) {
    if(line.empty()) continue;
    std::istringstream ss(line);
    PermissionRule r;
    std::getline(ss, r.role, '|');
    std::getline(ss, r.action, '|');
    std::getline(ss, r.table, '|');
    std::getline(ss, r.column, '|');
    if(!r.role.empty() && !r.action.empty() && !r.table.empty() && !r.column.empty()) out.push_back(std::move(r));
  }
  return out;
}

void AccessManager::write_rules(const std::vector<PermissionRule>& rules) const {
  std::ofstream out(path_, std::ios::trunc);
  if(!out) throw Error("could not write permission file");
  for(const auto& r : rules) out << r.role << '|' << r.action << '|' << r.table << '|' << r.column << '\n';
}

void AccessManager::grant(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column) {
  if(role.empty() || table.empty()) throw Error("permission role/table cannot be empty");
  if(role.find('|') != std::string::npos || table.find('|') != std::string::npos || (column && column->find('|') != std::string::npos)) throw Error("invalid permission field");
  auto normalized = normalize_action(action);
  auto col = normalize_column(column);
  auto all = rules();
  for(const auto& r : all) if(r.role == role && r.action == normalized && r.table == table && r.column == col) return;
  all.push_back(PermissionRule{role, normalized, table, col});
  write_rules(all);
}

void AccessManager::revoke(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column) {
  auto normalized = normalize_action(action);
  auto col = normalize_column(column);
  auto all = rules();
  auto old = all.size();
  all.erase(std::remove_if(all.begin(), all.end(), [&](const PermissionRule& r){ return r.role == role && r.action == normalized && r.table == table && r.column == col; }), all.end());
  if(all.size() != old) write_rules(all);
}

bool AccessManager::allowed(const std::string& role, const std::string& action, const std::string& table, const std::optional<std::string>& column) const {
  if(role == "admin") return true;
  auto normalized = normalize_action(action);
  if(role == "readonly" && normalized == "select") return true;
  auto col = normalize_column(column);
  for(const auto& r : rules()) {
    if(r.role != role || r.action != normalized) continue;
    if(r.table != "*" && r.table != table) continue;
    if(r.column == "*" || r.column == col) return true;
  }
  return false;
}

std::string AccessManager::status() const {
  return "permission_rules=" + std::to_string(rules().size()) + " permission_file=" + (std::filesystem::exists(path_) ? "present" : "missing");
}
}
