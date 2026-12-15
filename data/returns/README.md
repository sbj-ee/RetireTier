# Historical returns

`us-annual.json` is the history `retiretier-cli stress` draws from (see
[docs/stress-test.md](../../docs/stress-test.md)): US calendar-year returns,
one entry per year with no gaps.

| field | series |
|---|---|
| `stocks` | S&P 500, dividends included |
| `bonds` | 10-year US Treasury bond (total return) |
| `bills` | 3-month US Treasury bill (average rate during the year) |
| `inflation` | CPI |

The values are fractions (`"-0.259018"` is -25.9018%), rounded half away from
zero to 6 decimal places from the source. `source` records where they come
from: the URL, the sheet and column names, the source's own update date, the
date the file was downloaded, and the SHA-256 of the downloaded file.

## Source

Aswath Damodaran (NYU Stern), *Historical Returns on Stocks, Bonds and Bills*,
histretSP.xls, sheet "Returns by year":
<https://pages.stern.nyu.edu/~adamodar/New_Home_Page/datafile/histret.html>.
It is widely used and updated each January. The current file covers
1928-2025 (updated 2026-01-01).

## Updating

1. Download histretSP.xls (link on the page above) into an empty directory.
2. Save each sheet as CSV, for example with LibreOffice:

   ~~~sh
   soffice --headless --convert-to \
     'csv:Text - txt - csv (StarCalc):44,34,76,1,,0,false,true,false,false,false,-1' \
     --outdir OUT histretSP.xls
   ~~~

3. Rebuild the file:

   ~~~sh
   tools/import_damodaran_returns.py histretSP.xls "OUT/histretSP-Returns by year.csv" \
     --retrieved YYYY-MM-DD > data/returns/us-annual.json
   ~~~

   The script finds the columns by their headers. It checks that every year
   is present and that the sheet's own real S&P 500 return equals
   (1 + stocks) / (1 + inflation) - 1, so a column mix-up fails loudly.

4. Run the tests. The stress golden test and the CLI stress tests pin results
   that use these numbers, so a new year changes their expected values. A
   revised past year changes them as well. Check each changed window against
   the new data before you update the tests.
