# Stress test: plans on historical returns

A plan uses one fixed return every year. Real markets don't, and the order of
returns matters once withdrawals start: a crash in the first years of
retirement does more damage than the same crash twenty years later
(sequence-of-returns risk). `retiretier-cli stress` runs a plan and its
variants on many return sequences taken from US market history and reports
how often each runs out of money and how wide the range of outcomes is.

~~~
retiretier-cli stress <rules-dir> <returns.json> <plan.json> --stocks S --inflation R
                     [--fees F] [--bootstrap N] [--seed N] [--threads N] [--show RUN]
~~~

For example:

~~~sh
./build/cli/retiretier-cli stress rules data/returns/us-annual.json docs/example-stress.json \
  --stocks 0.6 --inflation 0.025
~~~

The plan file is the same as for `compare` (see [plan-format.md](plan-format.md)).
Every plan needs `spending` (to find out whether the money lasts) and
`ending_traditional_tax_rate` (to compare what is left after tax), and every
variant must cover the same years.

## The returns

[data/returns/us-annual.json](../data/returns/README.md) holds US calendar-year
returns since 1928: the S&P 500 with dividends, the 10-year Treasury bond, the
3-month Treasury bill and CPI inflation.

Each history year becomes one plan year's returns:

- Each return is made **real**, net of that year's own inflation:
  (1 + return) / (1 + inflation) - 1.
