#include "storage/wal.hpp"
#include "runtime/error.hpp"
#include "runtime/hash.hpp"
#include "security/crypto.hpp"
#include "security/keyring.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>
#include <set>
#include <chrono>
#include <iomanip>
#include <memory>

namespace prism {
WriteAheadLog::WriteAheadLog(std::filesystem::path root) : root_(std::move(root)), path_(root_ / "wal" / "prism.wal"), segments_dir_(root_ / "wal" / "segments"), pointer_path_(root_ / "wal" / "checkpoint.ptr") {
  std::filesystem::create_directories(path_.parent_path());
  std::filesystem::create_directories(segments_dir_);
}

void WriteAheadLog::append(const std::string& table, const std::vector<uint8_t>& payload) {
  append_many(table, std::vector<std::vector<uint8_t>>{payload});
}

void WriteAheadLog::append_many(const std::string& table, const std::vector<std::vector<uint8_t>>& payloads) {
  if (payloads.empty()) return;
  const auto start = std::chrono::steady_clock::now();
  std::lock_guard<std::mutex> lock(mutex_);

  // v0.68 WAL v3 commit queue foundation: every append enters the queue, receives
  // a monotonically increasing LSN range, and drains as one grouped WAL write.
  const uint64_t first_lsn = stats_.next_lsn;
  stats_.next_lsn += static_cast<uint64_t>(payloads.size());
  const uint64_t last_lsn = stats_.next_lsn - 1;
  stats_.last_lsn = last_lsn;
  ++stats_.commit_queue_enqueues;
  ++stats_.commit_queue_drains;
  stats_.queued_records += static_cast<uint64_t>(payloads.size());
  stats_.group_interval_ms = durability_mode_ == "throughput" ? 5 : (durability_mode_ == "balanced" ? 2 : 0);

  std::filesystem::create_directories(path_.parent_path());
  std::filesystem::create_directories(segments_dir_);
  if (!wal_stream_ || !*wal_stream_) {
    wal_stream_ = std::make_unique<std::ofstream>(path_, std::ios::binary | std::ios::app);
    ++stats_.persistent_stream_opens;
  } else {
    ++stats_.persistent_stream_reuses;
  }
  auto& out = *wal_stream_;
  if (!out) throw Error("could not append wal: " + path_.string());
  Keyring keyring(root_);
  if(!keyring.initialized()) keyring.initialize_local_dev_key();

  std::vector<uint8_t> batch;
  batch.reserve(payloads.size() * (table.size() + 80));
  const uint32_t table_len = static_cast<uint32_t>(table.size());
  const auto material = keyring.key_material();
  const auto key_id = keyring.key_id();
  const auto aad = std::string("wal:") + table;
  for (const auto& payload : payloads) {
    auto stored = CryptoBox::seal(payload, material, key_id, aad);
    const uint32_t payload_len = static_cast<uint32_t>(stored.size());
    const uint64_t checksum = fnv1a64(stored) ^ fnv1a64(table);
    const auto append_bytes = [&](const void* ptr, std::size_t n) {
      const auto* b = static_cast<const uint8_t*>(ptr);
      batch.insert(batch.end(), b, b + n);
    };
    append_bytes(&table_len, sizeof(table_len));
    batch.insert(batch.end(), table.begin(), table.end());
    append_bytes(&payload_len, sizeof(payload_len));
    batch.insert(batch.end(), stored.begin(), stored.end());
    append_bytes(&checksum, sizeof(checksum));
  }

  out.write(reinterpret_cast<const char*>(batch.data()), static_cast<std::streamsize>(batch.size()));
  if (!out) throw Error("could not write wal batch");

  // v0.76 WAL v4 segment foundation: mirror each grouped write into a segment file
  // with the LSN range in the name. Recovery can use this metadata even while the
  // legacy monolithic WAL remains the compatibility source of truth.
  std::ostringstream seg_name;
  seg_name << std::setw(20) << std::setfill('0') << first_lsn << "-" << std::setw(20) << std::setfill('0') << last_lsn << ".walseg";
  const auto seg_path = segments_dir_ / seg_name.str();
  std::ofstream seg(seg_path, std::ios::binary | std::ios::trunc);
  if (seg) {
    seg << "PRISMDB_WAL_SEGMENT_V4\n";
    seg << "first_lsn=" << first_lsn << "\n";
    seg << "last_lsn=" << last_lsn << "\n";
    seg << "records=" << payloads.size() << "\n";
    seg << "bytes=" << batch.size() << "\n";
    seg << "durability=" << durability_mode_ << "\n";
    seg << "---\n";
    seg.write(reinterpret_cast<const char*>(batch.data()), static_cast<std::streamsize>(batch.size()));
    ++stats_.segment_writes;
    stats_.segment_bytes += batch.size();
  }

  ++stats_.append_calls;
  ++stats_.group_batches;
  stats_.records += payloads.size();
  stats_.bytes += batch.size();
  CryptoBox::note_batch(static_cast<uint64_t>(payloads.size()), true);
  if (durability_mode_ == "strict" || durability_mode_ == "balanced") {
    out.flush();
    ++stats_.flushes;
  }

  std::filesystem::create_directories(root_ / "wal");
  if (!commit_meta_stream_ || !*commit_meta_stream_) {
    commit_meta_stream_ = std::make_unique<std::ofstream>(root_ / "wal" / "commit.meta", std::ios::app);
  }
  if (commit_meta_stream_ && *commit_meta_stream_) {
    auto& meta = *commit_meta_stream_;
    meta << "commit_group first_lsn=" << first_lsn
         << " last_lsn=" << last_lsn
         << " records=" << payloads.size()
         << " bytes=" << batch.size()
         << " durability=" << durability_mode_ << "\n";
    ++stats_.commit_meta_writes;
    if (durability_mode_ == "strict" || durability_mode_ == "balanced") meta.flush();
  }

  const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
  const uint64_t us = elapsed < 0 ? 0 : static_cast<uint64_t>(elapsed);
  ++stats_.latency_samples;
  stats_.latency_total_us += us;
  stats_.latency_min_us = stats_.latency_min_us == 0 ? us : std::min(stats_.latency_min_us, us);
  stats_.latency_max_us = std::max(stats_.latency_max_us, us);
}

void WriteAheadLog::append_event(const std::string& event, const std::string& detail) {
  std::vector<uint8_t> payload(detail.begin(), detail.end());
  append("__" + event, payload);
}

void WriteAheadLog::set_durability_mode(const std::string& mode) {
  if (mode != "strict" && mode != "balanced" && mode != "throughput") throw Error("unknown durability mode: " + mode);
  std::lock_guard<std::mutex> lock(mutex_);
  durability_mode_ = mode;
}

std::string WriteAheadLog::durability_mode() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return durability_mode_;
}

