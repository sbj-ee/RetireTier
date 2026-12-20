#include "retiretier/crypto.hpp"

#include <sodium.h>

#include <array>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>
#include <sstream>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace retiretier {

namespace {

std::once_flag g_sodium_init_once;
bool g_sodium_ok = false;

constexpr std::string_view kKdfAlgorithm = "argon2id13";
constexpr std::string_view kCipherAlgorithm = "xchacha20poly1305_ietf";

// Upper bounds when decrypting untrusted envelopes to avoid accidental OOM/DoS.
constexpr std::uint64_t kMaxOpsLimit = 20;
constexpr std::size_t kMaxMemLimit = static_cast<std::size_t>(1024) * 1024 * 1024;  // 1 GiB

struct KdfParams {
  std::uint64_t opslimit;
  std::size_t memlimit;
};

KdfParams kdf_params_for(KdfProfile profile) {
  switch (profile) {
    case KdfProfile::Moderate:
      return {crypto_pwhash_OPSLIMIT_MODERATE, crypto_pwhash_MEMLIMIT_MODERATE};
    case KdfProfile::Interactive:
      return {crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE};
    case KdfProfile::FastTest:
      return {crypto_pwhash_OPSLIMIT_MIN, crypto_pwhash_MEMLIMIT_MIN};
  }
  return {crypto_pwhash_OPSLIMIT_MODERATE, crypto_pwhash_MEMLIMIT_MODERATE};
}

std::string b64_encode(const std::uint8_t* data, std::size_t len) {
  const std::size_t max_len = sodium_base64_encoded_len(len, sodium_base64_VARIANT_ORIGINAL);
  std::string out(max_len, '\0');
  sodium_bin2base64(out.data(), out.size(), data, len, sodium_base64_VARIANT_ORIGINAL);
  const std::size_t nul = out.find('\0');
  if (nul != std::string::npos) out.resize(nul);
  return out;
}

std::vector<std::uint8_t> b64_decode(std::string_view encoded, const char* field_name) {
  if (encoded.empty()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope,
                      std::string("encrypted plan envelope has empty ") + field_name);
  }
  std::vector<std::uint8_t> out((encoded.size() * 3) / 4 + 4);
  std::size_t bin_len = 0;
  const char* end = nullptr;
  if (sodium_base642bin(out.data(), out.size(), encoded.data(), encoded.size(), nullptr, &bin_len, &end,
                        sodium_base64_VARIANT_ORIGINAL) != 0 ||
      end != encoded.data() + encoded.size()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope,
                      std::string("encrypted plan envelope has invalid base64 in ") + field_name);
  }
  out.resize(bin_len);
  return out;
}

std::string build_aad(std::uint64_t opslimit, std::size_t memlimit, std::string_view salt_b64,
                      std::string_view nonce_b64) {
  std::ostringstream os;
  os << kEncryptedPlanFormat << "|v" << kEncryptedPlanVersion << '|' << kKdfAlgorithm << '|' << opslimit << '|'
     << memlimit << '|' << salt_b64 << '|' << kCipherAlgorithm << '|' << nonce_b64;
  return os.str();
}

SecureBuffer derive_key(const SecureBuffer& passphrase, const std::uint8_t* salt, std::uint64_t opslimit,
                        std::size_t memlimit) {
  SecureBuffer key(crypto_aead_xchacha20poly1305_ietf_KEYBYTES);
  if (crypto_pwhash(key.data(), key.size(), reinterpret_cast<const char*>(passphrase.data()), passphrase.size(), salt,
                    static_cast<unsigned long long>(opslimit), memlimit, crypto_pwhash_ALG_ARGON2ID13) != 0) {
    throw CryptoError(CryptoErrorCode::InternalError,
                      "key derivation failed (insufficient memory or invalid Argon2id parameters)");
  }
  return key;
}

std::string read_raw_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    throw CryptoError(CryptoErrorCode::IoError, "cannot open file: " + path.string());
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  if (in.bad()) {
    throw CryptoError(CryptoErrorCode::IoError, "failed reading file: " + path.string());
  }
  return ss.str();
}

}  // namespace

void init_crypto() {
  std::call_once(g_sodium_init_once, [] { g_sodium_ok = (sodium_init() >= 0); });
  if (!g_sodium_ok) {
    throw CryptoError(CryptoErrorCode::InternalError, "failed to initialize libsodium");
  }
}

