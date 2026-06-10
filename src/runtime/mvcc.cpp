#include "runtime/mvcc.hpp"
#include <atomic>
#include <sstream>

namespace prism {
namespace {
struct Counters {
  std::atomic<uint64_t> next_snapshot{1};
  std::atomic<uint64_t> next_ts{1};
  std::atomic<uint64_t> begins{0};
  std::atomic<uint64_t> commits{0};
  std::atomic<uint64_t> rollbacks{0};
  std::atomic<uint64_t> snapshots{0};
  std::atomic<uint64_t> write_conflicts{0};
  std::atomic<uint64_t> visibility_checks{0};
  std::atomic<uint64_t> own_write_overlays{0};
  std::atomic<uint64_t> gc_candidates{0};
};
Counters& counters(){ static Counters c; return c; }
}
uint64_t MvccRuntime::next_snapshot_id(){ return counters().next_snapshot.fetch_add(1); }
uint64_t MvccRuntime::next_read_timestamp(){ return counters().next_ts.fetch_add(1); }
void MvccRuntime::note_begin(){ ++counters().begins; }
void MvccRuntime::note_commit(){ ++counters().commits; }
void MvccRuntime::note_rollback(){ ++counters().rollbacks; }
void MvccRuntime::note_snapshot(){ ++counters().snapshots; }
void MvccRuntime::note_write_conflict(){ ++counters().write_conflicts; }
void MvccRuntime::note_visibility_check(uint64_t n){ counters().visibility_checks += n; }
void MvccRuntime::note_own_write_overlay(uint64_t n){ counters().own_write_overlays += n; }
void MvccRuntime::note_gc_candidate(uint64_t n){ counters().gc_candidates += n; }
MvccStats MvccRuntime::stats(){ auto& c=counters(); return {c.begins.load(), c.commits.load(), c.rollbacks.load(), c.snapshots.load(), c.write_conflicts.load(), c.visibility_checks.load(), c.own_write_overlays.load(), c.gc_candidates.load()}; }
std::string MvccRuntime::status_text(bool in_tx, const MvccSnapshot& snapshot, uint64_t next_tx_id, uint64_t pending_mutations, uint64_t committed_count){
  const auto s=stats();
  std::ostringstream out;
  out << "mvcc=v1.1\n";
  out << "active=" << (in_tx?"true":"false") << "\n";
  out << "isolation=" << (in_tx?snapshot.isolation:"none") << "\n";
  out << "active_tx_id=" << (in_tx?snapshot.active_tx_id:0) << "\n";
  out << "snapshot_id=" << (in_tx?snapshot.snapshot_id:0) << "\n";
  out << "read_timestamp=" << (in_tx?snapshot.read_timestamp:0) << "\n";
  out << "visible_commits=" << (in_tx?snapshot.visible_commits.size():committed_count) << "\n";
  out << "next_tx_id=" << next_tx_id << "\n";
  out << "pending_mutations=" << pending_mutations << "\n";
  out << "begins=" << s.begins << "\n";
  out << "commits=" << s.commits << "\n";
  out << "rollbacks=" << s.rollbacks << "\n";
  out << "snapshots=" << s.snapshots << "\n";
  out << "write_conflicts=" << s.write_conflicts << "\n";
  out << "visibility_checks=" << s.visibility_checks << "\n";
  out << "own_write_overlays=" << s.own_write_overlays << "\n";
  out << "gc_candidates=" << s.gc_candidates << "\n";
  out << "features=snapshot-read-set,own-write-visibility,commit-timestamps-foundation,write-write-conflict-detection,version-gc-telemetry";
  return out.str();
}
}
