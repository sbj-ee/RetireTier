# Security policy

RetireTier handles personal financial data, so security reports are welcome.

## Reporting a vulnerability

Please report privately through GitHub's **Report a vulnerability** button on
this repository's Security tab (private vulnerability reporting). Do not open
a public issue, and do not include real financial data in any report.

## Supported versions

RetireTier is in early development. Signed releases (`v0.13.0` and later) are
published on the [Releases page](https://github.com/sbj-ee/RetireTier/releases)
as a Linux `.deb` and a macOS arm64 `.dmg`, with `SHA256SUMS` signed by
minisign. Only the latest signed release is supported; please update to it
before reporting a problem. See the README for how to verify a download.

## Scope and threat model

Current protections:

- Releases are signed with minisign. The public key is compiled into the app,
  and the release workflow refuses to publish a release whose signature does
  not verify against it.
- The in-app updater (Help > Check for Updates) runs only when you ask and
  only if update checks are allowed; RetireTier is offline by default. It
  verifies the minisign signature on `SHA256SUMS`, the package checksum, and
  that the signed trusted comment and package name match the offered version,
  which must be newer than the installed version (downgrade protection).
  On Linux it installs through `pkexec` and a helper that, as root, copies
  the package out of the user's reach and checks its SHA-256 again before
  `apt-get` reads it.
- Plan files can be saved encrypted; exports and backups can be restricted to
  encrypted files.

A full written threat model (stolen laptop, malware, malicious updates or
rules feeds, supply-chain compromise, malicious import files) is still to be
published here.
