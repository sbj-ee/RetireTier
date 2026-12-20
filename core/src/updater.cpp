#include "retiretier/updater.hpp"

#include <sodium.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>

namespace retiretier {

namespace {

std::once_flag g_updater_sodium_once;
bool g_updater_sodium_ok = false;

bool ensure_sodium() {
  std::call_once(g_updater_sodium_once, []() {
    g_updater_sodium_ok = (sodium_init() >= 0);
  });
  return g_updater_sodium_ok;
}

std::string_view trim_cr(std::string_view s) {
  while (!s.empty() && s.back() == '\r') s.remove_suffix(1);
  return s;
}

std::string_view trim_ws(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

std::vector<std::string_view> split_lines(std::string_view text) {
  std::vector<std::string_view> lines;
  std::size_t pos = 0;
  while (pos <= text.size()) {
    const std::size_t nl = text.find('\n', pos);
    if (nl == std::string_view::npos) {
      std::string_view tail = trim_cr(text.substr(pos));
      if (!tail.empty()) lines.push_back(tail);
      break;
    }
    lines.push_back(trim_cr(text.substr(pos, nl - pos)));
    pos = nl + 1;
  }
  while (!lines.empty() && lines.back().empty()) lines.pop_back();
  return lines;
}

std::optional<std::vector<std::uint8_t>> decode_base64_strict(std::string_view b64) {
  if (!ensure_sodium() || b64.empty()) return std::nullopt;
  std::vector<std::uint8_t> out(b64.size());
  std::size_t bin_len = 0;
  const char* end = nullptr;
  if (sodium_base642bin(out.data(), out.size(), b64.data(), b64.size(), nullptr, &bin_len, &end,
                        sodium_base64_VARIANT_ORIGINAL) != 0) {
    return std::nullopt;
  }
  if (end != b64.data() + b64.size()) return std::nullopt;
  out.resize(bin_len);
  return out;
}

std::string to_hex_lower(const std::uint8_t* data, std::size_t len) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (std::size_t i = 0; i < len; ++i) {
    out.push_back(kHex[(data[i] >> 4) & 0x0F]);
    out.push_back(kHex[data[i] & 0x0F]);
  }
  return out;
}

std::string to_hex_upper(const std::uint8_t* data, std::size_t len) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(len * 2);
  for (std::size_t i = 0; i < len; ++i) {
    out.push_back(kHex[(data[i] >> 4) & 0x0F]);
    out.push_back(kHex[data[i] & 0x0F]);
  }
  return out;
}

bool parse_non_negative_int(std::string_view s, int& out) {
  if (s.empty()) return false;
  if (s.size() > 1 && s[0] == '0') return false;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
  }
  int val = 0;
  auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
  if (ec != std::errc{} || ptr != s.data() + s.size() || val < 0) return false;
  out = val;
  return true;
}

bool is_all_digits(std::string_view s) {
  if (s.empty()) return false;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

std::string to_lower_ascii(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  return out;
}

bool ends_with(std::string_view s, std::string_view suffix) {
  return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

bool starts_with(std::string_view s, std::string_view prefix) {
  return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

}  // namespace

// ---------------------------------------------------------------------------
// SemVer
// ---------------------------------------------------------------------------

SemVer SemVer::parse(std::string_view text) {
  SemVer v;
  text = trim_ws(text);
  if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) {
    text.remove_prefix(1);
  }
  if (text.empty()) return v;

  const std::size_t plus = text.find('+');
  if (plus != std::string_view::npos) {
    if (plus + 1 >= text.size()) return v;
    text = text.substr(0, plus);
  }

  std::string_view pre_part;
  const std::size_t dash = text.find('-');
  if (dash != std::string_view::npos) {
    pre_part = text.substr(dash + 1);
    if (pre_part.empty()) return v;
    text = text.substr(0, dash);
  }

  std::vector<std::string_view> core;
  std::size_t pos = 0;
  while (pos <= text.size()) {
    const std::size_t dot = text.find('.', pos);
    if (dot == std::string_view::npos) {
      core.push_back(text.substr(pos));
      break;
    }
    core.push_back(text.substr(pos, dot - pos));
    pos = dot + 1;
  }
  if (core.size() < 2 || core.size() > 3) return v;
  if (!parse_non_negative_int(core[0], v.major)) return v;
  if (!parse_non_negative_int(core[1], v.minor)) return v;
  if (core.size() == 3) {
    if (!parse_non_negative_int(core[2], v.patch)) return v;
  } else {
    v.patch = 0;
  }

  if (!pre_part.empty()) {
    std::size_t p = 0;
    while (p <= pre_part.size()) {
      const std::size_t dot = pre_part.find('.', p);
      std::string_view tok =
          (dot == std::string_view::npos) ? pre_part.substr(p) : pre_part.substr(p, dot - p);
      if (tok.empty()) return SemVer{};
      for (char c : tok) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                        (c >= 'a' && c <= 'z') || c == '-';
        if (!ok) return SemVer{};
      }
      v.prerelease.emplace_back(tok);
      if (dot == std::string_view::npos) break;
      p = dot + 1;
    }
  }

  v.valid = true;
  return v;
}

