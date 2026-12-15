# Plan file format

`tierline-cli plan <rules-dir> <plan.json>` runs a plan year by year. Amounts
and rates are JSON strings (`"1234.56"`, `"0.05"`), so they stay exact.
Unknown fields are errors. A complete example: [example-plan.json](example-plan.json).

| Field | Meaning |
|---|---|
| `start_year`, `end_year` | First and last plan year (inclusive). Federal rules exist from 2026 (RMD and Social Security rules); Wisconsin from 2026. |
| `filing_status` | `single`, `mfj`, `mfs`, `hoh` or `qss`; the same every year. `lived_with_spouse` for `mfs`. |
| `people` | One person, or two for `mfj` (primary first). |
| `recurring_income` | The same every year (not grown): `wages`, `taxable_interest`, `us_government_interest`, `tax_exempt_interest`, `tax_exempt_interest_wi_exempt`, `pensions_annuities`, `other_ordinary_income`, `adjustments`. |
| `state` | `"us-wi"` or omitted. `wisconsin_exclude_conversions: true` takes the conservative reading of the 67+ subtraction. |
| `conversions` | Roth conversion strategy (below). |
| `magi_history` | `{"2024": {"magi": "...", "filing_status": "mfj"}, ...}`: MAGI already on record. IRMAA looks back two years, so the first two plan years need it; without it IRMAA is reported unknown, never $0. |
| `investment_return` | Annual return on both accounts. |
| `ss_cola` | Assumed Social Security COLA for years with no published `ss.cola` rule. |
| `rules_growth` | `cpi_u`, `chained_cpi_u`, `part_b_premium`, `awi`: growth used to project rules for years with no published file. Omitted = constant dollars. |

Each person:

| Field | Meaning |
|---|---|
| `name`, `birth_date` | `"YYYY-MM-DD"`. `blind` optional. |
| `traditional_balance`, `roth_balance` | Balances on December 31 before `start_year`. |
| `social_security_annual`, `social_security_start_year` | Net annual benefit in `start_year` dollars, received from that year on (whole years). |
| `planned_withdrawals` | `{"2027": "40000"}`: gross withdrawal wanted; the RMD is taken regardless, so the larger of the two. |
| `rmd_applicable_age` | Only needed when the rules leave it unresolved (born in 1959): `73` or `75`. |

Conversion strategies:

| `strategy` | Fields | Converts |
|---|---|---|
| `none` | | nothing |
| `fixed` | `amounts: {"2026": "50000"}` | the amount each year, up to the balance left after withdrawals |
| `fill_bracket` | `fill_rate: "0.12"`, optional `max_irmaa_tier: 0` | the most (whole dollars) that keeps federal taxable income at or under the top of that bracket, and, with `max_irmaa_tier`, IRMAA MAGI within that tier for the premium year two years on (rules for that year, usually projected) |

`first_year` and `last_year` limit any strategy to a window. Conversions come
from the primary's traditional account first, after that year's withdrawals.

## How a year runs

1. Rules for the year: published, or projected from the latest published year.
2. Social Security grows by the published COLA for the year if there is one, otherwise `ss_cola`.
3. RMD: prior year-end balance / Uniform Lifetime divisor for the age reached that year, from the first RMD year. The first-year deferral to April 1 is not used.
4. Roth conversion, per the strategy.
5. Federal tax, state tax, and IRMAA (each person on Medicare, tier from the household MAGI two years back).
6. Balances: withdrawals and conversions at the start of the year, then growth.

Taxes are reported, not paid from the accounts. Not modeled yet: death and
survivor filing, QCDs, spending needs, taxable brokerage accounts, IRMAA
appeals, Part D IRMAA.
