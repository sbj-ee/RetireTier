# Plan file format

> Plans may be stored as plain JSON or encrypted with a passphrase (`.rtplan`, Argon2id + XChaCha20-Poly1305), with optional encrypted backups/exports, offline-by-default privacy controls, and opt-in OS keychain unlock. See [docs/encryption.md](encryption.md).

`retiretier-cli plan <rules-dir> <plan.json>` runs a plan year by year.
`retiretier-cli compare <rules-dir> <plan.json>` runs it and its variants side
by side. Add `--real` to either to show the results in start-year dollars,
or `--real --real-base-year YYYY` for dollars of another year
([below](#start-year-dollars)). `--json` or `--csv` writes the results for
other programs ([below](#json-and-csv-output)). Amounts and rates are JSON strings (`"1234.56"`, `"0.05"`), so they
stay exact. Unknown fields are errors. Examples:
[example-plan.json](example-plan.json) (taxes only),
[example-compare.json](example-compare.json) (spending and variants) and
[example-brokerage.json](example-brokerage.json) (a brokerage account and the
order of withdrawals) and [example-aca.json](example-aca.json) (Marketplace
coverage before Medicare and the premium tax credit).

| Field | Meaning |
|---|---|
| `start_year`, `end_year` | First and last plan year (inclusive). Federal rules exist from 2026 (partial 2025); Wisconsin from 2026; Arizona, Florida, Tennessee, and Texas from 2025. |
| `filing_status` | `single`, `mfj`, `mfs`, `hoh` or `qss`; the same every year until a death. `lived_with_spouse` for `mfs`. |
| `survivor_filing_status` | After a death: `single` (default) or `qss` (only with a dependent child; used for the two years after the year of death, then `single`). |
| `people` | One person, or two for `mfj` (primary first). |
| `recurring_income` | Household income outside the plan's accounts and Social Security (nominal, not grown): `wages`, `taxable_interest`, `us_government_interest`, `tax_exempt_interest`, `tax_exempt_interest_wi_exempt`, `pensions_annuities`, `other_ordinary_income`, `adjustments`, `ordinary_dividends`, `qualified_dividends` (part of `ordinary_dividends`), `long_term_capital_gains`, `short_term_capital_gains` (net gains received in cash, non-negative). Each field may be a constant string amount (the same every year) or a year-by-year map `{"2026": "90000", "2027": "45000"}` (unlisted years are 0). |
| `capital_loss_carryover` | Capital loss carryovers into `start_year`, as positive amounts: `short_term`, `long_term` (federal, Schedule D lines 6 and 14) and `wi_short_term`, `wi_long_term` (Wisconsin keeps its own, Schedule WD lines 7 and 16). Default 0. |
| `state` | `"us-wi"` (Wisconsin), `"us-az"` (Arizona), `"us-fl"` (Florida), `"us-tn"` (Tennessee), `"us-tx"` (Texas), or omitted (federal only). `wisconsin_exclude_conversions: true` applies only to `"us-wi"` and takes the conservative reading of Wisconsin's 67+ subtraction. |
| `deductions` | Expenses that can be itemized: federal Schedule A, and Wisconsin's itemized deduction, school property tax and homestead credits (below). |
| `wisconsin_credits` | Rent, for Wisconsin's school property tax and homestead credits (below). Needs `state` `"us-wi"`. |
| `conversions` | Roth conversion strategy (below). |
| `magi_history` | `{"2024": {"magi": "...", "filing_status": "mfj"}, ...}`: MAGI already on record. IRMAA looks back two years, so the first two plan years need it; without it IRMAA is reported unknown, never $0. |
| `ssa44_override_years` | `[2028, 2029]`: plan years in which a life-changing event (Form SSA-44: work stoppage or reduction, death of a spouse, and others) lets IRMAA use that year's own MAGI instead of the MAGI from two years back. Each year must be a plan year, listed once. Omitted or empty: every year uses the two-year lookback. |
| `investment_return` | Annual return on both accounts. |
| `ss_cola` | Assumed Social Security COLA for years with no published `ss.cola` rule. |
| `rules_growth` | `cpi_u`, `chained_cpi_u`, `part_b_premium`, `awi`, `part_d_premium`: growth used to project rules for years with no published file. Omitted = constant dollars. `part_d_premium` moves the Part D IRMAA add-ons, which follow the Part D base beneficiary premium (its growth is capped at 6% a year through 2029). |
| `spending` | After-tax spending in `start_year` dollars. Turns on the cash-flow model (below); `"0"` pays taxes only. Without it, taxes are only reported. |
| `spending_growth` | Annual growth of spending. |
| `spending_guardrails` | `{"band": "0.20", "adjustment": "0.10", "no_raise_after_loss": true}` (each optional; these are the defaults but the last, which is `false`): cut spending by `adjustment` in a year whose withdrawal rate is more than `band` above the plan's own, raise it by `adjustment` when it is more than `band` below; needs `spending`. They act on returns other than the plan's, as in the stress test ([stress-test.md](stress-test.md#spending-guardrails)). |
| `cash_balance`, `cash_return` | A cash / taxable account and its interest rate; the interest is taxable each year. |
| `cash_buckets` | Optional array of named cash buckets with per-bucket `tax_treatment` and `withdrawal_priority` (below); mutually exclusive with `cash_balance`/`cash_return`, needs `spending`. |
| `brokerage` | A taxable brokerage account (below); needs `spending`. |
| `brokerage_buckets` | Optional array of named brokerage buckets with per-bucket `tax_treatment` and `withdrawal_priority` (below); mutually exclusive with `brokerage`, needs `spending`. |
| `health_premium_growth` | Annual growth of Marketplace premiums, apart from age. Required with Marketplace coverage. See [aca.md](aca.md). |
| `inflation` | Annual inflation that `--real` and the report take out to show start-year dollars (below). Default: `rules_growth.cpi_u`. It is also the inflation the growth rates assume, for `inflation_by_year`; it changes nothing else. |
| `inflation_by_year` | `{"2027": "0.06", ...}`: the inflation during those years (plan years), when it differs from `inflation`. See [Inflation by year](#inflation-by-year). |
| `withdrawal_order` | `brokerage_first` (default) or `traditional_first`: which funds spending first after income and the cash account. Roth is always last, unless `withdrawal_limits` bring it forward. |
| `withdrawal_limits` | Limits on the income that spending withdrawals and sales may create; Roth pays past them (below). Needs `spending`. |
| `ending_traditional_tax_rate` | Tax rate assumed on traditional money left at the end, for the after-tax ending value. |
| `ending_capital_gains_tax_rate` | Tax rate assumed on the brokerage account's unrealized gain at the end. Default 0: heirs get a step-up in basis. |
| `heir_marginal_rate` | The heir's marginal income tax rate on inherited traditional money, for the after-tax estate to heirs (below). Default `"0.24"`. |
| `estate` | What the estate holds beyond the plan's accounts, its deductions and lifetime taxable gifts, for the federal estate tax (below). |
| `mortgages` | Optional array of fixed-rate mortgages already owed on December 31 before `start_year` (below). Needs `spending`. |
| `life_events` | Optional array of real estate and big one-off life events by year: home purchases, home sales, mortgage payoffs, one-off expenses and inflows, and cash moved to brokerage (below). Needs `spending`. |
| `stress_test` | The desktop app's stress test settings for this file ([below](#stress-test-settings)). They change no plan's figures. |
| `name`, `variants` | For `compare`: the base plan's name, and `[{"name": ..., "patch": {...}}]`, each with an optional `"description"` (your own note, like the plan's). Each variant is the base with the patch applied as a JSON merge patch (RFC 7386): objects merge, `null` removes a field. |

Each person:

| Field | Meaning |
|---|---|
| `name`, `birth_date` | `"YYYY-MM-DD"`. `blind` optional. |
| `traditional_balance`, `roth_balance` | Balances on December 31 before `start_year`. |
| `rule_of_55_balance`, `separation_year` | Optional Rule of 55 (IRC § 72(t)(2)(A)(v)): portion of `traditional_balance` held in the separating employer's 401(k)/403(b) (not IRAs), exempt from the 10% early-withdrawal penalty when separating from service in or after the calendar year turning 55. `separation_year` defaults to `retirement_date` year when set. |
| `roth_contribution_basis` | Optional direct Roth contribution basis (default `$0`) as of December 31 before `start_year`. Under IRC § 408A(d)(4) and Treas. Reg. § 1.408A-6, direct contribution basis (plus ongoing working-year `roth_contribution`) is withdrawn first tax- and penalty-free at any age; earnings withdrawn before age 59½ incur ordinary income tax plus the 10% penalty. |
| `sepp` | Optional IRC § 72(t)(2)(A)(iv) Substantially Equal Periodic Payments: `{"start_year": 2026, "method": "fixed"|"rmd"|"fixed_amortization", "annual_amount": "20000", "initial_balance": "400000", "interest_rate": "0.05"}`. Continues until the later of 5 years or age 59½ (`early_withdrawal.sepp_min_years`, IRS Notice 2022-6); exempts the scheduled SEPP withdrawal from the 10% penalty (excess withdrawals are penalized). |
| `social_security_annual`, `social_security_start_year` | Net annual benefit in `start_year` dollars, received from that year on (whole years). |
| `social_security_pia`, `social_security_claim_age`, `survivor_benefit_age` | Instead of the two above: the PIA a month and a claiming age (`"62"` to `"70"`, or `"66y6m"`), from which the benefit is worked out month by month, with the spouse's and survivor benefits. Both people or neither. See [social-security.md](social-security.md). |
| `late_spouse` | One-person plans: a spouse who died before `start_year`, for a survivor benefit: `birth_date`, `death_date`, `social_security_pia` (a month, in `start_year` dollars), and `social_security_claim_age` if they had claimed. Needs this person's own `social_security_pia` and `social_security_claim_age`. See [social-security.md](social-security.md#already-widowed). |
| `planned_withdrawals` | `{"2027": "40000"}`: gross withdrawal wanted; the RMD is taken regardless, so the larger of the two. |
| `rmd_applicable_age` | Only needed when the rules leave it unresolved (born in 1959): `73` or `75`. |
| `qcd_annual`, `qcds` | Qualified charitable distributions: every year, or `{"2027": "5000"}` by year (wins). Only from the year the person reaches 70½ by December 31, at most `qcd.annual_limit` (per person), counted toward the RMD, not taxable. |
| `death_date` | Joint plans, one person at most. |
| `marketplace_benchmark_premium`, `marketplace_premium`, `marketplace_from` | Marketplace health insurance before Medicare: the monthly benchmark (second-lowest-cost silver) premium and the premium of the plan bought, for this person in the start year, and the first month of coverage. The premium tax credit is worked out each year as on Form 8962. See [aca.md](aca.md). |
| `medicare_part_d` | `true` (default) or `false`: whether the person has Part D drug coverage (a drug plan, or Medicare Advantage with drug coverage) while on Medicare. With it, the Part D IRMAA add-on is paid along with Part B's. |
| `retirement_date` | Optional `"YYYY-MM-DD"` when this person stops working. Scalar `wages` and workplace contributions below are prorated by working months in that year (retiring on the 1st of a month means retired before that month starts, so `month - 1` working months; any later day works through that month) and drop to 0 in later years. Explicit by-year maps are used as given in any working year and drop to 0 once fully retired or after `death_date`. |
| `medicare_start_year`, `medicare_start_month` | Optional Medicare deferral past 65, for someone who keeps creditable health coverage from current work (their own or a spouse's) past 65. `medicare_start_year` is the year Medicare starts, and `medicare_start_month` (1-12, default 1) its first month. Before that month there is no Part B premium and no Part B or Part D IRMAA. The start cannot be before the usual Medicare month at 65 (the birthday month, or the month before for a birthday on the 1st). `medicare_start_month` needs `medicare_start_year`. |
| `defer_medicare_until_retirement` | `true` or `false` (default): Medicare starts the first month this person is retired, by `retirement_date`'s convention: the retirement month when retiring on the 1st, otherwise the month after. Never before the usual month at 65, so retiring before 65 changes nothing. Needs `retirement_date`, and cannot be combined with `medicare_start_year`. In a year Medicare is deferred, the notes say so and when it starts. Marketplace coverage is not extended: it still ends the month before the usual Medicare month at 65. |
| `wages` | Optional gross annual wages for this person (before pre-tax 401(k) deferral), as a constant string or `{"2026": "120000"}` by year. Summed into household wages (less `traditional_contribution`) and cash flow (less `traditional_contribution` and `roth_contribution`). Subject to employee FICA payroll taxes on gross wages (pre-tax 401(k) deferrals do not reduce FICA wages): 6.2% OASDI per person up to `ss.max_taxable_earnings` ($184,500 in 2026, $192,300 in 2027, indexed by AWI rounded to nearest $300 thereafter), uncapped 1.45% Medicare, and 0.9% Additional Medicare Tax (Form 8959) on combined household wages over $250,000 MFJ / $125,000 MFS / $200,000 Single, HoH, or QSS. With `social_security_pia`, wages before full retirement age withhold benefits under the earnings test (see [social-security.md](social-security.md#working-while-receiving-benefits-the-earnings-test)). |
| `traditional_contribution`, `roth_contribution`, `employer_match` | Optional pre-retirement workplace plan contributions (constant string or by-year map). `traditional_contribution` lowers taxable wages and cash flow and adds to `traditional_balance` at year end; `roth_contribution` stays in taxable wages, lowers cash flow, and adds to `roth_balance` at year end; `employer_match` adds to `traditional_balance` at year end with no tax or cash-flow effect. Employee contributions cannot exceed `wages`. |
| `pension_lump_sum` | Optional tax-free direct rollover of a lump-sum pension into this person's traditional IRA: `{"year": 2027, "amount": "250000"}`, with optional `"crediting_rate": "0.04"` (annual pre-rollover growth rate, default `"0"`, non-negative) and `"as_of_year": 2026` (valuation year, default `start_year`, must be `<= year` and within 100 years of `year`), or `null` to clear in a variant. When `crediting_rate > 0`, `amount` compounds annually for `year - as_of_year` years before rolling over directly into this person's traditional balance at the end of `year` with zero ordinary income, AGI, MAGI, IRMAA, or NIIT impact, raising subsequent year-end balances and future RMDs. `year` must fall within `start_year`..`end_year` and not after `death_date`. |
| `traditional_return`, `roth_return` | Optional per-account annual expected return overrides for this person's traditional and Roth balances (e.g. `"0.05"` and `"0.08"`, or `null` to inherit). When omitted, both accounts use the plan's `investment_return`. During stress tests (`returns_by_year`), the historical sequence return overrides per-account rates for that year. |
| `traditional_stock_share`, `roth_stock_share` | Optional, `"0"` to `"1"`: the account's share in stocks in a stress test on market history, the rest in 10-year Treasuries ([stress-test.md](stress-test.md#a-stock-share-for-each-account)). Omitted or `null`: the stress test's `--stocks`. A plan run doesn't use it. |

The brokerage account (held jointly in a joint plan):

| Field | Meaning |
|---|---|
| `balance`, `basis` | Market value and total cost basis on December 31 before `start_year`. |
| `dividend_yield` | Dividends as a share of the start-of-year value, paid out in cash (not reinvested). |
| `qualified_share` | Share of dividends that are qualified (default `"1"`). |
| `price_return` | Annual growth of what is left after sales, dividends aside. |
| `stock_share` | Optional, `"0"` to `"1"`: the account's share in stocks in a stress test on market history (default: the test's `--stocks`). Its price return is then that mix's return less `dividend_yield`. A plan run doesn't use it. |
| `planned_sales` | `{"2026": "1000000"}`: the least to sell that year, at the start of the year (all of the account if it holds less), such as a concentrated position sold at once or spread over years. Spending can sell more; what it doesn't need goes to the cash account. `withdrawal_limits` don't hold it back. Compare a one-year sale with a spread one as variants: a large gain in one year can bring AMT (below), the 20% rate and the net investment income tax. |
| `step_up_at_death` | Required with a `death_date`: `half` (the decedent's half steps up to value, joint tenancy in a common-law state, IRC 2040(b)), `full` (community property, including Wisconsin marital property, IRC 1014(b)(6)), or `none`. The step-up uses the account's value at the end of the year of death. |
| `lot_method` | `average` (default), `fifo` or `hifo`: which lots a sale takes (below). |
| `lots` | Optional tax lots held before `start_year`: `[{"acquired": 2012, "balance": "60000", "basis": "20000"}, ...]` (`basis` defaults to `balance`; `acquired` is a year before `start_year`). With lots, `balance` and `basis` are their totals: leave them out, or give the same totals. |
| `harvest_losses` | Tax-loss harvesting at each year-end (below): a lot down by at least this share of its basis is sold (`"0"`: any loss). Unset: none. |
| `harvest_gains` | `true`: tax-gain harvesting at each year-end in the 0% bracket (below). Default `false`. |

### Lots, short-term gains and harvesting

With `lot_method` `average` (the default), a sale's basis is its share of the
account's average basis, and every gain is long-term, as before. With `fifo`
a sale takes the oldest lots first; with `hifo` it takes the lots with the
highest cost for their value first, which usually realizes the least gain
(specific identification: you name the lots sold to the broker; IRS Pub. 550,
"Identifying Stock or Bonds Sold"). Part of a lot sold takes its share of that
lot's basis. Without `lots`, the account is one lot bought before the plan.
Money put in during the plan (a life event's deposit) is a new lot, bought at
the start of its year.

The plan works in years, so purchases and sales are at the start of a year
(sales for spending, deposits) or at its end (harvests). A lot is long-term
when sold more than a year after it was bought (IRC 1222): a lot bought at
the start of a year is long-term from the end of the next year, one bought at
year-end from the start of the year after next; a lot in `lots` counts as
bought at the start of its `acquired` year. A short-term gain is ordinary
income; a short-term loss nets against short-term gains first (Schedule D).

**Tax-loss harvesting** (`harvest_losses`): at each year-end, every lot whose
loss is at least that share of its basis is sold, and the money put in a
similar fund that isn't substantially identical, so the wash sale rule (IRC
1091) doesn't disallow the loss. That is an assumption: buying the same
security within 30 days before or after would disallow it. The loss counts in
that year's taxes, short- or long-term by how long the lot was held; the new
lot's basis is its value, and its holding period starts over. With `average`,
the whole account is harvested when it is down by that share.

**Tax-gain harvesting** (`harvest_gains`): at each year-end, long-term gains
are realized and the money bought back at once (the wash sale rule is only for
losses), as far as the household's taxable income stays within the 0%
long-term capital gain bracket (IRC 1(h)(1)(B); `fed.capital_gains.zero_rate_max`)
and, with a `fill_bracket` conversion, under its IRMAA or ACA cap. It comes
after the year's conversion, so a conversion fills the bracket first. The
lots with the most gain for their value go first; the basis rises by the
gain, so later sales realize less. The gain is free of federal income tax,
but it can raise Social Security taxation, state tax (Wisconsin taxes 70% of
a long-term gain), IRMAA two years later and Marketplace premiums, and it
uses up a capital loss carryover. Compare with and without it as variants.

Neither harvest runs in the year of a death; that year-end, each lot steps
up instead (`step_up_at_death`), and the survivor's lots count as long-term.
Each year reports `realized_gain` (the sales' long-term gain),
`realized_short_term_gain`, `harvested_loss`, `harvested_loss_short_term` and
`harvested_gain`, and the notes describe each harvest. In `brokerage_buckets`
the same fields are on `taxable_equity` buckets.

A sale below basis realizes a loss. Each year's gains
and losses are netted with the carryovers in, as on Schedule D:

- A net gain is taxed as usual. The 0/15/20% rates apply to the long-term
  gain that is left after any short-term loss (IRC 1(h)).
- A net loss offsets up to $3,000 of other income ($1,500 married filing
  separately; IRC 1211(b)). That deduction also reduces net investment income
  for the NIIT (Reg. 1.1411-4(d)(3) Example 1).
- The rest carries to the next year with its character (IRC 1212(b),
  Capital Loss Carryover Worksheet). When taxable income would be below
  zero, the unused part of the $3,000 carries over too.
- Wisconsin runs its own Schedule WD. It excludes 30% of the long-term gain
  that survives netting. A loss is allowed up to the smallest of $3,000
  ($1,500 married filing separately) and Wisconsin income without capital
  gains and losses. Wisconsin keeps its own carryovers.

Each year reports the gain or loss and the carryovers left for the next year.

## Multiple cash and brokerage buckets

Instead of a single `cash_balance`/`cash_return` or single `brokerage` object, a
plan with `spending` may specify `cash_buckets` and/or `brokerage_buckets`
arrays (mutually exclusive with their single-bucket counterparts). Existing
single-bucket plans remain fully supported and simulate identically.

Each entry in `cash_buckets` (drawn before brokerage/traditional; year-end
cash surpluses deposit into the first non-excluded, non-I-bond cash bucket,
falling back to the first non-excluded bucket or bucket 0):

| Field | Meaning |
|---|---|
| `name` | Required non-empty string, unique within `cash_buckets`. |
| `balance` | Starting balance on December 31 before `start_year` (default `"0"`, non-negative). |
| `interest_rate` | Annual interest rate (default `"0"`, above `"-1"`). |
| `tax_treatment` | `ordinary` (default), `treasury`, `municipal`, or `i_bond` (below). |
| `state_tax_exempt` | `true` or `false` (default): for `municipal` buckets only (`true` for in-state municipal funds exempt from state tax; `false` for national municipal funds). |
| `withdrawal_priority` | Integer (default `0`): lower values are drawn first when covering shortfalls; ties break by array order. |
| `exclude_from_withdrawals` | `true` or `false` (default): when `true`, ring-fences the bucket from automatic spending and conversion-tax withdrawals (e.g., an earmarked reserve). Its interest compounds inside the bucket (still taxed per `tax_treatment`) and counts toward ending cash and net worth. |
| `accrued_interest` | Optional money amount (default `"0"`, `i_bond` only, non-negative and `<= balance`): unrealized federal-deferred interest already embedded in the starting `balance`. |

Each entry in `brokerage_buckets` (drawn during the brokerage phase according to
`withdrawal_order` and `withdrawal_limits`):

| Field | Meaning |
|---|---|
| `name` | Required non-empty string, unique within `brokerage_buckets`. |
| `balance` | Market value on December 31 before `start_year` (default `"0"`, non-negative). |
| `basis` | Total cost basis on the same date (defaults to `balance` if omitted; non-negative). |
| `tax_treatment` | `taxable_equity` (default), `ordinary`, `treasury`, or `municipal` (below). |
| `state_tax_exempt` | `true` or `false` (default): for `municipal` buckets only. |
| `dividend_yield` / `interest_rate` | Annual cash payout rate as a share of start-of-year balance (give one or the other, not both; default `"0"`, non-negative). |
| `qualified_share` | For `taxable_equity` only: share of dividends that are qualified (default `"1"`). |
| `price_return` | Annual growth of remaining holdings after sales, payout aside (default `"0"`, above `"-1"`). |
| `stock_share` | For `taxable_equity` only: as on `brokerage`. |
| `withdrawal_priority` | Integer (default `0`): lower values are drawn first; ties break by array order. |
| `step_up_at_death` | Required with a `death_date` when `balance > 0`: `half`, `full`, or `none`. |
| `lot_method`, `lots`, `harvest_losses`, `harvest_gains` | For `taxable_equity` only, as on `brokerage` (above). Life-event deposits go into the first `taxable_equity` bucket. |

Per-bucket `tax_treatment` rules:

- `ordinary`: ordinary taxable interest (federal ordinary income, NIIT, IRMAA MAGI, Social Security provisional income, and state taxable income).
- `treasury`: U.S. Treasury / Treasury money-market interest — federal ordinary taxable (included in AGI, NIIT, Social Security provisional income, and IRMAA MAGI), **exempt from state income tax** (subtracted as U.S. government interest on Wisconsin returns).
- `municipal`: tax-exempt municipal bond interest — **exempt from federal income tax and NIIT**, **included in Social Security provisional income and IRMAA MAGI**, and exempt from state income tax only when `state_tax_exempt: true` (national funds with `state_tax_exempt: false` are added back on Wisconsin returns).
- `i_bond` (`cash_buckets` only): Series I savings bonds — **always exempt from state income tax** (subtracted as U.S. government interest on Wisconsin returns) and **federal ordinary interest is deferred until redemption**. Annual interest compounds inside the bucket into deferred interest with zero annual federal tax or MAGI impact while held; on partial or full withdrawal, federal ordinary interest is recognized pro-rata (`withdrawn × deferred_interest / balance`, or exact remaining deferred interest on full redemption) and included in federal taxable interest, AGI, NIIT, Social Security provisional income, and IRMAA MAGI.
- `taxable_equity` (`brokerage_buckets` only): ordinary and qualified dividends, price growth, and realized capital gains/losses on sales (average cost, all long-term, unless the bucket sets `lot_method`).

Conversion strategies:

| `strategy` | Fields | Converts |
|---|---|---|
| `none` | | nothing |
| `fixed` | `amounts: {"2026": "50000"}` | the amount each year, up to the balance left after withdrawals |
| `fill_bracket` | `fill_rate: "0.12"`, optional `max_irmaa_tier: 0` and `max_aca_income_percent: 400` | the most (whole dollars) that keeps ordinary taxable income (taxable income less qualified dividends and long-term gains) at or under the top of that bracket, and, with `max_irmaa_tier`, IRMAA MAGI within that tier for the premium year two years on (rules for that year, usually projected), and, with `max_aca_income_percent`, household income for the premium tax credit at or under that percentage of the poverty line in years with Marketplace coverage |

`first_year` and `last_year` limit any strategy to a window. Conversions come
from the primary's traditional account first, after that year's withdrawals,
unless `source` says otherwise (below).
Qualified dividends and long-term gains stack above ordinary income, so a
conversion that fills the 12% bracket can push them from the 0% rate into 15%:
the conversion's real cost includes that.

### Whose account conversions come from

Optional `conversions.source` chooses, in a joint plan, whose traditional
account a conversion comes from. Each person's converted amount goes into
that same person's Roth account. It also works in `variants` patches, so
`compare` can put sources side by side; a patch of `null` clears it.

| `source` | Converts from |
|---|---|
| omitted, or `primary_first` | The primary's (or, after a death, the survivor's) account first, then the other living spouse's. This is the behavior of plans written before this field existed. |
| `older_first` | The older living spouse's account first (by birth date), then the younger's. |
| `younger_first` | The younger living spouse's account first, then the older's. |
| `largest_first` | The living spouse with the larger traditional balance left after that year's withdrawals first, then the other. |
| a person's `name`, `primary` (the first person) or `spouse` (the second) | Only that person's account. The conversion is limited to what that person has left after their withdrawals; the rest is not converted from the other spouse. |

Ordering strategies (`primary_first`, `older_first`, `younger_first`,
`largest_first`) draw across both living spouses. Ties (same birth date or
same balance) keep the primary-first order. After the year of death only the
survivor is living, so every ordering strategy uses the survivor's account,
and naming the deceased converts nothing.

Choosing the source changes whose later RMDs shrink. For an age-gapped
couple, converting from the older spouse's account first lowers the RMDs
that start sooner. The household's total conversion, tax and IRMAA are the
same whichever source is used, unless the chosen source cannot supply the
whole conversion.

```json
"conversions": {"strategy": "fill_bracket", "fill_rate": "0.12", "source": "older_first"}
```

Any other value, an unknown name, or `spouse` in a plan that is not joint,
is an error.

### Per-person balances in the output

Each year of a result keeps each person's traditional and Roth balances,
RMDs, withdrawals and conversions (`PlanYear::people`). The household
`traditional_end` and `roth_end` are the sums of the per-person balances,
in nominal and in start-year dollars. After the year of death the deceased's
accounts are rolled into the survivor's, so the deceased's balances are 0.

In the report data, each entry of a year's `people` has `name`, `age`,
`alive`, `traditional_start`, `rmd`, `withdrawn`, `converted`,
`roth_withdrawn`, `traditional_end` and `roth_end` (money in cents).
`retiretier-cli plan` prints each person's ending traditional and Roth
balances for a joint plan, and `--per-person` adds a year-by-year table for
each person (see [report.md](report.md)).

## Start-year dollars

A plan runs in nominal dollars: each year's own. Over 15 or 30 years that
makes years hard to compare: at 2.5% inflation a dollar in 2056 buys about
half what it does in 2026. `--real` (on `plan`, `compare` and `claiming`) and
the report's toggle show every figure in start-year dollars instead:

- an amount paid during year Y (tax, spending, Social Security, a withdrawal,
  a balance at the start of the year) is divided by (1 + inflation) once for
  each year after the start year: Y − start_year times;
- a balance at the end of year Y is divided once more, since it is the
  balance at the start of Y + 1 (the stress test values its ending balances
  the same way);
- totals are the sums of the converted years.

Each amount is rounded to the cent once; the factors carry 18 decimals. The
inflation is the plan's `inflation`, or else `rules_growth.cpi_u`, at a
constant rate; `--real` warns when both are zero, as the figures are then
nominal. `compare` uses the first plan's inflation for every variant, so
they stay comparable, and so does one base year ([below](#dollars-of-another-base-year)). Not converted: the amounts quoted in the year's notes,
and the tax inputs behind the federal and Wisconsin returns, which stay as
filed.

With `spending_growth` equal to `inflation`, spending is the same in every
year in start-year dollars (to the cent), which is a quick check.

With `inflation_by_year`, each year's own inflation is taken out in place
of `inflation` for the years it lists.

### Stress test settings

`stress_test` holds what the desktop app's Stress test tab starts with when
the plan is opened. **Save with plan** on that tab writes it. The command line
doesn't use it, and a variant can't have its own. Every field is optional:

| Field | Meaning |
|---|---|
| `stocks` | The share in stocks, `"0"` to `"1"`. Default `"0.6"`. The app shows whole percents. |
| `fees` | Yearly fees as a share of the balance, `"0"` to `"0.1"`. Default `"0"`. |
| `method` | `historical` (default), `bootstrap` or `parametric`. |
| `historical_inflation` | `true` or `false` (default). |
| `runs`, `seed` | For `bootstrap` and `parametric`: 10 to 100000 runs (default 1000), and a seed from 1 (the default). |
| `mean_return`, `volatility` | For `parametric`: `"-0.2"` to `"0.3"` (default `"0.07"`) and `"0"` to `"0.6"` (default `"0.12"`). |

### Inflation by year

`inflation_by_year` gives the inflation during some years, when it differs
from the plan's `inflation` (by default `rules_growth.cpi_u`), the
inflation the plan's growth rates assume. Growing into the year after one
it lists, every inflation-linked rate g becomes
(1 + g) x (1 + that year's inflation) / (1 + `inflation`) - 1, rounded to 9
decimal places:

- spending (`spending_growth`), the deductible expenses and rent that grow,
  Marketplace premiums (`health_premium_growth`), and the estate's debts and
  charitable bequest;
- the Social Security COLA (`ss_cola`), in years without a published one;
- the projection of rules for years with no published file
  (`rules_growth`): brackets, the standard deduction, IRMAA tiers and so on
  follow the inflation that happened, as indexing does. Values the statute
  grows by a fixed rate (the SALT limit's 1%) are not shifted.

So a 6% year with 2.5% assumed raises the next year's spending, COLA and
brackets by about 6% instead of 2.5%. Published rules and COLAs stay as
published. Not changed: investment returns (set them yourself, or let the
stress test do it), recurring income such as a pension without a COLA, the
fixed thresholds of the law (the Social Security tax thresholds, the NIIT
threshold, the $3,000 capital loss limit), cost basis, and mortgage
payments. Those are what high inflation erodes or taxes.

The stress test can take each year's inflation from history:
[stress-test.md](stress-test.md#historical-inflation).

### Dollars of another base year

`--real-base-year YYYY` (on `plan` and `compare`) shows the results in
dollars of that year instead of the start year. It turns `--real` on by
itself. Years after the base year are deflated, and years before it are
inflated, by the same constant inflation; the base year itself is
unchanged. The year must be four digits, from 1900 to 2200.

`compare --real` always uses one base year for every plan: the earliest
`start_year` among the plan and its variants, or the year given with
`--real-base-year`. So variants that start in different years are compared
in the same dollars. When every plan starts in the same year, this is the
start year, as before. The table heading names the base year, for example
`(whole 2026 dollars at 2.50% inflation)`, and `--json` reports it in
`base_year`.

## Comparing plan files

```sh
retiretier-cli compare rules retire-early.json retire-later.json
retiretier-cli compare rules retire-early.json retire-later.json --variants --json
```

With two files or more, `compare` puts their base plans side by side, and
`--variants` adds their variants. It is the desktop app's **Compare Plans**:

- Figures are for the years every plan covers, in dollars of the first of them
  when every plan sets `inflation`, each at its own rate. So `--real` and
  `--real-base-year` aren't used, nor is `--heir-rate`.
- Notes say what keeps the plans from being like for like: different years,
  spending, savings, returns, inflation, or `ending_traditional_tax_rate`.
  When they spend different amounts, no plan is called the best.
- It then lists where the plans' choices and assumptions differ, and what is
  the same.
- `--json` has the same rows, in `results` (cents, in the order of `plans`) and
  `inputs` (text), with `best`, `summary` and `cautions`. `--csv` has one
  column per plan and one row per line, with the notes on standard error. Both
  differ from the output for one file, described next.

## JSON and CSV output

`retiretier-cli plan` and `retiretier-cli compare` can write their results
for other programs instead of the table. `--json` and `--csv` cannot be
used together.

- `--json` writes one JSON document. Money is in whole cents, as in the
  report data ([report.md](report.md)). The top level has `command`,
  `real` (whether `--real` was used), `base_year` and `inflation` (the
  real-dollar base year and rate, or `null`), and `money_unit`. `plan`
  puts the result in `plan`, `compare` lists every plan in `plans`. Each
  plan has its totals, ending balances, `peak_irmaa_tier` (with
  `peak_irmaa_tier_year`), and a `years` list. Each year has `magi` (IRMAA
  MAGI: AGI plus tax-exempt interest), `irmaa_tier` (the tier charged that
  year, `null` when unknown), the taxes, balances, buckets and each
  person's balances.
- `--csv` writes RFC 4180 CSV: a header row, then one row per year for
  `plan`, or one row per plan for `compare`. Money is in dollars and cents.
  The `plan` columns are `year`, `filing`, `magi`, `irmaa_tier`,
  `irmaa_lookback_year`, `irmaa`, `irmaa_unknown`, `federal_tax`,
  `state_tax`, `payroll_tax`, `total_tax`, `spending`, `unfunded`,
  `traditional_end`, `roth_end`, `brokerage_end`, `cash_end` and
  `ending_wealth` (the four ending balances added together). With
  `--per-person`, there is one row per person per year, with `person`,
  `age`, `person_traditional_end` and `person_roth_end` added. The
  `compare` columns are `plan`, `start_year`, `federal_tax`, `state_tax`,
  `irmaa`, `peak_irmaa_tier`, `irmaa_unknown`, `payroll_tax`, `total_tax`,
  `unfunded`, `traditional_end`, `roth_end`, `brokerage_end`, `cash_end`,
  `ending_wealth` and `ending_after_tax`. An unknown IRMAA tier is an empty
  field. CSV carries no dollar metadata: with `--real`, the figures are in
  the same dollars as the table would show.

```sh
retiretier-cli plan rules my-plan.json --json > plan.json
retiretier-cli plan rules my-plan.json --csv --real --real-base-year 2026 > plan.csv
retiretier-cli compare rules my-plan.json --csv --real > compare.csv
```

## MAGI and IRMAA in the CLI

After its year-by-year table and totals, `retiretier-cli plan` prints the
highest IRMAA tier reached (`peak IRMAA tier`, with the first year it was
reached) and a **MAGI and IRMAA by year** block: each year's IRMAA MAGI,
the IRMAA tier charged that year, the tax year whose MAGI set it
(`lookback`: two years back, or the year itself in a Form SSA-44 year,
marked `Form SSA-44`), and the year's IRMAA surcharge. A tier is
`unknown` when someone on Medicare had no MAGI on record, and `-` when
nobody is on Medicare. `compare` prints each plan's peak IRMAA tier under
its table.

## Withdrawal limits

Once the cash account is spent, the money for spending comes from brokerage
sales and traditional withdrawals, which add to income. `withdrawal_limits`
keeps that income under a line and pays the rest from Roth, which adds
nothing to income:

| Field | Keeps |
|---|---|
| `max_bracket_rate: "0.12"` | ordinary taxable income at or under the top of that federal bracket (long-term gains and qualified dividends stack above it, so sales are not held back by this one) |
| `max_irmaa_tier: 0` | IRMAA MAGI within that tier for the premium year two years on |
| `max_aca_income_percent: 400` | household income for the premium tax credit at or under that percentage of the poverty line, in years with Marketplace coverage ([aca.md](aca.md)) |

Each year: the sources go in `withdrawal_order`, each only as far as every
limit allows (the earlier one at its most), measured without the year's
conversion. If that does not fund the year, Roth pays the rest. If Roth runs
out, the sources go past the limits rather than leave spending unfunded. A
conversion then fills what room is left by its own strategy, so give it the
same limit (for example `conversions.max_aca_income_percent`) or it can undo
the limit's effect. A planned sale (`brokerage.planned_sales`) is made whatever the
limits; its gain counts toward them, leaving less room for the rest. If the
sale alone goes past a limit, the rest of the year comes from Roth, just as
when income before any sale or withdrawal is already past it: more income
would only go further past (a higher IRMAA tier, a smaller credit).

The year's notes say how much came from Roth because of a limit, or that
Roth ran out. Roth withdrawals are treated as tax-free (qualified: the owner
59 1/2 and the account five years old). A withdrawal before 59 1/2 is noted,
because earnings taken early can be taxed and penalized; that is not
modeled, nor is the five-year rule.

## Deductions

~~~json
"deductions": {
  "medical_expenses": "2500",
  "medical_insurance_premiums": "1500",
  "property_tax": "5200",
  "mortgage_interest": {"2026": "6100", "2027": "5400", "2028": "4600"},
  "charitable_gifts": "3000",
  "charitable_carryover": {"2024": "1800", "2025": "4200"},
  "wi_charitable_carryover": {"2024": "2300", "2025": "5100"},
  "growth": "0.03"
}
~~~

| Field | Meaning |
|---|---|
| `medical_expenses` | Medical and dental expenses as on Schedule A line 1, before the 7.5%-of-AGI floor (the plan applies it): out-of-pocket costs, other than the insurance premiums below. |
| `medical_insurance_premiums` | Medical care insurance premiums paid with after-tax money and not figured by the plan: Part D plans, Medigap, Medicare Advantage, dental and vision coverage. Not long-term care insurance, and not premiums an employer pays or that are paid before tax. They are medical expenses federally, and Wisconsin subtracts them (below). |
| `property_tax` | Real estate taxes on the home (Schedule A line 5b), less special assessments and service charges. Wisconsin's school property tax and homestead credits use it too. |
| `mortgage_interest` | Deductible home mortgage interest (Schedule A line 8; enter what Form 1098 and the debt limits allow). |
| `wi_mortgage_interest` | The mortgage interest Wisconsin's limits allow, when it differs (below). Default: `mortgage_interest`. Needs `state`. |
| `charitable_gifts` | Gifts to charity paid in cash. QCDs are excluded from income instead and do not belong here. |
| `charitable_carryover` | Cash gifts from before `start_year` still to be deducted (your last return's carryover), by the year they were made: each year one of the 5 before `start_year`. Not grown. |
| `wi_charitable_carryover` | Wisconsin's own carryover of those gifts (your last Wisconsin Schedule I), by contribution year, in the same 5 years. Wisconsin figures gifts under its own limits (below), so its carryover can differ. Default: `charitable_carryover`. Needs `state`. |
| `growth` | Yearly growth of the amounts given as one figure. Default: `spending_growth`. |

Each amount is either one figure (the `start_year` amount, grown each later
year by `growth`) or amounts by year (not grown; a year not listed is 0).
They only feed the returns: pay them out of `spending` as usual.

The plan adds to medical expenses, each year, the premiums it figures
itself: the standard Part B premium for each month on Medicare (through the
month of death), the IRMAA surcharges, and Marketplace premiums less the
premium tax credit. The year's `medical_premiums` shows that amount. They are medical care
insurance, as `medical_insurance_premiums` are. So a plan
with no `deductions` can still have a Schedule A: usually the standard
deduction is larger, and nothing changes.

State income tax is figured, not entered: the year's Wisconsin tax (after
credits) is deducted on the same year's Schedule A. That treats the year's
tax as paid in the year, as withholding and estimated payments come close to
doing; a refund or balance due a year later is not modeled. Without `state`
no state income tax is deducted.

Each year federal Schedule A (2026 form, P.L. 119-21) is figured from these:

- **Medical** (line 4): expenses over 7.5% of AGI.
- **Taxes** (line 5e): state income tax plus property tax, within the SALT
  limit: $40,400 in 2026, then 101% of the prior year's through 2029
  ($40,804 in 2027; projected years use the statute's 1%, not an assumed
  index). The limit is reduced by 30% of MAGI over $505,000 (also grown 1% a
  year), not below $10,000. From 2030 the limit is $10,000. Married filing
  separately: half of each.
- **Interest** (line 10): mortgage interest as entered.
- **Gifts** (line 15): cash gifts within 60% of AGI, then carryovers from
  earlier years (line 14) within what is left of that limit, oldest first,
  less 0.5% of AGI.
- **Carryovers** (IRC 170(b)(1)(G)(ii), (d)(1); Treas. Reg. 1.170A-10). Gifts
  over 60% of AGI carry over to the next 5 years; in a year over the limit,
  the amount the 0.5% floor took carries with them (IRC 170(d)(1)(C)), and
  otherwise it is lost. A year uses its own gifts first. What is left of a
  year's gifts after the fifth year expires. A year that takes the standard
  deduction uses up its carryover all the same, as much as itemizing would
  have (Reg. 1.170A-10(b)(2)). After a death the deceased spouse's part
  lapses (Reg. 1.170A-10(d)(4)(iii)); the plan keeps half for the survivor.
  The year's notes show what was used, what expired and what carries to
  next year (`charitable_carryover_next` in the results).
- **Overall limitation** (IRC 68): 2/37 of the smaller of the total and AGI
  less the senior deduction over where the 37% bracket starts. The IRS
  worksheet rounds 2/37 to 5.4%, and so does the plan.

The household itemizes when Schedule A is larger than the standard
deduction plus the charitable deduction for those who do not itemize
(Form 1040 line 12f: cash gifts up to $1,000, or $2,000 joint, from 2026). A
tie takes the standard deduction. The senior deduction is taken either way.

Plans written before `deductions` kept `property_tax`, `medical_expenses`,
`mortgage_interest` and `charitable_gifts` in `wisconsin_credits`. They are
still read from there (as deductions, with that object's `growth`); a plan
cannot give them in both places. The desktop app edits them where the file
keeps them.

## Wisconsin credits

~~~json
"wisconsin_credits": {
  "rent": "9000",
  "rent_includes_heat": false,
  "growth": "0.03"
}
~~~

| Field | Meaning |
|---|---|
| `rent`, `rent_includes_heat` | Rent paid for the home, and whether heat was included (required with `rent`: the credit counts 20% of rent with heat, 25% without). |
| `growth` | Yearly growth of `rent` given as one figure. Default: `spending_growth`. |

Each year Wisconsin's tax before credits is reduced, not below zero, by:

- **School property tax credit** (s. 71.07(9), Form 1 line 17): 12% of
  property taxes (from `deductions`), or of rent counted as property taxes,
  on at most $2,500 in all ($1,250 married filing separately), so at most
  $300 ($150). Figured as DOR's tables do: the credit of the midpoint of
  each $25 step of property taxes or $100 step of rent, rounded to the
  dollar. The tests check every row of the 2026 tables.
- **Itemized deduction credit** (s. 71.07(5), Schedule 1): 5% of medical
  expenses above 7.5% of federal AGI, mortgage interest and gifts to charity
  as Wisconsin allows them (below; `wi_mortgage_interest` when given; all
  from `deductions`, medical with the
  premiums the plan adds, less those subtracted as medical care insurance),
  less the Wisconsin standard deduction.
- **Married couple credit** (s. 71.07(6), Form 1 line 18): on a joint return
  when both spouses have positive qualified earned income (taxable wages,
  i.e. `wages - traditional_contribution`), 3% of the lesser-earning
  spouse's earned income up to $16,000 (maximum $480), nonrefundable.

And then, refundable (it can take the year's Wisconsin tax below zero, a
refund the plan counts in the year):

- **Homestead credit** (ss. 71.51-71.55, Schedule H, Form 1 line 34): for a
  household with someone 62 or older by December 31 (a January 1 birthday
  counts the year before), or with wages, and household income under
  $24,680. Property taxes plus 20% of rent with heat or 25% without, up to
  $1,460, less an amount for household income over $8,060 (Table A); the
  credit is 80% of what is left (Table B), at least $10. Figured as DOR's
  tables do, at each step's midpoint: Table A in $115 steps of household
  income, Table B in $10 steps. Table A matches the statute's 8.785% only
  unrounded, as 1,460 / 16,620, which brings the credit to zero exactly at
  $24,680; the tests check every row of both 2026 tables. Household income
  is Wisconsin income plus what it leaves out: Social Security (all of it),
  QCDs, Roth withdrawals, Treasury and Wisconsin-exempt bond interest, and
  capital gains in full with no losses or carryovers against them (Pub.
  127; each holding period's net for the year is taken as one sale). Roth
  withdrawals are sized after the year's taxes, so when there is a credit
  the plan figures them again with the credit they lower until they settle.
  Schedule A deducts the Wisconsin tax before this refund. The amounts are
  set by statute and not indexed.

**Gifts to charity in Wisconsin** (Schedule I Part II line 1c). Wisconsin
uses the IRC as amended to December 31, 2022 (s. 71.01(6)(n)), without
later laws such as P.L. 119-21. Under it, for 2026 on, cash gifts count up
to 50% of federal AGI (IRC 170(b)(1)(A): its 60% limit ran through 2025),
with no 0.5% floor. Wisconsin's own carryovers (`wi_charitable_carryover`)
are then used, oldest first, within what the year's gifts leave of that
limit; what is over it carries to the next 5 years (IRC 170(d)(1)), and
what is left after the fifth expires. As federally, the carryover is used up
whether or not the credit is claimed that year (the 67+ subtraction bars
it), and after a death the survivor keeps half. The year's notes show it,
and `wi_charitable_carryover_next` in the results is what goes on.

**Medical care insurance subtraction** (s. 71.05(6)(b)35., 38. and 42.;
2026 Schedule SB line 6). Wisconsin subtracts all the medical care
insurance paid in the year: `medical_insurance_premiums` and the premiums the
plan adds (Part B, IRMAA, Marketplace premiums less the premium tax credit).
The subtraction is limited to Wisconsin income before it (Form 1 line 5 less
the other Schedule SB subtractions). With a capital loss, Schedule WD's limit
on it is figured after the subtraction. The itemized deduction credit then
leaves out the share of its medical expenses that was subtracted (the Form 1
instructions' line 13 worksheet: the premiums' share of medical expenses,
carried to 4 places). The plan treats every premium as qualifying: someone
still working should leave out premiums of a plan an employer pays for in
full (subdivisions 35. and 42. treat those differently).

Claiming the 67+ retirement subtraction gives up every Wisconsin credit for
that year (s. 71.05(6)(b)54m.d.), the homestead credit too (Schedule H
instructions, Step 2h). The subtraction is optional, so each year
the plan figures the return both ways and keeps the one with less tax (a tie
keeps the subtraction); the year's notes say which and by how much. The
subtraction usually wins, but not with a small subtraction against a full
property tax credit, or for a household with a homestead credit and
little tax.

Not modeled: on Schedule A, general sales taxes (instead of income tax),
personal property taxes, the mortgage interest limits (enter the deductible
amount), investment interest, gifts of property and their 30% and 50% limits,
casualty losses and other itemized deductions; in Wisconsin, other credits
(earned income credit and so on) and the long-term care insurance
subtraction. For the
homestead credit: a claimant under 62 who is disabled (only wages qualify
one under 62), dependents ($500 each), married filing separately, a year of
marriage, separation or a death (the plan uses the year's return as it is),
income Schedule H counts that a plan does not have (nontaxable pensions,
support, public assistance, and so on), and the property tax bill's timing
(the plan uses the year's `property_tax`, where Schedule H uses that year's
bill, payable the next).

**Wisconsin's IRC 68 limitation.** Wisconsin follows IRC 68 as it was
before P.L. 115-97 (Wisconsin Tax Bulletin 234), which the 2022 IRC
suspends only for 2018 through 2025. Over the applicable amount of federal
AGI, the deductions it limits (state and local taxes, mortgage interest and
gifts; not medical expenses) are reduced by the lesser of 3% of AGI over it
or 80% of them. As in DOR's 2026 Schedule I instructions (Worksheets B and C), Schedule 1's
mortgage interest and gifts are multiplied by the share of the limited
deductions left (to 4 places); medical expenses are not reduced. The taxes
are the property tax and Wisconsin's tax before credits, with no SALT limit
(the 2022 IRC's ran through 2025). The 2026 applicable amounts,
from the same instructions, are $408,750 married filing jointly, $374,650
head of household, $340,600 single and $204,375 married filing separately;
later years grow by the chained CPI-U assumption. A year it
applies to has a note with the applicable amount, the reduction, the share
kept and what it took off Schedule 1.

A household that owes federal AMT doesn't apply the limitation (DOR's 2026
Schedule I instructions: it "does not apply if you are reporting alternative
minimum tax on line 2 of federal Schedule 2"). The plan figures the
returns with it first; if the federal return then owes AMT, it figures
Wisconsin again without it, and the federal return again with that lower
Wisconsin tax. The waiver is kept if AMT is still owed. If it isn't (the
lower Wisconsin tax, deducted federally, raised regular tax past the
minimum tax), the limitation stays and the year's note says so. That needs
the Wisconsin tax to be deductible in full; at incomes that owe AMT, the
SALT limit is at its $10,000 floor, so in practice it doesn't happen.

**Mortgage interest in Wisconsin.** Under the IRC as amended to December 31,
2022, the $750,000 limit and the bar on home equity interest (IRC
163(h)(3)(F)) end after 2025. For 2026 on, Wisconsin allows interest on up
to $1,000,000 of debt used to buy, build or improve the home ($500,000
married filing separately) and on up to $100,000 of home equity debt
($50,000), and not mortgage insurance premiums (IRC 163(h)(3)(B), (C), (E):
those ended after 2021). Federally, P.L. 119-21 keeps $750,000 and no home
equity interest. Work out the amount with IRS Publication 936's worksheet
under Wisconsin's limits and give it as `wi_mortgage_interest`, one figure
grown like the others or by year. Without it, the itemized deduction credit
counts `mortgage_interest`, which is right when the debt is under $750,000,
all used for the home, with no mortgage insurance. Interest Wisconsin
leaves out regardless (a second home outside Wisconsin, a boat, U.S.
securities: s. 71.07(5)(a)) belongs out of both amounts.

## Alternative minimum tax

Each year's federal return includes AMT (Form 6251; IRC 55-56), and the
Federal column, the totals and the cash flow include it. It is figured from
the year's return:

- **AMT income:** taxable income, plus the senior deduction (treated as a
  personal exemption), plus the state and local taxes deducted on Schedule
  A, or the standard deduction when not itemizing; less the IRC 68
  limitation (IRC 56(b)(1)(E): it doesn't apply). The deduction for gifts
  without itemizing stays allowed: it isn't the standard deduction.
- **Exemption:** $90,100 single and head of household, $140,200 joint, half
  of that married filing separately (2026), less 50% of AMT income over
  $500,000 ($1,000,000 joint). Married filing separately also adds 50% of
  AMT income past the point where the exemption is gone, up to the
  exemption (IRC 55(d)(2); P.L. 119-21 put 50% in place of its 25%).
- **Tentative minimum tax:** 26%, and 28% over $244,500 ($122,250 married
  filing separately), of AMT income less the exemption. Qualified dividends
  and long-term gains keep their 0/15/20% rates (Form 6251 Part III).
- **AMT:** what the tentative minimum tax is over regular tax.

AMT allows no standard deduction, but it does allow Schedule A's medical
expenses, interest and gifts. So when AMT is owed, the plan also figures
the return itemized, even if Schedule A is smaller than the standard
deduction, and keeps whichever leaves less tax in all (IRC 63(e) lets a
household itemize; the Form 6251 instructions suggest it). The year's
note on itemized deductions says when that happened.

The 2026 and 2027 amounts are from Rev. Proc. 2025-32 and 2026-35 (rules
`fed.amt.*`); later years are projected. A year that owes AMT has a note,
and the report gives `amt` for each year (part of `federal`).

For a retiree, AMT comes with large capital gains, around $600,000 of gain
for a single filer and $1,000,000 joint, with ordinary income on top. On
ordinary income alone the exemption is larger than anything AMT adds back.
Wisconsin has had no minimum tax of its own since about 2017 (s. 71.08 is
gone), but owing federal AMT waives Wisconsin's IRC 68 limitation (above).

Not modeled: private activity bond interest (`tax_exempt_interest` is taken
to be none of it), incentive stock options, depreciation, net operating
losses, the AMT foreign tax credit, and the minimum tax credit (only
deferral items create it, and a plan has none).

## Supported subset and current limitations

RetireTier models a household's plan year by year from the fields above.
This section sums up what it covers and where it simplifies, so a plan can
be written with those limits in mind. Each linked section has the details.

### What a plan can model

- **Household and filing**: one person, or a married couple filing jointly
  (`mfj`), with `single`, `mfs`, `hoh` and `qss` for one person; a spouse's
  death, the survivor's filing status, and the survivor holding both
  accounts and the larger Social Security benefit ([A death](#a-death)).
- **Rules**: federal rules from 2026 and Wisconsin rules from 2026,
  published or projected with `rules_growth`. Wisconsin is the only state
  (`"us-wi"`).
- **Accounts**: traditional and Roth balances for each person; one cash
  account (`cash_balance`) or named `cash_buckets`; one `brokerage` account
  or named `brokerage_buckets`. Buckets have their own `tax_treatment`
  (`ordinary`, `treasury`, `municipal`, and `taxable_equity` for brokerage)
  and `withdrawal_priority` ([Multiple cash and brokerage buckets](#multiple-cash-and-brokerage-buckets)).
- **Returns**: `investment_return`, or each person's `traditional_return`
  and `roth_return`. Stress tests replace them with market history,
  at one stock and bond mix or each account's own `stock_share`.
- **Income**: Social Security from an annual amount, or from a PIA and
  claiming age with spouse and survivor benefits; recurring income by kind,
  constant or by year; per-person `wages` with workplace
  `traditional_contribution`, `roth_contribution` and `employer_match`,
  ending at `retirement_date`; a lump-sum pension rolled into a traditional
  IRA (`pension_lump_sum`).
- **Working-year payroll tax**: employee FICA on gross wages (OASDI up to
  the wage base, Medicare, and Additional Medicare Tax).
- **Withdrawals and conversions**: RMDs, QCDs, planned withdrawals,
  `withdrawal_order`, `withdrawal_limits`, and Roth conversions (`none`,
  `fixed`, `fill_bracket` with bracket, IRMAA tier and premium-tax-credit
  caps), from the account `conversions.source` chooses.
- **Federal tax**: brackets with 0/15/20% on qualified dividends and
  long-term gains, the standard deduction or Schedule A, the senior
  deduction, the net investment income tax, the alternative minimum tax
  ([Alternative minimum tax](#alternative-minimum-tax)), capital loss
  carryovers, and the taxable part of Social Security.
- **Wisconsin tax**: the brackets, the 67+ retirement subtraction or the
  credits (whichever leaves less tax), the married-couple credit, the
  itemized deduction credit, the school property tax and homestead credits,
  and Wisconsin's own capital loss rules.
- **Medicare and IRMAA**: Part B and Part D IRMAA from the MAGI two years
  back (`magi_history` for the years before the plan), Form SSA-44 override
  years (`ssa44_override_years`), and Medicare deferred past 65
  (`medicare_start_year`/`medicare_start_month` or
  `defer_medicare_until_retirement`).
- **Marketplace coverage** before Medicare, with the premium tax credit.
- **Output dollars**: nominal, or real dollars of the start year (`--real`)
  or of any chosen year (`--real-base-year`) ([Start-year dollars](#start-year-dollars)).

### Simplifications and things not modeled yet

- **Taxes and timing**: tax is paid in the year it is owed; estimated-tax
  penalties, refunds and balances due the next year are not modeled. Tax
  law after the latest published rules year is projected, not predicted.
- **Filing statuses**: a couple cannot switch to married filing separately
  in some years, and there are no dependents.
- **States**: only Wisconsin. Other states' income taxes are not modeled.
- **Accounts**: no HSAs, annuities (other than a lump-sum rollover into a
  traditional IRA), 529 plans, or inherited IRAs with their own rules.
  Pre-59½ distributions from traditional accounts and non-qualified Roth
  earnings incur the 10% early-withdrawal penalty (IRC § 72(t)(1)), with
  exceptions for Rule of 55 (`rule_of_55_balance`), 72(t) SEPP (`sepp`),
  and Roth contribution basis (`roth_contribution_basis`); the Roth
  conversion 5-year recapture rule and the first RMD's April 1 deferral
  are not modeled.
- **Brokerage**: with `average` lots (the default) every gain or loss is
  long-term. Lots bought within a year are timed by start and end of year,
  not by day. Wash sales are not modeled (a harvest's replacement is taken
  to be a similar fund), nor are lots bought with reinvested dividends.
- **Payroll**: employer payroll tax is not modeled, only the employee's.
- **Medicare**: the Part D plan premium itself is not modeled (only the
  Part D IRMAA add-on). Marketplace coverage is not extended when Medicare
  is deferred.
- **Deductions and credits**: see the "Not modeled" lists under
  [Deductions](#deductions) and [Wisconsin credits](#wisconsin-credits)
  (for example general sales taxes, investment interest, and other
  Wisconsin credits).
- **Death**: the deceased's own planned withdrawals after death are not
  modeled. With `social_security_annual`, the survivor benefit takes the
  deceased's claiming age to be their age in `social_security_start_year`
  (use `social_security_pia` for an exact month).
- **Uncertainty**: a plan run uses one set of returns, and one inflation
  rate unless `inflation_by_year` says otherwise. Use the stress test
  ([stress-test.md](stress-test.md)) for market history.

## How a year runs

1. Rules for the year: published, or projected from the latest published year.
2. Filing status: the plan's, or after the year of a death the survivor's.
3. Social Security grows by the published COLA for the year if there is one, otherwise `ss_cola`; spending grows by `spending_growth` (both shifted by `inflation_by_year`, above).
4. Brokerage dividends (taxable, paid in cash). Per person: RMD (prior year-end balance / Uniform Lifetime divisor for the age reached that year, from the first RMD year; the first-year deferral to April 1 is not used), QCD, and withdrawal = max(RMD, planned + QCD).
5. A planned brokerage sale (`brokerage.planned_sales`), if the year has one. Then with `spending`, after the cash account and that sale: more brokerage sales and extra traditional withdrawals, in `withdrawal_order`. Each source is used in full if needed, and the one that finishes the job is sized to the smallest whole-dollar amount that funds the year, including its own tax; the conversion is recomputed for each candidate. With `withdrawal_limits`, each source goes only as far as the limits allow, then Roth pays, and only if Roth runs out do the sources go past the limits.
6. Roth conversion, per the strategy, from what is left.
7. Federal tax (regular tax with 0/15/20% on qualified dividends and long-term gains, AMT, plus the 3.8% net investment income tax), state tax (Wisconsin subtracts 30% of long-term gains, and takes the 67+ subtraction or its credits, whichever leaves less tax), the federal deduction (Schedule A with the year's Wisconsin tax and premiums, or the standard deduction, whichever is larger), and IRMAA (each person on Medicare, tier from the household MAGI two years back: the Part B add-on, plus the Part D add-on unless the person has `medicare_part_d: false`).
8. Marketplace coverage: the premium tax credit from the year's household income, as on Form 8962 ([aca.md](aca.md)). Household income does not depend on deductions, so the credit is figured first, and premiums less the credit are medical expenses on that year's Schedule A (step 7).
9. Cash: income + dividends + brokerage sale + withdrawals (less QCDs) - spending - taxes - IRMAA - Marketplace premiums less the credit. A surplus goes to the cash account; a shortfall the cash account and traditional accounts cannot cover comes from Roth, then is reported as unfunded.
10. Balances: flows at the start of the year, then growth.

## A death

- The year of death: the joint return is still filed; the deceased's RMD and QCD are taken; their IRMAA runs through the month of death.
- From the next year: the survivor files as `survivor_filing_status` (Wisconsin has no qualifying surviving spouse status, so the state return is single), holds both accounts as their own (spousal rollover: RMDs follow the survivor's age), and receives the larger of the two Social Security benefits. With `social_security_pia`, the survivor benefit is worked out from the deceased's record and the survivor's age, from the month of death (see [social-security.md](social-security.md)); with `social_security_annual`, it comes from the deceased's annual benefit, taken as claimed at the age they reach in their `social_security_start_year` (62 to 70): if they claimed at full retirement age or later, that benefit; if they claimed earlier, their full benefit (the PIA that amount implies), at most the larger of what they were paid and 82.5% of it (20 CFR 404.338(c)); if they hadn't claimed by the year of death, their full benefit with the delayed retirement credits earned up to the month of death (404.313(e)). It starts in January of the next year, or from the month the survivor reaches 60, or `survivor_benefit_age` if later; it is reduced for each month that start is before the survivor's survivor full retirement age, by up to 28.5% at 60 (20 CFR 404.410(b)(2), `ss.age_reduction`), and the larger of it and the survivor's own benefit is paid, for the months from the start in its first year. The notes give the start and the reduction.
- IRMAA for the next two years still comes from the joint returns, unless those years are listed in `ssa44_override_years`. SSA can redetermine it after a death (a life-changing event, Form SSA-44); list the years to model that.
- Capital loss carryovers: the brokerage account is joint, so the survivor keeps half of what is left after the year of death (federal and Wisconsin). A decedent's loss is deductible only on the final return, and a joint-return carryover only by the spouse who had the loss (IRS Pub. 550, "Decedent's capital loss" and "Joint and separate returns"; Wisconsin Schedule WD instructions).
- Not modeled: the deceased's own planned withdrawals after death.

## Real estate and big one-off life events

`mortgages` lists mortgages owed before the plan starts, and `life_events`
lists events in plan years. Both need `spending` (use `"0"` for none),
because the money comes from, or goes to, the cash account and brokerage.
Events happen at the start of their year, before that year's mortgage
payments. Money an event needs comes from income and the cash account
first, then from brokerage sales (which realize gains as usual) and the
other sources that fund spending. Money an event brings in goes to the
cash account, or to brokerage when `destination` is `brokerage`.

```json
"mortgages": [{"id": "first_home", "principal": "240000", "annual_rate": "0.045", "term_years": 15}],
"life_events": [
  {"year": 2028, "kind": "home_sale", "label": "Sell first home", "sale_price": "800000",
   "adjusted_basis": "350000", "selling_costs": "48000", "mortgage_id": "first_home"},
  {"year": 2028, "kind": "home_purchase", "label": "Buy smaller home", "purchase_price": "500000",
   "down_payment": "500000", "closing_costs": "12000"},
  {"year": 2029, "kind": "cash_to_brokerage", "label": "Invest house fund", "amount": "150000"}
]
```

Each mortgage has an optional `id`, its `principal`, `annual_rate`, and
`term_years` (default 30). The monthly principal and interest payment is
figured from those, in whole cents, and each month's interest is the
balance times the rate divided by 12. A year's payment is twelve months
(fewer in the last year of the term).

Each life event has a `year`, a `kind`, and an optional `label`:

| `kind` | Fields | What happens |
| --- | --- | --- |
| `home_purchase` | `purchase_price`, `down_payment`, `closing_costs`, optional `mortgage` | Pays the down payment and closing costs. Without a mortgage and without `down_payment`, the whole price is paid in cash. With a `mortgage` and no `down_payment`, the down payment is the price less the mortgage principal. A `mortgage` (same fields as in `mortgages`) starts payments that year. |
| `home_sale` | `sale_price`, `adjusted_basis`, `selling_costs`, `primary_residence` (default true), `section_121_eligible` (default true), optional `mortgage_id`, `destination` | The gain is `sale_price - selling_costs - adjusted_basis`, not below 0 (a loss on a home isn't deductible). For a primary residence that meets the 2-of-5-year ownership and use test (`section_121_eligible`), IRC 121 excludes up to $250,000, or $500,000 married filing jointly (`fed.home_sale.exclusion.other` / `.joint`). The rest is a long-term capital gain that year, so it counts for federal tax, the net investment income tax, IRMAA, and state tax. A linked mortgage is paid off from the proceeds and its payments stop. Net proceeds go to cash, or to brokerage (added to its basis) with `"destination": "brokerage"`. If the payoff and selling costs are more than the price, the difference is paid from cash. |
| `mortgage_payoff` | `mortgage_id`, optional `amount` | Pays off the linked mortgage's remaining balance, or `amount` of it. Without `mortgage_id`, pays `amount` toward a mortgage the plan doesn't track. |
| `one_off_expense` | `amount` | A large one-off payment, such as a remodel or a car. |
| `one_off_inflow` | `amount`, `destination` | A large one-off receipt that isn't taxed, such as an inheritance or gift, to cash or brokerage. |
| `cash_to_brokerage` | `amount` | Moves cash to brokerage, up to the cash on hand, adding the same amount to the brokerage balance and its basis. |
| `gift` | `amount`, `donees` (default 1), optional `donor` | A gift to people other than a spouse, paid like a one-off expense. It is shared equally among `donees` people, and each gets the year's annual exclusion from each giver (IRC 2503(b); $19,000 in 2026, $20,000 in 2027, `fed.gift.annual_exclusion`). `donor` names the person giving it; without it a couple, both living, splits it half each (IRC 2513, which needs both to consent on Form 709), and otherwise the one person, or the survivor, gives it. What a giver gives over the exclusions is a taxable gift, which counts in the federal estate tax (below). The year's notes show it, and the year reports `taxable_gifts`. |

Downsizing is a `home_sale` and a `home_purchase` in the same year.

Each year's notes describe its events. The year also reports
`event_cash_in`, `event_cash_out`, `event_brokerage_deposit`,
`home_sale_gain_excluded`, `home_sale_gain_taxable`, `mortgage_payment`,
`mortgage_interest`, `mortgage_principal`, and `mortgage_balance_end`; the
CLI table, the desktop Years table, and the report's all-figures table show
event and mortgage columns when a plan has events or mortgages. Not
modeled: mortgage interest as an itemized deduction (enter it in
`deductions.mortgage_interest` if it matters), property tax changes from a
move, depreciation or rental use, partial exclusions under IRC 121(c), and
the home's value as an asset (put it in `estate.other_assets`).

## Federal estate tax

Each year-end, RetireTier figures the federal estate tax as if the estate
passed then. It's a planning estimate, to show whether and roughly how much
tax to plan for with an estate attorney, not an estate tax return.

~~~json
"estate": {
  "other_assets": "1200000",
  "growth": "0.03",
  "unused_exclusion_from_spouse": "0",
  "prior_taxable_gifts": {"Pat": "250000"},
  "debts_and_expenses": "40000",
  "charitable_bequest": "50000",
  "charitable_share": "0.10"
}
~~~

| Field | Meaning |
|---|---|
| `other_assets` | What the estate holds besides the plan's accounts, net of debts: a home, life insurance paid to the estate or counted in it, other property. The `start_year` amount. Default 0. |
| `growth` | Yearly growth of `other_assets`. Default 0. |
| `unused_exclusion_from_spouse` | A one-person plan: the unused exclusion of a spouse who died before `start_year`, as elected on that spouse's estate tax return (Form 706). It counts up to the year's basic exclusion (IRC 2010(c)(4)(A)). Default 0. |
| `prior_taxable_gifts` | Adjusted taxable gifts each person made before `start_year`: taxable gifts after 1976, as reported on Forms 709, by person name. Default none. |
| `debts_and_expenses` | Deducted from the estate (IRC 2053): funeral and administration expenses, and debts not already netted out of `other_assets`. The `start_year` amount, grown with `spending_growth`. Default 0. |
| `charitable_bequest` | A fixed amount left to charity, deducted (IRC 2055). The `start_year` amount, grown with `spending_growth`. Default 0. |
| `charitable_share` | A share, from `"0"` to `"1"`, of what is left after debts, expenses and `charitable_bequest`, left to charity and deducted. Default 0. |

Each year-end:

- **The estate** is the plan's balances (traditional at full value, Roth,
  brokerage, cash) plus `other_assets`.
- **Deductions**: `debts_and_expenses` (up to the estate), then charity:
  `charitable_bequest` (up to what's left) plus `charitable_share` of the rest.
  The **taxable estate** is the estate less the deductions.
- **Adjusted taxable gifts** are the person's taxable gifts: `prior_taxable_gifts`
  plus the `gift` events through this year.
- **The applicable exclusion amount** is the year's basic exclusion
  (IRC 2010(c); $15,000,000 in 2026, $15,480,000 in 2027,
  `fed.estate.basic_exclusion`, projected after that) plus a spouse's unused one:
  - One person: `unused_exclusion_from_spouse`.
  - A couple, both living: the first to die (the one with a `death_date`, else
    the first listed) is taken to leave everything to the survivor, so there's
    no tax then (the marital deduction, IRC 2056), and the survivor adds the
    first's unused exclusion: the basic exclusion less the first's adjusted
    taxable gifts (IRC 2010(c)(4)). That needs an estate tax return filed in
    time to elect it (2010(c)(5)(A)). The estate is the survivor's, with the
    survivor's own gifts.
  - After a death in the plan: the survivor's own basic exclusion plus the
    spouse's unused one, fixed in the year of death (not grown after it).
- **The tax** (IRC 2001(b)) is the tentative tax on the taxable estate plus
  adjusted taxable gifts, less the gift tax payable on those gifts and the
  unified credit. The tentative tax uses the rate schedule in IRC 2001(c)
  (`fed.estate.rate_schedule`: 18% of the first $10,000, up to $345,800 plus
  40% over $1,000,000). The credit is the tentative tax on the applicable
  exclusion amount. The gift tax payable is the tentative tax on the gifts less
  the credit, at the rates in effect at death (2001(g)). So the tax is the
  tentative tax on the sum less the larger of the tentative tax on the gifts and
  on the exclusion, and not below zero. When the gifts are over the exclusion,
  gift tax was due on them during life; the note says so, and the plan doesn't
  pay it.

A year with tax gets a note giving the tax and how it was figured, and the
summaries say from which year and how much at the end. Every year reports
`estate`, `estate_exclusion`, `estate_deductions`, `estate_charity`,
`estate_taxable`, `estate_adjusted_taxable_gifts` and `estate_tax`, and the
JSON's `ending` has `estate`, `estate_tax` and `estate_charity`. The
after-tax estate to heirs (below) subtracts the accounts' share of the estate
tax and charity.

Not modeled: gift tax paid during life and its gross-up within three years of
death (IRC 2035(b)); gifts of future interests, gifts to a spouse who isn't a
US citizen, and the five-year election for 529 plans; bequests to the spouse
other than everything (such as a credit shelter trust); generation-skipping
transfer tax; and life insurance or other property the plan doesn't know
of unless it's in `other_assets`. Income tax heirs pay on inherited traditional
money is what `heir_marginal_rate` and `ending_traditional_tax_rate` are for.

Wisconsin has no estate or inheritance tax. Its estate tax
(s. 72.02) equals the federal credit for state death taxes, as federal law
has it on the day of death (s. 72.01(11m)), and federal law hasn't allowed
that credit for deaths after 2004. Arizona, Florida, Tennessee and Texas
have no estate or inheritance tax either (Tennessee's inheritance tax ended
for deaths after 2015). A state estate or inheritance tax where the estate
owns property, or where heirs live, isn't modeled.

## After-tax estate to heirs

What heirs keep depends on the kind of account, not only on the total:

- **Traditional IRA / 401(k).** Under the SECURE Act and SECURE 2.0, a beneficiary who is not an "eligible designated beneficiary" (most adult children) must take the whole inherited account by the end of the 10th year after the death (IRC 401(a)(9)(H); P.L. 116-94 sec. 401; P.L. 117-328; Treas. Reg. 1.401(a)(9)-5; IRS Pub. 590-B). Distributions from a traditional account are ordinary income to the heir.
- **Roth IRA / 401(k).** Qualified distributions to a beneficiary are not taxed (IRC 408A(d); IRS Pub. 590-B). The 10-year rule still sets when the money must come out.
- **Taxable brokerage.** The basis becomes the market value at death (step-up in basis, IRC 1014(a)), so gains built up before death are not taxed to the heirs.
- **Cash.** No heir income tax.

`heir_marginal_rate` is the heir's marginal income tax rate, a string from `"0"` to `"1"` (default `"0.24"`). The after-tax estate to heirs is

    gross ending balances (traditional + Roth + brokerage + cash) - (ending traditional - IRC 691(c) deduction) x heir_marginal_rate

The heir tax is the ending traditional balance, less the IRC 691(c) deduction (below), times the rate, rounded to the nearest cent: the traditional balance valued as if taken out at that rate.

**The IRC 691(c) deduction.** A traditional balance is income in respect of a decedent: income tax the owner never paid, which the heirs pay as they take it out, on money the estate tax was also figured on. Heirs deduct the estate tax due to it (IRC 691(c)(1)(A)): the estate tax less the tax figured as if the traditional balances weren't in the estate, with the charitable share and the other deductions figured again on that smaller estate (IRC 691(c)(2)(C); Reg. 1.691(c)-1(a)(2)). Each year reports it as `estate_tax_on_ird`, the plan's last year as `ending_estate_tax_on_ird`, and the estate tax note gives it. The after-tax estate to heirs takes the whole of it off the traditional balance before the heir rate (`heir_estate.ird_deduction`), as the heirs take all of the balance out within the 10 years. It is an itemized deduction (not subject to the 2% floor, IRC 67(b)(7)), so this assumes the heirs itemize. It only applies when there is federal estate tax. Growth inside the 10 years, spreading withdrawals over them, and the heir's own brackets, deductions and state income tax are not modeled. Set the rate to the heir's expected marginal rate, including any effect of the inherited withdrawals themselves.

A mortgage still owed at the end is reported beside this figure but not subtracted, because the home's value is not modeled as an asset. `estate.other_assets` is not included either.

The federal estate tax and charitable bequests at the end (see "Federal estate tax" above) are on the whole estate, `other_assets` included. The after-tax estate to heirs subtracts the accounts' share of them, in proportion to the accounts' part of the estate:

    after-tax estate to heirs = gross ending balances - heir tax - estate tax x accounts / estate - charity x accounts / estate

State inheritance taxes are not included.

This is separate from the after-tax ending value (`ending_traditional_tax_rate`), which is unchanged.

Where it shows:

- `plan` prints the after-tax estate to heirs under the ending balances; `compare` adds a table with each plan's gross ending balances, heir tax, and after-tax estate to heirs, and each one's difference from the first plan. So a Roth conversion plan can end with less in total but leave heirs more.
- `--heir-rate R` (plan and compare) overrides `heir_marginal_rate` for every plan.
- `--json` output and the HTML report data carry a `heir_estate` object per plan (money in cents), in nominal and real dollars.
- The HTML report's Summary shows an "After-tax estate to heirs (SECURE 2.0)" card, and its comparison table has the heir columns.
- The desktop app's Summary has an After-tax estate to heirs card with an Explain breakdown and citations, and the Compare table has Gross ending, Heir tax and After-tax heirs columns. The plan editor's Plan tab has "Heir marginal tax rate %".

## Comparing strategies

`compare` prints each plan's totals: federal, state, IRMAA, payroll (when any compared plan has non-zero employee FICA payroll tax, matching `plan`), total tax, unfunded
spending, ending traditional, Roth, cash and brokerage, and the after-tax ending value
(cash + Roth + traditional x (1 - `ending_traditional_tax_rate`) + brokerage -
unrealized gain x `ending_capital_gains_tax_rate`). Compare
with `spending` set, so the taxes each strategy pays come out of its own
accounts. No discounting: a dollar of tax in the last year counts the same as
## Form SSA-44 (IRMAA after a life-changing event)

Normally a year's IRMAA (Part B and Part D add-ons) follows the household
MAGI from two years back. After a life-changing event, such as work
stopping or a spouse dying, SSA can use a more recent year's MAGI instead
(Form SSA-44). List those premium years in `ssa44_override_years`, and
IRMAA for each listed year is figured from that year's own MAGI and filing
status.

- That year's MAGI includes its own conversions, withdrawals and
  brokerage sales. With `spending`, the withdrawals that fund the IRMAA
  surcharge count too, and the surcharge is a medical expense, so the year
  is figured again until the IRMAA it charges matches the MAGI it ends
  with. If more than one IRMAA amount would be consistent (around a
  tier threshold), the lowest is used.
- With `conversions.max_irmaa_tier` or `withdrawal_limits.max_irmaa_tier`,
  the ceiling in a listed year keeps that year's own IRMAA within the
  tier. In a year whose premium year two years on is listed, this year's
  MAGI does not set that later IRMAA, so the IRMAA ceiling does not apply
  that year.
- Other years are unchanged: a year two years after a listed year still
  uses the listed year's MAGI, unless it is listed itself.
- The year's notes say when Form SSA-44 applied, with the MAGI used and
  the tier.
