# Changelog

All notable changes to this project are documented in this file.
The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.34.0] - 2027-01-01

### Added

- **Startup update check, on by default.** A few seconds after launch, RetireTier checks GitHub for a newer release of sbj-ee/RetireTier, at most once a day. File > Privacy Preferences has **Check for updates at startup**, checked by default. This is RetireTier's only automatic network call. Help > Check for Updates still works as before.
- **macOS in-place updates.** After the disk image is downloaded and verified, the updater replaces the installed RetireTier.app and offers Restart Now or Later. The previous copy is kept until the new version starts, and is restored if the new version can't be started. If RetireTier can't replace itself, it opens the disk image for a drag-to-Applications install, as before.


## [0.33.2] - 2026-12-31

### Fixed

- **Release workflow version output.** The release gate now passes the validated version to the macOS signing and checksum steps. Version 0.33.1 was never published because the gate read an output that was never written, leaving the version empty. The signing, checksum, and upload steps now stop with a clear error if the version is empty, and signing checks that the DMG exists first.

### Changed

- This is the first published release with the signed and notarized macOS app and DMG introduced in the 0.33.1 changes below.

## [0.33.1] - 2026-12-31

### Changed

- **Signed and notarized macOS releases.** The macOS app and DMG are signed with an Apple Developer ID certificate and notarized by Apple, and the notarization tickets are stapled, so the app opens normally. A release fails if the Apple signing secrets are missing or any signing or verification step fails. Minisign signing and the updater are unchanged.

## [0.33.0] - 2026-12-26

### Added

- **Save the stress test settings with the plan (desktop app).** **Save with plan** on the Stress test tab keeps the stock share, fees and other settings in the plan file, so they are there when you open the plan again. The command line still uses only the settings you give it. RetireTier 0.32.0 and earlier can't open a plan that has saved settings.

## [0.32.0] - 2026-12-26

### Added

- **Compare plans from different files (desktop app).** **File > Compare Plans…**, or **Compare…** in My Plans, shows two or more plans side by side: what each leaves over the years they share, what each assumes, and what keeps them from being like for like. Encrypted plans can be compared too.
- **Compare plan files on the command line.** `retiretier-cli compare` takes two plan files or more, with `--variants` for their variants, and shows the same comparison. What it prints for one file hasn't changed.
- **Fees in the stress test.** Set the yearly fees your funds and adviser charge with **Fees** on the desktop app's Stress test tab, or `--fees 0.005` for 0.5% on the command line (`stress`, `monte-carlo`, `report`, and `best` with `--returns`). They come out of every return except cash's. The default is no fee, so results don't change until you set one.

## [0.31.0] - 2026-12-25

### Added

- **Claiming ages (desktop app).** A new tab compares every choice of Social Security ages still open in the base plan, as grids. For a survivor, one grid sets the age they claim their own benefit against the age they start the survivor benefit. Another compares both people's claiming ages.
- **Save a claiming choice as a variant (desktop app).** On the Claiming ages tab, choose a box and **Save as a variant** to see it year by year next to your plan. Your plan itself doesn't change, and the variant keeps its own copy of the people.

## [0.30.0] - 2026-12-25

### Added

- **Find my best plan.** Searches Social Security ages, a survivor benefit's start, Roth conversions and withdrawals together, and says in plain words what the best plan found does, how much more it leaves than yours, which part matters most, and how it holds up over other lifetimes and in past markets. In the desktop app it is on the toolbar and can save the result as a variant; on the command line it is `retiretier-cli best`. A saved variant keeps its own copy of the people, so later changes to them in the base plan don't reach it. See docs/best-plan.md.
- **A summary for your accountant**, from Find my best plan: what to do each year, how it compares with your plan, what it assumes and what to ask, to print or save as a PDF.
- **Survivor ages in the claiming comparison.** For a plan with a survivor, `retiretier-cli claiming` and the HTML report's claiming section add a grid of their own claiming age against the age they start the survivor benefit. `--survivor-ages` chooses the ages.

## [0.29.0] - 2026-12-25

### Added

- **User guide and glossary (desktop app).** **Help > User Guide** (F1) and **Help > Glossary** open help that is built into the app and works offline, with a search box.
- **Already widowed.** A plan for one person can have the record of a spouse who died before it starts (`late_spouse`: birth and death dates, PIA, and claiming age), and pays a survivor benefit from `survivor_benefit_age`. Take it before or after your own benefit. In Edit Plan it is on the People tab, under More options. RetireTier 0.28.0 and earlier can't open a plan with a late spouse.

### Changed

- **Edit Plan shows the common fields first (desktop app).** **More options** at the end of a section opens the rest, and its tooltip names them. A rarer field shows by itself when the plan uses it.
- **Amounts and dates in Edit Plan read as people write them (desktop app)**: $900,000 and 09/05/1961, with a calendar to pick a date from. Type them either way; plan files keep the same values.
- **Year by year keeps the year in view (desktop app)** when the table scrolls sideways, and leaves out columns with nothing in any year. A line above the table names them, with a link to show them.
- **Strategy search and Stress test start with a Run button (desktop app)** and a short explanation. Once run, they run again on each save until you turn that off.

### Fixed

- **The earnings test counts a survivor benefit taken before one's own.** Wages before full retirement age withheld nothing from it, so plans with `social_security_pia` where a survivor worked while receiving one showed too much Social Security. Months withheld now raise the survivor benefit at 62 and at survivor full retirement age. This was the known issue in 0.28.0.
- A plan's notes no longer say one's own Social Security starts when a larger survivor benefit is still what is paid.

## [0.28.0] - 2026-12-25

### Added

- **Notes on plans and variants (desktop app).** Edit Plan has a Notes field for the plan (it was called Description) and for each variant, and the Summary shows the note of the plan on show. In the file, a variant's note is its `description`; RetireTier 0.27.0 and earlier can't open a plan whose variants have one.
- **Make a variant the base plan (desktop app).** On Edit Plan's Variants tab, **Make this the base plan** swaps a variant with the base. The base becomes a variant, and the other variants are rewritten so every plan's results stay the same.
- **What you'll need (desktop app).** A checklist of what to have at hand for a plan and the document that shows each item, to read or print. Open it from New plan or **Help > What You'll Need for a Plan…**.
- **Snapshots (desktop app).** **File > Snapshots…** keeps a dated copy of the open plan, with a note if you like. Restore one (the plan as it was is kept as a snapshot first), open one as a new plan, or move one to the trash. An encrypted plan's snapshots are encrypted too. They follow the plan when My Plans renames, archives or deletes it.

### Known issues

- **Wages don't reduce a survivor benefit taken before one's own.** In a plan with `social_security_pia`, a survivor who works before full retirement age while receiving only the survivor benefit is shown too much Social Security: the earnings test should withhold some of it. A fix is planned for 0.29.0.

## [0.27.0] - 2026-12-25

### Added

- **My Plans (desktop app).** A window (**File > My Plans…**, Ctrl+M, and on the toolbar and welcome page) lists your plans with their people, years, last change and whether they are encrypted, with search, sorting and favorites. Open, rename, duplicate, archive and restore plans, or move them to the system's trash; nothing is overwritten or erased. Plans are ordinary files in one folder, Documents/RetireTier unless you choose another; plans opened from other folders are listed too. An encrypted plan shows only its file name and date, and its saved passphrase follows a rename.
- **New plan (desktop app).** With no plan open, the app now shows a welcome page with **New plan…**, **My Plans…** and **Try an example**. New plan (also **File > New plan…**, Ctrl+N) asks for the basics (filing status, state, birth dates, balances, Social Security, spending, and return and inflation assumptions), saves the plan in your plans folder, encrypted if you choose, and shows its results. Try an example opens your own copy of a made-up couple's plan.
- **Show it, on the Best line.** When another plan in the file has the highest ending value, the Summary's Best line links to it.

### Changed

- **Edit Plan shows names, not the file's codes**: "Married filing jointly" for `mfj`, "Wisconsin" for `us-wi`, "Fill a tax bracket" for `fill_bracket`, and what each variant changes in words. Plan files keep the same values.
- **Clearer messages (desktop app).** A plan file with a typing mistake says which line it is on and what is probably wrong, in a compact banner. A tax year that isn't out yet is no longer called stale rules: "Wisconsin figures for 2027 aren't in RetireTier yet; plans use 2026's until they are." The CLI's rule warnings name states too.
- **Wisconsin's 2026 IRC 68 applicable amounts are now DOR's.** The 2026 Schedule I instructions give $408,750 married filing jointly, $374,650 head of household, $340,600 single and $204,375 married filing separately, in place of RetireTier's estimates ($408,900, $374,800, $340,750 and $204,450). The limitation takes up to $4.50 more off the deductions of a household over them. DOR's 2026 worksheets and its exception for a household owing federal AMT match what plans already did. Notes no longer call the amounts estimated.

## [0.26.0] - 2026-12-22

### Added

- **A stock share for each account in the stress test.** `traditional_stock_share` and `roth_stock_share` on a person, and `stock_share` on `brokerage` or a taxable equity bucket, give the account its own mix of stocks and 10-year Treasuries on market history; accounts without one use the test's `--stocks`, as before. The CLI, the report and the desktop Stress test tab list the shares, and stocks as a share of all the money at the start and at the end (median), since the overall mix drifts as accounts are spent. Edit Plan has a Stocks % field for each account. New example: docs/example-asset-mix.json.

