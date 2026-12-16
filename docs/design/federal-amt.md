# Design note: federal alternative minimum tax

Status: proposal, 2026-12-16. Nothing here is built.

## Should RetireTier model it?

Yes, but for one kind of year: a year with a large capital gain.

On ordinary income alone, AMT does not bind for the households RetireTier
plans. I checked 2026 single and joint returns with $150,000 to $1.5 million
of income, with no state tax and with $40,400 of it. Regular tax stayed
above the tentative minimum tax (TMT) in every case. P.L. 119-21 set the
exemption phase-out at $500,000 single and $1,000,000 joint. Below that,
the $90,100 or $140,200 exemption is larger than anything AMT adds back for
a retiree.

A large gain changes that. The gain pushes AMT income (AMTI) over the
phase-out, and at 50 cents a dollar the exemption is soon gone. The year's
ordinary income is then taxed at 26% instead of 10%–24%. The gain itself is
taxed at the same 0/15/20% rates either way. Estimates for 2026, with the
standard deduction and no other adjustments:

| Return | Ordinary income | Long-term gain | Regular tax | TMT | AMT |
|---|---|---|---|---|---|
| Single | $60,000 | $300,000 | $48,634 | $33,068 | 0 |
| Single | $60,000 | $600,000 | $98,452 | $108,194 | $9,742 |
| Single | $120,000 | $1,000,000 | $194,936 | $209,925 | $14,988 |
| Joint | $120,000 | $300,000 | $52,484 | $27,135 | 0 |
| Joint | $200,000 | $1,000,000 | $203,154 | $218,853 | $15,699 |
| Joint | $120,000 | $2,000,000 | $381,024 | $406,515 | $25,491 |

So the AMT starts at roughly $600,000 of gain for a single filer and
$1,000,000 joint, and it levels off once the exemption is gone. RetireTier
already models brokerage sales and realized gains. A plan that sells a
concentrated position in one year understates that year's tax by about
$10,000–$28,000 today, and it gets no credit for spreading the sales over
several years, which a real household would do partly for this reason.

## Scope

Form 6251 as it applies to what a plan models. The steps:

1. **AMTI** = taxable income (Form 1040 line 15), plus:
   - **Itemizing:** the state and local taxes deducted (Schedule A line 7;
     IRC 56(b)(1)(A)(ii)).
   - **Standard deduction:** the standard deduction (IRC 56(b)(1)(E)).
   - **Minus** the IRC 68 overall limitation reduction (the 2/37 rule), if
     section 68 still does not apply for AMT (IRC 56(b)(1)(F)). See the open
     questions.

   No adjustment is needed for medical expenses (the 7.5% floor is the
   same), home mortgage interest (it is acquisition debt), or cash gifts.
2. **Exemption:** the exemption less 50% of AMTI over the phase-out
   threshold, not below zero (IRC 55(d) as P.L. 119-21 amended it).
3. **TMT** on AMTI less the exemption:
   - 26% up to the 28% breakpoint, then 28% (IRC 55(b)(1)).
   - Qualified dividends and long-term gains at the regular 0/15/20% rates
     (Form 6251 Part III, IRC 55(b)(3)), using the same breakpoints as
     regular tax.
4. **AMT** = TMT less regular tax, not below zero (Form 6251 line 11). It
   adds to total federal tax, and so to the year's tax paid from the
   accounts.

**Not modeled,** and listed in plan-format.md's not-modeled list:
- private activity bond interest (`tax_exempt_interest` is taken to be none
  of it);
- incentive stock options;
- depreciation, net operating losses, and the AMT foreign tax credit;
- the minimum tax credit (IRC 53). A prior year's AMT credit only arises
  from deferral items, and none of these is one, so its omission is exact
  for what is modeled.

**Wisconsin has no AMT of its own now.** The 2016 Form 1 had Schedule MT,
but s. 71.08 is no longer in the current statutes (the statutes site
answers "Stats. 71.08 not found"), and the last Schedule MT I found is for
2017. To do: record the act that repealed it in the Wisconsin rules
sources.

## Rules

New federal rules, with Rev. Proc. 2025-32 (2026) and Rev. Proc. 2026-35
(2027) as sources:

| Rule | 2026 | Kind |
|---|---|---|
| `fed.amt.exemption.joint` | 140,200 | published |
| `fed.amt.exemption.unmarried` | 90,100 | published |
| `fed.amt.exemption.mfs` | 70,100 | published |
| `fed.amt.phaseout_threshold.joint` | 1,000,000 | published |
| `fed.amt.phaseout_threshold.other` | 500,000 | published |
| `fed.amt.phaseout_rate` | 0.50 | statutory (P.L. 119-21) |
| `fed.amt.rate_break.other` | 244,500 (to confirm) | published |
| `fed.amt.rate_break.mfs` | half of it | published |
| `fed.amt.rates` | 0.26, 0.28 | statutory |

