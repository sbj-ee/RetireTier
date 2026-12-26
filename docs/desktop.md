# Desktop app

`retiretier` is a window onto a plan file. Open a plan and change it in the
app's **Edit Plan…** modal dialog (Ctrl+E), or in any text editor: each time the file is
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

With no plan, it opens the last one it showed, or a welcome page the first
time. **New plan…** (Ctrl+N) asks for the basics, saves a plan in your plans
folder (encrypted if you choose) and shows its results; **Try an example** opens your own copy
of a made-up couple's plan. **File > Open plan…** (Ctrl+O) opens another; **File > Run again** (F5) runs the current one now.

### Help

**Help > User Guide** (F1) and **Help > Glossary** open the [guide](guide.md),
the [glossary](glossary.md) and the docs they link to. They are built into the
app and work offline. **Find on this page** searches the page on show.

### What you'll need

**What you'll need…** in New plan (also **Help > What You'll Need for a
Plan…**) is a checklist of what to have at hand and the document that shows
each item, such as year-end statements, your Social Security Statement and
last year's Form 1040. **Print…** prints it, or saves a PDF. The first part is
all New plan asks for; the rest applies to some people and goes in Edit Plan.

### My Plans

**File > My Plans…** (Ctrl+M) lists your plans: the plan files in one folder,
`Documents/RetireTier` until **Change folder…** picks another (plans already
saved are not moved), and plans opened from other folders. Search by name,
person or year, click a header to sort, and double-click a plan to open it.

- **Rename** and **Duplicate** work on the file. A copy goes in the plans
  folder. A name already in use is refused; nothing is replaced. Save the open
  plan's edits before renaming it.
- **Favorite** keeps a plan at the top.
- **Archive** moves a plan to the folder's `Archive` subfolder; **Show
  archived** lists those, and **Restore** brings one back.
- **Delete** moves the file to the system's trash. A plan kept in another
  folder is only taken off the list. The open plan can't be archived or
  deleted.
- **Compare** opens the selected plan next to the open one. See below.

### Compare plans

**File > Compare Plans…** puts plans from different files side by side. Tick
two or more; **Include their variants** adds those too. The table shows what
each plan leaves, its spending, tax, Social Security and conversions, and then
what each one assumes and decides, with differences in bold.

- Figures are for the years every plan covers, in dollars of the first of them
  when every plan sets inflation, each at its own.
- A list above the table says what keeps the plans from being like for like:
  different years, spending, savings, returns, or tax rates on what is left.
  When they spend different amounts, no plan is called the best.
- Files are read as saved, so save the open plan's edits first. Nothing is
  changed.
- An encrypted plan asks for its passphrase, and the window closes after the
  same idle time that locks a plan.

The files are the only store: copy or back up the folder as you like. The
app's settings remember the folder and the paths of favorites and of plans
opened elsewhere. An encrypted plan shows only its file name and date.

### Snapshots

**File > Snapshots…** lists dated copies of the open plan. **Take snapshot**
keeps the plan as it is now, with a note if you type one.

- **Restore** returns the plan to a snapshot. The plan as it was is kept as a
  snapshot first, marked "Before restoring".
- **Open as a new plan** copies a snapshot to your plans folder and opens it.
- **Delete** moves a snapshot to the system's trash.

They are ordinary plan files in `Snapshots`, next to the plan, and go with it
when My Plans renames, archives or deletes it. An encrypted plan's snapshots
are encrypted with the passphrase it had when each was taken: after changing
the passphrase, keep the old one to open earlier snapshots. Notes are part of
the file names, so they are not encrypted.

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
  rules, an unknown IRMAA, federal estate tax (from which year, and the
  amount at the end; the year's note shows how it is figured), or
  Wisconsin's IRC 68 limitation (the year's
  note gives the amount, the reduction and what it took off Schedule 1).
  When the file has two or more plans, a framed line under the units names
  the plan with the highest ending value (after tax when the plan sets
  `ending_traditional_tax_rate`), in the dollars the **Dollars** toggle shows,
  or every plan that ties for it; **Show it** switches to that plan. The title of the plan on show starts with
  **Best ·** when that plan is the best or ties for best. A single plan shows
  no such line.
