#include "runtime/soak.hpp"
#include <filesystem>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  std::filesystem::path root = std::filesystem::temp_directory_path() / "prismdb-soak-run";
  prism::SoakConfig cfg;
  cfg.iterations = 25;
  cfg.rows_per_iteration = 4;
  cfg.mode = "short";
  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--root" && i + 1 < argc) root = argv[++i];
    else if (arg == "--iterations" && i + 1 < argc) cfg.iterations = std::stoull(argv[++i]);
    else if (arg == "--rows" && i + 1 < argc) cfg.rows_per_iteration = std::stoull(argv[++i]);
    else if (arg == "--mode" && i + 1 < argc) cfg.mode = argv[++i];
  }
  std::filesystem::remove_all(root);
  auto result = prism::SoakRunner::run(root, cfg);
  std::cout << "soak_runner=v0.73.0\n";
  std::cout << "mode=" << cfg.mode << "\n";
  std::cout << "iterations=" << result.iterations << "\n";
  std::cout << "rows_written=" << result.rows_written << "\n";
  std::cout << "selects=" << result.selects << "\n";
  std::cout << "recoveries=" << result.recoveries << "\n";
  std::cout << "protocol_checks=" << result.protocol_checks << "\n";
  std::cout << "failures=" << result.failures << "\n";
  std::cout << "seconds=" << result.seconds << "\n";
  std::cout << "report=" << result.report_path << "\n";
  std::cout << "verdict=" << result.verdict << "\n";
  return result.failures == 0 ? 0 : 1;
}
