include(Catch)

add_library(retiretier-test-support INTERFACE)
target_compile_definitions(retiretier-test-support INTERFACE
  RETIRETIER_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(retiretier-test-support INTERFACE retiretier::core Catch2::Catch2WithMain)

add_executable(retiretier-unit-tests
  unit/test_money.cpp
  unit/test_decimal.cpp
  unit/test_rules.cpp
  unit/test_federal_tax.cpp
  unit/test_medicare_irmaa.cpp
  unit/test_rmd.cpp
  unit/test_early_withdrawal.cpp
  unit/test_social_security_tax.cpp
  unit/test_projection.cpp
  unit/test_filing_and_senior.cpp
  unit/test_household_tax.cpp
  unit/test_amt.cpp
  unit/test_schedule_a.cpp
  unit/test_wisconsin_tax.cpp
  unit/test_state_tax.cpp
  unit/test_plan.cpp
  unit/test_stress.cpp
  unit/test_report.cpp
  unit/test_sankey.cpp
  unit/test_heir_estate.cpp
  unit/test_spouse_balances.cpp
  unit/test_ss_benefits.cpp
  unit/test_best_plan.cpp
  unit/test_plan_comparison.cpp
  unit/test_claiming.cpp
  unit/test_aca.cpp
  unit/test_real_dollars.cpp
  unit/test_strategy_search.cpp
  unit/test_json_text.cpp
  unit/test_crypto.cpp
  unit/test_privacy_keychain.cpp
  unit/test_citations.cpp
  unit/test_updater.cpp)
target_link_libraries(retiretier-unit-tests PRIVATE retiretier-test-support ${RETIRETIER_LIBSODIUM_TARGET})
retiretier_set_warnings(retiretier-unit-tests)
catch_discover_tests(retiretier-unit-tests TEST_PREFIX "unit:")

add_executable(retiretier-golden-tests
  golden/test_household.cpp
  golden/test_plan.cpp
  golden/test_stress.cpp
  golden/test_real_world.cpp)
target_link_libraries(retiretier-golden-tests PRIVATE retiretier-test-support)
retiretier_set_warnings(retiretier-golden-tests)
catch_discover_tests(retiretier-golden-tests TEST_PREFIX "golden:")

if(RETIRETIER_BUILD_CLI)
  file(GLOB RETIRETIER_RULE_FILES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/rules/us-*/*.json)
  add_test(NAME cli:validate-rules COMMAND retiretier-cli validate ${RETIRETIER_RULE_FILES})

  # "tax" uses the schedule that belongs to the rules file's jurisdiction.
  add_test(NAME cli:tax-federal COMMAND retiretier-cli tax
    ${PROJECT_SOURCE_DIR}/rules/us-federal/2026.json mfj 24800)
  set_tests_properties(cli:tax-federal PROPERTIES PASS_REGULAR_EXPRESSION "tax 2480.00")
  add_test(NAME cli:tax-wisconsin COMMAND retiretier-cli tax
    ${PROJECT_SOURCE_DIR}/rules/us-wi/2026.json mfj 100000)
  set_tests_properties(cli:tax-wisconsin PROPERTIES PASS_REGULAR_EXPRESSION "tax 4495.31")
  add_test(NAME cli:tax-wisconsin-single COMMAND retiretier-cli tax
    ${PROJECT_SOURCE_DIR}/rules/us-wi/2026.json single 15110)
  set_tests_properties(cli:tax-wisconsin-single PROPERTIES PASS_REGULAR_EXPRESSION "tax 528.85")

  # resolve: a published year loads as is; a later year is projected.
  add_test(NAME cli:best COMMAND retiretier-cli best ${PROJECT_SOURCE_DIR}/rules
    ${CMAKE_CURRENT_SOURCE_DIR}/data/best-plan.json)
  set_tests_properties(cli:best PROPERTIES PASS_REGULAR_EXPRESSION "Lee claims Social Security at")
  add_test(NAME cli:resolve-published COMMAND retiretier-cli resolve ${PROJECT_SOURCE_DIR}/rules us-federal 2027)
  set_tests_properties(cli:resolve-published PROPERTIES PASS_REGULAR_EXPRESSION "us-federal 2027: published")
  add_test(NAME cli:resolve-projected COMMAND retiretier-cli resolve ${PROJECT_SOURCE_DIR}/rules us-federal 2029
    --chained-cpi-u 0.03)
  set_tests_properties(cli:resolve-projected PROPERTIES PASS_REGULAR_EXPRESSION
    "fed.standard_deduction.mfj = 35200.00 \\(projected\\)")

  add_test(NAME cli:tax-qss COMMAND retiretier-cli tax ${PROJECT_SOURCE_DIR}/rules/us-federal/2026.json qss 24800)
  set_tests_properties(cli:tax-qss PROPERTIES PASS_REGULAR_EXPRESSION "tax 2480.00")

  # The golden plan and stress cases agree with their independent reference
  # (tests/golden/reference): it must reproduce each file's expected values.
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME golden:reference COMMAND ${Python3_EXECUTABLE} -I
      ${PROJECT_SOURCE_DIR}/tests/golden/reference/reference.py --check
      ${PROJECT_SOURCE_DIR}/tests/golden/plan/wisconsin-couple-2026-2028.json
      ${PROJECT_SOURCE_DIR}/tests/golden/plan/wisconsin-gifts-2026-2028.json
      ${PROJECT_SOURCE_DIR}/tests/golden/plan/federal-gifts-2026-2028.json
      ${PROJECT_SOURCE_DIR}/tests/golden/plan/amt-2026-2028.json
      ${PROJECT_SOURCE_DIR}/tests/golden/plan/planned-sales-2026-2028.json
      ${PROJECT_SOURCE_DIR}/tests/golden/plan/survivor-spending-2026-2028.json
      ${PROJECT_SOURCE_DIR}/tests/golden/plan/brokerage-2026-2028.json
      ${PROJECT_SOURCE_DIR}/tests/golden/plan/brokerage-losses-2026-2028.json
      ${PROJECT_SOURCE_DIR}/tests/golden/stress/brokerage-2026-2028.json)
    # Every changelog section can become its release's notes.
    add_test(NAME tools:release-notes COMMAND ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/release_notes_test.py)
    add_test(NAME tools:macos-sign-notarize COMMAND ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/macos_sign_notarize_test.py)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      add_test(NAME tools:release-workflow COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/release_workflow_test.py)
    endif()
    # The workflows' scripts run on Linux runners, and the test needs jq.
    find_program(JQ_EXECUTABLE jq)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND JQ_EXECUTABLE)
      add_test(NAME tools:ci-scripts COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/ci_scripts_test.py)
    endif()
  endif()
  # household: the 2026 Wisconsin golden "both 67+, convert 60,000" scenario, from a file.
  add_test(NAME cli:household COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/golden/household/example-household.json)
  set_tests_properties(cli:household PROPERTIES PASS_REGULAR_EXPRESSION
    "federal income tax +10940.00.*Wisconsin tax \\(before credits\\) +1217.65")
  # household with deductions: the Wisconsin tax (4,922.24) and property tax
  # are the SALT on Schedule A, which beats the standard deduction.
  add_test(NAME cli:household-itemizing COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/golden/household/example-itemizing.json)
  set_tests_properties(cli:household-itemizing PROPERTIES PASS_REGULAR_EXPRESSION
    "Schedule A.*state income \\+ real estate tax +12722.24.*total \\(line 18\\) +36032.24.*itemized deduction +36032.24.*federal income tax +11856.91.*Wisconsin net tax +4922.24")
  # Premiums of 8,000 against 6,000 of Wisconsin income left after the 67+
  # subtraction (43,850 AGI - 13,850 Social Security - 24,000), checked by hand.
  add_test(NAME cli:household-wi-insurance COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/data/household-wi-insurance.json)
  set_tests_properties(cli:household-wi-insurance PROPERTIES PASS_REGULAR_EXPRESSION
    "medical and dental \\(line 1\\) +8000.00.*federal income tax +2116.00.*retirement subtraction \\(67\\+\\) +24000.00.*- medical care insurance +6000.00.*Wisconsin income +0.00")
  # The homestead credit instead of the 67+ subtraction, checked by hand:
  # household income 6,500 + 14,000 of Social Security; Table A 1,096,
  # line 18 364, Table B 292.
  add_test(NAME cli:household-wi-homestead COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/data/household-wi-homestead.json)
  set_tests_properties(cli:household-wi-homestead PROPERTIES PASS_REGULAR_EXPRESSION
    "household income \\(line 12c\\) +20500.00.*- homestead credit \\(refundable\\) +292.00.*Wisconsin tax less refund +-292.00.*67\\+ subtraction \\(6000.00\\) is not claimed")
  add_test(NAME cli:household-gift-carryover COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/data/household-gift-carryover.json)
  set_tests_properties(cli:household-gift-carryover PROPERTIES PASS_REGULAR_EXPRESSION
    "- over 60% of AGI +10000.00.*carryover available +7000.00.*carryover used \\(line 14\\) +0.00.*gifts \\(line 15\\) +59500.00.*carryover expired +4000.00.*carried to next year from 2023 +3000.00.*carried to next year from 2026 +10500.00")
  add_test(NAME cli:household-wi-gifts COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/data/household-gift-carryover.json)
  set_tests_properties(cli:household-wi-gifts PROPERTIES PASS_REGULAR_EXPRESSION
    "WI gifts \\(Sch. I line 1c\\) +70000.00.*- over 50% of AGI +20000.00.*WI gifts allowed +50000.00.*WI carryover expired +4000.00.*WI carried to next year from 2026 +20000.00.*itemized deduction credit +1909.72")
  add_test(NAME cli:household-wi-mortgage COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/data/household-wi-mortgage.json)
  set_tests_properties(cli:household-wi-mortgage PROPERTIES PASS_REGULAR_EXPRESSION
    "mortgage interest.*30000.00.*WI mortgage interest +38000.00.*itemized total \\(Sch. 1 line 5\\) +38000.00")
  add_test(NAME cli:household-wi-itemized-limitation COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/data/household-wi-itemized-limitation.json)
  set_tests_properties(cli:household-wi-itemized-limitation PROPERTIES PASS_REGULAR_EXPRESSION
    "WI IRC 68 applicable amount +340600.00.*WI IRC 68 reduction +1782.00.*WI share left +0.9783.*interest and gifts limited +1085.00.*itemized deduction credit +2445.75")
  add_test(NAME cli:plan COMMAND retiretier-cli plan ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-plan.json)
  set_tests_properties(cli:plan PROPERTIES PASS_REGULAR_EXPRESSION "all 40881.96")
  add_test(NAME cli:compare COMMAND retiretier-cli compare ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-compare.json)
  set_tests_properties(cli:compare PROPERTIES PASS_REGULAR_EXPRESSION
    "no conversions +64375 .*fill 12% bracket +129822 .*fill 22% bracket +273896")
  # Two files: over the years they share.
  add_test(NAME cli:compare-files COMMAND retiretier-cli compare ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-compare.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json --variants)
  set_tests_properties(cli:compare-files PROPERTIES PASS_REGULAR_EXPRESSION
    "compare [0-9]+ plans, 2026-2035.*example-compare: fill 12% bracket.*Left at the end of 2035, after tax.*what differs.*the same in every plan")
  add_test(NAME cli:compare-files-json COMMAND retiretier-cli compare ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-compare.json --json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json)
  set_tests_properties(cli:compare-files-json PROPERTIES PASS_REGULAR_EXPRESSION "\"plans\": \\[[ \n]*\"example-compare\",[ \n]*\"example-brokerage\"")
  add_test(NAME cli:compare-files-real COMMAND retiretier-cli compare ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-compare.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json --real)
  set_tests_properties(cli:compare-files-real PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli:compare-brokerage COMMAND retiretier-cli compare ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json)
  set_tests_properties(cli:compare-brokerage PROPERTIES PASS_REGULAR_EXPRESSION
    "brokerage first +47928 .*traditional first +93798 .*brokerage first, fill 12% +159525 .*traditional first, fill 12% +157205")
  # stress: the same plans on historical return sequences.
  add_test(NAME cli:stress COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-stress.json
    --stocks 0.6 --inflation 0.025)
  set_tests_properties(cli:stress PROPERTIES PASS_REGULAR_EXPRESSION
    "69 historical runs of 30 years .*60% stocks .*2.5% assumed inflation.*no conversions +100.0% +939044 +2335729 +4576545 +1289321  1966-1995 +233282.*fill 22% bracket +94.2% .*fill 22% bracket: runs short of money \\(first unfunded year\\): 1965-1994 \\(2054\\), 1966-1995 \\(2052\\)")
  add_test(NAME cli:stress-guardrails COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-guardrails.json
    --stocks 0.6 --inflation 0.025)
  set_tests_properties(cli:stress-guardrails PROPERTIES PASS_REGULAR_EXPRESSION
    "as planned +100.0% +918737 +2821620 +6230415.*guardrails +100.0% +712867 +1335896 +1913645.*guardrails: guardrails cut spending in 94.2% of runs and raised it in 100.0%; in 2026 dollars, lifetime spending 5078779 \\(median; 3750000 as planned\\), the lowest year 112500 \\(median; 10th 91125\\)")
  add_test(NAME cli:stress-asset-mix COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-asset-mix.json
    --stocks 0.6 --inflation 0.025)
  set_tests_properties(cli:stress-asset-mix PROPERTIES PASS_REGULAR_EXPRESSION
    "bonds in traditional: stocks are Sam's traditional 47%, Sam's Roth 100%, Robin's traditional 47%, Robin's Roth 100%. other accounts 60%. Of all the money, 58.4% is in stocks at the start and 87.9% at the end .*same mix +100.0% +1440304 +3023975 .*bonds in traditional +100.0% +1709484 +4427066 ")
  add_test(NAME cli:stress-historical-inflation COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-stress.json
    --stocks 0.6 --inflation historical)
  set_tests_properties(cli:stress-historical-inflation PROPERTIES PASS_REGULAR_EXPRESSION
    "returns and inflation as they were each year.*no conversions +100.0% +736440 +2284374 +4508567 +1508121  1966-1995 +148425")
  add_test(NAME cli:stress-bootstrap COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json
    --stocks 0.6 --inflation 0.025 --bootstrap 20 --seed 3)
  set_tests_properties(cli:stress-bootstrap PROPERTIES PASS_REGULAR_EXPRESSION
    "20 bootstrap runs of 10 years drawn from 1928-2025 \\(seed 3\\).*brokerage first +100.0% +779280 +1312085 +2247079.*traditional first, fill 12% +100.0% +804970")
  add_test(NAME cli:stress-show COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json
    --stocks 0.6 --inflation 0.025 --show 1973-1982)
  set_tests_properties(cli:stress-show PROPERTIES PASS_REGULAR_EXPRESSION
    "stress run 1973-1982: history years 1973 1974 .*== brokerage first ==.*2026 mfj +-12.42% .*== traditional first, fill 12% ==")
  add_test(NAME cli:stress-fees COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-stress.json
    --stocks 0.6 --inflation 0.025 --fees 0.01)
  set_tests_properties(cli:stress-fees PROPERTIES PASS_REGULAR_EXPRESSION
    "fees: 1% a year.*no conversions +94.2% +172130 +1591588 +3311606 +931617 .*fill 12% bracket +94.2% +95400 +1687735 ")
  add_test(NAME cli:stress-fees-too-high COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-stress.json
    --stocks 0.6 --inflation 0.025 --fees 0.5)
  set_tests_properties(cli:stress-fees-too-high PROPERTIES PASS_REGULAR_EXPRESSION "yearly fee must be between 0 and 0.1")
  add_test(NAME cli:stress-needs-assumptions COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json --stocks 0.6)
  set_tests_properties(cli:stress-needs-assumptions PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli:stress-unknown-run COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json
    --stocks 0.6 --inflation 0.025 --show 1900-1909)
  set_tests_properties(cli:stress-unknown-run PROPERTIES WILL_FAIL TRUE)
  # claiming: Social Security claiming ages compared.
  add_test(NAME cli:claiming COMMAND retiretier-cli claiming ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-claiming.json --horizons 2045,2056)
  set_tests_properties(cli:claiming PROPERTIES PASS_REGULAR_EXPRESSION
    "81 combinations.*Pat: born 1962-04-15, PIA 3400.00 a month, full retirement age 67.*end of 2045.*best: Pat 68, Lee 66: 1161905.*end of 2056.*Pat 70 +659 +662 .*best: Pat 70, Lee 66: 676653 .*the plan's choice: Pat 67, Lee 67: 424603, 252050 less")
  add_test(NAME cli:claiming-ages COMMAND retiretier-cli claiming ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-claiming.json --ages 62,66y6m,70)
  set_tests_properties(cli:claiming-ages PROPERTIES PASS_REGULAR_EXPRESSION "9 combinations.*end of 2056.*Pat 66y6m +384 .*best: Pat 70, Lee 66y6m: 674913")
  add_test(NAME cli:claiming-bad-age COMMAND retiretier-cli claiming ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-claiming.json --ages 61,70)
  set_tests_properties(cli:claiming-bad-age PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli:claiming-survivor COMMAND retiretier-cli claiming ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-widowed.json --horizons 2054)
  set_tests_properties(cli:claiming-survivor PROPERTIES PASS_REGULAR_EXPRESSION
    "63 combinations.*widowed 2024-08-10.*rows own, columns survivor.*61y10m.*best: own 70, survivor 61y10m")
  add_test(NAME cli:claiming-no-survivor COMMAND retiretier-cli claiming ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-aca.json --survivor-ages 60)
  set_tests_properties(cli:claiming-no-survivor PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli:claiming-needs-pia COMMAND retiretier-cli claiming ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json)
  set_tests_properties(cli:claiming-needs-pia PROPERTIES WILL_FAIL TRUE)
  # Marketplace coverage and the premium tax credit.
  add_test(NAME cli:compare-aca COMMAND retiretier-cli compare ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-aca.json)
  set_tests_properties(cli:compare-aca PROPERTIES PASS_REGULAR_EXPRESSION
    "fill 12%, no ACA cap +143593 .* 906392 .*fill 12%, keep the credit \\(400%\\) +147596 .* 969151 .*fill 12%, keep the credit, spending too +129593 .* 1122711")
  add_test(NAME cli:compare-real COMMAND retiretier-cli compare ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-aca.json --real)
  set_tests_properties(cli:compare-real PROPERTIES PASS_REGULAR_EXPRESSION
    "whole 2026 dollars at 2.50% inflation.*fill 12%, keep the credit, spending too +106088 .* 775193")
  add_test(NAME cli:plan-real COMMAND retiretier-cli plan ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-aca.json --real)
  set_tests_properties(cli:plan-real PROPERTIES PASS_REGULAR_EXPRESSION
    "whole 2026 dollars at 2.50% inflation.*note: the notes quote nominal amounts")
  add_test(NAME cli:plan-real-no-inflation COMMAND retiretier-cli plan ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-plan.json --real)
  set_tests_properties(cli:plan-real-no-inflation PROPERTIES PASS_REGULAR_EXPRESSION
    "warning: --real with no inflation")
  add_test(NAME cli:search-aca COMMAND retiretier-cli search ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-aca.json --top 3)
  set_tests_properties(cli:search-aca PROPERTIES PASS_REGULAR_EXPRESSION
    "182 combinations, 43 different results.*1  fill 12%, ACA 400%, withdrawals limited +775193 +0 .*until Social Security \\(2026-2032\\).*the plan as written ranks 27 of 43")
  add_test(NAME cli:search-flags COMMAND retiretier-cli search ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json --fill-rates none,0.12 --irmaa none,0 --limit-withdrawals no --windows plan --nominal)
  set_tests_properties(cli:search-flags PROPERTIES PASS_REGULAR_EXPRESSION "search 2026-[0-9]+: 6 combinations.*\\(whole dollars\\)")
  add_test(NAME cli:report-search-flag-alone COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-aca.json -o report-unused.html --irmaa none,0)
  set_tests_properties(cli:report-search-flag-alone PROPERTIES PASS_REGULAR_EXPRESSION "error: search flags need --search")
  add_test(NAME cli:plan-aca COMMAND retiretier-cli plan ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-aca.json)
  set_tests_properties(cli:plan-aca PROPERTIES PASS_REGULAR_EXPRESSION
    "PTC +health.*Marketplace: premiums less the premium tax credit .*2026: Marketplace: premiums 23400.00, premium tax credit")
  # report: one HTML page, with and without a stress test.
  add_test(NAME cli:report COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json -o ${CMAKE_CURRENT_BINARY_DIR}/report-brokerage.html)
  set_tests_properties(cli:report PROPERTIES PASS_REGULAR_EXPRESSION
    "wrote .*report-brokerage.html \\(4 plans\\); open it in a browser")
  add_test(NAME cli:report-stress COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json -o ${CMAKE_CURRENT_BINARY_DIR}/report-stress.html
    --returns ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json --stocks 0.6 --inflation 0.025 --bootstrap 20 --seed 3)
  set_tests_properties(cli:report-stress PROPERTIES PASS_REGULAR_EXPRESSION "\\(4 plans, 20 stress runs\\)")
  add_test(NAME cli:report-claiming COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-claiming.json -o ${CMAKE_CURRENT_BINARY_DIR}/report-claiming.html
    --claiming 62,67,70 --claiming-horizons 2045,2056)
  set_tests_properties(cli:report-claiming PROPERTIES PASS_REGULAR_EXPRESSION "\\(1 plan, 9 claiming combinations\\)")
  add_test(NAME cli:report-horizons-need-claiming COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-claiming.json -o ${CMAKE_CURRENT_BINARY_DIR}/report-x.html --claiming-horizons 2045)
  set_tests_properties(cli:report-horizons-need-claiming PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli:report-needs-out COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json)
  set_tests_properties(cli:report-needs-out PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli:report-stress-needs-returns COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json -o ${CMAKE_CURRENT_BINARY_DIR}/report-x.html --stocks 0.6)
  set_tests_properties(cli:report-stress-needs-returns PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli:report-returns-needs-assumptions COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json -o ${CMAKE_CURRENT_BINARY_DIR}/report-x.html
    --returns ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json --stocks 0.6)
  set_tests_properties(cli:report-returns-needs-assumptions PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli:household-wi-conservative COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/golden/household/example-household.json --wi-exclude-conversions)
  set_tests_properties(cli:household-wi-conservative PROPERTIES PASS_REGULAR_EXPRESSION
    "Wisconsin tax \\(before credits\\) +1639.27")

  # Negative taxable income is an error: non-zero exit (WILL_FAIL) ...
  add_test(NAME cli:tax-negative-exit COMMAND retiretier-cli tax
    ${PROJECT_SOURCE_DIR}/rules/us-federal/2026.json single -500)
  set_tests_properties(cli:tax-negative-exit PROPERTIES WILL_FAIL TRUE)
  # ... and a clear message, with no "tax 0" line.
  add_test(NAME cli:tax-negative-message COMMAND retiretier-cli tax
    ${PROJECT_SOURCE_DIR}/rules/us-wi/2026.json mfj -500)
  set_tests_properties(cli:tax-negative-message PROPERTIES
    PASS_REGULAR_EXPRESSION "error: taxable income must not be negative"
    FAIL_REGULAR_EXPRESSION "tax 0")
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME cli:output-formats COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/cli_output.py
      $<TARGET_FILE:retiretier-cli> ${PROJECT_SOURCE_DIR})
    add_test(NAME cli:crypto COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/cli_crypto.py
      $<TARGET_FILE:retiretier-cli> ${PROJECT_SOURCE_DIR})
  endif()
endif()

# Install into a scratch prefix and run the installed programs from there.
if(TARGET retiretier-cli)
  if(TARGET retiretier)
    set(RETIRETIER_SMOKE_QT ON)
  else()
    set(RETIRETIER_SMOKE_QT OFF)
  endif()
  add_test(NAME install:smoke COMMAND ${CMAKE_COMMAND} -DBUILD=${CMAKE_BINARY_DIR}
    -DPREFIX=${CMAKE_BINARY_DIR}/install-smoke -DQT=${RETIRETIER_SMOKE_QT} -DBINDIR=${CMAKE_INSTALL_BINDIR}
    -DDATADIR=${CMAKE_INSTALL_DATADIR} -DDOCDIR=${CMAKE_INSTALL_DOCDIR}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/install_smoke.cmake)
  set_tests_properties(install:smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)
endif()