### Fixed

- **Stress tests with several brokerage buckets.** Each taxable equity bucket's price return is now the mix's return less that bucket's own dividend yield; before, one yield was taken for all of them.
- **Guardrails with `inflation_by_year` and per-account returns.** The plan's own path, which guardrails compare against, now keeps each person's `traditional_return` and `roth_return` and each bucket's `price_return`; before, years in `inflation_by_year` used `investment_return` for all.

## [0.25.1] - 2026-12-22

### Added

- **Release notes from the changelog.** Each GitHub release now opens with its version's section of this file, followed by GitHub's list of pull requests. The release workflow checks that the section exists, is dated and isn't empty before it builds anything (`tools/release_notes.py`).

### Changed

- **Edit Plan shows what a choice needs.** Choosing something that depends on another field (filling a tax bracket needs the bracket) used to be refused and set back. The form now keeps the choice, marks each field still needed as required (or to be cleared), moves to it, and saves them together once they are filled in. This also makes it possible to enter fields that need each other, such as a Social Security PIA and claiming age, which the form refused in either order. Variants work the same way.

## [0.25.0] - 2026-12-22

### Added

- **Spending guardrails.** A plan's `spending_guardrails` (`band`, default 20%; `adjustment`, default 10%; `no_raise_after_loss`) cut spending in a year whose withdrawal rate (spending over every account's total at the start of the year) runs more than the band above the rate the plan has that year on its own fixed returns, and raise it when it runs more than the band below; the new amount grows from then on. They act on returns other than the plan's, as in the stress test, whose report adds, for each plan with guardrails, the runs with a cut and with a raise, the median lifetime spending against the plan's and the lowest year's spending (also in the report's JSON and the desktop Stress test tab). The desktop plan editor has Guardrail band, Guardrail adjustment and No raise after a loss fields. New example: docs/example-guardrails.json.
- **Inflation that changes from year to year.** A plan's `inflation_by_year` gives the inflation during some years when it differs from the plan's `inflation` (by default `rules_growth.cpi_u`). Growing into the next year, spending and the other growing amounts, the assumed Social Security COLA and the projection of rules (brackets, the standard deduction, IRMAA tiers...) are shifted to follow it: each rate g becomes (1 + g)(1 + that inflation)/(1 + `inflation`) - 1. Published rules and COLAs, returns, recurring income, fixed thresholds of the law, cost basis and mortgage payments are not changed. Start-year dollars take out each year's own inflation.
- **Historical inflation in the stress test.** `stress --inflation historical` (and `report --returns ... --inflation historical`, and Historical inflation in the desktop Stress test tab) keeps each history year's nominal returns and gives the plan that year's CPI inflation, so the runs of the 1960s and 1970s tax nominal gains and interest and erode fixed amounts as they did. Ending values in start-year dollars take out each run's own inflation.

### Changed

- **Survivor benefits with `social_security_annual` when the deceased claimed early or hadn't claimed.** The deceased's annual amount is taken as claimed at the age they reach in `social_security_start_year`, and the full benefit (PIA) it implies is worked out. If they hadn't claimed by the year of death, the survivor now gets that full benefit with the delayed retirement credits earned up to the death (before, nothing). If they claimed before full retirement age, the survivor gets the full benefit, at most the larger of what the deceased was paid and 82.5% of it (20 CFR 404.338(c)), instead of only the reduced amount. Then the survivor's own early reduction applies as before. The notes say which. Plans where the deceased claimed at full retirement age or later give the same results.

## [0.24.0] - 2026-12-22

### Added

- **The IRC 691(c) deduction for heirs.** When an estate owes federal estate tax, the part of it due to the traditional balances (the tax less the tax figured without them, IRC 691(c)(2)(C)) is reported each year (`estate_tax_on_ird`) and in the estate tax note, and the after-tax estate to heirs deducts it from the traditional balance before applying the heir's rate (`heir_estate.ird_deduction`). The CLI, the HTML report, Explain and the desktop Summary show it.

### Changed

- **Survivor benefits with `social_security_annual` are reduced before survivor full retirement age.** A survivor who starts the deceased's benefit early now gets it reduced for each month before their survivor full retirement age, up to 28.5% at 60 (20 CFR 404.410(b)(2)), as plans with `social_security_pia` already did. It can't start before 60, and `survivor_benefit_age` now works with annual amounts too, to wait for a larger benefit. Plans where a survivor under full retirement age took a survivor benefit give lower figures than before.

## [0.23.0] - 2026-12-21

### Added

- **Federal estate tax.** Instead of only warning when an estate is over the exclusion, each year-end figures the federal estate tax as if the estate passed then (IRC 2001(b)): the tentative tax on the taxable estate plus adjusted taxable gifts, less the gift tax payable on those gifts and the unified credit on the applicable exclusion amount. New rules, with sources: `fed.estate.rate_schedule` (the IRC 2001(c) schedule, 18% to 40%) and `fed.gift.annual_exclusion` ($19,000 in 2026, Rev. Proc. 2025-32; $20,000 in 2027, Rev. Proc. 2026-35). Deductions from the estate: `estate.debts_and_expenses` (IRC 2053), `estate.charitable_bequest` and `estate.charitable_share` (IRC 2055). Lifetime taxable gifts use up the exclusion: `estate.prior_taxable_gifts` by person, and a new `gift` life event (shared among `donees`, from a `donor` or split between spouses under IRC 2513) whose amount over the annual exclusions is a taxable gift. A couple's first to die leaves everything to the survivor, whose exclusion adds the first's unused part less the first's taxable gifts (IRC 2010(c)(4)). Each year reports `estate_deductions`, `estate_charity`, `estate_taxable`, `estate_adjusted_taxable_gifts`, `estate_tax` and `taxable_gifts`, with a note. The after-tax estate to heirs subtracts the accounts' share of the estate tax and charitable bequests; the CLI, the desktop Compare table and the HTML report's comparison show an estate tax column. The desktop plan editor's Estate section has the deductions, and its events tab has a Gift event. Plans under the exclusion, without gifts or deductions, give the same results as before.
- **Brokerage tax lots, tax-loss harvesting and tax-gain harvesting.** A brokerage account or `taxable_equity` bucket can list its tax `lots` (acquired year, value, basis) and choose a `lot_method`: `average` (the default, unchanged: every gain long-term), `fifo`, or `hifo` (highest cost for the value first). Lots held a year or less give short-term gains and losses (`realized_short_term_gain`). `harvest_losses` sells, at each year-end, lots down by at least that share of their basis and reinvests in a similar fund (no wash sale assumed, IRC 1091); the loss counts that year (`harvested_loss`, `harvested_loss_short_term`). `harvest_gains` realizes long-term gains at year-end and buys back at once, as far as taxable income stays in the 0% long-term capital gain bracket (and under any conversion IRMAA or ACA cap), raising the basis (`harvested_gain`). Notes describe each harvest; neither runs in the year of a death. The desktop plan editor has Lot method, Harvest losses and Harvest gains fields. Plans that don't use them give the same results as before.

## [0.22.1] - 2026-12-21

### Fixed

- **Dark and light modal contrast (Qt 6 desktop app):** `QDialog` modals, including **Check for Updates**, **Edit Plan…**, Explain, Privacy Preferences, and message boxes, now use an elevated surface (`#252d3b`, clearly lighter than the `#161a20` main window) with a crisp 2 px `#7c8ca8` border in dark mode, and a white surface with a visible `#8a97ab` border in light mode, so dialog edges stand out against the window behind them.
- **Edit Plan… internal contrast (Qt 6 desktop app):** inside modal dialogs, tabs, section frames and headings, field labels, inputs (`QLineEdit`, `QComboBox`, `QPlainTextEdit`, `QListWidget`, check boxes), and buttons now have brighter text and crisper borders, and the default **OK** button uses a clear blue primary style, in both dark and light themes.
- **Check for Updates spacing (Qt 6 desktop app):** the heading, subheading, and status text are top-aligned and no longer stretch, spare height collects below the buttons, and compact states (up to date, checking, error, offline) shrink to their content, removing the empty gap between "RetireTier is up to date" and the line below it.
- **"Lived with spouse" is MFS only (Qt 6 desktop app):** on the Plan tab and in the MAGI history row editor, the control is labeled "Lived with spouse (MFS only)", is disabled whenever the matching filing status is not `mfs`, and its tooltip explains that it only applies to Married Filing Separately (`mfs`) and should be left `(not set)` for `mfj` and other filing statuses. Switching the filing status away from `mfs` clears the flag automatically.
- **Clearer `lived_with_spouse` validation message:** when `lived_with_spouse` is set on a plan or `magi_history` entry that is not `mfs`, the error now says that `lived_with_spouse` is only valid for `mfs` (Married Filing Separately) and should be omitted/unset for `mfj` and other filing statuses.

## [0.22.0] - 2026-12-21

### Added

