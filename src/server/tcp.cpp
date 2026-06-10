#include "server/tcp.hpp"
#include "cli/shell.hpp"
#include "server/protocol.hpp"
#include "server/result_codec.hpp"
#include <algorithm>
#include <iostream>
#include <sstream>
#include <vector>
#ifdef _WIN32
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
#endif

namespace prism {
namespace {
#ifdef _WIN32
using Socket = SOCKET;
void close_socket(Socket s){ closesocket(s); }
#else
using Socket = int;
void close_socket(Socket s){ close(s); }
#endif

std::string normalize_request_payload(FrameType type, const std::string& payload) {
  switch (type) {
    case FrameType::Auth:
      return payload;
    case FrameType::Prepare:
      return payload.rfind("prepare", 0) == 0 ? payload : "prepare " + payload;
    case FrameType::Execute:
      return payload.rfind("execute", 0) == 0 ? payload : "execute " + payload + ";";
    case FrameType::Query:
    default:
      return payload;
  }
}

void send_frame(Socket client, const ProtocolFrame& frame) {
  auto bytes = BinaryProtocol::encode(frame);
  const char* data = reinterpret_cast<const char*>(bytes.data());
  std::size_t remaining = bytes.size();
  while (remaining > 0) {
#ifdef _WIN32
    int sent = send(client, data, static_cast<int>(remaining), 0);
#else
    ssize_t sent = send(client, data, remaining, 0);
#endif
    if (sent <= 0) return;
    data += sent;
    remaining -= static_cast<std::size_t>(sent);
  }
}

void send_query_response(Socket client, uint64_t request_id, const QueryResult& result, uint32_t request_flags) {
  if ((request_flags & ProtocolLimits::flag_json) != 0) {
    send_frame(client, {FrameType::Result, ProtocolLimits::flag_final | ProtocolLimits::flag_json, request_id, ResultCodec::encode_json(result)});
    return;
  }

  constexpr std::size_t chunk_rows = 128;
  if (result.rows.size() <= chunk_rows) {
    send_frame(client, {FrameType::Result, ProtocolLimits::flag_final | ProtocolLimits::flag_binary, request_id, ResultCodec::encode_full(result)});
    return;
  }

  send_frame(client, {FrameType::Result, ProtocolLimits::flag_more | ProtocolLimits::flag_binary, request_id, ResultCodec::encode_schema(result)});
  for (std::size_t i = 0; i < result.rows.size(); i += chunk_rows) {
    const std::size_t end = std::min(result.rows.size(), i + chunk_rows);
    send_frame(client, {FrameType::ResultChunk, ProtocolLimits::flag_more | ProtocolLimits::flag_binary, request_id, ResultCodec::encode_rows(result, i, end)});
  }
  send_frame(client, {FrameType::ResultEnd, ProtocolLimits::flag_final | ProtocolLimits::flag_binary, request_id, ResultCodec::encode_end("ok")});
}

int serve_client(Socket client, Database& db, const TcpServerOptions& options) {
  Shell shell(db);
  std::vector<uint8_t> buffer;
  buffer.reserve(8192);
  std::vector<char> temp(std::max<uint32_t>(options.recv_buffer_bytes, 512));
  uint32_t requests = 0;
  for(;;) {
#ifdef _WIN32
    int n = recv(client, temp.data(), static_cast<int>(temp.size()), 0);
#else
    ssize_t n = recv(client, temp.data(), temp.size(), 0);
#endif
    if(n <= 0) break;
    buffer.insert(buffer.end(), temp.data(), temp.data()+n);
    ProtocolFrame frame;
    while(BinaryProtocol::try_decode(buffer, frame)) {
      const auto validation = BinaryProtocol::validate_frame(frame);
      if (!validation.ok) {
        send_frame(client, {FrameType::Error, ProtocolLimits::flag_final, frame.request_id, validation.error});
        continue;
      }
      if (++requests > options.max_requests_per_connection) {
        send_frame(client, {FrameType::Error, ProtocolLimits::flag_final, frame.request_id, "server request limit reached for this connection"});
        return 0;
      }
      if (frame.type == FrameType::Error) {
        send_frame(client, {FrameType::Error, ProtocolLimits::flag_final, frame.request_id, frame.payload});
        continue;
      }
      if (frame.type == FrameType::Hello) {
        send_frame(client, {FrameType::Ready, ProtocolLimits::flag_final, frame.request_id, BinaryProtocol::capabilities()});
        continue;
      }
      if (frame.type == FrameType::Ping) {
        send_frame(client, {FrameType::Pong, ProtocolLimits::flag_final, frame.request_id, "pong protocol=v2"});
        continue;
      }
      if (frame.type == FrameType::Cancel) {
        send_frame(client, {FrameType::Result, ProtocolLimits::flag_final | ProtocolLimits::flag_json, frame.request_id,
                           "{\"version\":\"v0.99\",\"cancelled\":false,\"message\":\"no active async request in single-connection worker\"}"});
        continue;
      }
      if (frame.type != FrameType::Query && frame.type != FrameType::Auth && frame.type != FrameType::Prepare && frame.type != FrameType::Execute) {
        send_frame(client, {FrameType::Error, ProtocolLimits::flag_final, frame.request_id, "unsupported request frame: " + BinaryProtocol::type_name(frame.type)});
        continue;
      }
      try {
        auto query = normalize_request_payload(frame.type, frame.payload);
        send_query_response(client, frame.request_id, shell.eval(query), frame.flags);
      } catch(const std::exception& e) {
        send_frame(client, {FrameType::Error, ProtocolLimits::flag_final, frame.request_id, e.what()});
      }
    }
  }
  return 0;
}

Socket open_listener(uint16_t port, int backlog) {
  Socket server_fd = ::socket(AF_INET, SOCK_STREAM, 0);
#ifdef _WIN32
  if(server_fd == INVALID_SOCKET) return INVALID_SOCKET;
#else
  if(server_fd < 0) return server_fd;
#endif
  int opt = 1;
  setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(port);
  if(::bind(server_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) { close_socket(server_fd); return static_cast<Socket>(-1); }
  if(::listen(server_fd, backlog) < 0) { close_socket(server_fd); return static_cast<Socket>(-1); }
  return server_fd;
}

bool invalid_socket(Socket s) {
#ifdef _WIN32
  return s == INVALID_SOCKET;
#else
  return s < 0;
#endif
}
}

TcpServer::TcpServer(Database& db, uint16_t port, ServerSecurityConfig security, TcpServerOptions options)
  : db_(db), port_(port), security_(security), options_(options) {}

int TcpServer::run_once() {
  if (!security_.accepts_plaintext()) {
    std::cerr << "PrismDB secure server policy refused plaintext TCP. "
              << "TLS is required by default; set PRISMDB_ALLOW_PLAINTEXT=1 for local development only. "
              << security_.status() << "\n";
    return 2;
  }
#ifdef _WIN32
  WSADATA wsa{};
  if(WSAStartup(MAKEWORD(2,2), &wsa) != 0) { std::cerr << "WSAStartup failed\n"; return 1; }
#endif
  Socket server_fd = open_listener(port_, 16);
  if(invalid_socket(server_fd)) { std::cerr << "listen failed\n"; return 1; }
  std::cout << "PrismDB server listening on 127.0.0.1:" << port_ << " (" << security_.status() << ") protocol=v2 mode=once\n";
  Socket client = ::accept(server_fd, nullptr, nullptr);
  if(invalid_socket(client)) {
    close_socket(server_fd);
#ifdef _WIN32
    WSACleanup();
#endif
    return 1;
  }
  serve_client(client, db_, options_);
  close_socket(client);
  close_socket(server_fd);
#ifdef _WIN32
  WSACleanup();
#endif
  return 0;
}

int TcpServer::run_loop() {
  options_.loop = true;
  if (!security_.accepts_plaintext()) {
    std::cerr << "PrismDB secure server policy refused plaintext TCP. "
              << "TLS is required by default; set PRISMDB_ALLOW_PLAINTEXT=1 for local development only. "
              << security_.status() << "\n";
    return 2;
  }
#ifdef _WIN32
  WSADATA wsa{};
  if(WSAStartup(MAKEWORD(2,2), &wsa) != 0) { std::cerr << "WSAStartup failed\n"; return 1; }
#endif
  Socket server_fd = open_listener(port_, 64);
  if(invalid_socket(server_fd)) { std::cerr << "listen failed\n"; return 1; }
  std::cout << "PrismDB server listening on 127.0.0.1:" << port_ << " (" << security_.status() << ") protocol=v2 mode=loop\n";
  for(;;) {
    Socket client = ::accept(server_fd, nullptr, nullptr);
    if(invalid_socket(client)) break;
    serve_client(client, db_, options_);
    close_socket(client);
  }
  close_socket(server_fd);
#ifdef _WIN32
  WSACleanup();
#endif
  return 0;
}
}
