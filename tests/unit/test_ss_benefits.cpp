#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>

#include "../test_support.hpp"
#include "retiretier/ss_benefits.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {
Rules rules() { return Rules::untraced(test::federal_2026()); }
Money usd(const char* s) { return Money::parse(s); }
YearMonth ym(int y, int m) { return YearMonth{y, m}; }
Date d(const char* s) { return Date::parse(s); }
}  // namespace

TEST_CASE("ss: ages and months", "[ss]") {
  CHECK(parse_age_ym("67") == AgeYM{67, 0});
  CHECK(parse_age_ym("66y6m") == AgeYM{66, 6});
  CHECK(parse_age_ym("62y11m").total_months() == 755);
  for (const char* bad : {"", "67y", "66y12m", "y6m", "66.5", "66y6", "-1"}) {
    INFO(bad);
    CHECK_THROWS_AS(parse_age_ym(bad), std::invalid_argument);
  }
  CHECK(AgeYM{66, 6}.to_string() == "66y6m");
  CHECK(add_months(ym(2026, 11), 3) == ym(2027, 2));
  CHECK(add_months(ym(2026, 1), -1) == ym(2025, 12));
  CHECK(months_between(ym(2026, 11), ym(2028, 2)) == 15);
  // An age is reached the day before the birthday (20 CFR 404.102).
  CHECK(month_reaching(d("1960-03-15"), {67, 0}) == ym(2027, 3));
  CHECK(month_reaching(d("1960-03-01"), {67, 0}) == ym(2027, 2));
  CHECK(month_reaching(d("1958-09-15"), {66, 8}) == ym(2025, 5));
}

TEST_CASE("ss: full retirement age by birth date (404.409)", "[ss]") {
  const auto fra = [](const char* b) { return full_retirement_age(rules(), d(b)); };
  CHECK(fra("1954-06-01") == AgeYM{66, 0});
  CHECK(fra("1955-01-01") == AgeYM{66, 0});  // reaches every age on Dec 31: counts as born in 1954
  CHECK(fra("1955-01-02") == AgeYM{66, 2});
  CHECK(fra("1958-09-15") == AgeYM{66, 8});
  CHECK(fra("1960-01-01") == AgeYM{66, 10});
  CHECK(fra("1960-01-02") == AgeYM{67, 0});
  const auto sfra = [](const char* b) { return survivor_full_retirement_age(rules(), d(b)); };
  CHECK(sfra("1956-12-31") == AgeYM{66, 0});
  CHECK(sfra("1959-07-04") == AgeYM{66, 6});
  CHECK(sfra("1962-01-02") == AgeYM{67, 0});
}

TEST_CASE("ss: when benefits start (404.311)", "[ss]") {
  const auto start = [](const char* b, AgeYM a) { return retirement_entitlement_month(rules(), d(b), a); };
  // Before full retirement age, 62 throughout the month.
  CHECK(start("1964-05-15", {62, 0}) == ym(2026, 6));
  CHECK(start("1964-05-02", {62, 0}) == ym(2026, 5));  // reaches 62 on May 1
  CHECK(start("1964-05-01", {62, 0}) == ym(2026, 5));  // reaches 62 on April 30
  CHECK(start("1964-05-15", {62, 3}) == ym(2026, 8));
  CHECK(start("1964-05-15", {67, 0}) == ym(2031, 5));
  CHECK(start("1964-05-15", {70, 0}) == ym(2034, 5));
  CHECK_THROWS_WITH(start("1964-05-15", {61, 11}), ContainsSubstring("62 to 70"));
  CHECK_THROWS_WITH(start("1964-05-15", {70, 1}), ContainsSubstring("62 to 70"));
}

TEST_CASE("ss: old-age reduction, 20 CFR 404.410(a) example", "[ss]") {
  // FRA 65y8m (born 1941), entitled at 62, 44 months early; PIA $980.50.
  // 36 x 5/9% + 8 x 5/12% of 980.50 = 228.78, rounded up to 228.80.
  const Date birth = d("1941-06-02");
  const YearMonth start = retirement_entitlement_month(rules(), birth, {62, 0});
  CHECK(start == ym(2003, 6));
  CHECK(months_between(start, month_reaching(birth, full_retirement_age(rules(), birth))) == 44);
  CHECK(retirement_benefit(rules(), birth, usd("980.50"), start, start) == usd("751.70"));
  CHECK(retirement_benefit(rules(), birth, usd("980.50"), start, start.previous()) == Money{});
  CHECK(round_down_to_dollar(usd("751.70")) == usd("751"));
}

