#include "security/audit.hpp"
#include "runtime/error.hpp"
#include "runtime/hash.hpp"
#include <chrono>
#include <fstream>
#include <sstream>

namespace prism {
AuditLog::AuditLog(std::filesystem::path root) : path_(std::move(root) / "security" / "audit.log") {
  std::filesystem::create_directories(path_.parent_path());
}

static std::string now_ns() {
  auto now = std::chrono::system_clock::now().time_since_epoch();
  return std::to_string(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

void AuditLog::append(const std::string& action, const std::string& object, const std::string& detail) {
  std::string prev = "0000000000000000";
  if (std::filesystem::exists(path_)) {
    std::ifstream in(path_);
    std::string line;
    while (std::getline(in, line)) {
      auto pos = line.rfind('|');
      if (pos != std::string::npos) prev = line.substr(pos + 1);
    }
  }
  std::string body = now_ns() + "|" + prev + "|" + action + "|" + object + "|" + detail;
  std::string hash = hex64(fnv1a64(body));
  std::ofstream out(path_, std::ios::app);
  if (!out) throw Error("could not write audit log");
  out << body << '|' << hash << '\n';
}

std::string AuditLog::status() const {
  std::ostringstream out;
  out << "audit_status=v1.0-rc4\n";
  out << "path=" << path_.generic_string() << "\n";
  out << "present=" << (std::filesystem::exists(path_) ? "true" : "false") << "\n";
  uint64_t entries = 0;
  std::string last_hash = "0000000000000000";
  if (std::filesystem::exists(path_)) {
    std::ifstream in(path_);
    std::string line;
    while (std::getline(in, line)) {
      if (line.empty()) continue;
      ++entries;
      auto pos = line.rfind('|');
      if (pos != std::string::npos) last_hash = line.substr(pos + 1);
    }
  }
  out << "entries=" << entries << "\n";
  out << "hash_chain=" << (verify() ? "ok" : "failed") << "\n";
  out << "last_hash=" << last_hash << "\n";
  out << "append_only=true";
  return out.str();
}

bool AuditLog::verify() const {
  if (!std::filesystem::exists(path_)) return true;
  std::ifstream in(path_);
  std::string line;
  std::string prev = "0000000000000000";
  while (std::getline(in, line)) {
    std::vector<std::string> parts;
    std::string cur;
    std::istringstream ss(line);
    while (std::getline(ss, cur, '|')) parts.push_back(cur);
    if (parts.size() < 6) return false;
    if (parts[1] != prev) return false;
    auto hash = parts.back();
    auto body = line.substr(0, line.size() - hash.size() - 1);
    if (hex64(fnv1a64(body)) != hash) return false;
    prev = hash;
  }
  return true;
}
}
