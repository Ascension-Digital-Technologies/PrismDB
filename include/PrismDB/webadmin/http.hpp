#pragma once
#include "core/database.hpp"
#include <cstdint>
#include <filesystem>
#include <string>

namespace prism {

struct WebAdminHttpOptions {
  std::filesystem::path web_root = "data/webadmin";
  uint32_t recv_buffer_bytes = 65536;
  uint32_t max_request_bytes = 1024 * 1024;
  std::string admin_token;
  bool require_auth = true;
};

class WebAdminHttpServer {
public:
  WebAdminHttpServer(Database& db, uint16_t port, WebAdminHttpOptions options = {});
  int run_loop();
  int run_once();

private:
  Database& db_;
  uint16_t port_;
  WebAdminHttpOptions options_;
};

}
