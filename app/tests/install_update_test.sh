#!/bin/sh
# Checks that app/linux/install-update refuses bad input before doing
# anything as root, and refuses to run unprivileged. Never run as root: with
# good input the helper would install the package.
set -u
helper=$1
if [ "$(id -u)" -eq 0 ]; then
  echo "skipped: running as root"
  exit 0
fi

failures=0
hash=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
expect_refused() {
  what=$1
  shift
  if out=$(sh "$helper" "$@" 2>&1); then
    echo "FAIL ($what): accepted"
    failures=$((failures + 1))
  elif ! printf '%s' "$out" | grep -q "$expect"; then
    echo "FAIL ($what): wrong reason: $out"
    failures=$((failures + 1))
  else
    echo "ok   ($what): $out"
  fi
}

expect=usage
expect_refused "no arguments"
expect_refused "one argument" /tmp/retiretier-1.2.3-Linux-amd64.deb
expect="must be absolute"
expect_refused "relative path" retiretier-1.2.3-Linux-amd64.deb "$hash"
expect="unexpected characters"
expect_refused "space in name" "/tmp/retiretier-1.2.3-Linux-amd64 x.deb" "$hash"
expect_refused "shell characters" '/tmp/retiretier-1.2.3-Linux-$(id).deb' "$hash"
expect="not a RetireTier package"
expect_refused "another package" /tmp/evil-1.2.3-Linux-amd64.deb "$hash"
expect_refused "not a deb" /tmp/retiretier-1.2.3-Darwin-arm64.dmg "$hash"
expect="not a SHA-256"
expect_refused "short hash" /tmp/retiretier-1.2.3-Linux-amd64.deb abc123
expect_refused "hash with an option" /tmp/retiretier-1.2.3-Linux-amd64.deb "-$hash"
expect="must run as root"
expect_refused "unprivileged" /tmp/retiretier-1.2.3-Linux-amd64.deb "$hash"

[ "$failures" -eq 0 ] || exit 1
