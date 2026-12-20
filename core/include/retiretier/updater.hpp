#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "retiretier/privacy.hpp"

namespace retiretier {

// ---------------------------------------------------------------------------
// Semantic version parsing & comparison (https://semver.org)
// ---------------------------------------------------------------------------

struct SemVer {
  int major = 0;
  int minor = 0;
  int patch = 0;
  std::vector<std::string> prerelease;  // e.g. {"rc", "1"}; empty = release
  bool valid = false;

  static SemVer parse(std::string_view text);
  std::string to_string() const;

  // Returns <0, 0, or >0. Build metadata (+...) is ignored.
  // Release > prerelease (1.0.0-rc.1 < 1.0.0).
  static int compare(const SemVer& a, const SemVer& b);

  bool operator<(const SemVer& other) const { return compare(*this, other) < 0; }
  bool operator==(const SemVer& other) const { return compare(*this, other) == 0; }
  bool operator!=(const SemVer& other) const { return !(*this == other); }
};

// True if candidate and current are valid SemVers and candidate > current.
bool is_newer_version(std::string_view candidate, std::string_view current);

// ---------------------------------------------------------------------------
// Embedded minisign public key (compiled into core/src/update_signing_key.cpp)
// ---------------------------------------------------------------------------

// Returns the base64 minisign public key line (e.g. "RW..."), or empty string
// if this build has not yet configured a release signing key.
std::string_view update_signing_public_key();

// Override the public key in tests. Pass empty string to restore the built-in key.
void set_update_signing_public_key_for_tests(std::string base64_pubkey);

// Test hook: behave as if no release signing key were configured (fail closed),
// regardless of the built-in key. Cleared by set_update_signing_public_key_for_tests().
void set_update_signing_public_key_unconfigured_for_tests();

// ---------------------------------------------------------------------------
// Minisign signature verification (Ed25519 + optional BLAKE2b-512 prehash)
// ---------------------------------------------------------------------------

struct MinisignResult {
  bool ok = false;
  std::string error;
  std::string untrusted_comment;
  std::string trusted_comment;
  std::string key_id_hex;
};

// Verifies a 4-line minisign signature (.minisig) over message against
// pubkey_text (either a single "RW..." base64 line or a 2-line .pub file).
// Supports both modern prehashed ("ED") and legacy ("Ed") signatures and
// validates both the file signature and the trusted-comment global signature.
// Fails closed on any malformed input, key ID mismatch, or empty public key.
MinisignResult verify_minisign_signature(std::string_view message,
                                         std::string_view signature_text,
                                         std::string_view pubkey_text);

// ---------------------------------------------------------------------------
// SHA-256 and SHA256SUMS verification
// ---------------------------------------------------------------------------

// Lowercase 64-char hex SHA-256 digest of in-memory bytes.
std::string sha256_hex(std::string_view bytes);

// Lowercase 64-char hex SHA-256 digest of a file on disk, or nullopt if unreadable.
std::optional<std::string> sha256_file_hex(const std::filesystem::path& path);

// Looks up filename in a sha256sum-formatted SHA256SUMS file.
// Returns lowercase 64-char hex digest, or nullopt if not found or malformed.
std::optional<std::string> lookup_sha256sum(std::string_view sha256sums_text,
                                            std::string_view filename);

enum class ChecksumStatus {
  Ok,
  Mismatch,
  NotListed,
  Unreadable,
};

struct ChecksumResult {
  ChecksumStatus status = ChecksumStatus::Unreadable;
  std::string expected;
  std::string actual;
  std::string message;
  bool ok() const { return status == ChecksumStatus::Ok; }
};

ChecksumResult verify_file_sha256(const std::filesystem::path& file_path,
                                  std::string_view sha256sums_text,
                                  std::string_view expected_filename);

// Downgrade / mix-and-match protection for a signed release.
// The minisign signature only proves that *some* RetireTier SHA256SUMS is
// authentic; it does not by itself prove which version it belongs to. This
// binds the signed data to the release the update check offered:
//   1. offered_version is a valid version strictly newer than current_version;
//   2. the signed minisign trusted comment is exactly
//      "RetireTier v<offered_version> SHA256SUMS" (as written by release.yml);
//   3. package_filename is a release package for offered_version
//      (retiretier-<offered_version>-Linux-<arch>.deb or
//       retiretier-<offered_version>-Darwin-<arch>.dmg);
//   4. SHA256SUMS lists package_filename.
struct ReleaseBindingResult {
  bool ok = false;
  std::string message;
};

ReleaseBindingResult verify_release_binding(std::string_view trusted_comment,
                                            std::string_view sha256sums_text,
                                            std::string_view package_filename,
                                            std::string_view offered_version,
                                            std::string_view current_version);

// The trusted comment the release workflow signs for a version.
std::string expected_release_trusted_comment(std::string_view offered_version);

// ---------------------------------------------------------------------------
// GitHub Release metadata parsing & URL allowlist
// ---------------------------------------------------------------------------

inline constexpr const char* kDefaultReleaseApiUrl =
    "https://api.github.com/repos/sbj-ee/RetireTier/releases/latest";

struct ReleaseAsset {
  std::string name;
  std::string download_url;
  std::int64_t size = 0;
};

struct ReleaseInfo {
  std::string tag_name;
  SemVer version;
  std::string title;
  std::string notes;
  std::string html_url;
  std::string published_at;
  bool draft = false;
  bool prerelease = false;
  std::vector<ReleaseAsset> assets;

  std::optional<ReleaseAsset> deb_asset(std::string_view arch = "amd64") const;
  std::optional<ReleaseAsset> dmg_asset() const;
  std::optional<ReleaseAsset> checksum_asset() const;   // SHA256SUMS
  std::optional<ReleaseAsset> signature_asset() const;  // SHA256SUMS.minisig
};

struct ReleaseParseResult {
  std::optional<ReleaseInfo> release;
  std::string error;
  bool ok() const { return release.has_value(); }
};

ReleaseParseResult parse_github_release_json(std::string_view json_text);

// Strict HTTPS + GitHub release host allowlist for update metadata & asset downloads.
bool is_allowed_update_url(std::string_view url);

// Strict allowlist for opening a release page in a browser.
bool is_trusted_release_page_url(std::string_view url);

// Verifies that the privacy policy allows an app update check, throwing
// NetworkDisabledError if offline-by-default blocks it.
void require_update_check_allowed(const PrivacyPolicy& policy);

}  // namespace retiretier
