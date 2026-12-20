#include "retiretier/keychain.hpp"

#include <sodium.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#elif defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace retiretier {

MemoryKeychainStore::MemoryKeychainStore(bool available, std::string name)
    : available_(available), name_(std::move(name)) {}

MemoryKeychainStore::~MemoryKeychainStore() { clear(); }

void MemoryKeychainStore::set_forced_error(std::optional<KeychainStatus> status, std::string message) {
  forced_error_ = status;
  forced_message_ = std::move(message);
}

void MemoryKeychainStore::clear() noexcept {
  for (auto& [k, v] : entries_) {
    v.clear();
  }
  entries_.clear();
}

KeychainResult MemoryKeychainStore::store(std::string_view service, std::string_view account,
                                          const SecureBuffer& secret) {
  if (!available_) return {KeychainStatus::Unavailable, "keychain unavailable"};
  if (forced_error_) return {*forced_error_, forced_message_.empty() ? "forced keychain error" : forced_message_};
  if (service.empty() || account.empty() || secret.empty()) {
    return {KeychainStatus::Error, "service, account, and secret must not be empty"};
  }
  auto key = std::make_pair(std::string(service), std::string(account));
  auto it = entries_.find(key);
  if (it != entries_.end()) {
    it->second.clear();
    it->second = secret.clone();
  } else {
    entries_.emplace(std::move(key), secret.clone());
  }
  return {KeychainStatus::Ok, {}};
}

KeychainLookup MemoryKeychainStore::retrieve(std::string_view service, std::string_view account) {
  if (!available_) return {KeychainStatus::Unavailable, std::nullopt, "keychain unavailable"};
  if (forced_error_) {
    return {*forced_error_, std::nullopt, forced_message_.empty() ? "forced keychain error" : forced_message_};
  }
  const auto key = std::make_pair(std::string(service), std::string(account));
  const auto it = entries_.find(key);
  if (it == entries_.end()) return {KeychainStatus::NotFound, std::nullopt, "no saved passphrase found"};
  return {KeychainStatus::Ok, it->second.clone(), {}};
}

KeychainResult MemoryKeychainStore::remove(std::string_view service, std::string_view account) {
  if (!available_) return {KeychainStatus::Unavailable, "keychain unavailable"};
  if (forced_error_) return {*forced_error_, forced_message_.empty() ? "forced keychain error" : forced_message_};
  const auto key = std::make_pair(std::string(service), std::string(account));
  const auto it = entries_.find(key);
  if (it == entries_.end()) return {KeychainStatus::NotFound, "no saved passphrase found"};
  it->second.clear();
  entries_.erase(it);
  return {KeychainStatus::Ok, {}};
}

UnavailableKeychainStore::UnavailableKeychainStore(std::string reason) : reason_(std::move(reason)) {}

KeychainResult UnavailableKeychainStore::store(std::string_view, std::string_view, const SecureBuffer&) {
  return {KeychainStatus::Unavailable, reason_};
}

KeychainLookup UnavailableKeychainStore::retrieve(std::string_view, std::string_view) {
  return {KeychainStatus::Unavailable, std::nullopt, reason_};
}

KeychainResult UnavailableKeychainStore::remove(std::string_view, std::string_view) {
  return {KeychainStatus::Unavailable, reason_};
}

namespace {

#if defined(__APPLE__)

class MacOsKeychainStore final : public KeychainStore {
 public:
  bool is_available() const noexcept override { return true; }
  std::string backend_name() const override { return "macOS Keychain"; }