- **Edit Plan… modal dialog & comprehensive plain-English tooltips (Qt 6 desktop app):**
  - Replaced the permanently docked right-hand `PlanEditor` side panel with a dedicated, resizable modal `EditPlanDialog` opened via **Edit Plan…** (toolbar button, **Edit > Edit Plan…**, or `Ctrl+E`), giving Summary, Years, Charts (including Sankey and Monte Carlo fan chart), and Compare the full main-window width.
  - Added staged **Apply**, **OK**, and **Cancel** semantics: edits stage and validate in memory without mutating the active plan or file on disk until **Apply** (saves and updates live views while keeping the dialog open) or **OK** (saves and closes); **Cancel** discards unapplied edits cleanly (preserving any prior **Apply**).
  - Added plain-English tooltips to all 6 editor tabs, every input field, checkbox, selector, list, and action button inside the Edit Plan dialog (255 interactive controls + 6 tabs), plus the **Edit Plan…** toolbar button/action, verified by a recursive headless Qt tooltip-coverage test.
- **Pre-59½ withdrawal rules (IRC § 72(t), IRS Notice 2022-6, IRC § 408A(d)(4))** across rule packs, core engine, CLI, HTML report, and Qt 6 desktop app:
  - Cited statutory rules added to `rules/us-federal/{2025,2026,2027}.json`: `early_withdrawal.penalty_rate` (10%), `early_withdrawal.penalty_free_age` (59½), `early_withdrawal.rule_of_55_age` (55), `early_withdrawal.sepp_min_years` (5), `early_withdrawal.sepp_max_rate_floor` (5%), and `early_withdrawal.roth_ordering`.
  - **10% early-withdrawal penalty**: applies to pre-59½ traditional distributions and non-qualified Roth earnings, integrated into `PlanYear::early_withdrawal_penalty`, `total_tax`, cashflow funding gross-up, Sankey outflows, `--real` deflation, report JSON/HTML, CLI tables/CSV, and click-to-explain citations.
  - **Rule of 55**: optional `rule_of_55_balance` and `separation_year` (defaulting to `retirement_date` year) waive the 10% penalty on eligible employer-plan withdrawals when separating in or after the calendar year turning 55.
  - **72(t) SEPP**: optional `sepp` (`start_year`, `method`: `fixed`, `rmd`, or `fixed_amortization`, `annual_amount`, `initial_balance`, `interest_rate`) schedules and exempts SEPP distributions through the later of 5 years or age 59½ while penalizing excess withdrawals.
  - **Roth contribution basis**: optional `roth_contribution_basis` (tracked forward with working-year `roth_contribution`) draws down tax- and penalty-free before 59½; once exhausted, Roth earnings withdrawn before 59½ are taxed as ordinary income plus the 10% penalty.
  - Desktop app: added pre-59½ fields with plain-English tooltips in `PlanEditor` (People tab), conditional `Early Penalty` column in the Years table with click-to-explain IRC § 72(t) citations, and Summary tax breakdown.
- **Parametric Monte Carlo fan chart** across core engine, CLI, Qt 6 desktop app, and self-contained HTML report:
  - `core`: added `StressSpec::Method::Parametric` (lognormal annual return draws via deterministic `std::mt19937_64` + portable Box-Muller with configurable trials, mean return, volatility, and seed) and per-year `YearPercentileBand` (10th/25th/50th/75th/90th percentiles in nominal and start-year integer cents) computed across all stress-test modes.
  - `cli`: added `retiretier-cli monte-carlo` (`--trials`, `--seed`, `--mean`, `--stddev`, `--inflation`, `--json`) and `retiretier-cli report --parametric` (no historical returns file required).
  - Desktop app: added `Parametric Monte Carlo` mode to the Stress test tab with Mean, Volatility, Runs, and Seed controls plus a pure-`QPainter` `FanChart` widget (shaded 10th–90th and 25th–75th bands, median line, baseline overlay, funding-success KPI badge, hover crosshair/tooltips, Light/Dark theme support, PNG export, zero idle repaints).
  - Self-contained HTML report: added an inline SVG Monte Carlo fan chart with interactive crosshair tooltips and accessible year-by-year percentile table (zero external network loads).
- **After-tax estate to heirs (SECURE 2.0).** Each plan's ending balances are valued as heirs receive them: traditional money less the heirs' income tax at `heir_marginal_rate` (default 24%), because most heirs who are not a spouse must empty an inherited traditional account within 10 years (IRC 401(a)(9)(H)); Roth and cash at full value; taxable brokerage at market value, since the basis steps up at death (IRC 1014(a)). A mortgage still owed at the end is shown but not subtracted, because the home's value is not modeled. Shown by `plan` and `compare` (with each plan's difference from the first, and a `--heir-rate` override), in `--json` output, in the HTML report's Summary and comparison table, and in the desktop app's Summary and Compare views; the plan editor's Plan tab has "Heir marginal tax rate %". New cited rules: `fed.inherited_ira.ten_year_period`, `fed.inherited_roth.beneficiary_tax_rate`, `fed.inherited_property.step_up_tax_rate`. Plans without the new field load and compute as before.
- **Cashflow Sankey chart:** Year-by-year household cashflow Sankey diagram (`build_year_sankey` in `core/` with balanced integer-cent inflows and outflows) integrated into the Qt 6 desktop app (Charts → Cashflow Sankey, with year picker/slider, nominal/real toggle, light/dark themes, hover tooltips, PNG export, and zero idle repaints) and the self-contained HTML report (inline SVG, zero network loads).
- **Additional state tax packs (`us-tn`, `us-fl`, `us-tx`, `us-az`):** Cited rules-as-data packs for 2025, 2026, and 2027 covering Tennessee (0%, Hall Income Tax repealed effective Jan 1, 2021), Florida (0%, Fla. Const. art. VII, § 5), Texas (0%, Tex. Const. art. VIII, § 24-a), and Arizona (flat 2.5% under A.R.S. § 43-1011, 100% Social Security exemption under A.R.S. § 43-1022(10), U.S. government interest subtraction under A.R.S. § 43-1022(4), non-Arizona municipal interest addition under A.R.S. § 43-1021(3), $2,100 per-person age-65+ exemption under A.R.S. § 43-1023(E), and federal-conforming basic standard deduction under A.R.S. § 43-1041). Wired through core state tax calculation, citation explanations, CLI (`plan`, `compare`, `report`, and `household --state`), HTML/PDF reports, and the Qt 6 desktop app State selector.

## [0.21.0] - 2026-12-21

### Added

- **Real estate and big one-off life events.** Plans can list `mortgages` owed before the start year and `life_events` by year: `home_purchase` (down payment, closing costs, optional new mortgage), `home_sale` (selling costs, adjusted basis, the IRC 121 primary-residence exclusion of $250,000, or $500,000 married filing jointly, from the new rules `fed.home_sale.exclusion.other` / `.joint`; gain over it is a long-term capital gain; optional linked mortgage payoff), `mortgage_payoff`, `one_off_expense`, `one_off_inflow`, and `cash_to_brokerage`. Downsizing is a sale and a purchase in the same year. Mortgages amortize monthly in whole cents. Money needed comes from cash, then brokerage and the other sources that fund spending; proceeds go to cash or brokerage. Each year's notes describe its events, and the CLI, the desktop Years table, and the HTML report show event and mortgage columns when a plan has them. The desktop plan editor gets a Real Estate & Events tab. Plans without these fields give the same results as before. Both need `spending`.
- **The Social Security earnings test** (20 CFR 404.415-404.439), for benefits from a PIA. Each person's wages before full retirement age withhold their benefits: $1 for every $2 over the year's exempt amount, or in the year full retirement age is reached $1 for every $3 over a higher amount, counting only the months before it. Benefits are withheld month by month from January (the last month partly). In the grace year, the first with a month without work after benefits start, months earning no more than 1/12 of the exempt amount are paid whatever the year's wages. From full retirement age the benefit is recalculated without the months withheld (404.412). Notes give each year's withholding and the recalculation. New rules, with sources: `ss.earnings_test.under_fra_annual` and `ss.earnings_test.fra_year_annual` ($24,480 and $65,160 in 2026, $25,560 and $67,920 in 2027, indexed by average wages), and `ss.earnings_test.divisor.under_fra` and `.fra_year` (2 and 3). Plans with `recurring_income` wages note that those are not counted. Not modeled: self-employment, charging a worker's excess earnings against a spouse's benefit on their record, later grace years, and `social_security_annual` plans.

## [0.20.1] - 2026-12-21

### Fixed

