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
  unit/test_social_security_tax.cpp
  unit/test_projection.cpp
  unit/test_filing_and_senior.cpp
  unit/test_household_tax.cpp
  unit/test_wisconsin_tax.cpp
  unit/test_plan.cpp
  unit/test_stress.cpp
  unit/test_report.cpp)
target_link_libraries(retiretier-unit-tests PRIVATE retiretier-test-support)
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
  add_test(NAME cli:resolve-published COMMAND retiretier-cli resolve ${PROJECT_SOURCE_DIR}/rules us-federal 2027)
  set_tests_properties(cli:resolve-published PROPERTIES PASS_REGULAR_EXPRESSION "us-federal 2027: published")
  add_test(NAME cli:resolve-projected COMMAND retiretier-cli resolve ${PROJECT_SOURCE_DIR}/rules us-federal 2029
    --chained-cpi-u 0.03)
  set_tests_properties(cli:resolve-projected PROPERTIES PASS_REGULAR_EXPRESSION
    "fed.standard_deduction.mfj = 35200.00 \\(projected\\)")

  add_test(NAME cli:tax-qss COMMAND retiretier-cli tax ${PROJECT_SOURCE_DIR}/rules/us-federal/2026.json qss 24800)
  set_tests_properties(cli:tax-qss PROPERTIES PASS_REGULAR_EXPRESSION "tax 2480.00")

  # household: the 2026 Wisconsin golden "both 67+, convert 60,000" scenario, from a file.
  add_test(NAME cli:household COMMAND retiretier-cli household ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/tests/golden/household/example-household.json)
  set_tests_properties(cli:household PROPERTIES PASS_REGULAR_EXPRESSION
    "federal income tax +10940.00.*Wisconsin tax \\(before credits\\) +1217.65")
  add_test(NAME cli:plan COMMAND retiretier-cli plan ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-plan.json)
  set_tests_properties(cli:plan PROPERTIES PASS_REGULAR_EXPRESSION "all 41424.07")
  add_test(NAME cli:compare COMMAND retiretier-cli compare ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-compare.json)
  set_tests_properties(cli:compare PROPERTIES PASS_REGULAR_EXPRESSION
    "no conversions +64375 .*fill 12% bracket +129822 .*fill 22% bracket +273896")
  add_test(NAME cli:compare-brokerage COMMAND retiretier-cli compare ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json)
  set_tests_properties(cli:compare-brokerage PROPERTIES PASS_REGULAR_EXPRESSION
    "brokerage first +47928 .*traditional first +93929 .*brokerage first, fill 12% +159722 .*traditional first, fill 12% +157336")
  # stress: the same plans on historical return sequences.
  add_test(NAME cli:stress COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-stress.json
    --stocks 0.6 --inflation 0.025)
  set_tests_properties(cli:stress PROPERTIES PASS_REGULAR_EXPRESSION
    "69 historical runs of 30 years .*60% stocks .*2.5% assumed inflation.*no conversions +100.0% +919301 +2323754 +4584935 +1299481  1966-1995 +214479.*fill 22% bracket +94.2% .*fill 22% bracket: runs short of money \\(first unfunded year\\): 1965-1994 \\(2054\\), 1966-1995 \\(2052\\)")
  add_test(NAME cli:stress-bootstrap COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json
    --stocks 0.6 --inflation 0.025 --bootstrap 20 --seed 3)
  set_tests_properties(cli:stress-bootstrap PROPERTIES PASS_REGULAR_EXPRESSION
    "20 bootstrap runs of 10 years drawn from 1928-2025 \\(seed 3\\).*brokerage first +100.0% +779239 +1311770 +2246537.*traditional first, fill 12% +100.0% +802890")
  add_test(NAME cli:stress-show COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json
    --stocks 0.6 --inflation 0.025 --show 1973-1982)
  set_tests_properties(cli:stress-show PROPERTIES PASS_REGULAR_EXPRESSION
    "stress run 1973-1982: history years 1973 1974 .*== brokerage first ==.*2026 mfj +-12.42% .*== traditional first, fill 12% ==")
  add_test(NAME cli:stress-needs-assumptions COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json --stocks 0.6)
  set_tests_properties(cli:stress-needs-assumptions PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli:stress-unknown-run COMMAND retiretier-cli stress ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json
    --stocks 0.6 --inflation 0.025 --show 1900-1909)
  set_tests_properties(cli:stress-unknown-run PROPERTIES WILL_FAIL TRUE)
  # report: one HTML page, with and without a stress test.
  add_test(NAME cli:report COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json -o ${CMAKE_CURRENT_BINARY_DIR}/report-brokerage.html)
  set_tests_properties(cli:report PROPERTIES PASS_REGULAR_EXPRESSION
    "wrote .*report-brokerage.html \\(4 plans\\); open it in a browser")
  add_test(NAME cli:report-stress COMMAND retiretier-cli report ${PROJECT_SOURCE_DIR}/rules
    ${PROJECT_SOURCE_DIR}/docs/example-brokerage.json -o ${CMAKE_CURRENT_BINARY_DIR}/report-stress.html
    --returns ${PROJECT_SOURCE_DIR}/data/returns/us-annual.json --stocks 0.6 --inflation 0.025 --bootstrap 20 --seed 3)
  set_tests_properties(cli:report-stress PROPERTIES PASS_REGULAR_EXPRESSION "\\(4 plans, 20 stress runs\\)")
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
endif()