  KeychainResult store(std::string_view service, std::string_view account, const SecureBuffer& secret) override {
    if (service.empty() || account.empty() || secret.empty()) {
      return {KeychainStatus::Error, "service, account, and secret must not be empty"};
    }

    CFStringRef cf_service =
        CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(service.data()),
                                static_cast<CFIndex>(service.size()), kCFStringEncodingUTF8, false);
    CFStringRef cf_account =
        CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(account.data()),
                                static_cast<CFIndex>(account.size()), kCFStringEncodingUTF8, false);
    CFDataRef cf_secret =
        CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(secret.data()),
                     static_cast<CFIndex>(secret.size()));

    if (!cf_service || !cf_account || !cf_secret) {
      if (cf_service) CFRelease(cf_service);
      if (cf_account) CFRelease(cf_account);
      if (cf_secret) CFRelease(cf_secret);
      return {KeychainStatus::Error, "failed to allocate macOS Keychain query objects"};
    }

    CFMutableDictionaryRef query = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, cf_service);
    CFDictionarySetValue(query, kSecAttrAccount, cf_account);

    CFMutableDictionaryRef add_dict = CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, query);
    CFDictionarySetValue(add_dict, kSecValueData, cf_secret);
    CFDictionarySetValue(add_dict, kSecAttrAccessible, kSecAttrAccessibleWhenUnlockedThisDeviceOnly);

    OSStatus status = SecItemAdd(add_dict, nullptr);
    if (status == errSecDuplicateItem) {
      CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(
          kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
      CFDictionarySetValue(attrs, kSecValueData, cf_secret);
      status = SecItemUpdate(query, attrs);
      CFRelease(attrs);
    }

    CFRelease(add_dict);
    CFRelease(query);
    CFRelease(cf_service);
    CFRelease(cf_account);
    CFRelease(cf_secret);

    if (status == errSecSuccess) return {KeychainStatus::Ok, {}};
    if (status == errSecUserCanceled || status == errSecAuthFailed) {
      return {KeychainStatus::Denied, "macOS Keychain access was denied or canceled"};
    }
    return {KeychainStatus::Error, "macOS Keychain store failed (OSStatus " + std::to_string(status) + ")"};
  }

  KeychainLookup retrieve(std::string_view service, std::string_view account) override {
    CFStringRef cf_service =
        CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(service.data()),
                                static_cast<CFIndex>(service.size()), kCFStringEncodingUTF8, false);
    CFStringRef cf_account =
        CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(account.data()),
                                static_cast<CFIndex>(account.size()), kCFStringEncodingUTF8, false);
    if (!cf_service || !cf_account) {
      if (cf_service) CFRelease(cf_service);
      if (cf_account) CFRelease(cf_account);
      return {KeychainStatus::Error, std::nullopt, "failed to allocate macOS Keychain query objects"};
    }

    CFMutableDictionaryRef query = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, cf_service);
    CFDictionarySetValue(query, kSecAttrAccount, cf_account);
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);

    CFTypeRef result = nullptr;
    const OSStatus status = SecItemCopyMatching(query, &result);

    CFRelease(query);
    CFRelease(cf_service);
    CFRelease(cf_account);

    if (status == errSecItemNotFound) {
      if (result) CFRelease(result);
      return {KeychainStatus::NotFound, std::nullopt, "no saved passphrase found in macOS Keychain"};
    }
    if (status == errSecUserCanceled || status == errSecAuthFailed) {
      if (result) CFRelease(result);
      return {KeychainStatus::Denied, std::nullopt, "macOS Keychain access was denied or canceled"};
    }
    if (status != errSecSuccess || result == nullptr || CFGetTypeID(result) != CFDataGetTypeID()) {
      if (result) CFRelease(result);
      return {KeychainStatus::Error, std::nullopt,
              "macOS Keychain lookup failed (OSStatus " + std::to_string(status) + ")"};
    }

    auto* data = static_cast<CFDataRef>(result);
    const CFIndex len = CFDataGetLength(data);
    SecureBuffer secret =
        len > 0 ? SecureBuffer::from_bytes(CFDataGetBytePtr(data), static_cast<std::size_t>(len)) : SecureBuffer{};
    CFRelease(result);
    if (secret.empty()) {
      return {KeychainStatus::NotFound, std::nullopt, "saved keychain entry is empty"};
    }
    return {KeychainStatus::Ok, std::move(secret), {}};
  }

  KeychainResult remove(std::string_view service, std::string_view account) override {
    CFStringRef cf_service =
        CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(service.data()),
                                static_cast<CFIndex>(service.size()), kCFStringEncodingUTF8, false);
    CFStringRef cf_account =
        CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(account.data()),
                                static_cast<CFIndex>(account.size()), kCFStringEncodingUTF8, false);
    if (!cf_service || !cf_account) {
      if (cf_service) CFRelease(cf_service);
      if (cf_account) CFRelease(cf_account);
      return {KeychainStatus::Error, "failed to allocate macOS Keychain query objects"};
    }

    CFMutableDictionaryRef query = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, cf_service);
    CFDictionarySetValue(query, kSecAttrAccount, cf_account);

    const OSStatus status = SecItemDelete(query);
    CFRelease(query);
    CFRelease(cf_service);
    CFRelease(cf_account);

    if (status == errSecSuccess) return {KeychainStatus::Ok, {}};
    if (status == errSecItemNotFound) return {KeychainStatus::NotFound, "no saved passphrase found in macOS Keychain"};
    if (status == errSecUserCanceled || status == errSecAuthFailed) {
      return {KeychainStatus::Denied, "macOS Keychain access was denied or canceled"};
    }
    return {KeychainStatus::Error, "macOS Keychain delete failed (OSStatus " + std::to_string(status) + ")"};
  }
};

