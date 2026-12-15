# Stress test: plans on historical returns

A plan uses one fixed return every year. Real markets don't, and the order of
returns matters once withdrawals start: a crash in the first years of
retirement does more damage than the same crash twenty years later
(sequence-of-returns risk). `retiretier-cli stress` runs a plan and its
variants on many return sequences taken from US market history and reports
how often each runs out of money and how wide the range of outcomes is.

~~~
retiretier-cli stress <rules-dir> <returns.json> <plan.json> --stocks S --inflation R
                     [--bootstrap N] [--seed N] [--threads N] [--show RUN]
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
- The traditional and Roth accounts hold `--stocks` in stocks and the rest in
  10-year Treasuries, rebalanced every year. Their real return is the weighted
  mix.
- That real return is put back on the **assumed inflation** (`--inflation`):
  (1 + real) x (1 + R) - 1. The cash account does the same with the T-bill
  return.
- The brokerage account's price return is the mix return minus its
  `dividend_yield`. Dividends are still paid at the plan's yield.
- Every step is rounded half away from zero to 9 decimal places.

Why real returns: everything else in a plan grows at fixed assumed rates,
including spending (`spending_growth`), the Social Security COLA (`ss_cola`)
and bracket indexing (`rules_growth`). Raw nominal returns from the 1970s
(double-digit inflation) next to 2.5% spending growth would overstate how
well those years went. Making returns real and putting them on one assumed
inflation keeps the comparison fair. Set `--inflation` to match the plan's
own assumptions. Year-to-year swings in inflation itself are not modeled.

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
  no conversions           100.0%   919301  2323754  4584935     1299481  1966-1995    214479
  ...
  fill 22% bracket          94.2%   343400  2279790  6241311      522823  1966-1995         0         53.6%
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

## Not modeled

- Changes in inflation from year to year: spending, the COLA and the brackets
  grow at their fixed assumptions in every run.
- Spending cuts in bad years (guardrails), and a separate asset mix for each
  account.
- Fees, and returns outside the US.
