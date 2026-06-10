#pragma once
#include "record/value.hpp"
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <set>

namespace prism {
class CacheStore {
public:
  explicit CacheStore(std::filesystem::path root);
  void open();
  void set(const std::string& key, const Value& value, std::optional<uint64_t> ttl_seconds = std::nullopt);
  std::optional<Value> get(const std::string& key);
  bool del(const std::string& key);
  bool exists(const std::string& key);
  int64_t ttl(const std::string& key);
  bool persist(const std::string& key);
  int64_t incr(const std::string& key, int64_t delta = 1);
  void hash_set(const std::string& key, const std::string& field, const Value& value);
  std::optional<Value> hash_get(const std::string& key, const std::string& field);
  void list_push(const std::string& key, const Value& value);
  std::optional<Value> list_pop(const std::string& key);
  bool set_add(const std::string& key, const Value& value);
  bool set_has(const std::string& key, const Value& value);
  void zadd(const std::string& key, double score, const Value& value);
  std::vector<Value> zrange(const std::string& key, int64_t start, int64_t stop);
  uint64_t stream_add(const std::string& key, const Value& value);
  std::vector<std::pair<uint64_t, Value>> stream_read(const std::string& key, size_t limit = 100);
  std::string status();
  void snapshot();
  void cleanup_expired();
private:
  struct Entry { Value value; uint64_t expires_at = 0; };
  bool expired(const Entry& e) const;
  uint64_t now_seconds() const;
  void load_snapshot();
  void evict_if_needed();
  void touch(const std::string& key);
  static std::string key_for_value(const Value& v);
  std::filesystem::path root_;
  size_t max_entries_ = 100000;
  uint64_t stream_id_ = 0;
  std::unordered_map<std::string, Entry> strings_;
  std::unordered_map<std::string, std::unordered_map<std::string, Entry>> hashes_;
  std::unordered_map<std::string, std::vector<Entry>> lists_;
  std::unordered_map<std::string, std::unordered_set<std::string>> sets_;
  std::unordered_map<std::string, std::vector<std::pair<double, Entry>>> zsets_;
  std::unordered_map<std::string, std::vector<std::pair<uint64_t, Entry>>> streams_;
  std::vector<std::string> lru_;
};
}
