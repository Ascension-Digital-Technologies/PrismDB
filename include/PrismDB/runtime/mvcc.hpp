#pragma once
#include <cstdint>
#include <set>
#include <string>

namespace prism {
struct MvccSnapshot {
  uint64_t snapshot_id = 0;
  uint64_t active_tx_id = 0;
  uint64_t read_timestamp = 0;
  std::string isolation = "snapshot";
  std::set<uint64_t> visible_commits;
};

struct MvccStats {
  uint64_t begins = 0;
  uint64_t commits = 0;
  uint64_t rollbacks = 0;
  uint64_t snapshots = 0;
  uint64_t write_conflicts = 0;
  uint64_t visibility_checks = 0;
  uint64_t own_write_overlays = 0;
  uint64_t gc_candidates = 0;
};

class MvccRuntime {
public:
  static uint64_t next_snapshot_id();
  static uint64_t next_read_timestamp();
  static void note_begin();
  static void note_commit();
  static void note_rollback();
  static void note_snapshot();
  static void note_write_conflict();
  static void note_visibility_check(uint64_t n = 1);
  static void note_own_write_overlay(uint64_t n = 1);
  static void note_gc_candidate(uint64_t n = 1);
  static MvccStats stats();
  static std::string status_text(bool in_tx, const MvccSnapshot& snapshot, uint64_t next_tx_id, uint64_t pending_mutations, uint64_t committed_count);
};
}
