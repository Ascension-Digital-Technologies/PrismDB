#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <chrono>

namespace prism {
struct SessionInfo {
  uint64_t id = 0;
  std::string user = "anonymous";
  std::string role = "none";
  uint64_t requests = 0;
  uint64_t slow_queries = 0;
  bool cancelled = false;
  std::chrono::steady_clock::time_point created{};
  std::chrono::steady_clock::time_point last_seen{};
};

class SessionRuntime {
public:
  uint64_t open(std::string user = "anonymous", std::string role = "none");
  bool close(uint64_t id);
  bool cancel(uint64_t id);
  void record_request(uint64_t id, uint64_t elapsed_us = 0);
  std::vector<SessionInfo> sessions() const;
  std::string status() const;
  std::string kill(uint64_t id);
private:
  uint64_t next_id_ = 1;
  std::vector<SessionInfo> sessions_;
};
}
