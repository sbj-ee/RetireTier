#pragma once

#include <sodium.h>

#include <array>
#include <cstdlib>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace retiretier::test {

struct MinisignTestKeypair {
  std::array<std::uint8_t, 8> key_id{};
  std::array<std::uint8_t, crypto_sign_ed25519_PUBLICKEYBYTES> pk{};
  std::array<std::uint8_t, crypto_sign_ed25519_SECRETKEYBYTES> sk{};
  std::string pubkey_b64;
  std::string pubkey_file;
};

inline std::string test_b64_encode(const std::uint8_t* data, std::size_t len) {
  const std::size_t max_len = sodium_base64_encoded_len(len, sodium_base64_VARIANT_ORIGINAL);
  std::string out(max_len, '\0');
  sodium_bin2base64(out.data(), out.size(), data, len, sodium_base64_VARIANT_ORIGINAL);
  const std::size_t nul = out.find('\0');
  if (nul != std::string::npos) out.resize(nul);
  return out;
}

inline MinisignTestKeypair make_minisign_test_keypair(std::uint64_t key_id_val = 0x0102030405060708ULL) {
  if (sodium_init() < 0) std::abort();
  MinisignTestKeypair kp;
  for (std::size_t i = 0; i < 8; ++i) {
    kp.key_id[i] = static_cast<std::uint8_t>((key_id_val >> (i * 8)) & 0xFFU);
  }
  crypto_sign_ed25519_keypair(kp.pk.data(), kp.sk.data());
  std::array<std::uint8_t, 42> pub_raw{};
  pub_raw[0] = 'E';
  pub_raw[1] = 'd';
  std::copy(kp.key_id.begin(), kp.key_id.end(), pub_raw.begin() + 2);
  std::copy(kp.pk.begin(), kp.pk.end(), pub_raw.begin() + 10);
  kp.pubkey_b64 = test_b64_encode(pub_raw.data(), pub_raw.size());
  kp.pubkey_file = "untrusted comment: synthetic test public key\n" + kp.pubkey_b64 + "\n";
  return kp;
}

inline std::string sign_minisign_test(const MinisignTestKeypair& kp, std::string_view message,
                                      std::string_view trusted_comment, bool prehashed = true) {
  if (sodium_init() < 0) std::abort();
  std::array<std::uint8_t, crypto_sign_ed25519_BYTES> sig{};
  if (prehashed) {
    std::array<std::uint8_t, 64> digest{};
    crypto_generichash_blake2b(digest.data(), digest.size(),
                               reinterpret_cast<const unsigned char*>(message.data()),
                               message.size(), nullptr, 0);
    crypto_sign_ed25519_detached(sig.data(), nullptr, digest.data(), digest.size(), kp.sk.data());
  } else {
    crypto_sign_ed25519_detached(sig.data(), nullptr,
                                 reinterpret_cast<const unsigned char*>(message.data()),
                                 message.size(), kp.sk.data());
  }

  std::array<std::uint8_t, 74> sig_box{};
  sig_box[0] = 'E';
  sig_box[1] = prehashed ? 'D' : 'd';
  std::copy(kp.key_id.begin(), kp.key_id.end(), sig_box.begin() + 2);
  std::copy(sig.begin(), sig.end(), sig_box.begin() + 10);

  std::vector<std::uint8_t> global_msg;
  global_msg.reserve(sig.size() + trusted_comment.size());
  global_msg.insert(global_msg.end(), sig.begin(), sig.end());
  global_msg.insert(global_msg.end(),
                    reinterpret_cast<const std::uint8_t*>(trusted_comment.data()),
                    reinterpret_cast<const std::uint8_t*>(trusted_comment.data()) +
                        trusted_comment.size());
  std::array<std::uint8_t, crypto_sign_ed25519_BYTES> global_sig{};
  crypto_sign_ed25519_detached(global_sig.data(), nullptr, global_msg.data(), global_msg.size(),
                               kp.sk.data());

  return "untrusted comment: signature from synthetic test key\n" +
         test_b64_encode(sig_box.data(), sig_box.size()) + "\n" +
         "trusted comment: " + std::string(trusted_comment) + "\n" +
         test_b64_encode(global_sig.data(), global_sig.size()) + "\n";
}

}  // namespace retiretier::test
