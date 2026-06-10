#include "runtime/session.hpp"
#include <algorithm>
#include <sstream>

namespace prism {
uint64_t SessionRuntime::open(std::string user, std::string role) {
  const auto now = std::chrono::steady_clock::now();
  SessionInfo s;
  s.id = next_id_++;
  s.user = std::move(user);
  s.role = std::move(role);
  s.created = now;
  s.last_seen = now;
  sessions_.push_back(std::move(s));
  return sessions_.back().id;
}
bool SessionRuntime::close(uint64_t id) {
  const auto before = sessions_.size();
  sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(), [&](const SessionInfo& s){ return s.id == id; }), sessions_.end());
  return sessions_.size() != before;
}
bool SessionRuntime::cancel(uint64_t id) {
  for(auto& s : sessions_) if(s.id == id) { s.cancelled = true; return true; }
  return false;
}
void SessionRuntime::record_request(uint64_t id, uint64_t elapsed_us) {
  for(auto& s : sessions_) if(s.id == id) {
    ++s.requests;
    if(elapsed_us >= 100000) ++s.slow_queries;
    s.last_seen = std::chrono::steady_clock::now();
    return;
  }
}
std::vector<SessionInfo> SessionRuntime::sessions() const { return sessions_; }
std::string SessionRuntime::status() const {
  std::ostringstream out;
  out << "sessions=" << sessions_.size() << " next_id=" << next_id_ << "\n";
  for(const auto& s : sessions_) {
    out << "id=" << s.id << " user=" << s.user << " role=" << s.role
        << " requests=" << s.requests << " slow=" << s.slow_queries
        << " cancelled=" << (s.cancelled ? "true" : "false") << "\n";
  }
  return out.str();
}
std::string SessionRuntime::kill(uint64_t id) {
  return close(id) ? "session killed: " + std::to_string(id) : "session not found: " + std::to_string(id);
}
}
