#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace retiretier {

// Initializes libsodium (idempotent, thread-safe). Throws CryptoError on failure.
void init_crypto();

// Overwrites len bytes at ptr with zeros in a way the compiler will not optimize away.
void secure_zero(void* ptr, std::size_t len) noexcept;

// Best-effort memory lock/unlock to discourage swapping sensitive buffers to disk.
// Never throws; returns false if the OS refuses (e.g. tight RLIMIT_MEMLOCK).
bool secure_lock(void* ptr, std::size_t len) noexcept;
void secure_unlock(void* ptr, std::size_t len) noexcept;

// RAII buffer for sensitive material (passphrases, derived keys, decrypted JSON).
// Move-only to prevent accidental copies; wipes its storage with sodium_memzero
// on clear(), reassignment, or destruction.
class SecureBuffer {
 public:
  SecureBuffer() noexcept = default;
  explicit SecureBuffer(std::size_t size);
  ~SecureBuffer() noexcept;

  SecureBuffer(const SecureBuffer&) = delete;
  SecureBuffer& operator=(const SecureBuffer&) = delete;

  SecureBuffer(SecureBuffer&& other) noexcept;
  SecureBuffer& operator=(SecureBuffer&& other) noexcept;

  static SecureBuffer from_bytes(const std::uint8_t* data, std::size_t size);
  static SecureBuffer from_string(std::string_view text);
  // Copies text into a SecureBuffer and immediately wipes and clears the source string.
  static SecureBuffer take_string(std::string& text);

  SecureBuffer clone() const;

  void clear() noexcept;

  std::uint8_t* data() noexcept { return data_; }
  const std::uint8_t* data() const noexcept { return data_; }
  std::size_t size() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }

  std::string_view as_string_view() const noexcept {
    return {reinterpret_cast<const char*>(data_), size_};
  }

  // Constant-time equality comparison.
  bool equals(const SecureBuffer& other) const noexcept;

 private:
  std::uint8_t* data_ = nullptr;
  std::size_t size_ = 0;
  bool locked_ = false;
};

enum class CryptoErrorCode {
  WrongPassphraseOrTampered,
  CorruptEnvelope,
  UnsupportedVersion,
  UnsupportedAlgorithm,
  InvalidArgument,
  IoError,
  InternalError,
};

// Error type for encryption/decryption operations. Error messages never include
// passphrases, raw key material, or decrypted plan contents.
class CryptoError : public std::runtime_error {
 public:
  CryptoError(CryptoErrorCode code, const std::string& message)
      : std::runtime_error(message), code_(code) {}

  CryptoErrorCode code() const noexcept { return code_; }

 private:
  CryptoErrorCode code_;
};

// Argon2id work-factor profiles.
// Production code defaults to Moderate (libsodium OPSLIMIT_MODERATE / MEMLIMIT_MODERATE).
// Interactive is available for constrained devices; FastTest is strictly for unit/GUI tests.
enum class KdfProfile {
  Moderate,
  Interactive,
  FastTest,
};

inline constexpr std::string_view kEncryptedPlanFormat = "retiretier-encrypted-plan";
inline constexpr int kEncryptedPlanVersion = 1;

// Returns true if text is a JSON object with "format": "retiretier-encrypted-plan".
// Plain JSON plan files return false.
bool is_encrypted_plan_text(std::string_view text) noexcept;

// Returns true if the file on disk is an encrypted RetireTier plan envelope.
// Throws CryptoError(IoError) if the file cannot be opened.
bool is_encrypted_plan_file(const std::filesystem::path& path);

// Encrypts plaintext_json with Argon2id + XChaCha20-Poly1305-IETF into a versioned
// JSON envelope whose header metadata is bound as AAD. Each call generates a fresh
// random salt and nonce.
std::string encrypt_plan_text(std::string_view plaintext_json, const SecureBuffer& passphrase,
                              KdfProfile profile = KdfProfile::Moderate);