TEST_CASE("ss: delayed retirement credits, 20 CFR 404.313 example", "[ss]") {
  // Born 1/15/1933 (FRA 65, credit 11/24% a month); 12 credits from January
  // 1998; PIA $782.60: 5.5% = 43.04, rounded down to 43.00.
  const Date birth = d("1933-01-15");
  CHECK(retirement_benefit(rules(), birth, usd("782.60"), ym(1999, 1), ym(1999, 1)) == usd("825.60"));
  // Born 1960: 2/3% a month. Claim at 70 in May 2030: all 36 credits at once.
  const Date b60 = d("1960-05-15");
  CHECK(retirement_benefit(rules(), b60, usd("2000"), ym(2030, 5), ym(2030, 5)) == usd("2480"));
  // Claim at 68y6m (November 2028): credits through December 2027 (8) now,
  // all 18 from January 2029 (404.313(c)(3)). 8 x 2/3% = 5.33%: 106.66 -> 106.60.
  CHECK(retirement_benefit(rules(), b60, usd("2000"), ym(2028, 11), ym(2028, 11)) == usd("2106.60"));
  CHECK(retirement_benefit(rules(), b60, usd("2000"), ym(2028, 11), ym(2029, 1)) == usd("2240"));
}

TEST_CASE("ss: spouse's benefits, 20 CFR 404.410(b) and 404.411(d)", "[ss]") {
  // 404.410(b) example: FRA 65y4m, starts at 63 (28 months early), unreduced
  // $412.40: 412.40 x 28 x 25/36% = 80.18, rounded up to 80.20.
  const Date birth = d("1939-05-15");  // FRA 65y4m
  const YearMonth at63 = month_reaching(birth, {63, 0});
  CHECK(spouse_benefit_excess(rules(), birth, Money{}, at63, usd("824.80"), ym(2000, 1), at63) == usd("332.20"));
  // Not before the other spouse has claimed.
  CHECK(spouse_benefit_excess(rules(), birth, Money{}, at63, usd("824.80"), add_months(at63, 1), at63) == Money{});

  // With an own benefit: only the excess over the own PIA is paid and reduced.
  const Date b = d("1962-03-15");  // FRA 67, March 2029
  const YearMonth at62 = retirement_entitlement_month(rules(), b, {62, 0});  // April 2024, 59 months early
  // Excess 1500 - 600 = 900; 36 x 25/36% + 23 x 5/12% = 34.5833...%: 311.25 -> 311.30.
  CHECK(spouse_benefit_excess(rules(), b, usd("600"), at62, usd("3000"), ym(2020, 1), at62) == usd("588.70"));
  // Own claimed at 62 but the other spouse claims after this one's FRA: the excess, unreduced.
  CHECK(spouse_benefit_excess(rules(), b, usd("600"), at62, usd("3000"), ym(2029, 6), ym(2029, 6)) == usd("900"));
  // Own claimed at FRA: half the other's PIA less the own benefit.
  CHECK(spouse_benefit_excess(rules(), b, usd("600"), ym(2029, 3), usd("3000"), ym(2020, 1), ym(2029, 3)) == usd("900"));
  // Own benefit above half the other's PIA: nothing.
  CHECK(spouse_benefit_excess(rules(), b, usd("1600"), ym(2029, 3), usd("3000"), ym(2020, 1), ym(2029, 3)) == Money{});
  // Half rounds down to the dime: 1000.30 / 2 = 500.15 -> 500.10.
  CHECK(spouse_benefit_excess(rules(), b, Money{}, ym(2029, 3), usd("1000.30"), ym(2020, 1), ym(2029, 3)) == usd("500.10"));
}

