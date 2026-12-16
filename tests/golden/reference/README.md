# Golden reference

`reference.py` computes the expected values of the golden plan and stress
cases (`tests/golden/plan/`, `tests/golden/stress/`) independently of the
engine: written from the IRS and Wisconsin documents and
[docs/plan-format.md](../../../docs/plan-format.md), reading only rule values
from `rules/`. Standard library only.

```sh
python3 -I tests/golden/reference/reference.py --check tests/golden/plan/*-2026-2028.json tests/golden/stress/*.json
python3 -I tests/golden/reference/reference.py --write tests/golden/plan/brokerage-2026-2028.json
```

`--check` compares with each file's `expected`; `--write` replaces it,
keeping the file's layout. When a change to the engine moves a golden value,
change this script from the documents first, then `--write`, then the golden
tests check the engine against it. `--without-wi-insurance` leaves out the
Wisconsin medical care insurance subtraction and the premiums counted as
medical expenses: with it, the script reproduces the values the cases had
before those, which checks the script against the earlier reference.

It covers what these cases use, and refuses plans with anything else
(Marketplace coverage, Social Security from a PIA, withdrawal limits, the
deductions other than mortgage interest, cash gifts and Wisconsin's gift
carryover). The
ACA, Social Security and household golden cases have their own references
(see each case's `assumptions`).
