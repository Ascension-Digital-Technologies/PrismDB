#include "runtime/cache_manager.hpp"
#include <fstream>
#include <mutex>
#include <sstream>

namespace prism {
namespace {
std::mutex g_mu;
CacheManagerConfig g_cfg;
std::filesystem::path config_path(const std::filesystem::path& root){ return root/"runtime"/"cache-manager.cfg"; }

void apply_profile(CacheManagerConfig& cfg){
  if(cfg.profile=="throughput"){
    cfg.memory_budget_mb=1024; cfg.index_payload_blocks=1024; cfg.table_metadata_entries=500000; cfg.cache_store_entries=500000;
  } else if(cfg.profile=="latency"){
    cfg.memory_budget_mb=512; cfg.index_payload_blocks=512; cfg.table_metadata_entries=250000; cfg.cache_store_entries=250000;
  } else {
    cfg.profile="balanced"; cfg.memory_budget_mb=256; cfg.index_payload_blocks=256; cfg.table_metadata_entries=100000; cfg.cache_store_entries=100000;
  }
}
std::uint64_t parse_u64(const std::string& v, std::uint64_t fallback){ try{return std::stoull(v);}catch(...){return fallback;} }
std::string trim(std::string s){ while(!s.empty()&&(s.back()=='\r'||s.back()=='\n'||s.back()==' '||s.back()=='\t')) s.pop_back(); while(!s.empty()&&(s.front()==' '||s.front()=='\t')) s.erase(s.begin()); return s; }
}

void CacheManager::load(const std::filesystem::path& root){
  std::lock_guard<std::mutex> lock(g_mu);
  CacheManagerConfig cfg; apply_profile(cfg);
  std::ifstream in(config_path(root));
  std::string line;
  while(std::getline(in,line)){
    auto pos=line.find(':'); if(pos==std::string::npos) continue;
    auto key=trim(line.substr(0,pos)); auto value=trim(line.substr(pos+1));
    if(key=="profile"){ cfg.profile=value; apply_profile(cfg); }
    else if(key=="memory_budget_mb") cfg.memory_budget_mb=parse_u64(value,cfg.memory_budget_mb);
    else if(key=="index_payload_blocks") cfg.index_payload_blocks=parse_u64(value,cfg.index_payload_blocks);
    else if(key=="table_metadata_entries") cfg.table_metadata_entries=parse_u64(value,cfg.table_metadata_entries);
    else if(key=="cache_store_entries") cfg.cache_store_entries=parse_u64(value,cfg.cache_store_entries);
  }
  g_cfg=cfg;
}

void CacheManager::save(const std::filesystem::path& root){
  std::lock_guard<std::mutex> lock(g_mu);
  std::filesystem::create_directories(config_path(root).parent_path());
  std::ofstream out(config_path(root), std::ios::trunc);
  out << "profile: " << g_cfg.profile << "\n";
  out << "memory_budget_mb: " << g_cfg.memory_budget_mb << "\n";
  out << "index_payload_blocks: " << g_cfg.index_payload_blocks << "\n";
  out << "table_metadata_entries: " << g_cfg.table_metadata_entries << "\n";
  out << "cache_store_entries: " << g_cfg.cache_store_entries << "\n";
}

std::string CacheManager::set_profile(const std::filesystem::path& root,const std::string& profile){
  if(profile!="throughput"&&profile!="latency"&&profile!="balanced") return "unknown cache profile: "+profile;
  { std::lock_guard<std::mutex> lock(g_mu); g_cfg.profile=profile; apply_profile(g_cfg); }
  save(root);
  return "cache profile set to "+profile;
}

std::string CacheManager::clear(const std::filesystem::path& root){
  std::filesystem::create_directories(root/"runtime");
  std::filesystem::remove(root/"runtime"/"cache-clear.marker");
  std::ofstream out(root/"runtime"/"cache-clear.marker", std::ios::trunc);
  out << "cache clear requested\n";
  return "cache clear marker written; process-local caches will rebuild on file change/restart";
}

std::string CacheManager::status(const std::filesystem::path& root,const std::string& cache_store_status,const std::string& table_cache_status,const std::string& index_cache_status,const std::string& key_cache_status,const std::string& tuner_status){
  (void)root;
  auto cfg=config();
  std::ostringstream out;
  out << "unified_cache_manager=v0.69.0\n";
  out << "profile=" << cfg.profile << "\n";
  out << "memory_budget_mb=" << cfg.memory_budget_mb << "\n";
  out << "index_payload_blocks_target=" << cfg.index_payload_blocks << "\n";
  out << "table_metadata_entries_target=" << cfg.table_metadata_entries << "\n";
  out << "cache_store_entries_target=" << cfg.cache_store_entries << "\n";
  out << "subsystems=cache-store,table-metadata,index-blocks,keyring,tuner\n";
  out << "--- cache-store ---\n" << cache_store_status << "\n";
  out << "--- table-metadata ---\n" << table_cache_status << "\n";
  out << "--- index-blocks ---\n" << index_cache_status << "\n";
  out << "--- keyring ---\n" << key_cache_status;
  out << "--- tuner ---\n" << tuner_status << "\n";
  return out.str();
}

CacheManagerConfig CacheManager::config(){ std::lock_guard<std::mutex> lock(g_mu); return g_cfg; }
}