void secure_zero(void* ptr, std::size_t len) noexcept {
  if (ptr != nullptr && len > 0) {
    sodium_memzero(ptr, len);
  }
}

bool secure_lock(void* ptr, std::size_t len) noexcept {
  if (ptr == nullptr || len == 0) return false;
  return sodium_mlock(ptr, len) == 0;
}

void secure_unlock(void* ptr, std::size_t len) noexcept {
  if (ptr != nullptr && len > 0) {
    sodium_munlock(ptr, len);
  }
}

SecureBuffer::SecureBuffer(std::size_t size) : size_(size) {
  init_crypto();
  if (size_ > 0) {
    data_ = new std::uint8_t[size_]();
    locked_ = secure_lock(data_, size_);
  }
}

SecureBuffer::~SecureBuffer() noexcept { clear(); }

SecureBuffer::SecureBuffer(SecureBuffer&& other) noexcept
    : data_(other.data_), size_(other.size_), locked_(other.locked_) {
  other.data_ = nullptr;
  other.size_ = 0;
  other.locked_ = false;
}

SecureBuffer& SecureBuffer::operator=(SecureBuffer&& other) noexcept {
  if (this != &other) {
    clear();
    data_ = other.data_;
    size_ = other.size_;
    locked_ = other.locked_;
    other.data_ = nullptr;
    other.size_ = 0;
    other.locked_ = false;
  }
  return *this;
}

SecureBuffer SecureBuffer::from_bytes(const std::uint8_t* data, std::size_t size) {
  SecureBuffer buf(size);
  if (size > 0 && data != nullptr) {
    std::memcpy(buf.data_, data, size);
  }
  return buf;
}

