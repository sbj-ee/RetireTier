#!/usr/bin/env python3
"""CLI output tests: MAGI/IRMAA block, --json, --csv and --real-base-year.

Usage: cli_output.py <retiretier-cli> <source-dir>
All plans are the repository's synthetic examples (Pat and Lee).
"""
import csv
import io
import json
import os
import subprocess
import sys
import tempfile
from decimal import Decimal

CLI, SRC = sys.argv[1], sys.argv[2]
RULES = os.path.join(SRC, "rules")
failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print("FAIL:", what)


def run(*args, expect=0):
    p = subprocess.run([CLI, *args], capture_output=True)
    p.stdout = p.stdout.decode()
    p.stderr = p.stderr.decode()
    if p.returncode != expect:
        failures.append(f"{args}: exit {p.returncode}, expected {expect}: {p.stderr}")
        print("FAIL:", failures[-1])
    return p


def doc(name):
    return os.path.join(SRC, "docs", name)


PLAN = doc("example-plan.json")

# 8.7: MAGI and IRMAA by year, and the peak tier.
out = run("plan", RULES, PLAN).stdout
check("  peak IRMAA tier: 1 (2027)" in out, "plan: peak IRMAA tier")
check("  MAGI and IRMAA by year:\n  year        MAGI  tier  lookback      IRMAA\n" in out, "plan: MAGI block header")
rows = {}
block = out.split("  MAGI and IRMAA by year:\n")[1].splitlines()[1:]
for line in block:
    parts = line.split()
    if len(parts) >= 5 and parts[0].isdigit():
        rows[int(parts[0])] = parts[1:]
check(rows.get(2026, [])[:4] == ["150299", "0", "2024", "0"], f"plan: 2026 MAGI row {rows.get(2026)}")
check(rows.get(2027, [])[:4] == ["154366", "1", "2025", "2378"], f"plan: 2027 MAGI row {rows.get(2027)}")
check(rows.get(2028, [])[:4] == ["154365", "0", "2026", "0"], f"plan: 2028 MAGI row {rows.get(2028)}")

cout = run("compare", RULES, doc("example-compare.json")).stdout
check("peak IRMAA tier: no conversions 0 (2026);" in cout and "fill 22% bracket 1 (2028)" in cout,
      "compare: peak IRMAA tier per plan")

