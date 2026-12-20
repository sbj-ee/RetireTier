#include "retiretier/updater.hpp"

#include <mutex>
#include <string>

namespace retiretier {

namespace {

// Embedded minisign public key used to verify SHA256SUMS.minisig on releases.
// Not secret. The dedicated RetireTier release signing key (minisign key ID
// 9D3F092CC5FE1E96). When empty, the in-app updater fails closed and refuses
// to verify or install updates. See docs/releasing.md for rotation steps.
constexpr std::string_view kUpdateSigningPublicKey = "RWSWHv7FLAk/ncw/pUmD3WZxk4VCcwMQaXI0z9PGs2neR9WnlxaHeg88";

std::mutex& test_key_mutex() {
  static std::mutex m;
  return m;
}

std::string& test_key_storage() {
  static std::string key;
  return key;
}

// When true, tests force the "no signing key configured" state even though a
// built-in key is compiled in, so the fail-closed path stays testable.
bool& test_key_forced_unconfigured() {
  static bool forced = false;
  return forced;
}

}  // namespace

std::string_view update_signing_public_key() {
  std::lock_guard<std::mutex> lock(test_key_mutex());
  if (test_key_forced_unconfigured()) {
    return std::string_view{};
  }
  if (!test_key_storage().empty()) {
    return test_key_storage();
  }
  return kUpdateSigningPublicKey;
}

void set_update_signing_public_key_for_tests(std::string base64_pubkey) {
  std::lock_guard<std::mutex> lock(test_key_mutex());
  test_key_forced_unconfigured() = false;
  test_key_storage() = std::move(base64_pubkey);
}

void set_update_signing_public_key_unconfigured_for_tests() {
  std::lock_guard<std::mutex> lock(test_key_mutex());
  test_key_storage().clear();
  test_key_forced_unconfigured() = true;
}

}  // namespace retiretier