SecureBuffer SecureBuffer::from_string(std::string_view text) {
  return from_bytes(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
}

SecureBuffer SecureBuffer::take_string(std::string& text) {
  SecureBuffer buf = from_string(text);
  if (!text.empty()) {
    secure_zero(text.data(), text.size());
    text.clear();
  }
  return buf;
}

SecureBuffer SecureBuffer::clone() const { return from_bytes(data_, size_); }

void SecureBuffer::clear() noexcept {
  if (data_ != nullptr) {
    secure_zero(data_, size_);
    if (locked_) {
      secure_unlock(data_, size_);
    }
    delete[] data_;
    data_ = nullptr;
  }
  size_ = 0;
  locked_ = false;
}

bool SecureBuffer::equals(const SecureBuffer& other) const noexcept {
  if (size_ != other.size_) return false;
  if (size_ == 0) return true;
  return sodium_memcmp(data_, other.data_, size_) == 0;
}

bool is_encrypted_plan_text(std::string_view text) noexcept {
  if (text.find(kEncryptedPlanFormat) == std::string_view::npos) return false;
  try {
    const nlohmann::json doc = nlohmann::json::parse(text.begin(), text.end());
    return doc.is_object() && doc.contains("format") && doc["format"].is_string() &&
           doc["format"].get<std::string>() == kEncryptedPlanFormat;
  } catch (...) {
    return false;
  }
}

bool is_encrypted_plan_file(const std::filesystem::path& path) {
  std::string raw = read_raw_file(path);
  const bool enc = is_encrypted_plan_text(raw);
  if (!enc && !raw.empty()) {
    secure_zero(raw.data(), raw.size());
  }
  return enc;
}

std::string encrypt_plan_text(std::string_view plaintext_json, const SecureBuffer& passphrase, KdfProfile profile) {
  init_crypto();
  if (passphrase.empty()) {
    throw CryptoError(CryptoErrorCode::InvalidArgument, "passphrase must not be empty");
  }

  const KdfParams params = kdf_params_for(profile);
  std::array<std::uint8_t, crypto_pwhash_SALTBYTES> salt{};
  std::array<std::uint8_t, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES> nonce{};
  randombytes_buf(salt.data(), salt.size());
  randombytes_buf(nonce.data(), nonce.size());

  const std::string salt_b64 = b64_encode(salt.data(), salt.size());
  const std::string nonce_b64 = b64_encode(nonce.data(), nonce.size());
  const std::string aad = build_aad(params.opslimit, params.memlimit, salt_b64, nonce_b64);

  SecureBuffer key = derive_key(passphrase, salt.data(), params.opslimit, params.memlimit);

  std::vector<std::uint8_t> ciphertext(plaintext_json.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES);
  unsigned long long ct_len = 0;
  if (crypto_aead_xchacha20poly1305_ietf_encrypt(
          ciphertext.data(), &ct_len, reinterpret_cast<const std::uint8_t*>(plaintext_json.data()),
          static_cast<unsigned long long>(plaintext_json.size()),
          reinterpret_cast<const std::uint8_t*>(aad.data()), static_cast<unsigned long long>(aad.size()), nullptr,
          nonce.data(), key.data()) != 0) {
    throw CryptoError(CryptoErrorCode::InternalError, "plan encryption failed");
  }
  ciphertext.resize(static_cast<std::size_t>(ct_len));
  key.clear();

  nlohmann::json envelope;
  envelope["format"] = std::string(kEncryptedPlanFormat);
  envelope["version"] = kEncryptedPlanVersion;
  envelope["kdf"] = {
      {"algorithm", std::string(kKdfAlgorithm)},
      {"opslimit", params.opslimit},
      {"memlimit", params.memlimit},
      {"salt", salt_b64},
  };
  envelope["cipher"] = {
      {"algorithm", std::string(kCipherAlgorithm)},
      {"nonce", nonce_b64},
  };
  envelope["ciphertext"] = b64_encode(ciphertext.data(), ciphertext.size());
  return envelope.dump(2) + "\n";
}

SecureBuffer decrypt_plan_text(std::string_view envelope_text, const SecureBuffer& passphrase) {
  init_crypto();
  if (passphrase.empty()) {
    throw CryptoError(CryptoErrorCode::InvalidArgument, "passphrase must not be empty");
  }

  nlohmann::json envelope;
  try {
    envelope = nlohmann::json::parse(envelope_text.begin(), envelope_text.end());
  } catch (const nlohmann::json::parse_error&) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted plan file is not valid JSON");
  }

  if (!envelope.is_object() || !envelope.contains("format") || !envelope["format"].is_string() ||
      envelope["format"].get<std::string>() != kEncryptedPlanFormat) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "file is not a RetireTier encrypted plan envelope");
  }

  if (!envelope.contains("version") || !envelope["version"].is_number_integer()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted plan envelope is missing integer version");
  }
  const int version = envelope["version"].get<int>();
  if (version != kEncryptedPlanVersion) {
    throw CryptoError(CryptoErrorCode::UnsupportedVersion,
                      "unsupported encrypted plan envelope version: " + std::to_string(version));
  }

  if (!envelope.contains("kdf") || !envelope["kdf"].is_object() || !envelope.contains("cipher") ||
      !envelope["cipher"].is_object() || !envelope.contains("ciphertext") || !envelope["ciphertext"].is_string()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted plan envelope is missing required fields");
  }

  const auto& kdf = envelope["kdf"];
  const auto& cipher = envelope["cipher"];

  if (!kdf.contains("algorithm") || !kdf["algorithm"].is_string() || !kdf.contains("opslimit") ||
      !kdf["opslimit"].is_number_unsigned() || !kdf.contains("memlimit") || !kdf["memlimit"].is_number_unsigned() ||
      !kdf.contains("salt") || !kdf["salt"].is_string()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted plan envelope has malformed kdf section");
  }
  if (kdf["algorithm"].get<std::string>() != kKdfAlgorithm) {
    throw CryptoError(CryptoErrorCode::UnsupportedAlgorithm, "unsupported KDF algorithm in encrypted plan envelope");
  }

  const std::uint64_t opslimit = kdf["opslimit"].get<std::uint64_t>();
  const std::uint64_t memlimit_u64 = kdf["memlimit"].get<std::uint64_t>();
  if (opslimit < crypto_pwhash_OPSLIMIT_MIN || opslimit > kMaxOpsLimit ||
      memlimit_u64 < crypto_pwhash_MEMLIMIT_MIN || memlimit_u64 > kMaxMemLimit) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope,
                      "encrypted plan envelope KDF parameters are out of supported bounds");
  }
  const std::size_t memlimit = static_cast<std::size_t>(memlimit_u64);

  if (!cipher.contains("algorithm") || !cipher["algorithm"].is_string() || !cipher.contains("nonce") ||
      !cipher["nonce"].is_string()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted plan envelope has malformed cipher section");
  }
  if (cipher["algorithm"].get<std::string>() != kCipherAlgorithm) {
    throw CryptoError(CryptoErrorCode::UnsupportedAlgorithm, "unsupported cipher algorithm in encrypted plan envelope");
  }

  const std::string salt_b64 = kdf["salt"].get<std::string>();
  const std::string nonce_b64 = cipher["nonce"].get<std::string>();
  const std::vector<std::uint8_t> salt = b64_decode(salt_b64, "kdf.salt");
  const std::vector<std::uint8_t> nonce = b64_decode(nonce_b64, "cipher.nonce");
  const std::vector<std::uint8_t> ciphertext = b64_decode(envelope["ciphertext"].get<std::string>(), "ciphertext");

  if (salt.size() != crypto_pwhash_SALTBYTES) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted plan envelope salt has invalid length");
  }
  if (nonce.size() != crypto_aead_xchacha20poly1305_ietf_NPUBBYTES) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted plan envelope nonce has invalid length");
  }
  if (ciphertext.size() < crypto_aead_xchacha20poly1305_ietf_ABYTES) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted plan envelope ciphertext is truncated");
  }

  const std::string aad = build_aad(opslimit, memlimit, salt_b64, nonce_b64);
  SecureBuffer key = derive_key(passphrase, salt.data(), opslimit, memlimit);

  const std::size_t max_plain_len = ciphertext.size() - crypto_aead_xchacha20poly1305_ietf_ABYTES;
  SecureBuffer plaintext(max_plain_len);
  unsigned long long plain_len = 0;

  const int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(
      plaintext.data(), &plain_len, nullptr, ciphertext.data(), static_cast<unsigned long long>(ciphertext.size()),
      reinterpret_cast<const std::uint8_t*>(aad.data()), static_cast<unsigned long long>(aad.size()), nonce.data(),
      key.data());
  key.clear();

  if (rc != 0 || plain_len != max_plain_len) {
    plaintext.clear();
    throw CryptoError(CryptoErrorCode::WrongPassphraseOrTampered,
                      "decryption failed: incorrect passphrase or tampered plan file");
  }

  return plaintext;
}