- The traditional, Roth and brokerage accounts hold `--stocks` in stocks and
  the rest in 10-year Treasuries, rebalanced every year, unless the plan gives
  an account [its own share](#a-stock-share-for-each-account). An account's
  real return is the weighted mix.
- That real return is put back on the **assumed inflation** (`--inflation`):
  (1 + real) x (1 + R) - 1. The cash account does the same with the T-bill
  return.
- The brokerage account's price return is the mix return minus its
  `dividend_yield`. Dividends are still paid at the plan's yield.
- [Fees](#fees), if you give any, come out of each return.
- Every step is rounded half away from zero to 9 decimal places.

Why real returns: everything else in a plan grows at fixed assumed rates,
including spending (`spending_growth`), the Social Security COLA (`ss_cola`)
and bracket indexing (`rules_growth`). Raw nominal returns from the 1970s
(double-digit inflation) next to 2.5% spending growth would overstate how
well those years went. Making returns real and putting them on one assumed
inflation keeps the comparison fair. Set `--inflation` to match the plan's
own assumptions. To keep each year's own inflation instead, use
`--inflation historical` (below).

A negative cash return (a year when T-bills lost to inflation) shrinks the
cash account and is not taxable interest.

## Two ways to pick sequences

- **Historical** (the default): every run of consecutive years in the data,
  as long as the plan. A 30-year plan gets 69 runs, from 1928-1957 to
  1996-2025. The runs overlap, so they are not independent, and the plan
  can be no longer than the data.
- **Bootstrap** (`--bootstrap N`): N runs, each year drawn at random, with
  replacement, from the whole history. A year's stock, bond and bill returns
  and its inflation are drawn together. Draws come from `std::mt19937_64`
  seeded with `--seed` (default 1), mapped to a year without the standard
  library's distributions. The same seed gives the same runs on every
  platform. Bootstrap ignores momentum and mean reversion between years.

Every plan runs on the same sequences, so the plans can be compared run by
run.

## The report

~~~
  plan                     funded     10th   median     90th  median tax  worst run                beats base
  no conversions           100.0%   919301  2320377  4557653     1306585  1966-1995    214479
  ...
  fill 22% bracket          94.2%   323139  2261645  6209784      529296  1966-1995         0         53.6%
  fill 22% bracket: runs short of money (first unfunded year): 1965-1994 (2054), 1966-1995 (2052), ...
~~~

| column | meaning |
|---|---|
| funded | Share of runs in which no year left spending or tax unfunded. |
| 10th, median, 90th | Percentiles of the ending after-tax value (see `compare`) in start-year dollars: divided by (1 + inflation) once per plan year. Percentiles are nearest-rank. |
| median tax | Median lifetime federal, state and IRMAA, nominal. |
| worst run | The run with the lowest ending value (ties: the most unfunded) and that value. |
| beats base | Share of runs in which the plan ends above the base plan on the same returns. |

`--show RUN` (a label from the report, such as `1966-1995` or `#17`) prints
the year-by-year plan table for every plan on that run, with each year's
return.

In docs/example-stress.json (60% stocks, 2.5% inflation), filling the 12%
bracket with conversions raises the median ending value by about $470,000
over no conversions, never runs short, and ends ahead in 90% of runs.
Filling the whole 22% bracket cuts lifetime tax by more than half, but its
large tax bills in the first ten years come out of money that the poor real
returns of 1966-1982 then shrink. It runs short of money in four sequences,
those starting from 1965 to 1969.

## A stock share for each account

A plan can give an account its own share in stocks, from 0 to 1, with the
rest in 10-year Treasuries: `traditional_stock_share` and `roth_stock_share`
for each person, and `stock_share` for `brokerage` or a `taxable_equity`
brokerage bucket (in the app, **Edit Plan**, the Stocks % fields). An account
without one uses `--stocks`. Cash and the other buckets are as before. The
shares matter only here: a plain plan run uses its fixed returns, and
parametric Monte Carlo gives every account the same return.

- Each account is rebalanced every year to its own share, but nothing moves
  between accounts, so the overall mix drifts as accounts are spent, converted
  and grow. The report gives stocks as a share of all the money (cash
  included) at the start and at the end (the median of the runs with money
  left).
- After a death the survivor's accounts keep the survivor's shares, and what
  they inherit follows them.
- `--show`'s return column is the `--stocks` mix. `no_raise_after_loss` looks
  at that return too.

~~~sh
./build/cli/retiretier-cli stress rules data/returns/us-annual.json docs/example-asset-mix.json \
  --stocks 0.6 --inflation 0.025
~~~

~~~
  bonds in traditional: stocks are Sam's traditional 47%, Sam's Roth 100%, ...; other accounts 60%. Of all the money, 58.4% is in stocks at the start and 87.9% at the end (median)
  ...
  plan                      funded     10th   median     90th  median tax  worst run                beats base
  same mix                  100.0%  1440304  3023975  5415397      586037  1965-1994    870646
  same mix, convert         100.0%  1378474  3010551  6423183      314126  1965-1994    820835         69.6%
  bonds in traditional      100.0%  1709484  4427066  6797918      400465  1965-1994   1102769         95.7%
  bonds in trad., convert   100.0%  1950381  5694731  8973381      263014  1965-1994   1206851        100.0%
~~~

Read the drift before the medians. Both mixes start near 58% stocks, and
bonds in the traditional accounts end $1.4 million ahead at the median, but
that is mostly more stock, not less tax: spending comes out of the bonds
first, and by the end 88% of the money is in stocks. Holding 80% stocks in
every account (`--stocks 0.8`) gives "same mix" about the same median
($4,452,715). To judge where to hold bonds, compare plans whose overall mix
stays similar.

## Fees

The history is of indexes, which charge nothing. `--fees F` (**Fees** in the
desktop app's Stress test tab) takes out what your funds and adviser charge
each year, as a share of the balance: `0.005` is 0.5%. Add a fund's expense
ratio and any adviser's fee together. The default is no fee, and the most is
0.1 (10%).

- Each year's return becomes (1 + return) x (1 - F) - 1, on every account
  except cash and the brokerage buckets that keep their own fixed return.
- In a brokerage account the fee lowers the price return. Dividends are still
  paid, and taxed, at the plan's yield. An adviser's fee is not deductible.
- It works with every kind of run: history, years drawn at random, historical
  inflation and [parametric Monte Carlo](#parametric-monte-carlo) (where
  `--mean` is then the return before fees).
- A plan's own fixed returns (`investment_return` and the accounts' own) don't
  change: enter those after fees. Guardrails compare a run after fees with
  the plan on those returns.

~~~sh
./build/cli/retiretier-cli stress rules data/returns/us-annual.json docs/example-stress.json \
  --stocks 0.6 --inflation 0.025 --fees 0.01
~~~

~~~
  fees: 1% a year, taken from every return except cash's
  ...
  plan                     funded     10th   median     90th  median tax  worst run                beats base
  no conversions            94.2%   172130  1591588  3311606      931617  1966-1995         0
  fill 12% bracket          94.2%    95400  1687735  4397998      567935  1966-1995         0         69.6%
  fill 22%, IRMAA tier 0    89.9%        0  1533319  4424496      479514  1966-1995         0         43.5%
  fill 22% bracket          87.0%        0  1426252  4147895      505354  1966-1995         0         36.2%
~~~

A 1% fee takes about a third off the median of "no conversions" ($2,335,729
without fees) and it now runs short in four of the 69 sequences. Converting
helps less too, because the Roth money it buys grows more slowly.

## Settings saved with a plan

**Save with plan** on the desktop app's Stress test tab keeps the settings in
the plan file ([`stress_test`](plan-format.md#stress-test-settings)). The
command line doesn't read them: give it `--stocks`, `--fees` and the rest
yourself to get the figures the app shows.

## Spending guardrails

A plan's `spending_guardrails` cut spending after bad markets and raise it
after good ones (after Guyton and Klinger). From the second year, once
spending has grown, the year's withdrawal rate is spending over every
account's total at the start of the year. It is compared with the rate the
plan has that year on its own fixed returns (`investment_return` and the
accounts' own rates), which already allows for Social Security starting
later, RMDs and conversion taxes. More than `band` above it (a share of it:
20% by default), spending is cut by `adjustment` (10% by default); more than
`band` below, raised by it. The new amount is what grows from then on, and
the next year is compared again, so a long slump cuts more than once. With
`no_raise_after_loss`, spending doesn't grow in a year after one whose
investment return was below zero. On the plan's own returns nothing
changes. Each change is in the year's notes.

The report adds a line for each plan with guardrails: the share of runs
with a cut and with a raise, the median lifetime spending against the plan's
(in start-year dollars), and the lowest year's spending (median and 10th
percentile):

~~~sh
./build/cli/retiretier-cli stress rules data/returns/us-annual.json docs/example-guardrails.json \
  --stocks 0.6 --inflation 0.025
~~~

~~~
  plan                                funded     10th   median     90th  median tax  worst run                beats base
  as planned                          100.0%   918737  2821620  6230415      665180  1966-1995    162879
  guardrails                          100.0%   712867  1335896  1913645      739091  1952-1981    562054         24.6%
  ...
  guardrails: guardrails cut spending in 94.2% of runs and raised it in 100.0%; in 2026 dollars, lifetime spending 5078779 (median; 3750000 as planned), the lowest year 112500 (median; 10th 91125)
~~~

The plan assumes a 5% return; history at 60% stocks did better in most
runs, so the guardrails raised spending in every run and spent the gain: a
median $5.1 million over the 30 years against $3.75 million planned, and a
smaller estate. In the worst runs they cut it, to $91,125 or less in one
year in a tenth of them, and the worst run ends with $562,054 instead of
$162,879.

## Historical inflation

`--inflation historical` (or **Historical inflation** in the desktop app's
Stress test tab) keeps each history year as it was: its nominal returns
(the stock and bond mix, and T-bills for cash) and its CPI inflation, given
to the plan as `inflation_by_year` ([plan-format.md](plan-format.md#inflation-by-year)).
Spending, the COLA and the projected brackets follow each year's inflation,
against the plan's own assumed inflation (`inflation`, or else
`rules_growth.cpi_u`). What the law or the plan fixes in dollars doesn't:
the Social Security tax thresholds, the NIIT threshold, cost basis (so
gains include inflation), interest taxed in full though inflation ate part
of it, pensions without a COLA, mortgage payments. Ending values in
start-year dollars take out the run's own inflation, year by year. It does
not apply to parametric Monte Carlo, which has no inflation history.

~~~sh
./build/cli/retiretier-cli stress rules data/returns/us-annual.json docs/example-stress.json \
  --stocks 0.6 --inflation historical
~~~

~~~
  plan                     funded     10th   median     90th  median tax  worst run                beats base
  no conversions           100.0%   736440  2284374  4508567     1508121  1966-1995    148425
  fill 12% bracket         100.0%   727042  2785524  6132636      766783  1966-1995     96944         91.3%
  fill 22%, IRMAA tier 0    95.7%   462086  2636121  6316976      547159  1966-1995         0         62.3%
  fill 22% bracket          94.2%   326420  2482172  5992589      539827  1966-1995         0         58.0%
~~~

Against 2.5% every year, the 10th percentile of "no conversions" falls from
$939,044 to $736,440 and its median lifetime tax rises from $1.29 million to
$1.51 million: the inflationary runs of the 1960s and 1970s tax nominal
gains and interest, and push more Social Security into income through
thresholds that never grow. Converting looks better: filling the 22%
bracket now ends with a higher median than no conversions, and ends ahead of
it in 58% of runs instead of 54%.

## Not modeled

- Rebalancing across accounts to keep one overall mix, and stock shares that
  change with age.
- Returns outside the US, and a different fee for each account.

## Parametric Monte Carlo

Alongside historical rolling windows and bootstrap draws from 1928–2025 US
market history, RetireTier also includes a parametric Monte Carlo simulation:

```sh
retiretier-cli monte-carlo rules docs/example-stress.json \
  --trials 1000 --seed 1 --mean 0.07 --stddev 0.12
```

- Each trial draws independent annual nominal investment returns from a
  lognormal distribution matched to the arithmetic `--mean` (default `0.07`)
  and standard deviation `--stddev` (default `0.12`), using a fixed
  `std::mt19937_64` seed (`--seed`, default `1`) so results are reproducible
  across machines. Setting `--stddev 0` collapses every percentile band to the
  deterministic return path.
- Pass `--json` for machine-readable output containing funding-success rate,
  ending-balance percentiles, and year-by-year 10th/25th/50th/75th/90th
  percentile bands (both nominal and start-year dollars, in integer cents).
- Pass `--parametric N [--mean R] [--stddev SD] [--seed S]` to
  `retiretier-cli report` to embed an inline SVG Monte Carlo fan chart and
  year-by-year percentile table in the self-contained HTML report without
  needing a historical returns file.
- In the desktop app, choose **Parametric Monte Carlo** in the **Stress test**
  tab to view the interactive **Fan chart** (with funding-success badge,
  baseline overlay, hover tooltips, and PNG export).
