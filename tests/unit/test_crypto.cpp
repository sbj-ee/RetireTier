#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include <nlohmann/json.hpp>

#include "retiretier/crypto.hpp"

namespace {

std::filesystem::path temp_path(const std::string& name) {
  auto dir = std::filesystem::temp_directory_path() / "retiretier-test-crypto";
  std::filesystem::create_directories(dir);
  return dir / name;
}

const std::string kSamplePlanJson = R"({
  "name": "Synthetic Example Plan",
  "start_year": 2026,
  "end_year": 2030,
  "filing_status": "single",
  "people": [
    {
      "name": "Alex Example",
      "birth_date": "1964-06-15",
      "traditional_balance": 500000,
      "roth_balance": 120000
    }
  ],
  "spending": 60000
}
)";

}  // namespace

TEST_CASE("SecureBuffer zeros memory on clear and take_string", "[crypto]") {
  retiretier::init_crypto();

  std::string raw = "synthetic-secret-value-example-com";
  const std::size_t orig_len = raw.size();
  retiretier::SecureBuffer buf = retiretier::SecureBuffer::take_string(raw);
  CHECK(raw.empty());
  CHECK(buf.size() == orig_len);
  CHECK(buf.as_string_view() == "synthetic-secret-value-example-com");

  retiretier::SecureBuffer clone = buf.clone();
  CHECK(buf.equals(clone));

  // Verify secure_zero actually overwrites raw bytes.
  unsigned char scratch[32];
  std::memset(scratch, 0xA5, sizeof(scratch));
  retiretier::secure_zero(scratch, sizeof(scratch));
  bool all_zero = true;
  for (unsigned char b : scratch) {
    if (b != 0) all_zero = false;
  }
  CHECK(all_zero);

  buf.clear();
  CHECK(buf.empty());
  CHECK(buf.data() == nullptr);
  CHECK_FALSE(buf.equals(clone));
}

TEST_CASE("Encrypted plan round-trip uses random salt and nonce", "[crypto]") {
  const auto pass = retiretier::SecureBuffer::from_string("correct-horse-example-passphrase");

  const std::string env1 = retiretier::encrypt_plan_text(kSamplePlanJson, pass, retiretier::KdfProfile::FastTest);
  const std::string env2 = retiretier::encrypt_plan_text(kSamplePlanJson, pass, retiretier::KdfProfile::FastTest);

  CHECK(retiretier::is_encrypted_plan_text(env1));
  CHECK(retiretier::is_encrypted_plan_text(env2));
  CHECK_FALSE(retiretier::is_encrypted_plan_text(kSamplePlanJson));

  // Ciphertext and metadata must differ across encryptions of identical plaintext.
  CHECK(env1 != env2);
  CHECK(env1.find("Alex Example") == std::string::npos);
  CHECK(env1.find("500000") == std::string::npos);

  const auto doc1 = nlohmann::json::parse(env1);
  const auto doc2 = nlohmann::json::parse(env2);
  CHECK(doc1["format"] == "retiretier-encrypted-plan");
  CHECK(doc1["version"] == 1);
  CHECK(doc1["kdf"]["algorithm"] == "argon2id13");
  CHECK(doc1["cipher"]["algorithm"] == "xchacha20poly1305_ietf");
  CHECK(doc1["kdf"]["salt"] != doc2["kdf"]["salt"]);
  CHECK(doc1["cipher"]["nonce"] != doc2["cipher"]["nonce"]);
  CHECK(doc1["ciphertext"] != doc2["ciphertext"]);

  const retiretier::SecureBuffer dec1 = retiretier::decrypt_plan_text(env1, pass);
  const retiretier::SecureBuffer dec2 = retiretier::decrypt_plan_text(env2, pass);
  CHECK(dec1.as_string_view() == kSamplePlanJson);
  CHECK(dec2.as_string_view() == kSamplePlanJson);
}