# No MAGI on record: unknown, not zero.
with tempfile.TemporaryDirectory() as tmp:
    d = json.load(open(PLAN))
    d.pop("magi_history", None)
    d.pop("variants", None)
    bare = os.path.join(tmp, "bare.json")
    json.dump(d, open(bare, "w"))
    bout = run("plan", RULES, bare).stdout
    line = [l for l in bout.split("  MAGI and IRMAA by year:\n")[1].splitlines()[1:] if l.split()[0] == "2026"][0]
    check("unknown" in line, f"plan: unknown IRMAA shown as unknown: {line}")
    brows = list(csv.DictReader(io.StringIO(run("plan", RULES, bare, "--csv").stdout)))
    check(brows[0]["irmaa_tier"] == "" and brows[0]["irmaa_unknown"] == "true", "csv: unknown tier is empty")

    # 8.9: compare across different start years.
    c = json.load(open(doc("example-aca.json")))
    c["variants"] = [{"name": "starts 2028", "patch": {"start_year": 2028}}]
    diff = os.path.join(tmp, "diff.json")
    json.dump(c, open(diff, "w"))

    # 8.8: --json
    j = json.loads(run("plan", RULES, PLAN, "--json").stdout)
    check(j["command"] == "plan" and j["real"] is False and j["base_year"] is None, "json: nominal metadata")
    check(j["money_unit"] == "cents", "json: money unit")
    ys = j["plan"]["years"]
    check([y["year"] for y in ys] == [2026, 2027, 2028], "json: years")
    check(ys[1]["magi"] == 15436594 and ys[1]["irmaa_tier"] == 1 and ys[1]["irmaa"] == 237840, "json: MAGI/IRMAA")
    check(j["plan"]["peak_irmaa_tier"] == 1 and j["plan"]["peak_irmaa_tier_year"] == 2027, "json: peak tier")
    check("people" in ys[0] and "traditional_end" in ys[0]["people"][0], "json: per-person balances")

    jr = json.loads(run("plan", RULES, doc("example-aca.json"), "--real", "--json").stdout)
    check(jr["real"] is True and jr["base_year"] == 2026 and jr["inflation"] == "0.025", "json: --real metadata")
    jb = json.loads(run("plan", RULES, doc("example-aca.json"), "--real-base-year", "2024", "--json").stdout)
    check(jb["real"] is True and jb["base_year"] == 2024, "json: base year metadata")
    nom = json.loads(run("plan", RULES, doc("example-aca.json"), "--json").stdout)
    # 2024 dollars: the 2026 flow divided by 1.025^2.
    want = (Decimal(nom["plan"]["years"][0]["spending"]) / Decimal("1.025") ** 2).quantize(Decimal(1))
    check(abs(Decimal(jb["plan"]["years"][0]["spending"]) - want) <= 1, "json: 2024-dollar spending")

    # 8.8: --csv
    text = run("plan", RULES, PLAN, "--csv").stdout
    check(b"\r\n" in text.encode("latin-1"), "csv: CRLF line endings")
    rd = list(csv.DictReader(io.StringIO(text)))
    check(list(rd[0].keys())[:6] == ["year", "filing", "magi", "irmaa_tier", "irmaa_lookback_year", "irmaa"],
          "csv: header")
    check(len(rd) == 3, "csv: one row per year")
    check(rd[1]["magi"] == "154365.94" and rd[1]["irmaa_tier"] == "1" and rd[1]["irmaa"] == "2378.40",
          "csv: 2027 MAGI/IRMAA")
    check(Decimal(rd[2]["ending_wealth"]) == Decimal(rd[2]["traditional_end"]) + Decimal(rd[2]["roth_end"])
          + Decimal(rd[2]["brokerage_end"]) + Decimal(rd[2]["cash_end"]), "csv: ending wealth")
    pr = list(csv.DictReader(io.StringIO(run("plan", RULES, PLAN, "--csv", "--per-person").stdout)))
    check(len(pr) == 6 and [r["person"] for r in pr[:2]] == ["Pat", "Lee"], "csv: --per-person rows")
    check(Decimal(pr[0]["person_traditional_end"]) + Decimal(pr[1]["person_traditional_end"])
          == Decimal(pr[0]["traditional_end"]), "csv: per-person balances sum to the household")
    cr = list(csv.DictReader(io.StringIO(
        run("plan", RULES, doc("example-aca.json"), "--csv", "--real", "--real-base-year", "2024").stdout)))
    check(abs(Decimal(cr[0]["spending"]) * 100 - Decimal(jb["plan"]["years"][0]["spending"])) <= 1,
          "csv: --real-base-year matches JSON")

    for cmd, f in (("plan", PLAN), ("compare", doc("example-compare.json"))):
        p = run(cmd, RULES, f, "--json", "--csv", expect=1)
        check("--json and --csv cannot be used together" in p.stderr, f"{cmd}: mutual exclusion error")
        check(p.stdout == "", f"{cmd}: no output on error")

    # 8.9: base years on plan.
    check("(whole 2024 dollars at 2.50% inflation)" in
          run("plan", RULES, doc("example-aca.json"), "--real", "--real-base-year", "2024").stdout, "plan: 2024 label")
    check("(whole 2026 dollars at 2.50% inflation)" in
          run("plan", RULES, doc("example-aca.json"), "--real").stdout, "plan: default start-year label")
    for bad in ("20x6", "202", "20266", "1800", "-2026"):
        p = run("plan", RULES, PLAN, "--real", "--real-base-year", bad, expect=1)
        check("--real-base-year: a four-digit year" in p.stderr, f"plan: reject base year {bad}")
    p = run("plan", RULES, PLAN, "--real", "--real-base-year", expect=1)
    check("--real-base-year needs a year" in p.stderr, "plan: missing base year")

    # compare --real: one common base year, the earliest start year.
    t = run("compare", RULES, diff, "--real").stdout
    check(t.startswith("compare 2026-2040  (whole 2026 dollars at 2.50% inflation)"), "compare: common base label")
    base = [l for l in run("compare", RULES, doc("example-aca.json"), "--real").stdout.splitlines()
            if "fill 12%, no ACA cap" in l][0].split()[6:]
    got = [l for l in t.splitlines() if "fill 12%, no ACA cap" in l][0].split()[6:]
    check(base == got, "compare: base plan unchanged by a later-starting variant")
    t30 = run("compare", RULES, diff, "--real", "--real-base-year", "2030").stdout
    check("(whole 2030 dollars at 2.50% inflation)" in t30, "compare: explicit base year")
    cj = json.loads(run("compare", RULES, diff, "--real", "--json").stdout)
    check(cj["command"] == "compare" and cj["base_year"] == 2026 and len(cj["plans"]) == 2, "compare json")
    cc = list(csv.DictReader(io.StringIO(run("compare", RULES, diff, "--real", "--csv").stdout)))
    check([r["start_year"] for r in cc] == ["2026", "2028"], "compare csv start years")
    later = json.loads(run("plan", RULES, diff, "--real", "--json").stdout)
    # The variant alone in its own start-year dollars would differ; in the
    # comparison it is in 2026 dollars, the same as compare --json reports.

    # 8.15: compare text output includes payroll column when any plan has payroll tax,
    # and omits it when no plan has payroll tax.
    check("    payroll" not in cout, "compare: no payroll column when payroll is zero")
    payroll_plan = {
        "name": "work 2026",
        "start_year": 2026,
        "end_year": 2027,
        "filing_status": "single",
        "state": "us-wi",
        "people": [
            {"name": "Pat", "birth_date": "1968-05-01", "traditional_balance": "100000", "roth_balance": "0",
             "retirement_date": "2027-01-01", "wages": "120000", "traditional_contribution": "10000"}
        ],
        "spending": "60000",
        "cash_balance": "40000",
        "cash_return": "0.02",
        "investment_return": "0.05",
        "ss_cola": "0.02",
        "variants": [
            {"name": "retired 2026", "patch": {
                "people": [
                    {"name": "Pat", "birth_date": "1968-05-01", "traditional_balance": "100000", "roth_balance": "0",
                     "retirement_date": "2026-01-01", "wages": "120000", "traditional_contribution": "10000"}
                ]
            }}
        ]
    }
    pp_path = os.path.join(tmp, "payroll-compare.json")
    json.dump(payroll_plan, open(pp_path, "w"))
    pout = run("compare", RULES, pp_path).stdout
    plines = pout.splitlines()
    header = [l for l in plines if "federal" in l and "total tax" in l][0]
    check("IRMAA    payroll    penalty  total tax" in header, f"compare: payroll & penalty column headers present: {header}")
    row_work = [l for l in plines if l.strip().startswith("work 2026")][0]
    nums = row_work.split()[2:]  # federal, state, IRMAA, payroll, penalty, total_tax, ...
    fed, state, irmaa, payroll, penalty, total_tax = (int(nums[i]) for i in range(6))
    check(payroll > 0, f"compare: work 2026 payroll > 0 ({payroll})")
    check(abs((fed + state + irmaa + payroll + penalty) - total_tax) <= 2,
          f"compare: visible tax columns sum to total tax ({fed}+{state}+{irmaa}+{payroll}+{penalty} vs {total_tax})")
    row_ret = [l for l in plines if l.strip().startswith("retired 2026")][0]
    rnums = row_ret.split()[2:]
    check(int(rnums[4]) > 0, f"compare: retired 2026 under-59.5 penalty > 0 ({rnums[4]})")
    pcsv = list(csv.DictReader(io.StringIO(run("compare", RULES, pp_path, "--csv").stdout)))
    for row in pcsv:
        check(Decimal(row["federal_tax"]) + Decimal(row["state_tax"]) + Decimal(row["irmaa"])
              + Decimal(row["payroll_tax"]) + Decimal(row["early_withdrawal_penalty"]) == Decimal(row["total_tax"]),
              f"compare csv: tax columns sum exactly to total_tax ({row['plan']})")
    check(Decimal(pcsv[1]["early_withdrawal_penalty"]) > 0, "compare csv: retired 2026 has early_withdrawal_penalty > 0")