std::string SemVer::to_string() const {
  if (!valid) return {};
  std::string out = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
  if (!prerelease.empty()) {
    out.push_back('-');
    for (std::size_t i = 0; i < prerelease.size(); ++i) {
      if (i > 0) out.push_back('.');
      out += prerelease[i];
    }
  }
  return out;
}

int SemVer::compare(const SemVer& a, const SemVer& b) {
  if (a.major != b.major) return a.major < b.major ? -1 : 1;
  if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
  if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;

  const bool a_pre = !a.prerelease.empty();
  const bool b_pre = !b.prerelease.empty();
  if (!a_pre && !b_pre) return 0;
  if (a_pre && !b_pre) return -1;
  if (!a_pre && b_pre) return 1;

  const std::size_t n = std::min(a.prerelease.size(), b.prerelease.size());
  for (std::size_t i = 0; i < n; ++i) {
    const std::string& x = a.prerelease[i];
    const std::string& y = b.prerelease[i];
    if (x == y) continue;
    const bool x_num = is_all_digits(x);
    const bool y_num = is_all_digits(y);
    if (x_num && y_num) {
      if (x.size() != y.size()) return x.size() < y.size() ? -1 : 1;
      return x < y ? -1 : 1;
    }
    if (x_num != y_num) return x_num ? -1 : 1;
    return x < y ? -1 : 1;
  }
  if (a.prerelease.size() != b.prerelease.size()) {
    return a.prerelease.size() < b.prerelease.size() ? -1 : 1;
  }
  return 0;
}

bool is_newer_version(std::string_view candidate, std::string_view current) {
  const SemVer c = SemVer::parse(candidate);
  const SemVer cur = SemVer::parse(current);
  if (!c.valid || !cur.valid) return false;
  return SemVer::compare(c, cur) > 0;
}

// ---------------------------------------------------------------------------
// Minisign verification
// ---------------------------------------------------------------------------

