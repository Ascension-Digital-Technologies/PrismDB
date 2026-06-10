#pragma once
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace prism {
class LsmTree {
public:
  explicit LsmTree(std::filesystem::path root, std::string name, size_t flush_limit = 1024);
  void put(std::string key, std::string value);
  std::optional<std::string> get(const std::string& key) const;
  void flush();
  void compact();
  size_t memtable_size() const { return mem_.size(); }
  size_t sstable_count() const;

private:
  std::filesystem::path dir_;
  std::string name_;
  size_t flush_limit_;
  std::map<std::string, std::string> mem_;
};
}