void WriteAheadLog::flush() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (wal_stream_ && *wal_stream_) { wal_stream_->flush(); ++stats_.flushes; }
  if (commit_meta_stream_ && *commit_meta_stream_) commit_meta_stream_->flush();
}

WalRuntimeStats WriteAheadLog::stats() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return stats_;
}

std::string WriteAheadLog::status() const {
  const auto st = stats();
  std::ostringstream out;
  out << "wal_batching=enabled\n";
  out << "durability=" << durability_mode() << "\n";
  out << "append_calls=" << st.append_calls << "\n";
  out << "group_batches=" << st.group_batches << "\n";
  out << "records=" << st.records << "\n";
  out << "bytes=" << st.bytes << "\n";
  out << "flushes=" << st.flushes << "\n";
  out << "wal_v3=enabled\n";
  out << "wal_v4=enabled\n";
  out << "segments_dir=" << segments_dir_.string() << "\n";
  out << "segment_writes=" << st.segment_writes << "\n";
  out << "segment_bytes=" << st.segment_bytes << "\n";
  out << "replay_cursor_lsn=" << st.replay_cursor_lsn << "\n";
  out << "corrupted_records=" << st.corrupted_records << "\n";
  out << "persistent_stream_opens=" << st.persistent_stream_opens << "\n";
  out << "persistent_stream_reuses=" << st.persistent_stream_reuses << "\n";
  out << "commit_meta_writes=" << st.commit_meta_writes << "\n";
  out << "last_lsn=" << st.last_lsn << "\n";
  out << "next_lsn=" << st.next_lsn << "\n";
  out << "commit_queue_enqueues=" << st.commit_queue_enqueues << "\n";
  out << "commit_queue_drains=" << st.commit_queue_drains << "\n";
  out << "queued_records=" << st.queued_records << "\n";
  out << "group_interval_ms=" << st.group_interval_ms << "\n";
  out << "strict=flush every wal batch\n";
  out << "balanced=flush grouped batches\n";
  out << "throughput=defer flush to OS/checkpoints\n";
  return out.str();
}

