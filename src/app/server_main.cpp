#include "core/database.hpp"
#include "server/tcp.hpp"
#include <cstdint>
#include <iostream>
#include <string>

int main(int argc,char** argv){
  try{
    const char* path = argc > 1 ? argv[1] : "data/default";
    uint16_t port = argc > 2 ? static_cast<uint16_t>(std::stoi(argv[2])) : 7777;
    prism::TcpServerOptions options;
    for (int i = 3; i < argc; ++i) {
      const std::string arg = argv[i];
      if (arg == "--serve" || arg == "--loop") options.loop = true;
      else if (arg.rfind("--max-requests=", 0) == 0) options.max_requests_per_connection = static_cast<uint32_t>(std::stoul(arg.substr(15)));
      else if (arg.rfind("--recv-buffer=", 0) == 0) options.recv_buffer_bytes = static_cast<uint32_t>(std::stoul(arg.substr(14)));
    }
    prism::Database db(path);
    db.open();
    prism::TcpServer server(db, port, prism::ServerSecurityConfig::from_environment(), options);
    return options.loop ? server.run_loop() : server.run_once();
  }catch(const std::exception& e){ std::cerr << "fatal: " << e.what() << '\n'; return 1; }
}