- **Charts**: three sub-tabs, all following the **Dollars** toggle (nominal
  or start-year dollars) and light/dark desktop theme:
  - **Balances & Tax**: balances at the end of each year by account
    (traditional, Roth, brokerage, cash) and tax each year (federal, state,
    IRMAA), as stacked bars in the report's colors. Hover a year for its
    figures.
  - **MAGI & IRMAA**: annual MAGI plotted against stepped IRMAA bracket
    threshold bands for each year's filing status (including filing-status
    shifts after a spouse's death). Highlights IRMAA cliff crossings and
    Form SSA-44 override years with non-overlapping callout pills, shows
    exact year, MAGI, lookback or SSA-44 MAGI, active tier, cliff headroom,
    and annual surcharge on hover, and supports high-DPI **Export PNG…**.
  - **Scenario Comparison**: overlays the base plan and its scenario
    variants on one line chart with a **Metric** selector (*Portfolio /
    Ending Wealth*, *Cumulative Taxes*, *Annual MAGI*, *Funded Spending /
    Cash Flow*), per-scenario visibility checkboxes, a **Show annotations**
    toggle, non-overlapping milestone callout pills (per-person retirement,
    Medicare start / deferral end, Social Security claim, RMD start, IRMAA
    cliff, Form SSA-44 override, and survivor transition), hover readouts
    with deltas vs. base, and high-DPI **Export PNG…**.