TEST_CASE("ss: survivor's benefits, 20 CFR 404.410(c) and 404.338", "[ss]") {
  // 404.410(c)(1) example: unreduced $785.70 from 64, survivor FRA 65y4m:
  // 16 months early of 64; 785.70 x 16 x .285 / 64 = 55.98 -> 56.00.
  const Date survivor = d("1941-05-15");
  const YearMonth at64 = month_reaching(survivor, {64, 0});
  const DeceasedRecord never_claimed{d("1945-03-15"), usd("785.70"), std::nullopt, ym(2004, 12)};
  CHECK(survivor_benefit(rules(), survivor, at64, never_claimed) == usd("729.70"));

  // RIB LIM (404.338(c), RS 00615.320): the deceased took benefits at 62,
  // so the survivor gets at most the larger of their benefit and 82.5% of
  // the PIA (82.5% of 374.90 = 309.29 -> 309.20).
  const Date sb = d("1958-06-15");
  const DeceasedRecord early{d("1960-02-15"), usd("374.90"), ym(2022, 3), ym(2027, 6)};
  const YearMonth late = month_reaching(sb, {70, 0});  // past survivor FRA: no reduction
  // 59 months early: 374.90 x 29.583% = 110.91 -> 111.00.
  CHECK(retirement_benefit(rules(), early.birth, early.pia, *early.entitlement, ym(2027, 5)) == usd("263.90"));
  CHECK(survivor_benefit(rules(), sb, late, early) == usd("309.20"));

  // The deceased waited to 70: the survivor gets the PIA with every credit.
  const DeceasedRecord at70{d("1955-04-15"), usd("2000"), ym(2025, 4), ym(2027, 1)};  // FRA 66y2m (June 2021)
  CHECK(survivor_benefit(rules(), sb, late, at70) == usd("2613.30"));  // 46 credits x 2/3% = 30.67% -> 613.30
  // Died at 68 without claiming: credits up to the month of death.
  const DeceasedRecord unclaimed{d("1955-04-15"), usd("2000"), std::nullopt, ym(2023, 6)};  // 24 credits
  CHECK(survivor_benefit(rules(), sb, late, unclaimed) == usd("2320"));
  // Survivor benefits start at 60, from the month of death.
  CHECK(earliest_survivor_month(rules(), d("1970-01-15"), ym(2027, 6)) == ym(2030, 1));
  CHECK_THROWS(survivor_benefit(rules(), d("1970-01-15"), ym(2029, 12), unclaimed));
}

TEST_CASE("ss: survivor's benefits from a benefit amount (no PIA)", "[ss]") {
  const Date older = d("1953-07-01");  // past survivor full retirement age: no reduction
  // Claimed at 62 (born on the 2nd: 62 throughout February 2012), 48 months
  // early: 25% off, so 750 implies a 1000 PIA; the survivor gets at most the
  // larger of 750 and 82.5% of it.
  auto s = survivor_benefit_from_benefit(rules(), older, ym(2026, 5), d("1950-02-02"), usd("750"), ym(2012, 2), true,
                                         ym(2026, 4));
  CHECK(s.pia == usd("1000"));
  CHECK(s.original == usd("1000"));
  CHECK(s.paid == usd("825"));
  CHECK(s.limited);
  // Claimed at full retirement age: what they were paid, reduced for a
  // survivor 78 months before 67 (28.5% x 78/84 = 264.64 -> 264.70).
  s = survivor_benefit_from_benefit(rules(), d("1966-07-15"), ym(2027, 1), d("1950-02-02"), usd("1000"), ym(2016, 2), true,
                                    ym(2026, 4));
  CHECK(s.original == usd("1000"));
  CHECK(s.paid == usd("735.30"));
  CHECK_FALSE(s.limited);
  // Hadn't claimed, planning to at 70 (36 credits, 24%): 1240 implies a 1000
  // PIA, and dying before full retirement age earned no credits.
  s = survivor_benefit_from_benefit(rules(), d("1960-01-10"), ym(2027, 1), d("1960-05-15"), usd("1240"), ym(2030, 5), false,
                                    ym(2026, 4));
  CHECK(s.pia == usd("1000"));
  CHECK(s.paid == usd("1000"));
  // Hadn't claimed, past full retirement age (66y8m, January 2025): 40
  // credits planned (1900 implies 1500), 15 earned to April 2026.
  s = survivor_benefit_from_benefit(rules(), older, ym(2026, 5), d("1958-05-15"), usd("1900"), ym(2028, 5), false,
                                    ym(2026, 4));
  CHECK(s.pia == usd("1500"));
  CHECK(s.paid == usd("1650"));
  // A claim before 62 is taken as at 62, after 70 as at 70.
  CHECK(survivor_benefit_from_benefit(rules(), older, ym(2026, 5), d("1950-02-02"), usd("750"), ym(2010, 1), true, ym(2026, 4))
            .pia == usd("1000"));
}
