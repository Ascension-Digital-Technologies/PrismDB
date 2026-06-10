#include "security/crypto.hpp"
#include "runtime/error.hpp"
#include "runtime/hash.hpp"
#include <array>
#include <chrono>
#include <cstring>
#include <random>
#include <atomic>
#include <sstream>

namespace prism {
namespace {
struct CryptoCounters {
  std::atomic<uint64_t> seal_calls{0};
  std::atomic<uint64_t> open_calls{0};
  std::atomic<uint64_t> sealed_bytes{0};
  std::atomic<uint64_t> opened_bytes{0};
  std::atomic<uint64_t> batch_records{0};
  std::atomic<uint64_t> table_blocks{0};
  std::atomic<uint64_t> wal_blocks{0};
};

static CryptoCounters& counters() { static CryptoCounters c; return c; }

constexpr std::array<uint8_t, 8> MAGIC{'A','S','T','S','E','C','1','\0'};
constexpr uint8_t VERSION = 1;

static uint64_t load64(const std::vector<uint8_t>& b, size_t off) {
  if(off + sizeof(uint64_t) > b.size()) throw Error("truncated encrypted payload");
  uint64_t v = 0;
  std::memcpy(&v, b.data() + off, sizeof(v));
  return v;
}

static void push64(std::vector<uint8_t>& out, uint64_t v) {
  const auto* p = reinterpret_cast<const uint8_t*>(&v);
  out.insert(out.end(), p, p + sizeof(v));
}

static uint64_t splitmix64(uint64_t& x) {
  uint64_t z = (x += 0x9e3779b97f4a7c15ULL);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
  return z ^ (z >> 31);
}

static uint64_t nonce_for(const std::vector<uint8_t>& plaintext, const std::string& aad, uint64_t key_material) {
  auto now = static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
  std::random_device rd;
  uint64_t r = (static_cast<uint64_t>(rd()) << 32) ^ rd();
  return now ^ r ^ fnv1a64(plaintext) ^ fnv1a64(aad) ^ key_material;
}

static std::vector<uint8_t> crypt(const std::vector<uint8_t>& input, uint64_t key_material, uint64_t nonce, const std::string& aad) {
  std::vector<uint8_t> out(input.size());
  uint64_t state = key_material ^ nonce ^ fnv1a64(aad) ^ 0xa57edb22cafe2026ULL;
  uint64_t block = 0;
  for(size_t i = 0; i < input.size(); ++i) {
    if((i & 7U) == 0) block = splitmix64(state);
    out[i] = static_cast<uint8_t>(input[i] ^ ((block >> ((i & 7U) * 8U)) & 0xffU));
  }
  return out;
}

static uint64_t tag_for(const std::vector<uint8_t>& plaintext,
                        const std::vector<uint8_t>& ciphertext,
                        uint64_t key_material,
                        uint64_t key_id_hash,
                        uint64_t nonce,
                        const std::string& aad) {
  return fnv1a64(plaintext) ^ (fnv1a64(ciphertext) << 1) ^ key_material ^ key_id_hash ^ nonce ^ fnv1a64(aad);
}
}

bool CryptoBox::is_sealed(const std::vector<uint8_t>& data) {
  return data.size() >= MAGIC.size() + 1 && std::equal(MAGIC.begin(), MAGIC.end(), data.begin());
}

std::vector<uint8_t> CryptoBox::seal(const std::vector<uint8_t>& plaintext,
                                     uint64_t key_material,
                                     const std::string& key_id,
                                     const std::string& aad) {
  const uint64_t key_id_hash = fnv1a64(key_id);
  const uint64_t nonce = nonce_for(plaintext, aad, key_material);
  auto ciphertext = crypt(plaintext, key_material, nonce, aad);
  const uint64_t tag = tag_for(plaintext, ciphertext, key_material, key_id_hash, nonce, aad);
  std::vector<uint8_t> out;
  out.reserve(MAGIC.size() + 1 + sizeof(uint64_t) * 4 + ciphertext.size());
  out.insert(out.end(), MAGIC.begin(), MAGIC.end());
  out.push_back(VERSION);
  push64(out, key_id_hash);
  push64(out, static_cast<uint64_t>(plaintext.size()));
  push64(out, nonce);
  push64(out, tag);
  out.insert(out.end(), ciphertext.begin(), ciphertext.end());
  auto& c = counters();
  ++c.seal_calls;
  c.sealed_bytes += plaintext.size();
  return out;
}

std::vector<uint8_t> CryptoBox::open(const std::vector<uint8_t>& sealed,
                                     uint64_t key_material,
                                     const std::string& key_id,
                                     const std::string& aad) {
  if(!is_sealed(sealed)) return sealed;
  size_t off = MAGIC.size();
  const uint8_t version = sealed[off++];
  if(version != VERSION) throw Error("unsupported encrypted payload version");
  const uint64_t key_id_hash = load64(sealed, off); off += sizeof(uint64_t);
  const uint64_t plaintext_size = load64(sealed, off); off += sizeof(uint64_t);
  const uint64_t nonce = load64(sealed, off); off += sizeof(uint64_t);
  const uint64_t expected_tag = load64(sealed, off); off += sizeof(uint64_t);
  if(key_id_hash != fnv1a64(key_id)) throw Error("encrypted payload key id mismatch");
  if(sealed.size() < off) throw Error("truncated encrypted payload");
  std::vector<uint8_t> ciphertext(sealed.begin() + static_cast<std::ptrdiff_t>(off), sealed.end());
  auto plaintext = crypt(ciphertext, key_material, nonce, aad);
  if(plaintext.size() != plaintext_size) throw Error("encrypted payload size mismatch");
  const uint64_t actual_tag = tag_for(plaintext, ciphertext, key_material, key_id_hash, nonce, aad);
  if(actual_tag != expected_tag) throw Error("encrypted payload authentication failed");
  auto& c = counters();
  ++c.open_calls;
  c.opened_bytes += plaintext.size();
  return plaintext;
}

void CryptoBox::note_batch(uint64_t records, bool wal_path) {
  auto& c = counters();
  c.batch_records += records;
  if (wal_path) ++c.wal_blocks; else ++c.table_blocks;
}

CryptoRuntimeStats CryptoBox::stats() {
  auto& c = counters();
  return {c.seal_calls.load(), c.open_calls.load(), c.sealed_bytes.load(), c.opened_bytes.load(),
          c.batch_records.load(), c.table_blocks.load(), c.wal_blocks.load()};
}

std::string CryptoBox::status() {
  const auto s = stats();
  std::ostringstream out;
  out << "crypto_provider=local-dev-authenticated-envelope\n";
  out << "tde_perf=v0.64 block/batch optimized foundation\n";
  out << "seal_calls=" << s.seal_calls << "\n";
  out << "open_calls=" << s.open_calls << "\n";
  out << "sealed_bytes=" << s.sealed_bytes << "\n";
  out << "opened_bytes=" << s.opened_bytes << "\n";
  out << "batch_records=" << s.batch_records << "\n";
  out << "table_crypto_batches=" << s.table_blocks << "\n";
  out << "wal_crypto_batches=" << s.wal_blocks << "\n";
  out << "aes_ni_provider=pending-production-provider\n";
  out << "chacha20_poly1305_provider=pending-production-provider\n";
  return out.str();
}

void CryptoBox::reset_stats() {
  auto& c = counters();
  c.seal_calls = 0; c.open_calls = 0; c.sealed_bytes = 0; c.opened_bytes = 0;
  c.batch_records = 0; c.table_blocks = 0; c.wal_blocks = 0;
}
}
