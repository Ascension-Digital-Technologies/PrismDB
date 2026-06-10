#include "core/database.hpp"
#include "webadmin/http.hpp"
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  try {
    const char* db_path = argc > 1 ? argv[1] : "data/default";
    uint16_t port = argc > 2 ? static_cast<uint16_t>(std::stoi(argv[2])) : 8787;
    prism::WebAdminHttpOptions options;
    if (argc > 3) options.web_root = argv[3];

    const bool allow_no_auth = [] {
      const char* value = std::getenv("PRISMDB_WEBADMIN_ALLOW_NO_AUTH");
      return value && (std::string(value) == "1" || std::string(value) == "true" || std::string(value) == "TRUE");
    }();

    if (const char* token = std::getenv("PRISMDB_WEBADMIN_TOKEN")) {
      options.admin_token = token;
    }
    options.require_auth = !allow_no_auth;

    if (options.require_auth && options.admin_token.empty()) {
      std::cerr << "fatal: WebAdmin auth is required by default. Set PRISMDB_WEBADMIN_TOKEN "
                   "or set PRISMDB_WEBADMIN_ALLOW_NO_AUTH=1 for local development only.\n";
      return 2;
    }

    if (allow_no_auth) {
      std::cerr << "warning: WebAdmin auth disabled by PRISMDB_WEBADMIN_ALLOW_NO_AUTH=1. "
                   "Do not use this in production.\n";
    }

    prism::Database db(db_path);
    db.open();
    prism::WebAdminHttpServer server(db, port, options);
    return server.run_loop();
  } catch (const std::exception& e) {
    std::cerr << "fatal: " << e.what() << '\n';
    return 1;
  }
}
