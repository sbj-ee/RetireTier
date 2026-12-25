#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/aca.hpp"
#include "retiretier/date.hpp"
#include "retiretier/decimal.hpp"
#include "retiretier/early_withdrawal.hpp"
#include "retiretier/federal_tax.hpp"
#include "retiretier/filing.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/irmaa.hpp"
#include "retiretier/money.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/rmd.hpp"
#include "retiretier/rules.hpp"
#include "retiretier/ss_benefits.hpp"
#include "retiretier/wisconsin_tax.hpp"

namespace retiretier {

// An amount for each plan year: the start-year amount (constant, or grown
// each later year by a rate where the owning section has growth); or amounts
// by year (no growth; a year not listed is 0).
struct YearlyAmount {
  Money start;
  std::optional<std::map<int, Money>> by_year;

  Money for_year(int year) const {
    if (!by_year) return start;
    const auto it = by_year->find(year);
    return it == by_year->end() ? Money{} : it->second;
  }
};

// One person in the plan.
struct PlanPerson {
  std::string name;
  Date birth;
  bool blind = false;
  Money traditional_balance;  // traditional IRA / 401(k), December 31 before start_year
  Money roth_balance;         // Roth IRA, same date
  // Social Security: annual net benefit in start_year dollars, received
  // from social_security_start_year on (whole years). Grows each later year
  // by the COLA: the published ss.cola rule when that year has one,
  // otherwise Plan::ss_cola.
  Money social_security_annual;
  std::optional<int> social_security_start_year;
  // Or, instead: the monthly primary insurance amount (the benefit at full
  // retirement age, from the SSA statement) in start_year dollars, and the
  // age benefits start (62 to 70; an age before start_year means already
  // claimed). The plan then works out the benefit for the claiming age,
  // spouse's benefits and survivor benefits month by month (see
  // ss_benefits.hpp). In a joint plan both people use this or neither does.
  std::optional<Money> social_security_pia;
  std::optional<AgeYM> social_security_claim_age;
  // With a PIA, in a joint plan or with late_spouse: the age the survivor starts survivor
  // benefits after the other's death (at least 60). Default: the month of
  // death, or 60 if later. Starting before the survivor's full retirement
  // age reduces them.
  std::optional<AgeYM> survivor_benefit_age;
  // A one-person plan, with a PIA: the spouse who died before start_year,
  // whose record pays this person a survivor benefit. The PIA is in
  // start_year dollars (with the COLAs since the death). No claiming age:
  // they hadn't claimed.
  struct LateSpouse {
    Date birth;
    Date death;
    Money pia;
    std::optional<AgeYM> claim_age;
  };
  std::optional<LateSpouse> late_spouse;
  // Gross withdrawals wanted from the traditional account, by year. The RMD
  // is taken in any case; a planned withdrawal above it adds the difference.
  std::map<int, Money> planned_withdrawals;
  // Required when the rules leave the applicable age unresolved (born 1959).
  std::optional<ApplicableAge> rmd_applicable_age;
  // Qualified charitable distributions from the traditional account, paid
  // straight to charity: the same nominal amount every year, or by year
  // (a by-year entry wins). Only from the year the person reaches 70 1/2
  // (qcd.minimum_age) by December 31, and at most qcd.annual_limit. They
  // count toward the RMD and are not taxable.
  Money qcd_annual;
  std::map<int, Money> qcds;
  // Joint plans only, at most one person: the spouse who dies. The joint
  // return is still filed for the year of death; from the next year the
  // survivor files as Plan::survivor_filing_status, inherits both accounts
  // (spousal rollover, so RMDs use the survivor's age), and keeps the larger
  // of the two Social Security benefits.
  std::optional<Date> death_date;
  // Marketplace (ACA) health insurance before Medicare, with the premium
  // tax credit (aca.hpp). The monthly premium of the benchmark plan (the
  // second-lowest-cost silver plan, from healthcare.gov) for this person
  // alone, in start_year at their age on January 1 of start_year. Each
  // later year it follows the federal default age curve and grows by
  // Plan::health_premium_growth. Coverage runs from marketplace_from
  // (default January of start_year) to the month before Medicare starts,
  // or through the month of death.
  std::optional<Money> marketplace_benchmark_premium;
  // The premium of the plan actually bought, on the same basis. Default:
  // the benchmark premium.
  std::optional<Money> marketplace_premium;
  std::optional<YearMonth> marketplace_from;
  // Enrolled in Part D (a drug plan or Medicare Advantage with drug
  // coverage) while on Medicare: the Part D IRMAA add-on applies. Most
  // people are, since enrolling late carries a lasting penalty.
  bool medicare_part_d = true;
  // Working -> retired transition. When set, scalar wages and pre-retirement
  // workplace contributions are prorated by working months in the retirement
  // year (retiring on the 1st of a month means retired before that month
  // starts, so month - 1 working months; any later day works through that
  // month) and drop to 0 in later years. Explicit by-year amounts are used
  // as given in any year with at least one working month, and 0 once fully
  // retired or after death.
  std::optional<Date> retirement_date;
  // Medicare deferral past 65, for someone who keeps creditable coverage
  // from a current employer (their own or a spouse's) past 65. Without
  // either field, Medicare starts at the usual month (medicare.hpp).
  // medicare_start_year with medicare_start_month (1-12; default 1): the
  // first month on Medicare. Or defer_medicare_until_retirement: Medicare
  // starts the first month retired, by the retirement_date convention above
  // (the retirement month when retiring on the 1st, otherwise the month
  // after). Either way Medicare never starts before the usual month, and
  // before it starts there is no Part B premium and no Part B or Part D
  // IRMAA. Marketplace coverage still ends the month before the usual month.
  std::optional<int> medicare_start_year;
  std::optional<int> medicare_start_month;
  bool defer_medicare_until_retirement = false;
  YearlyAmount wages;                     // gross annual wages (before pre-tax deferral)
  YearlyAmount traditional_contribution;  // employee pre-tax 401(k) / traditional deferral
  YearlyAmount roth_contribution;         // employee Roth 401(k) / Roth contribution
  YearlyAmount employer_match;            // employer traditional 401(k) match / contribution
  // Optional tax-free direct rollover of a lump-sum pension into this
  // person's traditional IRA in the given year: adds amount to traditional
  // balance with zero ordinary income, AGI, MAGI, IRMAA, or NIIT impact;
  // increases subsequent RMDs.
  struct PensionLumpSum {
    int year = 0;
    Money amount;
    // Optional annual pre-rollover crediting rate (default 0: fixed amount)
    // and valuation year (default Plan::start_year). When crediting_rate > 0,
    // amount compounds annually for (year - as_of_year) years before rolling
    // over into this person's traditional IRA in `year`.
    Decimal crediting_rate;
    std::optional<int> as_of_year;
  };
  std::optional<PensionLumpSum> pension_lump_sum;
  // Optional per-account annual expected return overrides; when unset,
  // falls back to Plan::investment_return.
  std::optional<Decimal> traditional_return;
  std::optional<Decimal> roth_return;
  // Stress test only (stress.hpp): the share of each account in stocks, the
  // rest in 10-year Treasuries; unset: StressSpec::stock_share. After a
  // death the survivor's accounts, with what they inherit, keep their own.
  std::optional<Decimal> traditional_stock_share;
  std::optional<Decimal> roth_stock_share;
  // Pre-59 1/2 withdrawal rules (IRC 72(t), Notice 2022-6, IRC 408A(d)(4)):
  // Rule of 55: portion of traditional_balance in the separating employer's
  // qualified plan (401(k)/403(b), not IRAs), exempt from the 10% penalty when
  // separating from service in or after the calendar year turning 55.
  Money rule_of_55_balance;
  // Year of separation from the Rule-of-55 employer (defaults to
  // retirement_date->year when retirement_date is set).
  std::optional<int> separation_year;
  // Direct Roth contribution basis as of December 31 before start_year
  // (tax-free and penalty-free at any age under IRC 408A(d)(4); ongoing
  // working-year roth_contribution adds to this basis). Unset = $0.
  std::optional<Money> roth_contribution_basis;
  // IRC 72(t)(2)(A)(iv) Substantially Equal Periodic Payments (SEPP).
  struct SeppPlan {
    int start_year = 0;
    SeppMethod method = SeppMethod::Fixed;
    Money annual_amount;                     // used when method == Fixed
    std::optional<Money> initial_balance;    // designated balance for Rmd / FixedAmortization (default: traditional_balance)
    std::optional<Decimal> interest_rate;    // for FixedAmortization (default: 0.05 per IRS Notice 2022-6)
  };
  std::optional<SeppPlan> sepp;
};

struct ConversionStrategy {
  enum class Kind {
    None,
    Fixed,     // fixed_by_year amounts
    FillBracket,  // convert up to the top of the federal bracket at fill_rate
  };
  Kind kind = Kind::None;
  std::map<int, Money> fixed_by_year;
  Decimal fill_rate;
  // FillBracket only: also keep IRMAA MAGI at or under the top of this
  // IRMAA tier for the premium year the conversion year sets (two years
  // on, using that year's rules, usually projected). 0 = stay out of IRMAA.
  std::optional<int> max_irmaa_tier;
  // FillBracket only: in years with Marketplace coverage, also keep
  // household income for the premium tax credit at or under this
  // percentage of the poverty line (400 keeps the credit).
  std::optional<int> max_aca_income_percent;
  // Years conversions may happen (inclusive); unset = every plan year.
  std::optional<int> first_year;
  std::optional<int> last_year;
  // Whose traditional account a conversion comes from (conversions.source).
  // Unset: the original behavior, the primary's (or the survivor's) account
  // first, then the spouse's. Each person's converted amount goes into that
  // same person's Roth account.
  std::optional<std::string> source;
};
// Which lots a brokerage sale takes. Average: one pool at average cost,
// every gain long-term (as a mutual fund's average basis method is often
// used). Fifo: the oldest lots first. Hifo: the lots with the highest
// cost for their value first (specific identification, IRS Pub. 550,
// "Identifying Stock or Bonds Sold").
enum class LotMethod { Average, Fifo, Hifo };

std::string lot_method_key(LotMethod m);
LotMethod parse_lot_method(const std::string& s);

// A tax lot held before start_year: bought in `acquired` (taken as the
// start of that year), worth `balance` with cost basis `basis` on December
// 31 before start_year.
struct BrokerageLot {
  int acquired = 0;
  Money balance;
  Money basis;
};

// Year-end harvesting in a taxable equity account. Losses: a lot whose
// loss is at least loss_threshold of its basis (0: any loss) is sold and
// the money put into a similar fund that is not substantially identical,
// so the wash sale rule (IRC 1091) doesn't disallow the loss; the new lot
// starts a new holding period. Gains: long-term gains are realized, and
// the money bought back at once (no wash sale rule for gains, which
// raises the basis), as far as the household's taxable income stays
// within the 0% long-term capital gain bracket (IRC 1(h)(1)(B)) and any
// conversion IRMAA or ACA caps. Not in the year of a death.
struct Harvesting {
  std::optional<Decimal> loss_threshold;  // unset: no loss harvesting
  bool gains = false;
  bool any() const { return loss_threshold.has_value() || gains; }
};


// A taxable brokerage account, held jointly in a joint plan. Each year:
// dividends = start-of-year value x dividend_yield, paid out in cash (not
// reinvested); a sale for spending realizes gain in proportion to the
// account's average basis (sale x (1 - basis / value)), all long-term;
// what is left grows by price_return. A sale below basis realizes a
// long-term loss: it offsets gains, up to $3,000 a year offsets other
// income, and the rest carries over (federal and Wisconsin, see
// household_tax.hpp and wisconsin_tax.hpp).
struct Brokerage {
  Money balance;  // market value, December 31 before start_year
  Money basis;    // total cost basis, same date
  Decimal dividend_yield;
  Decimal qualified_share = Decimal::parse("1");  // of dividends
  Decimal price_return;  // annual growth of the holdings, dividends aside
  std::optional<Decimal> stock_share;  // stress test only, as PlanPerson::traditional_stock_share
  // Joint plans with a death_date: the basis after the death, at the end
  // of the year of death. "half": the decedent's half steps up to market
  // value (IRC 1014, 2040(b): joint tenancy in a common-law state). "full":
  // the whole account steps up (IRC 1014(b)(6): community property, which
  // includes Wisconsin marital property). "none": no step-up. Required
  // when the plan has both a brokerage account and a death.
  enum class StepUp { Half, Full, None };
  std::optional<StepUp> step_up_at_death;
  // Sales wanted by year, such as a concentrated position sold at once or
  // spread over years: at least this much is sold that year (all of the
  // account if it holds less), at the start of the year. Spending can
  // sell more; what spending does not need goes to the cash account.
  // withdrawal_limits do not hold a planned sale back.
  std::map<int, Money> planned_sales;
  LotMethod lot_method = LotMethod::Average;
  std::vector<BrokerageLot> lots;  // optional: balance and basis are their sums
  Harvesting harvest;
};

// Tax treatment of a cash or brokerage bucket's annual income (interest or
// dividends) and sales.
enum class BucketTaxTreatment {
  Ordinary,       // ordinary taxable interest (federal + state)
  Treasury,       // U.S. Treasury interest: federal ordinary taxable (incl. NIIT/MAGI/SS), state tax-exempt
  Municipal,      // municipal bond interest: federal tax-exempt (excl. from fed tax & NIIT; included in SS provisional income & IRMAA MAGI); state tax-exempt iff state_tax_exempt
  IBond,          // Series I savings bonds (cash_buckets only): state tax-exempt, federal ordinary interest deferred until redemption
  TaxableEquity,  // taxable equities: ordinary/qualified dividends, price growth, realized LTCG on sales
};

std::string tax_treatment_key(BucketTaxTreatment t);
BucketTaxTreatment parse_tax_treatment(const std::string& s);

// One named cash bucket (bank savings, Treasury MMF, municipal MMF, etc.).
// Drawn before brokerage/traditional in withdrawal_priority order (lower
// first, ties broken by array order). Surplus cash at year-end deposits
// into the first cash bucket.
struct CashBucket {
  std::string name;
  Money balance;  // December 31 before start_year
  Decimal interest_rate;
  BucketTaxTreatment tax_treatment = BucketTaxTreatment::Ordinary;
  bool state_tax_exempt = false;  // Municipal only: true for in-state muni funds
  int withdrawal_priority = 0;    // lower drawn first; ties broken by array order
  bool exclude_from_withdrawals = false;  // ring-fence: excluded from automatic spending/tax withdrawals
  Money accrued_interest;  // IBond only: unrealized deferred interest already embedded in balance (<= balance)
};

// One named taxable brokerage bucket (equities, Treasury MMF, municipal bond
// fund, ordinary fixed income, etc.). Drawn during the brokerage phase in
// withdrawal_priority order (lower first, ties broken by array order).
struct BrokerageBucket {
  std::string name;
  Money balance;  // market value, December 31 before start_year
  Money basis;    // total cost basis, same date (defaults to balance if omitted in JSON)
  BucketTaxTreatment tax_treatment = BucketTaxTreatment::TaxableEquity;
  bool state_tax_exempt = false;  // Municipal only: true for in-state muni funds
  Decimal dividend_yield;         // annual yield / distribution rate, paid out in cash
  Decimal qualified_share = Decimal::parse("1");  // TaxableEquity only: share of dividends that are qualified
  Decimal price_return;           // annual growth of remaining holdings, yield aside
  std::optional<Decimal> stock_share;  // TaxableEquity only, as on Brokerage
  int withdrawal_priority = 0;    // lower drawn first; ties broken by array order
  std::optional<Brokerage::StepUp> step_up_at_death;
  // TaxableEquity only, as on Brokerage.
  LotMethod lot_method = LotMethod::Average;
  std::vector<BrokerageLot> lots;
  Harvesting harvest;
};

// Capital loss carryovers, as positive amounts: federal (Schedule D) and
// Wisconsin (Schedule WD) are kept separately.
struct CapitalLossCarryovers {
  Money short_term;
  Money long_term;
  Money wi_short_term;
  Money wi_long_term;
};

// Where money for spending and tax comes from after income and the cash
// account: the brokerage account or extra traditional withdrawals first,
// the other next, Roth last.
enum class WithdrawalOrder { BrokerageFirst, TraditionalFirst };

// Limits on the income that brokerage sales and traditional withdrawals for
// spending may create (needs Plan::spending). Within them those sources go
// first; past them Roth pays; only when Roth is empty do withdrawals go past
// the limits. Measured without the year's conversion (a conversion then
// fills what room is left, by its own strategy).
struct WithdrawalLimits {
  // Ordinary taxable income at or under the top of the bracket at this rate.
  std::optional<Decimal> max_bracket_rate;
  // IRMAA MAGI within this tier for the premium year two years on.
  std::optional<int> max_irmaa_tier;
  // In years with Marketplace coverage: household income at or under this
  // percentage of the poverty line (400 keeps the premium tax credit).
  std::optional<int> max_aca_income_percent;
  bool any() const { return max_bracket_rate || max_irmaa_tier || max_aca_income_percent; }
};

// One year's returns, replacing the plan's fixed rates (see
// Plan::returns_by_year).
struct YearReturns {
  Decimal investment;       // traditional and Roth accounts
  Decimal cash;             // the cash account's interest; below 0, a loss of value that is not taxed
  Decimal brokerage_price;  // the brokerage account's price return (dividends aside)
  // By person, in place of `investment`; and by brokerage bucket, in place
  // of `brokerage_price` (used for TaxableEquity ones). Empty: the same for all.
  std::vector<Decimal> traditional{};
  std::vector<Decimal> roth{};
  std::vector<Decimal> brokerage_buckets{};
};

// Deductible expenses (DeductibleExpenses): federal Schedule A, the
// non-itemizer charitable deduction, and Wisconsin's credits (property tax
// for the school property tax credit; medical, interest and gifts for the
// itemized deduction credit). Each year itemizes when it beats the
// standard deduction.
struct DeductionPlan {
  // Before the 7.5% AGI floor, beyond the premiums the plan figures itself
  // and adds (PlanYear::medical_premiums): out-of-pocket costs.
  YearlyAmount medical_expenses;
  // Medical care insurance premiums the household pays beyond those the
  // plan figures: Part D plan, Medigap, dental and vision premiums (not
  // long-term care, not paid by an employer or pre-tax). Medical expenses
  // federally; Wisconsin subtracts them (Schedule SB line 6).
  YearlyAmount medical_insurance_premiums;
  YearlyAmount property_tax;  // real estate taxes (Wisconsin's credit: on the principal dwelling)
  YearlyAmount mortgage_interest;
  // Wisconsin's deductible mortgage interest, when its limits differ
  // (DeductibleExpenses::wi_mortgage_interest); grown the same way. Not
  // given: mortgage_interest.
  std::optional<YearlyAmount> wi_mortgage_interest;
  YearlyAmount charitable_gifts;  // cash to public charities; not QCDs
  // Cash gifts from before start_year not yet deducted, by contribution year
  // (each in the 5 years before start_year), oldest first.
  std::vector<CharitableCarryover> charitable_carryover;
  // Wisconsin's own carryover, as figured under the IRC Wisconsin adopts
  // (last year's Wisconsin Schedule I): the same 5 years. Not given: the
  // federal carryover.
  std::optional<std::vector<CharitableCarryover>> wi_charitable_carryover;
  // Growth of start-year amounts; default: spending_growth.
  std::optional<Decimal> growth;
};

// Rent for Wisconsin's school property tax credit (wisconsin_tax.hpp).
// Needs state "us-wi". The credits' other amounts are in DeductionPlan.
struct WisconsinCreditPlan {
  YearlyAmount rent;                // for the principal dwelling
  bool rent_includes_heat = false;  // required with rent
  // Growth of start-year rent; default: spending_growth.
  std::optional<Decimal> growth;
};

// Household income outside the plan's own accounts and Social Security.
// Each field is either a constant nominal amount every year (start) or
// explicit amounts by year (by_year; a year not listed is 0).
struct RecurringIncomePlan {
  YearlyAmount wages;
  YearlyAmount taxable_interest;
  YearlyAmount us_government_interest;
  YearlyAmount tax_exempt_interest;
  YearlyAmount tax_exempt_interest_wi_exempt;
  YearlyAmount pensions_annuities;
  YearlyAmount other_ordinary_income;
  YearlyAmount adjustments;
  YearlyAmount ordinary_dividends;
  YearlyAmount qualified_dividends;
  YearlyAmount long_term_capital_gains;
  YearlyAmount short_term_capital_gains;
};

// Kind of real-estate or major one-off life event.
enum class LifeEventKind {
  HomePurchase,     // buy a home (down payment + closing costs; optional financed mortgage)
  HomeSale,         // sell a home (IRC 121 exclusion if primary & eligible; optional linked mortgage payoff)
  MortgagePayoff,   // pay off a linked mortgage (full or partial) or a standalone payoff amount
  OneOffExpense,    // large one-off cash outflow (remodel, vehicle, lump-sum gift, etc.)
  OneOffInflow,     // large one-off non-taxable cash/brokerage inflow (inheritance, gift, windfall)
  CashToBrokerage,  // deploy/transfer cash into taxable brokerage (increases balance and cost basis equally)
  Gift,             // a gift to people other than a spouse: paid like a one-off expense; over the annual
                    // exclusion it is a taxable gift (IRC 2503), which uses up the estate tax exclusion
};

std::string life_event_kind_key(LifeEventKind k);
LifeEventKind parse_life_event_kind(const std::string& s);

// Where net proceeds of a HomeSale or a OneOffInflow are deposited.
enum class ProceedsDestination {
  Cash,
  Brokerage,
};

std::string proceeds_destination_key(ProceedsDestination d);
ProceedsDestination parse_proceeds_destination(const std::string& s);

// Fixed-rate amortizing mortgage terms (monthly P&I compounding, integer-cent math).
struct MortgageTerms {
  std::string id;         // optional identifier so HomeSale or MortgagePayoff can reference it
  Money principal;        // initial financed principal (or remaining balance before start_year)
  Decimal annual_rate;    // annual nominal interest rate (e.g. 0.065 for 6.5%)
  int term_years = 30;    // amortization term in whole years (> 0)
};

// One real-estate or major one-off life event in a specific plan year.
struct LifeEvent {
  int year = 0;
  std::string label;
  LifeEventKind kind = LifeEventKind::OneOffExpense;
  Money amount;  // OneOffExpense, OneOffInflow, CashToBrokerage, or optional MortgagePayoff amount
  ProceedsDestination destination = ProceedsDestination::Cash;  // HomeSale net proceeds & OneOffInflow
  // HomePurchase fields:
  Money purchase_price;
  Money down_payment;
  Money closing_costs;
  std::optional<MortgageTerms> mortgage;
  // HomeSale fields:
  Money sale_price;
  Money adjusted_basis;
  Money selling_costs;
  bool primary_residence = true;
  bool section_121_eligible = true;
  // HomeSale / MortgagePayoff linked mortgage id:
  std::string mortgage_id;
  // Gift fields: the number of people it is shared equally among (each
  // gets the annual exclusion), and who gives it: a person's name, or
  // empty for a couple splitting it (IRC 2513: half from each) or the one
  // person of a one-person plan.
  int donees = 1;
  std::string donor;
};

// The federal estate tax, figured each year-end as if the estate passed
// then (IRC 2001, 2010). Wisconsin's estate tax is the federal credit for
// state death taxes (s. 72.02), which federal law no longer allows: none;
// Tennessee, Florida, Texas and Arizona have none either.
struct EstatePlan {
  // What the estate holds beyond the plan's accounts (a home, life
  // insurance, other property), net of debts: the start_year amount.
  Money other_assets;
  Decimal growth;  // yearly growth of other_assets
  // A one-person plan: the unused exclusion of a spouse who died before
  // start_year, as elected on that spouse's estate tax return (IRC
  // 2010(c)(4), (5)(A)). Not grown.
  Money unused_exclusion_from_spouse;
  // Adjusted taxable gifts made before start_year (taxable gifts after
  // 1976, as on Forms 709), by person name.
  std::map<std::string, Money> prior_taxable_gifts;
  // Deductions from the estate, in start_year dollars, grown with
  // spending_growth: funeral and administration expenses and debts not
  // already netted out of other_assets (IRC 2053), and a fixed bequest to
  // charity (IRC 2055).
  Money debts_and_expenses;
  Money charitable_bequest;
  // A share (0 to 1) of what is left after those, left to charity.
  Decimal charitable_share;
};

struct Plan {
  int start_year = 0;
  int end_year = 0;  // inclusive
  Filing filing;     // every year, until a death (see PlanPerson::death_date)
  // After a death: single, or qss (only for the two years after the year of
  // death, and only with a dependent child; then single).
  FilingStatus survivor_filing_status = FilingStatus::Single;
  std::vector<PlanPerson> people;  // one, or two for married filing jointly
  // Household income outside the plan's own accounts and Social Security
  // (nominal; each field is either a constant amount every year or explicit
  // amounts by year).
  RecurringIncomePlan recurring;
  std::optional<std::string> state;  // "us-wi" or none
  WisconsinOptions wisconsin;
  std::optional<DeductionPlan> deductions;
  std::optional<WisconsinCreditPlan> wisconsin_credits;
  ConversionStrategy conversions;
  // MAGI already on record for years before start_year (IRMAA looks back
  // two years). Missing years make that IRMAA unknown, never zero.
  std::map<int, MagiRecord> magi_history;
  // Plan years (premium years) in which a Form SSA-44 life-changing event
  // (work stoppage or reduction, death of a spouse, ...) lets IRMAA use that
  // year's own MAGI instead of the MAGI from two years back.
  std::set<int> ssa44_override_years;
  Decimal investment_return;  // annual, both accounts
  Decimal ss_cola;            // assumed COLA where none is published
  ProjectionAssumptions rules_growth;  // for years with no published rules

