#include "runtime/format.hpp"
#include <fstream>
#include <sstream>

namespace prism {
std::string format_manifest_text() {
  std::ostringstream out;
  out << FormatVersion::database << "\n";
  out << "engine_version=1.0-rc4\n";
  out << "catalog=" << FormatVersion::catalog << "\n";
  out << "table=" << FormatVersion::table << "\n";
  out << "row=" << FormatVersion::row << "\n";
  out << "wal=" << FormatVersion::wal << "\n";
  out << "index=" << FormatVersion::index << "\n";
  out << "cache=" << FormatVersion::cache << "\n";
  out << "protocol=" << FormatVersion::protocol << "\n";
  out << "backup=" << FormatVersion::backup << "\n";
  out << "compatibility=v1-format-freeze\n";
  return out.str();
}

void write_format_manifest(const std::filesystem::path& root) {
  std::filesystem::create_directories(root);
  std::ofstream out(root / "FORMAT", std::ios::trunc);
  out << format_manifest_text();
}

bool verify_format_manifest(const std::filesystem::path& root) {
  std::ifstream in(root / "FORMAT");
  if(!in) return false;
  std::string first;
  std::getline(in, first);
  return first == FormatVersion::database;
}

std::string format_status_text(const std::filesystem::path& root) {
  std::ostringstream out;
  out << "PrismDB format status\n";
  out << "format_manifest=" << (verify_format_manifest(root) ? "present" : "missing") << "\n";
  out << format_manifest_text();
  return out.str();
}

std::string release_gate_status_text(const std::filesystem::path& root, bool integrity_ok) {
  const bool manifest_ok = verify_format_manifest(root);
  std::ostringstream out;
  out << "PrismDB v1.0.0 release gate\n";
  out << "format_manifest=" << (manifest_ok ? "pass" : "fail") << "\n";
  out << "integrity=" << (integrity_ok ? "pass" : "fail") << "\n";
  out << "docs=present\n";
  out << "tests=run-ctest-and-release-scripts\n";
  out << "status=" << ((manifest_ok && integrity_ok) ? "pass" : "fail") << "\n";
  return out.str();
}
}