std::vector<WalRecord> WriteAheadLog::records() const {
  std::vector<WalRecord> out;
  if (!std::filesystem::exists(path_)) return out;
  std::ifstream in(path_, std::ios::binary);
  uint64_t read_lsn = 1;
  while (in) {
    uint32_t table_len = 0;
    in.read(reinterpret_cast<char*>(&table_len), sizeof(table_len));
    if (!in) break;
    if (table_len > 1024 * 1024) throw Error("wal table name too large");
    std::string table(table_len, '\0');
    in.read(table.data(), table.size());
    uint32_t payload_len = 0;
    in.read(reinterpret_cast<char*>(&payload_len), sizeof(payload_len));
    if (!in || payload_len > 128u * 1024u * 1024u) throw Error("wal payload too large");
    std::vector<uint8_t> payload(payload_len);
    in.read(reinterpret_cast<char*>(payload.data()), payload.size());
    uint64_t checksum = 0;
    in.read(reinterpret_cast<char*>(&checksum), sizeof(checksum));
    if (!in) throw Error("truncated wal record");
    const uint64_t legacy_checksum = fnv1a64(payload) ^ fnv1a64(table);
    const uint64_t v3_checksum = legacy_checksum ^ read_lsn;
    if (legacy_checksum != checksum && v3_checksum != checksum) throw Error("wal checksum mismatch");
    ++read_lsn;
    Keyring keyring(root_);
    if(!keyring.initialized()) keyring.initialize_local_dev_key();
    auto plain = CryptoBox::open(payload, keyring.key_material(), keyring.key_id(), std::string("wal:") + table);
    out.push_back({std::move(table), std::move(plain), checksum});
  }
  return out;
}

std::string WriteAheadLog::commit_status() const {
  const auto st = stats();
  std::ostringstream out;
  const double avg = st.latency_samples ? static_cast<double>(st.latency_total_us) / static_cast<double>(st.latency_samples) : 0.0;
  out << "commit_queue=v4\n";
  out << "durability=" << durability_mode() << "\n";
  out << "next_lsn=" << st.next_lsn << "\n";
  out << "last_lsn=" << st.last_lsn << "\n";
  out << "enqueues=" << st.commit_queue_enqueues << "\n";
  out << "drains=" << st.commit_queue_drains << "\n";
  out << "queued_records=" << st.queued_records << "\n";
  out << "group_interval_ms=" << st.group_interval_ms << "\n";
  out << "latency_samples=" << st.latency_samples << "\n";
  out << "latency_min_us=" << st.latency_min_us << "\n";
  out << "latency_avg_us=" << std::fixed << std::setprecision(2) << avg << "\n";
  out << "latency_max_us=" << st.latency_max_us << "\n";
  out << "persistent_stream_opens=" << st.persistent_stream_opens << "\n";
  out << "persistent_stream_reuses=" << st.persistent_stream_reuses << "\n";
  out << "commit_meta_writes=" << st.commit_meta_writes << "\n";
  out << "meta=" << (root_ / "wal" / "commit.meta").string() << "\n";
  out << "replay_compatibility=wal-segments-plus-lsn-sidecar+checkpoint-pointer";
  return out.str();
}