std::string change_plan_passphrase(std::string_view envelope_text, const SecureBuffer& old_passphrase,
                                   const SecureBuffer& new_passphrase, KdfProfile profile) {
  if (new_passphrase.empty()) {
    throw CryptoError(CryptoErrorCode::InvalidArgument, "new passphrase must not be empty");
  }
  SecureBuffer plaintext = decrypt_plan_text(envelope_text, old_passphrase);
  std::string reencrypted = encrypt_plan_text(plaintext.as_string_view(), new_passphrase, profile);
  plaintext.clear();
  return reencrypted;
}

void write_file_atomic_private(const std::filesystem::path& path, std::string_view content) {
  init_crypto();
#ifndef _WIN32
  const std::filesystem::path dir = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
  std::array<std::uint8_t, 8> rnd{};
  randombytes_buf(rnd.data(), rnd.size());
  char hex[17]{};
  sodium_bin2hex(hex, sizeof(hex), rnd.data(), rnd.size());

  const std::filesystem::path tmp_path = dir / (".retiretier.tmp." + std::string(hex));
  const int fd = ::open(tmp_path.c_str(), O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
  if (fd < 0) {
    throw CryptoError(CryptoErrorCode::IoError,
                      "cannot create temporary file for atomic write: " + std::string(std::strerror(errno)));
  }

  const char* ptr = content.data();
  std::size_t remaining = content.size();
  while (remaining > 0) {
    const ssize_t written = ::write(fd, ptr, remaining);
    if (written < 0) {
      if (errno == EINTR) continue;
      const int err = errno;
      ::close(fd);
      ::unlink(tmp_path.c_str());
      throw CryptoError(CryptoErrorCode::IoError, "failed writing file: " + std::string(std::strerror(err)));
    }
    ptr += written;
    remaining -= static_cast<std::size_t>(written);
  }

  if (::fchmod(fd, S_IRUSR | S_IWUSR) != 0 || ::fsync(fd) != 0 || ::close(fd) != 0) {
    const int err = errno;
    ::unlink(tmp_path.c_str());
    throw CryptoError(CryptoErrorCode::IoError, "failed finalizing file: " + std::string(std::strerror(err)));
  }

  if (::rename(tmp_path.c_str(), path.c_str()) != 0) {
    const int err = errno;
    ::unlink(tmp_path.c_str());
    throw CryptoError(CryptoErrorCode::IoError,
                      "failed moving temporary file into place: " + std::string(std::strerror(err)));
  }
#else
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out || !out.write(content.data(), static_cast<std::streamsize>(content.size()))) {
    throw CryptoError(CryptoErrorCode::IoError, "failed writing file: " + path.string());
  }
#endif
}

