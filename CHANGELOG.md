# Changelog

All notable changes to this project are documented in this file.
The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added

- Release archives: pushing a tag `vX.Y.Z` builds, tests and packages `cmake --install` for Linux x86_64 (CLI and desktop app) and macOS arm64 (CLI), runs each from the unpacked archive, and attaches them with `SHA256SUMS` to the GitHub release, creating it from the changelog section if needed (.github/workflows/release.yml). It checks that the tag matches the CMake version. Run by hand with a tag, it rebuilds the archives for that release.

### Changed

- CI, to save runner minutes: pull requests run the Linux and Qt builds only; macOS and the ASan + UBSan build run on pushes to main and by hand. Changes only to Markdown files or to the release workflow skip CI.
- README: notes that RetireTier is also called RT, a short name for everyday conversation.
- Release archives are built without `-Werror`: GCC 12 at `-O3` gives false `-Wrestrict` warnings inside `std::string` (GCC bug 105329). CI still fails on any warning.

## [0.2.0] - 2026-12-16

### Added

- Install: `cmake --install` puts `retiretier-cli` and the desktop app in `bin/`, the rules and market history in `share/retiretier/` (where the app finds them on its own, next to `bin/` or under the install prefix), a desktop launcher entry and icon, and the README, changelog, license and docs with the example plans in `share/doc/retiretier/`. A new `install:smoke` test installs each build into a scratch folder and runs the installed CLI (a plan and a stress test) and the app's `--version` from there. See the README's Install section.
- Desktop app: the Edit plan panel has a **Wisconsin credits** section (property tax, rent and whether it includes heat, medical expenses, mortgage interest, gifts to charity, growth). Amounts given by year show as such and stay as written. An empty `wisconsin_credits` object now means no credits, so clearing them all lets the state be removed.
- Wisconsin credits: the school property tax credit (s. 71.07(9): 12% of property taxes or rent counted as property taxes, at most $300, $150 married filing separately, figured as DOR's tables do) and the itemized deduction credit (s. 71.07(5), Schedule 1: 5% of medical expenses above 7.5% of AGI, mortgage interest and gifts to charity over the Wisconsin standard deduction), not more than the tax. Since claiming the 67+ retirement subtraction bars every credit (s. 71.05(6)(b)54m.d.), each year is figured both ways and the lower tax is kept; the notes say which. Plans take a `wisconsin_credits` object (property tax, rent, medical expenses, mortgage interest, gifts; one figure grown each year, or amounts by year); `retiretier-cli household` takes `wisconsin_credits` too and shows Schedule 1, the credits and the choice. New 2026 rules with references to the statutes and the 2026 Form 1 and Schedule SB instructions (SHA-256 recorded). A real-world fixture checks all 353 credits in DOR's 2026 Renter's and Homeowner's tables.
- Desktop app: a **Stress test** tab runs every plan in the file on US market history (`retiretier-cli stress`): every historical window, or years drawn at random with a run count and seed, at a chosen stock share, on the plan's inflation. A range chart shows each plan's ending value after tax in start-year dollars (10th to 90th percentile, 25th to 75th, median; figures on hover), and a sortable table adds the share of runs funded (with the runs that fell short), median lifetime tax, the worst run and how often each plan beats the base. It runs in the background and again on each save while on; a plan the test cannot take says why on the tab while the plans still run. Tests check the figures against docs/stress-test.md.
- Desktop app: an **Edit plan** panel (Ctrl+E) for the fields most often changed: years, filing status, state, returns, inflation, spending and cash, withdrawal order, the Roth conversion strategy and its window and caps, and each person's birth date, balances, Social Security, Part D coverage and death date. A change is saved when you leave the field, only if the whole plan (variants included) still reads, and the plan runs again. Only the changed value's text is rewritten: layout, key order and everything the panel doesn't show stay as written. Undo and redo restore the file exactly. Saves from other editors show in the panel.
- Core: `JsonText` edits a JSON document's text in place (set, add, remove a value) and checks each edit by parsing the result against the expected document.

- Desktop app: a **Charts** tab (balances by account and tax each year as stacked bars, in the report's colors, light or dark with the desktop, with the figures on hover) and a **Strategy search** tab (the search of `retiretier-cli search`, run in the background on request and again on each save, ranked, with the plan as written in bold, nominal or in start-year dollars). The charts are drawn by the app, so no Qt module is needed beyond Widgets. Tests check the charts' figures, colors and hover, and the search's results, against the engine.

- Desktop app, first milestone: `retiretier [plan.json] [--rules DIR]` (built with `-DRETIRETIER_BUILD_QT=ON`, Qt 6.2 or later) opens a plan file and shows a summary (ending value, lifetime tax, whether spending is funded, ending balances), every year in a sortable table with the CLI's columns, and the plan's variants compared. It switches between nominal and start-year dollars and between variants, runs the plans off the window's thread, and runs them again each time the file is saved, including by editors that save by renaming. A file that will not run shows its error above the last results that did. The app's figures are checked in the tests against the engine's; a new CI job builds and tests it with Ubuntu 22.04's Qt 6.2. No editing yet. See docs/desktop.md.

- Strategy search tries conversion windows as well as fill rates: the plan's own years, until Social Security, before Medicare, until RMDs and after Marketplace coverage, from the plan's milestones (the earlier person's in a joint plan), or given years (`--windows plan,ss,2027-2030`). Windows that repeat another's years are skipped. docs/example-aca.json now tries 182 combinations (43 different results, about half a second); the best is unchanged, and filling 10% until Social Security comes within $1,935 of it with the least tax of the leaders.

- Part D IRMAA. Each person on Medicare now pays the Part D income-related add-on as well as Part B's, from new `irmaa.partd.tiers.*` tables in the 2026 and 2027 federal rules (CMS fact sheets; the thresholds match Part B's, and the engine refuses tables whose tiers disagree). Later years are projected with a new growth index, `rules_growth.part_d_premium` (`--part-d`), since Part D's add-ons follow the Part D base premium, not Part B's. A person without drug coverage sets `medicare_part_d: false`. Years report the Part D share (`irmaa_part_d`). IRMAA rises in plans with a tier above 0: the Wisconsin couple's 2027 by $369.60, the survivor case's 2027 by $184.80 (with the larger withdrawal it needs), both matching the independent references.

- Strategy search: `retiretier-cli search` runs a plan with every combination of conversion fill rate, IRMAA tier cap, premium-tax-credit cap, withdrawal limits and withdrawal order (50 for docs/example-aca.json, in under a second), ranks them by the after-tax value at the end (in start-year dollars), merges combinations with identical results, and shows where the plan as written ranks. `--fill-rates`, `--irmaa`, `--aca`, `--limit-withdrawals` and `--orders` choose what to try. `report --search` adds a Strategy search section. Every result is checked in the tests against an ordinary run of the same settings. See docs/strategy-search.md.

- Start-year dollars. `--real` on `plan`, `compare` and `claiming` shows every figure with inflation taken out: an amount paid in year Y is divided by (1 + inflation)^(Y − start year), a balance at the end of Y once more. The report gets a **Nominal / 2026 dollars** toggle (kept in the address as `&real=1`) covering the summary, comparisons, claiming grid and year-by-year figures. A plan's new `inflation` field sets the rate (default: `rules_growth.cpi_u`); `--real` warns when it is zero. docs/example-aca.json and docs/example-claiming.json set it to 2.5%, their spending growth. Checked against exact fractions to the cent.

- Plans: `withdrawal_limits` (`max_bracket_rate`, `max_irmaa_tier`, `max_aca_income_percent`) keeps the income from spending withdrawals and brokerage sales under a line. Past it, Roth pays; only when Roth runs out do withdrawals go past the limit. Each year reports the limit that held (`withdrawal_limited_by`), the Roth spent because of it (`roth_for_limit`) and whether Roth ran out, with notes. In docs/example-aca.json, limiting spending withdrawals as well as conversions keeps the premium tax credit through 2033 and ends $164,462 ahead after tax. A Roth withdrawal before 59 1/2 is now noted (treated as tax-free; early-withdrawal tax and penalty are not modeled).

- Marketplace health insurance before Medicare and the premium tax credit (retiretier/aca.hpp). Plans take each person's benchmark and actual monthly premiums (`marketplace_benchmark_premium`, `marketplace_premium`), `marketplace_from` and `health_premium_growth`. Premiums follow the federal default age curve. Coverage ends when Medicare starts, or at death. The credit is computed each year as on Form 8962: household income (AGI + tax-exempt interest + untaxed Social Security), the poverty line, the percentage with fractions dropped, eligibility from 100% to 400%, the applicable figure linear within each band, the contributions, and the annual or monthly method. Premiums less the credit are paid from cash. `conversions.max_aca_income_percent` stops bracket-filling conversions at a share of the poverty line. `plan`, `compare` and `report` show the credit and net premiums. New rules aca.poverty_line.*, aca.applicable_percentage, aca.household_income_percent and aca.age_rating_curve for 2026 and 2027, cited to Rev. Procs. 2025-25 and 2026-26, the HHS poverty guidelines, 26 CFR 1.36B-1 to -3, the draft 2026 Form 8962 instructions and CMS's age curves (SHA-256 recorded). Guide: docs/aca.md; example: docs/example-aca.json.
- Golden case aca-ptc-2026: seven households checked year by year against an independent calculation. Unit tests reproduce Form 8962's Table 2 (every row was checked against the method).

- Social Security from a PIA (retiretier/ss_benefits.hpp). Plans take `social_security_pia`, `social_security_claim_age` and `survivor_benefit_age` instead of a fixed annual amount, and work out each month's benefit: entitlement (62 throughout the month, 404.311), the early-claiming reduction (404.410, rounded up to the dime), delayed retirement credits (404.313, from the next January in the year of filing), the spouse's benefit (only the excess over one's own PIA, 404.411(d)), and the survivor benefit (credits to the month of death, the 82.5% limit of 404.338(c) and POMS RS 00615.320, reduction from 60). COLAs round the PIA down to the dime and benefits down to the dollar; a calendar year receives December through November. Each plan year reports `social_security_monthly`, and notes say when each benefit starts. New rules ss.full_retirement_age, ss.survivor_full_retirement_age, ss.earliest_age.*, ss.age_reduction, ss.delayed_retirement_credit, ss.spouse_benefit_share and ss.survivor_limit_share, cited to the eCFR (SHA-256 recorded). Guide: docs/social-security.md.
- `retiretier-cli claiming` (retiretier/claiming.hpp): the plan run for every combination of claiming ages, measured at chosen horizons, with the best and the plan's choice marked. `report --claiming` adds the grid to the HTML report. Example: docs/example-claiming.json.
- Golden case ss-claiming-2026: eight households (early and late claims, spouse's benefits, survivor benefits with and without the limit, a delayed survivor claim, someone already claiming), checked year by year against an independent calculation written from the regulations with exact fractions. Unit tests reproduce the worked examples in 404.410(a)-(c), 404.313 and RS 00615.320.

- `retiretier-cli report`: one self-contained HTML page per plan file. It has a summary, the strategies compared, an optional stress test (`--returns`) and the plan year by year (balances by account, tax by year, every figure and the year's notes). Charts have hover and keyboard readouts, a table view and light and dark modes, and work at phone width. The page loads nothing from anywhere; its Content-Security-Policy forbids it. See docs/report.md.
- `report_data()` and `report_html()` in the core library. `summarize_stress()` holds the stress-test summary (funded share, percentiles, median tax, worst run, runs above the first plan) that `stress` and `report` now share; `stress` output is unchanged.

- Capital losses. Federal (federal_household_tax): short- and long-term results net with last year's carryovers. A net loss is allowed up to $3,000 ($1,500 married filing separately, IRC 1211(b)), and that deduction reduces net investment income (Reg. 1.1411-4(d)(3) Example 1). The 0/15/20% rates apply to the smaller of the net long-term gain and the net gain. Next year's carryovers come from the Capital Loss Carryover Worksheet (IRC 1212(b)). New HouseholdIncome fields: capital loss carryovers in (federal and Wisconsin). New HouseholdTax fields: Schedule D lines 7, 15 and 16, Form 1040 line 7, and carryovers out. Rules fed.capital_loss_limit.* (statutory, not indexed; IRC 1211(b), 2025 Schedule D instructions).
- Wisconsin Schedule WD: the 30% exclusion now applies to the smaller of the net long-term gain and the net gain. A net loss is allowed up to the smallest of $3,000 ($1,500 married filing separately) and Wisconsin ordinary income, and Wisconsin keeps its own carryovers (Part V). The difference from federal line 7 is reported as the Part IV adjustment. Rules wi.capital_loss_limit.* are cited to DOR's 2025 Schedule WD and its instructions (SHA-256 recorded).
- Plans: brokerage sales below basis realize long-term losses that are deducted and carried forward. `capital_loss_carryover` sets the carryovers into the first year, and each year reports realized_gain (negative for a loss) and the carryovers out. After a death the survivor keeps half, because the account is joint (IRS Pub. 550). The plan table shows gain/loss and the carryover; `retiretier-cli household` shows the Schedule D and WD steps.
- Golden cases capital-losses-2026 (eight household scenarios) and brokerage-losses-2026-2028 (a plan selling at a loss every year). Both were checked against an independent calculation written from IRC 1211(b), 1212(b) and 1(h) rather than the worksheets.

- Stress tests (retiretier/stress.hpp, `retiretier-cli stress`): a plan and its variants on historical return sequences. Historical mode uses every window of the plan's length; bootstrap mode draws N runs of years with replacement, from a seeded std::mt19937_64 mapped without <random>'s distributions, so the runs are reproducible across platforms. Each year's stock, bond and bill returns are made real against that year's CPI and put on an assumed inflation rate, with a stock/bond mix rebalanced yearly. Reports the share of runs fully funded, 10th/50th/90th percentile ending after-tax value in start-year dollars, median lifetime tax, the worst run, and how often each variant beats the base plan; `--show RUN` prints one run year by year. Runs use all cores. Guide: docs/stress-test.md; example: docs/example-stress.json.
- data/returns/us-annual.json: US annual returns and CPI inflation for 1928-2025 (S&P 500 with dividends, 10-year Treasury, 3-month T-bill) from Aswath Damodaran's histretSP.xls (updated 2026-01-01), with its SHA-256; tools/import_damodaran_returns.py rebuilds it and cross-checks the sheet's own real returns.
- Plans: `returns_by_year` (engine only, not JSON) replaces the fixed returns in given years; each PlanYear reports its investment_return. A negative cash return shrinks the cash account and is not taxable interest.
- `RulesCache` (retiretier/projection.hpp): resolved rule sets kept for reuse and shared between threads; `run_plan` has an overload that takes one. A stress test shares one cache across all its runs, so each rules file is read and projected once rather than once per run: on docs/example-stress.json each 30-year run takes about 5 ms instead of 60 ms (Release, one thread).
- Golden case stress-brokerage-2026-2028: five historical windows and three bootstrap runs, with returns, draws and results checked against an independent calculation (exact fractions; MT19937-64 written from the published algorithm).

- Investment income in federal_household_tax: ordinary and qualified dividends and net long-term and short-term gains. Regular tax follows the Qualified Dividends and Capital Gain Tax Worksheet (0/15/20%); the net investment income tax (3.8%, IRC 1411) is reported separately (HouseholdTax::niit, total_federal_tax()). Rules fed.capital_gains.* (2026 Rev. Proc. 2025-32 sec. 4.03; 2027 Rev. Proc. 2026-35 sec. 3.03; indexed by chained CPI-U, down to $50, IRC 1(j)(5)(C)) and niit.* (statutory, not indexed).
- Wisconsin: the 30% long-term capital gain subtraction, s. 71.05(6)(b)9. (rule wi.capital_gain_exclusion.rate).
- Plans: a brokerage account (`brokerage`): dividends paid in cash, sales with average-cost basis and long-term gain, basis step-up at a death (half, full or none, required with a death_date), and `withdrawal_order` (brokerage_first or traditional_first). Bracket-filling conversions now fill ordinary taxable income, with qualified dividends and gains stacked above. `ending_capital_gains_tax_rate` values the account after tax in comparisons. Example: docs/example-brokerage.json.
- Golden case investment-income-2026 (four household scenarios) and golden plan brokerage-2026-2028, both checked against an independent calculation that stacks gains by band rather than following the worksheet.

- Plans: a spouse's death (`death_date`): joint return in the year of death, IRMAA through the month of death, then survivor filing (single, or qualifying surviving spouse for two years), both accounts held by the survivor, and the larger Social Security benefit.
- Plans: spending and a cash account. Each year funds spending, taxes and IRMAA from income, the cash account, then the smallest grossed-up traditional withdrawal, then Roth; surpluses go to cash; shortfalls are reported as unfunded.
- Plans: qualified charitable distributions, with the 70½ age test and the annual limit, counted toward RMDs. Rules qcd.annual_limit (2026 $111,000, IRS Notice 2025-67; 2027 $114,000, Notice 2026-66; indexed by chained CPI-U, nearest $1,000, IRC 408(d)(8)(G)) and qcd.minimum_age.
- `retiretier-cli compare`: a plan and its variants (JSON merge patches) side by side, with an after-tax ending value. Example: docs/example-compare.json.
- Golden plan survivor-spending-2026-2028, checked against an independent reference calculation.

- Multi-year plans (retiretier/plan.hpp, `retiretier-cli plan`): year by year, rules (published or projected), RMDs, planned withdrawals, Social Security with the published COLA or an assumed one, Roth conversions (fixed amounts, or fill a federal bracket with an optional IRMAA tier ceiling two years on), federal and Wisconsin tax, IRMAA from the plan's own MAGI two years back (unknown, not zero, when no MAGI is on record), and account balances. Each year says which limit stopped a bracket-filling conversion. Format: docs/plan-format.md.
- us-federal/2026.json: the statutory RMD rules (applicable age, Uniform Lifetime Table), so plans can start in 2026.
- Golden plan wisconsin-couple-2026-2028: three years checked line by line against an independent reference calculation.

- Wisconsin income tax for full-year residents (retiretier/wisconsin_tax.hpp): Wisconsin income from federal AGI (+ federally tax-exempt bond interest Wisconsin taxes, - taxable Social Security, - U.S. government interest, - the 67+ retirement subtraction of up to $24,000 / $48,000 joint under s. 71.05(6)(b)54m.), the 2026 sliding-scale standard deduction, $700 + $250 (65+) exemptions, and the rate schedules. Claiming the subtraction is reported as barring all Wisconsin credits. Roth conversions count toward the subtraction by the statute's plain reading, switchable to the conservative reading (WisconsinOptions, --wi-exclude-conversions).
- us-wi/2026.json: standard deduction tables, exemptions and retirement subtraction rules, cited to the 2026 Form 1-ES instructions, 2025 Wis. Act 15 s. 220 and DOR Pub. 126 (1/26).
- HouseholdIncome: us_government_interest and tax_exempt_interest_wi_exempt (parts of the existing interest amounts).
- retiretier-cli household prints Wisconsin alongside federal.
- Golden case wisconsin-2026-mfj: five scenarios (conversion or not, both or one spouse 67+, conversion counted or not), expected values computed independently of the engine.

- federal_household_tax (retiretier/household_tax.hpp): one household year from income to federal tax, as on Form 1040: ordinary income (QCDs excluded), taxable Social Security, AGI, standard (65+/blind) or itemized deduction, senior deduction, taxable income, tax, and the IRMAA MAGI that sets the tier two years later (irmaa_record()). Not yet: preferential capital-gain/qualified-dividend rates, credits, AMT, NIIT, QCD limit and age test, IRA basis, state tax.
- retiretier-cli household <rules-dir> <household.json> [rate flags]: prints every step and the rules used, for any year (projected years included).
- Golden case roth-conversion-2027-mfj: a 66/66 joint couple at four conversion/QCD levels, worked by hand (shows a 30,000 conversion costing 17.7% in the 12% bracket because of Social Security inclusion, and the senior-deduction phase-out).
- us-federal/2026.json now carries the statutory Social Security taxation rules (IRC 86; Pub. 915 (2026)), so 2026 households can be computed.

- Qualifying surviving spouse filing status ("qss"): joint brackets and standard deduction, the married additional amount, the individual Social Security and IRMAA columns. Wisconsin has no such status, so qss there is an error naming the choices.
- Temporary senior deduction, IRC 151(d)(5)(C) (P.L. 119-21 sec. 70103), 2025-2028: $6,000 per qualified individual, each reduced by 6% of MAGI over $75,000 ($150,000 joint); married filing separately gets $0. Rules in us-federal/2026.json and 2027.json, cited to the enacted text, with effective_through 2028; $0 in projected years after the sunset.
- attained_age_by_year_end: the federal "day before the birthday" age rule.
- The loader rejects a published file that lists a rule after its effective_through year.

- Rules for future years. Every rule now declares indexing: "none" (fixed in law, carried forward), "not_projected" (absent in projected years), or an index spec naming the index (cpi_u, chained_cpi_u, part_b_premium, awi) and the statutory rounding. Rules may set effective_through (a sunset). The schema and loader require and check these fields.
- project_rules / resolve_rules (retiretier/projection.hpp): build the rule set for any year from the latest published one, using ProjectionAssumptions (annual growth rates; all zero = constant dollars, an exact identity). Projected values have kind "projected", keep their references and record their method; lookups of omitted rules say why.
- retiretier-cli resolve <rules-dir> <jurisdiction> <year> [--cpi-u R] [--chained-cpi-u R] [--part-b R] [--awi R].
- The staggered-Medicare household golden test also checks that resolving each premium year in constant dollars gives the same IRMAA results.

### Changed

- Version 0.2.0 (CMake project version).
- Rules: removed ss.full_retirement_age.born_1960_or_later from 2027 (unused; ss.full_retirement_age replaces it).

- HouseholdIncome::long_term_capital_gains and short_term_capital_gains may now be negative (a net loss for the year, before carryovers). Plan `recurring_income` gains must still be non-negative, because they arrive as cash.
- A brokerage sale below basis is now deducted instead of ignored. In the docs/example-brokerage.json bootstrap test (seed 3), the brokerage-first 10th percentile rises by $449, to 779,239.
- Corrected a comment that gave Wisconsin's capital loss limit as $500. DOR's 2024 and 2025 Schedule WD instructions both say $3,000 ($1,500 married, not filing jointly).

- Plan totals and each year's federal tax now include the net investment income tax. In docs/example-compare.json the two fill-22% strategies pay $684 more federal tax over ten years ($114 a year in 2027-2032, when AGI exceeds $250,000 and the $3,000 of interest becomes subject to NIIT).
- The 2027 head-of-household standard deduction ($24,925) was checked against Rev. Proc. 2026-35 sec. 3.15(1): correct as published.

- **Breaking (engine API):** one `Filing` (a `FilingStatus` plus `lived_with_spouse`, meaningful only for married filing separately) replaces `IrmaaFiling` and `SsFiling`. `threshold_column(filing)` gives the shared Social Security / IRMAA column; `FilingStatus` and its helpers moved to retiretier/filing.hpp; `federal_status_key` maps qss to mfj.

- **Breaking (engine API):** calculations take a `Rules` view (an immutable `RuleSet` plus a per-calculation `Trace`) instead of `const RuleSet&`. `RuleSet` no longer records lookups (`uses()` / `clear_uses()` and its `get` / `money` / `decimal` / `integer` / `table` are gone; `find()` is an untraced lookup for tooling), so one loaded rule set can be shared across years, scenarios and threads. `Rules::untraced(set)` makes an explicitly untraced view; a view over a temporary `RuleSet` does not compile.
- Each `RuleUse` now carries the rule's kind, method, effective year, and the jurisdiction, tax year and stale flag of the rule set it came from. A trace keeps each rule once per rule set; `Trace::any_stale()` / `any_projected()` summarize it.
- retiretier-cli tax prints each rule's kind and year, and STALE for fallback values.

- The rules loader now checks the shape of every table the engine reads (rate schedules, IRMAA tiers, RMD applicable age, Uniform Lifetime): missing fields, rates outside 0-1, non-ascending rows and a missing open-ended IRMAA top tier are load-time validation errors.
- RuleSet::load_for_year refuses a file whose jurisdiction or tax_year disagrees with its path, a fallback year that is not earlier, and a fallback that is itself pending. RuleSet exposes status_note.
- Money arithmetic and 128-bit narrowing throw std::overflow_error instead of overflowing.
- Money::parse accepts commas only as thousands separators and rejects internal spaces ("1,2,3" and "1 000" are errors).
- standard_deduction allows at most 2 aged/blind boxes for single and head of household (4 for married statuses).
- CI: added an ASan + UBSan job.

## [0.1.1] - 2026-12-15

### Changed

- Renamed the product from Tierline to RetireTier (decided by Stephen on December 15, 2026). The rename covers the README, security policy, docs, CMake project and options (RETIRETIER_*), targets (retiretier-core, retiretier-cli and the test targets), the header directory (core/include/retiretier, include as retiretier/...), the C++ namespace (retiretier), the generated version header, CI, tests, tools and the rules schema title and id. Older entries below were renamed to match. The logo is unchanged.
- Version 0.1.1 (CMake project version).

## [0.1.0] - 2026-12-15

### Added

- Repository created with license, README, security policy and changelog.
- C++20 / CMake engine scaffold: Qt-free retiretier-core library and retiretier-cli.
- Integer-cent Money and exact Decimal types.
- Rules-as-data JSON schema, loader and validator. A value with no official reference fails to load.
- Rules files: 2027 federal tax, Part B premium and IRMAA tiers, Social Security and RMD rules; 2025 federal rate schedules; Wisconsin 2026 rate schedules; Wisconsin 2027 marked pending (falls back to 2026, flagged stale).
- Federal bracket tax, IRS Tax Table method, standard deduction with additional amounts.
- Medicare start month; per-spouse Part B IRMAA with the two-year lookback and three-year fallback.
- RMD applicable age (1959 reserved), first RMD year, required beginning date, Uniform Lifetime divisor and amount.
- Taxable Social Security per Pub. 915 Worksheet 1.
- Unit tests, a staggered-Medicare joint-couple golden test, and 16 real-world golden fixtures from IRS, CMS, SSA and Wisconsin DOR publications.
- GitHub Actions CI on ubuntu-22.04 and macOS.
- Rules file us-federal/2026.json: 2026 federal rate schedules and standard deductions (Rev. Proc. 2025-32, which incorporates P.L. 119-21), 2026 Part B standard premium and deductible, and 2026 Part B IRMAA tiers (CMS fact sheet). Part D IRMAA is not included yet.
- Real-world golden fixtures for 2026: 24 published base amounts, standard deduction amounts, and the CMS Part B tier table.
- retiretier-cli tax now uses the rate schedule for the rules file's own jurisdiction (federal or Wisconsin); engine helpers bracket_rule_id and income_tax.

### Fixed

- retiretier-cli tax failed on a Wisconsin rules file ("no rule 'fed.brackets.mfj'") because it always used federal brackets.
- Negative taxable income silently produced $0.00. federal_income_tax, state_tax_from_rule, income_tax and the CLI now treat it as an error (std::invalid_argument; the CLI prints a message and exits 1).
- irmaa_for_person returned the same empty result for "not on Medicare" and "no MAGI on record", so a missing MAGI could show as no surcharge. It now returns an IrmaaResult whose status is NotOnMedicare, MissingMagi (with the tax years looked for) or Computed; reading year() unless Computed throws.
