#include "security/auth.hpp"
#include "runtime/error.hpp"
#include "runtime/hash.hpp"
#include <chrono>
#include <fstream>
#include <sstream>

namespace prism {
AuthManager::AuthManager(std::filesystem::path root) {
  auto security = std::move(root) / "security";
  path_ = security / "users.auth";
  roles_path_ = security / "roles.auth";
  std::filesystem::create_directories(security);
  seed_builtin_roles();
}

std::string AuthManager::make_salt(const std::string& name) {
  auto now = std::chrono::steady_clock::now().time_since_epoch().count();
  return hex64(fnv1a64(name + ":" + std::to_string(now)));
}

std::string AuthManager::verifier_for(const std::string& name, const std::string& password, const std::string& salt) {
  // v0.20 secure-auth foundation: deterministic salted verifier for tests/dev.
  // Production pass should replace this with Argon2id/scrypt plus pepper/KMS support.
  auto h1 = hex64(fnv1a64(salt + ":" + name + ":" + password));
  auto h2 = hex64(fnv1a64(h1 + ":prismdb-v020-auth"));
  return h2;
}

std::vector<AuthUser> AuthManager::users() const {
  std::vector<AuthUser> out;
  if (!std::filesystem::exists(path_)) return out;
  std::ifstream in(path_);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    std::istringstream ss(line);
    AuthUser u;
    std::getline(ss, u.name, '|');
    std::getline(ss, u.salt, '|');
    std::getline(ss, u.verifier, '|');
    std::getline(ss, u.role, '|');
    if (!u.name.empty() && !u.salt.empty() && !u.verifier.empty()) out.push_back(std::move(u));
  }
  return out;
}

bool AuthManager::has_user(const std::string& name) const {
  for (const auto& u : users()) if (u.name == name) return true;
  return false;
}

std::optional<std::string> AuthManager::user_role(const std::string& name) const {
  for (const auto& u : users()) if (u.name == name) return u.role.empty() ? std::string("user") : u.role;
  return std::nullopt;
}

void AuthManager::write_users(const std::vector<AuthUser>& users) const {
  std::ofstream out(path_, std::ios::trunc);
  if (!out) throw Error("could not write auth file");
  for (const auto& u : users) out << u.name << '|' << u.salt << '|' << u.verifier << '|' << (u.role.empty() ? "user" : u.role) << '\n';
}

void AuthManager::seed_builtin_roles() const {
  if (std::filesystem::exists(roles_path_)) return;
  std::ofstream out(roles_path_, std::ios::trunc);
  if (!out) throw Error("could not write role file");
  out << "admin|full database administration\n";
  out << "user|standard authenticated user\n";
  out << "readonly|read-only query user\n";
}

std::vector<AuthRole> AuthManager::roles() const {
  std::vector<AuthRole> out;
  if (!std::filesystem::exists(roles_path_)) return out;
  std::ifstream in(roles_path_);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    std::istringstream ss(line);
    AuthRole r;
    std::getline(ss, r.name, '|');
    std::getline(ss, r.description, '|');
    if (!r.name.empty()) out.push_back(std::move(r));
  }
  return out;
}

bool AuthManager::has_role(const std::string& role) const {
  if (role.empty()) return false;
  for (const auto& r : roles()) if (r.name == role) return true;
  return false;
}

void AuthManager::create_role(const std::string& name, const std::string& description) {
  if (name.empty()) throw Error("role name cannot be empty");
  if (name.find('|') != std::string::npos || description.find('|') != std::string::npos) throw Error("invalid role field");
  if (has_role(name)) throw Error("role already exists: " + name);
  std::ofstream out(roles_path_, std::ios::app);
  if (!out) throw Error("could not write role file");
  out << name << '|' << (description.empty() ? "custom" : description) << '\n';
}

void AuthManager::grant_role(const std::string& user, const std::string& role) {
  if (!has_role(role)) throw Error("unknown role: " + role);
  auto all = users();
  bool found = false;
  for (auto& u : all) {
    if (u.name == user) { u.role = role; found = true; break; }
  }
  if (!found) throw Error("unknown user: " + user);
  write_users(all);
}

void AuthManager::create_user(const std::string& name, const std::string& password, const std::string& role) {
  if (name.empty()) throw Error("user name cannot be empty");
  if (password.size() < 8) throw Error("password must be at least 8 characters");
  if (name.find('|') != std::string::npos || role.find('|') != std::string::npos) throw Error("invalid auth field");
  if (!has_role(role)) create_role(role, "auto-created by auth create user");
  if (has_user(name)) throw Error("user already exists: " + name);
  const auto salt = make_salt(name);
  const auto verifier = verifier_for(name, password, salt);
  std::ofstream out(path_, std::ios::app);
  if (!out) throw Error("could not write auth file");
  out << name << '|' << salt << '|' << verifier << '|' << role << '\n';
}

bool AuthManager::authenticate(const std::string& name, const std::string& password) const {
  for (const auto& u : users()) {
    if (u.name == name) return verifier_for(name, password, u.salt) == u.verifier;
  }
  return false;
}

std::string AuthManager::users_status() const {
  std::ostringstream out;
  out << "auth_users=v1.0-rc4\n";
  out << "users=" << users().size() << "\n";
  for (const auto& u : users()) out << "user=" << u.name << " role=" << (u.role.empty() ? "user" : u.role) << " verifier=redacted\n";
  out << "password_verifiers=redacted";
  return out.str();
}

std::string AuthManager::roles_status() const {
  std::ostringstream out;
  out << "auth_roles=v1.0-rc4\n";
  out << "roles=" << roles().size() << "\n";
  for (const auto& r : roles()) out << "role=" << r.name << " description=\"" << r.description << "\"\n";
  out << "role_catalog=" << (std::filesystem::exists(roles_path_) ? "present" : "missing");
  return out.str();
}

std::string AuthManager::status() const {
  return "auth=v1.0-rc4 users=" + std::to_string(users().size()) + " roles=" + std::to_string(roles().size()) + " auth_file=" + (std::filesystem::exists(path_) ? "present" : "missing") + " role_file=" + (std::filesystem::exists(roles_path_) ? "present" : "missing");
}
}
