#!/usr/bin/env bash
# Installs Ubuntu packages on a GitHub runner, for the workflows:
#
#   tools/ci/apt-install.sh PACKAGE...
#
# A runner sometimes gets a few KB/s from its mirror, enough to use up a
# job's whole time limit. So downloads are separate from the install and
# limited in time: a slow one is stopped and tried again, the second time
# from Ubuntu's main mirror. apt keeps the part it already has.
#
# With APT_CACHE_DIR set, packages found there are not downloaded, and the
# directory is left holding what this install used, for actions/cache.
# The release workflow leaves it unset: apt does not check the hash of a
# package it already has, so released builds download theirs.
set -euo pipefail

[ $# -gt 0 ] || { echo "usage: $0 PACKAGE..." >&2; exit 2; }
archives=${APT_ARCHIVES:-/var/cache/apt/archives}
etc=${APT_ETC:-/etc/apt}
update_limit=${APT_UPDATE_LIMIT:-120}
download_limit=${APT_DOWNLOAD_LIMIT:-240}
cache=${APT_CACHE_DIR:-}

if [ -n "$cache" ]; then
  mkdir -p "$cache"
  find "$cache" -maxdepth 1 -name '*.deb' -exec sudo cp -t "$archives" {} +
fi

fetch() {
  sudo timeout -k 10 "$update_limit" apt-get -o Acquire::Retries=2 update &&
    sudo timeout -k 10 "$download_limit" apt-get -o Acquire::Retries=2 \
      install -y --no-install-recommends --download-only "$@"
}

fetched=false
for attempt in 1 2 3; do
  if fetch "$@"; then
    fetched=true
    break
  fi
  echo "::warning::Package download attempt $attempt failed or was too slow."
  for list in "$etc/apt-mirrors.txt" "$etc/sources.list"; do
    if [ -f "$list" ]; then sudo sed -i 's/azure\.archive\.ubuntu\.com/archive.ubuntu.com/g' "$list"; fi
  done
done
if [ "$fetched" != true ]; then
  echo "::error::Could not download the packages: $*"
  exit 1
fi

if [ -n "$cache" ]; then
  # Only versions still in the archive, so the cache does not grow.
  sudo apt-get autoclean -y
  rm -f "${cache:?}"/*.deb
  find "$archives" -maxdepth 1 -name '*.deb' -exec cp -t "$cache" {} +
fi

# Not limited in time: stopping dpkg partway would leave a broken system.
sudo apt-get install -y --no-install-recommends "$@"
