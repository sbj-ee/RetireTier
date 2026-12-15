#!/usr/bin/env python3
"""Builds data/returns/us-annual.json from Aswath Damodaran's histretSP.xls.

The spreadsheet's "Returns by year" sheet must first be saved as CSV, for
example with LibreOffice (it writes one CSV per sheet):

  soffice --headless --convert-to \
    'csv:Text - txt - csv (StarCalc):44,34,76,1,,0,false,true,false,false,false,-1' \
    --outdir OUT histretSP.xls

then:

  tools/import_damodaran_returns.py histretSP.xls "OUT/histretSP-Returns by year.csv" \
    --retrieved YYYY-MM-DD > data/returns/us-annual.json

Columns used: Year, "S&P 500 (includes dividends)", "3-month T.Bill",
"US T. Bond (10-year)" and "Inflation Rate". Each percentage is converted
to a fraction and rounded half away from zero to 6 decimal places (the
program's decimals hold at most 9). The sheet's own real S&P 500 return
column is used as a check: it must equal (1 + stocks) / (1 + inflation) - 1
to within the rounding.
"""

import argparse
import csv
import hashlib
import json
import re
import sys
from decimal import ROUND_HALF_UP, Decimal

PLACES = Decimal("0.000001")
COLUMNS = {
    "stocks": "S&P 500 (includes dividends)",
    "bills": "3-month T.Bill",
    "bonds": "US T. Bond (10-year)",
    "inflation": "Inflation Rate",
}
REAL_STOCKS = "S&P 500 (includes dividends)2"


def fraction(cell: str) -> Decimal:
    cell = cell.strip()
    if not cell.endswith("%"):
        raise ValueError(f"not a percentage: {cell!r}")
    return Decimal(cell[:-1]) / 100


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("xls", help="histretSP.xls as downloaded (for its SHA-256)")
    ap.add_argument("csv", help='the "Returns by year" sheet as CSV')
    ap.add_argument("--retrieved", required=True, help="download date, YYYY-MM-DD")
    args = ap.parse_args()

    with open(args.xls, "rb") as f:
        sha = hashlib.sha256(f.read()).hexdigest()
    with open(args.csv, encoding="utf-8", newline="") as f:
        rows = list(csv.reader(f))

    updated = next((r[1] for r in rows if r and r[0].strip() == "Date updated:"), None)
    if not updated or not re.fullmatch(r"\d\d/\d\d/\d{4}", updated):
        raise SystemExit("no 'Date updated:' row")
    mm, dd, yyyy = updated.split("/")

    header_at = next(i for i, r in enumerate(rows) if r and r[0].strip() == "Year")
    header = [c.strip() for c in rows[header_at]]
    col = {}
    for key, name in COLUMNS.items():
        col[key] = header.index(name)  # first match: the nominal block
    real_stocks = header.index(REAL_STOCKS)

    years = []
    for r in rows[header_at + 1 :]:
        if not r or not re.fullmatch(r"\d{4}", r[0].strip()):
            break
        y = int(r[0])
        exact = {k: fraction(r[i]) for k, i in col.items()}
        check = (1 + exact["stocks"]) / (1 + exact["inflation"]) - 1
        if abs(check - fraction(r[real_stocks])) > Decimal("0.000001"):
            raise SystemExit(f"{y}: real stock return check failed")
        entry = {"year": y}
        for k in ("stocks", "bonds", "bills", "inflation"):
            entry[k] = str(exact[k].quantize(PLACES, rounding=ROUND_HALF_UP))
        years.append(entry)

    for a, b in zip(years, years[1:]):
        if b["year"] != a["year"] + 1:
            raise SystemExit(f"gap after {a['year']}")

    doc = {
        "schema_version": 1,
        "dataset": "us-annual-returns",
        "description": "US annual nominal total returns and inflation, calendar years. stocks: S&P 500 "
        "including dividends; bonds: 10-year US Treasury bond; bills: 3-month Treasury bill "
        "(average rate during the year); inflation: CPI. Fractions, rounded to 6 places from the source.",
        "source": {
            "title": "Historical Returns on Stocks, Bonds and Bills: 1928-" + str(years[-1]["year"]),
            "author": "Aswath Damodaran, NYU Stern",
            "url": "https://pages.stern.nyu.edu/~adamodar/pc/datasets/histretSP.xls",
            "page": "https://pages.stern.nyu.edu/~adamodar/New_Home_Page/datafile/histret.html",
            "sheet": "Returns by year",
            "columns": COLUMNS,
            "updated": f"{yyyy}-{mm}-{dd}",
            "retrieved": args.retrieved,
            "content_sha256": sha,
        },
        "years": years,
    }
    json.dump(doc, sys.stdout, indent=2)
    sys.stdout.write("\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
