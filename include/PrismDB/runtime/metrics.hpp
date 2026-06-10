#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace prism {

struct LatencyHistogram {
  static constexpr std::size_t BucketCount = 16;
  std::array<uint64_t, BucketCount> buckets{};
  uint64_t count = 0;
  uint64_t total_us = 0;
  uint64_t max_us = 0;

  void observe(uint64_t micros);
  void reset();
  uint64_t percentile_upper_bound(double percentile) const;
  std::string summary(const std::string& name) const;
};

struct MetricsSnapshot {
  uint64_t queries = 0;
  uint64_t failed_queries = 0;
  uint64_t select_queries = 0;
  uint64_t write_queries = 0;
  uint64_t admin_queries = 0;
  uint64_t cache_queries = 0;
  uint64_t total_query_us = 0;
  uint64_t max_query_us = 0;
  uint64_t slow_queries = 0;
  LatencyHistogram query_latency;
  LatencyHistogram select_latency;
  LatencyHistogram write_latency;
  LatencyHistogram cache_latency;
  LatencyHistogram admin_latency;
};

class MetricsRegistry {
public:
  void observe_query(uint64_t micros, bool ok, const std::string& source);
  void reset();
  MetricsSnapshot snapshot() const { return snapshot_; }
  std::string status() const;
  std::string latency_status() const;
private:
  MetricsSnapshot snapshot_;
};

} // namespace prism