MinisignResult verify_minisign_signature(std::string_view message,
                                         std::string_view signature_text,
                                         std::string_view pubkey_text) {
  MinisignResult res;
  if (!ensure_sodium()) {
    res.error = "Failed to initialize libsodium";
    return res;
  }

  const auto pub_lines = split_lines(pubkey_text);
  std::string_view pub_b64;
  if (pub_lines.empty()) {
    res.error = "Update signing public key is not configured in this build";
    return res;
  } else if (pub_lines.size() == 1) {
    pub_b64 = trim_ws(pub_lines[0]);
  } else if (pub_lines.size() == 2 && starts_with(pub_lines[0], "untrusted comment:")) {
    pub_b64 = trim_ws(pub_lines[1]);
  } else {
    res.error = "Malformed minisign public key format";
    return res;
  }

  const auto pub_raw = decode_base64_strict(pub_b64);
  if (!pub_raw || pub_raw->size() != 42) {
    res.error = "Invalid minisign public key encoding or length";
    return res;
  }
  if ((*pub_raw)[0] != 'E' || (*pub_raw)[1] != 'd') {
    res.error = "Unsupported minisign public key algorithm";
    return res;
  }
  const std::uint8_t* pub_key_id = pub_raw->data() + 2;
  const std::uint8_t* pub_pk = pub_raw->data() + 10;
  std::array<std::uint8_t, 8> key_id_be{};
  for (std::size_t i = 0; i < 8; ++i) key_id_be[i] = pub_key_id[7 - i];
  res.key_id_hex = to_hex_upper(key_id_be.data(), key_id_be.size());

  const auto sig_lines = split_lines(signature_text);
  if (sig_lines.size() != 4) {
    res.error = "Malformed minisign signature: expected 4 lines";
    return res;
  }
  constexpr std::string_view kUntrustedPrefix = "untrusted comment:";
  constexpr std::string_view kTrustedPrefix = "trusted comment: ";
  if (!starts_with(sig_lines[0], kUntrustedPrefix)) {
    res.error = "Malformed minisign signature: missing untrusted comment";
    return res;
  }
  if (!starts_with(sig_lines[2], kTrustedPrefix)) {
    res.error = "Malformed minisign signature: missing trusted comment";
    return res;
  }
  res.untrusted_comment = std::string(trim_ws(sig_lines[0].substr(kUntrustedPrefix.size())));
  const std::string_view trusted_text = sig_lines[2].substr(kTrustedPrefix.size());
  res.trusted_comment = std::string(trusted_text);

  const auto sig_box = decode_base64_strict(trim_ws(sig_lines[1]));
  if (!sig_box || sig_box->size() != 74) {
    res.error = "Invalid minisign signature box encoding or length";
    return res;
  }
  const bool prehashed = ((*sig_box)[0] == 'E' && (*sig_box)[1] == 'D');
  const bool legacy = ((*sig_box)[0] == 'E' && (*sig_box)[1] == 'd');
  if (!prehashed && !legacy) {
    res.error = "Unsupported minisign signature algorithm";
    return res;
  }

  const std::uint8_t* sig_key_id = sig_box->data() + 2;
  const std::uint8_t* sig_bytes = sig_box->data() + 10;
  if (std::memcmp(sig_key_id, pub_key_id, 8) != 0) {
    res.error = "Minisign signature key ID does not match the embedded release public key";
    return res;
  }

  const auto global_sig = decode_base64_strict(trim_ws(sig_lines[3]));
  if (!global_sig || global_sig->size() != crypto_sign_ed25519_BYTES) {
    res.error = "Invalid minisign global signature encoding or length";
    return res;
  }

  int verify_rc = -1;
  if (prehashed) {
    std::array<std::uint8_t, 64> digest{};
    if (crypto_generichash_blake2b(digest.data(), digest.size(),
                                   reinterpret_cast<const unsigned char*>(message.data()),
                                   message.size(), nullptr, 0) != 0) {
      res.error = "BLAKE2b prehash failed";
      return res;
    }
    verify_rc = crypto_sign_ed25519_verify_detached(sig_bytes, digest.data(), digest.size(), pub_pk);
  } else {
    verify_rc = crypto_sign_ed25519_verify_detached(
        sig_bytes, reinterpret_cast<const unsigned char*>(message.data()), message.size(), pub_pk);
  }
  if (verify_rc != 0) {
    res.error = "Minisign file signature verification failed";
    return res;
  }

  std::vector<std::uint8_t> global_msg;
  global_msg.reserve(64 + trusted_text.size());
  global_msg.insert(global_msg.end(), sig_bytes, sig_bytes + 64);
  global_msg.insert(global_msg.end(),
                    reinterpret_cast<const std::uint8_t*>(trusted_text.data()),
                    reinterpret_cast<const std::uint8_t*>(trusted_text.data()) + trusted_text.size());
  if (crypto_sign_ed25519_verify_detached(global_sig->data(), global_msg.data(), global_msg.size(),
                                          pub_pk) != 0) {
    res.error = "Minisign trusted-comment signature verification failed";
    return res;
  }

  res.ok = true;
  return res;
}

// ---------------------------------------------------------------------------
// SHA-256 & SHA256SUMS
// ---------------------------------------------------------------------------

std::string sha256_hex(std::string_view bytes) {
  ensure_sodium();
  std::array<std::uint8_t, crypto_hash_sha256_BYTES> digest{};
  crypto_hash_sha256(digest.data(),
                     reinterpret_cast<const unsigned char*>(bytes.data()),
                     bytes.size());
  return to_hex_lower(digest.data(), digest.size());
}

std::optional<std::string> sha256_file_hex(const std::filesystem::path& path) {
  ensure_sodium();
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return std::nullopt;
  crypto_hash_sha256_state st;
  crypto_hash_sha256_init(&st);
  std::array<char, 65536> buf{};
  while (in.good()) {
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const std::streamsize n = in.gcount();
    if (n > 0) {
      crypto_hash_sha256_update(&st, reinterpret_cast<const unsigned char*>(buf.data()),
                                static_cast<unsigned long long>(n));
    }
  }
  if (in.bad()) return std::nullopt;
  std::array<std::uint8_t, crypto_hash_sha256_BYTES> digest{};
  crypto_hash_sha256_final(&st, digest.data());
  return to_hex_lower(digest.data(), digest.size());
}