// Decrypts an encrypted plan envelope, verifying envelope metadata (AAD) and ciphertext
// integrity. Throws CryptoError with a distinct code on wrong passphrase / tamper,
// corrupt envelope, or unsupported version/algorithm.
SecureBuffer decrypt_plan_text(std::string_view envelope_text, const SecureBuffer& passphrase);

// Verifies old_passphrase by decrypting envelope_text, then re-encrypts with
// new_passphrase using a fresh random salt and nonce. Plaintext is wiped before return.
std::string change_plan_passphrase(std::string_view envelope_text, const SecureBuffer& old_passphrase,
                                   const SecureBuffer& new_passphrase,
                                   KdfProfile profile = KdfProfile::Moderate);

// Writes content atomically (temp file in same directory + fsync + rename) with
// restrictive 0600 permissions on POSIX.
void write_file_atomic_private(const std::filesystem::path& path, std::string_view content);

// Reads a plan file (plain JSON or encrypted envelope) into a SecureBuffer.
// If the file is encrypted and passphrase is null, throws CryptoError(InvalidArgument).
// Sets *was_encrypted (when non-null) to true for encrypted files, false for plain JSON.
SecureBuffer read_plan_file(const std::filesystem::path& path, const SecureBuffer* passphrase = nullptr,
                            bool* was_encrypted = nullptr);

// Parses plan JSON from a SecureBuffer. When sanitize_errors is true (for decrypted
// plans), syntax errors do not echo decrypted JSON tokens in the exception message.
nlohmann::json parse_plan_json(const SecureBuffer& plaintext, bool sanitize_errors = false);

// High-level file helpers for CLI and desktop.
void encrypt_plan_file(const std::filesystem::path& in_path, const std::filesystem::path& out_path,
                       const SecureBuffer& passphrase, KdfProfile profile = KdfProfile::Moderate);
void decrypt_plan_file(const std::filesystem::path& in_path, const std::filesystem::path& out_path,
                       const SecureBuffer& passphrase);
void change_plan_file_passphrase(const std::filesystem::path& path, const SecureBuffer& old_passphrase,
                                 const SecureBuffer& new_passphrase,
                                 KdfProfile profile = KdfProfile::Moderate);


// Encrypted export / artifact envelope (for HTML reports, JSON/CSV exports, etc.).
inline constexpr std::string_view kEncryptedExportFormat = "retiretier-encrypted-export";
inline constexpr int kEncryptedExportVersion = 1;

struct DecryptedExport {
  std::string content_type;
  SecureBuffer plaintext;
};

// Returns true if text is a RetireTier encrypted export envelope.
bool is_encrypted_export_text(std::string_view text) noexcept;

// Encrypts arbitrary export text (e.g. HTML report, CSV, JSON) with Argon2id +
// XChaCha20-Poly1305-IETF, binding content_type and header metadata into AAD.
std::string encrypt_export_text(std::string_view plaintext, std::string_view content_type,
                                const SecureBuffer& passphrase, KdfProfile profile = KdfProfile::Moderate);

// Decrypts an encrypted export envelope, authenticating header metadata and content_type.
DecryptedExport decrypt_export_text(std::string_view envelope_text, const SecureBuffer& passphrase);

// Writes an encrypted export atomically with 0600 permissions.
void write_encrypted_export_file(const std::filesystem::path& out_path, std::string_view plaintext,
                                 std::string_view content_type, const SecureBuffer& passphrase,
                                 KdfProfile profile = KdfProfile::Moderate);

// Reads and decrypts an encrypted export file from disk.
DecryptedExport read_encrypted_export_file(const std::filesystem::path& in_path, const SecureBuffer& passphrase);

// Creates an authenticated encrypted backup (.rtplan envelope, fresh salt/nonce,
// atomic 0600 permissions) from either a plain JSON or encrypted plan file.
void create_encrypted_plan_backup(const std::filesystem::path& src_plan_path,
                                  const std::filesystem::path& out_backup_path,
                                  const SecureBuffer* src_passphrase, const SecureBuffer& backup_passphrase,
                                  KdfProfile profile = KdfProfile::Moderate);

}  // namespace retiretier
