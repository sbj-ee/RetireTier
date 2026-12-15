# Desktop app

`retiretier` is a window onto a plan file. Open a plan, keep editing it in
any text editor, and each time you save, the app runs it again and shows the
new figures. Nothing is sent anywhere; the app reads the plan file and the
rules folder and nothing else.

This is the first milestone: it shows plans but does not edit them yet.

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
4. `rules/`, then `../share/retiretier/rules`, next to the program
5. the source tree's `rules/` (in a build from source)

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
- **Year by year**: every year with the CLI `plan` columns (RMDs, QCDs,
  withdrawals, conversions, Social Security, AGI, federal, state, IRMAA, total
  tax; the premium tax credit, cash flow and brokerage columns when the plan
  has them; ending balances and the year's notes). Click a header to sort;
  hover a figure for its exact cents.
- **Strategies compared**: the base plan and every variant, side by side:
  tax, unfunded spending, ending balances and ending value.

The figures are the engine's own, the same as `retiretier-cli plan` and
`compare`; the app's tests check them against the engine.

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