#elif defined(__linux__)

bool find_executable_in_path(std::string_view name) {
  const char* path_env = std::getenv("PATH");
  if (path_env == nullptr || path_env[0] == '\0') return false;
  std::string_view paths(path_env);
  std::size_t start = 0;
  while (start <= paths.size()) {
    const std::size_t sep = paths.find(':', start);
    const std::string_view dir =
        sep == std::string_view::npos ? paths.substr(start) : paths.substr(start, sep - start);
    if (!dir.empty()) {
      std::string candidate(dir);
      if (candidate.back() != '/') candidate.push_back('/');
      candidate.append(name);
      struct stat st {};
      if (::stat(candidate.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(candidate.c_str(), X_OK) == 0) {
        return true;
      }
    }
    if (sep == std::string_view::npos) break;
    start = sep + 1;
  }
  return false;
}

bool has_dbus_session() {
  const char* addr = std::getenv("DBUS_SESSION_BUS_ADDRESS");
  return addr != nullptr && addr[0] != '\0';
}

struct SubprocessResult {
  int exit_code = -1;
  SecureBuffer stdout_secret;
  std::string stderr_text;
};

// Runs secret-tool via fork/execvp with stdin and stdout pipes.
// Secrets are transferred strictly over pipes, never on argv or environment.
SubprocessResult run_secret_tool(const std::vector<std::string>& args, const SecureBuffer* stdin_secret,
                                 bool capture_stdout_as_secret) {
  SubprocessResult res;
  int stdin_pipe[2] = {-1, -1};
  int stdout_pipe[2] = {-1, -1};
  int stderr_pipe[2] = {-1, -1};

  if (::pipe(stdin_pipe) != 0 || ::pipe(stdout_pipe) != 0 || ::pipe(stderr_pipe) != 0) {
    for (int fd : {stdin_pipe[0], stdin_pipe[1], stdout_pipe[0], stdout_pipe[1], stderr_pipe[0], stderr_pipe[1]}) {
      if (fd >= 0) ::close(fd);
    }
    res.stderr_text = "failed to create pipes for secret-tool";
    return res;
  }

  const pid_t pid = ::fork();
  if (pid < 0) {
    for (int fd : {stdin_pipe[0], stdin_pipe[1], stdout_pipe[0], stdout_pipe[1], stderr_pipe[0], stderr_pipe[1]}) {
      if (fd >= 0) ::close(fd);
    }
    res.stderr_text = "failed to fork secret-tool";
    return res;
  }

  if (pid == 0) {
    ::dup2(stdin_pipe[0], STDIN_FILENO);
    ::dup2(stdout_pipe[1], STDOUT_FILENO);
    ::dup2(stderr_pipe[1], STDERR_FILENO);
    for (int fd : {stdin_pipe[0], stdin_pipe[1], stdout_pipe[0], stdout_pipe[1], stderr_pipe[0], stderr_pipe[1]}) {
      ::close(fd);
    }
    std::vector<char*> argv;
    argv.reserve(args.size() + 2);
    std::string prog = "secret-tool";
    argv.push_back(prog.data());
    std::vector<std::string> mutable_args = args;
    for (auto& a : mutable_args) argv.push_back(a.data());
    argv.push_back(nullptr);
    ::execvp(prog.c_str(), argv.data());
    ::_exit(127);
  }

  ::close(stdin_pipe[0]);
  ::close(stdout_pipe[1]);
  ::close(stderr_pipe[1]);

  if (stdin_secret != nullptr && !stdin_secret->empty()) {
    const std::uint8_t* ptr = stdin_secret->data();
    std::size_t rem = stdin_secret->size();
    while (rem > 0) {
      const ssize_t w = ::write(stdin_pipe[1], ptr, rem);
      if (w < 0) {
        if (errno == EINTR) continue;
        break;
      }
      ptr += static_cast<std::size_t>(w);
      rem -= static_cast<std::size_t>(w);
    }
  }
  ::close(stdin_pipe[1]);

  if (capture_stdout_as_secret) {
    std::vector<std::uint8_t> raw;
    std::array<std::uint8_t, 512> chunk{};
    while (true) {
      const ssize_t r = ::read(stdout_pipe[0], chunk.data(), chunk.size());
      if (r < 0) {
        if (errno == EINTR) continue;
        break;
      }
      if (r == 0) break;
      raw.insert(raw.end(), chunk.begin(), chunk.begin() + r);
    }
    secure_zero(chunk.data(), chunk.size());
    while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r')) {
      raw.back() = 0;
      raw.pop_back();
    }
    if (!raw.empty()) {
      res.stdout_secret = SecureBuffer::from_bytes(raw.data(), raw.size());
      secure_zero(raw.data(), raw.size());
    }
  }
  ::close(stdout_pipe[0]);

  {
    std::array<char, 512> chunk{};
    while (true) {
      const ssize_t r = ::read(stderr_pipe[0], chunk.data(), chunk.size());
      if (r < 0) {
        if (errno == EINTR) continue;
        break;
      }
      if (r == 0) break;
      res.stderr_text.append(chunk.data(), static_cast<std::size_t>(r));
    }
  }
  ::close(stderr_pipe[0]);

  int wstatus = 0;
  while (::waitpid(pid, &wstatus, 0) < 0) {
    if (errno != EINTR) break;
  }
  if (WIFEXITED(wstatus)) {
    res.exit_code = WEXITSTATUS(wstatus);
  }
  return res;
}