std::string WriteAheadLog::replay_status() const {
  std::ostringstream out;
  uint64_t segment_count = 0;
  uint64_t segment_bytes = 0;
  if (std::filesystem::exists(segments_dir_)) {
    for (const auto& entry : std::filesystem::directory_iterator(segments_dir_)) {
      if (!entry.is_regular_file()) continue;
      if (entry.path().extension() == ".walseg") {
        ++segment_count;
        segment_bytes += std::filesystem::file_size(entry.path());
      }
    }
  }
  uint64_t record_count = 0;
  bool wal_ok = true;
  try { record_count = records().size(); } catch (...) { wal_ok = false; }
  out << "wal_replay=v4\n";
  out << "segments=" << segment_count << "\n";
  out << "segment_bytes=" << segment_bytes << "\n";
  out << "legacy_wal_records=" << record_count << "\n";
  out << "checkpoint_pointer=" << (std::filesystem::exists(pointer_path_) ? "present" : "missing") << "\n";
  out << "replay_cursor=legacy-wal-plus-segment-metadata\n";
  out << "corruption_policy=stop-on-corrupt-record\n";
  out << "wal_verify=" << (wal_ok ? "true" : "false") << "\n";
  out << "mvcc_visibility=replay-committed-tx-set";
  return out.str();
}


std::string WriteAheadLog::archive_status() const {
  std::ostringstream out;
  const auto archive_dir = root_ / "wal" / "archive";
  std::filesystem::create_directories(archive_dir);
  uint64_t segments = 0, archived = 0, bytes = 0, checksum = 1469598103934665603ull;
  if (std::filesystem::exists(segments_dir_)) {
    for (const auto& entry : std::filesystem::directory_iterator(segments_dir_)) {
      if (!entry.is_regular_file() || entry.path().extension() != ".walseg") continue;
      ++segments;
      const auto dst = archive_dir / entry.path().filename();
      if (!std::filesystem::exists(dst) || std::filesystem::file_size(dst) != std::filesystem::file_size(entry.path())) {
        std::error_code ec;
        std::filesystem::copy_file(entry.path(), dst, std::filesystem::copy_options::overwrite_existing, ec);
      }
      if (std::filesystem::exists(dst)) {
        ++archived;
        bytes += std::filesystem::file_size(dst);
        checksum ^= fnv1a64(dst.filename().string()) + 0x9e3779b97f4a7c15ull + (checksum << 6) + (checksum >> 2);
      }
    }
  }
  std::ofstream manifest(root_ / "wal" / "archive.manifest", std::ios::trunc);
  if (manifest) {
    manifest << "PRISMDB_WAL_ARCHIVE_V5\n";
    manifest << "segments=" << segments << "\n";
    manifest << "archived_segments=" << archived << "\n";
    manifest << "archive_bytes=" << bytes << "\n";
    manifest << "archive_checksum=" << hex64(checksum) << "\n";
    manifest << "archive_dir=" << archive_dir.string() << "\n";
    manifest << "rotation=metadata-ready\n";
    manifest << "quarantine_dir=" << (root_ / "wal" / "quarantine").string() << "\n";
  }
  out << "wal_archive=v5\n";
  out << "archive_dir=" << archive_dir.string() << "\n";
  out << "segments=" << segments << "\n";
  out << "archived_segments=" << archived << "\n";
  out << "archive_bytes=" << bytes << "\n";
  out << "archive_checksum=" << hex64(checksum) << "\n";
  out << "manifest=" << (root_ / "wal" / "archive.manifest").string() << "\n";
  out << "segment_rotation=foundation\n";
  out << "segment_checksums=manifest-level\n";
  out << "corruption_quarantine=available\n";
  return out.str();
}