SecureBuffer read_plan_file(const std::filesystem::path& path, const SecureBuffer* passphrase, bool* was_encrypted) {
  std::string raw = read_raw_file(path);
  const bool encrypted = is_encrypted_plan_text(raw);
  if (was_encrypted != nullptr) *was_encrypted = encrypted;

  if (!encrypted) {
    return SecureBuffer::take_string(raw);
  }
  if (passphrase == nullptr) {
    throw CryptoError(CryptoErrorCode::InvalidArgument, "plan file is encrypted; a passphrase is required");
  }
  return decrypt_plan_text(raw, *passphrase);
}

nlohmann::json parse_plan_json(const SecureBuffer& plaintext, bool sanitize_errors) {
  const std::string_view sv = plaintext.as_string_view();
  try {
    return nlohmann::json::parse(sv.begin(), sv.end());
  } catch (const nlohmann::json::parse_error& e) {
    if (sanitize_errors) {
      throw std::runtime_error("decrypted plan is not valid JSON");
    }
    throw std::runtime_error(std::string("not valid JSON: ") + e.what());
  }
}

void encrypt_plan_file(const std::filesystem::path& in_path, const std::filesystem::path& out_path,
                       const SecureBuffer& passphrase, KdfProfile profile) {
  std::string raw = read_raw_file(in_path);
  if (is_encrypted_plan_text(raw)) {
    throw CryptoError(CryptoErrorCode::InvalidArgument, "input file is already an encrypted RetireTier plan");
  }
  SecureBuffer plaintext = SecureBuffer::take_string(raw);
  // Validate that the input is valid JSON before encrypting.
  (void)parse_plan_json(plaintext, false);
  const std::string envelope = encrypt_plan_text(plaintext.as_string_view(), passphrase, profile);
  plaintext.clear();
  write_file_atomic_private(out_path, envelope);
}

void decrypt_plan_file(const std::filesystem::path& in_path, const std::filesystem::path& out_path,
                       const SecureBuffer& passphrase) {
  const std::string raw = read_raw_file(in_path);
  if (!is_encrypted_plan_text(raw)) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "input file is not an encrypted RetireTier plan");
  }
  SecureBuffer plaintext = decrypt_plan_text(raw, passphrase);
  write_file_atomic_private(out_path, plaintext.as_string_view());
  plaintext.clear();
}

void change_plan_file_passphrase(const std::filesystem::path& path, const SecureBuffer& old_passphrase,
                                 const SecureBuffer& new_passphrase, KdfProfile profile) {
  const std::string raw = read_raw_file(path);
  const std::string reencrypted = change_plan_passphrase(raw, old_passphrase, new_passphrase, profile);
  write_file_atomic_private(path, reencrypted);
}


namespace {

std::string build_export_aad(std::string_view content_type, std::uint64_t opslimit, std::size_t memlimit,
                             std::string_view salt_b64, std::string_view nonce_b64) {
  std::ostringstream os;
  os << kEncryptedExportFormat << "|v" << kEncryptedExportVersion << '|' << content_type << '|' << kKdfAlgorithm
     << '|' << opslimit << '|' << memlimit << '|' << salt_b64 << '|' << kCipherAlgorithm << '|' << nonce_b64;
  return os.str();
}

}  // namespace

bool is_encrypted_export_text(std::string_view text) noexcept {
  if (text.find(kEncryptedExportFormat) == std::string_view::npos) return false;
  try {
    const nlohmann::json doc = nlohmann::json::parse(text.begin(), text.end());
    return doc.is_object() && doc.contains("format") && doc["format"].is_string() &&
           doc["format"].get<std::string>() == kEncryptedExportFormat;
  } catch (...) {
    return false;
  }
}

