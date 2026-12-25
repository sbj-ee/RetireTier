#!/usr/bin/env python3
"""Independent reference for the golden plan and stress cases.

Written from the documents (IRS forms, publications and the Code; the
Wisconsin forms, instructions and statutes; docs/plan-format.md for what a
plan models), not from the engine's code. It reads only rule *values* from
rules/; every method here is its own. Exact fractions throughout, rounded
half away from zero to the cent where a form rounds.

  python3 -I tests/golden/reference/reference.py CASE.json          # print expected
  python3 -I tests/golden/reference/reference.py --check CASE.json  # compare with the file
  python3 -I tests/golden/reference/reference.py --write CASE.json  # rewrite "expected"

--without-wi-insurance leaves out the Wisconsin medical care insurance
subtraction and the premiums counted as medical expenses, as the cases were
before those were modeled (to check the reference against older values).

Covers what the golden cases use: joint and single returns, taxable Social
Security, the senior deduction, Schedule A, the 0/15/20% rates, capital
losses and carryovers, the NIIT, QCDs, RMDs, IRMAA, Wisconsin's return
(Schedule WD, the 67+ subtraction against its credits, the medical care
insurance subtraction, cash gifts under its 50% limit with its own
carryovers, its own mortgage interest and its IRC 68 limitation, waived
with federal AMT owed), federal AMT (from IRC 55-56), federal
cash gifts with the 60% limit, the 0.5% floor and the carryovers (the
floor carried in a year over the limit), mortgage interest, gifts and the
gift carryovers from `deductions` (amounts by year),
spending funded from cash, a brokerage account and
traditional withdrawals, Roth conversions, a death, and per-year returns
for the stress case. Not covered (and refused): Marketplace coverage,
Social Security from a PIA, withdrawal limits, planned withdrawals, other
deductions (medical expenses, property tax), amounts grown by `growth`,
and gift carryovers at a death.
"""

import argparse
import datetime
import json
import os
import sys
from fractions import Fraction as F

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
RULES = os.path.join(ROOT, "rules")


# ---------------------------------------------------------------- money

def D(s):
    """A decimal string (or int) as an exact fraction."""
    return F(str(s))


def cents(x):
    """Round to the cent, half away from zero."""
    x = F(x) * 100
    n, d = x.numerator, x.denominator
    q, r = divmod(abs(n), d)
    if 2 * r >= d:
        q += 1
    return F(q if n >= 0 else -q, 100)


def whole(x):
    x = F(x)
    n, d = x.numerator, x.denominator
    q, r = divmod(abs(n), d)
    if 2 * r >= d:
        q += 1
    return F(q if n >= 0 else -q)


