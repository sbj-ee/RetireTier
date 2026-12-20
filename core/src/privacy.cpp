#include "retiretier/privacy.hpp"

namespace retiretier {

std::string_view network_feature_name(NetworkFeature feature) noexcept {
  switch (feature) {
    case NetworkFeature::AppUpdateCheck:
      return "app update checks";
    case NetworkFeature::RulesUpdateCheck:
      return "tax-rule update checks";
  }
  return "network access";
}

bool NetworkPolicy::allows(NetworkFeature feature) const noexcept {
  switch (feature) {
    case NetworkFeature::AppUpdateCheck:
      return allow_update_checks;
    case NetworkFeature::RulesUpdateCheck:
      return allow_rules_update_checks;
  }
  return false;
}

void require_network_allowed(const NetworkPolicy& policy, NetworkFeature feature) {
  if (policy.allows(feature)) return;
  switch (feature) {
    case NetworkFeature::AppUpdateCheck:
      throw NetworkDisabledError(
          feature,
          "Network access blocked: app update checks are disabled (offline by default). "
          "Enable 'Allow app update checks' in Privacy Preferences to permit this check.");
    case NetworkFeature::RulesUpdateCheck:
      throw NetworkDisabledError(
          feature,
          "Network access blocked: tax-rule update checks are disabled (offline by default). "
          "Enable 'Allow tax-rule update checks' in Privacy Preferences to permit this check.");
  }
  throw NetworkDisabledError(feature, "Network access blocked: RetireTier is offline by default.");
}

void require_plaintext_export_allowed(const PrivacyPolicy& policy, std::string_view operation) {
  if (!policy.encrypted_only_exports) return;
  std::string msg = "Blocked by encrypted-only exports/backups mode: ";
  msg.append(operation);
  msg += " is not permitted while encrypted-only mode is enabled. "
         "Use an encrypted save, encrypted backup, or encrypted report export, "
         "or disable encrypted-only mode in Privacy Preferences.";
  throw EncryptedOnlyExportError(msg);
}

}  // namespace retiretier
