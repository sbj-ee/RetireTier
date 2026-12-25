# Design note: federal alternative minimum tax

Status: built 2026-12-16 (see "As built" at the end, which says where the
build differs from this proposal). The user-facing description is the
"Alternative minimum tax" section of docs/plan-format.md.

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
   - **The senior deduction** (Schedule 1-A line 37; Form 6251 lines
     1a–1b). The 2025 instructions: it "is treated as a personal exemption
     that is added back to alternative minimum taxable income".
   - **Itemizing:** the state and local taxes deducted (Schedule A line 7;
     Form 6251 line 2a; IRC 56(b)(1)(A)(ii)).
   - **Standard deduction:** the standard deduction, Form 1040 line 12e
     (line 2a; IRC 56(b)(1)(D)). Not line 12f, the deduction for
     non-itemizers' gifts: it comes from §170(p) through §63(b), not the
     §63(c) standard deduction that (D) disallows, and line 2a takes only
     line 12e.
   - **Minus** the IRC 68 overall limitation reduction (the 2/37 rule):
     "Section 68 shall not apply" (IRC 56(b)(1)(E), unchanged by P.L.
     119-21). The 2026 Form 6251 will say on which line; the 2025 form
     predates the rule.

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

**Wisconsin has no AMT of its own now.** The 2016 Form 1 had Schedule MT.
The 2019 statutes gave s. 71.08 a sunset: "This section does not apply to
taxable years beginning after December 31", with the year missing from
the page's text. Its history lists 2017 Wis. Acts 58 and 59. The current
statutes no longer have s. 71.08 ("Stats. 71.08 not found"), and the last
Schedule MT I found is for 2017. So it most likely ended after tax year
2017. That's enough to leave it out, but the act and year still need
recording from the session law.

## Rules

New federal rules, with Rev. Proc. 2025-32 (2026) and Rev. Proc. 2026-35
(2027) as sources:

| Rule | 2026 | Kind |
|---|---|---|
| `fed.amt.exemption.joint` | 140,200 | published |
| `fed.amt.exemption.unmarried` | 90,100 | published |
| `fed.amt.exemption.mfs` | 70,100 | published |
| `fed.amt.phaseout_threshold.joint` | 1,000,000 | published |
| `fed.amt.phaseout_threshold.other` | 500,000 (married filing separately too) | published |
| `fed.amt.phaseout_rate` | 0.50 | statutory (P.L. 119-21) |
| `fed.amt.rate_break.other` | 244,500 | published |
| `fed.amt.rate_break.mfs` | 122,250 | published |
| `fed.amt.rates` | 0.26, 0.28 | statutory |

All from Rev. Proc. 2025-32 sec. 4.10 (sha256 e9ada115…635b, from
irs.gov/pub/irs-drop/rp-25-32.pdf, 2026-12-16), which also gives the full
phase-out points: $680,200 single and $1,280,400 joint. Those are what a
50% rate gives, which confirms the rate. Sec. 2.07 notes the $1,000,000
joint threshold isn't indexed before 2027. 2027's come from Rev. Proc.
2026-35.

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
Its 2026 Schedule I instructions keep the exception (Part II, difference 1).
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

Wisconsin's limitation applies only above $340,600 single or $408,750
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
- **Wisconsin:** a joint household over $408,750 that owes AMT gets no
  IRC 68 limitation.

## Questions settled

Researched 2026-12-16 from the 2025 Form 6251 (sha256 6995bfd2…ea3f) and
its instructions (Jan 8, 2026; sha256 b130e873…6753), Rev. Proc. 2025-32,
and IRC 56 as it now reads (Cornell LII, with P.L. 119-21's §174A):

1. **The senior deduction is added back.** The 2025 instructions: it "is
   treated as a personal exemption that is added back to alternative
   minimum taxable income"; line 1 was split into 1a–1b for it. In
   practice it rarely matters: the deduction phases out at 6% of MAGI over
   $75,000 ($150,000 joint), so it's already zero in the large-gain years
   where AMT binds. The engine still adds back whatever was taken.
2. **The 2/37 IRC 68 limitation doesn't apply for AMT.** IRC 56(b)(1)(E),
   "Section 68 shall not apply", is still in the statute. Its line on the
   2026 Form 6251 is to be read when the form is out.
3. **The deduction for non-itemizers' gifts stays allowed** (see step 1
   above). To recheck against the 2026 form.
4. **The 2026 28% breakpoint is $244,500** ($122,250 married filing
   separately), from Rev. Proc. 2025-32 sec. 4.10.
5. **Wisconsin's minimum tax most likely ended after tax year 2017.** The
   statutes site's text leaves the year blank, so the act and year are
   still to record from the session law.

Still open: how the 2026 Form 6251 lays out points 2 and 3. That changes
which lines the CLI prints, not the computation.

## Size

About the size of the Wisconsin gift work:
- Form 6251 in household_tax.cpp.
- About 9 rules a year, for 2026 and 2027.
- The Wisconsin step in household_taxes.cpp.
- CLI lines, a plan note, and a short plan-format.md section.
- The reference's Form 6251 and one golden case.

The desktop app needs nothing beyond the note, because AMT is part of the
federal tax it already shows.

## As built

- **Rules.** Fewer than proposed: `fed.amt.exemption.joint` and
  `.unmarried`, `fed.amt.phaseout_threshold.joint` and `.other`,
  `fed.amt.phaseout_rate`, `fed.amt.rate_break`, `fed.amt.rate_low` and
  `fed.amt.rate_high`. Married filing separately takes half the joint
  exemption and half the breakpoint in code (IRC 55(d)(1)(C), (b)(1)(C)),
  so projected years keep the halves exact. 2027: $144,700 / $93,000
  exemptions, $1,031,900 / $515,950 thresholds, $252,500 breakpoint (Rev.
  Proc. 2026-35 sec. 3.11). IRC 55 and 56 are references (Cornell LII,
  sha256 abb9f5e4… and 327af435…).
- **Married filing separately.** Not in the proposal: the sentence of IRC
  55(d)(2) after (C) adds to AMT income the lesser of a share of the excess
  over the point where the exemption is gone, or the exemption. (d)(4)(A)(ii)(IV)
  puts "50 percent" for "25 percent" in paragraph (2), so the share is
  50%, and the point is $500,000 + $70,100 / 50% = $640,200, which is
  Rev. Proc. 2025-32's complete phase-out amount. The 2025 Form 6251
  instructions show the old 25% version.
- **Engine.** `HouseholdTax::amt` holds Form 6251's lines; `apply_amt`
  follows the 2025 form line by line, Part III included. Years whose rules
  have no AMT amounts (2025's partial file) figure none.
- **Wisconsin.** As proposed, in `household_taxes`; the rare case where the
  waiver would undo the AMT is tested with the SALT floor lifted, since at
  incomes that owe AMT the $10,000 floor otherwise keeps the Wisconsin tax
  from moving anything federal.
- **Golden case.** A plan cannot schedule a sale: the brokerage account
  sells only what spending needs. So the proposed one-year-versus-three-years
  case needs a plan field for planned sales: since built
  (`brokerage.planned_sales`, golden plan planned-sales-2026-2028, where the
  one-year sale owes $13,630 of AMT and the spread one none).
  amt-2026-2028 instead has a Wisconsin single filer on $150,000 of interest
  spending $750,000 a year from a low-basis account: AMT of about $10,500
  each year and the Wisconsin limitation waived. The reference figures AMT
  its own way, from IRC 55-56 (AMT income as AGI less the deductions AMT
  allows; the gains' rates by bracket room), not from the form's lines.
