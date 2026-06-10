#pragma once
#include <cstdint>
#include <sstream>
#include <string>

namespace prism {

enum class DurabilityProfile {
  Strict,
  Balanced,
  Fast,
  BulkLoad
};

struct GroupCommitPolicy {
  DurabilityProfile profile = DurabilityProfile::Strict;
  uint64_t max_batch_records = 1;
  uint64_t max_delay_micros = 0;
  bool fsync_required = true;
};

struct GroupCommitStats {
  uint64_t queued_records = 0;
  uint64_t flushed_batches = 0;
  uint64_t flushed_records = 0;
  uint64_t fsync_calls = 0;
};

class WalGroupCommitHook {
public:
  explicit WalGroupCommitHook(GroupCommitPolicy policy = {});
  void queue_record();
  void flush_now();
  const GroupCommitStats& stats() const { return stats_; }
  const GroupCommitPolicy& policy() const { return policy_; }
  std::string status() const;
private:
  GroupCommitPolicy policy_;
  GroupCommitStats stats_;
};

GroupCommitPolicy group_commit_policy_for(std::string profile);
std::string durability_profile_name(DurabilityProfile profile);

} // namespace prism
