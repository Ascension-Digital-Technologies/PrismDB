#include "index/lsm.hpp"
#include "runtime/error.hpp"
#include "runtime/hash.hpp"
#include <fstream>
#include <sstream>

namespace prism {
LsmTree::LsmTree(std::filesystem::path root, std::string name, size_t flush_limit)
    : dir_(std::move(root) / "lsm" / name), name_(std::move(name)), flush_limit_(flush_limit) {
  std::filesystem::create_directories(dir_);
}

void LsmTree::put(std::string key, std::string value) {
  mem_[std::move(key)] = std::move(value);
  if (mem_.size() >= flush_limit_) flush();
}

void LsmTree::flush() {
  if (mem_.empty()) return;
  auto file = dir_ / ("sst-" + hex64(fnv1a64(std::to_string(std::filesystem::file_time_type::clock::now().time_since_epoch().count()))) + ".sst");
  std::ofstream out(file, std::ios::trunc);
  if (!out) throw Error("could not write lsm segment");
  for (auto& [k, v] : mem_) out << k.size() << ' ' << v.size() << ' ' << k << v << '\n';
  mem_.clear();
}

std::optional<std::string> LsmTree::get(const std::string& key) const {
  auto it = mem_.find(key);
  if (it != mem_.end()) return it->second;
  if (!std::filesystem::exists(dir_)) return std::nullopt;
  std::optional<std::string> found;
  for (auto& entry : std::filesystem::directory_iterator(dir_)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".sst") continue;
    std::ifstream in(entry.path());
    size_t ks = 0, vs = 0;
    while (in >> ks >> vs) {
      in.get();
      std::string k(ks, '\0'), v(vs, '\0');
      in.read(k.data(), static_cast<std::streamsize>(ks));
      in.read(v.data(), static_cast<std::streamsize>(vs));
      in.ignore(1, '\n');
      if (k == key) found = v;
    }
  }
  return found;
}

size_t LsmTree::sstable_count() const {
  if(!std::filesystem::exists(dir_)) return 0;
  size_t count=0;
  for(auto& entry:std::filesystem::directory_iterator(dir_)) {
    if(entry.is_regular_file() && entry.path().extension()==".sst") ++count;
  }
  return count;
}

void LsmTree::compact() {
  flush();
  std::map<std::string,std::string> merged;
  if(std::filesystem::exists(dir_)) {
    for(auto& entry:std::filesystem::directory_iterator(dir_)) {
      if(!entry.is_regular_file() || entry.path().extension() != ".sst") continue;
      std::ifstream in(entry.path());
      size_t ks=0, vs=0;
      while(in >> ks >> vs) {
        in.get();
        std::string k(ks, '\0'), v(vs, '\0');
        in.read(k.data(), static_cast<std::streamsize>(ks));
        in.read(v.data(), static_cast<std::streamsize>(vs));
        in.ignore(1, '\n');
        merged[std::move(k)] = std::move(v);
      }
    }
    for(auto& entry:std::filesystem::directory_iterator(dir_)) {
      if(entry.is_regular_file() && entry.path().extension()==".sst") std::filesystem::remove(entry.path());
    }
  }
  if(merged.empty()) return;
  mem_=std::move(merged);
  flush();
}
}
