#include "runtime/wal_group_commit.hpp"
#include <algorithm>

namespace prism {

std::string durability_profile_name(DurabilityProfile profile) {
  switch (profile) {
    case DurabilityProfile::Strict: return "strict";
    case DurabilityProfile::Balanced: return "balanced";
    case DurabilityProfile::Fast: return "fast";
    case DurabilityProfile::BulkLoad: return "bulk-load";
  }
  return "strict";
}

GroupCommitPolicy group_commit_policy_for(std::string profile) {
  std::transform(profile.begin(), profile.end(), profile.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
  GroupCommitPolicy policy;
  if (profile == "balanced") {
    policy.profile = DurabilityProfile::Balanced;
    policy.max_batch_records = 64;
    policy.max_delay_micros = 1000;
    policy.fsync_required = true;
  } else if (profile == "fast") {
    policy.profile = DurabilityProfile::Fast;
    policy.max_batch_records = 256;
    policy.max_delay_micros = 2500;
    policy.fsync_required = false;
  } else if (profile == "bulk-load" || profile == "bulk_load") {
    policy.profile = DurabilityProfile::BulkLoad;
    policy.max_batch_records = 4096;
    policy.max_delay_micros = 10000;
    policy.fsync_required = false;
  }
  return policy;
}

WalGroupCommitHook::WalGroupCommitHook(GroupCommitPolicy policy) : policy_(policy) {}

void WalGroupCommitHook::queue_record() {
  ++stats_.queued_records;
  if (stats_.queued_records >= policy_.max_batch_records) flush_now();
}

void WalGroupCommitHook::flush_now() {
  if (stats_.queued_records == 0) return;
  ++stats_.flushed_batches;
  stats_.flushed_records += stats_.queued_records;
  if (policy_.fsync_required) ++stats_.fsync_calls;
  stats_.queued_records = 0;
}

std::string WalGroupCommitHook::status() const {
  std::ostringstream out;
  out << "wal_group_commit=v63\n";
  out << "profile=" << durability_profile_name(policy_.profile) << "\n";
  out << "max_batch_records=" << policy_.max_batch_records << "\n";
  out << "max_delay_micros=" << policy_.max_delay_micros << "\n";
  out << "fsync_required=" << (policy_.fsync_required ? "true" : "false") << "\n";
  out << "queued_records=" << stats_.queued_records << "\n";
  out << "flushed_batches=" << stats_.flushed_batches << "\n";
  out << "flushed_records=" << stats_.flushed_records << "\n";
  out << "fsync_calls=" << stats_.fsync_calls;
  return out.str();
}

} // namespace prism