TEST_CASE("Production Moderate KDF profile round-trip", "[crypto]") {
  const auto pass = retiretier::SecureBuffer::from_string("moderate-kdf-example-passphrase");
  const std::string env = retiretier::encrypt_plan_text(kSamplePlanJson, pass, retiretier::KdfProfile::Moderate);
  const auto doc = nlohmann::json::parse(env);
  CHECK(doc["kdf"]["opslimit"].get<std::uint64_t>() >= 3);
  CHECK(doc["kdf"]["memlimit"].get<std::size_t>() >= 256ULL * 1024ULL * 1024ULL);

  const retiretier::SecureBuffer dec = retiretier::decrypt_plan_text(env, pass);
  CHECK(dec.as_string_view() == kSamplePlanJson);
}

TEST_CASE("Wrong passphrase, tampered AAD, and tampered ciphertext fail cleanly without leaking secrets", "[crypto]") {
  const std::string secret_pass = "ultra-secret-passphrase-example-9911";
  const std::string wrong_pass = "wrong-passphrase-example-0000";
  const auto pass = retiretier::SecureBuffer::from_string(secret_pass);
  const auto wrong = retiretier::SecureBuffer::from_string(wrong_pass);

  const std::string env = retiretier::encrypt_plan_text(kSamplePlanJson, pass, retiretier::KdfProfile::FastTest);

  // 1. Wrong passphrase.
  try {
    (void)retiretier::decrypt_plan_text(env, wrong);
    FAIL("expected CryptoError for wrong passphrase");
  } catch (const retiretier::CryptoError& e) {
    CHECK(e.code() == retiretier::CryptoErrorCode::WrongPassphraseOrTampered);
    const std::string msg = e.what();
    CHECK(msg.find(secret_pass) == std::string::npos);
    CHECK(msg.find(wrong_pass) == std::string::npos);
    CHECK(msg.find("Alex Example") == std::string::npos);
  }

  // 2. Tampered ciphertext.
  {
    auto doc = nlohmann::json::parse(env);
    std::string ct = doc["ciphertext"].get<std::string>();
    ct[0] = (ct[0] == 'A') ? 'B' : 'A';
    doc["ciphertext"] = ct;
    try {
      (void)retiretier::decrypt_plan_text(doc.dump(), pass);
      FAIL("expected CryptoError for tampered ciphertext");
    } catch (const retiretier::CryptoError& e) {
      CHECK(e.code() == retiretier::CryptoErrorCode::WrongPassphraseOrTampered);
    }
  }

  // 3. Tampered KDF opslimit (AAD mismatch).
  {
    auto doc = nlohmann::json::parse(env);
    doc["kdf"]["opslimit"] = doc["kdf"]["opslimit"].get<std::uint64_t>() + 1;
    try {
      (void)retiretier::decrypt_plan_text(doc.dump(), pass);
      FAIL("expected CryptoError for tampered opslimit");
    } catch (const retiretier::CryptoError& e) {
      CHECK(e.code() == retiretier::CryptoErrorCode::WrongPassphraseOrTampered);
    }
  }

  // 4. Unsupported version.
  {
    auto doc = nlohmann::json::parse(env);
    doc["version"] = 99;
    try {
      (void)retiretier::decrypt_plan_text(doc.dump(), pass);
      FAIL("expected CryptoError for unsupported version");
    } catch (const retiretier::CryptoError& e) {
      CHECK(e.code() == retiretier::CryptoErrorCode::UnsupportedVersion);
    }
  }

  // 5. Corrupt envelope (not valid JSON / missing fields).
  try {
    (void)retiretier::decrypt_plan_text("{not valid json", pass);
    FAIL("expected CryptoError for corrupt JSON");
  } catch (const retiretier::CryptoError& e) {
    CHECK(e.code() == retiretier::CryptoErrorCode::CorruptEnvelope);
  }
}

