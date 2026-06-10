#pragma once

#include <cstdlib>
#include <optional>
#include <string>

#if defined(_WIN32)
  #include <malloc.h>
#endif

namespace prism {

inline std::optional<std::string> getenv_string(const char* name) {
#if defined(_WIN32)
  size_t len = 0;
  if (_dupenv_s(nullptr, &len, name) != 0 || len == 0) return std::nullopt;
  char* buffer = nullptr;
  if (_dupenv_s(&buffer, &len, name) != 0 || !buffer) return std::nullopt;
  std::string value(buffer);
  std::free(buffer);
  return value;
#else
  if (const char* v = std::getenv(name)) return std::string(v);
  return std::nullopt;
#endif
}

inline bool getenv_bool(const char* name, bool fallback) {
  if (auto v = getenv_string(name)) {
    if (*v == "1" || *v == "true" || *v == "TRUE" || *v == "on" || *v == "ON") return true;
    if (*v == "0" || *v == "false" || *v == "FALSE" || *v == "off" || *v == "OFF") return false;
  }
  return fallback;
}

inline unsigned getenv_unsigned(const char* name, unsigned fallback) {
  if (auto v = getenv_string(name)) {
    try { return static_cast<unsigned>(std::stoul(*v)); } catch (...) { return fallback; }
  }
  return fallback;
}

}
