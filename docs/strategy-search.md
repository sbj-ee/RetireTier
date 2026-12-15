# Strategy search

`retiretier-cli search` runs a plan with every combination of the settings
that usually matter most (how far to convert to Roth, under which caps,
whether spending withdrawals keep to the same caps, and the order of
withdrawals) and ranks what is left at the end:

```
retiretier-cli search rules docs/example-aca.json
retiretier-cli search rules docs/example-brokerage.json --fill-rates none,0.12,0.22 --irmaa none,0
```

`variants` in the plan file are not used: the search tries its own, on the
base plan. Everything else in the plan stays as written: the people,
balances, returns, spending, Social Security, the conversions' first and
last years.

## What it tries

| Flag | Default | Sets |
|---|---|---|
| `--fill-rates none,0.10,...` | none, 10, 12, 22, 24% | conversions: `fill_bracket` to that rate, or none |
| `--irmaa none,0,1` | none, 0, 1 | `max_irmaa_tier`: on the conversions, and on spending withdrawals when limited |
| `--aca none,400` | none and 400 with Marketplace coverage, else none | `max_aca_income_percent`, likewise |
| `--limit-withdrawals no,yes` | no, yes with spending, else no | whether `withdrawal_limits` gets the same caps |
| `--orders brokerage_first,traditional_first` | both with a brokerage account, else the plan's | `withdrawal_order` |

Combinations that repeat another are skipped: a cap with nothing to cap (no
conversions and no limited withdrawals), and limited withdrawals with no cap.
The ACA example tries 50.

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

In the ACA example the best result, $770,743 in 2026 dollars, is filling the
12% bracket with conversions and spending withdrawals both kept under 400% of
the poverty line. Filling only the 10% bracket comes within $117 of it with
half the lifetime tax. The plan as written (fill 12%, no cap) ranks 15th of
20, $160,617 behind.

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
- **Not searched:** fixed conversion amounts, conversion years, Social
  Security claiming ages (see [social-security.md](social-security.md)),
  QCDs and spending.

In the report, `--search` (with the same dimension flags) adds a **Strategy
search** section: the best ten and the plan as written as bars, with every
result in the table view. See [report.md](report.md).
