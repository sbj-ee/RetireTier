#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "retiretier/crypto.hpp"

namespace retiretier {

inline constexpr std::string_view kKeychainServiceName = "RetireTier";

enum class KeychainStatus {
  Ok,
  NotFound,
  Unavailable,
  Denied,
  Error,
};

struct KeychainResult {
  KeychainStatus status = KeychainStatus::Error;
  std::string message;

  bool ok() const noexcept { return status == KeychainStatus::Ok; }
};

struct KeychainLookup {
  KeychainStatus status = KeychainStatus::Error;
  std::optional<SecureBuffer> secret;
  std::string message;

  bool ok() const noexcept { return status == KeychainStatus::Ok && secret.has_value(); }
};

// Abstract cross-platform OS keychain store for optional, opt-in passphrase storage.
// Passphrases are always passed and returned in SecureBuffer (wiped with sodium_memzero).
// Implementations must never log secrets or pass them via command-line arguments.
class KeychainStore {
 public:
  virtual ~KeychainStore() = default;

  // Returns true if the underlying OS keychain backend is available on this system.
  virtual bool is_available() const noexcept = 0;

  // Human-readable name of the backend (e.g., "macOS Keychain", "Linux Secret Service", "Unavailable").
  virtual std::string backend_name() const = 0;

  virtual KeychainResult store(std::string_view service, std::string_view account, const SecureBuffer& secret) = 0;
  virtual KeychainLookup retrieve(std::string_view service, std::string_view account) = 0;
  virtual KeychainResult remove(std::string_view service, std::string_view account) = 0;
};

// In-memory mock implementation for unit and headless GUI tests.
// Stores secrets in SecureBuffer and wipes them on removal, clear(), or destruction.
class MemoryKeychainStore final : public KeychainStore {
 public:
  explicit MemoryKeychainStore(bool available = true, std::string name = "Memory Keychain (test)");
  ~MemoryKeychainStore() override;

  bool is_available() const noexcept override { return available_; }
  std::string backend_name() const override { return name_; }

  void set_available(bool available) noexcept { available_ = available; }
  void set_forced_error(std::optional<KeychainStatus> status, std::string message = {});
  std::size_t entry_count() const noexcept { return entries_.size(); }
  void clear() noexcept;

  KeychainResult store(std::string_view service, std::string_view account, const SecureBuffer& secret) override;
  KeychainLookup retrieve(std::string_view service, std::string_view account) override;
  KeychainResult remove(std::string_view service, std::string_view account) override;

 private:
  bool available_ = true;
  std::string name_;
  std::optional<KeychainStatus> forced_error_;
  std::string forced_message_;
  std::map<std::pair<std::string, std::string>, SecureBuffer> entries_;
};

// Fallback implementation when no OS keychain is supported or available.
class UnavailableKeychainStore final : public KeychainStore {
 public:
  explicit UnavailableKeychainStore(std::string reason = "OS keychain is not available on this system");

  bool is_available() const noexcept override { return false; }
  std::string backend_name() const override { return "Unavailable"; }

  KeychainResult store(std::string_view service, std::string_view account, const SecureBuffer& secret) override;
  KeychainLookup retrieve(std::string_view service, std::string_view account) override;
  KeychainResult remove(std::string_view service, std::string_view account) override;

 private:
  std::string reason_;
};

// Creates the platform-appropriate OS keychain store:
//   - macOS: Security.framework (kSecClassGenericPassword)
//   - Linux: Secret Service via secret-tool (stdin/stdout pipes only, never argv)
//   - Other platforms: UnavailableKeychainStore
std::unique_ptr<KeychainStore> create_os_keychain_store();

// Derives a deterministic, privacy-preserving keychain account key for a plan file
// by canonicalizing the path and hashing it with BLAKE2b-256 ("plan:<64-hex>").
// Different plan files never collide, and the file path is not exposed in keychain metadata.
std::string keychain_account_for_plan(const std::filesystem::path& plan_path);

// Convenience helpers scoped to kKeychainServiceName and keychain_account_for_plan(plan_path).
KeychainResult store_plan_passphrase(KeychainStore& store, const std::filesystem::path& plan_path,
                                     const SecureBuffer& passphrase);
KeychainLookup retrieve_plan_passphrase(KeychainStore& store, const std::filesystem::path& plan_path);
KeychainResult remove_plan_passphrase(KeychainStore& store, const std::filesystem::path& plan_path);

}  // namespace retiretier
