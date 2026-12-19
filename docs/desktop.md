# Desktop app

`retiretier` is a window onto a plan file. Open a plan and change it in the
app's **Edit plan** panel, or in any text editor: each time the file is
saved, the app runs it again and shows the new figures. Nothing is sent
anywhere; the app reads and writes the plan file and reads the rules folder,
and nothing else.

## Build and run

Qt 6.2 or later (Debian or Ubuntu: `sudo apt install qt6-base-dev`):

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETIRETIER_BUILD_QT=ON
cmake --build build
./build/app/retiretier docs/example-aca.json
```

```
retiretier [plan.json] [--rules DIR]
```

With no plan, it opens the last one it showed. **File > Open plan…**
(Ctrl+O) opens another; **File > Run again** (F5) runs the current one now.

### The rules folder

The app needs the `rules/` folder (federal and state tax tables). It looks,
in order, at:

1. `--rules DIR`
2. the folder chosen with **File > Rules folder…** (remembered)
3. `$RETIRETIER_RULES`
4. `rules/`, then `../share/retiretier/rules`, next to the program (an
   installed app: see the README's Install section)
5. `share/retiretier/rules` under the install prefix it was built for
6. the source tree's `rules/` (in a build from source)

The status bar shows the folder in use.

## What it shows

- **Plan** picks the base plan or one of its `variants`; **Dollars** picks
  nominal figures or start-year dollars, with the plan's `inflation` taken out
  (the same figures as `--real`). Start-year dollars need `inflation` set.
- **Summary**: the ending value (after tax when the plan sets
  `ending_traditional_tax_rate`, otherwise the balances' total), lifetime
  federal, state and IRMAA tax, whether spending was fully funded (and if not,
  by how much and from when), ending balances, and notes such as projected
  rules or an unknown IRMAA.
- **Charts**: balances at the end of each year by account (traditional,
  Roth, brokerage, cash) and tax each year (federal, state, IRMAA), as
  stacked bars in the report's colors (dark ones with a dark desktop theme).
  Hover a year for its figures.
- **Year by year**: every year with the CLI `plan` columns (RMDs, QCDs,
  withdrawals, conversions, Social Security, AGI, federal, state, IRMAA, total
  tax; the premium tax credit, cash flow and brokerage columns when the plan
  has them; ending balances and the year's notes). Click a header to sort;
  hover a figure for its exact cents.
- **Strategies compared**: the base plan and every variant, side by side:
  tax, unfunded spending, ending balances and ending value.
- **Strategy search**: tick the box to run the base plan with every
  combination of conversion fill rate and window, IRMAA and premium-tax-credit
  caps, withdrawal limits and withdrawal order (`retiretier-cli search` with
  its defaults), ranked by the ending value, with where the plan as written
  stands (in bold). It runs again on each save while ticked, and follows the
  **Dollars** choice. A search takes about a second for docs/example-aca.json;
  the status bar shows when it is running. See
  [strategy-search.md](strategy-search.md).

- **Stress test**: tick the box to run every plan in the file on sequences
  of returns from US market history (`retiretier-cli stress`). Choose the
  stock share (the rest in 10-year Treasuries) and the sequences: every
  historical window as long as the plan, or runs of years drawn at random
  (how many, and a seed, so the same draws come back). Inflation is the
  plan's (`inflation`, or else `rules_growth.cpi_u`; 2.5% when it has
  neither). A chart shows each plan's ending value after tax, in start-year
  dollars: a line from the 10th to the 90th percentile, a bar from the 25th
  to the 75th, a mark at the median; hover a plan for its figures. The table
  adds how often each plan was funded (hover it for the runs that fell
  short), the median lifetime tax, the worst run and how often each plan ends
  above the base plan on the same returns. It runs again on each save while
  ticked. The market history comes from `data/returns/us-annual.json`, found
  like the rules: `$RETIRETIER_RETURNS`, then `data/returns/us-annual.json`
  or `../share/retiretier/data/returns/us-annual.json` next to the program,
  then under the install prefix, then the source tree's. See [stress-test.md](stress-test.md).

The figures are the engine's own, the same as `retiretier-cli plan`,
`compare`, `search` and `stress`; the app's tests check them against the
engine and the CLI's documented results.

## Editing

**Edit plan** (Ctrl+E, or the toolbar button) opens a panel beside the
results with the fields most often changed: the plan's years, filing status,
state, returns and inflation; spending, cash and the withdrawal order; the
Roth conversion strategy, its years and caps; the deductions (medical
expenses, property tax, mortgage interest, gifts to charity and their
growth), which federal Schedule A and Wisconsin's credits use; rent for
Wisconsin's school property tax and homestead credits; and each person's birth date,
balances, Social Security, Part D coverage and death date. Amounts given by
year show as "by year (in the file)" and are edited in the file, as is a
charitable carryover from before the plan (`deductions.charitable_carryover`). A file
written before `deductions` keeps those amounts in `wisconsin_credits`; the
panel edits them there.

- A change is saved when you leave the field or press Enter, and the plan
  runs again; watch the summary or charts move.
- Before saving, the whole plan, variants included, must still be one the
  engine accepts. If not, the field turns red with the reason and the file is
  left alone.
- Only the value you changed is rewritten. Your file's layout, spacing, key
  order and every field the panel doesn't show stay exactly as they were. A
  field the file didn't have is added after its object's last member; an
  optional field left empty is removed.
- Rates are percentages here (`5` for `"0.05"`); amounts may be typed with
  `$` and commas.
- **Edit > Undo** (Ctrl+Z, outside a text field) and **Redo** step through the
  panel's saves, writing the file back exactly as it was.
- Variants patch the base plan, so a change in the panel reaches them too,
  unless a variant sets that field itself.
- Saves from other editors show up in the panel. While the file is not valid
  JSON the panel is off, with the reason; fix it and save.

Everything else (variants, MAGI history, the brokerage account, income,
planned withdrawals, fixed conversion amounts...) is edited in the file.

## Errors

When a saved file will not run (a JSON typo, a field the engine refuses), the
error appears above the figures, and the figures from the last run that
worked stay, so a half-finished edit doesn't blank the window. Fix the file
and save; the error goes.

## Notes

- Saves are watched both ways editors make them: writing the file in place,
  and writing a new file and renaming it over the old one.
- Plans run on a worker thread; a save during a run starts one more run when
  it ends, and the earlier result is dropped.
- The year-by-year notes quote nominal amounts even in start-year dollars.
