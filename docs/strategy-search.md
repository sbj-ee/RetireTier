# Strategy search

`retiretier-cli search` runs a plan with every combination of the settings
that usually matter most (how far to convert to Roth, in which years, under
which caps, whether spending withdrawals keep to the same caps, and the
order of withdrawals) and ranks what is left at the end:

```
retiretier-cli search rules docs/example-aca.json
retiretier-cli search rules docs/example-brokerage.json --fill-rates none,0.12,0.22 --irmaa none,0
```

`variants` in the plan file are not used: the search tries its own, on the
base plan. Everything else in the plan stays as written: the people,
balances, returns, spending, Social Security, and the conversions' first
and last years in the plan's own window.

## What it tries

| Flag | Default | Sets |
|---|---|---|
| `--fill-rates none,0.10,...` | none, 10, 12, 22, 24% | conversions: `fill_bracket` to that rate, or none |
| `--irmaa none,0,1` | none, 0, 1 | `max_irmaa_tier`: on the conversions, and on spending withdrawals when limited |
| `--aca none,400` | none and 400 with Marketplace coverage, else none | `max_aca_income_percent`, likewise |
| `--limit-withdrawals no,yes` | no, yes with spending, else no | whether `withdrawal_limits` gets the same caps |
| `--orders brokerage_first,traditional_first` | both with a brokerage account, else the plan's | `withdrawal_order` |
| `--windows plan,ss,medicare,rmd,after-marketplace,2027-2030` | all of these that apply (below) | the years conversions may happen: `conversions.first_year` and `last_year` |

Combinations that repeat another are skipped: a cap with nothing to cap (no
conversions and no limited withdrawals), limited withdrawals with no cap,
and windows without conversions. The ACA example tries 182.

### Conversion windows

Converting in the "gap years", after work and before Social Security,
Medicare and RMDs raise income, is the usual advice. The windows come from
the plan's own milestones; in a joint plan the earlier person's counts:

| Window | Years |
|---|---|
| `plan` | the plan's own `first_year` and `last_year` (default: every year) |
| `ss` | until the year before Social Security starts |
| `medicare` | until the year before Medicare starts (IRMAA looks back two years, so the last two of these still set premiums; the IRMAA cap handles that) |
| `rmd` | until the year before RMDs start |
| `after-marketplace` | from the first year with no Marketplace coverage to the end |
| `YYYY-YYYY` | those years, within the plan |

By default the search tries `plan` and every milestone window that leaves at
least one plan year, other than the whole plan, without repeating another's
years. A window you name that leaves no years is an error. The label shows a
window's years: "fill 10% until Social Security (2026-2032)".

The other flags:

| Flag | |
|---|---|
| `--top N` | Rows to print (default 10). |
| `--threads N` | Threads to use (default: all cores). |
| `--nominal` | Show nominal dollars. The default is start-year dollars when the plan has an `inflation` (or `rules_growth.cpi_u`); the ranking is the same either way. |

## The ranking

Combinations that fund every year come first, by the value at the end (after
tax with `ending_traditional_tax_rate`, otherwise the total of the balances),
then by less lifetime tax. Combinations that leave spending unfunded come
after them all, the least unfunded first.

Different combinations often give exactly the same result. A cap that never
binds changes nothing, for example. Such combinations share a row: the
simplest one names it, and the others are listed under it ("the same: ...").
Ranks count different results, not combinations.

Each row shows the value, how far it is behind the best, the lifetime tax
(federal, state and IRMAA), anything left unfunded, and the number of years
in which Roth paid for spending to keep under a limit. Last comes the plan as
written, with the rank it would have.

In the ACA example the best result, $775,193 in 2026 dollars, is filling the
12% bracket every year with conversions and spending withdrawals both kept
under 400% of the poverty line. Filling only the 10% bracket comes within
$1,688 of it with half the lifetime tax, and filling the 10% bracket only
until Social Security (2026-2032) within $3,506 with less tax still. The
plan as written (fill 12%, no cap) ranks 27th of 43, $149,361 behind.

## Reading it

- **Best under the plan's assumptions.** Returns, inflation, tax law and
  the ending tax rate on traditional money are taken as given. A change to
  any of them can reorder the top. Results close together at the top are
  about as good as each other; pick among them on other grounds.
- **Check the leaders.** Copy a leader's settings into the plan as a
  variant and run a [stress test](stress-test.md) to see how it holds up in
  bad sequences of returns. "fill 12%, ACA 400%, withdrawals limited" is
  `{"conversions": {"strategy": "fill_bracket", "fill_rate": "0.12",
  "max_aca_income_percent": 400}, "withdrawal_limits":
  {"max_aca_income_percent": 400}}`; "IRMAA tier N" sets `max_irmaa_tier`
  the same way, and "traditional first" sets `withdrawal_order`.
- **Set `ending_traditional_tax_rate`.** Without it, traditional money
  counts in full at the end, which favors not converting.
- **Not searched:** fixed conversion amounts, conversion windows other
  than those above, Social Security claiming ages (see [social-security.md](social-security.md)),
  QCDs and spending.

In the report, `--search` (with the same dimension flags) adds a **Strategy
search** section: the best ten and the plan as written as bars, with every
result in the table view. See [report.md](report.md).
