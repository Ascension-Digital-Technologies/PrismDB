#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Header-only client sketch for PrismDB v0.56.0.
// Production clients should send versioned BinaryProtocol frames and decode typed
// binary ResultCodec payloads instead of parsing CLI text tables.
namespace prismdb_client {
struct Result {
  std::vector<std::string> columns;
  std::vector<std::vector<std::string>> rows;
  std::string message;
};
struct FrameOptions {
  bool binary_results = true;
  std::size_t preferred_chunk_rows = 128;
};
class Client {
public:
  bool connect(const std::string& host, uint16_t port) { host_ = host; port_ = port; connected_ = true; return true; }
  bool authenticate(const std::string& user, const std::string& password) { user_ = user; (void)password; return connected_; }
  Result query(const std::string& aql) { return {{}, {}, connected_ ? "queued query: " + aql : "not connected"}; }
  Result prepare(const std::string& name, const std::string& select_aql) { return query("prepare " + name + " as " + select_aql); }
  Result execute(const std::string& name) { return query("execute " + name + ";"); }
  const FrameOptions& options() const { return options_; }
private:
  std::string host_;
  std::string user_;
  uint16_t port_ = 0;
  bool connected_ = false;
  FrameOptions options_{};
};
}