std::optional<std::string> lookup_sha256sum(std::string_view sha256sums_text,
                                            std::string_view filename) {
  if (filename.empty()) return std::nullopt;
  for (std::string_view line : split_lines(sha256sums_text)) {
    line = trim_ws(line);
    if (line.empty() || line.front() == '#') continue;
    if (line.size() < 67) continue;
    std::string_view hex = line.substr(0, 64);
    bool hex_ok = true;
    for (char c : hex) {
      if (!std::isxdigit(static_cast<unsigned char>(c))) {
        hex_ok = false;
        break;
      }
    }
    if (!hex_ok) continue;
    if (line[64] != ' ' || (line[65] != ' ' && line[65] != '*')) continue;
    std::string_view name = line.substr(66);
    if (starts_with(name, "./")) name.remove_prefix(2);
    if (name == filename) {
      return to_lower_ascii(hex);
    }
  }
  return std::nullopt;
}

ChecksumResult verify_file_sha256(const std::filesystem::path& file_path,
                                  std::string_view sha256sums_text,
                                  std::string_view expected_filename) {
  ChecksumResult res;
  const auto expected = lookup_sha256sum(sha256sums_text, expected_filename);
  if (!expected) {
    res.status = ChecksumStatus::NotListed;
    res.message = "File '" + std::string(expected_filename) + "' is not listed in SHA256SUMS";
    return res;
  }
  res.expected = *expected;

  const auto actual = sha256_file_hex(file_path);
  if (!actual) {
    res.status = ChecksumStatus::Unreadable;
    res.message = "Could not read downloaded file for SHA-256 verification";
    return res;
  }
  res.actual = *actual;

  if (res.actual != res.expected) {
    res.status = ChecksumStatus::Mismatch;
    res.message = "SHA-256 mismatch for '" + std::string(expected_filename) + "'";
    return res;
  }

  res.status = ChecksumStatus::Ok;
  res.message = "SHA-256 verified";
  return res;
}

// ---------------------------------------------------------------------------
// GitHub Release JSON & URL allowlist
// ---------------------------------------------------------------------------

std::optional<ReleaseAsset> ReleaseInfo::deb_asset(std::string_view arch) const {
  const std::string suffix_dash = "-" + std::string(arch) + ".deb";
  const std::string suffix_under = "_" + std::string(arch) + ".deb";
  for (const auto& a : assets) {
    if (ends_with(a.name, suffix_dash) || ends_with(a.name, suffix_under)) return a;
  }
  return std::nullopt;
}

std::optional<ReleaseAsset> ReleaseInfo::dmg_asset() const {
  for (const auto& a : assets) {
    if (ends_with(a.name, ".dmg")) return a;
  }
  return std::nullopt;
}

std::optional<ReleaseAsset> ReleaseInfo::checksum_asset() const {
  for (const auto& a : assets) {
    if (a.name == "SHA256SUMS") return a;
  }
  return std::nullopt;
}

std::optional<ReleaseAsset> ReleaseInfo::signature_asset() const {
  for (const auto& a : assets) {
    if (a.name == "SHA256SUMS.minisig") return a;
  }
  return std::nullopt;
}

ReleaseParseResult parse_github_release_json(std::string_view json_text) {
  ReleaseParseResult out;
  nlohmann::json j;
  try {
    j = nlohmann::json::parse(json_text);
  } catch (const std::exception&) {
    out.error = "Invalid JSON in release metadata";
    return out;
  }
  if (!j.is_object()) {
    out.error = "Release metadata is not a JSON object";
    return out;
  }
  if (!j.contains("tag_name") || !j["tag_name"].is_string()) {
    out.error = "Release metadata is missing tag_name";
    return out;
  }

  ReleaseInfo info;
  info.tag_name = j["tag_name"].get<std::string>();
  info.version = SemVer::parse(info.tag_name);
  if (!info.version.valid) {
    out.error = "Release tag_name is not a valid semantic version: " + info.tag_name;
    return out;
  }
  if (j.contains("name") && j["name"].is_string()) info.title = j["name"].get<std::string>();
  if (j.contains("body") && j["body"].is_string()) info.notes = j["body"].get<std::string>();
  if (j.contains("html_url") && j["html_url"].is_string()) info.html_url = j["html_url"].get<std::string>();
  if (j.contains("published_at") && j["published_at"].is_string()) {
    info.published_at = j["published_at"].get<std::string>();
  }
  if (j.contains("draft") && j["draft"].is_boolean()) info.draft = j["draft"].get<bool>();
  if (j.contains("prerelease") && j["prerelease"].is_boolean()) {
    info.prerelease = j["prerelease"].get<bool>();
  }
  if (j.contains("assets") && j["assets"].is_array()) {
    for (const auto& item : j["assets"]) {
      if (!item.is_object()) continue;
      if (!item.contains("name") || !item["name"].is_string()) continue;
      if (!item.contains("browser_download_url") || !item["browser_download_url"].is_string()) continue;
      ReleaseAsset a;
      a.name = item["name"].get<std::string>();
      a.download_url = item["browser_download_url"].get<std::string>();
      if (item.contains("size") && item["size"].is_number_integer()) {
        a.size = item["size"].get<std::int64_t>();
      }
      if (!a.name.empty() && !a.download_url.empty()) {
        info.assets.push_back(std::move(a));
      }
    }
  }

  out.release = std::move(info);
  return out;
}

