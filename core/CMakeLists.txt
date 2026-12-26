add_library(retiretier-core
  src/money.cpp
  src/decimal.cpp
  src/date.cpp
  src/rules.cpp
  src/federal_tax.cpp
  src/irmaa.cpp
  src/medicare.cpp
  src/rmd.cpp
  src/early_withdrawal.cpp
  src/social_security_tax.cpp
  src/projection.cpp
  src/filing.cpp
  src/senior_deduction.cpp
  src/household_tax.cpp
  src/household_taxes.cpp
  src/wisconsin_tax.cpp
  src/state_tax.cpp
  src/plan.cpp
  src/stress.cpp
  src/report.cpp
  src/sankey.cpp
  src/heir_estate.cpp
  src/ss_benefits.cpp
  src/claiming.cpp
  src/aca.cpp
  src/real_dollars.cpp
  src/best_plan.cpp
  src/best_plan_report.cpp
  src/plan_comparison.cpp
  src/strategy_search.cpp
  src/json_text.cpp
  src/crypto.cpp
  src/privacy.cpp
  src/keychain.cpp
  src/citations.cpp
  src/updater.cpp
  src/update_signing_key.cpp
  ${PROJECT_BINARY_DIR}/generated/retiretier/report_template.hpp)
add_library(retiretier::core ALIAS retiretier-core)

# The report page is a template in report/; it is compiled in so the CLI
# needs no files at run time.
add_custom_command(
  OUTPUT ${PROJECT_BINARY_DIR}/generated/retiretier/report_template.hpp
  COMMAND ${CMAKE_COMMAND}
    -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/report/report.html
    -DOUTPUT=${PROJECT_BINARY_DIR}/generated/retiretier/report_template.hpp
    -DNAME=kReportTemplate
    -P ${PROJECT_SOURCE_DIR}/cmake/embed_file.cmake
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/report/report.html ${PROJECT_SOURCE_DIR}/cmake/embed_file.cmake
  COMMENT "Embedding the report template"
  VERBATIM)

target_include_directories(retiretier-core
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${PROJECT_BINARY_DIR}/generated)
find_package(Threads REQUIRED)
target_link_libraries(retiretier-core PUBLIC nlohmann_json::nlohmann_json PRIVATE Threads::Threads ${RETIRETIER_LIBSODIUM_TARGET})
target_compile_features(retiretier-core PUBLIC cxx_std_20)
if(APPLE)
  target_link_libraries(retiretier-core PRIVATE "-framework Security" "-framework CoreFoundation")
endif()
retiretier_set_warnings(retiretier-core)
