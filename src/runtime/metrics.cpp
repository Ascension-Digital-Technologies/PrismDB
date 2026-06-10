#include "runtime/metrics.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace prism {
namespace {
static constexpr uint64_t kSlowQueryThresholdUs = 10000;
static constexpr std::array<uint64_t, LatencyHistogram::BucketCount> kLimitsUs{
  50, 100, 250, 500, 1000, 2500, 5000, 10000,
  25000, 50000, 100000, 250000, 500000, 1000000, 5000000, UINT64_MAX
};
static constexpr std::array<const char*, LatencyHistogram::BucketCount> kLabels{
  "<=50us", "<=100us", "<=250us", "<=500us", "<=1ms", "<=2.5ms", "<=5ms", "<=10ms",
  "<=25ms", "<=50ms", "<=100ms", "<=250ms", "<=500ms", "<=1s", "<=5s", ">5s"
};

static bool contains_word(const std::string& s, const char* word) {
  return s.find(word) != std::string::npos;
}

static void append_percentiles(std::ostringstream& out, const LatencyHistogram& h, const std::string& name) {
  out << name << "_p50_us<=" << h.percentile_upper_bound(0.50) << '\n';
  out << name << "_p90_us<=" << h.percentile_upper_bound(0.90) << '\n';
  out << name << "_p95_us<=" << h.percentile_upper_bound(0.95) << '\n';
  out << name << "_p99_us<=" << h.percentile_upper_bound(0.99) << '\n';
}
}

void LatencyHistogram::observe(uint64_t micros) {
  ++count;
  total_us += micros;
  max_us = std::max(max_us, micros);
  for (std::size_t i = 0; i < kLimitsUs.size(); ++i) {
    if (micros <= kLimitsUs[i]) {
      ++buckets[i];
      return;
    }
  }
  ++buckets.back();
}

void LatencyHistogram::reset() {
  buckets.fill(0);
  count = 0;
  total_us = 0;
  max_us = 0;
}

uint64_t LatencyHistogram::percentile_upper_bound(double percentile) const {
  if (count == 0) return 0;
  const auto target = static_cast<uint64_t>(std::ceil(percentile * static_cast<double>(count)));
  uint64_t seen = 0;
  for (std::size_t i = 0; i < buckets.size(); ++i) {
    seen += buckets[i];
    if (seen >= target) return kLimitsUs[i];
  }
  return kLimitsUs.back();
}

std::string LatencyHistogram::summary(const std::string& name) const {
  std::ostringstream out;
  out << name << "_count=" << count << '\n';
  out << name << "_avg_us=" << (count ? total_us / count : 0) << '\n';
  out << name << "_max_us=" << max_us << '\n';
  append_percentiles(out, *this, name);
  for (std::size_t i = 0; i < buckets.size(); ++i) {
    out << name << '_' << kLabels[i] << '=' << buckets[i] << '\n';
  }
  return out.str();
}

void MetricsRegistry::observe_query(uint64_t micros, bool ok, const std::string& source) {
  ++snapshot_.queries;
  if (!ok) ++snapshot_.failed_queries;
  snapshot_.total_query_us += micros;
  snapshot_.max_query_us = std::max(snapshot_.max_query_us, micros);
  snapshot_.query_latency.observe(micros);
  if (micros >= kSlowQueryThresholdUs) ++snapshot_.slow_queries;

  const std::string lower = source;
  const bool is_select = contains_word(lower, "select") || contains_word(lower, "explain") || contains_word(lower, "analyze");
  const bool is_write = contains_word(lower, "insert") || contains_word(lower, "update") || contains_word(lower, "delete") || contains_word(lower, "commit") || contains_word(lower, "rollback");
  const bool is_cache = contains_word(lower, "cache");
  const bool is_admin = contains_word(lower, "backup") || contains_word(lower, "restore") || contains_word(lower, "migration") || contains_word(lower, "recover") || contains_word(lower, "compact") || contains_word(lower, "checkpoint") || contains_word(lower, "verify");
  if (is_select) { ++snapshot_.select_queries; snapshot_.select_latency.observe(micros); }
  if (is_write) { ++snapshot_.write_queries; snapshot_.write_latency.observe(micros); }
  if (is_cache) { ++snapshot_.cache_queries; snapshot_.cache_latency.observe(micros); }
  if (is_admin) { ++snapshot_.admin_queries; snapshot_.admin_latency.observe(micros); }
}

void MetricsRegistry::reset() {
  snapshot_ = MetricsSnapshot{};
}

std::string MetricsRegistry::status() const {
  std::ostringstream out;
  out << "metrics=enabled\n";
  out << "queries=" << snapshot_.queries << '\n';
  out << "failed_queries=" << snapshot_.failed_queries << '\n';
  out << "select_queries=" << snapshot_.select_queries << '\n';
  out << "write_queries=" << snapshot_.write_queries << '\n';
  out << "cache_queries=" << snapshot_.cache_queries << '\n';
  out << "admin_queries=" << snapshot_.admin_queries << '\n';
  out << "avg_query_us=" << (snapshot_.queries ? snapshot_.total_query_us / snapshot_.queries : 0) << '\n';
  out << "max_query_us=" << snapshot_.max_query_us << '\n';
  out << "slow_queries=" << snapshot_.slow_queries << '\n';
  out << "slow_query_threshold_us=" << kSlowQueryThresholdUs << '\n';
  out << "p50_query_us<=" << snapshot_.query_latency.percentile_upper_bound(0.50) << '\n';
  out << "p90_query_us<=" << snapshot_.query_latency.percentile_upper_bound(0.90) << '\n';
  out << "p95_query_us<=" << snapshot_.query_latency.percentile_upper_bound(0.95) << '\n';
  out << "p99_query_us<=" << snapshot_.query_latency.percentile_upper_bound(0.99) << '\n';
  return out.str();
}

std::string MetricsRegistry::latency_status() const {
  std::ostringstream out;
  out << "latency_histograms=enabled\n";
  out << snapshot_.query_latency.summary("query");
  out << snapshot_.select_latency.summary("select");
  out << snapshot_.write_latency.summary("write");
  out << snapshot_.cache_latency.summary("cache");
  out << snapshot_.admin_latency.summary("admin");
  return out.str();
}

} // namespace prism
