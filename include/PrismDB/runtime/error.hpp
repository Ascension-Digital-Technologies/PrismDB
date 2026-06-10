#pragma once
#include <stdexcept>
#include <string>
namespace prism { class Error : public std::runtime_error { public: explicit Error(const std::string& m): std::runtime_error(m) {} }; }