# 2.3: Stale-rule warnings on stderr without breaking --json or --csv stdout.
with tempfile.TemporaryDirectory() as tmp:
    future = json.load(open(PLAN))
    future["start_year"] = 2030
    future["end_year"] = 2032
    future.pop("variants", None)
    fpath = os.path.join(tmp, "future.json")
    json.dump(future, open(fpath, "w"))

    p_txt = run("plan", RULES, fpath)
    check("warning:" in p_txt.stderr and "2030" in p_txt.stderr, f"stale warning on stderr: {p_txt.stderr!r}")

    p_json = run("plan", RULES, fpath, "--json")
    check("warning:" in p_json.stderr, "stale warning on stderr with --json")
    fj = json.loads(p_json.stdout)
    check("rule_freshness" in fj and fj["rule_freshness"]["stale"] is True, "json: rule_freshness stale=true")
    check(len(fj["rule_freshness"]["warnings"]) >= 1, "json: rule_freshness warnings non-empty")

    p_csv = run("plan", RULES, fpath, "--csv")
    check("warning:" in p_csv.stderr, "stale warning on stderr with --csv")
    crows = list(csv.DictReader(io.StringIO(p_csv.stdout)))
    check(len(crows) == 3 and crows[0]["year"] == "2030", "csv: parses cleanly with stale warning on stderr")

    p_cmp = run("compare", RULES, fpath, "--json")
    check("warning:" in p_cmp.stderr, "compare: stale warning on stderr")
    cj = json.loads(p_cmp.stdout)
    check(cj["rule_freshness"]["stale"] is True, "compare json: rule_freshness stale=true")