def fmt(x):
    x = cents(x)
    s = "-" if x < 0 else ""
    x = abs(x)
    return "%s%d.%02d" % (s, x.numerator * 100 // x.denominator // 100, (x * 100).numerator // (x * 100).denominator % 100)


def pos(x):
    return x if x > 0 else F(0)


# ---------------------------------------------------------------- rules

_files = {}


def _load(jur, year):
    key = (jur, year)
    if key not in _files:
        path = os.path.join(RULES, jur, "%d.json" % year)
        if not os.path.exists(path):
            _files[key] = None
        else:
            with open(path, encoding="utf-8") as f:
                doc = json.load(f)
            _files[key] = doc if doc.get("status") != "pending" else None
    return _files[key]


class Rules:
    """One year's rule values. A year with no published file uses the latest
    earlier one in constant dollars: unchanged, except growth the statute
    itself fixes ("fixed" indexing), and rules past their effective_through
    year are gone."""

    def __init__(self, jur, year):
        self.year = year
        base = year
        while _load(jur, base) is None:
            base -= 1
            if base < 2000:
                raise KeyError("no %s rules for %d" % (jur, year))
        doc = _load(jur, base)
        self.v = {}
        for r in doc["rules"]:
            if r.get("effective_through") is not None and r["effective_through"] < year:
                continue
            if r["indexing"] == "not_projected" and base != year:
                continue
            value = r["value"]
            specs = r["indexing"] if isinstance(r["indexing"], list) else [r["indexing"]]
            for spec in specs:
                if isinstance(spec, dict) and spec.get("index") == "fixed" and base != year:
                    amount = D(value)
                    for _ in range(year - base):
                        amount = cents(amount * (1 + D(spec["rate"])))
                    value = fmt(amount)
            self.v[r["rule_id"]] = value

    def d(self, rid):
        return D(self.v[rid])

    def has(self, rid):
        return rid in self.v

    def t(self, rid):
        return self.v[rid]


def fed_rules(year):
    return Rules("us-federal", year)


def wi_rules(year):
    return Rules("us-wi", year)


def schedule_tax(income, rows):
    """Tax on income by a rate schedule [{"over", "rate"}], exact."""
    tax = F(0)
    rows = [(D(r["over"]), D(r["rate"])) for r in rows]
    for i, (over, rate) in enumerate(rows):
        top = rows[i + 1][0] if i + 1 < len(rows) else None
        if income <= over:
            break
        part = (min(income, top) if top is not None else income) - over
        tax += part * rate
    return tax


def bracket_top(rows, rate):
    rows = [(D(r["over"]), D(r["rate"])) for r in rows]
    for i, (over, r) in enumerate(rows):
        if r == D(rate):
            return rows[i + 1][0]
    raise KeyError(rate)


# ---------------------------------------------------------------- dates

def date(s):
    y, m, d = (int(p) for p in s.split("-"))
    return datetime.date(y, m, d)


def age_at_end(birth, year):
    return year - birth.year


def is_65_by_end(birth, year):
    # IRS: 65 on the day before the 65th birthday.
    return datetime.date(birth.year + 65, birth.month, birth.day) - datetime.timedelta(days=1) <= datetime.date(year, 12, 31)


def half_birthday_reached(birth, year, age_tenths):
    """Reaches `age` (e.g. 70.5) by December 31 of year."""
    years = int(age_tenths)
    months = 6 if age_tenths != years else 0
    m = birth.month + months
    y = birth.year + years + (m - 1) // 12
    m = (m - 1) % 12 + 1
    day = min(birth.day, [31, 29 if y % 4 == 0 else 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31][m - 1])
    return datetime.date(y, m, day) <= datetime.date(year, 12, 31)


def medicare_months(birth, year, death=None):
    """Months on Medicare in year: from the month of the 65th birthday (the
    month before, for a birthday on the 1st), through the month of death."""
    start = datetime.date(birth.year + 65, birth.month, 1)
    if birth.day == 1:
        start = (start - datetime.timedelta(days=1)).replace(day=1)
    months = 0
    for m in range(1, 13):
        if datetime.date(year, m, 1) < start:
            continue
        if death and (year, m) > (death.year, death.month):
            continue
        months += 1
    return months


# ---------------------------------------------------------------- federal return

def taxable_social_security(r, benefits, other_income, tax_exempt, joint):
    """Pub. 915 Worksheet 1."""
    if benefits <= 0:
        return F(0)
    l2 = cents(benefits * D(r.t("ss.inclusion_rate.lower")))
    l5 = l2 + other_income + tax_exempt
    base = r.d("ss.base_amount.joint" if joint else "ss.base_amount.individual")
    adjusted = r.d("ss.adjusted_base_amount.joint" if joint else "ss.adjusted_base_amount.individual")
    l9 = l5 - base
    if l9 <= 0:
        return F(0)
    l10 = adjusted - base
    l11 = pos(l9 - l10)
    l12 = min(l9, l10)
    l13 = cents(l12 * D(r.t("ss.inclusion_rate.lower")))
    l14 = min(l2, l13)
    l15 = cents(l11 * D(r.t("ss.inclusion_rate.upper")))
    l16 = l14 + l15
    l17 = cents(benefits * D(r.t("ss.inclusion_rate.upper")))
    return min(l16, l17)


def federal_return(r, h, elect_itemized=False):
    """h: filing ('mfj' or 'single'), people [{birth}], income and expenses.
    elect_itemized: itemize whatever the amounts (IRC 63(e))."""
    joint = h["filing"] == "mfj"
    st = "mfj" if joint else "single"
    out = {}
    # Schedule D: this year's gains and losses with the carryovers in.
    net_st = h.get("st_gain", F(0)) - h.get("carry_st", F(0))
    net_lt = h.get("lt_gain", F(0)) - h.get("carry_lt", F(0))
    net = net_st + net_lt
    if net >= 0:
        cg = net
    else:
        cg = -min(-net, r.d("fed.capital_loss_limit.other"))
    out["capital_gain_or_loss"] = cg
    ira_taxable = h["ira"] - h["qcd"]
    other = h["interest"] + h["dividends"] + cg + h.get("pensions", F(0)) + ira_taxable + h["conversion"]
    tss = taxable_social_security(r, h["ss"], other, h["tax_exempt"], joint)
    agi = other + tss
    out["taxable_ss"] = tss
    out["agi"] = agi
    out["irmaa_magi"] = agi + h["tax_exempt"]
    # Senior deduction (IRC 151(d)(5)(C)): per person 65+, each reduced by
    # 6% of MAGI over the threshold.
    seniors = sum(1 for p in h["people"] if is_65_by_end(p["birth"], h["year"]))
    senior = F(0)
    if r.has("fed.senior_deduction.amount"):
        over = pos(agi - r.d("fed.senior_deduction.phaseout_threshold." + ("joint" if joint else "other")))
        each = pos(r.d("fed.senior_deduction.amount") - cents(over * r.d("fed.senior_deduction.phaseout_rate")))
        senior = each * seniors
    out["senior"] = senior
    # Standard deduction (IRC 63(c), (f)).
    standard = r.d("fed.standard_deduction." + st) + seniors * r.d(
        "fed.additional_standard_deduction." + ("married" if joint else "unmarried"))
    out["standard"] = standard
    # Schedule A (2026 form).
    medical = pos(h["medical"] - cents(pos(agi) * r.d("fed.medical.agi_floor")))
    taxes = h["state_tax"] + h.get("property_tax", F(0))
    if taxes > 0:
        if r.has("fed.salt.limit"):
            limit = max(r.d("fed.salt.limit") - cents(pos(agi - r.d("fed.salt.phasedown_threshold"))
                                                       * r.d("fed.salt.phasedown_rate")), r.d("fed.salt.minimum"))
        else:
            limit = r.d("fed.salt.minimum")
        taxes = min(taxes, limit)
    # Cash gifts (IRC 170(b)(1)(G), (d)(1)(A)): the year's within 60% of
    # AGI, then carryovers; less the 0.5% floor (170(b)(1)(I)). In a year
    # over the limit, what the floor disallows carries over with the excess
    # (170(d)(1)(C)): that year's carryovers are not used, so it is the
    # floor, up to what is allowed. Figured whether or not the return
    # itemizes (Reg. 1.170A-10(b)(2)).
    g = gift_limit(h.get("gifts", F(0)), h.get("fed_carry", []),
                   cents(pos(agi) * r.d("fed.charitable.cash_agi_limit")), h["year"],
                   int(r.d("fed.charitable.carryover_years")))
    g["floor"] = cents(pos(agi) * r.d("fed.charitable.agi_floor")) if g["allowed"] > 0 or g["over"] > 0 else F(0)
    g["floor_carried"] = F(0)
    if g["over"] > 0:
        g["floor_carried"] = min(g["floor"], g["allowed"])
        g["carry_next"] = [(y_, a_ + (g["floor_carried"] if y_ == h["year"] else 0)) for y_, a_ in g["carry_next"]]
    gifts = g["deducted"] = pos(g["allowed"] - g["floor"])
    out["gifts"] = g
    itemized = medical + taxes + h.get("interest_paid", F(0)) + gifts
    amt_itemized = medical + h.get("interest_paid", F(0)) + gifts  # IRC 56(b)(1)(A)(ii), (E)
    top = D(r.t("fed.brackets." + st)[-1]["over"])
    over_top = agi - senior - top
    if itemized > 0 and over_top > 0:
        itemized -= cents(min(itemized, over_top) * r.d("fed.itemized.overall_limit_rate"))
    nonitemizer = F(0)
    if h.get("gifts", F(0)) > 0 and r.has("fed.charitable.nonitemizer_limit.joint"):
        nonitemizer = min(min(h["gifts"], cents(pos(agi) * r.d("fed.charitable.cash_agi_limit"))),
                          r.d("fed.charitable.nonitemizer_limit." + ("joint" if joint else "other")))
    out["itemized"] = elect_itemized or standard + nonitemizer < itemized
    deduction = itemized if out["itemized"] else standard + nonitemizer
    before_floor = agi - deduction - senior
    taxable = pos(before_floor)
    out["taxable"] = taxable
    # Capital Loss Carryover Worksheet.
    out["carry_st_next"] = out["carry_lt_next"] = F(0)
    if net < 0:
        l2 = -cg
        l3 = pos(before_floor + l2)
        l4 = min(l2, l3)
        l5 = pos(-net_st)
        l6 = pos(net_lt)
        if l5 > 0:
            out["carry_st_next"] = pos(l5 - (l4 + l6))
        l9 = pos(-net_lt)
        if l9 > 0:
            l10 = pos(net_st)
            l11 = pos(l4 - l5)
            out["carry_lt_next"] = pos(l9 - (l10 + l11))
    # Tax: qualified dividends and net capital gain stacked above ordinary
    # income, through the 0/15/20% bands.
    ncg = pos(min(net_lt, net)) if net > 0 else F(0)
    pref = min(taxable, h["qualified_dividends"] + ncg)
    ordinary = taxable - pref
    out["ordinary_taxable"] = ordinary
    tax = schedule_tax(ordinary, r.t("fed.brackets." + st))
    zero_top = r.d("fed.capital_gains.zero_rate_max." + st)
    fifteen_top = r.d("fed.capital_gains.fifteen_rate_max." + st)
    at0 = pos(min(taxable, zero_top) - ordinary)
    at15 = pos(min(taxable, fifteen_top) - max(ordinary, zero_top)) if taxable > zero_top else F(0)
    at15 = min(at15, pref - at0)
    at20 = pref - at0 - at15
    # Each line of the Qualified Dividends and Capital Gain Tax Worksheet is
    # its own amount: the tax on ordinary income, and at 15% and 20%.
    tax = cents(tax) + cents(at15 * r.d("fed.capital_gains.rate_15")) + cents(at20 * r.d("fed.capital_gains.rate_20"))
    out["income_tax"] = tax
    # NIIT (IRC 1411); a net loss's deduction reduces net investment income.
    nii = pos(h["interest"] + h["dividends"] + cg)
    over = pos(out["irmaa_magi"] - h["tax_exempt"] - r.d("niit.threshold." + ("joint" if joint else "other")))
    out["niit"] = cents(min(nii, over) * r.d("niit.rate"))
    out["amti"], out["amt_exemption"], out["amt"] = alternative_minimum_tax(
        r, joint, st, agi, amt_itemized if out["itemized"] else nonitemizer, ordinary,
        h["qualified_dividends"] + ncg, tax)
    out["total"] = out["income_tax"] + out["amt"] + out["niit"]
    # With AMT owed, itemizing can leave less tax even below the standard
    # deduction, which AMT does not allow (Form 6251 instructions).
    if not out["itemized"] and out["amt"] > 0 and itemized > 0:
        elected = federal_return(r, h, elect_itemized=True)
        if elected["total"] < out["total"]:
            return elected
    return out


def amt_rates(r, amount):
    """IRC 55(b)(1)(A): 26%, and 28% over the breakpoint."""
    brk = r.d("fed.amt.rate_break")
    if amount <= brk:
        return cents(amount * r.d("fed.amt.rate_low"))
    return cents(brk * r.d("fed.amt.rate_low")) + cents((amount - brk) * r.d("fed.amt.rate_high"))


def alternative_minimum_tax(r, joint, st, agi, deductions, regular_ordinary, preferential, regular_tax):
    """IRC 55-56 for a joint or single return: AMT income is AGI less the
    deductions AMT allows (itemized: medical, interest and gifts, with no
    taxes, no standard deduction and no IRC 68 limitation; otherwise the
    non-itemizer gift deduction, which is not the 63(c) standard deduction;
    no senior deduction, a personal exemption). Less the exemption, phased
    out at 50% (55(d)); qualified dividends and net capital gain at the
    regular rates on top of the rest (55(b)(3)), the rest at 26/28%."""
    if not r.has("fed.amt.exemption.joint"):
        return F(0), F(0), F(0)
    amti = agi - deductions
    exemption = r.d("fed.amt.exemption.joint" if joint else "fed.amt.exemption.unmarried")
    threshold = r.d("fed.amt.phaseout_threshold." + ("joint" if joint else "other"))
    exemption = pos(exemption - cents(pos(amti - threshold) * r.d("fed.amt.phaseout_rate")))
    excess = pos(amti - exemption)
    if excess == 0:
        return amti, exemption, F(0)
    pref = min(excess, preferential)
    # 55(b)(3)(B)-(C): the regular brackets' room, measured from regular
    # ordinary taxable income.
    zero_top = r.d("fed.capital_gains.zero_rate_max." + st)
    fifteen_top = r.d("fed.capital_gains.fifteen_rate_max." + st)
    at0 = min(pref, pos(zero_top - regular_ordinary))
    at15 = min(pref - at0, pos(fifteen_top - max(regular_ordinary, zero_top)))
    at20 = pref - at0 - at15
    split = amt_rates(r, excess - pref) + cents(at15 * r.d("fed.capital_gains.rate_15")) + \
        cents(at20 * r.d("fed.capital_gains.rate_20"))
    tentative = min(split, amt_rates(r, excess))
    return amti, exemption, pos(tentative - regular_tax)


# ---------------------------------------------------------------- Wisconsin return

def wi_standard_deduction(w, st, income):
    rows = w.t("wi.standard_deduction." + st)
    row = rows[0]
    for candidate in rows:
        if income > D(candidate["over"]):
            row = candidate
    return pos(cents(D(row["base"]) - D(row["rate"]) * (income - D(row["minus_over"]))))


def gift_limit(gifts, carry, limit, year, years):
    """The year's cash gifts within limit; then the carryovers [(year,
    amount)], oldest first, within what the year's gifts leave of it
    (IRC 170(d)(1)(A)). A gift over the limit carries to the 5 years after
    it and then expires."""
    current = min(gifts, limit)
    room = limit - current
    used = expired = F(0)
    left = []
    for c_year, amount in sorted(carry):
        take = min(amount, room)
        room -= take
        used += take
        if amount - take > 0:
            if c_year + years <= year:
                expired += amount - take
            else:
                left.append((c_year, amount - take))
    if gifts > current:
        left.append((year, gifts - current))
    return {"allowed": current + used, "used": used, "expired": expired, "over": gifts - current,
            "carry_next": left}


def wisconsin_gifts(w, h, fed):
    """Cash gifts under IRC 170 as amended to December 31, 2022 (Wis. Stat.
    71.01(6)(n); Schedule I line 1c): 50% of federal AGI (170(b)(1)(A)), no
    0.5% floor, Wisconsin's own carryovers."""
    return gift_limit(h.get("gifts", F(0)), h.get("wi_carry", []),
                      cents(pos(fed["agi"]) * w.d("wi.charitable.cash_agi_limit")), h["year"],
                      int(w.d("wi.charitable.carryover_years")))


def wisconsin_return(w, h, fed, insurance, owes_federal_amt=False):
    """2026 Form 1 for a full-year resident. h as for federal_return. Owing
    federal AMT waives the IRC 68 limitation (2026 Schedule I instructions)."""
    st = "mfj" if h["filing"] == "mfj" else "single"
    g = wisconsin_gifts(w, h, fed)

    def figure(claim_subtraction):
        o = {}
        people = h["people"]
        age67 = int(w.d("wi.retirement_subtraction.age"))
        n67 = sum(1 for p in people if age_at_end(p["birth"], h["year"]) >= age67)
        limit = F(0)
        if n67 == 2 and st == "mfj":
            limit = w.d("wi.retirement_subtraction.joint_limit")
        elif n67 >= 1:
            limit = w.d("wi.retirement_subtraction.individual_limit")
        qualifying = h.get("pensions", F(0)) + h["ira"] - h["qcd"] + h["conversion"]
        o["subtraction_retirement"] = min(qualifying, limit) if claim_subtraction else F(0)
        barred = o["subtraction_retirement"] > 0
        muni = h["tax_exempt"] - h.get("tax_exempt_wi_exempt", F(0))

        def wd(mci):
            # Schedule WD with Wisconsin's own carryovers.
            n8 = h.get("st_gain", F(0)) - h.get("wi_carry_st", F(0))
            n17 = h.get("lt_gain", F(0)) - h.get("wi_carry_lt", F(0))
            n18 = n8 + n17
            ordinary = (fed["agi"] - fed["capital_gain_or_loss"] + muni - fed["taxable_ss"]
                        - o["subtraction_retirement"] - mci)
            excl = F(0)
            carry_st = carry_lt = F(0)
            if n18 >= 0:
                l19 = min(n17, n18) if n17 > 0 else F(0)
                excl = cents(l19 * w.d("wi.capital_gain_exclusion.rate")) if l19 > 0 else F(0)
                gl = n18 - excl
            else:
                l28 = min(min(-n18, w.d("wi.capital_loss_limit.other")), pos(ordinary))
                gl = -l28
                l30 = pos(-n8)
                l33 = F(0)
                if l30 > 0:
                    l32 = l30 - pos(n17)
                    l33 = min(l28, l32)
                    carry_st = pos(l32 - l33)
                l35 = pos(-n17)
                if l35 > 0:
                    carry_lt = pos(l35 - pos(n8) - (l28 - l33))
            return ordinary, gl, excl, carry_st, carry_lt

        ordinary, gl, excl, cst, clt = wd(F(0))
        mci = F(0)
        if insurance and h.get("medical_insurance", F(0)) > 0:
            mci = min(cents(h["medical_insurance"] * w.d("wi.medical_care_insurance_subtraction.rate")),
                      pos(ordinary + gl))
            if mci > 0:
                ordinary, gl, excl, cst, clt = wd(mci)
        o["subtraction_mci"] = mci
        o["capital_gain_or_loss"] = gl
        o["capital_gain_subtraction"] = excl
        o["carry_st_next"], o["carry_lt_next"] = cst, clt
        income = ordinary + gl
        o["income"] = income
        o["standard"] = wi_standard_deduction(w, st, pos(income))
        # Wisconsin attains an age on the birthday itself (not the day before).
        n65 = sum(1 for p in people if age_at_end(p["birth"], h["year"]) >= 65)
        exemptions = w.d("wi.exemption.personal") * len(people) + w.d("wi.exemption.age_65") * n65
        taxable = pos(income - o["standard"] - exemptions)
        before = cents(schedule_tax(taxable, w.t("wi.brackets." + st)))
        credits = F(0)
        if not barred:
            # Schedule 1, medical above 7.5% of federal AGI, less the
            # insurance subtracted on Schedule SB (Form 1 instructions,
            # line 13 worksheet).
            line4 = pos(h["medical"] - cents(fed["agi"] * w.d("wi.itemized_deduction_credit.medical_agi_floor")))
            medical = line4
            if mci > 0 and line4 > 0:
                places = int(w.d("wi.itemized_deduction_credit.insurance_ratio_places"))
                ratio = F(whole(h["medical_insurance"] / h["medical"] * 10 ** places), 10 ** places)
                l5 = cents(line4 * ratio)
                medical = (line4 - l5) + pos(l5 - mci)
            gifts = g["allowed"]
            # Mortgage interest under Wisconsin's limits when given.
            interest = h.get("wi_interest_paid", h.get("interest_paid", F(0)))
            # IRC 68 before P.L. 115-97 (Wisconsin Tax Bulletin 234): over
            # the applicable amount, interest and gifts keep the share of
            # the limited deductions (taxes, interest, gifts) left after
            # the lesser of 3% of AGI over it or 80% of them, to 4 places
            # (2026 Schedule I instructions' Worksheets B and C).
            threshold = w.d("wi.itemized_limitation.applicable_amount." + st)
            o["limitation"], o["share"] = F(0), None
            if fed["agi"] > threshold and not owes_federal_amt:
                limited = h.get("property_tax", F(0)) + before + interest + gifts
                if limited > 0:
                    cut = min(cents((fed["agi"] - threshold) * w.d("wi.itemized_limitation.rate")),
                              cents(limited * w.d("wi.itemized_limitation.max_share")))
                    places = int(w.d("wi.itemized_limitation.ratio_places"))
                    left = F(whole((limited - cut) / limited * 10 ** places), 10 ** places)
                    interest, gifts = cents(interest * left), cents(gifts * left)
                    o["limitation"], o["share"] = cut, left
            total = medical + interest + gifts
            credit = cents(pos(total - o["standard"]) * w.d("wi.itemized_deduction_credit.rate"))
            o["itemized_total"], o["itemized_credit"] = total, credit
            if h.get("property_tax", F(0)) > 0:
                raise NotImplementedError("school property tax credit")
            credits = min(credit, before)
        o["before"] = before
        o["tax"] = before - credits
        o["barred"] = barred
        o["gifts"] = g
        return o

    with_ = figure(True)
    has_inputs = h["medical"] > 0 or h.get("interest_paid", F(0)) > 0 or h.get("gifts", F(0)) > 0
    if not with_["barred"] or not has_inputs:
        return with_
    without = figure(False)
    return without if without["tax"] < with_["tax"] else with_


# ---------------------------------------------------------------- IRMAA

def irmaa_monthly(r, filing, magi, part):
    table = r.t("irmaa.%s.tiers.%s" % (part, "joint" if filing == "mfj" else "individual"))
    for row in table:
        mx = row.get("magi_max")
        if mx is None or (magi <= D(mx) if row.get("max_inclusive") else magi < D(mx)):
            return row["tier"], D(row["monthly_addon"])
    raise ValueError("no tier")


def tier_ceiling(r, filing, tier):
    table = r.t("irmaa.partb.tiers.%s" % ("joint" if filing == "mfj" else "individual"))
    for row in table:
        if row["tier"] == tier:
            mx = D(row["magi_max"])
            return mx if row.get("max_inclusive") else mx - F(1, 100)
    raise ValueError(tier)


# ---------------------------------------------------------------- plan

def rmd_age(r, birth):
    for row in r.t("rmd.applicable_age"):
        lo = row.get("born_on_or_after")
        hi = row.get("born_before")
        if (lo is None or birth >= date(lo)) and (hi is None or birth < date(hi)):
            return D(row["age"])
    raise ValueError(birth)


def run_plan(plan, insurance=True, rates_by_year=None):
    unsupported = {"withdrawal_limits", "rules_growth", "wisconsin_credits"}
    # Deductions: mortgage interest (Wisconsin's own too), cash gifts and
    # Wisconsin's gift carryover, as amounts by year (not grown; a year not
    # listed is 0).
    ded = plan.get("deductions", {})
    for k, v in ded.items():
        if k not in ("mortgage_interest", "wi_mortgage_interest", "charitable_gifts", "charitable_carryover",
                     "wi_charitable_carryover"):
            raise NotImplementedError("deductions." + k)
        if not k.endswith("charitable_carryover") and not isinstance(v, dict):
            raise NotImplementedError("deductions grown by growth")

    def by_year(k, year):
        v = ded.get(k)
        return D(v.get(str(year), "0")) if v is not None else None
    # Carryovers by contribution year; Wisconsin's is the federal one unless
    # given.
    fed_gift_carry = [(int(y), D(v)) for y, v in ded.get("charitable_carryover", {}).items() if D(v) > 0]
    wi_gift_carry = [(int(y), D(v)) for y, v in ded.get("wi_charitable_carryover",
                                                       ded.get("charitable_carryover", {})).items() if D(v) > 0]
    for k in unsupported:
        if k in plan:
            raise NotImplementedError(k)
    for p in plan["people"]:
        for k in ("social_security_pia", "marketplace_premium", "planned_withdrawals", "qcds"):
            if k in p:
                raise NotImplementedError(k)
    people = []
    for p in plan["people"]:
        people.append({
            "name": p["name"], "birth": date(p["birth_date"]),
            "trad": D(p.get("traditional_balance", "0")), "roth": D(p.get("roth_balance", "0")),
            "ss": D(p.get("social_security_annual", "0")), "ss_from": int(p.get("social_security_start_year", 0)),
            "qcd": D(p.get("qcd_annual", "0")), "death": date(p["death_date"]) if p.get("death_date") else None,
            "part_d": p.get("medicare_part_d", True)})
    rec = {k: D(v) for k, v in plan.get("recurring_income", {}).items()}
    conv = plan.get("conversions", {"strategy": "none"})
    magi_hist = {int(y): (D(v["magi"]), v["filing_status"]) for y, v in plan.get("magi_history", {}).items()}
    spending = D(plan["spending"]) if "spending" in plan else None
    cash = D(plan.get("cash_balance", "0"))
    brk = plan.get("brokerage")
    b_val = D(brk["balance"]) if brk else F(0)
    b_basis = D(brk["basis"]) if brk else F(0)
    order_brokerage_first = plan.get("withdrawal_order", "brokerage_first") == "brokerage_first"
    carry = {k: D(plan.get("capital_loss_carryover", {}).get(k, "0"))
             for k in ("short_term", "long_term", "wi_short_term", "wi_long_term")}
    years = []
    total = F(0)
    survivor_from = None
    start = int(plan["start_year"])
    for year in range(start, int(plan["end_year"]) + 1):
        r = fed_rules(year)
        w = wi_rules(year) if plan.get("state") == "us-wi" else None
        rates = rates_by_year[year] if rates_by_year else None
        ret = rates[0] if rates else D(plan["investment_return"])
        cash_ret = rates[1] if rates else D(plan.get("cash_return", "0"))
        price_ret = rates[2] if rates else (D(brk["price_return"]) if brk else F(0))
        dead = [p for p in people if p["death"] and p["death"].year < year]
        dying = [p for p in people if p["death"] and p["death"].year == year]
        if dead and survivor_from is None:
            # The survivor holds both accounts and the larger benefit.
            d = dead[0]
            s = [p for p in people if p is not d][0]
            s["trad"] += d["trad"]
            s["roth"] += d["roth"]
            s["ss"] = max(s["ss"], d["ss"])
            s["ss_from"] = min(s["ss_from"], d["ss_from"])
            d["trad"] = d["roth"] = F(0)
            d["ss"] = F(0)
            survivor_from = year
        alive = [p for p in people if not (p["death"] and p["death"].year < year)]
        filing = plan["filing_status"] if survivor_from is None else plan.get("survivor_filing_status", "single")
        if year > start:
            cola = D(r.t("ss.cola")) if r.has("ss.cola") else D(plan["ss_cola"])
            for p in people:
                p["ss"] = cents(p["ss"] * (1 + cola))
            if spending is not None:
                spending = cents(spending * (1 + D(plan.get("spending_growth", "0"))))
        y = {"year": year, "filing": filing, "spending": spending}
        ss = sum(p["ss"] for p in alive if year >= p["ss_from"])
        y["social_security"] = ss
        y["ss_by_person"] = {p["name"]: (p["ss"] if year >= p["ss_from"] else F(0)) for p in alive}
        # Dividends, RMDs, QCDs.
        dividends = cents(b_val * D(brk["dividend_yield"])) if brk else F(0)
        qualified = cents(dividends * D(brk.get("qualified_share", "1"))) if brk else F(0)
        y["dividends"], y["qualified_dividends"] = dividends, qualified
        rmds, qcds, withdrawals = {}, {}, {}
        for p in alive:
            age = age_at_end(p["birth"], year)
            first = rmd_age(r, p["birth"])
            rmd = F(0)
            if age >= first:
                div = D(r.t("rmd.uniform_lifetime")["divisors"][str(min(age, 120))])
                rmd = cents(p["trad"] / div)
            qcd = F(0)
            if p["qcd"] > 0 and half_birthday_reached(p["birth"], year, D(r.t("qcd.minimum_age"))):
                qcd = min(p["qcd"], r.d("qcd.annual_limit"), p["trad"])
            rmds[p["name"]], qcds[p["name"]] = rmd, qcd
            withdrawals[p["name"]] = min(max(rmd, qcd), p["trad"])
        y["rmd"], y["qcd"] = rmds, qcds
        cash_interest = cents(cash * cash_ret)
        y["cash_interest"] = cash_interest
        taxable_cash_interest = pos(cash_interest)
        # IRMAA for the year (MAGI two years back, the table of that return's
        # filing status) and Medicare premiums.
        irmaa = F(0)
        premiums = F(0)
        tier = None
        lookback = int(r.d("irmaa.lookback_years"))
        for p in alive:
            months = medicare_months(p["birth"], year, p["death"])
            if months == 0:
                continue
            magi, fs = magi_hist[year - lookback]
            tier, b = irmaa_monthly(r, fs, magi, "partb")
            _, dd = irmaa_monthly(r, fs, magi, "partd")
            irmaa += b * months + (dd * months if p["part_d"] else 0)
            premiums += r.d("medicare.partb.standard_premium") * months
        premiums += irmaa
        y["irmaa_tier"], y["irmaa"] = tier, irmaa
        room = sum(p["trad"] - withdrawals[p["name"]] for p in alive)
        base_ira = sum(withdrawals.values())
        qcd_total = sum(qcds.values())
        cash_in = ss + rec.get("taxable_interest", F(0)) + taxable_cash_interest + dividends + base_ira - qcd_total
        if cash_interest < 0:
            cash_in += cash_interest

        def household(extra, sale, conversion):
            gain = F(0)
            if sale > 0:
                gain = sale - cents(b_basis * sale / b_val)
            h = {"year": year, "filing": filing, "people": [{"birth": p["birth"]} for p in alive] if survivor_from
                 else [{"birth": p["birth"]} for p in people],
                 "ss": ss, "interest": rec.get("taxable_interest", F(0)) + taxable_cash_interest,
                 "tax_exempt": rec.get("tax_exempt_interest", F(0)), "dividends": dividends,
                 "qualified_dividends": qualified, "ira": base_ira + extra, "qcd": qcd_total,
                 "conversion": conversion, "lt_gain": gain, "carry_st": carry["short_term"],
                 "carry_lt": carry["long_term"], "wi_carry_st": carry["wi_short_term"],
                 "wi_carry_lt": carry["wi_long_term"],
                 "medical": premiums if insurance else F(0), "medical_insurance": premiums if insurance else F(0),
                 "state_tax": F(0), "wi_carry": wi_gift_carry, "fed_carry": fed_gift_carry}
            if ded:
                h["interest_paid"] = by_year("mortgage_interest", year) or F(0)
                h["gifts"] = by_year("charitable_gifts", year) or F(0)
                wi_interest = by_year("wi_mortgage_interest", year)
                if wi_interest is not None:
                    h["wi_interest_paid"] = wi_interest
            return h, gain

        def returns(h):
            f = f0 = federal_return(r, h)
            s = None
            if w is not None:
                s = wisconsin_return(w, dict(h, filing="mfj" if h["filing"] == "mfj" else "single"), f, insurance)
                if s["tax"] > 0:
                    f = federal_return(r, dict(h, state_tax=s["tax"]))
                # With federal AMT owed, Wisconsin without its limitation,
                # if AMT is still owed with that (lower) Wisconsin tax.
                if f["amt"] > 0 and s.get("limitation", 0) > 0:
                    s2 = wisconsin_return(w, dict(h, filing="mfj" if h["filing"] == "mfj" else "single"), f0,
                                          insurance, owes_federal_amt=True)
                    f2 = federal_return(r, dict(h, state_tax=s2["tax"])) if s2["tax"] > 0 else f0
                    if f2["amt"] > 0:
                        f, s = f2, s2
            return f, s

        def conversion_for(extra, sale):
            available = room - extra
            strategy = conv.get("strategy", "none")
            if strategy == "fixed":
                return min(D(conv.get("amounts", {}).get(str(year), "0")), available)
            if strategy != "fill_bracket":
                return F(0)
            top = bracket_top(r.t("fed.brackets." + ("mfj" if filing == "mfj" else "single")), conv["fill_rate"])
            cap = None
            if "max_irmaa_tier" in conv:
                cap = tier_ceiling(fed_rules(year + lookback), filing, conv["max_irmaa_tier"])

            def fits(c):
                h, _ = household(extra, sale, c)
                f, _ = returns(h)
                if f["ordinary_taxable"] > top:
                    return False
                if cap is not None and f["irmaa_magi"] > cap:
                    return False
                return True

            lo, hi = 0, int(available)
            if not fits(F(lo)):
                return F(0)
            while lo < hi:
                mid = (lo + hi + 1) // 2
                if fits(F(mid)):
                    lo = mid
                else:
                    hi = mid - 1
            return F(lo)

        def evaluate(extra, sale):
            c = conversion_for(extra, sale)
            h, gain = household(extra, sale, c)
            f, s = returns(h)
            tax = f["total"] + (s["tax"] if s else 0)
            return {"conversion": c, "h": h, "gain": gain, "fed": f, "wi": s, "tax": tax}

        def net(extra, sale, e):
            return cash_in + extra + sale - (spending or 0) - e["tax"] - irmaa

        def smallest(f_ok, upper):
            lo, hi = 1, int(upper)
            while lo < hi:
                mid = (lo + hi) // 2
                if f_ok(F(mid)):
                    hi = mid
                else:
                    lo = mid + 1
            return F(lo)

        # A planned sale (brokerage.planned_sales): sold whatever spending
        # needs, all of the account at most; spending can sell more.
        extra = F(0)
        sale = min(D(brk.get("planned_sales", {}).get(str(year), "0")), b_val) if brk else F(0)
        planned = sale
        if spending is not None:
            def funded(x, s_):
                return net(x, s_, evaluate(x, s_)) + cash >= 0
            if not funded(extra, sale):
                sources = ["brokerage", "traditional"] if order_brokerage_first else ["traditional", "brokerage"]
                for src in sources:
                    upper = b_val if src == "brokerage" else room
                    upper = F(int(upper)) if upper == int(upper) else upper
                    if upper <= (planned if src == "brokerage" else 0):
                        continue
                    if src == "brokerage":
                        if funded(extra, upper):
                            sale = planned + smallest(lambda a: funded(extra, planned + a), upper - planned)
                            break
                        sale = upper
                    else:
                        if funded(upper, sale):
                            extra = smallest(lambda a: funded(a, sale), upper)
                            break
                        extra = upper
                if not funded(extra, sale):
                    raise NotImplementedError("Roth or unfunded spending")
        e = evaluate(extra, sale)
        f, s = e["fed"], e["wi"]
        c = e["conversion"]
        y.update({"brokerage_sale": sale, "planned_sale": planned, "realized_gain": e["gain"],
                  "spending_withdrawal": extra,
                  "conversion": c, "fed": f, "wi": s, "tax": e["tax"]})
        total_tax = e["tax"] + irmaa
        y["total_tax"] = total_tax
        total += total_tax
        # Cash.
        if spending is not None:
            cash = cash + net(extra, sale, e)
        else:
            cash = cash + cash_interest if cash_interest < 0 else cash
        y["cash_end"] = cash
        if s is not None:
            if wi_gift_carry and dying:
                raise NotImplementedError("gift carryovers at a death")
            wi_gift_carry = s["gifts"]["carry_next"]
        if fed_gift_carry and dying:
            raise NotImplementedError("gift carryovers at a death")
        fed_gift_carry = f["gifts"]["carry_next"]
        # Carryovers.
        if brk or any(carry.values()):
            carry = {"short_term": f["carry_st_next"], "long_term": f["carry_lt_next"],
                     "wi_short_term": s["carry_st_next"] if s else F(0),
                     "wi_long_term": s["carry_lt_next"] if s else F(0)}
            if dying:
                raise NotImplementedError("carryovers at a death")
            y["carry"] = dict(carry)
        # Balances: flows at the start of the year, then growth.
        left_extra, left_conv = extra, c
        for p in alive:
            out = withdrawals[p["name"]]
            take = min(left_extra, p["trad"] - out)
            left_extra -= take
            cv = min(left_conv, p["trad"] - out - take)
            left_conv -= cv
            p["trad"] = cents((p["trad"] - out - take - cv) * (1 + ret))
            p["roth"] = cents((p["roth"] + cv) * (1 + ret))
            y.setdefault("conversion_from", {})[p["name"]] = cv
        y["traditional_end"] = {p["name"]: p["trad"] for p in alive}
        y["roth_end"] = {p["name"]: p["roth"] for p in alive}
        if brk:
            basis_sold = cents(b_basis * sale / b_val) if sale > 0 else F(0)
            b_basis -= basis_sold
            b_val = cents((b_val - sale) * (1 + price_ret))
            y["brokerage_end"], y["brokerage_basis_end"] = b_val, b_basis
        magi_hist[year] = (f["irmaa_magi"], filing)
        years.append(y)
    return {"years": years, "total_tax": total, "cash": cash, "brokerage": b_val, "basis": b_basis,
            "trad": sum(p["trad"] for p in people), "roth": sum(p["roth"] for p in people)}


# ---------------------------------------------------------------- golden cases

def m(x):
    return fmt(x)


def wisconsin_couple(case, insurance):
    res = run_plan(case["plan"], insurance)
    rows = []
    for y in res["years"]:
        f, s = y["fed"], y["wi"]
        rows.append({
            "year": y["year"], "ss": {k: m(v) for k, v in y["ss_by_person"].items()},
            "rmd": {k: m(v) for k, v in y["rmd"].items()},
            "conversion": m(y["conversion"]), "conversion_from": {k: m(v) for k, v in y["conversion_from"].items()},
            "taxable_ss": m(f["taxable_ss"]), "agi": m(f["agi"]), "federal_taxable_income": m(f["taxable"]),
            "federal_tax": m(f["income_tax"]), "irmaa_magi": m(f["irmaa_magi"]), "wi_income": m(s["income"]),
            "wi_standard_deduction": m(s["standard"]), "wi_tax": m(s["tax"]), "irmaa_tier": y["irmaa_tier"],
            "irmaa_surcharge": m(y["irmaa"]), "total_tax": m(y["total_tax"]),
            "traditional_end": {k: m(v) for k, v in y["traditional_end"].items()},
            "roth_end": {k: m(v) for k, v in y["roth_end"].items()}})
    return {"years": rows, "total_tax": m(res["total_tax"])}


def survivor(case, insurance):
    res = run_plan(case["plan"], insurance)
    rows = []
    for y in res["years"]:
        f, s = y["fed"], y["wi"]
        rows.append({
            "year": y["year"], "filing": y["filing"], "spending": m(y["spending"]),
            "social_security": m(y["social_security"]), "rmd": {k: m(v) for k, v in y["rmd"].items()},
            "qcd": {k: m(v) for k, v in y["qcd"].items()}, "spending_withdrawal": m(y["spending_withdrawal"]),
            "conversion": m(y["conversion"]), "cash_interest": m(y["cash_interest"]), "agi": m(f["agi"]),
            "taxable_ss": m(f["taxable_ss"]), "federal_taxable_income": m(f["taxable"]),
            "federal_tax": m(f["income_tax"]), "wi_income": m(s["income"]), "wi_tax": m(s["tax"]),
            "irmaa_surcharge": m(y["irmaa"]), "total_tax": m(y["total_tax"]), "cash_end": m(y["cash_end"]),
            "traditional_end": m(sum(y["traditional_end"].values())), "roth_end": m(sum(y["roth_end"].values()))})
    return {"years": rows, "total_tax": m(res["total_tax"])}


def brokerage(case, insurance):
    res = run_plan(case["plan"], insurance)
    rows = []
    for y in res["years"]:
        f, s = y["fed"], y["wi"]
        rows.append({
            "year": y["year"], "spending": m(y["spending"]), "social_security": m(y["social_security"]),
            "rmd": m(sum(y["rmd"].values())), "dividends": m(y["dividends"]),
            "qualified_dividends": m(y["qualified_dividends"]), "cash_interest": m(y["cash_interest"]),
            "brokerage_sale": m(y["brokerage_sale"]), "realized_gain": m(y["realized_gain"]),
            "spending_withdrawal": m(y["spending_withdrawal"]), "conversion": m(y["conversion"]),
            "agi": m(f["agi"]), "taxable_ss": m(f["taxable_ss"]), "federal_taxable_income": m(f["taxable"]),
            "ordinary_taxable_income": m(f["ordinary_taxable"]), "federal_income_tax": m(f["income_tax"]),
            "niit": m(f["niit"]), "wi_capital_gain_subtraction": m(s["capital_gain_subtraction"]),
            "wi_income": m(s["income"]), "wi_tax": m(s["tax"]), "irmaa_tier": y["irmaa_tier"],
            "irmaa_surcharge": m(y["irmaa"]), "total_tax": m(y["total_tax"]), "cash_end": m(y["cash_end"]),
            "brokerage_end": m(y["brokerage_end"]), "brokerage_basis_end": m(y["brokerage_basis_end"]),
            "traditional_end": m(sum(y["traditional_end"].values())), "roth_end": m(sum(y["roth_end"].values())),
            "capital_gain_or_loss": m(f["capital_gain_or_loss"]), "carryover_long_next": m(y["carry"]["long_term"]),
            "wi_capital_gain_or_loss": m(s["capital_gain_or_loss"]),
            "wi_carryover_long_next": m(y["carry"]["wi_long_term"])})
    return {"years": rows, "total_tax": m(res["total_tax"])}


def stress(case, insurance):
    with open(os.path.join(ROOT, case["plan_fixture"]), encoding="utf-8") as f:
        plan = json.load(f)["plan"]
    rate = D(case["ending_traditional_tax_rate"])
    infl = D(case["spec"]["inflation"])

    def one(run):
        rates = {int(y): [D(x) for x in v] for y, v in run["rates"].items()}
        res = run_plan(plan, insurance, rates)
        after = res["cash"] + res["roth"] + cents(res["trad"] * (1 - rate)) + res["brokerage"]
        real = after
        for _ in range(len(rates)):
            real = cents(real / (1 + infl))
        return dict(run, ending_after_tax=m(after), ending_after_tax_real=m(real), total_tax=m(res["total_tax"]))

    e = case["expected"]
    out = dict(e)
    out["historical"] = {k: one(v) for k, v in e["historical"].items()}
    out["bootstrap"] = dict(e["bootstrap"], runs=[one(rn) for rn in e["bootstrap"]["runs"]])
    return out


def share4(x):
    n = x * 10000
    assert n.denominator == 1
    return "%d.%04d" % divmod(int(n), 10000)


def wisconsin_gifts_case(case, insurance):
    res = run_plan(case["plan"], insurance)
    rows = []
    for y in res["years"]:
        f, s = y["fed"], y["wi"]
        g = s["gifts"]
        rows.append({
            "year": y["year"], "agi": m(f["agi"]), "federal_itemized": f["itemized"],
            "federal_taxable_income": m(f["taxable"]), "federal_tax": m(f["income_tax"]), "niit": m(f["niit"]),
            "wi_income": m(s["income"]), "wi_tax_before_credits": m(s["before"]),
            "wi_gifts_allowed": m(g["allowed"]), "wi_gifts_over_limit": m(g["over"]),
            "wi_gifts_carryover_used": m(g["used"]), "wi_gifts_carryover_expired": m(g["expired"]),
            "wi_gifts_carryover_next": {str(cy): m(a) for cy, a in g["carry_next"]},
            "wi_itemized_limitation": m(s["limitation"]),
            "wi_itemized_limitation_share": share4(s["share"]) if s["share"] is not None else None,
            "wi_itemized_total": m(s["itemized_total"]), "wi_itemized_deduction_credit": m(s["itemized_credit"]),
            "wi_tax": m(s["tax"]), "irmaa_surcharge": m(y["irmaa"]), "total_tax": m(y["total_tax"])})
    return {"years": rows, "total_tax": m(res["total_tax"])}


def federal_gifts_case(case, insurance):
    res = run_plan(case["plan"], insurance)
    rows = []
    for y in res["years"]:
        f, s = y["fed"], y["wi"]
        g, wg = f["gifts"], s["gifts"]
        rows.append({
            "year": y["year"], "agi": m(f["agi"]), "federal_itemized": f["itemized"],
            "gifts_over_limit": m(g["over"]), "gifts_carryover_used": m(g["used"]),
            "gifts_carryover_expired": m(g["expired"]), "gifts_floor": m(g["floor"]),
            "gifts_floor_carried": m(g["floor_carried"]), "gifts_deducted": m(g["deducted"]),
            "gifts_carryover_next": {str(cy): m(a) for cy, a in g["carry_next"]},
            "federal_taxable_income": m(f["taxable"]), "federal_tax": m(f["income_tax"]), "niit": m(f["niit"]),
            "wi_gifts_allowed": m(wg["allowed"]), "wi_gifts_carryover_used": m(wg["used"]),
            "wi_gifts_carryover_expired": m(wg["expired"]),
            "wi_gifts_carryover_next": {str(cy): m(a) for cy, a in wg["carry_next"]},
            "wi_itemized_deduction_credit": m(s["itemized_credit"]), "wi_tax": m(s["tax"]),
            "irmaa_surcharge": m(y["irmaa"]), "total_tax": m(y["total_tax"])})
    return {"years": rows, "total_tax": m(res["total_tax"])}


def amt_case(case, insurance):
    res = run_plan(case["plan"], insurance)
    rows = []
    for y in res["years"]:
        f, s = y["fed"], y["wi"]
        rows.append({
            "year": y["year"], "brokerage_sale": m(y["brokerage_sale"]), "realized_gain": m(y["realized_gain"]),
            "agi": m(f["agi"]), "federal_itemized": f["itemized"], "federal_taxable_income": m(f["taxable"]),
            "federal_income_tax": m(f["income_tax"]), "amt_income": m(f["amti"]),
            "amt_exemption": m(f["amt_exemption"]), "amt": m(f["amt"]), "niit": m(f["niit"]),
            "wi_itemized_limitation": m(s["limitation"]), "wi_itemized_total": m(s["itemized_total"]),
            "wi_itemized_deduction_credit": m(s["itemized_credit"]), "wi_tax": m(s["tax"]),
            "total_tax": m(y["total_tax"]), "cash_end": m(y["cash_end"]), "brokerage_end": m(y["brokerage_end"])})
    return {"years": rows, "total_tax": m(res["total_tax"])}


def merge_patch(target, patch):
    """RFC 7386, as plan variants use it."""
    if not isinstance(patch, dict):
        return patch
    out = dict(target) if isinstance(target, dict) else {}
    for k, v in patch.items():
        if v is None:
            out.pop(k, None)
        else:
            out[k] = merge_patch(out.get(k), v)
    return out


def planned_sales_case(case, insurance):
    def rows(plan):
        res = run_plan(plan, insurance)
        out = []
        for y in res["years"]:
            f, s = y["fed"], y["wi"]
            out.append({
                "year": y["year"], "planned_sale": m(y["planned_sale"]), "brokerage_sale": m(y["brokerage_sale"]),
                "realized_gain": m(y["realized_gain"]), "agi": m(f["agi"]),
                "federal_income_tax": m(f["income_tax"]), "amt": m(f["amt"]), "niit": m(f["niit"]),
                "wi_tax": m(s["tax"]), "total_tax": m(y["total_tax"]), "cash_end": m(y["cash_end"]),
                "brokerage_end": m(y["brokerage_end"]), "brokerage_basis_end": m(y["brokerage_basis_end"])})
        return {"years": out, "total_tax": m(res["total_tax"])}
    return {"one_year": rows(case["plan"]), "three_years": rows(merge_patch(case["plan"], case["three_years"]))}


CASES = {
    "planned-sales-2026-2028": planned_sales_case,
    "amt-2026-2028": amt_case,
    "federal-gifts-2026-2028": federal_gifts_case,
    "wisconsin-couple-2026-2028": wisconsin_couple,
    "wisconsin-gifts-2026-2028": wisconsin_gifts_case,
    "survivor-spending-2026-2028": survivor,
    "brokerage-2026-2028": brokerage,
    "brokerage-losses-2026-2028": brokerage,
    "stress-brokerage-2026-2028": stress,
}


def as_number(v):
    try:
        return D(v) if isinstance(v, str) else None
    except (ValueError, ZeroDivisionError):
        return None


def project(expected, computed):
    """computed limited to the keys (and nesting) the file has, each amount
    written as the file writes it (whole dollars with no decimals stay so)."""
    if isinstance(expected, dict):
        return {k: project(v, computed.get(k) if isinstance(computed, dict) else None) for k, v in expected.items()}
    if isinstance(expected, list) and isinstance(computed, list):
        return [project(a, b) for a, b in zip(expected, computed)]
    if computed is None:
        return expected
    if isinstance(expected, str) and "." not in expected and isinstance(computed, str):
        n = as_number(computed)
        if n is not None and n == int(n):
            return str(int(n))
    return computed


def diffs(expected, computed, path=""):
    if isinstance(expected, dict):
        for k, v in expected.items():
            yield from diffs(v, computed.get(k) if isinstance(computed, dict) else None, path + "/" + str(k))
    elif isinstance(expected, list):
        for i, v in enumerate(expected):
            yield from diffs(v, computed[i] if isinstance(computed, list) and i < len(computed) else None,
                             path + "/" + str(i))
    elif expected != computed:
        a, b = as_number(expected), as_number(computed)
        if a is None or b is None or a != b:
            yield path, expected, computed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cases", nargs="+")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--without-wi-insurance", action="store_true")
    a = ap.parse_args()
    bad = 0
    for path in a.cases:
        with open(path, encoding="utf-8") as f:
            text = f.read()
        case = json.loads(text)
        second = text.split("\n")[1] if "\n" in text else ""
        indent = len(second) - len(second.lstrip(" ")) or 2
        fn = CASES[case["case_id"]] if case["case_id"] in CASES else CASES[os.path.basename(path)[:-5]]
        got = fn(case, not a.without_wi_insurance)
        got = project(case["expected"], got)
        # Fields the reference does not figure keep the file's values.
        if a.check:
            ds = list(diffs(case["expected"], got))
            for d in ds:
                print("%s %s: file %s, reference %s" % (os.path.basename(path), *d))
            print("%s: %s" % (os.path.basename(path), "matches" if not ds else "%d differences" % len(ds)))
            bad += len(ds)
        elif a.write:
            case["expected"] = got
            with open(path, "w", encoding="utf-8") as f:
                f.write(json.dumps(case, indent=indent, ensure_ascii=False) + "\n")
        else:
            print(json.dumps(got, indent=2))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
