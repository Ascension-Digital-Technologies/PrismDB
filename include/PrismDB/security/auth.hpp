#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace prism {
struct AuthUser {
  std::string name;
  std::string salt;
  std::string verifier;
  std::string role = "user";
};

struct AuthRole {
  std::string name;
  std::string description;
};

class AuthManager {
public:
  explicit AuthManager(std::filesystem::path root);
  void create_user(const std::string& name, const std::string& password, const std::string& role = "user");
  void create_role(const std::string& name, const std::string& description = "custom");
  void grant_role(const std::string& user, const std::string& role);
  bool has_role(const std::string& role) const;
  std::vector<AuthRole> roles() const;
  std::string roles_status() const;
  std::string users_status() const;
  bool authenticate(const std::string& name, const std::string& password) const;
  bool has_user(const std::string& name) const;
  std::optional<std::string> user_role(const std::string& name) const;
  std::vector<AuthUser> users() const;
  std::string status() const;
private:
  std::filesystem::path path_;
  std::filesystem::path roles_path_;
  void write_users(const std::vector<AuthUser>& users) const;
  void seed_builtin_roles() const;
  static std::string make_salt(const std::string& name);
  static std::string verifier_for(const std::string& name, const std::string& password, const std::string& salt);
};
}
