# Roadmap

What is left to do, as of 2026-12-26 (v0.32.0). Each "not modeled" item comes
from the doc named with it, which says more. Tick an item off here when its
change merges, and remove the matching line from that doc.

Done since 2026-12-16: every branch that was waiting on GitHub Actions
(charitable carryover in the editor, Wisconsin gifts and IRC 68, the estate
tax warning, federal AMT, planned brokerage sales), the Wisconsin homestead
and married couple credits, Form SSA-44 override years (which cover IRMAA
after a death), a guard against committing real plans, updates installed
from a root-owned copy of the package (v0.19.1), the desktop app's PDF
report (v0.20.0), `run_plan` split into named yearly steps (v0.20.1), and the
Social Security earnings test.

## Waiting on published sources

- [ ] Wisconsin 2027 figures (`rules/us-wi/2027.json` is pending; 2026's are
      used, flagged stale)
- [x] DOR's IRC 68 applicable amounts (2026 Schedule I instructions), in place
      of RetireTier's computed ones (`wi.itemized_limitation.applicable_amount.*`)
- [ ] The 2026 Form 6251: which lines take the IRC 68 adjustment and keep line
      12f (changes the CLI's labels, not the tax)
- [ ] The act and year that ended Wisconsin's minimum tax (s. 71.08), to record
      in the AMT design note

## Larger additions

- [ ] Other states (Wisconsin, Arizona, Florida, Tennessee and Texas are
      modeled)
- [x] Specific-lot sales and tax-loss harvesting in the brokerage account, with
      short-term gains and losses, and tax-gain harvesting in the 0% bracket
      (plan-format.md, "Lots, short-term gains and harvesting")
- [ ] Wash sales: a disallowed loss added to the replacement's basis
- [ ] The reference (`tests/golden/reference`) covering what it now refuses:
      Marketplace coverage, Social Security from a PIA, withdrawal limits,
      planned withdrawals, medical expenses and property tax, amounts grown by
      `growth`, gift carryovers at a death

## Engineering

- [x] Release notes from the changelog section
- [ ] A tag for every version the changelog lists as released

## Not modeled

Federal Schedule A (plan-format.md, Deductions):
- [ ] General sales taxes instead of income tax
- [ ] Personal property taxes
- [ ] The mortgage interest limits (the deductible amount is entered)
- [ ] Investment interest
- [ ] Gifts of property and their 30% and 50% limits
- [ ] Casualty losses and other itemized deductions

Wisconsin (plan-format.md, Wisconsin credits):
- [ ] Other credits (earned income credit and so on)
- [ ] Long-term care insurance subtraction
- [ ] Homestead credit cases: a disabled claimant under 62, dependents,
      married filing separately, a year of marriage, separation or death

AMT (plan-format.md, Alternative minimum tax), rarely relevant to retirees:
- [ ] Private activity bond interest
- [ ] Incentive stock options
- [ ] Depreciation and net operating losses
- [ ] The AMT foreign tax credit
- [ ] The minimum tax credit (needs deferral items, which a plan has none of)

A death (plan-format.md, A death):
- [ ] The deceased's planned withdrawals after death
- [x] With `social_security_annual`, the survivor benefit reduction for
      claiming before full retirement age, and `survivor_benefit_age`
- [x] With `social_security_annual`, the survivor benefit of a deceased who
      hadn't claimed, and the 82.5% limit for one who claimed early

Estate (plan-format.md, Federal estate tax):
- [x] The estate tax itself
- [x] Lifetime taxable gifts, which use up the exclusion
- [x] Deductions from the estate (debts, expenses, gifts to charity)
- [ ] Gift tax paid during life, and its gross-up within 3 years of death
      (IRC 2035(b))
- [ ] Gifts of future interests, gifts to a spouse who isn't a US citizen,
      and 529 five-year election
- [x] The IRC 691(c) deduction for heirs of estate tax on inherited
      traditional money (plan-format.md, "After-tax estate to heirs")
- [ ] Bequests to the spouse other than everything (a credit shelter trust)
- [ ] State estate and inheritance taxes outside the modeled states

Brokerage and Medicare (plan-format.md):
- [ ] IRMAA appeals
- [ ] The Part D plan's own premium (only its IRMAA add-on is counted)

Marketplace coverage (aca.md):
- [ ] Alaska and Hawaii poverty lines, and dependents
- [ ] Income under 100% of the poverty line (its exceptions, Medicaid)
- [ ] Repaying excess advance payments (no cap since 2026)
- [ ] Employer coverage offers and cost sharing reductions
- [ ] Medicare premiums in the ACA model (only IRMAA)

Social Security (social-security.md):
- [ ] In the earnings test: self-employment, a worker's excess earnings charged
      against a spouse's benefit on their record, and grace years after the first
- [ ] The family maximum, and benefits for children
- [ ] Divorced spouses and disability benefits
- [ ] Restricted applications (deemed filing is assumed)
- [ ] Withdrawing an application, or suspending benefits
- [x] Taking a survivor benefit first and switching later (or the reverse),
      with the earnings test on a survivor benefit
- [x] A survivor already widowed when the plan starts
- [ ] The PIA from an earnings record

Stress tests (stress-test.md):
- [x] Inflation that changes from year to year
- [x] Spending cuts in bad years (guardrails)
- [x] A separate asset mix for each account
- [x] Fees
- [ ] Returns outside the US
