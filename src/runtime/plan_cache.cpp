#include "runtime/plan_cache.hpp"
#include <algorithm>
#include <cctype>
#include <sstream>

namespace prism {

std::string PlanCache::fingerprint(std::string sql) const {
  std::string out;
  out.reserve(sql.size());
  bool last_space = true;
  for (unsigned char ch : sql) {
    if (std::isspace(ch)) {
      if (!last_space) out.push_back(' ');
      last_space = true;
      continue;
    }
    out.push_back(static_cast<char>(std::tolower(ch)));
    last_space = false;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

void PlanCache::remember(std::string sql, std::string plan_kind, uint64_t schema_version) {
  const auto key = fingerprint(std::move(sql));
  PlanCacheEntry entry;
  entry.fingerprint = key;
  entry.plan_kind = std::move(plan_kind);
  entry.schema_version = schema_version;
  entries_[entry.fingerprint] = std::move(entry);
}


void PlanCache::remember_primary_key_lookup(std::string table, std::string column, uint64_t schema_version) {
  remember("__pk_lookup__ " + std::move(table) + "." + std::move(column), "primary-key-fast-path", schema_version);
}

std::optional<PlanCacheEntry> PlanCache::lookup_primary_key_lookup(std::string table, std::string column, uint64_t schema_version) {
  return lookup("__pk_lookup__ " + std::move(table) + "." + std::move(column), schema_version);
}

std::optional<PlanCacheEntry> PlanCache::lookup(std::string sql, uint64_t schema_version) {
  const auto key = fingerprint(std::move(sql));
  auto it = entries_.find(key);
  if (it == entries_.end() || it->second.schema_version != schema_version) {
    ++misses_;
    return std::nullopt;
  }
  ++hits_;
  ++it->second.hits;
  return it->second;
}

void PlanCache::invalidate_all() {
  entries_.clear();
  ++invalidations_;
}

std::string PlanCache::status() const {
  std::ostringstream out;
  out << "plan_cache=v64\n";
  out << "entries=" << entries_.size() << "\n";
  out << "hits=" << hits_ << "\n";
  out << "misses=" << misses_ << "\n";
  out << "invalidations=" << invalidations_ << "\n";
  out << "fingerprint_normalization=enabled\n";
  out << "schema_version_guard=enabled\n";
  out << "primary_key_fast_path_entries=enabled";
  return out.str();
}

} // namespace prism

namespace prism {

std::string PreparedStatementCache::fingerprint(std::string sql) const {
  PlanCache normalizer;
  return normalizer.fingerprint(std::move(sql));
}

void PreparedStatementCache::prepare(std::string name, std::string sql, std::string plan_kind, uint64_t schema_version) {
  PreparedStatementCacheEntry entry;
  entry.name = std::move(name);
  entry.fingerprint = fingerprint(sql);
  entry.original_sql = std::move(sql);
  entry.plan_kind = std::move(plan_kind);
  entry.schema_version = schema_version;
  name_by_fingerprint_[entry.fingerprint] = entry.name;
  by_name_[entry.name] = std::move(entry);
  ++prepares_;
}

std::optional<PreparedStatementCacheEntry> PreparedStatementCache::lookup(std::string name, uint64_t schema_version) {
  auto it = by_name_.find(name);
  if (it == by_name_.end() || it->second.schema_version != schema_version) {
    ++misses_;
    return std::nullopt;
  }
  ++hits_;
  return it->second;
}

std::optional<PreparedStatementCacheEntry> PreparedStatementCache::lookup_sql(std::string sql, uint64_t schema_version) {
  const auto fp = fingerprint(std::move(sql));
  auto by_fp = name_by_fingerprint_.find(fp);
  if (by_fp == name_by_fingerprint_.end()) {
    ++misses_;
    return std::nullopt;
  }
  return lookup(by_fp->second, schema_version);
}

void PreparedStatementCache::record_execute(std::string name) {
  auto it = by_name_.find(name);
  if (it == by_name_.end()) {
    ++misses_;
    return;
  }
  ++it->second.executes;
  ++executes_;
}

void PreparedStatementCache::invalidate_schema(uint64_t new_schema_version) {
  for (auto it = by_name_.begin(); it != by_name_.end();) {
    if (it->second.schema_version != new_schema_version) {
      name_by_fingerprint_.erase(it->second.fingerprint);
      it = by_name_.erase(it);
    } else {
      ++it;
    }
  }
  ++invalidations_;
}

void PreparedStatementCache::clear() {
  by_name_.clear();
  name_by_fingerprint_.clear();
  ++invalidations_;
}

std::string PreparedStatementCache::status() const {
  std::ostringstream out;
  out << "prepared_statement_cache=v65\n";
  out << "entries=" << by_name_.size() << "\n";
  out << "prepares=" << prepares_ << "\n";
  out << "executes=" << executes_ << "\n";
  out << "hits=" << hits_ << "\n";
  out << "misses=" << misses_ << "\n";
  out << "invalidations=" << invalidations_ << "\n";
  out << "schema_version_guard=enabled\n";
  out << "fingerprint_lookup=enabled";
  return out.str();
}

} // namespace prism