- A Form SSA-44 year figured more than once (when IRMAA from the year's own MAGI differs from the try before) started each later try from the Wisconsin gift carryover the try before left for next year, instead of the year's own. Wisconsin's gift deduction and carryover in such a year could be wrong; every other balance and carryover was already reset.

### Changed

- The plan engine's year loop (`run_plan`, about 1,460 lines) is split into the run (`PlanRun`) and one try at a year (`YearPass`), whose steps each have a name: who files, income from the accounts, each person, payroll, IRMAA, Medicare and Marketplace premiums, conversion limits, funding, the returns, carryovers, moving money, and year-end balances. Results are unchanged (byte-identical output for every plan in the repository).

## [0.20.0] - 2026-12-21

### Added

- **Desktop app: PDF report** (`File > Export PDF Report…`). The plan the window shows, in the dollars it shows, as a landscape US Letter PDF: the summary and the strategies compared, the Balances and Tax charts, and every year's figures in two tables (income and tax; spending and balances) with each year's notes. Everything is sized to the page: the tables span its width with lined-up columns and shrink their type only when a plan has too many columns, long tables continue between rows with the heading and header row repeated, and headings never sit apart from their tables. Refused while exports must be encrypted, since a PDF can't be.

## [0.19.1] - 2026-12-20

### Security

- **Desktop app (Linux): the updater installs from a copy only root can write.** It used to hand `apt` the verified package in your own temporary folder, so another program running as you could swap the file between the last checksum and `apt` reading it. Now `pkexec` runs a small helper shipped in the `.deb` (`/usr/lib/retiretier/install-update`) that copies the package into a root-owned folder, checks its SHA-256 against the signed value again, and installs that copy. Updating from 0.19.0 or earlier still uses that version's installer; the helper protects updates from this version on.

### Documentation

- `plan-format.md` lists the alternative minimum tax among what a plan can model.

## [0.19.0] - 2026-12-20

### Added

- **Desktop app: Light / Dark / System appearance toggle** (`View > Appearance > System / Light / Dark`), persisted in `QSettings` and applied live without restart across charts, tables, Summary KPI cards, badges, tabs, menus, and the Edit plan dock.
- **Desktop app: Summary KPI cards & dismissible stale-rules top banner:** upgraded the Summary tab with a clean 2×2 KPI card grid, refined Best Scenario callout card, and Notes card; moved the stale-rules warning out of the bottom status bar into a clean dismissible top info banner with a working **View References** link and `×` dismiss button.
- **Desktop app: Brokerage series in Balances chart for multi-bucket plans:** plans using `brokerage_buckets` now display their **Brokerage** balances as a distinct emerald-teal series in the **Balances at the end of each year** stacked bar chart and in Summary's **Ending balances** card (without double-counting Cash).

### Changed

- **Desktop app: labels & top toolbar polish:** escaped `&` mnemonics in chart sub-tab titles (`Balances && Tax`, `MAGI && IRMAA`) and Privacy dialog (`Exports && Backups`) so literal `&` renders cleanly instead of underscores; styled **Edit plan** as a bordered checkable button with clear hover and active states; formatted filing status in the Summary heading in plain English.
- **Desktop app: decluttered status bar, charts & tables:** removed the truncated rules directory path from the main status text (showing the concise ruleset pill with the full folder path in tooltips); refined chart typography, dashed horizontal gridlines, crisp framing, and aligned hover tooltips (preserving zero idle paints); polished data tables with right-aligned numeric headers, generous row spacing, and a subtle best-scenario highlight in **Strategies compared**.

## [0.18.0] - 2026-12-20

### Added

- Plans: `brokerage.planned_sales` (`{"2026": "1000000"}`), the least the brokerage account sells in a year (all of it at most), such as a concentrated position sold at once or spread over years; spending can sell more and what it doesn't need goes to cash. Withdrawal limits don't hold it back. Each year reports `planned_sale`, with a note. The desktop app's Brokerage tab has a Planned sale row for each of the first 5 plan years.
- Golden plan planned-sales-2026-2028: a $1,000,000 position sold in 2026 or a third a year, checked against the reference: the one-year sale owes $13,630 of AMT and $50,970 more tax over the three years.

### Changed

- Plans with withdrawal limits: when income (with any planned sale) is already past a limit before anything more is drawn, the year's note says so, instead of saying Roth paid "to stay within the limit". Roth still pays the rest, as more income would only go further past it.

## [0.17.0] - 2026-12-20

### Added

- Federal alternative minimum tax (Form 6251; IRC 55-56) on every federal return: AMT income is taxable income plus the senior deduction and the state and local taxes deducted (or the standard deduction), less the IRC 68 limitation, which AMT doesn't apply; the exemption phases out at 50% (P.L. 119-21), and married filing separately adds to AMT income past the phase-out; 26% and 28% on the rest, with qualified dividends and long-term gains at their regular rates. With AMT owed, a return itemizes even when Schedule A is smaller than the standard deduction if that leaves less tax in all (IRC 63(e); the Form 6251 instructions' tip): `HouseholdTax::itemized_for_amt`. New rules `fed.amt.*` for 2026 and 2027 (Rev. Proc. 2025-32 sec. 4.10, 2026-35 sec. 3.11; IRC 55 and 56 as references). For a retiree, AMT comes only with large gains (around $600,000 single, $1,000,000 joint). A year that owes it has a note; `retiretier-cli household` prints the Form 6251 lines when AMT is owed or within $1,000; the report gives `amt` for each year.
- Wisconsin's IRC 68 limitation is waived in a year that owes federal AMT (DOR's Form 1 instructions): the returns are figured again without it, and the waiver kept if AMT is still owed. `WisconsinTax` reports `itemized_limitation_waived`, and the rare opposite case `itemized_limitation_waiver_undone`.
- Golden plan amt-2026-2028: a Wisconsin single filer living on interest and large low-basis brokerage sales, owing AMT each year, checked against the independent reference, which has its own AMT written from IRC 55-56.

## [0.16.0] - 2026-12-20

### Added

