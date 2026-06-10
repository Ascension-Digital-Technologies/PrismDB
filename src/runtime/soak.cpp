#include "runtime/soak.hpp"
#include "core/database.hpp"
#include "cli/shell.hpp"
#include "server/protocol.hpp"
#include "runtime/error.hpp"
#include <chrono>
#include <fstream>
#include <sstream>

namespace prism {
namespace {
using Clock = std::chrono::steady_clock;

std::filesystem::path soak_dir(const std::filesystem::path& root) { return root / "soak"; }
std::string ts_id() {
  return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::system_clock::now().time_since_epoch()).count());
}

bool protocol_round_trip(uint64_t request_id) {
  auto bytes = BinaryProtocol::encode({FrameType::Query, ProtocolLimits::flag_final, request_id, "select soak_rows;"});
  std::vector<uint8_t> buf = bytes;
  ProtocolFrame frame;
  return BinaryProtocol::try_decode(buf, frame) && frame.request_id == request_id && frame.payload == "select soak_rows;";
}
}

SoakResult SoakRunner::run(const std::filesystem::path& root, const SoakConfig& config) {
  std::filesystem::create_directories(root);
  std::filesystem::create_directories(soak_dir(root));
  const auto start = Clock::now();
  SoakResult result;
  result.iterations = config.iterations;

  try {
    Database db(root);
    db.open();
    Shell sh(db);
    try { sh.eval("auth create user admin password \"soak-pass\" role admin;"); } catch (const Error&) {}
    bool logged_in = false;
    try { sh.eval("auth login admin password \"soak-pass\";"); logged_in = true; } catch (const Error&) {}
    if (!logged_in) { try { sh.eval("auth login admin password \"change-me-strong\";"); logged_in = true; } catch (const Error&) {} }
    if (!logged_in) { try { sh.eval("auth login admin password \"change-me\";"); logged_in = true; } catch (const Error&) {} }
    try { sh.eval("table soak_rows { id int primary; iter int index; value decimal; };"); } catch (const Error&) {}

    for (uint64_t i = 0; i < config.iterations; ++i) {
      for (uint64_t r = 0; r < config.rows_per_iteration; ++r) {
        const uint64_t id = i * config.rows_per_iteration + r + 1;
        std::ostringstream q;
        q << "insert soak_rows { id: " << id << "; iter: " << i << "; value: " << (id * 1.0) << "; };";
        sh.eval(q.str());
        ++result.rows_written;
      }
      if (i % 5 == 0) {
        sh.eval("select soak_rows where id >= 1;");
        ++result.selects;
      }
      if (config.mode == "recovery" && i % 10 == 0) {
        sh.eval("checkpoint;");
        sh.eval("recovery status;");
        ++result.recoveries;
      }
      if ((config.mode == "server" || config.mode == "short") && i % 7 == 0) {
        if (!protocol_round_trip(i + 1)) ++result.failures;
        else ++result.protocol_checks;
      }
    }
    sh.eval("security verify;");
    sh.eval("release report;");
  } catch (...) {
    ++result.failures;
  }

  result.seconds = std::chrono::duration<double>(Clock::now() - start).count();
  result.verdict = result.failures == 0 ? "pass" : "fail";
  const auto report = soak_dir(root) / ("soak-" + ts_id() + ".txt");
  result.report_path = report.string();
  std::ofstream out(report, std::ios::trunc);
  out << "soak_report=v0.73.0\n";
  out << "mode=" << config.mode << "\n";
  out << "iterations=" << result.iterations << "\n";
  out << "rows_per_iteration=" << config.rows_per_iteration << "\n";
  out << "rows_written=" << result.rows_written << "\n";
  out << "selects=" << result.selects << "\n";
  out << "recoveries=" << result.recoveries << "\n";
  out << "protocol_checks=" << result.protocol_checks << "\n";
  out << "failures=" << result.failures << "\n";
  out << "seconds=" << result.seconds << "\n";
  out << "verdict=" << result.verdict << "\n";
  return result;
}

std::string SoakRunner::run_text(const std::filesystem::path& root, const SoakConfig& config) {
  const auto r = run(root, config);
  std::ostringstream out;
  out << "soak_runner=v0.73.0\n";
  out << "mode=" << config.mode << "\n";
  out << "iterations=" << r.iterations << "\n";
  out << "rows_written=" << r.rows_written << "\n";
  out << "selects=" << r.selects << "\n";
  out << "recoveries=" << r.recoveries << "\n";
  out << "protocol_checks=" << r.protocol_checks << "\n";
  out << "failures=" << r.failures << "\n";
  out << "seconds=" << r.seconds << "\n";
  out << "report=" << r.report_path << "\n";
  out << "verdict=" << r.verdict;
  return out.str();
}

std::string SoakRunner::latest_status(const std::filesystem::path& root) {
  std::ostringstream out;
  out << "soak_runner=v0.73.0\n";
  out << "report_dir=" << soak_dir(root).string() << "\n";
  uint64_t reports = 0;
  std::filesystem::path latest;
  if (std::filesystem::exists(soak_dir(root))) {
    for (const auto& entry : std::filesystem::directory_iterator(soak_dir(root))) {
      if (entry.path().extension() == ".txt") { ++reports; latest = entry.path(); }
    }
  }
  out << "reports=" << reports << "\n";
  if (!latest.empty()) out << "latest=" << latest.string() << "\n";
  out << "modes=short,long,server,storage,recovery\n";
  out << "verdict=" << (reports > 0 ? "history-present" : "available");
  return out.str();
}
}
