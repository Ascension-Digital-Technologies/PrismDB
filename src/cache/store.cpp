#include "cache/store.hpp"
#include "runtime/error.hpp"
#include "runtime/env.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace prism {
namespace {
std::string encode_value(const Value& v) { return value_to_string(v); }
Value decode_value(const std::string& type, const std::string& text) {
  if(type == "i") return static_cast<int64_t>(std::stoll(text));
  if(type == "d") return std::stod(text);
  if(type == "b") return text == "true";
  if(type == "n") return std::monostate{};
  return text;
}
std::string value_type_code(const Value& v) {
  if(std::holds_alternative<int64_t>(v)) return "i";
  if(std::holds_alternative<double>(v)) return "d";
  if(std::holds_alternative<bool>(v)) return "b";
  if(std::holds_alternative<std::monostate>(v)) return "n";
  return "s";
}
}
CacheStore::CacheStore(std::filesystem::path root):root_(std::move(root)){ }
void CacheStore::open(){
  std::filesystem::create_directories(root_/"cache");
  if (auto env = getenv_string("PRISMDB_CACHE_MAX_ENTRIES")) {
    try { max_entries_ = std::max<size_t>(16, static_cast<size_t>(std::stoull(*env))); } catch (...) {}
  }
  load_snapshot(); cleanup_expired(); evict_if_needed();
}
uint64_t CacheStore::now_seconds() const { return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }
bool CacheStore::expired(const Entry& e) const { return e.expires_at != 0 && e.expires_at <= now_seconds(); }
std::string CacheStore::key_for_value(const Value& v){ return value_type_code(v)+":"+value_to_string(v); }
void CacheStore::touch(const std::string& key){ lru_.push_back(key); if(lru_.size()>max_entries_*4) lru_.erase(lru_.begin(), lru_.begin()+static_cast<std::ptrdiff_t>(lru_.size()/2)); }
void CacheStore::evict_if_needed(){
  auto live_count=[&](){return strings_.size()+hashes_.size()+lists_.size()+sets_.size()+zsets_.size()+streams_.size();};
  while(live_count()>max_entries_ && !lru_.empty()){
    auto key=lru_.front(); lru_.erase(lru_.begin());
    strings_.erase(key); hashes_.erase(key); lists_.erase(key); sets_.erase(key); zsets_.erase(key); streams_.erase(key);
  }
}
void CacheStore::cleanup_expired(){ for(auto it=strings_.begin(); it!=strings_.end();) it=expired(it->second)?strings_.erase(it):std::next(it); }
void CacheStore::set(const std::string& key, const Value& value, std::optional<uint64_t> ttl_seconds){ strings_[key] = Entry{value, ttl_seconds ? now_seconds()+*ttl_seconds : 0}; touch(key); evict_if_needed(); snapshot(); }
std::optional<Value> CacheStore::get(const std::string& key){ auto it=strings_.find(key); if(it==strings_.end()) return std::nullopt; if(expired(it->second)){ strings_.erase(it); snapshot(); return std::nullopt; } touch(key); return it->second.value; }
bool CacheStore::del(const std::string& key){ size_t erased=0; erased+=strings_.erase(key); erased+=hashes_.erase(key); erased+=lists_.erase(key); erased+=sets_.erase(key); erased+=zsets_.erase(key); erased+=streams_.erase(key); if(erased) snapshot(); return erased!=0; }
bool CacheStore::exists(const std::string& key){ if(auto v=get(key); v) return true; return hashes_.contains(key)||lists_.contains(key)||sets_.contains(key)||zsets_.contains(key)||streams_.contains(key); }
int64_t CacheStore::ttl(const std::string& key){ auto it=strings_.find(key); if(it==strings_.end()) return -2; if(expired(it->second)){ strings_.erase(it); snapshot(); return -2; } if(it->second.expires_at==0) return -1; return static_cast<int64_t>(it->second.expires_at-now_seconds()); }
bool CacheStore::persist(const std::string& key){ auto it=strings_.find(key); if(it==strings_.end()||expired(it->second)) return false; it->second.expires_at=0; snapshot(); return true; }
int64_t CacheStore::incr(const std::string& key, int64_t delta){ int64_t current=0; if(auto v=get(key)){ if(auto p=std::get_if<int64_t>(&*v)) current=*p; else throw Error("cache incr requires numeric value"); } current += delta; set(key, current); return current; }
void CacheStore::hash_set(const std::string& key, const std::string& field, const Value& value){ hashes_[key][field]=Entry{value,0}; touch(key); evict_if_needed(); snapshot(); }
std::optional<Value> CacheStore::hash_get(const std::string& key, const std::string& field){ auto kit=hashes_.find(key); if(kit==hashes_.end()) return std::nullopt; auto fit=kit->second.find(field); if(fit==kit->second.end()) return std::nullopt; if(expired(fit->second)){ kit->second.erase(fit); snapshot(); return std::nullopt; } touch(key); return fit->second.value; }
void CacheStore::list_push(const std::string& key, const Value& value){ lists_[key].push_back(Entry{value,0}); touch(key); evict_if_needed(); snapshot(); }
std::optional<Value> CacheStore::list_pop(const std::string& key){ auto it=lists_.find(key); if(it==lists_.end()||it->second.empty()) return std::nullopt; auto v=it->second.back().value; it->second.pop_back(); if(it->second.empty()) lists_.erase(it); snapshot(); return v; }
bool CacheStore::set_add(const std::string& key, const Value& value){ auto [_,inserted]=sets_[key].insert(key_for_value(value)); touch(key); evict_if_needed(); snapshot(); return inserted; }
bool CacheStore::set_has(const std::string& key, const Value& value){ auto it=sets_.find(key); return it!=sets_.end() && it->second.contains(key_for_value(value)); }
void CacheStore::zadd(const std::string& key, double score, const Value& value){ auto& z=zsets_[key]; const auto vk=key_for_value(value); z.erase(std::remove_if(z.begin(), z.end(), [&](const auto& p){return key_for_value(p.second.value)==vk;}), z.end()); z.push_back({score, Entry{value,0}}); std::sort(z.begin(), z.end(), [](const auto& a,const auto& b){return a.first<b.first;}); touch(key); evict_if_needed(); snapshot(); }
std::vector<Value> CacheStore::zrange(const std::string& key, int64_t start, int64_t stop){ std::vector<Value> out; auto it=zsets_.find(key); if(it==zsets_.end()) return out; if(start<0) start=0; if(stop<start) return out; const auto n=static_cast<int64_t>(it->second.size()); stop=std::min(stop,n-1); for(int64_t i=start;i<=stop && i<n;++i) out.push_back(it->second[static_cast<size_t>(i)].second.value); return out; }
uint64_t CacheStore::stream_add(const std::string& key, const Value& value){ auto id=++stream_id_; streams_[key].push_back({id,Entry{value,0}}); touch(key); evict_if_needed(); snapshot(); return id; }
std::vector<std::pair<uint64_t, Value>> CacheStore::stream_read(const std::string& key, size_t limit){ std::vector<std::pair<uint64_t, Value>> out; auto it=streams_.find(key); if(it==streams_.end()) return out; out.reserve(std::min(limit,it->second.size())); for(const auto& e:it->second){ if(out.size()>=limit) break; out.push_back({e.first,e.second.value}); } return out; }
std::string CacheStore::status(){ cleanup_expired(); size_t fields=0; for(auto& [_, h]:hashes_) fields += h.size(); size_t list_items=0; for(auto& [_, l]:lists_) list_items += l.size(); size_t set_items=0; for(auto& [_, st]:sets_) set_items += st.size(); size_t z_items=0; for(auto& [_, z]:zsets_) z_items += z.size(); size_t stream_items=0; for(auto& [_, st]:streams_) stream_items += st.size(); std::ostringstream ss; ss << "cache strings=" << strings_.size() << " hashes=" << hashes_.size() << " hash_fields=" << fields << " lists=" << lists_.size() << " list_items=" << list_items << " sets=" << sets_.size() << " set_items=" << set_items << " zsets=" << zsets_.size() << " z_items=" << z_items << " streams=" << streams_.size() << " stream_items=" << stream_items << " max_entries=" << max_entries_; return ss.str(); }
void CacheStore::snapshot(){
  std::filesystem::create_directories(root_/"cache"); std::ofstream out(root_/"cache"/"cache.snapshot", std::ios::binary|std::ios::trunc);
  out << "META\tstream_id\t" << stream_id_ << "\n";
  for(const auto& [k,e]:strings_) out << "S\t" << k << "\t" << e.expires_at << "\t" << value_type_code(e.value) << "\t" << encode_value(e.value) << "\n";
  for(const auto& [k,h]:hashes_) for(const auto& [f,e]:h) out << "H\t" << k << "\t" << f << "\t" << e.expires_at << "\t" << value_type_code(e.value) << "\t" << encode_value(e.value) << "\n";
  for(const auto& [k,l]:lists_) for(const auto& e:l) out << "L\t" << k << "\t" << e.expires_at << "\t" << value_type_code(e.value) << "\t" << encode_value(e.value) << "\n";
  for(const auto& [k,st]:sets_) for(const auto& v:st) out << "SET\t" << k << "\t" << v << "\n";
  for(const auto& [k,z]:zsets_) for(const auto& e:z) out << "Z\t" << k << "\t" << e.first << "\t" << e.second.expires_at << "\t" << value_type_code(e.second.value) << "\t" << encode_value(e.second.value) << "\n";
  for(const auto& [k,st]:streams_) for(const auto& e:st) out << "STR\t" << k << "\t" << e.first << "\t" << e.second.expires_at << "\t" << value_type_code(e.second.value) << "\t" << encode_value(e.second.value) << "\n";
}
void CacheStore::load_snapshot(){
  std::ifstream in(root_/"cache"/"cache.snapshot", std::ios::binary); std::string line;
  while(std::getline(in,line)){
    std::stringstream ss(line); std::string tag; std::getline(ss,tag,'\t');
    if(tag=="META"){ std::string name,val; std::getline(ss,name,'\t'); std::getline(ss,val); if(name=="stream_id") stream_id_=std::stoull(val); }
    else if(tag=="S"){ std::string k,exp,type,val; std::getline(ss,k,'\t'); std::getline(ss,exp,'\t'); std::getline(ss,type,'\t'); std::getline(ss,val); Entry e{decode_value(type,val), static_cast<uint64_t>(std::stoull(exp))}; if(!expired(e)) strings_[k]=e; }
    else if(tag=="H"){ std::string k,f,exp,type,val; std::getline(ss,k,'\t'); std::getline(ss,f,'\t'); std::getline(ss,exp,'\t'); std::getline(ss,type,'\t'); std::getline(ss,val); Entry e{decode_value(type,val), static_cast<uint64_t>(std::stoull(exp))}; if(!expired(e)) hashes_[k][f]=e; }
    else if(tag=="L"){ std::string k,exp,type,val; std::getline(ss,k,'\t'); std::getline(ss,exp,'\t'); std::getline(ss,type,'\t'); std::getline(ss,val); Entry e{decode_value(type,val), static_cast<uint64_t>(std::stoull(exp))}; if(!expired(e)) lists_[k].push_back(e); }
    else if(tag=="SET"){ std::string k,val; std::getline(ss,k,'\t'); std::getline(ss,val); sets_[k].insert(val); }
    else if(tag=="Z"){ std::string k,score,exp,type,val; std::getline(ss,k,'\t'); std::getline(ss,score,'\t'); std::getline(ss,exp,'\t'); std::getline(ss,type,'\t'); std::getline(ss,val); Entry e{decode_value(type,val), static_cast<uint64_t>(std::stoull(exp))}; if(!expired(e)) zsets_[k].push_back({std::stod(score),e}); }
    else if(tag=="STR"){ std::string k,id,exp,type,val; std::getline(ss,k,'\t'); std::getline(ss,id,'\t'); std::getline(ss,exp,'\t'); std::getline(ss,type,'\t'); std::getline(ss,val); Entry e{decode_value(type,val), static_cast<uint64_t>(std::stoull(exp))}; if(!expired(e)) streams_[k].push_back({std::stoull(id),e}); }
  }
}
}
