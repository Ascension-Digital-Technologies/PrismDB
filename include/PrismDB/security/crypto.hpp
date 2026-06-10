#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace prism {
struct CryptoRuntimeStats {
  uint64_t seal_calls = 0;
  uint64_t open_calls = 0;
  uint64_t sealed_bytes = 0;
  uint64_t opened_bytes = 0;
  uint64_t batch_records = 0;
  uint64_t table_blocks = 0;
  uint64_t wal_blocks = 0;
};

class CryptoBox {
public:
  static std::vector<uint8_t> seal(const std::vector<uint8_t>& plaintext,
                                   uint64_t key_material,
                                   const std::string& key_id,
                                   const std::string& aad);
  static std::vector<uint8_t> open(const std::vector<uint8_t>& sealed,
                                   uint64_t key_material,
                                   const std::string& key_id,
                                   const std::string& aad);
  static bool is_sealed(const std::vector<uint8_t>& data);
  static void note_batch(uint64_t records, bool wal_path);
  static CryptoRuntimeStats stats();
  static std::string status();
  static void reset_stats();
};
}
