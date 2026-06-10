#pragma once
#include "core/database.hpp"
#include <cstdint>
#include <string>
#include "server/security.hpp"

namespace prism {
struct TcpServerOptions {
  bool loop = false;
  uint32_t max_requests_per_connection = 1024;
  uint32_t recv_buffer_bytes = 4096;
};

class TcpServer {
public:
  TcpServer(Database& db, uint16_t port, ServerSecurityConfig security = ServerSecurityConfig::from_environment(), TcpServerOptions options = {});
  int run_once();
  int run_loop();
private:
  Database& db_;
  uint16_t port_;
  ServerSecurityConfig security_;
  TcpServerOptions options_;
};
}
