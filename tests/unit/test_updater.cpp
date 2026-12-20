#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

#include "../minisign_test_helper.hpp"
#include "retiretier/updater.hpp"

namespace {

using namespace retiretier;

TEST_CASE("SemVer parsing and comparison", "[updater]") {
  const SemVer a = SemVer::parse("v0.12.0");
  const SemVer b = SemVer::parse("0.13.0");
  const SemVer c = SemVer::parse("1.0.0-rc.1");
  const SemVer d = SemVer::parse("1.0.0-rc.2");
  const SemVer e = SemVer::parse("1.0.0+build.42");

  REQUIRE(a.valid);
  REQUIRE(a.to_string() == "0.12.0");
  REQUIRE(b.valid);
  REQUIRE(c.valid);
  REQUIRE(c.to_string() == "1.0.0-rc.1");
  REQUIRE(e.valid);
  REQUIRE(e.to_string() == "1.0.0");

  CHECK(a < b);
  CHECK(b < c);
  CHECK(c < d);
  CHECK(d < e);
  CHECK(is_newer_version("v0.13.0", "0.12.0"));
  CHECK(!is_newer_version("0.13.0", "0.13.0"));
  CHECK(!is_newer_version("0.12.0", "0.13.0"));
  CHECK(is_newer_version("1.0.0", "1.0.0-rc.2"));
  CHECK(!is_newer_version("not-a-version", "0.13.0"));

  CHECK(!SemVer::parse("").valid);
  CHECK(!SemVer::parse("01.2.3").valid);
  CHECK(!SemVer::parse("1.2.3-").valid);
  CHECK(!SemVer::parse("1.2.3+").valid);
}

TEST_CASE("Minisign verification handles prehashed, legacy, and tampering", "[updater]") {
  const auto kp = test::make_minisign_test_keypair(0xDBC46B23C3AF0EF3ULL);
  const std::string payload = "deadbeef  retiretier-0.14.0-Linux-amd64.deb\n";
  const std::string tcomment = "RetireTier v0.14.0 SHA256SUMS";

  SECTION("Valid prehashed ED signature with 1-line and 2-line pubkey") {
    const std::string sig = test::sign_minisign_test(kp, payload, tcomment, true);
    const auto r1 = verify_minisign_signature(payload, sig, kp.pubkey_b64);
    REQUIRE(r1.ok);
    CHECK(r1.trusted_comment == tcomment);
    CHECK(r1.key_id_hex == "DBC46B23C3AF0EF3");

    const auto r2 = verify_minisign_signature(payload, sig, kp.pubkey_file);
    REQUIRE(r2.ok);
  }

  SECTION("Valid legacy Ed signature") {
    const std::string sig = test::sign_minisign_test(kp, payload, tcomment, false);
    const auto r = verify_minisign_signature(payload, sig, kp.pubkey_b64);
    REQUIRE(r.ok);
    CHECK(r.trusted_comment == tcomment);
  }

  SECTION("Tampered payload fails closed") {
    const std::string sig = test::sign_minisign_test(kp, payload, tcomment, true);
    const auto r = verify_minisign_signature(payload + "x", sig, kp.pubkey_b64);
    CHECK(!r.ok);
    CHECK(r.error.find("signature verification failed") != std::string::npos);
  }

  SECTION("Tampered trusted comment fails closed") {
    std::string sig = test::sign_minisign_test(kp, payload, tcomment, true);
    const auto pos = sig.find("v0.14.0");
    REQUIRE(pos != std::string::npos);
    sig.replace(pos, 7, "v0.15.0");
    const auto r = verify_minisign_signature(payload, sig, kp.pubkey_b64);
    CHECK(!r.ok);
    CHECK(r.error.find("trusted-comment") != std::string::npos);
  }

  SECTION("Wrong key ID fails closed") {
    const auto other = test::make_minisign_test_keypair(0x1111222233334444ULL);
    const std::string sig = test::sign_minisign_test(other, payload, tcomment, true);
    const auto r = verify_minisign_signature(payload, sig, kp.pubkey_b64);
    CHECK(!r.ok);
    CHECK(r.error.find("key ID") != std::string::npos);
  }

  SECTION("Empty / unconfigured public key fails closed") {
    const std::string sig = test::sign_minisign_test(kp, payload, tcomment, true);
    const auto r = verify_minisign_signature(payload, sig, "");
    CHECK(!r.ok);
    CHECK(r.error.find("not configured") != std::string::npos);
  }

  SECTION("Malformed signature fails closed") {
    const auto r = verify_minisign_signature(payload, "only one line\n", kp.pubkey_b64);
    CHECK(!r.ok);
  }
}

TEST_CASE("SHA-256 and SHA256SUMS verification", "[updater]") {
  CHECK(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

  const auto tmp = std::filesystem::temp_directory_path() / "retiretier_test_sha256.bin";
  {
    std::ofstream out(tmp, std::ios::binary);
    out << "synthetic-package-bytes";
  }
  const std::string expected = sha256_hex("synthetic-package-bytes");
  const std::string sums =
      expected + "  retiretier-0.14.0-Linux-amd64.deb\n"
      "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef *./retiretier-0.14.0-Darwin-arm64.dmg\n";

  CHECK(lookup_sha256sum(sums, "retiretier-0.14.0-Linux-amd64.deb") == expected);
  CHECK(lookup_sha256sum(sums, "retiretier-0.14.0-Darwin-arm64.dmg") ==
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
  CHECK(!lookup_sha256sum(sums, "missing.deb").has_value());

  const auto ok = verify_file_sha256(tmp, sums, "retiretier-0.14.0-Linux-amd64.deb");
  CHECK(ok.ok());

  const auto mismatch = verify_file_sha256(tmp, sums, "retiretier-0.14.0-Darwin-arm64.dmg");
  CHECK(mismatch.status == ChecksumStatus::Mismatch);

  const auto not_listed = verify_file_sha256(tmp, sums, "other.deb");
  CHECK(not_listed.status == ChecksumStatus::NotListed);

  std::filesystem::remove(tmp);
  const auto unreadable = verify_file_sha256(tmp, sums, "retiretier-0.14.0-Linux-amd64.deb");
  CHECK(unreadable.status == ChecksumStatus::Unreadable);
}

TEST_CASE("GitHub release JSON parsing, URL allowlist, and NetworkPolicy gate", "[updater]") {
  const std::string json = R"({
    "tag_name": "v0.14.0",
    "name": "RetireTier 0.14.0",
    "body": "Synthetic release notes for testing.",
    "html_url": "https://github.com/sbj-ee/RetireTier/releases/tag/v0.14.0",
    "published_at": "2026-12-20T12:00:00Z",
    "draft": false,
    "prerelease": false,
    "assets": [
      {"name": "retiretier-0.14.0-Linux-amd64.deb", "browser_download_url": "https://github.com/sbj-ee/RetireTier/releases/download/v0.14.0/retiretier-0.14.0-Linux-amd64.deb", "size": 123456},
      {"name": "retiretier-0.14.0-Darwin-arm64.dmg", "browser_download_url": "https://github.com/sbj-ee/RetireTier/releases/download/v0.14.0/retiretier-0.14.0-Darwin-arm64.dmg", "size": 654321},
      {"name": "SHA256SUMS", "browser_download_url": "https://github.com/sbj-ee/RetireTier/releases/download/v0.14.0/SHA256SUMS", "size": 256},
      {"name": "SHA256SUMS.minisig", "browser_download_url": "https://github.com/sbj-ee/RetireTier/releases/download/v0.14.0/SHA256SUMS.minisig", "size": 310}
    ]
  })";

  const auto parsed = parse_github_release_json(json);
  REQUIRE(parsed.ok());
  CHECK(parsed.release->tag_name == "v0.14.0");
  CHECK(parsed.release->version.to_string() == "0.14.0");
  REQUIRE(parsed.release->deb_asset("amd64").has_value());
  REQUIRE(parsed.release->dmg_asset().has_value());
  REQUIRE(parsed.release->checksum_asset().has_value());
  REQUIRE(parsed.release->signature_asset().has_value());

  CHECK(is_allowed_update_url(kDefaultReleaseApiUrl));
  CHECK(is_allowed_update_url("https://objects.githubusercontent.com/github-production-release-asset/foo"));
  CHECK(!is_allowed_update_url("http://api.github.com/repos/sbj-ee/RetireTier/releases/latest"));
  CHECK(!is_allowed_update_url("https://example.com/retiretier.deb"));
  CHECK(!is_allowed_update_url("https://api.github.com@example.com/foo"));
  CHECK(!is_allowed_update_url("https://api.github.com:8443/foo"));

  CHECK(is_trusted_release_page_url("https://github.com/sbj-ee/RetireTier/releases/tag/v0.14.0"));
  CHECK(!is_trusted_release_page_url("https://example.com/releases/tag/v0.14.0"));

  PrivacyPolicy offline_policy;
  CHECK_THROWS_AS(require_update_check_allowed(offline_policy), NetworkDisabledError);

  PrivacyPolicy enabled_policy;
  enabled_policy.network.allow_update_checks = true;
  CHECK_NOTHROW(require_update_check_allowed(enabled_policy));

  const auto kp = test::make_minisign_test_keypair();
  set_update_signing_public_key_for_tests(kp.pubkey_b64);
  CHECK(update_signing_public_key() == kp.pubkey_b64);
  set_update_signing_public_key_for_tests({});
}

TEST_CASE("Signed release binding rejects downgrades and mismatched signed versions", "[updater][binding]") {
  const std::string hash(64, 'a');
  const std::string sums_140 = hash + "  retiretier-0.14.0-Linux-amd64.deb\n" +
                               hash + "  retiretier-0.14.0-Darwin-arm64.dmg\n";
  const std::string sums_130 = hash + "  retiretier-0.13.0-Linux-amd64.deb\n" +
                               hash + "  retiretier-0.13.0-Darwin-arm64.dmg\n";

  CHECK(expected_release_trusted_comment("v0.14.0") == "RetireTier v0.14.0 SHA256SUMS");
  CHECK(expected_release_trusted_comment("0.14.0") == "RetireTier v0.14.0 SHA256SUMS");

  // (a) Valid: signed comment, package name, and SHA256SUMS all name the offered
  // newer version.
  CHECK(verify_release_binding("RetireTier v0.14.0 SHA256SUMS", sums_140,
                               "retiretier-0.14.0-Linux-amd64.deb", "v0.14.0", "0.13.1").ok);
  CHECK(verify_release_binding("RetireTier v0.14.0 SHA256SUMS", sums_140,
                               "retiretier-0.14.0-Darwin-arm64.dmg", "0.14.0", "0.13.1").ok);

  // (b) Downgrade attempts: an authentic older signed SHA256SUMS served for a
  // release that claims to be newer.
  CHECK(!verify_release_binding("RetireTier v0.13.0 SHA256SUMS", sums_130,
                                "retiretier-0.13.0-Linux-amd64.deb", "v0.14.0", "0.13.1").ok);
  // Signed comment matches the offer, but the package itself is older.
  CHECK(!verify_release_binding("RetireTier v0.14.0 SHA256SUMS", sums_130,
                                "retiretier-0.13.0-Linux-amd64.deb", "v0.14.0", "0.13.1").ok);
  // Offered version is not newer than the running version.
  CHECK(!verify_release_binding("RetireTier v0.13.0 SHA256SUMS", sums_130,
                                "retiretier-0.13.0-Linux-amd64.deb", "v0.13.0", "0.13.1").ok);
  CHECK(!verify_release_binding("RetireTier v0.13.1 SHA256SUMS", sums_130,
                                "retiretier-0.13.1-Linux-amd64.deb", "v0.13.1", "0.13.1").ok);
  // Package not listed in the signed SHA256SUMS.
  CHECK(!verify_release_binding("RetireTier v0.14.0 SHA256SUMS", sums_130,
                                "retiretier-0.14.0-Linux-amd64.deb", "v0.14.0", "0.13.1").ok);
  // Empty or unrelated trusted comment.
  CHECK(!verify_release_binding("", sums_140, "retiretier-0.14.0-Linux-amd64.deb", "v0.14.0", "0.13.1").ok);
  // Invalid offered version.
  CHECK(!verify_release_binding("RetireTier v SHA256SUMS", sums_140,
                                "retiretier-0.14.0-Linux-amd64.deb", "not-a-version", "0.13.1").ok);
}

}  // namespace