std::string encrypt_export_text(std::string_view plaintext, std::string_view content_type,
                                const SecureBuffer& passphrase, KdfProfile profile) {
  init_crypto();
  if (passphrase.empty()) {
    throw CryptoError(CryptoErrorCode::InvalidArgument, "passphrase must not be empty");
  }
  if (content_type.empty()) {
    throw CryptoError(CryptoErrorCode::InvalidArgument, "export content_type must not be empty");
  }

  const KdfParams params = kdf_params_for(profile);
  std::array<std::uint8_t, crypto_pwhash_SALTBYTES> salt{};
  std::array<std::uint8_t, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES> nonce{};
  randombytes_buf(salt.data(), salt.size());
  randombytes_buf(nonce.data(), nonce.size());

  const std::string salt_b64 = b64_encode(salt.data(), salt.size());
  const std::string nonce_b64 = b64_encode(nonce.data(), nonce.size());
  const std::string aad = build_export_aad(content_type, params.opslimit, params.memlimit, salt_b64, nonce_b64);

  SecureBuffer key = derive_key(passphrase, salt.data(), params.opslimit, params.memlimit);

  std::vector<std::uint8_t> ciphertext(plaintext.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES);
  unsigned long long ct_len = 0;
  if (crypto_aead_xchacha20poly1305_ietf_encrypt(
          ciphertext.data(), &ct_len, reinterpret_cast<const std::uint8_t*>(plaintext.data()),
          static_cast<unsigned long long>(plaintext.size()),
          reinterpret_cast<const std::uint8_t*>(aad.data()), static_cast<unsigned long long>(aad.size()), nullptr,
          nonce.data(), key.data()) != 0) {
    throw CryptoError(CryptoErrorCode::InternalError, "export encryption failed");
  }
  ciphertext.resize(static_cast<std::size_t>(ct_len));
  key.clear();

  nlohmann::json envelope;
  envelope["format"] = std::string(kEncryptedExportFormat);
  envelope["version"] = kEncryptedExportVersion;
  envelope["content_type"] = std::string(content_type);
  envelope["kdf"] = {
      {"algorithm", std::string(kKdfAlgorithm)},
      {"opslimit", params.opslimit},
      {"memlimit", params.memlimit},
      {"salt", salt_b64},
  };
  envelope["cipher"] = {
      {"algorithm", std::string(kCipherAlgorithm)},
      {"nonce", nonce_b64},
  };
  envelope["ciphertext"] = b64_encode(ciphertext.data(), ciphertext.size());
  return envelope.dump(2) + "\n";
}

