#!/usr/bin/env bash
# Runs a release's macOS job again when no runner took it:
#
#   tools/ci/retry-release-macos.sh RUN_ID
#
# GitHub cancels a job that waits about 15 minutes for a macOS runner, which
# fails the release run before it publishes. That job has no steps. Any
# other failure is a real one, and is left alone. Needs GH_REPO and GH_TOKEN
# (actions: write).
set -euo pipefail

run=${1:?usage: $0 RUN_ID}
tries=${RETRY_TRIES:-8}
pause=${RETRY_PAUSE:-300}  # seconds, before each try
poll=${RETRY_POLL:-30}

state() { gh api "repos/$GH_REPO/actions/runs/$run" --jq '"\(.status) \(.conclusion)"'; }

# "yes" when the macOS build is the one job that did not succeed, and it never started.
only_missed_a_runner() {
  gh api "repos/$GH_REPO/actions/runs/$run/jobs?per_page=100" --jq '
    [.jobs[] | select(.conclusion != "success" and .conclusion != "skipped")]
    | if length == 1 and (.[0].name | startswith("Build macOS")) and (.[0].steps | length) == 0
      then "yes" else "no" end'
}

for ((try = 1; ; try++)); do
  now=$(state)
  if [ "$now" = "completed success" ]; then
    echo "The release run succeeded."
    exit 0
  fi
  if [ "${now%% *}" = completed ]; then
    # A run someone cancelled ends as "cancelled", not "failure".
    if [ "$now" != "completed failure" ] || [ "$(only_missed_a_runner)" != yes ]; then
      echo "Not a missing macOS runner ($now): not trying again."
      exit 0
    fi
    if [ "$try" -gt "$tries" ]; then
      echo "::error::No macOS runner after $tries more tries. Run the failed job again later: gh run rerun $run --failed"
      exit 1
    fi
    echo "No macOS runner took the job. Try $try of $tries, in $pause seconds."
    sleep "$pause"
    gh run rerun "$run" --failed --repo "$GH_REPO"
    sleep "$poll"
  fi
  while now=$(state) && [ "${now%% *}" != completed ]; do sleep "$poll"; done
done
