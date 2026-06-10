#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace prism {

struct PlanCacheEntry {
  std::string fingerprint;
  std::string plan_kind;
  uint64_t schema_version = 0;
  uint64_t hits = 0;
};

struct PreparedStatementCacheEntry {
  std::string name;
  std::string fingerprint;
  std::string original_sql;
  std::string plan_kind;
  uint64_t schema_version = 0;
  uint64_t executes = 0;
};

class PlanCache {
public:
  std::string fingerprint(std::string sql) const;
  void remember(std::string sql, std::string plan_kind, uint64_t schema_version);
  void remember_primary_key_lookup(std::string table, std::string column, uint64_t schema_version);
  std::optional<PlanCacheEntry> lookup(std::string sql, uint64_t schema_version);
  std::optional<PlanCacheEntry> lookup_primary_key_lookup(std::string table, std::string column, uint64_t schema_version);
  void invalidate_all();
  std::string status() const;
  uint64_t hits() const { return hits_; }
  uint64_t misses() const { return misses_; }
  uint64_t invalidations() const { return invalidations_; }
private:
  std::unordered_map<std::string, PlanCacheEntry> entries_;
  uint64_t hits_ = 0;
  uint64_t misses_ = 0;
  uint64_t invalidations_ = 0;
};

class PreparedStatementCache {
public:
  std::string fingerprint(std::string sql) const;
  void prepare(std::string name, std::string sql, std::string plan_kind, uint64_t schema_version);
  std::optional<PreparedStatementCacheEntry> lookup(std::string name, uint64_t schema_version);
  std::optional<PreparedStatementCacheEntry> lookup_sql(std::string sql, uint64_t schema_version);
  void record_execute(std::string name);
  void invalidate_schema(uint64_t new_schema_version);
  void clear();
  std::string status() const;
  uint64_t hits() const { return hits_; }
  uint64_t misses() const { return misses_; }
  uint64_t prepares() const { return prepares_; }
  uint64_t executes() const { return executes_; }
  uint64_t invalidations() const { return invalidations_; }
private:
  std::unordered_map<std::string, PreparedStatementCacheEntry> by_name_;
  std::unordered_map<std::string, std::string> name_by_fingerprint_;
  uint64_t hits_ = 0;
  uint64_t misses_ = 0;
  uint64_t prepares_ = 0;
  uint64_t executes_ = 0;
  uint64_t invalidations_ = 0;
};

} // namespace prism
