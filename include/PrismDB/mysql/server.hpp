#pragma once

#include <atomic>
#include <cstdint>
#include <string>

namespace prismdb::mysql {

struct ServerConfig {
  std::string host{"127.0.0.1"};
  std::uint16_t port{3307};
  std::string data_path{"data"};
  std::string required_user{"root"};
  std::string required_password;
  bool require_password{false};
};

class MysqlServer {
public:
  explicit MysqlServer(ServerConfig config);
  int run();
  void stop();

private:
  ServerConfig config_;
  std::atomic<bool> running_{true};
};

} // namespace prismdb::mysql