class LinuxSecretToolKeychainStore final : public KeychainStore {
 public:
  bool is_available() const noexcept override { return has_dbus_session() && find_executable_in_path("secret-tool"); }
  std::string backend_name() const override { return "Linux Secret Service (secret-tool)"; }

  KeychainResult store(std::string_view service, std::string_view account, const SecureBuffer& secret) override {
    if (!is_available()) {
      return {KeychainStatus::Unavailable, "Linux Secret Service (secret-tool / D-Bus session) is not available"};
    }
    if (service.empty() || account.empty() || secret.empty()) {
      return {KeychainStatus::Error, "service, account, and secret must not be empty"};
    }
    const auto res = run_secret_tool(
        {"store", "--label=RetireTier Plan Passphrase", "service", std::string(service), "account",
         std::string(account)},
        &secret, false);
    if (res.exit_code == 0) return {KeychainStatus::Ok, {}};
    if (res.exit_code == 127) return {KeychainStatus::Unavailable, "secret-tool is not installed"};
    return {KeychainStatus::Error,
            res.stderr_text.empty() ? "Linux Secret Service store failed" : res.stderr_text};
  }

  KeychainLookup retrieve(std::string_view service, std::string_view account) override {
    if (!is_available()) {
      return {KeychainStatus::Unavailable, std::nullopt,
              "Linux Secret Service (secret-tool / D-Bus session) is not available"};
    }
    auto res = run_secret_tool({"lookup", "service", std::string(service), "account", std::string(account)}, nullptr,
                               true);
    if (res.exit_code == 0 && !res.stdout_secret.empty()) {
      return {KeychainStatus::Ok, std::move(res.stdout_secret), {}};
    }
    res.stdout_secret.clear();
    if (res.exit_code == 127) return {KeychainStatus::Unavailable, std::nullopt, "secret-tool is not installed"};
    if (res.exit_code == 1 && res.stderr_text.empty()) {
      return {KeychainStatus::NotFound, std::nullopt, "no saved passphrase found in Linux Secret Service"};
    }
    return {KeychainStatus::Error, std::nullopt,
            res.stderr_text.empty() ? "Linux Secret Service lookup failed" : res.stderr_text};
  }

