#include "core/database.hpp"
#include "query/executor.hpp"
#include "query/lexer.hpp"
#include "query/parser.hpp"
#include "server/protocol.hpp"
#include "runtime/error.hpp"
#include <filesystem>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace prism;

namespace {
std::string temp_root() {
  auto p = std::filesystem::temp_directory_path() / "prismdb-fuzz-v049";
  std::filesystem::remove_all(p);
  std::filesystem::create_directories(p);
  return p.string();
}

void execute_script(Database& db, const std::string& source) {
  Lexer lx(source);
  auto tokens = lx.lex();
  Parser parser(std::move(tokens));
  auto statements = parser.parse_all();
  Executor ex(db);
  for (auto& st : statements) ex.execute(*st);
}

void fuzz_parser() {
  std::mt19937_64 rng(0xA57E0B49ULL);
  const std::string alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_{}();:=<>!\"'. ,[]+-*/\n\t";
  for (size_t i = 0; i < 1200; ++i) {
    const size_t len = static_cast<size_t>(rng() % 384);
    std::string s;
    s.reserve(len);
    for (size_t j = 0; j < len; ++j) s.push_back(alphabet[static_cast<size_t>(rng() % alphabet.size())]);
    try {
      Lexer lx(s);
      auto tokens = lx.lex();
      Parser parser(std::move(tokens));
      (void)parser.parse_all();
    } catch (const std::exception&) {
      // Expected for malformed input. The invariant is: no crash, abort, or hang.
    }
  }
}

void fuzz_protocol() {
  std::mt19937_64 rng(0xDABACAFEULL);
  for (size_t i = 0; i < 1500; ++i) {
    std::vector<uint8_t> buffer(static_cast<size_t>(rng() % 192));
    for (auto& b : buffer) b = static_cast<uint8_t>(rng() & 0xffu);
    ProtocolFrame frame;
    try {
      (void)BinaryProtocol::try_decode(buffer, frame);
    } catch (const std::exception&) {
      std::cerr << "protocol decoder threw on malformed frame\n";
      std::exit(2);
    }
  }

  for (uint64_t id = 1; id <= 64; ++id) {
    ProtocolFrame in;
    in.type = (id % 2) ? FrameType::Query : FrameType::Ping;
    in.request_id = id;
    in.flags = ProtocolLimits::flag_final;
    in.payload = "select fuzz where id == " + std::to_string(id) + ";";
    auto encoded = BinaryProtocol::encode(in);
    std::vector<uint8_t> buf(encoded.begin(), encoded.end());
    ProtocolFrame out;
    if (!BinaryProtocol::try_decode(buf, out)) {
      std::cerr << "valid protocol frame did not decode\n";
      std::exit(3);
    }
    if (out.request_id != in.request_id || out.payload != in.payload || out.type != in.type) {
      std::cerr << "protocol frame roundtrip mismatch\n";
      std::exit(4);
    }
  }
}

void fuzz_engine_safe_errors() {
  Database db(temp_root());
  db.open();
  execute_script(db, "table users { id int primary; name string index; balance decimal; }; insert users { id: 1; name: \"Mario\"; balance: 10.5; };");

  const std::vector<std::string> corpus = {
    "select missing;",
    "select users where unknown == 1;",
    "insert users { id: \"bad\"; name: 7; balance: \"bad\"; };",
    "update users where id == 1 { unknown: 2; };",
    "delete users where unknown == 1;",
    "explain analyze select users where balance > 1;",
    "cache set \"k\" \"v\" ttl 1; cache get \"k\";",
    "begin; insert users { id: 2; name: \"Tx\"; balance: 1.0; }; rollback;"
  };
  for (const auto& q : corpus) {
    try { execute_script(db, q); }
    catch (const std::exception&) { /* safe semantic failure */ }
  }
  if (!db.verify_integrity()) {
    std::cerr << "integrity failed after safe-error fuzz corpus\n";
    std::exit(5);
  }
}
}

int main() {
  fuzz_parser();
  fuzz_protocol();
  fuzz_engine_safe_errors();
  std::cout << "prismdb fuzz foundation passed\n";
  return 0;
}