# After-tax estate to heirs (SECURE 2.0), synthetic example plans.
cmp_doc = json.load(open(os.path.join(SRC, "docs/example-compare.json")))
with tempfile.TemporaryDirectory() as d:
    fpath = os.path.join(d, "heir.json")
    json.dump(cmp_doc, open(fpath, "w"))
    out = run("compare", RULES, fpath).stdout
    check("after-tax estate to heirs (SECURE 2.0 10-year rule)" in out, "compare: heir table")
    check("24%*" in out, "compare: default heir rate marked")
    cj = json.loads(run("compare", RULES, fpath, "--json").stdout)
    for pj in cj["plans"]:
        h = pj["heir_estate"]
        check(h["heir_marginal_rate"] == "0.24" and h["heir_rate_is_default"] is True, "compare json: default 24%")
        check(h["net_after_tax_estate"] == h["gross_ending"] - h["traditional_heir_tax"],
              "compare json: net = gross - heir tax")
    cj = json.loads(run("compare", RULES, fpath, "--json", "--heir-rate", "0.32").stdout)
    for pj in cj["plans"]:
        h = pj["heir_estate"]
        num = h["traditional"] * 32
        check(h["heir_marginal_rate"] == "0.32" and h["heir_rate_is_default"] is False, "--heir-rate json")
        check(abs(h["traditional_heir_tax"] * 100 - num) <= 50, "--heir-rate: tax = traditional x 0.32")
    out = run("compare", RULES, fpath, "--heir-rate", "0.32").stdout
    check("32%" in out and "24%*" not in out, "compare: --heir-rate shown")
    run("compare", RULES, fpath, "--heir-rate", "1.5", expect=1)
    run("compare", RULES, fpath, "--heir-rate", expect=1)

    plan_doc = json.load(open(os.path.join(SRC, "docs/example-plan.json")))
    plan_doc["heir_marginal_rate"] = "0.37"
    json.dump(plan_doc, open(fpath, "w"))
    out = run("plan", RULES, fpath).stdout
    check("after-tax estate to heirs:" in out and "at 37%)" in out, "plan: heir line with plan rate")
    pj = json.loads(run("plan", RULES, fpath, "--json").stdout)["plan"]
    check(pj["heir_estate"]["heir_marginal_rate"] == "0.37", "plan json: heir rate")
    pj = json.loads(run("plan", RULES, fpath, "--json", "--real").stdout)["plan"]
    h = pj["heir_estate"]
    check(h["net_after_tax_estate"] == h["gross_ending"] - h["traditional_heir_tax"], "plan json real: consistent")

if failures:
    print(f"{len(failures)} failure(s)")
    sys.exit(1)

# Parametric Monte Carlo CLI (--json, text, and self-contained HTML report --parametric).
with tempfile.TemporaryDirectory() as tmp:
    mc_plan = doc("example-stress.json")
    mc_json = json.loads(
        run("monte-carlo", RULES, mc_plan, "--trials", "40", "--seed", "42",
            "--mean", "0.07", "--stddev", "0.12", "--json").stdout
    )
    check(mc_json["method"] == "parametric", "monte-carlo json: method")
    check(mc_json["trials"] == 40 and mc_json["seed"] == 42, "monte-carlo json: trials/seed")
    check(len(mc_json["plans"]) >= 1, "monte-carlo json: plans non-empty")
    p0 = mc_json["plans"][0]
    check(0.0 <= p0["funding_success_rate"] <= 1.0, "monte-carlo json: funding_success_rate in [0,1]")
    check(len(p0["bands"]) == mc_json["end_year"] - mc_json["start_year"] + 1, "monte-carlo json: band count")
    for b in p0["bands"]:
        check(b["p10"] <= b["p25"] <= b["p50"] <= b["p75"] <= b["p90"], "monte-carlo json: monotonic bands")
        check(b["p10_real"] <= b["p25_real"] <= b["p50_real"] <= b["p75_real"] <= b["p90_real"],
              "monte-carlo json: monotonic real bands")

    mc_txt = run("monte-carlo", RULES, mc_plan, "--trials", "25", "--seed", "7").stdout
    check("parametric trials" in mc_txt and "funded" in mc_txt, "monte-carlo text output")

    rep_path = os.path.join(tmp, "mc-report.html")
    run("report", RULES, mc_plan, "-o", rep_path, "--parametric", "25", "--seed", "7",
        "--mean", "0.07", "--stddev", "0.12")
    html_text = open(rep_path, encoding="utf-8").read()
    check("default-src 'none'" in html_text, "mc report: CSP default-src none")
    check("function fanChart(" in html_text, "mc report: fanChart present")
    check('"method":"parametric"' in html_text, "mc report: parametric data embedded")

print("cli output tests passed")
