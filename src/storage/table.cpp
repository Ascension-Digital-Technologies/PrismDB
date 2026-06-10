#include "storage/table.hpp"
#include "record/codec.hpp"
#include "query/vectorized.hpp"
#include "runtime/error.hpp"
#include "runtime/hash.hpp"
#include "security/crypto.hpp"
#include "security/keyring.hpp"
#include <algorithm>
#include <fstream>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <sstream>

namespace prism {
namespace {
struct CacheStamp {
  bool exists = false;
  uintmax_t size = 0;
  std::filesystem::file_time_type mtime{};
};

static CacheStamp stamp_for(const std::filesystem::path& p) {
  CacheStamp s;
  s.exists = std::filesystem::exists(p);
  if (s.exists) {
    s.size = std::filesystem::file_size(p);
    s.mtime = std::filesystem::last_write_time(p);
  }
  return s;
}

static bool same_stamp(const CacheStamp& a, const CacheStamp& b) {
  return a.exists == b.exists && a.size == b.size && (!a.exists || a.mtime == b.mtime);
}

template <typename T>
struct CachedVector {
  CacheStamp stamp{};
  std::vector<T> values{};
};

struct CachedCount {
  CacheStamp stamp{};
  uint64_t value = 0;
  bool valid = false;
};

struct CachedPayload {
  CacheStamp stamp{};
  std::vector<uint8_t> payload{};
};

struct TableRuntimeCache {
  std::mutex mu;
  std::unordered_map<std::string, CachedVector<std::pair<uint64_t,uint64_t>>> tombstones;
  std::unordered_map<std::string, CachedVector<RowVersionMeta>> metas;
  std::unordered_map<std::string, CachedVector<uint64_t>> offsets;
  std::unordered_map<std::string, CachedCount> counts;
  std::unordered_map<std::string, CachedPayload> point_payloads;
  uint64_t hits = 0;
  uint64_t misses = 0;
  uint64_t invalidations = 0;
  uint64_t point_payload_hits = 0;
  uint64_t point_payload_misses = 0;
};

static TableRuntimeCache& table_cache() {
  static TableRuntimeCache cache;
  return cache;
}

static std::string key_for(const std::filesystem::path& p) { return p.string(); }

static void invalidate_cache_file(const std::filesystem::path& p) {
  auto& cache = table_cache();
  std::lock_guard<std::mutex> lock(cache.mu);
  const auto k = key_for(p);
  cache.tombstones.erase(k);
  cache.metas.erase(k);
  cache.offsets.erase(k);
  cache.counts.erase(k);
  for (auto it = cache.point_payloads.begin(); it != cache.point_payloads.end(); ) {
    if (it->first.rfind(k + "#", 0) == 0) it = cache.point_payloads.erase(it);
    else ++it;
  }
  ++cache.invalidations;
}
}
static constexpr const char* MAGIC="PRISMTB3\n";
static constexpr size_t MAGIC_LEN=9;
static constexpr uint8_t ROW_KIND_INSERT = 1;
static constexpr uint8_t ROW_KIND_UPDATE = 2;
static constexpr uint8_t ROW_KIND_DELETE = 3;

TableFile::TableFile(std::filesystem::path root,std::string name){
  root_=root;
  auto d=root/"tables"; std::filesystem::create_directories(d);
  path_=d/(name+".tbl"); tombstone_path_=d/(name+".del"); meta_path_=d/(name+".txm"); offsets_path_=d/(name+".ofs"); count_path_=d/(name+".cnt");
}

static bool schema_encrypted(const TableSchema& s){
  for(const auto& c : s.columns) if(c.encrypted) return true;
  return false;
}

std::vector<uint8_t> TableFile::protect_payload(const TableSchema& s,const std::vector<uint8_t>& payload,uint64_t row_id) const {
  if(!schema_encrypted(s)) return payload;
  Keyring keyring(root_);
  if(!keyring.initialized()) const_cast<Keyring&>(keyring).initialize_local_dev_key();
  return CryptoBox::seal(payload, keyring.key_material(), keyring.key_id(), path_.filename().string()+":"+std::to_string(row_id));
}

std::vector<uint8_t> TableFile::unprotect_payload(const TableSchema& s,const std::vector<uint8_t>& payload,uint64_t row_id) const {
  (void)s;
  if(!CryptoBox::is_sealed(payload)) return payload;
  Keyring keyring(root_);
  if(!keyring.initialized()) const_cast<Keyring&>(keyring).initialize_local_dev_key();
  return CryptoBox::open(payload, keyring.key_material(), keyring.key_id(), path_.filename().string()+":"+std::to_string(row_id));
}

bool TableFile::tx_committed(uint64_t tx_id,const std::set<uint64_t>& committed_tx_ids){ return tx_id==0 || committed_tx_ids.contains(tx_id); }

void TableFile::append(const TableSchema& s,const Row& r){ append_tx(s,r,0); }
void TableFile::append_tx(const TableSchema& s,const Row& r,uint64_t tx_id){ (void)append_encoded_tx(s,Codec::encode(s,r),tx_id); }
uint64_t TableFile::append_encoded(const std::vector<uint8_t>& payload){ return append_encoded_tx(payload,0); }

void TableFile::write_row_count(uint64_t count) const {
  std::ofstream out(count_path_, std::ios::binary | std::ios::trunc);
  if(!out) throw Error("could not update row count metadata");
  out.write(reinterpret_cast<const char*>(&count), sizeof(count));
  out.close();
  auto& cache = table_cache();
  std::lock_guard<std::mutex> lock(cache.mu);
  auto& entry = cache.counts[key_for(count_path_)];
  entry.stamp = stamp_for(count_path_);
  entry.value = count;
  entry.valid = true;
}


uint64_t TableFile::reserve_row_id() const {
  return count_rows();
}

uint64_t TableFile::append_encoded_tx(const std::vector<uint8_t>& payload,uint64_t tx_id){
  auto ids = append_encoded_batch_tx(std::vector<std::vector<uint8_t>>{payload}, tx_id);
  return ids.empty() ? 0 : ids.front();
}

uint64_t TableFile::append_encoded_tx(const TableSchema& s,const std::vector<uint8_t>& payload,uint64_t tx_id){
  const uint64_t row_id = count_rows();
  auto sealed = protect_payload(s, payload, row_id);
  auto ids = append_encoded_batch_tx(std::vector<std::vector<uint8_t>>{sealed}, tx_id);
  return ids.empty() ? 0 : ids.front();
}

std::vector<uint64_t> TableFile::append_encoded_batch_tx(const TableSchema& s,const std::vector<std::vector<uint8_t>>& payloads,uint64_t tx_id){
  if(payloads.empty()) return {};
  if(!schema_encrypted(s)) return append_encoded_batch_tx(payloads, tx_id);
  std::vector<std::vector<uint8_t>> sealed;
  sealed.reserve(payloads.size());
  uint64_t row_id = count_rows();
  Keyring keyring(root_);
  if(!keyring.initialized()) keyring.initialize_local_dev_key();
  const auto material = keyring.key_material();
  const auto key_id = keyring.key_id();
  const auto table_name = path_.filename().string();
  for(const auto& payload : payloads) {
    sealed.push_back(CryptoBox::seal(payload, material, key_id, table_name + ":" + std::to_string(row_id++)));
  }
  CryptoBox::note_batch(static_cast<uint64_t>(payloads.size()), false);
  return append_encoded_batch_tx(sealed, tx_id);
}

std::vector<uint64_t> TableFile::append_encoded_batch_tx(const std::vector<std::vector<uint8_t>>& payloads,uint64_t tx_id){
  std::vector<uint64_t> ids;
  if(payloads.empty()) return ids;
  ids.reserve(payloads.size());
  const uint64_t first_id = reserve_row_id();
  bool exists=std::filesystem::exists(path_);
  std::ofstream out(path_,std::ios::binary|std::ios::app);
  if(!out)throw Error("could not append table");
  if(!exists||std::filesystem::file_size(path_)==0)out.write(MAGIC,MAGIC_LEN);
  std::ofstream offsets(offsets_path_, std::ios::binary | std::ios::app);
  if(!offsets) throw Error("could not append row offsets");
  std::ofstream meta(meta_path_,std::ios::binary|std::ios::app);
  if(!meta) throw Error("could not append row transaction metadata");
  uint64_t row_id=first_id;
  for(const auto& payload: payloads){
    if(payload.size() > 128u*1024u*1024u) throw Error("row too large");
    const auto pos = static_cast<uint64_t>(out.tellp());
    offsets.write(reinterpret_cast<const char*>(&pos), sizeof(pos));
    uint32_t n=(uint32_t)payload.size(); uint64_t checksum=fnv1a64(payload);
    out.write((const char*)&n,sizeof(n)); out.write((const char*)payload.data(),static_cast<std::streamsize>(payload.size())); out.write((const char*)&checksum,sizeof(checksum));
    const uint8_t kind = tx_id == 0 ? ROW_KIND_INSERT : ROW_KIND_UPDATE;
    meta.write(reinterpret_cast<const char*>(&row_id), sizeof(row_id));
    meta.write(reinterpret_cast<const char*>(&tx_id), sizeof(tx_id));
    meta.write(reinterpret_cast<const char*>(&kind), sizeof(kind));
    ids.push_back(row_id++);
  }
  write_row_count(first_id + static_cast<uint64_t>(payloads.size()));
  invalidate_cache_file(path_);
  invalidate_cache_file(offsets_path_);
  invalidate_cache_file(meta_path_);
  return ids;
}

void TableFile::tombstone(uint64_t row_id) const { tombstone_tx(row_id,0); }
void TableFile::tombstone_tx(uint64_t row_id,uint64_t tx_id) const {
  tombstone_many_tx(std::vector<uint64_t>{row_id}, tx_id);
}

void TableFile::tombstone_many_tx(const std::vector<uint64_t>& row_ids,uint64_t tx_id) const {
  if(row_ids.empty()) return;
  std::ofstream out(tombstone_path_, std::ios::binary | std::ios::app);
  if(!out) throw Error("could not append tombstone");
  std::ofstream meta(meta_path_,std::ios::binary|std::ios::app);
  if(!meta) throw Error("could not append tombstone transaction metadata");
  const uint8_t kind = ROW_KIND_DELETE;
  for(uint64_t row_id : row_ids) {
    out.write(reinterpret_cast<const char*>(&row_id), sizeof(row_id));
    out.write(reinterpret_cast<const char*>(&tx_id), sizeof(tx_id));
    meta.write(reinterpret_cast<const char*>(&row_id), sizeof(row_id));
    meta.write(reinterpret_cast<const char*>(&tx_id), sizeof(tx_id));
    meta.write(reinterpret_cast<const char*>(&kind), sizeof(kind));
  }
  invalidate_cache_file(tombstone_path_);
  invalidate_cache_file(meta_path_);
}

std::vector<std::pair<uint64_t,uint64_t>> TableFile::tombstones() const {
  const auto k = key_for(tombstone_path_);
  const auto stamp = stamp_for(tombstone_path_);
  {
    auto& cache = table_cache();
    std::lock_guard<std::mutex> lock(cache.mu);
    auto it = cache.tombstones.find(k);
    if(it != cache.tombstones.end() && same_stamp(it->second.stamp, stamp)) { ++cache.hits; return it->second.values; }
    ++cache.misses;
  }
  std::vector<std::pair<uint64_t,uint64_t>> ids;
  if(stamp.exists) {
    std::ifstream in(tombstone_path_, std::ios::binary);
    while(in){ uint64_t id=0, tx=0; in.read(reinterpret_cast<char*>(&id), sizeof(id)); if(!in) break; in.read(reinterpret_cast<char*>(&tx), sizeof(tx)); if(!in) throw Error("truncated tombstone transaction metadata"); ids.push_back({id,tx}); }
  }
  auto& cache = table_cache();
  std::lock_guard<std::mutex> lock(cache.mu);
  cache.tombstones[k] = CachedVector<std::pair<uint64_t,uint64_t>>{stamp, ids};
  return ids;
}


std::vector<RowVersionMeta> TableFile::row_meta() const {
  const auto k = key_for(meta_path_);
  const auto stamp = stamp_for(meta_path_);
  {
    auto& cache = table_cache();
    std::lock_guard<std::mutex> lock(cache.mu);
    auto it = cache.metas.find(k);
    if(it != cache.metas.end() && same_stamp(it->second.stamp, stamp)) { ++cache.hits; return it->second.values; }
    ++cache.misses;
  }
  std::vector<RowVersionMeta> out;
  if(stamp.exists) {
    std::ifstream in(meta_path_, std::ios::binary);
    while(in){ RowVersionMeta m; in.read(reinterpret_cast<char*>(&m.row_id), sizeof(m.row_id)); if(!in) break; in.read(reinterpret_cast<char*>(&m.tx_id), sizeof(m.tx_id)); in.read(reinterpret_cast<char*>(&m.kind), sizeof(m.kind)); if(!in) throw Error("truncated row transaction metadata"); out.push_back(m); }
  }
  auto& cache = table_cache();
  std::lock_guard<std::mutex> lock(cache.mu);
  cache.metas[k] = CachedVector<RowVersionMeta>{stamp, out};
  return out;
}


uint64_t TableFile::tx_for_row(uint64_t row_id) const {
  uint64_t tx=0;
  for(const auto& m: row_meta()) if(m.row_id==row_id && (m.kind==ROW_KIND_INSERT || m.kind==ROW_KIND_UPDATE)) tx=m.tx_id;
  return tx;
}

bool TableFile::is_live(uint64_t row_id) const { auto ids=tombstones(); return std::none_of(ids.begin(), ids.end(), [&](auto v){ return v.first==row_id; }); }
bool TableFile::is_live_committed(uint64_t row_id,const std::set<uint64_t>& committed_tx_ids) const {
  if(!tx_committed(tx_for_row(row_id), committed_tx_ids)) return false;
  for(const auto& [dead_id, tx_id]: tombstones()) if(dead_id==row_id && tx_committed(tx_id, committed_tx_ids)) return false;
  return true;
}

static bool read_payload(std::ifstream& in, std::vector<uint8_t>& p) {
  uint32_t n=0; in.read((char*)&n,sizeof(n)); if(!in)return false; if(n>128u*1024u*1024u)throw Error("row too large");
  p.assign(n,0); in.read((char*)p.data(),static_cast<std::streamsize>(n)); uint64_t checksum=0; in.read((char*)&checksum,sizeof(checksum));
  if(!in)throw Error("truncated row");
  if(fnv1a64(p)!=checksum)throw Error("row checksum mismatch");
  return true;
}

void TableFile::rebuild_offsets_and_count() const {
  if(!std::filesystem::exists(path_) || std::filesystem::file_size(path_) == 0){ write_row_count(0); std::ofstream(offsets_path_, std::ios::binary | std::ios::trunc); return; }
  std::ifstream in(path_,std::ios::binary); char m[MAGIC_LEN]{}; in.read(m,MAGIC_LEN); if(std::string(m,MAGIC_LEN)!=MAGIC)throw Error("bad table magic");
  std::ofstream offsets(offsets_path_, std::ios::binary | std::ios::trunc); if(!offsets) throw Error("could not rebuild row offsets");
  uint64_t count=0; std::vector<uint8_t> p;
  while(true){
    const auto pos = static_cast<uint64_t>(in.tellg());
    if(!read_payload(in,p)) break;
    offsets.write(reinterpret_cast<const char*>(&pos), sizeof(pos));
    ++count;
  }
  write_row_count(count);
}

std::vector<uint64_t> TableFile::row_offsets() const {
  const uint64_t rows = count_rows();
  if(rows == 0) return {};
  if(!std::filesystem::exists(offsets_path_) || std::filesystem::file_size(offsets_path_) < rows * sizeof(uint64_t)) rebuild_offsets_and_count();
  const auto k = key_for(offsets_path_);
  const auto stamp = stamp_for(offsets_path_);
  {
    auto& cache = table_cache();
    std::lock_guard<std::mutex> lock(cache.mu);
    auto it = cache.offsets.find(k);
    if(it != cache.offsets.end() && same_stamp(it->second.stamp, stamp)) { ++cache.hits; return it->second.values; }
    ++cache.misses;
  }
  std::vector<uint64_t> offsets(rows);
  std::ifstream in(offsets_path_, std::ios::binary);
  if(!in) throw Error("could not read row offsets");
  in.read(reinterpret_cast<char*>(offsets.data()), static_cast<std::streamsize>(offsets.size()*sizeof(uint64_t)));
  if(!in) throw Error("truncated row offsets");
  auto& cache = table_cache();
  std::lock_guard<std::mutex> lock(cache.mu);
  cache.offsets[k] = CachedVector<uint64_t>{stamp, offsets};
  return offsets;
}


std::vector<StoredRow> TableFile::read_all_with_ids(const TableSchema& s) const{ return read_all_with_ids_committed(s,{}); }
std::vector<StoredRow> TableFile::read_all_with_ids_committed(const TableSchema& s,const std::set<uint64_t>& committed_tx_ids) const{
  std::vector<StoredRow> rows; if(!std::filesystem::exists(path_))return rows;
  std::unordered_map<uint64_t,uint64_t> row_tx;
  for(const auto& m: row_meta()) if(m.kind==ROW_KIND_INSERT || m.kind==ROW_KIND_UPDATE) row_tx[m.row_id]=m.tx_id;
  std::unordered_set<uint64_t> committed_dead;
  for(const auto& [dead_id, tx_id]: tombstones()) if(tx_committed(tx_id, committed_tx_ids)) committed_dead.insert(dead_id);
  std::ifstream in(path_,std::ios::binary); char m[MAGIC_LEN]{}; in.read(m,MAGIC_LEN); if(std::string(m,MAGIC_LEN)!=MAGIC)throw Error("bad table magic");
  std::vector<uint8_t> p; uint64_t row_id=0; rows.reserve(static_cast<size_t>(count_rows()));
  while(read_payload(in,p)){
    const auto it=row_tx.find(row_id);
    const uint64_t tx_id = it==row_tx.end()?0:it->second;
    if(tx_committed(tx_id,committed_tx_ids) && !committed_dead.contains(row_id)) { auto plain=unprotect_payload(s,p,row_id); rows.push_back({row_id, tx_id, Codec::decode(s,plain)}); }
    ++row_id;
  }
  return rows;
}
std::vector<Row> TableFile::read_all(const TableSchema& s) const{ return read_all_committed(s,{}); }
std::vector<Row> TableFile::read_all_committed(const TableSchema& s,const std::set<uint64_t>& committed_tx_ids) const{ std::vector<Row> rows; auto stored_rows=read_all_with_ids_committed(s,committed_tx_ids); rows.reserve(stored_rows.size()); for(auto& stored: stored_rows) rows.push_back(std::move(stored.row)); return rows; }

std::vector<uint64_t> TableFile::scan_matching_row_ids_committed(const TableSchema& s,size_t column_index,const std::string& op,const Value& value,const std::set<uint64_t>& committed_tx_ids) const {
  return scan_matching_row_ids_vectorized_committed(s, column_index, op, value, committed_tx_ids).row_ids;
}

static bool value_as_double(const Value& v, double& out) {
  if (auto p = std::get_if<int64_t>(&v)) { out = static_cast<double>(*p); return true; }
  if (auto p = std::get_if<double>(&v)) { out = *p; return true; }
  return false;
}

ScanResult TableFile::scan_matching_row_ids_vectorized_committed(const TableSchema& s,size_t column_index,const std::string& op,const Value& value,const std::set<uint64_t>& committed_tx_ids) const {
  ScanResult result;
  if(!std::filesystem::exists(path_)) return result;
  const bool numeric_candidate = column_index < s.columns.size() &&
    (s.columns[column_index].type == ValueType::Int || s.columns[column_index].type == ValueType::Decimal || s.columns[column_index].type == ValueType::Float) &&
    VectorizedFilter::supports_operator(op);
  double rhs = 0.0;
  const bool numeric_rhs = value_as_double(value, rhs);

  std::unordered_map<uint64_t,uint64_t> row_tx;
  for(const auto& m: row_meta()) if(m.kind==ROW_KIND_INSERT || m.kind==ROW_KIND_UPDATE) row_tx[m.row_id]=m.tx_id;
  std::unordered_set<uint64_t> committed_dead;
  for(const auto& [dead_id, tx_id]: tombstones()) if(tx_committed(tx_id, committed_tx_ids)) committed_dead.insert(dead_id);
  std::ifstream in(path_,std::ios::binary);
  if(!in) throw Error("could not read table");
  char m[MAGIC_LEN]{}; in.read(m,MAGIC_LEN);
  if(std::string(m,MAGIC_LEN)!=MAGIC) throw Error("bad table magic");
  std::vector<uint8_t> payload;
  const auto estimated_rows = static_cast<size_t>(count_rows());
  result.row_ids.reserve(estimated_rows/4 + 1);
  result.stats.rows_seen = static_cast<uint64_t>(estimated_rows);
  result.stats.row_id_source_rows = static_cast<uint64_t>(estimated_rows);
  result.stats.scan_batch_size = 4096;

  std::vector<uint64_t> numeric_row_ids;
  std::vector<double> numeric_values;
  if(numeric_candidate && numeric_rhs) {
    numeric_row_ids.reserve(estimated_rows);
    numeric_values.reserve(estimated_rows);
    result.stats.mode = "numeric-column-batch";
  } else {
    result.stats.mode = "scalar-row-filter";
  }

  uint64_t row_id=0;
  uint64_t decoded_batch_rows = 0;
  while(read_payload(in,payload)){
    if ((decoded_batch_rows % result.stats.scan_batch_size) == 0) ++result.stats.column_decode_batches;
    ++decoded_batch_rows;
    const auto it=row_tx.find(row_id);
    const uint64_t tx_id = it==row_tx.end()?0:it->second;
    if(tx_committed(tx_id,committed_tx_ids) && !committed_dead.contains(row_id)){
      auto plain = unprotect_payload(s,payload,row_id);
      auto column_value = Codec::decode_column(s,plain,column_index);
      if(numeric_candidate && numeric_rhs) {
        double x = 0.0;
        if(value_as_double(column_value, x)) { numeric_row_ids.push_back(row_id); numeric_values.push_back(x); }
      } else if(compare_values(column_value,op,value)) {
        result.row_ids.push_back(row_id);
      }
    }
    ++row_id;
  }

  if(numeric_candidate && numeric_rhs) {
    result.stats.predicate_batches = numeric_values.empty() ? 0 : (static_cast<uint64_t>(numeric_values.size()) + result.stats.scan_batch_size - 1) / result.stats.scan_batch_size;
    result.stats.match_mask_used = true;
    result.row_ids = VectorizedFilter::filter_numeric(numeric_row_ids, numeric_values, op, rhs, &result.stats);
  } else {
    result.stats.predicate_batches = result.stats.column_decode_batches;
    result.stats.matched_rows = static_cast<uint64_t>(result.row_ids.size());
    result.stats.match_mask_used = false;
  }
  result.stats.projection_fetch_rows = static_cast<uint64_t>(result.row_ids.size());
  result.stats.result_chunks = result.row_ids.empty() ? 0 : (static_cast<uint64_t>(result.row_ids.size()) + result.stats.scan_batch_size - 1) / result.stats.scan_batch_size;
  return result;
}
std::vector<StoredRow> TableFile::read_rows_with_ids(const TableSchema& s, const std::vector<uint64_t>& row_ids) const { return read_rows_with_ids_committed(s,row_ids,{}); }
std::vector<StoredRow> TableFile::read_rows_with_ids_committed(const TableSchema& s, const std::vector<uint64_t>& row_ids,const std::set<uint64_t>& committed_tx_ids) const {
  std::vector<StoredRow> rows; if (row_ids.empty() || !std::filesystem::exists(path_)) return rows;
  const auto offsets = row_offsets();
  std::unordered_map<uint64_t,uint64_t> row_tx;
  for(const auto& m: row_meta()) if(m.kind==ROW_KIND_INSERT || m.kind==ROW_KIND_UPDATE) row_tx[m.row_id]=m.tx_id;
  std::unordered_set<uint64_t> committed_dead;
  for(const auto& [dead_id, tx_id]: tombstones()) if(tx_committed(tx_id, committed_tx_ids)) committed_dead.insert(dead_id);
  std::ifstream in(path_, std::ios::binary); if(!in) throw Error("could not read table");
  std::vector<uint8_t> p; rows.reserve(row_ids.size());
  for(auto row_id : row_ids){
    if(row_id >= offsets.size()) continue;
    const auto it=row_tx.find(row_id);
    const uint64_t tx_id = it==row_tx.end()?0:it->second;
    if(!tx_committed(tx_id,committed_tx_ids) || committed_dead.contains(row_id)) continue;
    in.clear(); in.seekg(static_cast<std::streamoff>(offsets[row_id]), std::ios::beg);
    if(!read_payload(in,p)) throw Error("missing row payload");
    auto plain=unprotect_payload(s,p,row_id);
    rows.push_back(StoredRow{row_id, tx_id, Codec::decode(s,plain)});
  }
  return rows;
}
std::vector<Row> TableFile::read_rows(const TableSchema& s, const std::vector<uint64_t>& row_ids) const { return read_rows_committed(s,row_ids,{}); }
std::vector<Row> TableFile::read_rows_committed(const TableSchema& s, const std::vector<uint64_t>& row_ids,const std::set<uint64_t>& committed_tx_ids) const { std::vector<Row> rows; auto stored_rows=read_rows_with_ids_committed(s,row_ids,committed_tx_ids); rows.reserve(stored_rows.size()); for(auto& stored: stored_rows) rows.push_back(std::move(stored.row)); return rows; }

std::optional<StoredRow> TableFile::read_one_with_id_committed(const TableSchema& s, uint64_t row_id,const std::set<uint64_t>& committed_tx_ids) const {
  if(!std::filesystem::exists(path_)) return std::nullopt;
  const auto offsets = row_offsets();
  if(row_id >= offsets.size()) return std::nullopt;
  const uint64_t tx_id = tx_for_row(row_id);
  if(!tx_committed(tx_id, committed_tx_ids)) return std::nullopt;
  for(const auto& [dead_id, dead_tx] : tombstones()) {
    if(dead_id == row_id && tx_committed(dead_tx, committed_tx_ids)) return std::nullopt;
  }
  const auto data_stamp = stamp_for(path_);
  const auto payload_key = key_for(path_) + "#" + std::to_string(row_id);
  std::vector<uint8_t> payload;
  {
    auto& cache = table_cache();
    std::lock_guard<std::mutex> lock(cache.mu);
    auto it = cache.point_payloads.find(payload_key);
    if (it != cache.point_payloads.end() && same_stamp(it->second.stamp, data_stamp)) {
      payload = it->second.payload;
      ++cache.hits;
      ++cache.point_payload_hits;
    }
  }
  if (payload.empty()) {
    auto& cache = table_cache();
    { std::lock_guard<std::mutex> lock(cache.mu); ++cache.misses; ++cache.point_payload_misses; }
    std::ifstream in(path_, std::ios::binary);
    if(!in) throw Error("could not read table");
    in.seekg(static_cast<std::streamoff>(offsets[row_id]), std::ios::beg);
    if(!read_payload(in, payload)) return std::nullopt;
    std::lock_guard<std::mutex> lock(cache.mu);
    cache.point_payloads[payload_key] = CachedPayload{data_stamp, payload};
  }
  auto plain = unprotect_payload(s, payload, row_id);
  return StoredRow{row_id, tx_id, Codec::decode(s, plain)};
}


std::optional<StoredRow> TableFile::read_latest_live_with_ids_committed(const TableSchema& s, const std::vector<uint64_t>& row_ids,const std::set<uint64_t>& committed_tx_ids) const {
  if(row_ids.empty() || !std::filesystem::exists(path_)) return std::nullopt;
  const auto offsets = row_offsets();
  if(offsets.empty()) return std::nullopt;

  std::unordered_map<uint64_t,uint64_t> row_tx;
  row_tx.reserve(row_ids.size() + 16);
  for(const auto& m: row_meta()) if(m.kind==ROW_KIND_INSERT || m.kind==ROW_KIND_UPDATE) row_tx[m.row_id]=m.tx_id;

  std::unordered_set<uint64_t> committed_dead;
  for(const auto& [dead_id, dead_tx] : tombstones()) if(tx_committed(dead_tx, committed_tx_ids)) committed_dead.insert(dead_id);

  const auto data_stamp = stamp_for(path_);
  std::ifstream in(path_, std::ios::binary);
  if(!in) throw Error("could not read table");

  for(auto it = row_ids.rbegin(); it != row_ids.rend(); ++it) {
    const uint64_t row_id = *it;
    if(row_id >= offsets.size()) continue;
    const auto tx_it = row_tx.find(row_id);
    const uint64_t tx_id = tx_it == row_tx.end() ? 0 : tx_it->second;
    if(!tx_committed(tx_id, committed_tx_ids) || committed_dead.contains(row_id)) continue;

    const auto payload_key = key_for(path_) + "#" + std::to_string(row_id);
    std::vector<uint8_t> payload;
    {
      auto& cache = table_cache();
      std::lock_guard<std::mutex> lock(cache.mu);
      auto cached = cache.point_payloads.find(payload_key);
      if(cached != cache.point_payloads.end() && same_stamp(cached->second.stamp, data_stamp)) {
        payload = cached->second.payload;
        ++cache.hits;
        ++cache.point_payload_hits;
      }
    }
    if(payload.empty()) {
      auto& cache = table_cache();
      { std::lock_guard<std::mutex> lock(cache.mu); ++cache.misses; ++cache.point_payload_misses; }
      in.clear();
      in.seekg(static_cast<std::streamoff>(offsets[row_id]), std::ios::beg);
      if(!read_payload(in, payload)) continue;
      std::lock_guard<std::mutex> lock(cache.mu);
      cache.point_payloads[payload_key] = CachedPayload{data_stamp, payload};
    }
    auto plain = unprotect_payload(s, payload, row_id);
    return StoredRow{row_id, tx_id, Codec::decode(s, plain)};
  }
  return std::nullopt;
}

uint64_t TableFile::count_rows() const {
  const auto k = key_for(count_path_);
  const auto stamp = stamp_for(count_path_);
  {
    auto& cache = table_cache();
    std::lock_guard<std::mutex> lock(cache.mu);
    auto it = cache.counts.find(k);
    if(it != cache.counts.end() && it->second.valid && same_stamp(it->second.stamp, stamp)) { ++cache.hits; return it->second.value; }
    ++cache.misses;
  }
  if(stamp.exists && stamp.size == sizeof(uint64_t)){
    std::ifstream in(count_path_, std::ios::binary); uint64_t count=0; in.read(reinterpret_cast<char*>(&count), sizeof(count));
    if(in) { auto& cache = table_cache(); std::lock_guard<std::mutex> lock(cache.mu); cache.counts[k] = CachedCount{stamp, count, true}; return count; }
  }
  if(!std::filesystem::exists(path_) || std::filesystem::file_size(path_) == 0){ write_row_count(0); return 0; }
  rebuild_offsets_and_count();
  std::ifstream in(count_path_, std::ios::binary); uint64_t count=0; in.read(reinterpret_cast<char*>(&count), sizeof(count));
  auto& cache = table_cache();
  std::lock_guard<std::mutex> lock(cache.mu);
  cache.counts[k] = CachedCount{stamp_for(count_path_), count, true};
  return count;
}

uint64_t TableFile::row_version_count() const { return count_rows(); }
uint64_t TableFile::tombstone_count() const { return tombstones().size(); }
bool TableFile::verify_transaction_metadata() const {
  if(!std::filesystem::exists(path_)) return true;
  const auto rows=count_rows();
  std::unordered_set<uint64_t> seen_rows;
  for(const auto& m: row_meta()){
    if(m.kind < ROW_KIND_INSERT || m.kind > ROW_KIND_DELETE) return false;
    if(m.row_id >= rows) return false;
    if(m.kind==ROW_KIND_INSERT || m.kind==ROW_KIND_UPDATE) seen_rows.insert(m.row_id);
  }
  for(uint64_t i=0;i<rows;++i) if(!seen_rows.contains(i)) return false;
  for(const auto& [id,tx]: tombstones()) { (void)tx; if(id>=rows) return false; }
  if(rows && (!std::filesystem::exists(offsets_path_) || std::filesystem::file_size(offsets_path_) < rows*sizeof(uint64_t))) return false;
  return true;
}

CompactionResult TableFile::compact_committed(const TableSchema& s,const std::set<uint64_t>& committed_tx_ids) const {
  CompactionResult result;
  result.old_row_versions = row_version_count();
  result.old_tombstones = tombstone_count();
  auto live = read_all_with_ids_committed(s, committed_tx_ids);
  result.live_rows = static_cast<uint64_t>(live.size());
  result.removed_versions = result.old_row_versions > result.live_rows ? result.old_row_versions - result.live_rows : 0;

  auto tmp_tbl = path_; tmp_tbl += ".compact";
  auto tmp_meta = meta_path_; tmp_meta += ".compact";
  auto tmp_del = tombstone_path_; tmp_del += ".compact";
  auto tmp_ofs = offsets_path_; tmp_ofs += ".compact";
  auto tmp_cnt = count_path_; tmp_cnt += ".compact";
  std::filesystem::remove(tmp_tbl); std::filesystem::remove(tmp_meta); std::filesystem::remove(tmp_del); std::filesystem::remove(tmp_ofs); std::filesystem::remove(tmp_cnt);

  {
    std::ofstream out(tmp_tbl, std::ios::binary | std::ios::trunc);
    if(!out) throw Error("could not create compacted table");
    out.write(MAGIC, MAGIC_LEN);
    std::ofstream meta(tmp_meta, std::ios::binary | std::ios::trunc);
    if(!meta) throw Error("could not create compacted transaction metadata");
    std::ofstream offsets(tmp_ofs, std::ios::binary | std::ios::trunc);
    if(!offsets) throw Error("could not create compacted offsets");
    uint64_t new_id = 0;
    for(const auto& stored : live) {
      auto payload = protect_payload(s, Codec::encode(s, stored.row), new_id);
      uint32_t n = static_cast<uint32_t>(payload.size());
      uint64_t checksum = fnv1a64(payload);
      const uint64_t pos = static_cast<uint64_t>(out.tellp());
      offsets.write(reinterpret_cast<const char*>(&pos), sizeof(pos));
      out.write(reinterpret_cast<const char*>(&n), sizeof(n));
      out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
      out.write(reinterpret_cast<const char*>(&checksum), sizeof(checksum));
      uint64_t tx_id = stored.tx_id;
      uint8_t kind = ROW_KIND_INSERT;
      meta.write(reinterpret_cast<const char*>(&new_id), sizeof(new_id));
      meta.write(reinterpret_cast<const char*>(&tx_id), sizeof(tx_id));
      meta.write(reinterpret_cast<const char*>(&kind), sizeof(kind));
      result.compacted_rows.push_back(StoredRow{new_id, tx_id, stored.row});
      ++new_id;
    }
    std::ofstream cnt(tmp_cnt, std::ios::binary | std::ios::trunc);
    if(!cnt) throw Error("could not create compacted row count");
    cnt.write(reinterpret_cast<const char*>(&new_id), sizeof(new_id));
  }

  std::filesystem::rename(tmp_tbl, path_);
  std::filesystem::rename(tmp_meta, meta_path_);
  std::filesystem::rename(tmp_ofs, offsets_path_);
  std::filesystem::rename(tmp_cnt, count_path_);
  std::filesystem::remove(tombstone_path_);
  std::filesystem::remove(tmp_del);
  invalidate_cache_file(path_);
  invalidate_cache_file(meta_path_);
  invalidate_cache_file(offsets_path_);
  invalidate_cache_file(count_path_);
  invalidate_cache_file(tombstone_path_);
  return result;
}

std::string TableFile::cache_status() {
  auto& cache = table_cache();
  std::lock_guard<std::mutex> lock(cache.mu);
  std::ostringstream out;
  const auto entries = cache.tombstones.size() + cache.metas.size() + cache.offsets.size() + cache.counts.size();
  out << "storage_cache=enabled\n";
  out << "entries=" << entries << "\n";
  out << "count_entries=" << cache.counts.size() << "\n";
  out << "offset_entries=" << cache.offsets.size() << "\n";
  out << "metadata_entries=" << cache.metas.size() << "\n";
  out << "tombstone_entries=" << cache.tombstones.size() << "\n";
  out << "point_payload_entries=" << cache.point_payloads.size() << "\n";
  out << "point_payload_hits=" << cache.point_payload_hits << "\n";
  out << "point_payload_misses=" << cache.point_payload_misses << "\n";
  out << "hits=" << cache.hits << "\n";
  out << "misses=" << cache.misses << "\n";
  out << "invalidations=" << cache.invalidations;
  return out.str();
}


void TableFile::reset_cache_stats() {
  auto& cache = table_cache();
  std::lock_guard<std::mutex> lock(cache.mu);
  cache.hits = 0;
  cache.misses = 0;
  cache.invalidations = 0;
  cache.point_payload_hits = 0;
  cache.point_payload_misses = 0;
}
}
