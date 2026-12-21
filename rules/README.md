# Rules data

Tax and benefit rules live here as data, one file per jurisdiction and tax year:

~~~
rules/
  schema/rules.schema.json   JSON Schema (draft-07)
  us-federal/2027.json       2027 federal tax, Medicare Part B / IRMAA, Social Security, RMD
  us-federal/2026.json       2026 federal rate schedules, standard deduction, Part B premium and IRMAA tiers
  us-federal/2025.json       2025 rate schedules only (for the IRS 2025 Tax Table golden test)
  us-wi/2026.json            Wisconsin 2026 rate schedules
  us-wi/2027.json            pending: falls back to 2026 and is flagged stale
~~~

Every rule cites at least one entry in the file's references table. Each reference records source type, document ID, publisher, https URL, effective tax year, retrieved date and the exact locator (section, table or example). The loader (core/src/rules.cpp) refuses any file where a rule has no reference, cites an unknown one, or a reference is missing a required field.

kind is published (a number printed by the agency for that year), statutory (fixed in law or regulation, not indexed) or projected (estimated by RetireTier; must state its method). Projections for other years are built in memory (see below). A file holds a projected value only when the agency has not published a figure the law calls for and RetireTier computes it from the statute and published data, with the computation as its method: the 2026 Wisconsin IRC 68 applicable amounts (wi.itemized_limitation.applicable_amount.*) are the one case.

Do not add a value without an official source. If a year is not published yet, add a pending file with a status_note and fallback_tax_year instead of guessing.

## Future years: indexing

Every rule declares how the law moves it from year to year, so the engine can build rules for years with no published file (core/src/projection.cpp, resolve_rules):

| indexing | meaning | examples |
|---|---|---|
| "none" | fixed in law; carried forward unchanged | SS base amounts ($25k/$32k), 50%/85% inclusion rates, the 15%/20% capital gain rates, the NIIT rate and its $200k/$250k/$125k thresholds (IRC 1411: not indexed), Wisconsin's 30% capital gain subtraction, IRMAA lookback, RMD tables, bracket rates, Wisconsin exemptions and the 67+ retirement subtraction limits |
| "not_projected" | a published outcome with no projection rule; absent in projected years, and looking it up says why | ss.cola, ss.max_benefit_at_fra_monthly |
| index spec | grown by a scenario assumption, then rounded as the statute says | below |

An index spec is {"index", "round", "to"}, plus "fields" for a table (the usd columns to index; other columns, such as rates, are untouched). A table can have several specs, one per index. Index "fixed" is growth the statute itself sets, given as "rate" (such as 101% of the prior year's amount: "rate": "0.01"); it ignores the scenario's assumptions, and a value grown only that way stays kind "statutory". Every other index takes its rate from the scenario, and does not take "rate".

| rule | index | rounding | basis |
|---|---|---|---|
| fed.brackets.* (over) | chained_cpi_u | down to $25 | IRC 1(f)(7) |
| fed.standard_deduction.*, fed.additional_standard_deduction.* | chained_cpi_u | down to $50 | IRC 63(c)(7), 63(f) |
| irmaa.partb.tiers.* (magi_max) | cpi_u | nearest $1,000 | SSA 1839(i)(5) |
| fed.capital_gains.zero_rate_max.*, fed.capital_gains.fifteen_rate_max.* | chained_cpi_u | down to $50 | IRC 1(j)(5)(C); the statute indexes from 2018 amounts (and sets married filing separately at half of joint), so projections from the latest amount are approximate |
| qcd.annual_limit | chained_cpi_u | nearest $1,000 | IRC 408(d)(8)(G); statute indexes from the 2022 $100,000, so projections from the latest amount are approximate |
| irmaa.partb.tiers.* (monthly_addon) | part_b_premium | nearest $0.10 | add-ons are fixed shares of program cost |
| irmaa.partd.tiers.* (monthly_addon) | part_d_premium | nearest $0.10 | shares of the Part D base beneficiary premium, whose growth the Inflation Reduction Act caps at 6% a year through 2029 |
| medicare.partb.standard_premium | part_b_premium | nearest $0.10 | SSA 1839(a)(3) |
| medicare.partb.deductible | part_b_premium | nearest $1 | SSA 1833(b) |
| ss.max_taxable_earnings | awi | nearest $300 | SSA 230(b) |
| ss.quarter_of_coverage | awi | nearest $10 | SSA 213(d) |
| ss.earnings_test.* | awi | nearest $120 (monthly $10) | SSA 203(f)(8) |
| aca.poverty_line.* | cpi_u | nearest $10 | HHS updates the guidelines by CPI-U; approximate |
| wi.brackets.* (over) | cpi_u | nearest $10 | Wis. Stat. 71.06(2e) |
| wi.standard_deduction.* (over, base, minus_over) | cpi_u | nearest $10 | Wis. Stat. 71.05(22); phase-out end points are derived, so projected ones are approximate |
| az.standard_deduction.* | chained_cpi_u | down to $50 | A.R.S. § 43-1041(H): conforms to IRC § 63 federal basic standard deduction |
| fed.salt.limit, fed.salt.phasedown_threshold | fixed, 1% | nearest $0.01 (unrounded in the statute) | IRC 164(b)(7)(B): 101% of the prior year's amount for 2027-2029; both end after 2029 (effective_through), when the $10,000 fed.salt.minimum applies |

The growth rates themselves (cpi_u, chained_cpi_u, part_b_premium, awi, part_d_premium) are scenario assumptions, never rules data. All zero is "constant dollars" and reproduces the last published values exactly. A projected value has kind "projected", keeps the base value's references, and records its method ("projected from 2027 over 2 years (chained_cpi_u 3%/yr, rounded down to $50.00)"); a calculation's Trace reports it.

aca.applicable_percentage is published by the IRS each year from premium growth against income growth, which has no scenario assumption here: it is carried forward unchanged ("none"), and its note says so.

Known simplifications: indexing compounds the last published amount rather than re-deriving from each statute's original base and index month, so projections can differ from the eventual published figure by a rounding step. The $500k/$750k IRMAA top-tier bounds are indexed only from 2028 under the statute; projecting from 2027 indexes them like the others.

A rule with an "effective_through" year (a sunset) is dropped from projected years after it, and a published file may not list it for a later year. Calculations tell "expired" (the provision is no longer law: for example, the senior deduction is $0 from 2029) apart from "missing" (an error).

Inspect any year with: retiretier-cli resolve rules us-federal 2030 --chained-cpi-u 0.025 --cpi-u 0.025 --part-b 0.05
