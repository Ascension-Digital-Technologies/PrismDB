#include "mysql/server.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {
std::uint16_t parse_port(const char* value, std::uint16_t fallback) {
  if (!value || !*value) return fallback;
  const int parsed = std::atoi(value);
  if (parsed <= 0 || parsed > 65535) return fallback;
  return static_cast<std::uint16_t>(parsed);
}
} // namespace

int main(int argc, char** argv) {
  prismdb::mysql::ServerConfig config;
  if (const char* env_port = std::getenv("PRISMDB_MYSQL_PORT")) config.port = parse_port(env_port, config.port);
  if (const char* env_host = std::getenv("PRISMDB_MYSQL_HOST")) config.host = env_host;
  if (const char* env_user = std::getenv("PRISMDB_MYSQL_USER")) config.required_user = env_user;
  if (const char* env_password = std::getenv("PRISMDB_MYSQL_PASSWORD")) {
    config.required_password = env_password;
    config.require_password = *env_password != '\0';
  }
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--host" && i + 1 < argc) config.host = argv[++i];
    else if (arg == "--port" && i + 1 < argc) config.port = parse_port(argv[++i], config.port);
    else if (arg == "--data" && i + 1 < argc) config.data_path = argv[++i];
    else if (arg == "--user" && i + 1 < argc) config.required_user = argv[++i];
    else if (arg == "--password" && i + 1 < argc) { config.required_password = argv[++i]; config.require_password = true; }
    else if (arg == "--help") {
      std::cout << "Usage: prismdb-mysql [--host 127.0.0.1] [--port 3307] [--data data] [--user root] [--password secret]\n";
      return 0;
    }
  }
  prismdb::mysql::MysqlServer server(config);
  return server.run();
}
