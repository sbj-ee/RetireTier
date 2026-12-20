# Encrypted Plan Files & Memory Hygiene

RetireTier supports authenticated encryption for plan files using `libsodium`,
so financial plans stored on disk are protected at rest while keeping plain
JSON files backward-compatible for development and synthetic examples.

## Cryptographic Design

- **Key derivation:** Argon2id (`argon2id13`, `crypto_pwhash_ALG_ARGON2ID13`)
  with a fresh 16-byte random salt per encryption.
  - Default production profile (`moderate`): `opslimit = 3`
    (`crypto_pwhash_OPSLIMIT_MODERATE`), `memlimit = 256 MiB`
    (`crypto_pwhash_MEMLIMIT_MODERATE`).
  - Optional faster profile (`interactive`): `opslimit = 2`
    (`crypto_pwhash_OPSLIMIT_INTERACTIVE`), `memlimit = 64 MiB`
    (`crypto_pwhash_MEMLIMIT_INTERACTIVE`).
- **Authenticated encryption:** XChaCha20-Poly1305-IETF
  (`crypto_aead_xchacha20poly1305_ietf`) with a fresh 24-byte random nonce per
  encryption.
- **Authenticated header (AAD):** The canonical header string
  (`format`, `version`, `kdf.algorithm`, `kdf.opslimit`, `kdf.memlimit`,
  `kdf.salt`, `cipher.algorithm`, `cipher.nonce`) is bound as Additional
  Authenticated Data. Modifying any envelope metadata or ciphertext byte fails
  Poly1305 authentication.
- **Atomic writes with restrictive permissions:** Encrypted files (and files
  decrypted by the CLI) are written to a random temporary file in the same
  directory with POSIX mode `0600`, `fsync`'d, and atomically renamed into
  place.

## Envelope Format (Version 1)

Encrypted plan files use the `.rtplan` extension by convention (auto-detection
works regardless of filename extension):

```json
{
  "format": "retiretier-encrypted-plan",
  "version": 1,
  "kdf": {
    "algorithm": "argon2id13",
    "opslimit": 3,
    "memlimit": 268435456,
    "salt": "<standard-base64-16-bytes>"
  },
  "cipher": {
    "algorithm": "xchacha20poly1305_ietf",
    "nonce": "<standard-base64-24-bytes>"
  },
  "ciphertext": "<standard-base64-ciphertext-and-16-byte-tag>"
}
```

Plain JSON plan files without `"format": "retiretier-encrypted-plan"` continue
to open and save normally.

## CLI Usage

Passphrases are read via `--passphrase-file <path>` (use `-` for stdin),
`--passphrase-env <VAR>`, or an interactive terminal prompt with echo disabled.
Raw command-line passphrase arguments are intentionally not supported so
passphrases do not appear in process lists or shell history.

```bash
# Encrypt a plain JSON plan to an encrypted .rtplan file (mode 0600)
retiretier-cli encrypt plan.json -o plan.rtplan --passphrase-file /path/to/pass.txt

# Run any plan command directly on an encrypted plan
retiretier-cli plan rules/ plan.rtplan --passphrase-file /path/to/pass.txt
retiretier-cli compare rules/ plan.rtplan --passphrase-env RT_PLAN_PASS --json

# Rotate the passphrase in place (fresh salt and nonce)
retiretier-cli passwd plan.rtplan \
  --passphrase-file /path/to/old.txt \
  --new-passphrase-file /path/to/new.txt

# Decrypt back to plain JSON
retiretier-cli decrypt plan.rtplan -o plan.json --passphrase-file /path/to/new.txt
```

All plan-reading subcommands (`plan`, `compare`, `stress`, `claiming`, `search`,
and `report`) accept `--passphrase-file` and `--passphrase-env`.

## Desktop App

- **Open encrypted plans:** `File > Open plan…` accepts both `.rtplan` and
  `.json` files and prompts for the passphrase when an encrypted envelope is
  detected. Incorrect passphrases show an error and let you retry without
  closing the dialog.
- **Save encrypted:** Use `File > Save Encrypted…` (or `File > Save As…` with
  the `.rtplan` filter) to encrypt the open plan with a confirmed passphrase.
  Subsequent edits in the plan editor automatically re-encrypt and save
  atomically with `0600` permissions.
- **Change passphrase:** `File > Change Passphrase…` verifies the current
  passphrase and atomically re-encrypts the file with a fresh salt and nonce.
- **Status indicator:** The window title shows `[Encrypted]` or `[Locked]`, and
  the status bar displays `Encrypted`, `Locked`, or `Plain JSON`.
- **Manual lock & idle auto-lock:**
  - Press `Ctrl+L` or choose `File > Lock Plan Now` to lock immediately.
  - Configure the inactivity timeout under `File > Auto-Lock Timeout`
    (`Off`, `5`, `15` [default], `30`, or `60` minutes).
  - Locking wipes the in-memory passphrase, derived keys, plaintext plan JSON,
    undo/redo history, tables, charts, and summary labels, and displays an
    in-window unlock screen. Uncommitted editor edits are sealed into an
    encrypted in-memory envelope before plaintext is wiped, and restored after
    successful unlock.

## Memory Hygiene & No Sensitive Logging

- `retiretier::SecureBuffer` stores passphrases, derived keys, and decrypted
  plaintext in a move-only buffer locked in RAM on a best-effort basis
  (`sodium_mlock`) and wiped with `sodium_memzero()` on clear, reassignment, or
  destruction.
- Qt `QLineEdit` passphrase inputs and temporary `QByteArray` UTF-8 conversions
  are explicitly overwritten and zeroed after use.
- Error messages and stderr output never include passphrases, derived keys, or
  decrypted JSON tokens.
