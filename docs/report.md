# Report

`retiretier-cli report` writes one HTML page about a plan file: a summary,
the strategies compared, an optional stress test, and the plan year by year.
Open it in any current browser.

```
retiretier-cli report rules docs/example-brokerage.json -o report.html
retiretier-cli report rules docs/example-stress.json -o report.html \
    --returns data/returns/us-annual.json --stocks 0.6 --inflation 0.025
```

| Flag | |
|---|---|
| `-o FILE` | Where to write the page (required). An existing file is replaced. |
| `--claiming all` or `--claiming A,B,...` | Add a Social Security claiming comparison: every combination of these claiming ages (`all`: 62 to 70). The plan needs `social_security_pia`. `--claiming-horizons Y,Y,...` sets the years to measure at, as in [social-security.md](social-security.md). |
| `--returns FILE` | Add a stress test on this return history. Needs `--stocks` and `--inflation`, and takes `--fees F`, `--bootstrap N`, `--seed N` and `--threads N`, as in [stress-test.md](stress-test.md). |

## What is in it

- **Summary** of the selected plan: the ending value (after tax when
  `ending_traditional_tax_rate` is set), how it compares with the first plan,
  lifetime tax (federal, state, IRMAA), whether spending was funded every year,
  the ending balances by account, and from which year the estate would owe
  federal estate tax and how much at the end, if it would (see "Federal
  estate tax" in [plan-format.md](plan-format.md)). The after-tax estate to
  heirs card subtracts the accounts' share of the estate tax and charitable
  bequests, and the comparison table has an Estate tax column.
- **Strategies compared** (plan files with `variants`): ending value and
  lifetime tax for each plan.
- **Strategy search** (with `--search`): the best ten combinations of
  conversion (how far, and in which years) and withdrawal settings for the
  first plan, and where the plan
  as written ranks; every result is in the table view. See
  [strategy-search.md](strategy-search.md).
- **Stress test** (with `--returns`): for each plan, the median ending value,
  the middle half of runs, the 10th to 90th percentile, the share of runs
  fully funded, and the runs that ran short.
- **Social Security: when to claim** (with `--claiming`): for the first plan,
  a grid of the value at the end of a chosen year for each pair of claiming
  ages, shaded from least to most, with the best and the plan's choice
  marked. Hover over or tab to a cell for its Social Security and tax.
  With a survivor in the plan, a second grid has their own claiming age by the
  age they start the survivor benefit.
- **Year by year** for the selected plan: balances by account, tax by year,
  and a table of every figure with the year's notes (a death, a basis
  step-up, survivor filing). A death is marked on both charts.
  The page's data gives each person's traditional and Roth balances, RMDs,
  withdrawals and conversions for every year.

The plan menu at the top picks the plan for the summary and year-by-year
sections. The address keeps it (`report.html#plan=3`), so a link or a
bookmark opens the same plan. Every chart has a table view (the **Table**
button). Hovering over a chart shows that year's figures. You can also tab to
a chart and use the arrow keys, Home and End. The page follows the
system's light or dark setting; the **Light / dark** button switches it.

When the first plan has an `inflation` (or `rules_growth.cpi_u`), the
**Nominal / 2026 dollars** buttons switch every figure on the page, the
claiming grid included, to start-year dollars (see
[plan-format.md](plan-format.md#start-year-dollars)); the address keeps the
choice (`#plan=1&real=1`). The stress test is always in start-year dollars,
at the inflation given with `--inflation`.

## Privacy

The page holds the plan's figures: names, birth years, balances and taxes.
It loads nothing: the data, styles and code are all in the file, and its
Content-Security-Policy (`default-src 'none'`) stops the browser from fetching
anything, even by mistake. Treat the file like the plan file itself before
you send it to anyone.

## For developers

The page is `core/report/report.html`, compiled into the program at build
time (`cmake/embed_file.cmake`). `report_data()` (core/include/retiretier/report.hpp)
builds the JSON it shows. Money is in whole cents, so the page rounds once,
to whole dollars. With a non-zero inflation, `real` holds the plans (and the
claiming comparison) again in start-year dollars, so the toggle only swaps
which data the page draws. `report_html()` puts the JSON into the page with every
`<` escaped, so a name in the plan cannot end the script element. Opening the
template on its own shows a note that it has no plan in it.

The charts use the validated default chart palette, checked with the palette
validator in light and dark mode. Three light-mode series colors are below
3:1 contrast with the background, so every line is labeled at its end and
every chart has a table view.

`ctest` checks the data and the embedding but needs no browser, so it does
not run the page. After changing the page, generate reports from the examples
and check them in a browser (by hand or headless). Look for: no script
errors, no network requests, hover and keyboard readouts, plan switching, the
table toggle, both color modes, and no sideways scrolling at phone width
(390 px).
