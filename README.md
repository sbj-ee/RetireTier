# RetireTier

Local, private retirement scenario planner for Linux and macOS.

RetireTier is also called RT, a short name for everyday conversation.

RetireTier models Roth conversions, Medicare IRMAA tiers (with the two-year
lookback shown per spouse), federal and Wisconsin income tax, Social Security
claiming, RMDs and QCDs, year by year, with side-by-side scenarios.

- **Local only.** No cloud, no bank linking, no telemetry.
- **Encrypted plans & privacy controls.** Optional passphrase-encrypted `.rtplan` files (`libsodium`: Argon2id + XChaCha20-Poly1305), memory hygiene, desktop auto-lock, offline-by-default network switches, encrypted-only exports/backups, and optional opt-in OS keychain unlock (see [docs/encryption.md](docs/encryption.md)).
- **Rules as data.** Every tax and Medicare value lives in a dated, versioned
  rules file with its official source cited (see [rules/](rules/README.md)).
- **Explainable.** Every number can be traced to the rules and sources used.

> **Status:** 0.34.0, early development: the calculation library and its
> tests, a command-line tool, and a desktop app (Qt 6).
>
> **Not tax, legal or investment advice.** RetireTier produces planning
> estimates only.

## What 0.34.0 contains

- retiretier-core: a Qt-free C++20 library.
  - Integer-cent money and exact decimal rates (no floating point).
  - A rules loader that rejects any value without a source.
  - Federal bracket tax, the IRS Tax Table method, and standard deduction, for all five filing statuses including qualifying surviving spouse.
  - The 2025-2028 senior deduction ($6,000 per person 65+, phased out by MAGI).
  - Medicare start month and per-spouse Part B and Part D IRMAA with the two-year lookback (three-year fallback).
  - RMD applicable age, first year, required beginning date, and Uniform Lifetime amounts.
  - Taxable Social Security (Pub. 915 Worksheet 1).
  - Federal tax for a whole household year: income, taxable Social Security, AGI, deductions, tax (0/15/20% on qualified dividends and long-term gains), capital losses (the $3,000 limit and carryovers), the alternative minimum tax (Form 6251), the net investment income tax, and IRMAA MAGI (`retiretier-cli household`).
  - Federal itemizing (Schedule A, 2026 form), taken when it beats the standard deduction plus the line 12f charitable deduction: medical expenses over 7.5% of AGI (counting the Medicare and Marketplace premiums the plan figures), state and local taxes within the SALT limit, mortgage interest, gifts to charity within 60% of AGI less the 0.5% floor, with 5-year carryovers, and the IRC 68 limitation.
  - Wisconsin tax for full-year residents: Social Security exemption, the 67+ retirement income subtraction, the medical care insurance subtraction, Schedule WD (the 30% long-term capital gain exclusion, the loss limit and Wisconsin's own carryovers), sliding-scale standard deduction, exemptions, and the school property tax, itemized deduction and refundable homestead credits (weighed each year against the 67+ subtraction, which bars them), with gifts to charity under the IRC Wisconsin adopts (50% of AGI, its own carryovers), its own mortgage interest, and its IRC 68 limitation (waived in a year that owes federal AMT). Other Wisconsin credits are not modeled.
  - Multi-year plans (`retiretier-cli plan`): RMDs, QCDs, Social Security, Roth conversion strategies (fixed, or fill a bracket within an IRMAA tier), spending paid from a cash account or named cash buckets, a brokerage account or named brokerage buckets (ordinary, state-exempt Treasury, federal tax-exempt municipal, federal-deferred Series I savings bonds (`i_bond`), and taxable equity with per-bucket withdrawal priority and optional ring-fencing (`exclude_from_withdrawals`), dividends, gains and losses at average cost or by tax lot (fifo, hifo) with short-term lots, tax-loss harvesting and tax-gain harvesting in the 0% bracket, with carryovers, step-up at death) and grossed-up IRA withdrawals in a chosen order (optionally held under a bracket, IRMAA tier or the premium tax credit line, with Roth paying the rest), a spouse's death and survivor filing, federal and Wisconsin tax and IRMAA each year, balances, and each person's traditional and Roth balances; `conversions.source` chooses whose traditional account conversions come from; optional lump-sum pension rollovers (`pension_lump_sum`, with optional pre-rollover `crediting_rate` and `as_of_year`), per-account expected returns (`traditional_return`, `roth_return`), working-year employee FICA payroll taxes (OASDI, Medicare, Additional Medicare), and Wisconsin's married-couple credit. See [docs/plan-format.md](docs/plan-format.md).
  - The federal estate tax each year-end (the IRC 2001(c) rate schedule, the unified credit, a spouse's unused exclusion), with deductions for debts, expenses and charity, and lifetime taxable gifts, including gift events in the plan over the annual exclusion; the after-tax estate to heirs subtracts it, and heirs deduct the part due to traditional balances (IRC 691(c)).
  - Strategy comparison (`retiretier-cli compare`): a plan and its variants side by side, or plans from different files, with an after-tax ending value.
  - Find my best plan (`retiretier-cli best`): Social Security ages, conversions and withdrawals searched together, with what to do in plain words and a summary to take to an accountant. See [docs/best-plan.md](docs/best-plan.md).
  - Strategy search (`retiretier-cli search`): every combination of conversion fill rate and window (until Social Security, before Medicare, until RMDs...), IRMAA and premium-tax-credit caps, withdrawal limits and withdrawal order, ranked, with where the plan as written stands. See [docs/strategy-search.md](docs/strategy-search.md).
  - Start-year dollars: `--real` on `plan`, `compare` and `claiming`, and a toggle in the report, take inflation out of every figure, so years and horizons compare fairly.
  - Rule freshness and explanations (`retiretier/citations.hpp`): an offline rule-freshness check lists the loaded rule packs (jurisdiction, rule years, status, last verification date) and raises non-fatal stale-rule warnings when a plan starts past the latest published rule year, a pack's latest year is older than the current calendar year, a rule year is pending or the pack is only partial/provisional, the latest verification date is over 18 months old, or a citation is marked stale or superseded. `retiretier-cli plan` and `compare` print these warnings on stderr and add `rule_freshness` metadata to `--json`, leaving `--csv` output unchanged. A citation catalog built from the rules files, and step-by-step explanations of calculated numbers with that year's figures, the rule year used, and official citations.
  - CLI output: `retiretier-cli plan` adds a MAGI and IRMAA by year block (IRMAA MAGI, tier, lookback year, surcharge) and the peak IRMAA tier; `plan` and `compare` can write `--json` or `--csv`, and `--real-base-year YYYY` shows real dollars of any chosen year. `compare --real` uses one base year (the earliest start year) for every plan. [docs/plan-format.md](docs/plan-format.md) also lists the supported subset and current limitations.
  - Stress tests (`retiretier-cli stress`): the plan and its variants on every historical return sequence since 1928, or on bootstrap samples, with the share of runs that stay funded and the range of after-tax outcomes, on assumed or historical inflation, with one stock and bond mix or each account's own, after yearly fees if you give them, and with spending guardrails that cut spending after bad markets and raise it after good ones. See [docs/stress-test.md](docs/stress-test.md).
  - Marketplace health insurance before Medicare and the premium tax credit, as on Form 8962 (the 400% cliff is back from 2026), with Roth conversions that can stop at a share of the poverty line. See [docs/aca.md](docs/aca.md).
  - Social Security from a PIA and a claiming age: early reduction, delayed retirement credits, spouse's and survivor benefits (reduced before survivor full retirement age; with annual amounts too, including a deceased who claimed early or hadn't claimed), and the earnings test for wages before full retirement age (with the grace year and the recalculation at full retirement age), month by month from 20 CFR 404. `retiretier-cli claiming` compares every combination of claiming ages, and for a survivor their own age against the age they start the survivor benefit. See [docs/social-security.md](docs/social-security.md).
  - An HTML report (`retiretier-cli report`): one self-contained page with the summary, strategies compared, the stress test and the plan year by year, as charts and tables. It loads nothing from the network. See [docs/report.md](docs/report.md).
  - Rules for any future year: published values carried or indexed forward by scenario growth assumptions with statutory rounding, every projected value flagged and explained (see [rules/](rules/README.md#future-years-indexing)).
  - A per-calculation trace of every rule a result used.
- A desktop app (Qt 6): makes a new plan from a short form, keeps your plans in one folder and lists them in My Plans, keeps dated snapshots and notes, has a checklist of what a plan needs and a built-in user guide and glossary, opens a plan file, edits its plan, people, income, brokerage, and scenario variants in a tabbed panel (any variant can become the base plan), shows the summary, annotated charts (balances & tax, MAGI vs. IRMAA brackets, and scenario comparison with milestone callouts and PNG export), every year, the strategies compared, the best plan it can find with a summary for an accountant, Social Security claiming ages compared, a strategy search and a stress test on market history (whose settings can be saved with the plan), nominal or in start-year dollars, exports a PDF report sized for printing, and runs the plan again each time the file is saved. See [docs/desktop.md](docs/desktop.md). The status bar shows the active rule years (for example `Rules: US 2026–2027 · WI 2026`, marked `(newer year pending)` or `(stale)` when there are warnings) and a stale-rule banner appears in the status bar. A **References** tab lists the loaded rule packs and every official citation in the rules folder, with search and jurisdiction/topic filters. Clicking a calculated cell in **Year by year**, or an **Explain…** button beside a Summary figure, opens the calculation breakdown and its official citations, with a jump to that citation in **References**.
- Rules: 2027 federal / IRMAA / Social Security / RMD, 2025 rate schedules, and Wisconsin 2026 (2027 is pending and falls back to 2026, flagged stale).
- Tests: unit tests, a constructed staggered-Medicare couple, and real-world published cases in [tests/golden/real_world](tests/golden/real_world/README.md).

## Build

Requires CMake 3.21, `libsodium` (`libsodium-dev` on Debian/Ubuntu, `brew install libsodium` on macOS)+, a C++20 compiler (GCC 12+, Clang 15+ / Apple Clang) and Ninja. Dependencies (nlohmann/json, Catch2) are fetched from pinned, SHA-256-verified release archives at configure time.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
./build/cli/retiretier-cli tax rules/us-federal/2027.json mfj 150000
./build/cli/retiretier-cli household rules tests/golden/household/example-household.json
```

The desktop app needs Qt 6.2 or later (on Debian or Ubuntu: `qt6-base-dev`):

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DRETIRETIER_BUILD_QT=ON
cmake --build build
./build/app/retiretier docs/example-aca.json
```

It opens a plan file and runs it again each time the file is saved. See [docs/desktop.md](docs/desktop.md).

## Install

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETIRETIER_BUILD_QT=ON -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build build
cmake --install build
```

This installs, under the prefix:

| Path | What |
|---|---|
| `bin/retiretier-cli`, `bin/retiretier` | The CLI, and the desktop app (with `-DRETIRETIER_BUILD_QT=ON`) |
| `share/retiretier/rules/` | The tax rules; the app finds them here on its own |
| `share/retiretier/data/returns/us-annual.json` | Market history for stress tests |
| `share/applications/retiretier.desktop`, `share/icons/hicolor/scalable/apps/retiretier.svg` | Launcher entry and icon |
| `share/doc/retiretier/` | README, changelog, license, and `docs/` with the example plans |

With `~/.local` as the prefix, RetireTier shows up in the desktop's app list (log out and in if it does not appear at once), and `~/.local/bin` is usually on the `PATH`:

```sh
retiretier-cli plan ~/.local/share/retiretier/rules ~/.local/share/doc/retiretier/docs/example-plan.json
retiretier ~/.local/share/doc/retiretier/docs/example-aca.json
```

A test (`install:smoke`) installs each build into a scratch folder and runs the installed programs from there.

### Downloads and verifying a release

Each [release](https://github.com/sbj-ee/RetireTier/releases) from `v0.13.0` on has signed packages:

- `retiretier-<version>-Linux-amd64.deb`: the CLI and the desktop app for Debian or Ubuntu (x86-64). The app needs Qt 6.2 or later from the system: `libqt6widgets6` (`libqt6widgets6t64` on newer releases) and `qt6-qpa-plugins`. Install it with `sudo apt install ./retiretier-<version>-Linux-amd64.deb`.
- `retiretier-<version>-Darwin-arm64.dmg`: the desktop app for Apple silicon Macs. Starting with 0.33.2, the DMG and `RetireTier.app` are signed with an Apple Developer ID certificate and notarized by Apple. Open the verified DMG and drag `RetireTier.app` to Applications; the app opens normally. Earlier releases are ad-hoc signed and not notarized.
- `SHA256SUMS` and `SHA256SUMS.minisig`: the checksums of the packages and their minisign signature.

Verify a download before installing it. Check the minisign signature on `SHA256SUMS` with the RetireTier release public key (the same key compiled into the app, see [docs/releasing.md](docs/releasing.md)), then check the package checksums:

```sh
minisign -Vm SHA256SUMS -P RWSWHv7FLAk/ncw/pUmD3WZxk4VCcwMQaXI0z9PGs2neR9WnlxaHeg88
sha256sum -c --ignore-missing SHA256SUMS
```

Also check that the signed trusted comment printed by `minisign` names the version you downloaded (`RetireTier v<version> SHA256SUMS`), so an older signed release cannot be passed off as a newer one. The desktop app's Help > Check for Updates does these checks itself. The startup update check is RetireTier's only automatic network access. A few seconds after launch, and at most once a day, it contacts the GitHub releases API for sbj-ee/RetireTier. It is on by default. Turn it off by clearing Check for updates at startup in File > Privacy Preferences. Clearing Allow app update checks also stops Help > Check for Updates. Tax-rule update checks stay off unless you turn them on. Nothing else uses the network, and plan data is never sent.

### Releasing

Push a tag `vX.Y.Z` on main whose version matches `CMakeLists.txt` and has a section in the changelog. The release workflow builds and tests each archive, signs and notarizes the macOS app and DMG, runs it unpacked, and attaches it to the GitHub release, creating the release from that changelog section if there isn't one yet. To rebuild the archives for an existing tag, run the workflow by hand with that tag.

### Apple Developer ID signing (maintainers)

Add the six secrets below under **Settings > Secrets and variables > Actions >
Repository secrets** before pushing a release tag. They are repository secrets,
not environment secrets. Every run of the Release workflow, including a manual
dry run, requires all six. If any one is missing, the workflow fails before
building and names the missing secrets; it never publishes a macOS release
unless it is Developer ID signed and notarized. A signing, notarization,
stapling, or Gatekeeper check failure also fails the release. Normal pull
request and push CI does not need these secrets. The separate minisign secrets
stay where they are (see [docs/releasing.md](docs/releasing.md)).

| Secret | Format |
| --- | --- |
| `MACOS_CERT_P12_BASE64` | Base64 of a Developer ID Application certificate and its private key, exported as a `.p12` file |
| `MACOS_CERT_PASSWORD` | The password chosen when exporting that `.p12` file |
| `APPLE_TEAM_ID` | The 10-character Apple Developer Team ID |
| `ASC_KEY_ID` | The App Store Connect API key ID |
| `ASC_ISSUER_ID` | The App Store Connect issuer ID (a UUID) |
| `ASC_KEY_P8_BASE64` | Base64 of the downloaded `AuthKey_XXXX.p8` file |

To create them:

1. In the Apple Developer account, create a **Developer ID Application**
   certificate if you do not already have one, and install it in the login
   keychain.
2. In Keychain Access, open **login**, select **My Certificates**, expand the
   Developer ID Application certificate so its private key is included, and
   export it as a `.p12` file with a password. That password is
   `MACOS_CERT_PASSWORD`.
3. Encode the `.p12` file and copy the result:

   ```sh
   base64 -i cert.p12 | pbcopy
   ```

   Save it as `MACOS_CERT_P12_BASE64`.
4. The Team ID is shown under Membership details in the Apple Developer
   account. Save it as `APPLE_TEAM_ID`.
5. In App Store Connect, open **Users and Access > Integrations > App Store
   Connect API**, and create a key with the **Developer** role. Download the
   `AuthKey_XXXX.p8` file. Apple lets you download it only once. The key ID is
   `ASC_KEY_ID`, and the issuer ID on that page is `ASC_ISSUER_ID`.
6. Encode the `.p8` file and save it as `ASC_KEY_P8_BASE64`:

   ```sh
   base64 -i AuthKey_XXXX.p8 | pbcopy
   ```

The workflow imports the certificate into a temporary keychain, signs the
bundled libraries, Qt plugins, frameworks, the bundled command-line tool, and
the app inside-out with the hardened runtime and no additional entitlements,
signs the DMG, submits the app and the DMG to Apple's notary service, staples
the tickets, and checks the result with `stapler` and `spctl` before
publishing. It then deletes the temporary keychain and the decoded key files.
The minisign signature on `SHA256SUMS` is unchanged, and the checksums are
computed after stapling, so they match the published DMG.

## License

MIT. See [LICENSE](LICENSE).
