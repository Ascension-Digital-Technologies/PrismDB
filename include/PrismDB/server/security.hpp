#pragma once
#include <string>
#include "runtime/env.hpp"

namespace prism {
struct ServerSecurityConfig {
  bool tls_required = true;
  bool allow_plaintext_dev = false;
  bool auth_required = true;

  static ServerSecurityConfig from_environment() {
    ServerSecurityConfig cfg;
    cfg.allow_plaintext_dev = getenv_bool("PRISMDB_ALLOW_PLAINTEXT", false);
    cfg.auth_required = getenv_bool("PRISMDB_AUTH_REQUIRED", true);
    return cfg;
  }

  bool accepts_plaintext() const { return !tls_required || allow_plaintext_dev; }
  std::string status() const {
    return std::string("tls_required=") + (tls_required ? "true" : "false") +
      " plaintext_dev=" + (allow_plaintext_dev ? "true" : "false") +
      " auth_required=" + (auth_required ? "true" : "false");
  }
};
}