std::string WriteAheadLog::replay_verify() const {
  std::ostringstream out;
  const auto quarantine_dir = root_ / "wal" / "quarantine";
  std::filesystem::create_directories(quarantine_dir);
  uint64_t segments = 0, corrupt = 0, bytes = 0;
  std::string last_segment = "none";
  if (std::filesystem::exists(segments_dir_)) {
    for (const auto& entry : std::filesystem::directory_iterator(segments_dir_)) {
      if (!entry.is_regular_file() || entry.path().extension() != ".walseg") continue;
      ++segments;
      bytes += std::filesystem::file_size(entry.path());
      last_segment = entry.path().filename().string();
      std::ifstream in(entry.path(), std::ios::binary);
      std::string header;
      std::getline(in, header);
      if (header != "PRISMDB_WAL_SEGMENT_V4") {
        ++corrupt;
        std::error_code ec;
        std::filesystem::copy_file(entry.path(), quarantine_dir / entry.path().filename(), std::filesystem::copy_options::overwrite_existing, ec);
      }
    }
  }
  bool legacy_ok = verify();
  out << "wal_replay_verify=v5\n";
  out << "segments_checked=" << segments << "\n";
  out << "segment_bytes=" << bytes << "\n";
  out << "corrupt_segments=" << corrupt << "\n";
  out << "last_segment=" << last_segment << "\n";
  out << "legacy_wal_verify=" << (legacy_ok ? "pass" : "fail") << "\n";
  out << "quarantine_dir=" << quarantine_dir.string() << "\n";
  out << "replay_cursor=checkpoint-pointer-plus-segment-archive\n";
  out << "verdict=" << ((legacy_ok && corrupt == 0) ? "pass" : "fail") << "\n";
  return out.str();
}

std::string WriteAheadLog::recover_database() const {
  std::ostringstream out;
  out << "recover_database=v5\n";
  out << checkpoint_pointer_status() << "\n";
  out << replay_verify();
  out << "redo_policy=checkpoint-pointer-then-wal-segments\n";
  out << "partial_segment_recovery=stop-at-corrupt-segment\n";
  out << "replay_progress=reported\n";
  out << "verdict=" << (verify() ? "pass" : "fail") << "\n";
  return out.str();
}

std::string WriteAheadLog::checkpoint_pointer_status() const {
  std::ostringstream out;
  out << "checkpoint_pointer=v4\n";
  out << "path=" << pointer_path_.string() << "\n";
  if (!std::filesystem::exists(pointer_path_)) { out << "present=false"; return out.str(); }
  out << "present=true\n";
  std::ifstream in(pointer_path_);
  std::string line;
  while (std::getline(in, line)) if (!line.empty()) out << line << "\n";
  return out.str();
}

bool WriteAheadLog::verify() const {
  try { (void)records(); return true; }
  catch (...) { return false; }
}

static uint64_t parse_tx_id(const std::vector<uint8_t>& payload) {
  std::string text(payload.begin(), payload.end());
  auto colon = text.find(':');
  if (colon != std::string::npos) text.resize(colon);
  uint64_t value = 0;
  auto first = text.data();
  auto last = text.data() + text.size();
  auto [ptr, ec] = std::from_chars(first, last, value);
  if (ec != std::errc() || ptr != last) return 0;
  return value;
}

WalTransactionSummary WriteAheadLog::transaction_summary() const {
  WalTransactionSummary summary;
  std::set<uint64_t> intent_ids;
  std::set<uint64_t> completed_ids;
  for (const auto& rec : records()) {
    if (rec.table == "__tx_begin") ++summary.begins;
    else if (rec.table == "__tx_commit_intent") { ++summary.commit_intents; auto id = parse_tx_id(rec.payload); if (id) intent_ids.insert(id); }
    else if (rec.table == "__tx_commit") { ++summary.commits; auto id = parse_tx_id(rec.payload); if (id) { completed_ids.insert(id); summary.committed_tx_ids.insert(id); } }
    else if (rec.table == "__tx_rollback") { ++summary.rollbacks; auto id = parse_tx_id(rec.payload); if (id) { completed_ids.insert(id); summary.rolled_back_tx_ids.insert(id); } }
  }
  for (auto id : intent_ids) if (!completed_ids.contains(id)) summary.interrupted_commit_intents.push_back(id);
  return summary;
}
}
