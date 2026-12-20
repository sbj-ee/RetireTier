#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "retiretier/crypto.hpp"
#include "retiretier/keychain.hpp"
#include "retiretier/privacy.hpp"

using namespace retiretier;

namespace {

struct TempDir {
  std::filesystem::path path;
  explicit TempDir(const std::string& name) {
    path = std::filesystem::temp_directory_path() / ("retiretier_test_" + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

}  // namespace

TEST_CASE("NetworkPolicy is offline by default and fails closed", "[privacy][network]") {
  const NetworkPolicy policy{};
  CHECK_FALSE(policy.allow_update_checks);
  CHECK_FALSE(policy.allow_rules_update_checks);
  CHECK(policy.is_fully_offline());
  CHECK_FALSE(policy.allows(NetworkFeature::AppUpdateCheck));
  CHECK_FALSE(policy.allows(NetworkFeature::RulesUpdateCheck));

  bool invoked = false;
  CHECK_THROWS_AS(
      guarded_network_call(policy, NetworkFeature::AppUpdateCheck,
                           [&] {
                             invoked = true;
                             return 42;
                           }),
      NetworkDisabledError);
  CHECK_FALSE(invoked);

  CHECK_THROWS_AS(
      guarded_network_call(policy, NetworkFeature::RulesUpdateCheck,
                           [&] {
                             invoked = true;
                             return 99;
                           }),
      NetworkDisabledError);
  CHECK_FALSE(invoked);
}

TEST_CASE("NetworkPolicy permits only the explicitly enabled fetch", "[privacy][network]") {
  NetworkPolicy policy{};
  policy.allow_update_checks = true;
  CHECK_FALSE(policy.is_fully_offline());
  CHECK(policy.allows(NetworkFeature::AppUpdateCheck));
  CHECK_FALSE(policy.allows(NetworkFeature::RulesUpdateCheck));

  const int result = guarded_network_call(policy, NetworkFeature::AppUpdateCheck, [] { return 7; });
  CHECK(result == 7);

  bool rules_invoked = false;
  CHECK_THROWS_AS(
      guarded_network_call(policy, NetworkFeature::RulesUpdateCheck,
                           [&] {
                             rules_invoked = true;
                             return 1;
                           }),
      NetworkDisabledError);
  CHECK_FALSE(rules_invoked);

  policy.allow_rules_update_checks = true;
  CHECK(guarded_network_call(policy, NetworkFeature::RulesUpdateCheck, [] { return 11; }) == 11);
}

TEST_CASE("PrivacyPolicy encrypted-only exports guard", "[privacy][exports]") {
  PrivacyPolicy policy{};
  CHECK_FALSE(policy.encrypted_only_exports);
  CHECK_NOTHROW(require_plaintext_export_allowed(policy, "plain JSON Save As"));

  policy.encrypted_only_exports = true;
  CHECK_THROWS_AS(require_plaintext_export_allowed(policy, "plain JSON Save As"), EncryptedOnlyExportError);
  CHECK_THROWS_AS(require_plaintext_export_allowed(policy, "unencrypted HTML report export"), EncryptedOnlyExportError);
}

TEST_CASE("Encrypted export envelope round-trip, tamper detection, and 0600 permissions", "[privacy][crypto]") {
  TempDir dir("enc_export");
  const auto out = dir.path / "report.html.enc";
  const SecureBuffer pass = SecureBuffer::from_string("synthetic-export-pass-example");
  const SecureBuffer wrong = SecureBuffer::from_string("wrong-passphrase-example");
  const std::string html = "<!doctype html><html><body>Synthetic Report</body></html>";

  write_encrypted_export_file(out, html, "text/html", pass, KdfProfile::FastTest);
  CHECK(std::filesystem::exists(out));

#ifndef _WIN32
  struct stat st {};
  REQUIRE(::stat(out.c_str(), &st) == 0);
  CHECK((st.st_mode & 0777) == 0600);
#endif

  std::ifstream in(out);
  const std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  CHECK(is_encrypted_export_text(raw));
  CHECK(raw.find("Synthetic Report") == std::string::npos);

  DecryptedExport dec = read_encrypted_export_file(out, pass);
  CHECK(dec.content_type == "text/html");
  CHECK(dec.plaintext.as_string_view() == html);
  dec.plaintext.clear();

  CHECK_THROWS_AS(read_encrypted_export_file(out, wrong), CryptoError);

  // Tampering content_type (bound in AAD) must fail authentication.
  nlohmann::json tampered = nlohmann::json::parse(raw);
  tampered["content_type"] = "text/plain";
  CHECK_THROWS_AS(decrypt_export_text(tampered.dump(), pass), CryptoError);
}

TEST_CASE("create_encrypted_plan_backup from plain and encrypted plans", "[privacy][backup]") {
  TempDir dir("enc_backup");
  const auto plain_path = dir.path / "plan.json";
  const auto backup1 = dir.path / "backup1.rtplan";
  const auto backup2 = dir.path / "backup2.rtplan";

  {
    std::ofstream out(plain_path);
    out << R"({"start_year": 2030, "end_year": 2032, "filing_status": "single"})";
  }

  const SecureBuffer pass1 = SecureBuffer::from_string("backup-pass-one-example");
  const SecureBuffer pass2 = SecureBuffer::from_string("backup-pass-two-example");

  // Backup from plain JSON.
  create_encrypted_plan_backup(plain_path, backup1, nullptr, pass1, KdfProfile::FastTest);
  CHECK(is_encrypted_plan_file(backup1));
#ifndef _WIN32
  struct stat st {};
  REQUIRE(::stat(backup1.c_str(), &st) == 0);
  CHECK((st.st_mode & 0777) == 0600);
#endif

  // Backup from encrypted plan with a new passphrase.
  create_encrypted_plan_backup(backup1, backup2, &pass1, pass2, KdfProfile::FastTest);
  CHECK(is_encrypted_plan_file(backup2));
  bool was_enc = false;
  SecureBuffer decrypted = read_plan_file(backup2, &pass2, &was_enc);
  CHECK(was_enc);
  const auto parsed = parse_plan_json(decrypted, true);
  CHECK(parsed["start_year"] == 2030);
  decrypted.clear();
}

TEST_CASE("MemoryKeychainStore opt-in store, retrieve, update, remove, and scoping", "[keychain]") {
  TempDir dir("keychain_scope");
  const auto plan_a = dir.path / "alpha.rtplan";
  const auto plan_b = dir.path / "beta.rtplan";
  {
    std::ofstream(plan_a) << "{}";
    std::ofstream(plan_b) << "{}";
  }

  const std::string acct_a = keychain_account_for_plan(plan_a);
  const std::string acct_b = keychain_account_for_plan(plan_b);
  CHECK(acct_a.rfind("plan:", 0) == 0);
  CHECK(acct_a.size() == 5 + 64);
  CHECK(acct_a != acct_b);
  // Path name must not leak into keychain account metadata.
  CHECK(acct_a.find("alpha") == std::string::npos);

  MemoryKeychainStore store;
  CHECK(store.is_available());
  CHECK(retrieve_plan_passphrase(store, plan_a).status == KeychainStatus::NotFound);

  const SecureBuffer pass_a = SecureBuffer::from_string("synthetic-alpha-pass");
  const SecureBuffer pass_b = SecureBuffer::from_string("synthetic-beta-pass");
  const SecureBuffer pass_a2 = SecureBuffer::from_string("synthetic-alpha-rotated");

  CHECK(store_plan_passphrase(store, plan_a, pass_a).ok());
  CHECK(store_plan_passphrase(store, plan_b, pass_b).ok());
  CHECK(store.entry_count() == 2);

  auto got_a = retrieve_plan_passphrase(store, plan_a);
  REQUIRE(got_a.ok());
  CHECK(got_a.secret->equals(pass_a));
  got_a.secret->clear();

  auto got_b = retrieve_plan_passphrase(store, plan_b);
  REQUIRE(got_b.ok());
  CHECK(got_b.secret->equals(pass_b));
  got_b.secret->clear();

  // Updating plan_a does not affect plan_b.
  CHECK(store_plan_passphrase(store, plan_a, pass_a2).ok());
  auto got_a2 = retrieve_plan_passphrase(store, plan_a);
  REQUIRE(got_a2.ok());
  CHECK(got_a2.secret->equals(pass_a2));
  got_a2.secret->clear();

  // Removing plan_a leaves plan_b intact.
  CHECK(remove_plan_passphrase(store, plan_a).ok());
  CHECK(retrieve_plan_passphrase(store, plan_a).status == KeychainStatus::NotFound);
  CHECK(retrieve_plan_passphrase(store, plan_b).ok());

  // Unavailable keychain fails gracefully.
  store.set_available(false);
  CHECK_FALSE(store.is_available());
  CHECK(retrieve_plan_passphrase(store, plan_b).status == KeychainStatus::Unavailable);
  CHECK(store_plan_passphrase(store, plan_b, pass_b).status == KeychainStatus::Unavailable);
  CHECK(remove_plan_passphrase(store, plan_b).status == KeychainStatus::Unavailable);
}

TEST_CASE("UnavailableKeychainStore and create_os_keychain_store handle unavailable environment cleanly", "[keychain]") {
  UnavailableKeychainStore unavail("no daemon");
  CHECK_FALSE(unavail.is_available());
  const SecureBuffer pass = SecureBuffer::from_string("synthetic-pass");
  CHECK(unavail.store(kKeychainServiceName, "plan:test", pass).status == KeychainStatus::Unavailable);
  CHECK(unavail.retrieve(kKeychainServiceName, "plan:test").status == KeychainStatus::Unavailable);
  CHECK(unavail.remove(kKeychainServiceName, "plan:test").status == KeychainStatus::Unavailable);

  auto os_store = create_os_keychain_store();
  REQUIRE(os_store != nullptr);
  CHECK_FALSE(os_store->backend_name().empty());
}
