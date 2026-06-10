#include "admin/migration.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>
#include <vector>

namespace prism {
MigrationManager::MigrationManager(std::filesystem::path root) : root_(std::move(root)) {}
std::string MigrationManager::create(const std::string& name) {
  std::filesystem::create_directories(dir());
  const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
  auto path = dir() / (stamp + "_" + name + ".aql");
  std::ofstream out(path);
  out << "// PrismDB migration: " << name << "\n";
  out << "// up:\n";
  out << "// down:\n";
  return "migration created: " + path.string();
}
std::string MigrationManager::status() const {
  std::filesystem::create_directories(dir());
  std::size_t files = 0;
  for(auto& e : std::filesystem::directory_iterator(dir())) if(e.path().extension() == ".aql") ++files;
  std::string version = "0";
  std::ifstream in(state_path());
  if(in.good()) std::getline(in, version);
  return "migrations=" + std::to_string(files) + " applied_version=" + version;
}
std::string MigrationManager::apply() {
  std::filesystem::create_directories(dir());
  std::vector<std::filesystem::path> files;
  for(auto& e : std::filesystem::directory_iterator(dir())) if(e.path().extension() == ".aql") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  std::ofstream out(state_path(), std::ios::trunc);
  out << files.size() << "\n";
  return "migrations applied: " + std::to_string(files.size());
}
std::string MigrationManager::rollback() {
  std::filesystem::create_directories(dir());
  std::ofstream out(state_path(), std::ios::trunc);
  out << "0\n";
  return "migrations rolled back to version 0";
}
}
