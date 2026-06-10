#pragma once
#include <string>

namespace prism {
struct SecurityPolicy {
  bool require_tls = true;
  bool require_tde = true;
  bool audit_every_write = true;
  bool reject_multi_statement_from_network = true;
  std::string profile = "secure-by-default-v1";
};
}
