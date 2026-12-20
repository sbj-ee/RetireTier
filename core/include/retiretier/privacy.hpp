#pragma once

#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace retiretier {

// The only two optional network fetches RetireTier ever permits.
// Both are OFF by default (offline by default).
enum class NetworkFeature {
  AppUpdateCheck,
  RulesUpdateCheck,
};

// Returns a human-readable identifier for a network feature.
std::string_view network_feature_name(NetworkFeature feature) noexcept;

// Governs RetireTier's optional network switches. Both switches default to false
// so the application makes zero network calls unless the user explicitly opts in.
struct NetworkPolicy {
  bool allow_update_checks = false;
  bool allow_rules_update_checks = false;

  bool allows(NetworkFeature feature) const noexcept;
  bool is_fully_offline() const noexcept { return !allow_update_checks && !allow_rules_update_checks; }

  bool operator==(const NetworkPolicy&) const = default;
};

// Application-level privacy settings: network switches plus encrypted-only
// exports/backups mode.
struct PrivacyPolicy {
  NetworkPolicy network{};
  bool encrypted_only_exports = false;

  bool operator==(const PrivacyPolicy&) const = default;
};

// Thrown when a network operation is attempted while its switch is off.
class NetworkDisabledError : public std::runtime_error {
 public:
  NetworkDisabledError(NetworkFeature feature, const std::string& message)
      : std::runtime_error(message), feature_(feature) {}

  NetworkFeature feature() const noexcept { return feature_; }

 private:
  NetworkFeature feature_;
};

// Thrown when a plaintext save or unencrypted export is attempted while
// encrypted-only exports/backups mode is enabled.
class EncryptedOnlyExportError : public std::runtime_error {
 public:
  explicit EncryptedOnlyExportError(const std::string& message) : std::runtime_error(message) {}
};

// Fail-closed guard: throws NetworkDisabledError if policy does not permit feature.
void require_network_allowed(const NetworkPolicy& policy, NetworkFeature feature);

// Executes fn only if policy explicitly allows feature; otherwise throws
// NetworkDisabledError without invoking fn.
template <typename Fn>
auto guarded_network_call(const NetworkPolicy& policy, NetworkFeature feature, Fn&& fn)
    -> decltype(std::forward<Fn>(fn)()) {
  require_network_allowed(policy, feature);
  return std::forward<Fn>(fn)();
}

// Fail-closed guard: throws EncryptedOnlyExportError if policy.encrypted_only_exports
// is true. operation describes the blocked action (e.g. "plain JSON Save As",
// "unencrypted HTML report export").
void require_plaintext_export_allowed(const PrivacyPolicy& policy, std::string_view operation);

}  // namespace retiretier