I confirmed the exemptions and thresholds in the news coverage of Rev.
Proc. 2025-32. The $244,500 breakpoint is my estimate from 2025's $239,100,
not a published figure. All of these get recorded from the revenue
procedures themselves, with hashes, as the rest of the rules are.

## Engine

- **`federal_household_tax`** (household_tax.cpp) figures Form 6251 after
  regular tax. `HouseholdTax` gets an `amt` block: AMTI, the exemption after
  the phase-out, TMT and AMT. `total_federal_tax()` includes AMT.
- **Plans.** The year table's Federal column, the totals, and the cash and
  withdrawal funding all use `total_federal_tax()`, so they pick it up. A
  year that owes AMT gets a note ("AMT X: a capital gain of Y used up the
  exemption").
- **Conversions.** `fill_bracket` tests ordinary taxable income against a
  bracket top. AMT doesn't change that test, and AMT years are gain years,
  where a conversion is unlikely to fit anyway. The strategy search
  compares total tax, so it accounts for AMT without changes.
- **CLI `household`** prints the Form 6251 lines when the household owes
  AMT or comes within $1,000 of it.

### Wisconsin's IRC 68 limitation

DOR's 2016 Form 1 instructions, quoted: "If you owe federal alternative
minimum tax (line 45 of Form 1040), you do not have to limit your federal
itemized deductions when computing the Wisconsin itemized" deduction credit.
That makes the two returns depend on each other both ways:

- Wisconsin's tax depends on whether federal AMT is owed.
- The federal return deducts Wisconsin's tax on Schedule A, and adds that
  tax back for AMT.

`household_taxes` (household_taxes.cpp) already runs federal, then
Wisconsin, then federal again with the state tax. The proposal adds one
step:

1. Figure Wisconsin with the limitation, and the federal return with that
   tax, as now.
2. If that federal return owes AMT, figure Wisconsin again without the
   limitation (a lower Wisconsin tax), then the federal return with the new
   tax.
3. If the federal return still owes AMT, keep it. If it no longer does, keep
   step 1's result and add a note. This is possible only in a narrow band,
   because a lower state tax raises regular tax and lowers the AMT add-back
   by the same amount.

Wisconsin's limitation applies only above $340,750 single or $408,900
joint, and AMT only in large-gain years, so this step rarely runs. It needs
a unit test in that band, even if one has to be constructed.

## Tests

- **Unit:**
  - Form 6251 by hand for each filing status, with and without gains.
  - The exemption phase-out reaching zero.
  - The 26/28% breakpoint.
  - A year exactly at TMT = regular tax.
- **Golden:** a single brokerage retiree who sells a $1,000,000 position
  over one year in one variant and over three years in another, checked
  against the independent reference. The reference gets its own Form 6251
  written from the form and IRC 55–56. The case shows AMT in the one-year
  variant and none in the three-year one, which is the planning point.
- **Wisconsin:** a joint household over $408,900 that owes AMT gets no
  IRC 68 limitation.

## Open questions

Resolve these from the 2026 Form 6251 and its instructions, which may not
be out yet; otherwise from the 2025 ones and the statute:

1. **The senior deduction** (IRC 151(d)(5)(C), $6,000 a person). Is it
   added back for AMT? IRC 56(b)(1)(E) disallows "the deduction for personal
   exemptions under section 151", and the senior deduction sits in section
   151. Adding it back would matter for joint filers 65 and older.
2. **The new IRC 68 (2/37).** Does IRC 56(b)(1)(F) still turn it off for
   AMT, and where does Form 6251 put it?
3. **The non-itemizer charitable deduction** (Form 1040 line 12f, IRC
   170(p)). Is it added back like the standard deduction?
4. **The 2026 28% breakpoint:** record it from Rev. Proc. 2025-32.
5. **The repeal of Wisconsin's minimum tax:** which act repealed s. 71.08,
   and from which tax year.

## Size

About the size of the Wisconsin gift work:
- Form 6251 in household_tax.cpp.
- About 9 rules a year, for 2026 and 2027.
- The Wisconsin step in household_taxes.cpp.
- CLI lines, a plan note, and a short plan-format.md section.
- The reference's Form 6251 and one golden case.

The desktop app needs nothing beyond the note, because AMT is part of the
federal tax it already shows.