TEST_CASE("Passphrase change rotates salt/nonce and invalidates old passphrase", "[crypto]") {
  const auto old_pass = retiretier::SecureBuffer::from_string("old-passphrase-example");
  const auto new_pass = retiretier::SecureBuffer::from_string("new-passphrase-example");

  const std::string env1 = retiretier::encrypt_plan_text(kSamplePlanJson, old_pass, retiretier::KdfProfile::FastTest);
  const std::string env2 =
      retiretier::change_plan_passphrase(env1, old_pass, new_pass, retiretier::KdfProfile::FastTest);

  const auto doc1 = nlohmann::json::parse(env1);
  const auto doc2 = nlohmann::json::parse(env2);
  CHECK(doc1["kdf"]["salt"] != doc2["kdf"]["salt"]);
  CHECK(doc1["cipher"]["nonce"] != doc2["cipher"]["nonce"]);

  // Old passphrase must fail; new passphrase must succeed.
  CHECK_THROWS_AS(retiretier::decrypt_plan_text(env2, old_pass), retiretier::CryptoError);
  const auto dec = retiretier::decrypt_plan_text(env2, new_pass);
  CHECK(dec.as_string_view() == kSamplePlanJson);

  // Wrong old passphrase must fail before re-encryption.
  CHECK_THROWS_AS(retiretier::change_plan_passphrase(env2, old_pass, new_pass, retiretier::KdfProfile::FastTest),
                  retiretier::CryptoError);
}

TEST_CASE("File helpers auto-detect plain vs encrypted and enforce 0600 permissions", "[crypto]") {
  const auto plain_path = temp_path("plain.json");
  const auto enc_path = temp_path("encrypted.rtplan");
  const auto dec_path = temp_path("decrypted.json");
  std::filesystem::remove(plain_path);
  std::filesystem::remove(enc_path);
  std::filesystem::remove(dec_path);

  retiretier::write_file_atomic_private(plain_path, kSamplePlanJson);
  CHECK_FALSE(retiretier::is_encrypted_plan_file(plain_path));

  bool was_encrypted = true;
  const auto read_plain = retiretier::read_plan_file(plain_path, nullptr, &was_encrypted);
  CHECK_FALSE(was_encrypted);
  CHECK(read_plain.as_string_view() == kSamplePlanJson);

  const auto pass = retiretier::SecureBuffer::from_string("file-helper-example-pass");
  retiretier::encrypt_plan_file(plain_path, enc_path, pass, retiretier::KdfProfile::FastTest);
  CHECK(retiretier::is_encrypted_plan_file(enc_path));

#ifndef _WIN32
  struct stat st {};
  REQUIRE(::stat(enc_path.c_str(), &st) == 0);
  CHECK((st.st_mode & 0777) == 0600);
#endif

  // Opening encrypted file without passphrase must throw InvalidArgument.
  try {
    (void)retiretier::read_plan_file(enc_path, nullptr, &was_encrypted);
    FAIL("expected CryptoError without passphrase");
  } catch (const retiretier::CryptoError& e) {
    CHECK(e.code() == retiretier::CryptoErrorCode::InvalidArgument);
  }

  const auto read_enc = retiretier::read_plan_file(enc_path, &pass, &was_encrypted);
  CHECK(was_encrypted);
  CHECK(read_enc.as_string_view() == kSamplePlanJson);

  retiretier::decrypt_plan_file(enc_path, dec_path, pass);
  CHECK_FALSE(retiretier::is_encrypted_plan_file(dec_path));
  const auto read_dec = retiretier::read_plan_file(dec_path, nullptr, &was_encrypted);
  CHECK_FALSE(was_encrypted);
  CHECK(read_dec.as_string_view() == kSamplePlanJson);

  // Sanitized JSON parse errors must not leak decrypted content.
  const auto bad_secret = retiretier::SecureBuffer::from_string("{ \"secret_token_98765\": invalid_json }");
  try {
    (void)retiretier::parse_plan_json(bad_secret, true);
    FAIL("expected parse error");
  } catch (const std::exception& e) {
    const std::string msg = e.what();
    CHECK(msg.find("secret_token_98765") == std::string::npos);
    CHECK(msg.find("invalid_json") == std::string::npos);
  }

  std::filesystem::remove(plain_path);
  std::filesystem::remove(enc_path);
  std::filesystem::remove(dec_path);
}