- Desktop app: an **Estate** section on the Edit plan panel's **Plan** tab, for the estate tax warning: the estate's other assets, their growth and, for one person, a late spouse's unused exclusion. The tabbed layout is otherwise unchanged: balances stay on **People**, cash on **Spending and cash**, and the brokerage account on **Brokerage**. Clearing the last field of an object now removes the object from the file (an emptied `wisconsin_credits` used to stay as `{}`).
- Estate tax warning: each plan year compares the estate (the plan's balances, traditional at full value, plus a new `estate.other_assets`, grown by `estate.growth`) with the federal basic exclusion (IRC 2010(c): $15,000,000 in 2026, $15,480,000 in 2027; rules `fed.estate.basic_exclusion` and `fed.estate.top_rate`, from Rev. Proc. 2025-32 and 2026-35), two for a couple while both live, the survivor's plus the spouse's after a death, and a one-person plan's plus `estate.unused_exclusion_from_spouse`. A year over it gets a note; `retiretier-cli plan`, the report and the desktop app's summary say from which year. Estate tax itself is not figured. Wisconsin's estate tax (s. 72.02) is the federal credit for state death taxes, which federal law no longer allows. Years report `estate` and `estate_exclusion`.

## [0.15.0] - 2026-12-20

### Added

- **Desktop app: best scenario on the Summary tab:** when a file runs two or more plans (the base plan and its variants), **Summary** shows a compact framed line naming the plan with the highest ending value (the after-tax ending value when the plan sets `ending_traditional_tax_rate`), with the formatted amount and the dollars in use. The line follows the **Dollars** toggle (nominal or start-year dollars) and names every plan when two or more tie for the highest ending value. When the plan on show is the best, or ties for best, the Summary title starts with **Best ·**. The line is hidden when the file has a single plan. Added Qt tests.

## [0.14.2] - 2026-12-20

### Added

- Wisconsin gifts to charity under the IRC Wisconsin adopts (s. 71.01(6)(n): as amended to December 31, 2022; Schedule I Part II line 1c): the itemized deduction credit counts cash gifts up to 50% of federal AGI (IRC 170(b)(1)(A); the 60% limit ran through 2025), with no 0.5% floor, then Wisconsin's own carryovers, oldest first; the excess carries 5 years (IRC 170(d)(1)). Plans take `deductions.wi_charitable_carryover` (default: the federal carryover) and carry it year to year (`wi_charitable_carryover_next`, with a note; the survivor keeps half after a death). `retiretier-cli household` reads it and shows the lines. New rules `wi.charitable.cash_agi_limit` and `wi.charitable.carryover_years` cite the 2022 Edition of IRC 170, s. 71.01(6)(n) and the 2026 Schedule I (SHA-256 recorded).
- Wisconsin's IRC 68 limitation (Wisconsin Tax Bulletin 234: sec. 68 as before P.L. 115-97, which the 2022 IRC suspends only through 2025): over the applicable amount of federal AGI, Schedule 1's mortgage interest and gifts keep the share of the limited deductions (property tax, Wisconsin's tax before credits, interest, gifts) left after the lesser of 3% of AGI over it or 80% of them, to 4 places, as DOR's 2016 worksheet did. The 2026 applicable amounts ($408,900 married filing jointly, $374,800 head of household, $340,750 single, $204,450 married filing separately) are computed from IRC 68(b) and 1(f)(3) with BLS's CPI-U and chained CPI-U, DOR not having published them: rules `wi.itemized_limitation.*`, the amounts kind "projected" with their method. `retiretier-cli household` shows the lines; in plans a year it applies to has a note, and the desktop app's summary says when the estimated amounts were used. The Wisconsin gift and mortgage rules also cite Wisconsin Tax Bulletin 234.
- Wisconsin mortgage interest: plans and household files take `deductions.wi_mortgage_interest`, the interest Wisconsin's limits allow (the IRC as amended to December 31, 2022: from 2026, $1,000,000 of acquisition debt and $100,000 of home equity debt, no mortgage insurance premiums; federally $750,000 and no home equity interest). Default: `mortgage_interest`; grown with the deductions, or by year. The itemized deduction credit counts it; `retiretier-cli household` shows it, and the desktop app's Wisconsin credits section has the field. A household file that gives `itemized_deductions` cannot also give it or `wi_charitable_carryover`, as with the other expenses.
- Golden plan wisconsin-gifts-2026-2028: a single Wisconsin retiree giving more than half of $420,000 to charity, checked year by year against the independent reference: Wisconsin's 50% gift limit and its own carryovers (one expiring unused, one used before a newer one), its own mortgage interest and its IRC 68 limitation, against federal Schedule A's 60% limit and 0.5% floor. The reference now covers those (the plan's mortgage interest, gifts and Wisconsin gift carryover, by year).
- Golden plan federal-gifts-2026-2028: a single Wisconsin retiree giving more than 60% of $300,000 to charity, checked year by year against the independent reference: the federal 60% limit, the 0.5% floor carried with the excess only in the year over the limit (IRC 170(d)(1)(C)), the carryovers (the year's gifts first, then oldest first, one expiring unused), and Wisconsin's carryover starting from the federal one. The reference now figures the federal gift carryover from IRC 170 as P.L. 119-21 amended it.

### Changed

- Results: Wisconsin's itemized deduction credit counts cash gifts only up to 50% of federal AGI, so a plan giving more than that owes more Wisconsin tax that year and less in later years. Households with federal AGI over Wisconsin's IRC 68 applicable amount get a smaller itemized deduction credit.
- Core API: `gifts_within_limit` (household_tax.hpp) figures a limit and carryovers for federal Schedule A and Wisconsin alike; `DeductibleExpenses` gains `wi_charitable_carryover`, `WisconsinTax` the gift lines, `PlanYear` `wi_charitable_carryover_next`.

### Fixed

- **Desktop app using 100% CPU:** the status bar labels that elide long text swapped in the elided text with `setText()` while painting and restored it afterwards. Each `setText()` schedules another repaint, so once a status bar label's text was elided (for example after a plan ran, or in a narrow window) the app repainted without stopping and kept one CPU core busy. The labels now draw their elided text directly and never change their text while painting. Added a Qt regression test that checks the event loop goes idle after the window is shown and resized.


## [0.14.1] - 2026-12-20

### Added

- **Desktop app: charitable carryover in the Edit plan panel:** the **Plan** tab's Deductions section has a row for each of the 5 years before the plan's first year (**Carryover from 2025**, and so on), oldest first, for `deductions.charitable_carryover`. The rows' labels and keys follow `start_year`; moving `start_year` is refused while a carryover year would fall more than 5 years before it. Clearing every row removes the object. Files that keep their deductions in `wisconsin_credits` get no carryover rows. Added a Qt test.

## [0.14.0] - 2026-12-20

### Changed

- **In-app updater UX parity with zmail, zterminal, and zwriter:**
  - Redesigned `Help > Check for Updates…` with an explicit stage flow (Offline, Checking, Up to Date, Update Available, Downloading, Installing, Restart Ready, Done, Error), rendered Markdown release notes (`QTextBrowser` with HTTPS-only link opening), release date and trusted GitHub release-page link, **Skip This Version**, **Retry**, and clean cancellation.
  - Added a live download progress bar with human-readable byte counts/percentages and inactivity timeouts instead of a static label.
  - Added Linux automatic `.deb` installation via `/usr/bin/pkexec /usr/bin/apt install -y <staged .deb>` (no shell, staging into a private `0700` directory with a pre-install SHA-256 TOCTOU re-check), clear handling for dismissed password prompts / authorization / `apt` errors with fallback to keeping the verified `.deb`, and a **Restart Now** prompt that respects unsaved plan edits and relaunches `/usr/bin/retiretier` with the open plan.
  - Added automatic macOS `.dmg` opening after verification with clear drag-to-Applications guidance and fallback controls.
  - Preserved offline-by-default behavior (never checks on startup), RetireTier's dedicated minisign public key, strict GitHub host/redirect allowlists, downgrade protection, and trusted-comment/filename binding.

## [0.13.2] - 2026-12-20

### Fixed

- **Main window wider than the screen:** the window could not be made narrower than about 1176 px once a plan was loaded, and wider still after the Charts tab had been shown, so on smaller screens it ran off the right edge. Causes and fixes:
  - The Strategy search and Stress test check boxes had long captions that do not wrap. Each caption is now a wrapping label beside its check box.
  - The Stress test controls row and the Scenario Comparison "Scenarios" row are now in horizontal scroll areas, so their one-row width no longer sets the window's minimum width.
  - The References filter drop-downs and the Scenario Comparison metric drop-down no longer insist on the width of their longest item.
  - The status bar labels (run status, the stale-rules warning, and the rules badge) now shrink with the window and show their text elided, with the full text in the tooltip.
  - The window now opens no larger than about 90% of the screen and is kept on screen, both at startup and after a plan loads.
  - With a multi-plan file and a stale-rules warning, the minimum window width went from 1176 px (1045 px after opening Charts) to 878 px on every tab. Added a headless Qt test that checks it stays at or below 1000 px on every tab.

## [0.13.1] - 2026-12-20

### Fixed

- **UTF-8 mojibake in the desktop app:** some strings added in 0.12.0 were stored double-encoded (UTF-8 read as Latin-1), so the Summary `Explain…` buttons showed `Explainâ¦`, the status-bar rule pill showed `Â·` and a broken en dash in `2026–2027`, and Explain dialog titles and the References view showed broken dashes and bullets. Restored the intended `…`, `·`, `–`, `—`, and `•` characters, and added a Qt test that fails if mojibake returns.
- **Edit plan dock clipped on the right:** the long cash-bucket checkbox labels made the Plan tab wider than the dock, and with the horizontal scrollbar off the fields (including Spending) were cut off at the default window size. Shortened those two labels (the full wording is in their tooltips) and made those two checkboxes span both form columns, so the label column no longer adds to their width. The dock keeps its original 420 px minimum and default width, and tab-bar scroll buttons are turned on. The Summary `Explain…` buttons now keep a 20 px right margin. Added a headless Qt test for both.
- **Updater downgrade protection:** the in-app updater verified the minisign signature on `SHA256SUMS` and the package checksum, but did not check which version the signed files belonged to. It now also requires the signed trusted comment to be exactly `RetireTier v<offered version> SHA256SUMS` (the format written by the release workflow), the package name to be a `retiretier-<offered version>-...` package listed in `SHA256SUMS`, and the offered version to be newer than the running version. Otherwise the update is refused before the package is downloaded. Added unit and Qt tests for a matching release and for downgrade and mix-and-match attempts.

### Changed

- **README and SECURITY.md:** download instructions now describe the signed `.deb` and `.dmg` packages released from v0.13.0 and how to verify them with `SHA256SUMS` and `SHA256SUMS.minisig`. SECURITY.md no longer says there is no supported release.

## [0.13.0] - 2026-12-20

### Added

- **Desktop packaging (`.deb` + macOS arm64 `.dmg`) (WBS 5.1):**
  - Added CPack Debian/Ubuntu `.deb` packaging (`retiretier-<version>-Linux-<arch>.deb`) with `CPACK_DEBIAN_PACKAGE_SHLIBDEPS` bundling `retiretier`, `retiretier-cli`, tax rules, historical return data, `retiretier.desktop`, and `retiretier.svg`.
  - Added macOS `Info.plist.in` (`RETIRETIER_MACOS_BUNDLE=ON`), `tools/packaging/build-macos-dmg.sh` (`macdeployqt`, `.icns` generation, ad-hoc `codesign`, `hdiutil` `.dmg`), and `../Resources/rules` + `../Resources/data/returns/us-annual.json` bundle discovery in `default_rules_dir()` / `default_returns_file()`.
  - Added a `.deb` build and contents check to the Ubuntu Qt desktop CI job.
- **Minisign release signing workflow (WBS 5.2–5.3):**
  - Updated `.github/workflows/release.yml` to build Linux `.deb` and macOS arm64 `.dmg` packages, assemble `SHA256SUMS`, sign `SHA256SUMS` with `minisign` using the `release` GitHub environment secrets (`MINISIGN_SECRET_KEY`, `MINISIGN_PASSWORD`), verify the signature against the public key compiled into `core/src/update_signing_key.cpp` before publishing, and support `workflow_dispatch` dry-run packaging tests.
  - Added [docs/releasing.md](docs/releasing.md) covering minisign key setup, offline backup, GitHub `release` environment configuration, local packaging, and manual verification.
- **Signed in-app updater (WBS 5.4–5.5):**
  - Added `core/include/retiretier/updater.hpp`, `core/src/updater.cpp`, and `core/src/update_signing_key.cpp`: SemVer parsing/comparison, full `minisign` Ed25519 + BLAKE2b-512 prehash (`ED`) and legacy (`Ed`) verification (including trusted-comment global signature and key-ID check via `libsodium`), streaming SHA-256 and `SHA256SUMS` verification, GitHub Releases JSON parsing, strict HTTPS GitHub-host URL allowlist, and `NetworkPolicy` enforcement.
  - Added `Help > Check for Updates…` and `Help > About RetireTier` in the Qt desktop app (`app/src/update_dialog.{hpp,cpp}`), strictly honoring offline-by-default: never checks on startup or in the background, refuses network access when `Allow app update checks` is off (offering **Open Privacy Preferences…**), verifies `SHA256SUMS.minisig` before downloading the package, deletes unverified files immediately on checksum mismatch, and fails closed when no release signing public key is compiled in.
- **Tests:** Added synthetic Catch2 unit tests (`tests/unit/test_updater.cpp`) and offline headless Qt desktop tests (`macos_bundle_resources_discovery`, `updater_offline_by_default_blocks_network`, `updater_signed_download_and_tamper_rejection`) using synthetic in-memory Ed25519 minisign keypairs.

## [0.12.0] - 2026-12-20

### Added

- **Rule year in the status bar and stale-rule warnings (WBS 2.3):**
  - Added `retiretier::assess_rule_freshness()` in `core/` (`retiretier/citations.hpp`): an offline inventory of each loaded rule pack (jurisdiction, published/partial/pending rule years, latest status, newest verification date, rule and reference counts) with non-fatal, human-readable warnings when a plan starts past the latest published rule year, a pack's latest year is older than the reference calendar year, a rule year within reach is pending, a pack is partial/provisional, its latest verification date is over 18 months old, or a citation is marked stale or superseded. The reference year and date can be passed in for deterministic tests and default to the current date.
  - `retiretier-cli plan` and `compare` print stale-rule warnings on stderr and add a `rule_freshness` object to `--json`; `--csv` and table output on stdout are unchanged.
  - Desktop: a permanent status-bar badge shows the active rule years (e.g. `Rules: US 2026–2027 · WI 2026`, with `(stale)` and a tooltip listing warnings), and an amber stale-rule banner with a **View References** button appears in the status bar when warnings are present (it does not resize the results).
- **References view and click-to-explain citations (WBS 4.4):**
  - Added an offline citation catalog (`load_citation_catalog()`) built from every rules file's `references`, with topic and the rule IDs that cite each source, plus search and jurisdiction/topic filters.
  - Added `explain_year_metric()` and `explain_summary_metric()`: for a plan year and metric (federal tax and NIIT, state tax, payroll, IRMAA, total tax, AGI, RMDs, QCDs, withdrawals, conversions, Social Security, premium credit, health premiums, spending, cash, brokerage, ending balances, after-tax value) or a Summary figure, they return the formatted value, a step-by-step breakdown with that year's numbers, the rule year used (and whether it was projected from an earlier year), and the official citations.
  - Desktop: a **References** tab lists loaded rule packs and all official citations, with search, jurisdiction and topic filters, citation details, and **Copy reference URL** (links are never fetched).
  - Desktop: clicking a calculated cell in **Year by year** (tooltip: "click to explain & view citations") or an **Explain…** button beside the Summary's ending value, lifetime tax, spending, and ending balances opens an explanation dialog with **View in References**, which selects that citation in the References tab.
  - The **Year by year** table now shows a **Payroll** column when any year has employee FICA payroll tax.
- **Tests:** Synthetic Catch2 tests (`tests/unit/test_citations.cpp`), CLI tests (`tests/cli_output.py`), and headless Qt desktop tests for rule freshness, the citation catalog, explanations, the status-bar rule year, the stale-rule banner, the References tab, and click-to-explain.

## [0.11.0] - 2026-12-19

### Added

- **Offline-by-default network switches (WBS 3.4):**
  - Added `retiretier::NetworkPolicy`, `retiretier::PrivacyPolicy`, and fail-closed guards (`require_network_allowed`, `guarded_network_call`) in `core/` governing RetireTier's only two optional network switches (`allow_update_checks` and `allow_rules_update_checks`), both **off by default**.
  - Added `File > Privacy Preferences…` (`PrivacyDialog`) and a permanent status-bar `Offline` indicator in the Qt desktop app, persisted via `QSettings`.
  - Added `retiretier-cli privacy-status [--json]` and verified neither `retiretier-cli` nor `retiretier` links any network/HTTP/TLS library.
- **Encrypted-only exports and backups (WBS 3.4):**
  - Added authenticated encrypted export envelopes (`retiretier-encrypted-export` v1, Argon2id + XChaCha20-Poly1305 with `content_type` bound in AAD) and `create_encrypted_plan_backup()` in `core/`, written atomically with `0600` POSIX permissions.
  - Added `encrypted_only_exports` mode in Privacy Preferences: when enabled, plaintext JSON Save As, PNG chart exports, and unencrypted HTML report exports are blocked, while `File > Create Encrypted Backup…` and `File > Export Encrypted HTML Report…` write authenticated encrypted files.
  - Added `retiretier-cli backup`, `retiretier-cli decrypt-export`, `retiretier-cli report --encrypt-output --encrypted-only`, and `retiretier-cli decrypt --encrypted-only`.
- **Optional OS keychain unlock (WBS 3.5):**
  - Added cross-platform `retiretier::KeychainStore` abstraction (`core/include/retiretier/keychain.hpp`) with native macOS `Security.framework` backend, Linux Secret Service (`secret-tool` over stdin/stdout pipes with zero argv exposure), clean unavailable fallback, and injectable `MemoryKeychainStore` for tests.
  - Scoped keychain entries by BLAKE2b-256 hash of canonicalized plan path (`plan:<hex>`) under service `RetireTier` so multiple plans do not collide and file paths do not leak into keychain metadata.
  - Added opt-in (unchecked by default) `Remember passphrase in OS keychain` checkbox in desktop unlock / Save Encrypted dialogs, automatic keychain rotation on `Change Passphrase…` (only when already opted in), `File > Forget Saved Passphrase`, and explicit `Unlock with OS Keychain` button on the lock screen (never auto-unlocking after locking).
  - Added opt-in `--use-keychain` flag and `retiretier-cli keychain <status|store|forget>` subcommands to the CLI.
- **Tests:** Added synthetic Catch2 unit tests (`tests/unit/test_privacy_keychain.cpp`), CLI integration tests (`tests/cli_crypto.py`), and headless Qt desktop tests (`app/tests/test_app.cpp`) covering offline-by-default guards, encrypted-only exports/backups, and OS keychain opt-in/unlock/rotation/forget/lock-screen/unavailable flows.

## [0.10.0] - 2026-12-19

### Added

- Core cryptography (`libsodium`): authenticated encrypted plan file envelope (`retiretier-encrypted-plan` v1) using Argon2id (`argon2id13`, default `OPSLIMIT_MODERATE` / `MEMLIMIT_MODERATE`) and XChaCha20-Poly1305-IETF with envelope metadata bound as AAD, random salt/nonce per encryption, distinct error codes for wrong passphrase/tamper vs corrupt envelope vs unsupported version, passphrase rotation, and atomic `0600` file writes. Plain JSON plans remain fully backward-compatible via auto-detection.
- Memory hygiene: move-only `retiretier::SecureBuffer` using `sodium_memzero()` and best-effort `sodium_mlock()` for passphrases, derived keys, and decrypted plaintext; `JsonText::wipe()`; sanitized JSON parse errors for decrypted plans so error messages and logs never leak passphrases or decrypted plan contents.
- CLI: new `encrypt`, `decrypt`, and `passwd` (`change-passphrase`) subcommands, plus `--passphrase-file <path>`, `--passphrase-env <VAR>`, and echo-disabled TTY passphrase prompts across `plan`, `compare`, `stress`, `claiming`, `search`, and `report`.
- Desktop app: open/save encrypted `.rtplan` files (`File > Save Encrypted…`, `.rtplan` filter in Open/Save As), `File > Change Passphrase…`, status bar & window title security indicator (`[Encrypted]` / `[Locked]`), manual **Lock Plan Now** (`Ctrl+L`), configurable **Auto-Lock Timeout** (`Off`, `5`, `15`, `30`, `60` minutes; default `15`), and a lock screen that wipes in-memory keys, plaintext, editor history, tables, and charts while sealing any uncommitted form edits until unlocked.
- CI & Release workflows: install `libsodium-dev` on Ubuntu and `libsodium` on macOS.

### Documentation

- Added `docs/encryption.md` and updated `README.md`, `docs/desktop.md`, and `docs/plan-format.md` for encrypted plan files, CLI usage, desktop auto-lock, memory hygiene, and `libsodium` build prerequisites.

## [0.9.0] - 2026-12-19

### Added

- Plans: cash bucket ring-fencing via `exclude_from_withdrawals: true` on `cash_buckets[]` entries (default `false`). Ring-fenced buckets keep earning interest inside the bucket (taxed per their `tax_treatment`) and count toward ending cash / net worth, but are excluded from automatic withdrawals for spending shortfalls and conversion taxes so draws come from non-excluded cash buckets and brokerage instead. Year-end cash surpluses deposit into the first non-excluded, non-I-bond cash bucket.
- Plans: Series I savings bond federal interest deferral via `tax_treatment: "i_bond"` and optional `accrued_interest` (default `"0"`, `<= balance`) on `cash_buckets[]`. Interest compounds inside the bucket without triggering annual federal tax while remaining state tax-exempt; on partial or full redemption, federal ordinary interest is recognized pro-rata (`withdrawn * deferred_interest / balance`, exact full deferred interest on full redemption) with self-consistent federal tax feedback and Wisconsin U.S. government interest subtraction.
- Plans: pre-rollover crediting rate on `people[].pension_lump_sum` via optional `crediting_rate` (annual rate, default `"0"`) and `as_of_year` (valuation year, default `start_year`, `<= year`). Compounds `amount` annually for `year - as_of_year` years before rolling over tax-free into the person's traditional IRA; plain `{"year", "amount"}` entries remain unchanged.
- CLI: `retiretier-cli compare` text output now includes a `payroll` column between `IRMAA` and `total tax` whenever any compared plan has non-zero employee FICA payroll tax (matching `retiretier-cli plan`'s convention), so visible tax columns sum to `total tax`.
- Desktop app: **Cash buckets** editor group on the **Edit plan → Plan** tab to add, update, and remove named cash buckets, including `tax_treatment` (`ordinary`, `treasury`, `municipal`, `i_bond`), `accrued_interest`, `withdrawal_priority`, and the `exclude_from_withdrawals` ring-fence checkbox.

### Documentation

- Updated `docs/plan-format.md`, `docs/desktop.md`, and `README.md` for cash bucket ring-fencing, Series I savings bond deferral, `pension_lump_sum` pre-rollover crediting, and the `compare` `payroll` column.

## [0.8.0] - 2026-12-19

### Added

- CLI: `retiretier-cli plan` prints the peak IRMAA tier (with the first year it was reached) and a **MAGI and IRMAA by year** block: each year's IRMAA MAGI, the IRMAA tier charged that year, the tax year whose MAGI set it, and the IRMAA surcharge. `retiretier-cli compare` prints each plan's peak IRMAA tier. The year-by-year table is unchanged.
- CLI: `--json` and `--csv` on `plan` and `compare` write the results for other programs. JSON reuses the report data (money in whole cents) and adds `real`, `base_year`, `inflation` and each plan's peak IRMAA tier; CSV (RFC 4180) has a header and one row per year (`plan`) or per plan (`compare`), with MAGI and IRMAA columns, and one row per person per year with `plan --per-person`. `--json` with `--csv` is an error. The report data for each year now also has `magi` and `irmaa_tier`.
- CLI and library: `--real-base-year YYYY` on `plan` and `compare` shows real dollars of any chosen year (it turns `--real` on). `compare --real` uses one base year for every plan, the earliest start year unless `--real-base-year` is given, so plans with different start years compare in the same dollars; the heading and JSON name the base year. New `to_base_year_dollars()` and a `Deflator` base-year constructor; `to_start_year_dollars()` is unchanged.

### Documentation

- `docs/plan-format.md`: new "Supported subset and current limitations" section, plus sections on JSON and CSV output, MAGI and IRMAA in the CLI, and dollars of another base year.
- `docs/desktop.md`: fixed a truncated sentence ("amounts may be typed with `$` and commas.") and removed the stale copy of the document that followed it.

## [0.7.0] - 2026-12-19

### Added

- Plans: optional per-person lump-sum pension direct rollover (`people[].pension_lump_sum`, with `year` and `amount`). In the rollover year, adds `amount` directly into that person's traditional IRA balance with zero federal/state ordinary income, AGI, MAGI, IRMAA, or NIIT impact, raising subsequent year-end balances and future RMDs; works cleanly with `variants` patches to compare an annuity pension against a lump-sum rollover.
- Plans: optional per-person per-account expected return overrides (`people[].traditional_return` and `people[].roth_return`), falling back to `investment_return` when omitted (bit-for-bit identical when unset, and overridden by `returns_by_year` during stress tests).
- Taxes: working-year employee FICA payroll taxes on gross wages (pre-tax 401(k) deferrals do not reduce FICA wages, IRC 3121(v)(1)(A)): per-person Social Security (OASDI) at 6.2% up to `ss.max_taxable_earnings` ($184,500 in 2026, $192,300 in 2027, projected by AWI rounded to nearest $300 thereafter), uncapped 1.45% Medicare (HI), and 0.9% Additional Medicare Tax (Form 8959) on combined household wages over the statutory filing-status threshold ($250,000 MFJ, $125,000 MFS, $200,000 Single/HoH/QSS). Tracked in `PlanYear::payroll` / `PlanYear::payroll_tax`, included in `total_tax`, cash flow, `--real` deflation, HTML report JSON, and `retiretier-cli plan` output when non-zero; retired-only plans ($0 wages) are unchanged.
- Taxes (Wisconsin): married-couple credit (Wis. Stat. s. 71.07(6), Form 1 line 18) on joint returns when both spouses have positive qualified earned income (taxable wages after pre-tax 401(k) deferrals): 3% of the lesser-earning spouse's earned income up to $16,000 (max $480), nonrefundable, and weighed automatically against the 67+ retirement subtraction that bars Wisconsin credits.
- Rules: added `ss.max_taxable_earnings` to `rules/us-federal/2026.json`, statutory FICA rates and Additional Medicare thresholds to `rules/us-federal/2026.json` and `2027.json`, and married-couple credit rules to `rules/us-wi/2026.json`.

## [0.6.0] - 2026-12-19

### Added

- Plans: optional `conversions.source`, which chooses whose traditional account Roth conversions come from in a joint plan: `primary_first` (the default, the behavior so far: the primary's or the survivor's account first, then the spouse's), `older_first`, `younger_first`, `largest_first` (these spill over to the other living spouse), or one person by name, `primary` or `spouse` (only that person's account, with no spillover). Each person's converted amount goes into that same person's Roth account. `variants` patches can set or clear it. Unknown values are rejected. See [docs/plan-format.md](docs/plan-format.md#whose-account-conversions-come-from).
- Output: each year's `people` entries in the report data (and the JSON embedded in the HTML report) now include that person's `traditional_start`, `rmd`, `withdrawn`, `converted`, `roth_withdrawn`, `traditional_end` and `roth_end`. `retiretier-cli plan` prints each person's ending traditional and Roth balances for a joint plan, and `--per-person` adds a year-by-year table for each person. The household totals are unchanged and equal the sum of the per-person balances.

## [0.5.0] - 2026-12-19

### Added

- Plans: multiple named cash buckets (`cash_buckets`) and brokerage buckets (`brokerage_buckets`) with per-bucket `tax_treatment` and `withdrawal_priority`, as backward-compatible alternatives to the single-bucket `cash_balance`/`cash_return` and `brokerage` fields (mutually exclusive with their single-bucket counterparts).
  - Supported `tax_treatment` values: `ordinary` (federal and state taxable interest), `treasury` (U.S. Treasury / Treasury MMF: federal ordinary taxable, included in AGI/MAGI/NIIT/Social Security provisional income, and exempt from state tax via the U.S. government interest subtraction), `municipal` (tax-exempt municipal bond funds: exempt from federal income tax and NIIT, included in Social Security provisional income and IRMAA MAGI, and exempt from state tax only when `state_tax_exempt: true`), and `taxable_equity` (for `brokerage_buckets`: ordinary/qualified dividends, price return, and average-cost realized long-term capital gains/losses on sales).
  - Buckets draw in ascending `withdrawal_priority` order (ties broken by array order); year-end cash surpluses deposit into the first cash bucket.
  - Per-bucket year-by-year breakdowns are tracked in `PlanYear::cash_buckets` and `PlanYear::brokerage_buckets`, deflated by `--real`, included in HTML report data, and summarized by `retiretier-cli plan`, while aggregate cash and brokerage totals keep CLI tables, charts, and the Qt desktop app working seamlessly. See [docs/plan-format.md](docs/plan-format.md#multiple-cash-and-brokerage-buckets).

## [0.4.1] - 2026-12-19

### Added

- Desktop app: the **Edit plan** panel edits the per-person work and Medicare fields: `retirement_date`, `wages`, `traditional_contribution`, `roth_contribution`, `employer_match`, `defer_medicare_until_retirement`, `medicare_start_year`, and `medicare_start_month` (**People**), and the plan's `ssa44_override_years` (a **Form SSA-44 override years** list on **Plan** with Add year and Remove year). A **By year...** button beside each amount that can be given by year (recurring income, deductions, Wisconsin rent, the per-person wages and contributions, and a variant's pension override) opens an editor that switches between one amount every year and a year-by-year list, with add, edit, and remove. Amounts by year stay as they are unless changed there. See [docs/desktop.md](docs/desktop.md#editing).

## [0.4.0] - 2026-12-19

### Added

- Desktop app: annotated charts under **Charts** (**Balances & Tax**, **MAGI & IRMAA**, and **Scenario Comparison**). **MAGI & IRMAA** plots annual MAGI against stepped IRMAA bracket threshold bands for each year's filing status, highlighting IRMAA cliff crossings, Form SSA-44 override years, and hover tooltips with exact MAGI, lookback/SSA-44 MAGI, active tier, cliff headroom, and annual surcharge. **Scenario Comparison** overlays the base plan and scenario variants across four metrics (Portfolio / Ending Wealth, Cumulative Taxes, Annual MAGI, Funded Spending / Cash Flow) with non-overlapping milestone callout pills (per-person retirement, Medicare start / deferral end, Social Security claim, RMD start, IRMAA cliff, Form SSA-44 override, and survivor transition), variant visibility toggles, an annotations toggle, real/nominal dollar support, and high-DPI PNG export. See [docs/desktop.md](docs/desktop.md#what-it-shows).
- Desktop app: **Edit plan** is a tabbed panel (Plan, People, Income, Brokerage, Variants) that edits the plan's fields, recurring income such as pensions, the brokerage account, MAGI history, and scenario variants (add, duplicate, rename, remove, and edit their patches) in the app. **File > Save** (Ctrl+S) commits pending edits, **File > Save As…** saves a copy, and **Edit > Revert unsaved edits** discards them. Uncommitted edits mark the window title with `*` and ask before closing or opening another plan. See [docs/desktop.md](docs/desktop.md#editing).
- Plans: per-person Medicare deferral past 65, for someone who keeps creditable employer health coverage while working past 65. `medicare_start_year` with optional `medicare_start_month` (1-12, default 1), or `defer_medicare_until_retirement: true` tied to that person's `retirement_date` (Medicare starts the first month retired: the retirement month when retiring on the 1st, otherwise the next month). Medicare never starts before the usual month at 65. Before it starts, the person has no Part B premium and no Part B or Part D IRMAA, and a missing MAGI record does not make IRMAA unknown; the start year is prorated by month. The year's notes say when Medicare is deferred and when it starts. Marketplace coverage still ends the month before the usual Medicare month. Invalid combinations are rejected: `defer_medicare_until_retirement` without `retirement_date`, `medicare_start_month` without `medicare_start_year` or outside 1-12, both deferral fields together, and a start before the usual month at 65.
- Plans: `ssa44_override_years`, plan years in which a Form SSA-44 life-changing event (work stoppage or reduction, death of a spouse) lets IRMAA use that year's own MAGI instead of the MAGI from two years back. The year's IRMAA follows its own conversions and withdrawals, including those that fund the surcharge, and is settled by figuring the year again until they agree. IRMAA ceilings (`max_irmaa_tier`) protect the listed year itself, and do not apply two years before a listed year. The year's notes say when Form SSA-44 applied.
- Plans: `recurring_income` fields now accept year-by-year maps (`{"2026": "90000", "2027": "45000"}`) in addition to constant string amounts, with unlisted years treated as 0.
- Plans: per-person `retirement_date`, `wages`, `traditional_contribution`, `roth_contribution`, and `employer_match` for working-to-retired transitions and staggered spouse retirements in a single plan. Pre-tax traditional contributions reduce taxable wages (W-2 Box 1) and add to the traditional balance; Roth contributions stay in taxable wages and add to the Roth balance; employer match adds to the traditional balance.

- Wisconsin's homestead credit (ss. 71.51-71.55, 2026 Schedule H), refundable: for a household with someone 62 or older, or with wages, and household income under $24,680; property taxes and rent counted as property taxes (20% with heat, 25% without) up to $1,460, reduced for household income over $8,060, 80% of the rest, at least $10. Figured as DOR's Tables A and B do; a new real-world fixture checks all 295 rows of both, and found that Table A uses 1,460 / 16,620 unrounded where the statute says 8.785%. Household income adds to Wisconsin income all Social Security, QCDs, Roth withdrawals, nontaxable interest and capital gains with no losses against them (Pub. 127). It bars the 67+ subtraction like the other credits, so each year is figured both ways. In a plan, Roth withdrawals are household income too, so they are sized again with the credit they lower until they settle. `retiretier-cli household` shows Schedule H's lines and reads `income.roth_distributions`; the year's notes show the credit. New 2026 rules cite the statutes, the Schedule H form and instructions, and Pub. 127 (SHA-256 recorded).

### Changed

- Core API (breaking): `WisconsinTax::tax` is now what the household pays after the refundable homestead credit, and can be negative; the net tax after the other credits (Form 1 line 23, deducted on Schedule A) is `net_tax`. `HouseholdIncome` has `roth_distributions`.

## [0.3.0] - 2026-12-16

### Added

- Federal itemizing: Schedule A as on the 2026 form (P.L. 119-21), each year, taken when it beats the standard deduction plus the new charitable deduction for those who do not itemize (Form 1040 line 12f: up to $1,000, $2,000 joint). Medical expenses over 7.5% of AGI; state income and property taxes within the SALT limit ($40,400 in 2026, 101% of the prior year's through 2029, reduced by 30% of MAGI over $505,000 but not below $10,000, then $10,000 from 2030; half married filing separately); mortgage interest; cash gifts within 60% of AGI less the new 0.5%-of-AGI floor; and the IRC 68 limitation near the 37% bracket. Every value is sourced to the statute and the IRS's 2026 draft Schedule A and instructions. See [docs/plan-format.md](docs/plan-format.md#deductions).
- Plans: a `deductions` object (medical expenses, property tax, mortgage interest, gifts to charity, growth), used by federal Schedule A and Wisconsin's credits, and needing no state. The plan adds the premiums it figures to medical expenses: the standard Part B premium for each month on Medicare, the IRMAA surcharges, and Marketplace premiums less the premium tax credit (`medical_premiums` each year). The year's Wisconsin tax is deducted as state income tax on that year's Schedule A. The year's notes say when it itemizes, and when it takes the line 12f deduction.
- `retiretier-cli household`: a `deductions` object in the household file, and the Schedule A lines; `tests/golden/household/example-itemizing.json` is an example.
- Desktop app: the Edit plan panel has a **Deductions** section; **Wisconsin credits** keeps rent. An older file's amounts are edited where the file keeps them.
- Wisconsin's medical care insurance subtraction (s. 71.05(6)(b)35., 38. and 42.; 2026 Schedule SB line 6): the medical care insurance paid in the year, up to Wisconsin income before it. It counts the premiums the plan figures (Part B, IRMAA, Marketplace premiums less the credit) and a new `deductions.medical_insurance_premiums` (Part D, Medigap, dental and vision premiums), which are medical expenses federally too. Schedule WD's capital loss limit is figured after it, and the itemized deduction credit leaves out the share of medical expenses it subtracted (the Form 1 instructions' line 13 worksheet). New 2026 rules cite the statutes (SHA-256 recorded). `retiretier-cli household` reads `deductions.medical_insurance_premiums` and shows the subtraction; the desktop app's Deductions section has the field; the year's notes show the amount.
- Federal charitable carryovers (IRC 170(b)(1)(G)(ii), (d)(1); Treas. Reg. 1.170A-10): cash gifts over 60% of AGI carry to the next 5 years, with the amount the 0.5% floor took in that year (IRC 170(d)(1)(C)). Schedule A line 14 uses them after the year's own gifts, oldest first, within the 60% limit; what is left after 5 years expires. A year that takes the standard deduction still uses them up, and after a death the survivor keeps half. Plans take earlier years' carryover as `deductions.charitable_carryover` (amounts by contribution year) and carry it from year to year (`charitable_carryover_next`, with a note); `retiretier-cli household` reads it and shows line 14 and what carries on. New rule `fed.charitable.carryover_years` (5) cites the statute and the regulation (SHA-256 recorded).
- Golden tests: `tests/golden/reference/reference.py`, the independent reference for the plan and stress golden cases, written from the forms and statutes (exact fractions, rule values only from `rules/`). It reproduces the earlier expected values exactly with `--without-wi-insurance`, made the new ones, and runs as the `golden:reference` test.
- Rules: index `"fixed"`, growth the statute itself sets (`"rate"`), which ignores the scenario's assumptions; a value grown only that way stays `statutory`.
- Release archives: pushing a tag `vX.Y.Z` builds, tests and packages `cmake --install` for Linux x86_64 (CLI and desktop app) and macOS arm64 (CLI), runs each from the unpacked archive, and attaches them with `SHA256SUMS` to the GitHub release, creating it from the changelog section if needed (.github/workflows/release.yml). It checks that the tag matches the CMake version. Run by hand with a tag, it rebuilds the archives for that release.

### Changed

- Results: plans with Medicare or Marketplace coverage count those premiums as medical expenses, so a year can itemize federally, and in Wisconsin subtract them as medical care insurance, so those Wisconsin plans owe less Wisconsin tax (`docs/example-plan.json`: 3,867.48 to 2,955.77 over its years) and the examples' results change.
- Plans: `property_tax`, `medical_expenses`, `mortgage_interest` and `charitable_gifts` belong in `deductions` now; in `wisconsin_credits` they are still read (as deductions, with that object's `growth`), but not in both places.
- Core API (breaking): the expenses moved from `WisconsinCreditInputs` to `HouseholdYear::expenses` (`DeductibleExpenses`; `interest_paid` is now `mortgage_interest`), and `school_property_tax_credit` takes the property tax separately. `household_taxes` (retiretier/household_taxes.hpp) figures the federal and Wisconsin returns together, with the Wisconsin tax on Schedule A. `Bracket` and `Schedule` are now in rules.hpp. `ScheduleA` gains the carryover lines, and `DeductibleExpenses` and `DeductionPlan` a `charitable_carryover`.
- Speed: rule values and rate schedules are parsed once, when a rule set is built, not on every lookup. With the deductions, a stress test takes about 1.1 times as long as before them.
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