DecryptedExport decrypt_export_text(std::string_view envelope_text, const SecureBuffer& passphrase) {
  init_crypto();
  if (passphrase.empty()) {
    throw CryptoError(CryptoErrorCode::InvalidArgument, "passphrase must not be empty");
  }

  nlohmann::json envelope;
  try {
    envelope = nlohmann::json::parse(envelope_text.begin(), envelope_text.end());
  } catch (const nlohmann::json::parse_error&) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted export file is not valid JSON");
  }

  if (!envelope.is_object() || !envelope.contains("format") || !envelope["format"].is_string() ||
      envelope["format"].get<std::string>() != kEncryptedExportFormat) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "file is not a RetireTier encrypted export envelope");
  }

  if (!envelope.contains("version") || !envelope["version"].is_number_integer()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted export envelope is missing integer version");
  }
  const int version = envelope["version"].get<int>();
  if (version != kEncryptedExportVersion) {
    throw CryptoError(CryptoErrorCode::UnsupportedVersion,
                      "unsupported encrypted export envelope version: " + std::to_string(version));
  }

  if (!envelope.contains("content_type") || !envelope["content_type"].is_string() ||
      envelope["content_type"].get<std::string>().empty() || !envelope.contains("kdf") ||
      !envelope["kdf"].is_object() || !envelope.contains("cipher") || !envelope["cipher"].is_object() ||
      !envelope.contains("ciphertext") || !envelope["ciphertext"].is_string()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted export envelope is missing required fields");
  }

  const std::string content_type = envelope["content_type"].get<std::string>();
  const auto& kdf = envelope["kdf"];
  const auto& cipher = envelope["cipher"];

  if (!kdf.contains("algorithm") || !kdf["algorithm"].is_string() || !kdf.contains("opslimit") ||
      !kdf["opslimit"].is_number_unsigned() || !kdf.contains("memlimit") || !kdf["memlimit"].is_number_unsigned() ||
      !kdf.contains("salt") || !kdf["salt"].is_string()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted export envelope has malformed kdf section");
  }
  if (kdf["algorithm"].get<std::string>() != kKdfAlgorithm) {
    throw CryptoError(CryptoErrorCode::UnsupportedAlgorithm, "unsupported KDF algorithm in encrypted export envelope");
  }

  const std::uint64_t opslimit = kdf["opslimit"].get<std::uint64_t>();
  const std::uint64_t memlimit_u64 = kdf["memlimit"].get<std::uint64_t>();
  if (opslimit < crypto_pwhash_OPSLIMIT_MIN || opslimit > kMaxOpsLimit ||
      memlimit_u64 < crypto_pwhash_MEMLIMIT_MIN || memlimit_u64 > kMaxMemLimit) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope,
                      "encrypted export envelope KDF parameters are out of supported bounds");
  }
  const std::size_t memlimit = static_cast<std::size_t>(memlimit_u64);

  if (!cipher.contains("algorithm") || !cipher["algorithm"].is_string() || !cipher.contains("nonce") ||
      !cipher["nonce"].is_string()) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted export envelope has malformed cipher section");
  }
  if (cipher["algorithm"].get<std::string>() != kCipherAlgorithm) {
    throw CryptoError(CryptoErrorCode::UnsupportedAlgorithm,
                      "unsupported cipher algorithm in encrypted export envelope");
  }

  const std::string salt_b64 = kdf["salt"].get<std::string>();
  const std::string nonce_b64 = cipher["nonce"].get<std::string>();
  const std::vector<std::uint8_t> salt = b64_decode(salt_b64, "kdf.salt");
  const std::vector<std::uint8_t> nonce = b64_decode(nonce_b64, "cipher.nonce");
  const std::vector<std::uint8_t> ciphertext = b64_decode(envelope["ciphertext"].get<std::string>(), "ciphertext");

  if (salt.size() != crypto_pwhash_SALTBYTES) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted export envelope salt has invalid length");
  }
  if (nonce.size() != crypto_aead_xchacha20poly1305_ietf_NPUBBYTES) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted export envelope nonce has invalid length");
  }
  if (ciphertext.size() < crypto_aead_xchacha20poly1305_ietf_ABYTES) {
    throw CryptoError(CryptoErrorCode::CorruptEnvelope, "encrypted export envelope ciphertext is truncated");
  }

  const std::string aad = build_export_aad(content_type, opslimit, memlimit, salt_b64, nonce_b64);
  SecureBuffer key = derive_key(passphrase, salt.data(), opslimit, memlimit);

  const std::size_t max_plain_len = ciphertext.size() - crypto_aead_xchacha20poly1305_ietf_ABYTES;
  SecureBuffer plaintext(max_plain_len);
  unsigned long long plain_len = 0;

  const int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(
      plaintext.data(), &plain_len, nullptr, ciphertext.data(), static_cast<unsigned long long>(ciphertext.size()),
      reinterpret_cast<const std::uint8_t*>(aad.data()), static_cast<unsigned long long>(aad.size()), nonce.data(),
      key.data());
  key.clear();

  if (rc != 0 || plain_len != max_plain_len) {
    plaintext.clear();
    throw CryptoError(CryptoErrorCode::WrongPassphraseOrTampered,
                      "decryption failed: incorrect passphrase or tampered export file");
  }

  return DecryptedExport{content_type, std::move(plaintext)};
}

void write_encrypted_export_file(const std::filesystem::path& out_path, std::string_view plaintext,
                                 std::string_view content_type, const SecureBuffer& passphrase, KdfProfile profile) {
  const std::string envelope = encrypt_export_text(plaintext, content_type, passphrase, profile);
  write_file_atomic_private(out_path, envelope);
}

DecryptedExport read_encrypted_export_file(const std::filesystem::path& in_path, const SecureBuffer& passphrase) {
  const std::string raw = read_raw_file(in_path);
  return decrypt_export_text(raw, passphrase);
}

void create_encrypted_plan_backup(const std::filesystem::path& src_plan_path,
                                  const std::filesystem::path& out_backup_path,
                                  const SecureBuffer* src_passphrase, const SecureBuffer& backup_passphrase,
                                  KdfProfile profile) {
  if (backup_passphrase.empty()) {
    throw CryptoError(CryptoErrorCode::InvalidArgument, "backup passphrase must not be empty");
  }
  bool was_encrypted = false;
  SecureBuffer plaintext = read_plan_file(src_plan_path, src_passphrase, &was_encrypted);
  // Ensure valid JSON before writing the backup.
  (void)parse_plan_json(plaintext, was_encrypted);
  const std::string envelope = encrypt_plan_text(plaintext.as_string_view(), backup_passphrase, profile);
  plaintext.clear();
  write_file_atomic_private(out_backup_path, envelope);
}

}  // namespace retiretier
