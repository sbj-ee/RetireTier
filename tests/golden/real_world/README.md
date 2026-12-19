# Real-world golden cases

Published, fully worked cases from official sources, run by `tests/golden/test_real_world.cpp`. Each fixture records:

- `source`: title, publisher, document ID, URL, retrieved date and the exact section or example (`locator`)
- `assumptions`: anything RetireTier needs that the source does not state, written out
- `differences_from_retiretier_model`: where the source and RetireTier legitimately differ (for example, whole-dollar rounding)
- `tolerance_cents`: 0 where the source is exact; 100 where the source rounds to whole dollars

Rules: no invented cases. If a source leaves out an input, either state the assumption in the fixture or skip the case. Every fixture must be listed below (a test checks this).

Retrieved dates are 2026-12-14 (America/Chicago).

## Index

| Fixture | Area | Source and location | Checks | Tolerance |
|---|---|---|---|---|
| `fedtax-i1040-2025-tax-table-full.json` | federal tax | [Instructions for Form 1040 (2025)](https://www.irs.gov/instructions/i1040gi), 2025 Tax Table, every row from $0 to $100,000, all four filing-status columns | 2,062 rows x 4 statuses = 8,248 published amounts | exact |
| `fedtax-i1040-2025-tax-table-sample.json` | federal tax | [Instructions for Form 1040 (2025)](https://www.irs.gov/instructions/i1040gi), 2025 Tax Table, Sample Table example | MFJ taxable income $25,300 -> $2,562 | exact |
| `fedtax-rp-2024-40-base-amounts.json` | federal tax | [Rev. Proc. 2024-40](https://www.irs.gov/pub/irs-drop/rp-24-40.pdf), Section 3.01, Tables 1-4 | 24 published 2025 base amounts | exact |
| `fedtax-rp-2026-35-base-amounts.json` | federal tax | [Rev. Proc. 2026-35](https://www.irs.gov/pub/irs-drop/rp-26-35.pdf), Section 3.01, Tables 1-4 ("$X plus N% of the excess over") | 24 published 2027 base amounts | exact |
| `fedtax-rp-2025-32-base-amounts.json` | federal tax | [Rev. Proc. 2025-32](https://www.irs.gov/pub/irs-drop/rp-25-32.pdf), Section 4.01, Tables 1-4 ("$X plus N% of the excess over") | 24 published 2026 base amounts | exact |
| `fedtax-rp-2025-32-standard-deduction.json` | federal tax | [Rev. Proc. 2025-32](https://www.irs.gov/pub/irs-drop/rp-25-32.pdf), Section 4.14(1) and (3) | 2026 standard deduction and aged/blind additional amounts | exact |
| `wi-dor-2026-base-amounts.json` | state tax | [Wisconsin DOR: Tax Rates](https://www.revenue.wi.gov/Pages/FAQS/pcs-taxrates.aspx), 2026 rate schedules ("$X plus N% of the excess over") | 9 published 2026 Wisconsin base amounts | exact |
| `wi-dor-2026-school-property-tax-credit-tables.json` | state tax | [2026 Form 1 Instructions](https://www.revenue.wi.gov/TaxForms2026/2026-Form1-Inst.pdf), Line 17a Renter's and Line 17b Homeowner's School Property Tax Credit Tables | every row of both tables (rent with and without heat; property taxes) at both ends: 353 published credits | exact |
| `wi-dor-2026-homestead-credit-tables.json` | state tax | [2026 Homestead Credit Instructions](https://www.revenue.wi.gov/TaxForms2026/2026-ScheduleH-Inst.pdf), Homestead Credit Computation Tables A and B | every row of both tables at both ends, and that they leave no gaps: 147 household income amounts (Table A) and 148 credits (Table B). Table A matches the statute's 8.785% only as 1,460 / 16,620 unrounded | exact |
| `ss-p915-2026-example-1.json` | social security taxation | [Pub. 915 (2026)](https://www.irs.gov/publications/p915), Examples, Example 1 and Filled-in Worksheet 1 | Single; pension, wages, interest $28,990; benefits $5,980 -> $2,990 taxable | exact |
| `ss-p915-2026-example-2.json` | social security taxation | [Pub. 915 (2026)](https://www.irs.gov/publications/p915), Examples, Example 2 (Casey and Pat Hopkins) and Filled-in Worksheet 1 | MFJ with $1,000 IRA deduction -> none taxable | exact |
| `ss-p915-2026-example-3.json` | social security taxation | [Pub. 915 (2026)](https://www.irs.gov/publications/p915), Examples, Example 3 (Jamie and Jessie Johnson) and Filled-in Worksheet 1 | MFJ, railroad SSEB $10,000 -> $6,275 taxable | exact |
| `ss-p915-2026-example-4.json` | social security taxation | [Pub. 915 (2026)](https://www.irs.gov/publications/p915), Examples, Example 4 (Kris and Taylor Jones) and Filled-in Worksheet 1 | MFS, lived with spouse -> 85% ($3,400) taxable | exact |
| `ss-p915-2026-worksheet-a.json` | social security taxation | [Pub. 915 (2026)](https://www.irs.gov/publications/p915), Are Any of Your Benefits Taxable?, Example and Filled-in Worksheet A | Single, pension $17,000 + interest $700, benefits $1,500 -> none taxable | exact |
| `rmd-p590b-2025-justin-2025.json` | rmd | [Pub. 590-B (2025)](https://www.irs.gov/publications/p590b), Chapter 1, More than minimum received, Example (Justin), 2025 RMD | $38,400 / 26.5, published as $1,450 | $1.00 |
| `rmd-p590b-2025-justin-2026.json` | rmd | [Pub. 590-B (2025)](https://www.irs.gov/publications/p590b), Chapter 1, More than minimum received, Example (Justin), 2026 RMD | $34,800 / 26.5 = $1,313 | $1.00 |
| `rmd-p590b-2025-justin-start.json` | rmd | [Pub. 590-B (2025)](https://www.irs.gov/publications/p590b), Chapter 1, More than minimum received, Example (Justin); Your required beginning date (Age 73) | Born 12/15/1952: first RMD year 2025, RBD April 1, 2026 | exact |
| `rmd-p590b-2025-owner-75.json` | rmd | [Pub. 590-B (2025)](https://www.irs.gov/publications/p590b), Chapter 1, Figuring the Owner's Required Minimum Distribution, Example (Table III, owner turns 75 in 2026) | $100,000 / 24.6 = $4,065 | $1.00 |
| `irmaa-cms-2027-tier-table.json` | irmaa | [CMS 2027 fact sheet](https://www.cms.gov/newsroom/fact-sheets/2027-medicare-parts-b-premiums-deductibles), Part B income-related monthly adjustment amounts tables (individual, joint, married filing separately) | Every published Part B tier: add-on and total premium at the boundaries | exact |
| `irmaa-cms-2026-tier-table.json` | irmaa | [CMS 2026 Parts A & B premiums fact sheet](https://www.cms.gov/newsroom/fact-sheets/2026-medicare-parts-b-premiums-deductibles), Part B income-related monthly adjustment amount tables | every 2026 Part B tier at its boundaries; standard premium $202.90 | exact |
| `irmaa-poms-2027-lookback.json` | irmaa | [POMS HI 01101.010](https://secure.ssa.gov/poms.nsf/lnx/0601101010), Section A ("2027 premiums are generally based on 2025 tax return information") | 2027 premium uses the 2025 return | exact |

20 fixtures. The full 2025 Tax Table fixture alone checks 8,248 published amounts (2,062 rows x 4 filing statuses).

## Not covered yet

- RMDs with Table II (sole-beneficiary spouse more than 10 years younger) and inherited-IRA rules (Table I, 10-year rule). Pub. 590-B has worked examples; the engine does not model them yet.
- Pub. 915 lump-sum election (Worksheets 2-4) and repayments greater than benefits.
- Social Security benefit amounts (PIA, bend points, early/delayed claiming, spousal and survivor benefits, COLA projection). The engine does not compute benefits yet.
- Part D IRMAA. The 2027 Part D amounts were not retrieved, so they are not in the rules file.
- Federal tax above $100,000 via the Tax Computation Worksheet (covered only by the rate-schedule base amounts), preferential rates for qualified dividends and capital gains, NIIT, credits, and the 2025-2028 senior deduction.
- Wisconsin beyond the rate schedule and the school property tax credit tables: retirement income exclusions, the sliding-scale standard deduction, the itemized deduction credit, and any DOR worked return examples. Wisconsin 2027 schedules are not published yet.
- Medicare start dates: no official worked example was found, so this is covered by unit tests built from the Medicare.gov rule text and by the constructed household test.
- Practitioner cases (Kitces, Bogleheads) with full numbers: none added yet; each would need its inputs checked against an official source first.
