#include "retiretier/updater.hpp"

#include <mutex>
#include <string>

namespace retiretier {

namespace {

// Embedded minisign public key used to verify SHA256SUMS.minisig on releases.
// Not secret. Leave empty until a release signing key is configured; when
// empty, the in-app updater fails closed and refuses to verify or install
// updates. See docs/releasing.md for key generation and rotation steps.
constexpr std::string_view kUpdateSigningPublicKey = "";

std::mutex& test_key_mutex() {
  static std::mutex m;
  return m;
}

std::string& test_key_storage() {
  static std::string key;
  return key;
}

}  // namespace

std::string_view update_signing_public_key() {
  std::lock_guard<std::mutex> lock(test_key_mutex());
  if (!test_key_storage().empty()) {
    return test_key_storage();
  }
  return kUpdateSigningPublicKey;
}

void set_update_signing_public_key_for_tests(std::string base64_pubkey) {
  std::lock_guard<std::mutex> lock(test_key_mutex());
  test_key_storage() = std::move(base64_pubkey);
}

}  // namespace retiretier