  // Cash flow. Without `spending`, taxes are only reported. With it, each
  // year must fund spending + federal tax + state tax + IRMAA surcharges
  // from: Social Security, recurring income (adjustments aside), cash taken
  // out of the traditional accounts (withdrawals beyond QCDs), and cash
  // account interest; then from the cash account; then extra traditional
  // withdrawals, grossed up for the tax they cause; then Roth. Money left
  // over goes into the cash account. What cannot be funded is reported as
  // unfunded.
  std::optional<Money> spending;  // after-tax, in start_year dollars
  Decimal spending_growth;        // annual
  // Guardrails on spending (needs spending): from the second year, once
  // spending has grown, the withdrawal rate (spending over the accounts'
  // total at the start of the year) is compared with the first year's. If
  // it is more than `band` above it (as a share of it), spending is cut by
  // `adjustment`; more than `band` below, raised by it. The new amount is
  // what grows from then on. With no_raise_after_loss, spending does not
  // grow in a year after one whose investment return was below zero.
  // The defaults are Guyton and Klinger's.
  struct SpendingGuardrails {
    Decimal band = Decimal::parse("0.20");
    Decimal adjustment = Decimal::parse("0.10");
    bool no_raise_after_loss = false;
  };
  std::optional<SpendingGuardrails> spending_guardrails;
  Money cash_balance;             // cash / taxable account, December 31 before start_year
  Decimal cash_return;            // its interest is taxable interest each year
  std::optional<Brokerage> brokerage;  // needs spending
  // Optional multi-bucket alternatives to cash_balance/cash_return and brokerage
  // (mutually exclusive with their legacy single-bucket counterparts).
  std::vector<CashBucket> cash_buckets;
  std::vector<BrokerageBucket> brokerage_buckets;
  bool has_brokerage() const { return brokerage.has_value() || !brokerage_buckets.empty(); }
  WithdrawalOrder withdrawal_order = WithdrawalOrder::BrokerageFirst;
  WithdrawalLimits withdrawal_limits;
  // For comparisons: the tax rate assumed on traditional money left at the
  // end, so ending balances can be compared after tax.
  std::optional<Decimal> ending_traditional_tax_rate;
  // For comparisons: the tax rate assumed on the brokerage account's
  // unrealized gain at the end (0 if unset: heirs get a step-up in basis).
  Decimal ending_capital_gains_tax_rate;
  // The heir's marginal income tax rate on inherited traditional money,
  // for the after-tax estate to heirs (heir_estate.hpp). Unset: 24%.
  std::optional<Decimal> heir_marginal_rate;
  std::optional<EstatePlan> estate;
  // Pre-existing mortgages as of December 31 before start_year.
  std::vector<MortgageTerms> mortgages;
  // Real estate & major one-off life events (home purchase, home sale /
  // downsizing, mortgage payoff, large one-off cash/house-fund deployments).
  std::vector<LifeEvent> life_events;  // other assets for the estate tax warning
  // Capital loss carryovers into start_year (from last year's return). In
  // a joint plan they belong to both spouses equally: after a death the
  // survivor keeps half (IRS Pub. 550: a decedent's loss is deductible only
  // on the final return; a joint-return carryover only by the spouse who
  // had the loss; Wisconsin Schedule WD instructions likewise).
  CapitalLossCarryovers capital_loss_carryover;
  // Returns for particular years, in place of investment_return,
  // cash_return and brokerage.price_return. Not read from JSON: set by the
  // stress test (stress.hpp) to run the plan on a return sequence.
  std::map<int, YearReturns> returns_by_year;
  // Annual growth of Marketplace premiums apart from age (required when
  // anyone has marketplace_benchmark_premium). Premiums less the premium
  // tax credit are paid like spending, but are not part of `spending`.
  std::optional<Decimal> health_premium_growth;
  // For results in start-year dollars (real_dollars.hpp): the annual
  // inflation to take out. Unset: rules_growth.cpi_u. It is also the
  // inflation the plan's growth rates assume, for inflation_by_year.
  std::optional<Decimal> inflation;
  // Inflation that differs from it, by year (start_year to end_year): the
  // inflation during the year. Growing into the next year, spending and
  // the other amounts that grow, the assumed COLA and the projection of
  // rules (rules_growth) are shifted: each rate g becomes
  // (1 + g) x (1 + that inflation) / (1 + inflation) - 1. Published rules
  // and COLAs stay as published; returns, recurring income and mortgage
  // payments are not changed. Start-year dollars take out the year's own
  // inflation.
  std::map<int, Decimal> inflation_by_year;
};

struct PlanPersonYear {
  std::string name;
  bool alive = true;  // false in the years after the year of death
  int age = 0;  // attained by December 31
  Money traditional_start;
  Money rmd;
  Money qcd;
  Money withdrawal;  // total gross traditional withdrawal: RMD, planned, QCD and spending top-up
  Money spending_withdrawal;  // the top-up part, to fund spending and tax
  Money conversion;
  Money roth_withdrawal;
  Money traditional_end;
  Money roth_start;
  Money roth_end;
  Money social_security;  // received this year
  // With a PIA: the monthly benefit for November, the last month paid in
  // the year (zero if none).
  Money social_security_monthly;
  IrmaaResult irmaa;
  // Marketplace coverage this year: months, and premiums (enrolled plan and
  // benchmark) for this person.
  int marketplace_months = 0;
  Money marketplace_premium;
  Money marketplace_benchmark;
  // Working-year wages and workplace retirement contributions (zero once
  // retired or after the year of death).
  Money wages;
  Money traditional_contribution;
  Money roth_contribution;
  Money employer_match;
  Money pension_lump_sum;  // tax-free direct rollover into traditional IRA this year
  // Pre-59 1/2 early-withdrawal tracking (IRC 72(t), IRC 408A(d)(4)).
  Money sepp_withdrawal;          // scheduled 72(t) SEPP withdrawal taken this year
  Money rule_of_55_exempt;        // traditional withdrawal exempted by Rule of 55
  Money sepp_exempt;              // traditional withdrawal exempted by 72(t) SEPP
  Money roth_basis_withdrawn;     // Roth withdrawal covered tax/penalty-free by contribution basis
  Money roth_earnings_withdrawn;  // non-qualified Roth earnings withdrawn before 59 1/2 (taxed + 10% penalty)
  Money roth_basis_end;           // remaining Roth contribution basis at year-end
  Money early_withdrawal_penalty; // 10% additional tax under IRC 72(t)(1)
};

struct PlanYear {
  int year = 0;
  Decimal investment_return;  // the year's return on traditional and Roth money
  Filing filing;  // the return filed this year
  std::string federal_rules;  // "published", or "projected from 2027"
  std::string state_rules;    // same, or empty
  bool ss_cola_published = false;  // this year's COLA came from the rules
  std::optional<Decimal> conversion_limit_rate;  // FillBracket: the rate filled to
  std::optional<Money> irmaa_magi_cap;           // FillBracket with max_irmaa_tier
  // The premium year whose IRMAA tier that ceiling protects: year + 2, or
  // the year itself when it is in ssa44_override_years.
  std::optional<int> irmaa_cap_premium_year;
  std::optional<Money> aca_income_cap;           // FillBracket with max_aca_income_percent, in a covered year
  // FillBracket: what stopped the conversion: "bracket", "irmaa", "aca" or
  // "balance" (nothing left to convert).
  std::string conversion_stopped_by;
  std::vector<PlanPersonYear> people;
  HouseholdYear household;
  HouseholdTax federal;
  std::optional<WisconsinTax> state;
  Money irmaa_surcharge;   // IRMAA add-ons, Parts B and D, people with a computed tier
  Money irmaa_part_d;      // the Part D share of irmaa_surcharge
  bool irmaa_unknown = false;  // someone on Medicare had no MAGI on record
  PayrollTax payroll;      // working-year employee FICA (OASDI + Medicare + Additional Medicare)
  Money payroll_tax;       // payroll.total()
  Money early_withdrawal_penalty;  // IRC 72(t) 10% additional tax on pre-59 1/2 distributions
  Money total_tax;  // federal (income tax + NIIT) + state + IRMAA surcharge + payroll + early-withdrawal penalty
  // Marketplace coverage (in years with any): the household's credit (Form
  // 8962), and premiums less the credit, paid from cash like spending.
  std::optional<PremiumTaxCredit> premium_tax_credit;
  Money health_premiums;
  // Premiums the plan counts as medical expenses on its own (added to
  // DeductionPlan::medical_expenses in household.expenses): the standard
  // Part B premium for each month on Medicare, the IRMAA surcharges, and
  // Marketplace premiums less the credit.
  Money medical_premiums;
  // Cash flow (all zero without Plan::spending).
  Money spending;
  Money cash_start;
  Money cash_interest;  // negative for a negative return (returns_by_year)
  Money cash_end;
  Money unfunded;  // spending and tax no account could cover
  // With withdrawal_limits: the limit that held sales and withdrawals back
  // ("bracket", "irmaa" or "aca"; empty if none did), the Roth money spent
  // because of it, and whether Roth ran out so they went past it.
  std::string withdrawal_limited_by;
  Money roth_for_limit;
  bool withdrawal_limit_exceeded = false;
  // Brokerage account (all zero without one).
  Money brokerage_start;
  Money dividends;
  Money brokerage_interest;  // interest from non-equity brokerage buckets (ordinary/treasury/municipal)
  Money brokerage_sale;  // all of it: the planned sale and any more spending needed
  Money planned_sale;    // brokerage.planned_sales for the year, up to the account's value
  Money realized_gain;  // the sales' long-term gain; negative for a loss
  Money realized_short_term_gain;  // the sales' short-term gain (fifo and hifo lots held a year or less)
  // Year-end harvests: losses realized (0 or negative), their short-term
  // part, and long-term gains realized in the 0% bracket.
  Money harvested_loss;
  Money harvested_loss_short_term;
  Money harvested_gain;
  // Capital loss carryovers left after this year, into the next (halved
  // at the end of the year of death).
  CapitalLossCarryovers capital_loss_carryover_next;
  // Cash gifts carried to next year, by contribution year (after a death,
  // the survivor's half).
  std::vector<CharitableCarryover> charitable_carryover_next;
  std::vector<CharitableCarryover> wi_charitable_carryover_next;  // Wisconsin's own (with a state)
  Money brokerage_end;
  Money brokerage_basis_end;
  // Per-bucket breakdowns when Plan::cash_buckets / Plan::brokerage_buckets are used.
  struct CashBucketYear {
    std::string name;
    BucketTaxTreatment tax_treatment = BucketTaxTreatment::Ordinary;
    bool state_tax_exempt = false;
    bool exclude_from_withdrawals = false;
    Money start;
    Money interest;
    Money withdrawal;
    Money deposit;
    Money redeemed_interest;      // IBond only: federal taxable interest recognized on redemption this year
    Money deferred_interest_end;  // IBond only: remaining unrecognized deferred interest at year-end
    Money end;
  };
  struct BrokerageBucketYear {
    std::string name;
    BucketTaxTreatment tax_treatment = BucketTaxTreatment::TaxableEquity;
    bool state_tax_exempt = false;
    Money start;
    Money interest;
    Money dividends;
    Money sale;
    Money realized_gain;  // long-term
    Money realized_short_term_gain;
    Money harvested_loss;
    Money harvested_loss_short_term;
    Money harvested_gain;
    Money end;
    Money basis_end;
  };
  std::vector<CashBucketYear> cash_buckets;
  std::vector<BrokerageBucketYear> brokerage_buckets;
  bool ssa44_override = false;  // IRMAA this year used this year's own MAGI (Form SSA-44)
  // Real estate & major one-off life events in this year.
  Money event_cash_in;            // net cash inflows (home sales to cash, one-off inflows to cash)
  Money event_cash_out;           // cash outflows (home purchase cash, mortgage payoffs, one-off expenses, cash->brokerage)
  Money event_brokerage_deposit;  // direct deposits to brokerage (home sales/inflows to brokerage, cash->brokerage)
  Money home_sale_gain_excluded;  // IRC 121 primary-residence gain excluded this year
  Money home_sale_gain_taxable;   // taxable LTCG from home sale(s) this year (in household.income.long_term_capital_gains)
  Money mortgage_payment;         // scheduled P&I payments made this year
  Money mortgage_interest;        // interest share of mortgage_payment
  Money mortgage_principal;       // principal share of mortgage_payment
  Money mortgage_balance_end;     // remaining mortgage principal at year-end
  // The federal estate tax if the estate passed at year-end (zero when the
  // year's rules have no estate tax). estate: year-end balances
  // (traditional at full value) plus other_assets. estate_exclusion: the
  // applicable exclusion amount the unified credit covers: one basic
  // exclusion, plus a spouse's unused one (a couple, both living: the
  // first to die leaves everything to the survivor, so the first's
  // exclusion less their adjusted taxable gifts carries over; after a death
  // in the plan, the one fixed in the year of death; a one-person plan:
  // unused_exclusion_from_spouse). estate_deductions: debts and expenses
  // plus estate_charity. estate_taxable: estate less estate_deductions.
  // estate_adjusted_taxable_gifts: the taxable gifts of the person whose
  // estate it is, before start_year and in the plan through this year.
  Money estate;
  Money estate_exclusion;
  Money estate_deductions;
  Money estate_charity;
  Money estate_taxable;
  Money estate_adjusted_taxable_gifts;
  Money estate_tax;
  // The part of estate_tax due to the traditional balances, income in
  // respect of a decedent: estate_tax less the tax figured without them
  // (IRC 691(c)(2)(C)). Heirs deduct it as they take the money out.
  Money estate_tax_on_ird;
  Money taxable_gifts;  // this year's gifts over the annual exclusions, all donors
  std::vector<std::string> notes;
};

struct PlanResult {
  std::vector<PlanYear> years;
  Money total_federal;  // income tax + NIIT
  Money total_state;
  Money total_irmaa;
  Money total_payroll;
  Money total_early_withdrawal_penalty;
  Money total;
  Money total_health_premiums;       // Marketplace premiums less the credit
  Money total_premium_tax_credit;
  bool irmaa_unknown = false;
  bool any_projected_rules = false;
  std::optional<int> estate_over_exclusion_from;  // the first year with estate tax
  Money ending_estate;         // the last year's estate, estate_tax and estate_charity
  Money ending_estate_tax;
  Money ending_estate_tax_on_ird;
  Money ending_estate_charity;
  Money ending_traditional;
  Money ending_roth;
  Money ending_cash;
  Money total_unfunded;
  Money ending_brokerage;
  Money ending_brokerage_basis;
  Money ending_mortgage_balance;
  int spending_cuts = 0;    // Plan::spending_guardrails: years spending was cut
  int spending_raises = 0;  // and raised
  // cash + Roth + traditional x (1 - ending_traditional_tax_rate) +
  // brokerage - unrealized gain x ending_capital_gains_tax_rate, when the
  // traditional rate is given.
  std::optional<Money> ending_after_tax;
};

// Runs a plan year by year. For each year:
//   1. rules: federal (and state) for the year, published or projected
//   2. filing status (survivor status after a death), Social Security
//   3. per person: RMD (prior year-end balance / Uniform Lifetime divisor,
//      from the first RMD year; first-year deferral to April 1 not used),
//      QCD, withdrawal = max(RMD, planned + QCD)
//   4. with spending: the brokerage sale and extra traditional withdrawal
//      needed to fund spending and tax, in withdrawal_order (each sized to
//      the smallest whole-dollar amount that funds the year; the
//      conversion is recomputed for each candidate)
//   5. Roth conversion per the strategy, from the primary's (or survivor's)
//      traditional balance first, after withdrawals. FillBracket fills
//      ordinary taxable income to the bracket top; qualified dividends and
//      long-term gains stack above it, so a conversion can push them from
//      the 0% rate into 15%.
//   6. federal tax, state tax, IRMAA (MAGI from two years back, or this
//      year's own MAGI in a year listed in ssa44_override_years; a deceased
//      spouse pays through the month of death)
//   7. balances: (start - withdrawals - conversion) x (1 + return) and
//      (Roth start + conversion - Roth withdrawal) x (1 + return): flows at
//      the start of the year. After the year of death the survivor holds
//      both accounts.
// Not modeled: short-term gains and losses in the brokerage account,
// Part D IRMAA; with
// social_security_annual, the survivor benefit reduction for claiming
// before full retirement age.
PlanResult run_plan(const Plan& plan, const std::filesystem::path& rules_dir, Trace* trace = nullptr);
// The same, reading rules through a cache that can be shared by many runs.
PlanResult run_plan(const Plan& plan, RulesCache& rules, Trace* trace = nullptr);

// Reads a plan from JSON (format: see docs/plan-format.md). Throws
// std::invalid_argument with the offending field.
Plan plan_from_json(const nlohmann::json& doc);

// Throws std::invalid_argument for an inconsistent plan.
void validate_plan(const Plan& plan);

// A plan and its variants, for comparison. The document is a plan with an
// optional "name" (default "base") and "variants": [{"name": ..., "patch":
// {...}}]: each variant is the base plan with the patch applied as a JSON
// merge patch (RFC 7386), so it can change any field. The plan and each
// variant can have a "description", the user's own note about it.
struct NamedPlan {
  std::string name;
  Plan plan;
  std::string note = {};
};
std::vector<NamedPlan> plans_from_json(const nlohmann::json& doc);

// The JSON merge patch that turns `from` into `to` (both objects).
nlohmann::json merge_patch_between(const nlohmann::json& from, const nlohmann::json& to);

// The document with variant number `index` as its base plan, and the base as
// a variant in its place. The other variants' patches are rewritten so that
// every plan still says exactly what it did. Throws std::invalid_argument if
// that can't be done, or there is no such variant.
nlohmann::json with_variant_as_base(const nlohmann::json& doc, std::size_t index);

// The after-tax value at the end of one plan year, as PlanResult::ending_after_tax
// is at the end of the last (needs ending_traditional_tax_rate).
std::optional<Money> after_tax_value(const Plan& plan, const PlanYear& year);

}  // namespace retiretier
