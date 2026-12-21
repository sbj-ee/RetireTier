#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <string>

#include "retiretier/plan.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/report.hpp"
#include "retiretier/sankey.hpp"

namespace {

using namespace retiretier;

const std::filesystem::path kRules = std::filesystem::path(RETIRETIER_SOURCE_DIR) / "rules";

const SankeyNode* find_node(const std::vector<SankeyNode>& nodes, const std::string& id) {
  for (const auto& n : nodes) {
    if (n.id == id) return &n;
  }
  return nullptr;
}

}  // namespace

TEST_CASE("sankey: working year conserves cents and omits zero nodes", "[sankey]") {
  PlanYear y;
  y.year = 2026;
  PlanPersonYear p;
  p.name = "Alex";
  p.wages = Money::dollars(120'000);
  p.traditional_contribution = Money::dollars(15'000);
  p.roth_contribution = Money::dollars(5'000);
  y.people.push_back(p);
  y.household.income.wages = Money::dollars(105'000);  // gross minus traditional deferral
  y.household.income.taxable_interest = Money::dollars(1'500);
  y.spending = Money::dollars(65'000);
  y.federal.federal_income_tax = Money::dollars(14'000);
  y.payroll_tax = Money::dollars(8'200);
  WisconsinTax wi;
  wi.tax = Money::dollars(4'800);
  y.state = wi;

  const CashflowSankey s = build_year_sankey(y);
  REQUIRE(!s.empty());
  CHECK(s.year == 2026);
  CHECK(s.source_total() == s.use_total());
  CHECK(s.total == s.source_total());
  CHECK(s.hub.amount == s.total);

  // Net wages = 105,000 - 5,000 Roth deferral = 100,000.
  const auto* wages = find_node(s.sources, "wages");
  REQUIRE(wages != nullptr);
  CHECK(wages->amount == Money::dollars(100'000));
  const auto* int_div = find_node(s.sources, "interest_dividends");
  REQUIRE(int_div != nullptr);
  CHECK(int_div->amount == Money::dollars(1'500));

  // Zero nodes must be omitted.
  CHECK(find_node(s.sources, "social_security") == nullptr);
  CHECK(find_node(s.sources, "roth_conversion_in") == nullptr);
  CHECK(find_node(s.uses, "healthcare") == nullptr);

  // Surplus = 101,500 - (65,000 + 22,200 + 4,800) = 9,500.
  const auto* surplus = find_node(s.uses, "surplus");
  REQUIRE(surplus != nullptr);
  CHECK(surplus->amount == Money::dollars(9'500));
  CHECK(s.flows.size() == s.sources.size() + s.uses.size());
}

TEST_CASE("sankey: retirement year with Roth conversion, IRMAA, QCD, and cash drawdown", "[sankey]") {
  PlanYear y;
  y.year = 2032;
  PlanPersonYear p;
  p.name = "Jordan";
  p.social_security = Money::dollars(36'000);
  p.withdrawal = Money::dollars(40'000);
  p.qcd = Money::dollars(5'000);
  p.conversion = Money::dollars(50'000);
  p.roth_withdrawal = Money::dollars(4'000);
  y.people.push_back(p);
  y.brokerage_sale = Money::dollars(20'000);
  y.spending = Money::dollars(85'000);
  y.federal.federal_income_tax = Money::dollars(24'000);
  y.irmaa_surcharge = Money::dollars(3'200);
  y.health_premiums = Money::dollars(4'800);

  const CashflowSankey s = build_year_sankey(y);
  CHECK(s.source_total() == s.use_total());
  CHECK(s.total == s.source_total());

  // Roth conversion appears balanced on both sides.
  const auto* conv_in = find_node(s.sources, "roth_conversion_in");
  const auto* conv_out = find_node(s.uses, "roth_conversion_out");
  REQUIRE(conv_in != nullptr);
  REQUIRE(conv_out != nullptr);
  CHECK(conv_in->amount == Money::dollars(50'000));
  CHECK(conv_out->amount == Money::dollars(50'000));

  // Healthcare combines IRMAA + Marketplace premiums.
  const auto* hc = find_node(s.uses, "healthcare");
  REQUIRE(hc != nullptr);
  CHECK(hc->amount == Money::dollars(8'000));

  // QCD appears on right so gross Traditional IRA withdrawal balances.
  const auto* qcd = find_node(s.uses, "qcd");
  REQUIRE(qcd != nullptr);
  CHECK(qcd->amount == Money::dollars(5'000));

  // Inflows before drawdown = 36k + 40k + 50k + 4k + 20k = 150k.
  // Outflows = 85k + 24k + 8k + 5k + 50k = 172k -> 22k cash drawdown.
  const auto* draw = find_node(s.sources, "cash_drawdown");
  REQUIRE(draw != nullptr);
  CHECK(draw->amount == Money::dollars(22'000));
  CHECK(s.total == Money::dollars(172'000));
}

TEST_CASE("sankey: real-estate, cash-to-brokerage, and unfunded shortfall balance in cents", "[sankey]") {
  SECTION("Home sale directly to brokerage") {
    PlanYear y;
    y.year = 2028;
    y.event_brokerage_deposit = Money::dollars(350'000);
    y.spending = Money::dollars(50'000);
    const CashflowSankey s = build_year_sankey(y);
    CHECK(s.source_total() == s.use_total());
    REQUIRE(find_node(s.sources, "event_inflows") != nullptr);
    CHECK(find_node(s.sources, "event_inflows")->amount == Money::dollars(350'000));
    REQUIRE(find_node(s.uses, "surplus") != nullptr);
    CHECK(find_node(s.uses, "surplus")->amount == Money::dollars(350'000));
    REQUIRE(find_node(s.sources, "cash_drawdown") != nullptr);
    CHECK(find_node(s.sources, "cash_drawdown")->amount == Money::dollars(50'000));
  }

  SECTION("Cash-to-brokerage transfer shows as reinvestment, not expense") {
    PlanYear y;
    y.year = 2029;
    y.event_cash_out = Money::dollars(100'000);
    y.event_brokerage_deposit = Money::dollars(100'000);
    const CashflowSankey s = build_year_sankey(y);
    CHECK(s.source_total() == s.use_total());
    CHECK(find_node(s.uses, "mortgage_events") == nullptr);
    REQUIRE(find_node(s.uses, "surplus") != nullptr);
    CHECK(find_node(s.uses, "surplus")->amount == Money::dollars(100'000));
    REQUIRE(find_node(s.sources, "cash_drawdown") != nullptr);
    CHECK(find_node(s.sources, "cash_drawdown")->amount == Money::dollars(100'000));
  }

  SECTION("Unfunded shortfall is explicitly balanced") {
    PlanYear y;
    y.year = 2045;
    y.spending = Money::dollars(75'000);
    y.mortgage_payment = Money::dollars(15'000);
    y.unfunded = Money::dollars(40'000);
    const CashflowSankey s = build_year_sankey(y);
    CHECK(s.source_total() == s.use_total());
    REQUIRE(find_node(s.sources, "unfunded") != nullptr);
    CHECK(find_node(s.sources, "unfunded")->amount == Money::dollars(40'000));
    REQUIRE(find_node(s.sources, "cash_drawdown") != nullptr);
    CHECK(find_node(s.sources, "cash_drawdown")->amount == Money::dollars(50'000));
  }
}

TEST_CASE("sankey: full simulated plan balances in nominal, real dollars, and HTML report", "[sankey][report]") {
  const nlohmann::json doc = nlohmann::json::parse(R"({
    "name": "synthetic-sankey",
    "start_year": 2026,
    "end_year": 2031,
    "filing_status": "mfj",
    "state": "us-wi",
    "people": [
      {
        "name": "Taylor",
        "birth_date": "1962-04-15",
        "traditional_balance": "600000",
        "roth_balance": "120000",
        "wages": "90000",
        "retirement_date": "2028-01-01",
        "social_security_annual": "28000",
        "social_security_start_year": 2029
      },
      {
        "name": "Morgan",
        "birth_date": "1964-08-20",
        "traditional_balance": "300000",
        "roth_balance": "80000"
      }
    ],
    "spending": "80000",
    "spending_growth": "0.025",
    "cash_balance": "120000",
    "cash_return": "0.03",
    "investment_return": "0.05",
    "ss_cola": "0.025",
    "inflation": "0.03",
    "conversions": {
      "strategy": "fill_bracket",
      "fill_rate": "0.22"
    },
    "rules_growth": {
      "cpi_u": "0.025",
      "chained_cpi_u": "0.023",
      "part_b_premium": "0.05",
      "part_d_premium": "0.06",
      "awi": "0.035"
    }
  })");

  const Plan plan = plan_from_json(doc);
  const PlanResult nominal = run_plan(plan, kRules);
  const Decimal inf = Decimal::parse("0.03");
  const PlanResult real = to_start_year_dollars(plan, nominal, inf);

  REQUIRE(nominal.years.size() == 6);
  REQUIRE(real.years.size() == 6);

  for (std::size_t i = 0; i < nominal.years.size(); ++i) {
    const CashflowSankey sn = build_year_sankey(nominal.years[i]);
    const CashflowSankey sr = build_year_sankey(real.years[i]);
    CHECK(!sn.empty());
    CHECK(!sr.empty());
    CHECK(sn.source_total() == sn.use_total());
    CHECK(sn.total == sn.source_total());
    CHECK(sr.source_total() == sr.use_total());
    CHECK(sr.total == sr.source_total());
    if (i > 0) {
      CHECK(sr.total < sn.total);
    }

    const auto j = sankey_to_json(sn);
    CHECK(j["year"] == sn.year);
    CHECK(j["total"] == sn.total.cents());
    CHECK(j["sources"].size() == sn.sources.size());
    CHECK(j["uses"].size() == sn.uses.size());
    CHECK(j["flows"].size() == sn.flows.size());
  }

  // HTML report embeds balanced Sankey data and renders inline SVG with zero network loads.
  const auto data = report_data({{"synthetic-sankey", plan}}, {nominal}, nullptr, nullptr, inf);
  REQUIRE(data["plans"][0]["years"][0].contains("sankey"));
  REQUIRE(data["real"]["plans"][0]["years"][0].contains("sankey"));
  CHECK(data["plans"][0]["years"][0]["sankey"]["total"].get<std::int64_t>() > 0);

  const std::string html = report_html(data);
  CHECK(html.find("Cashflow Sankey") != std::string::npos);
  CHECK(html.find("function sankeyChart(") != std::string::npos);
  CHECK(html.find("sankey-year-select") != std::string::npos);
  CHECK(html.find("default-src 'none'") != std::string::npos);
}