- **Year by year**: every year with the CLI `plan` columns (RMDs, QCDs,
  withdrawals, conversions, Social Security, AGI, federal, state, IRMAA, total
  tax; the premium tax credit, cash flow and brokerage columns when the plan
  has them; ending balances and the year's notes). Click a header to sort;
  hover a figure for its exact cents.
  The year stays in view when the table scrolls sideways, and columns with
  nothing in any year are left out; a line above the table names them, with a
  link to show them.
- **Best plan** (or **Find my best plan** on the toolbar): searches Social
  Security ages, conversions and withdrawals together for the base plan, and
  says what the best found does and is worth. It runs only when asked; stop it
  at any time. A result is marked out of date when the plan changes. Save it as
  a variant, or open a summary for your accountant to print. With encrypted-only
  exports set, the summary can be read but not printed. See
  [best-plan.md](best-plan.md).
- **Claiming ages**: runs the base plan with every choice of Social Security
  ages still open, and shows what each leaves, as a grid. For a widow or
  widower, a grid sets the age they claim their own benefit against the age
  they start the survivor benefit. Another sets both people's claiming ages
  against each other. Pick an earlier year to see what each choice leaves if
  the plan ended then, and choose a box for the Social Security and tax behind
  it. **Save as a variant** adds the chosen ages to the plan file, with the
  variant keeping its own copy of the people. It needs each person's PIA, runs only when asked, and is marked out of
  date when the plan changes. See [social-security.md](social-security.md).
- **Strategies compared**: the base plan and every variant, side by side:
  tax, unfunded spending, ending balances and ending value.
- **Strategy search**: choose **Run strategy search** to run the base plan with every
  combination of conversion fill rate and window, IRMAA and premium-tax-credit
  caps, withdrawal limits and withdrawal order (`retiretier-cli search` with
  its defaults), ranked by the ending value, with where the plan as written
  stands (in bold). It runs again on each save until you turn that off, and follows the
  **Dollars** choice. A search takes about a second for docs/example-aca.json;
  the status bar shows when it is running. See
  [strategy-search.md](strategy-search.md).

- **Stress test**: choose **Run stress test** to run every plan in the file on sequences
  of returns from US market history (`retiretier-cli stress`). Choose the
  stock share (the rest in 10-year Treasuries), for the accounts the plan
  doesn't give their own in Edit Plan (Stocks %), the yearly fees your funds
  and adviser charge, and the sequences: every
  historical window as long as the plan, or runs of years drawn at random
  (how many, and a seed, so the same draws come back). Inflation is the
  plan's (`inflation`, or else `rules_growth.cpi_u`; 2.5% when it has
  neither). A chart shows each plan's ending value after tax, in start-year
  dollars: a line from the 10th to the 90th percentile, a bar from the 25th
  to the 75th, a mark at the median; hover a plan for its figures. The table
  adds how often each plan was funded (hover it for the runs that fell
  short), the median lifetime tax, the worst run and how often each plan ends
  above the base plan on the same returns. It runs again on each save until
  you turn that off. **Save with plan** keeps the settings in the plan file
  ([`stress_test`](plan-format.md#stress-test-settings)), so they are there
  when you open it again; until then a change lasts only while the window is
  open. The market history comes from `data/returns/us-annual.json`, found
  like the rules: `$RETIRETIER_RETURNS`, then `data/returns/us-annual.json`
  or `../share/retiretier/data/returns/us-annual.json` next to the program,
  then under the install prefix, then the source tree's. See [stress-test.md](stress-test.md).

The figures are the engine's own, the same as `retiretier-cli plan`,
`compare`, `search` and `stress`; the app's tests check them against the
engine and the CLI's documented results.

## Editing

**Edit Plan…** (Ctrl+E, **Edit > Edit Plan…**, or the toolbar button) opens a
resizable modal dialog covering all of the plan's inputs without hand-editing
JSON, leaving the full main-window width for Summary, Years, Charts, and
Compare. Every tab, input field, and button includes a plain-English tooltip.
Lists show names ("Married filing jointly") for the values the file keeps as
codes (`mfj`). Edits are staged in memory until you click **Apply** (saves and updates the
live views while keeping the dialog open) or **OK** (saves and closes);
clicking **Cancel** discards any unapplied edits since opening the dialog or
since the last **Apply**:

Some fields need others: filling a tax bracket needs the bracket, a Social
Security PIA needs a claiming age (and, for a couple, both for each person).
When a change needs something more, the form keeps it and marks each field
still needed **(required)**, or **(clear this)** when the new value replaces
an old one. The message above the tabs lists them, with the person and the
tab when they are elsewhere. Picking from a list moves the cursor to the
field it needs. Everything is saved together once the last one is filled in;
until then **Apply** and **OK** take you to what is missing. Setting the
first field back, or **Cancel**, drops the change. An asterisk marks fields the
plan's current choices require.

The **Plan** tab's Deductions section also has a row for each of the 5 years
before the plan's first year, **Carryover from** that year: gifts to charity
made then that your last return carries over
(`deductions.charitable_carryover`). The rows follow the first year; moving
it is refused while the carryover has a year more than 5 before the new
first year. Clearing every row removes the object. A file written before
`deductions` keeps those amounts in `wisconsin_credits`; the panel edits
them there, and has no insurance premium or carryover rows (they belong in
`deductions`).

The **Plan** tab's **Estate** section is for the federal estate tax:
**Other assets** (a home, life insurance and other property the plan
doesn't spend or tax, net of debts) and their growth, in a one-person
plan **Spouse's unused estate exclusion**, and the estate's deductions:
**Debts and expenses**, **Charitable bequest** and **Charitable share %**.
Taxable gifts made before the first year (`estate.prior_taxable_gifts`)
are edited in the JSON. A **Gift** event on the **Real Estate & Events**
tab takes the number of **Gift recipients** and who it is **Gift from**. Clearing the last field of any
object (the brokerage account, `estate`, `wisconsin_credits`, a carryover)
removes the object from the file.

The **Brokerage** tab also has **Planned sale** rows, one for each of the
plan's first 5 years (named by year, following the first year), for
`brokerage.planned_sales`: the least to sell that year, such as a large
position sold at once or over several years. Sales in later years are
edited in the file.

**Wisconsin credits** has the same rows for Wisconsin's own carryover,
**WI carryover from** each year (`deductions.wi_charitable_carryover`):
Wisconsin limits gifts to 50% of AGI with no 0.5% floor, so its carryover
can differ. They are on only when the plan's state is Wisconsin. While the
file has no Wisconsin carryover, Wisconsin uses the federal one, and each
row shows that year's federal amount greyed ("federal: 1800"). The first
change copies the federal years in and then sets that year, so the others
keep what the form showed. Clearing every row leaves an empty object (no
Wisconsin carryover) while there is a federal one.

**WI mortgage interest** (`deductions.wi_mortgage_interest`) is the
interest Wisconsin's limits allow, when it differs from the mortgage
interest above ($1,000,000 of debt and $100,000 of home equity debt from
2026, against $750,000 federally). Empty, Wisconsin uses the federal
amount.

- **Plan**: plan years, description, filing status, survivor filing status,
  state, returns, Social Security COLA, health premium growth, inflation,
  spending, cash, withdrawal order, ending tax rates, Roth conversion
  strategy and caps, withdrawal limits, deductions (federal Schedule A and
  Wisconsin credits), Wisconsin rent (school property tax and homestead credits), projected rules growth, capital
  loss carryovers, the estate (for the federal estate tax), MAGI history (IRMAA two-year lookback), and Form SSA-44
  override years.
- **People**: each person's name, birth date, blindness flag, traditional
  and Roth balances, Social Security (PIA and claiming/survivor ages, or
  annual benefit and start year), RMD applicable age, annual QCD, Part D
  coverage, Marketplace premiums, death date, retirement date, wages,
  traditional and Roth 401(k) contributions, employer match, and Medicare
  deferral (defer until retirement, or a Medicare start year and month).
- **Income**: recurring annual pensions and annuities, wages, other ordinary
  income, adjustments, interest (taxable, U.S. government, tax-exempt, and
  Wisconsin-exempt), dividends, and capital gains.
- **Brokerage**: market value, cost basis, dividend yield, qualified
  dividend share, price return, share in stocks, step-up at death, planned sales for the
  plan's first 5 years, and a button to remove the brokerage account
  cleanly.
- **Variants**: add, duplicate, rename, and remove scenario variants, edit
  common overrides directly, or edit the variant's full RFC 7386 JSON merge
  patch with live validation.
  **Make this the base plan** swaps the selected variant with the base: every
  plan's results stay the same, and one Undo puts it back. A variant's
  **Notes**, like the plan's, show on the Summary when it is the plan on show.

Each section shows its common fields. **More options** at its end opens the
rest; hover it to see which they are. A rarer field shows by itself when the
plan sets it, or when something you entered needs it.

Amounts show as $900,000 and dates as 09/05/1961. Type `900000` or
`1961-09-05` if you like; the file keeps those plain forms. The calendar in a
date field picks a date.

**Form SSA-44 override years** (on **Plan**) lists the plan years in which a
life-changing event lets IRMAA use that year's own MAGI. Type a year and
choose **Add year**; select a year and choose **Remove year**. Removing the
last year removes `ssa44_override_years` from the file. Each year must be a
plan year.

Amounts given by year show as "by year (in the file)". A **By year...**
button beside each such amount (recurring income, deductions, Wisconsin
rent, each person's wages and workplace contributions, and a variant's
pension override) opens an editor that switches between **Same amount every
year** and **Amounts by year**. In the list, **Add year** and **Remove
year** add and remove rows, and the rows are saved sorted by year; a year
not listed is 0. Leaving the amount empty, or the list with no rows,
removes the field. Values you don't change keep their text as written in
the file. Planned withdrawals and fixed conversion amounts by year are still
edited in the file.
A file written before `deductions` keeps those amounts in `wisconsin_credits`;
the panel edits them there.

The **Plan** tab also includes a **Cash buckets** group to add, update, or
remove named `cash_buckets` entries (replacing single `cash_balance` /
`cash_return`), including per-bucket `tax_treatment` (`ordinary`, `treasury`,
`municipal`, or `i_bond`), optional `accrued_interest` for Series I savings
bonds, `withdrawal_priority`, and the **Exclude from automatic withdrawals
(ring-fence)** checkbox (`exclude_from_withdrawals`).

- A change is saved when you leave the field, press Enter, or choose
  **File > Save** (Ctrl+S), and the plan runs again; watch the summary or
  charts move. Uncommitted edits mark the window title with `*` and can be
  discarded with **Edit > Revert unsaved edits**.
- **File > Save As…** (Ctrl+Shift+S) saves a copy of the plan to a new file
  and opens it.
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

## Errors

When a saved file will not run (a JSON typo, a field the engine refuses), the
error appears above the figures, and the figures from the last run that
worked stay, so a half-finished edit doesn't blank the window. Fix the file
and save; the error goes.

## PDF report

**File > Export PDF Report…** writes the plan the window shows, in the
dollars it shows (nominal or start-year), as a landscape US Letter PDF to
print or hand to an accountant:

- the summary (ending value, lifetime tax, whether spending was funded, the
  ending balances and the notes) and, for a file with variants, the
  strategies compared;
- the **Balances** and **Tax** charts, one page;
- every year's figures in two tables, income and tax, then spending and
  balances, followed by each year's notes.

Everything is sized to the page: the tables are as wide as the page, their
type shrinks (to 6.5 pt at the least) only when a plan has too many columns
for the full size, a long table carries on to the next page between rows
with its heading and header row repeated, and a heading never sits at the
foot of a page apart from its table. Every page has the RetireTier version,
the plan, the date and its page number.

A PDF can't be encrypted, so with **Encrypted-only exports and backups** on
the export is refused; use **Export Encrypted HTML Report…** instead.

## Notes

- Saves are watched both ways editors make them: writing the file in place,
  and writing a new file and renaming it over the old one.
- Plans run on a worker thread; a save during a run starts one more run when
  it ends, and the earlier result is dropped.
- The year-by-year notes quote nominal amounts even in start-year dollars.

## References, click-to-explain citations, and rule freshness

- **Rule year in the status bar:** A badge at the right of the status bar shows the rule years loaded for the plan's jurisdictions, for example `Rules: US 2026–2027 · WI 2026`. When there are stale-rule warnings it adds `(stale)`, and hovering it lists the warnings.
- **Stale-rule warnings:** An amber banner in the status bar appears when rules may be out of date: the plan starts after the latest published rule year (so every plan year is projected), a pack's latest year is older than the current calendar year, a rule year is still pending (for example Wisconsin 2027), a pack is only partial or provisional, the latest verification date is over 18 months old, or a citation is marked stale or superseded. Warnings never stop a plan from running, and nothing is checked over the network. **View References** opens the References tab, which lists every warning.
- **References tab:** Lists the loaded rule packs (jurisdiction, published years, pending or partial years, last verified date, status) and every official citation in the rules folder, with topic, jurisdiction, rule year, document and title, publisher, and verification date. Type in the search box or pick a jurisdiction or topic to filter. The details pane shows the section or locator, dates, the official URL, and the rules that cite it. **Copy reference URL** copies the link to the clipboard; RetireTier never opens or fetches it.
- **Click to explain:** In **Year by year**, click any calculated cell (the tooltip shows "click to explain & view citations") to open an explanation of that number: its value, a step-by-step breakdown with that year's figures, the rule year used (and whether it was projected from an earlier year), and the official citations. On **Summary**, use **Explain…** beside the ending value, lifetime tax, spending, or ending balances. In the dialog, **View in References** (or double-click a citation) jumps to that citation in the **References** tab. Locking an encrypted plan closes any open explanation.

## Encrypted plans and auto-lock

- **Open and save encrypted plans:** `File > Open plan…` auto-detects encrypted `.rtplan` files and prompts for the passphrase. Use `File > Save Encrypted…` (or `File > Save As…` with `.rtplan`) to encrypt a plan with Argon2id + XChaCha20-Poly1305 and `0600` file permissions.
- **Change passphrase:** `File > Change Passphrase…` verifies the current passphrase and re-encrypts the file atomically with a fresh salt and nonce.
- **Lock and auto-lock:** Choose `File > Lock Plan Now` (`Ctrl+L`) or configure `File > Auto-Lock Timeout` (default 15 minutes) to automatically wipe in-memory keys, plaintext, tables, and charts after inactivity and require your passphrase to unlock.
- See [docs/encryption.md](encryption.md) for the envelope format, CLI commands, and memory-hygiene details.

## Privacy preferences, encrypted-only exports, and OS keychain

- **Offline by default:** The status bar displays `Offline` when both optional network switches (`Allow app update checks` and `Allow tax-rule update checks`) are off. Configure them under `File > Privacy Preferences…`.
- **Encrypted-only exports and backups:** Enable **Encrypted-only exports and backups** in `File > Privacy Preferences…` to block plaintext JSON `Save As`, PNG chart exports, PDF reports, and unencrypted HTML report exports. Use `File > Create Encrypted Backup…` (writes a `.rtplan` backup with `0600` permissions) and `File > Export Encrypted HTML Report…` (writes an authenticated `.html.enc` envelope).
- **Optional OS keychain unlock:** When an OS keychain backend is available (macOS Keychain or Linux Secret Service), unlock and Save Encrypted dialogs show an unchecked-by-default **Remember passphrase in OS keychain** option. Saved passphrases unlock the plan on open, rotate automatically when you use `File > Change Passphrase…`, can be cleared with `File > Forget Saved Passphrase`, and appear as an explicit **Unlock with OS Keychain** button on the lock screen (never auto-unlocking right after locking).


## Signed in-app updater (`Help > Check for Updates…`)

- **Strictly offline by default:** RetireTier never checks for updates on startup and never runs a background timer. Choosing **Help > Check for Updates…** while `Allow app update checks` is off makes zero network requests and offers an **Open Privacy Preferences…** button.
- **Cryptographic verification:** When enabled and explicitly invoked, RetireTier fetches release metadata from GitHub Releases over HTTPS (restricted to GitHub release hosts, including redirects). Clicking **Download & Verify** downloads `SHA256SUMS` and `SHA256SUMS.minisig`, verifies the `minisign` signature against the public key compiled into the binary (failing closed if no key is configured or verification fails), downloads the platform package (`.deb` on Linux, `.dmg` on macOS), and checks its SHA-256 digest against the signed `SHA256SUMS`. Any file that fails verification is deleted immediately.
- **No silent privilege escalation:** On Linux, when RetireTier was installed from the `.deb`, **Install** asks for your password through `pkexec` and runs RetireTier's install helper (`/usr/lib/retiretier/install-update`). As root, the helper copies the package into a folder only root can write, checks its SHA-256 against the signed value once more, and only then installs that copy with `apt-get`, so a package swapped in after verification is refused. Otherwise, and on macOS, the verified package is saved to your downloads folder with instructions (`sudo apt install` on Linux, drag-to-Applications on macOS). See [docs/releasing.md](releasing.md) for signing key setup and manual verification.