bool is_allowed_update_url(std::string_view url) {
  constexpr std::string_view kHttps = "https://";
  if (!starts_with(url, kHttps)) return false;
  std::string_view rest = url.substr(kHttps.size());
  const std::size_t slash = rest.find('/');
  if (slash == std::string_view::npos || slash == 0) return false;
  std::string_view authority = rest.substr(0, slash);
  if (authority.find('@') != std::string_view::npos ||
      authority.find(':') != std::string_view::npos) {
    return false;
  }
  const std::string host = to_lower_ascii(authority);
  return host == "api.github.com" || host == "github.com" ||
         host == "objects.githubusercontent.com" ||
         host == "release-assets.githubusercontent.com" ||
         host == "uploads.github.com";
}

namespace {

std::string normalized_version(std::string_view v) {
  const SemVer parsed = SemVer::parse(v);
  return parsed.valid ? parsed.to_string() : std::string{};
}

std::string trim_copy(std::string_view s) {
  const auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  while (!s.empty() && ws(s.front())) s.remove_prefix(1);
  while (!s.empty() && ws(s.back())) s.remove_suffix(1);
  return std::string(s);
}

}  // namespace

std::string expected_release_trusted_comment(std::string_view offered_version) {
  return "RetireTier v" + normalized_version(offered_version) + " SHA256SUMS";
}

ReleaseBindingResult verify_release_binding(std::string_view trusted_comment,
                                            std::string_view sha256sums_text,
                                            std::string_view package_filename,
                                            std::string_view offered_version,
                                            std::string_view current_version) {
  ReleaseBindingResult res;
  const std::string offered = normalized_version(offered_version);
  if (offered.empty()) {
    res.message = "The offered release version is not a valid version";
    return res;
  }
  if (!is_newer_version(offered, current_version)) {
    res.message = "Release " + offered + " is not newer than the installed version " +
                  std::string(current_version) + " (downgrade refused)";
    return res;
  }
  const std::string expected_comment = expected_release_trusted_comment(offered);
  if (trim_copy(trusted_comment) != expected_comment) {
    res.message = "The signed trusted comment does not match release " + offered + " (expected \"" +
                  expected_comment + "\"); signed files from another release are refused";
    return res;
  }
  const std::string name(package_filename);
  const std::string deb_prefix = "retiretier-" + offered + "-Linux-";
  const std::string dmg_prefix = "retiretier-" + offered + "-Darwin-";
  const bool deb_ok =
      starts_with(name, deb_prefix) && ends_with(name, ".deb") && name.size() > deb_prefix.size() + 4;
  const bool dmg_ok =
      starts_with(name, dmg_prefix) && ends_with(name, ".dmg") && name.size() > dmg_prefix.size() + 4;
  if (!deb_ok && !dmg_ok) {
    res.message = "Package '" + name + "' is not a package for release " + offered + " (downgrade refused)";
    return res;
  }
  if (!lookup_sha256sum(sha256sums_text, name)) {
    res.message = "Package '" + name + "' is not listed in the signed SHA256SUMS";
    return res;
  }
  res.ok = true;
  res.message = "Signed release " + offered + " matches the offered version";
  return res;
}

bool is_trusted_release_page_url(std::string_view url) {
  return starts_with(url, "https://github.com/sbj-ee/RetireTier/releases/");
}

void require_update_check_allowed(const PrivacyPolicy& policy) {
  require_network_allowed(policy.network, NetworkFeature::AppUpdateCheck);
}

}  // namespace retiretier