  KeychainResult remove(std::string_view service, std::string_view account) override {
    if (!is_available()) {
      return {KeychainStatus::Unavailable, "Linux Secret Service (secret-tool / D-Bus session) is not available"};
    }
    const auto res =
        run_secret_tool({"clear", "service", std::string(service), "account", std::string(account)}, nullptr, false);
    if (res.exit_code == 0) return {KeychainStatus::Ok, {}};
    if (res.exit_code == 127) return {KeychainStatus::Unavailable, "secret-tool is not installed"};
    return {KeychainStatus::Error,
            res.stderr_text.empty() ? "Linux Secret Service clear failed" : res.stderr_text};
  }
};

#endif

}  // namespace

std::unique_ptr<KeychainStore> create_os_keychain_store() {
#if defined(__APPLE__)
  return std::make_unique<MacOsKeychainStore>();
#elif defined(__linux__)
  return std::make_unique<LinuxSecretToolKeychainStore>();
#else
  return std::make_unique<UnavailableKeychainStore>();
#endif
}

std::string keychain_account_for_plan(const std::filesystem::path& plan_path) {
  init_crypto();
  std::error_code ec;
  std::filesystem::path canonical = std::filesystem::weakly_canonical(plan_path, ec);
  if (ec || canonical.empty()) {
    canonical = std::filesystem::absolute(plan_path, ec);
  }
  const std::string normalized = canonical.empty() ? plan_path.lexically_normal().generic_string()
                                                   : canonical.lexically_normal().generic_string();

  std::array<std::uint8_t, 32> digest{};
  crypto_generichash(digest.data(), digest.size(), reinterpret_cast<const std::uint8_t*>(normalized.data()),
                     normalized.size(), nullptr, 0);
  char hex[65]{};
  sodium_bin2hex(hex, sizeof(hex), digest.data(), digest.size());
  return std::string("plan:") + hex;
}

KeychainResult store_plan_passphrase(KeychainStore& store, const std::filesystem::path& plan_path,
                                     const SecureBuffer& passphrase) {
  return store.store(kKeychainServiceName, keychain_account_for_plan(plan_path), passphrase);
}

KeychainLookup retrieve_plan_passphrase(KeychainStore& store, const std::filesystem::path& plan_path) {
  return store.retrieve(kKeychainServiceName, keychain_account_for_plan(plan_path));
}

KeychainResult remove_plan_passphrase(KeychainStore& store, const std::filesystem::path& plan_path) {
  return store.remove(kKeychainServiceName, keychain_account_for_plan(plan_path));
}

}  // namespace retiretier
