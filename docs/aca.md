# Marketplace coverage and the premium tax credit

Before Medicare, many retirees buy health insurance on the Marketplace
(healthcare.gov, or a state exchange). The premium tax credit pays part of
the premium, and how much depends on that year's income, so a Roth
conversion, a capital gain or a large IRA withdrawal can cost credit. Since
2026 the credit stops entirely above 400% of the poverty line: the larger
credits of 2021-2025 expired, and nothing replacing them has become law.
For a couple in 2026 the line is $84,600; a dollar more can cost the whole
credit, often more than $10,000.

A plan works out the credit each year as Form 8962 does, pays the premiums
less the credit from cash like spending, and can stop bracket-filling
conversions at a share of the poverty line.

```
retiretier-cli compare rules docs/example-aca.json
```

## In a plan

| Field | Meaning |
|---|---|
| `marketplace_benchmark_premium` (each person) | The monthly premium of the benchmark plan, the second-lowest-cost silver plan, for this person alone, in the plan's start year. healthcare.gov's plan browser shows it by age and county. |
| `marketplace_premium` (each person) | The monthly premium of the plan actually bought, on the same basis. Default: the benchmark. |
| `marketplace_from` (each person) | `"YYYY-MM"`: the first month of coverage, for someone covered at work until then. Default: January of the start year. |
| `health_premium_growth` | Annual growth of premiums apart from age, for example `"0.05"`. Required with Marketplace coverage. |
| `conversions.max_aca_income_percent` | With `fill_bracket`: in years with Marketplace coverage, also keep household income at or under this percentage of the poverty line. `400` keeps the credit; a lower figure keeps more of it. |

Coverage runs until the month before Medicare starts (the month someone
turns 65, or the month before for a birthday on the 1st), or through the
month of death. Each year premiums follow the federal default age curve: a
64-year-old pays 3 times a 21-year-old, and 2.714 times at 60. The age is the
age on January 1.

Each plan year reports each person's months and premiums, and the
household's credit with every Form 8962 figure (`premium_tax_credit`), and
`health_premiums`, the premiums less the credit. The notes give the year's
premiums, the credit and household income as a share of the poverty line.
`plan`, `compare` and `report` show the credit and the net premiums. Net
premiums are not counted as tax, but they reduce the after-tax ending value
because they are paid from the accounts.

## How the credit is worked out

References are to the draft 2026 Instructions for Form 8962 and 26 CFR
1.36B. Every figure is in the rules files (`aca.*` in rules/us-federal), with
its source.

- **Household income** (line 3): AGI, plus tax-exempt interest, plus the
  Social Security benefits not included in income (1.36B-1(e)(2)), rounded to
  whole dollars.
- **Poverty line** (line 4): the HHS guideline in effect when open enrollment
  for the year begins, which is the previous year's (1.36B-1(h)). For 2026:
  $15,650 for one person plus $5,500 for each other person. For 2027: $15,960
  plus $5,680. These are the 48-state figures; Alaska and Hawaii are higher
  and are not supported. The family is the people on the return: two on a
  joint return, including the year of a death, then one.
- **Percentage** (line 5): household income divided by the poverty line,
  fractions dropped; over 400% is entered as 401.
- **Eligibility** (line 6): 100% to 400% (1.36B-2(b)(1)).
- **Applicable figure** (line 7): from the table in Rev. Proc. 2025-25 (2026)
  or 2026-26 (2027), rising in a straight line within each band, rounded to
  four decimals (1.36B-3(g)(1)). For 2026 it runs from 2.10% under 133% to
  9.96% at 300-400%. It reproduces every row of Form 8962's Table 2.
- **Contribution** (lines 8a and 8b): household income times the figure, to
  the nearest dollar; a twelfth of that for a month, to the nearest dollar.
- **Credit**: with the same coverage and premiums all twelve months, line 11:
  the smaller of the year's premiums and the year's benchmark premiums less
  the contribution. Otherwise, lines 12-23 month by month: the smaller of the
  month's premiums and the month's benchmark less the monthly contribution
  (1.36B-3(d)).

A plan knows its own income, so the advance payments are taken to equal the
credit: there is nothing to repay or claim at filing.

Years after 2027 use the latest table and the poverty line grown by
`rules_growth.cpi_u` (to the nearest $10). The IRS re-sets the table every
year from premium and income growth, and RetireTier does not project that.

These rules were checked against Form 8962's Table 2. A golden test
(tests/golden/plan/aca-ptc-2026.json) checks seven households year by year
against an independent calculation. They cover a full year, Medicare
starting mid-year, a death, coverage from July, over 400%, under 100%, and
conversions stopped at 400%.

## Things to know

- **Withdrawals for spending.** Spending is paid from the cash account, then
  the brokerage account and traditional withdrawals, and Roth last. Once the
  cash runs out, traditional withdrawals for spending alone can push income
  over 400%, and the credit is lost. In docs/example-aca.json, capping only
  conversions loses it from 2028. `withdrawal_limits` with
  `max_aca_income_percent: 400` holds those withdrawals (and the gain on
  brokerage sales) under the line and pays the rest from Roth (see
  [plan-format.md](plan-format.md#withdrawal-limits)). In the example that
  keeps the credit through 2033 and ends $164,462 ahead after tax.
- **The funding search near the cliff.** A plan funds each year with the
  smallest withdrawal it finds, but around the 400% line more withdrawal can
  mean less cash, so the amount found may not be the smallest that works.
  It always funds the year.

## Not modeled

- Alaska and Hawaii poverty lines, and dependents (the family is the filers).
- Income under 100% of the poverty line: no credit is computed. The
  exceptions for estimated income and for lawfully present aliens are not
  modeled, and neither is Medicaid.
- Repaying excess advance payments when income turns out higher than
  estimated. Since 2026 there is no cap on the repayment.
- Employer coverage offers (an affordable offer bars the credit), and cost
  sharing reductions on silver plans.
- Medicare premiums themselves (only IRMAA is in the plan).
