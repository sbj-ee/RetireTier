# Releasing & Signing RetireTier

RetireTier publishes prebuilt desktop & CLI packages for:

- **Debian / Ubuntu (amd64):** `retiretier-<version>-Linux-amd64.deb`
- **macOS (Apple Silicon arm64):** `retiretier-<version>-Darwin-arm64.dmg`

Every official release includes a combined `SHA256SUMS` file signed with
[minisign](https://jedisct1.github.io/minisign/) (`SHA256SUMS.minisig`).
The in-app updater (`Help > Check for Updates…`) refuses to verify or keep any
download unless `SHA256SUMS.minisig` verifies against the minisign public key
compiled into `core/src/update_signing_key.cpp` and the package's SHA-256
matches the signed `SHA256SUMS`.

---

## 1. Setting up the minisign release key

You can either generate a dedicated minisign keypair for RetireTier or reuse an
existing personal minisign release key.

### Option A: Generate a new dedicated keypair

```sh
minisign -G -p retiretier.pub -s retiretier.key
```

Choose a strong password for `retiretier.key`.

### Backing up the secret key

Back up `retiretier.key` (never commit it to git!) to an offline backup
machine or encrypted backup drive, and store its password in your password
manager.

### Configure GitHub Actions `release` environment secrets

1. In GitHub: **Settings → Environments → New environment**, create an
   environment named `release` (optionally require manual reviewer approval
   or restrict deployment branches/tags to `v*`).
2. Inside the `release` environment, add two secrets:
   - `MINISIGN_SECRET_KEY`: the full contents of `retiretier.key`
   - `MINISIGN_PASSWORD`: the password protecting `retiretier.key`

### Embed the public key in source

Copy the second line of `retiretier.pub` (starts with `RW...`) into
`core/src/update_signing_key.cpp`:

```cpp
constexpr std::string_view kUpdateSigningPublicKey = "RW...";
```

Commit and merge that change before tagging the release. The release workflow
extracts `kUpdateSigningPublicKey` from the tagged commit and runs
`minisign -V` against `SHA256SUMS.minisig` before publishing so an
unverifiable release can never be published.

---

## 2. Building packages locally

### Debian / Ubuntu `.deb`

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETIRETIER_BUILD_QT=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
(cd build && cpack -G DEB)
dpkg-deb -I build/retiretier-*-Linux-amd64.deb
dpkg-deb -c build/retiretier-*-Linux-amd64.deb
```

### macOS arm64 `.dmg`

This script creates a locally ad-hoc signed DMG. The Release workflow then
replaces that signature with `tools/macos_sign_notarize.sh`.

```sh
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt)" \
  -DRETIRETIER_BUILD_QT=ON \
  -DRETIRETIER_MACOS_BUNDLE=ON
cmake --build build --parallel
bash tools/packaging/build-macos-dmg.sh build "$(pwd)" 0.13.0 build/retiretier-0.13.0-Darwin-arm64.dmg
```

---

## 3. Cutting a release

1. Ensure `CMakeLists.txt` (`project(RetireTier VERSION X.Y.Z)`),
   `README.md`, and `CHANGELOG.md` (with a dated `## [X.Y.Z] - YYYY-MM-DD`
   heading) are updated and merged on `main`. That CHANGELOG section becomes
   the release's notes; preview it with `python3 tools/release_notes.py X.Y.Z`.
2. Make sure all six Apple Developer ID repository secrets are set. See
   [Apple Developer ID signing (maintainers)](../README.md#apple-developer-id-signing-maintainers).
   If any is missing, the release fails before building.
3. Verify `core/src/update_signing_key.cpp` contains the active minisign
   public key matching `MINISIGN_SECRET_KEY`.
4. Tag and push:
   ```sh
   git tag vX.Y.Z
   git push origin vX.Y.Z
   ```
5. GitHub Actions (`.github/workflows/release.yml`) builds and tests the Linux
   `.deb` and macOS arm64 `.dmg`, creates `SHA256SUMS`, signs it with
   `minisign`, verifies the signature against `core/src/update_signing_key.cpp`,
   and publishes the GitHub Release, whose notes are the CHANGELOG section
   followed by GitHub's list of merged pull requests. A missing, undated or
   empty section stops the run before anything is built.
   When GitHub has no macOS runner for the `.dmg` job (it gives up after about
   15 minutes), `.github/workflows/release-retry.yml` runs that job again, up
   to 8 times, and the release then publishes. Any other failure is left for
   you. If it runs out of tries: `gh run rerun <run id> --failed`.
6. You can also trigger `.github/workflows/release.yml` manually via
   **workflow_dispatch** with `dry_run: true` to test packaging, Apple signing,
   and notarization without minisign signing or publishing. A dry run also
   requires the six Apple secrets.

---

## 4. Verifying a release manually

```sh
minisign -Vm SHA256SUMS -P <RETIRETIER_MINISIGN_PUBKEY>
sha256sum -c --ignore-missing SHA256SUMS
```
