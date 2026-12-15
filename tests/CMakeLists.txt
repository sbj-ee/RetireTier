include(Catch)

add_library(tierline-test-support INTERFACE)
target_compile_definitions(tierline-test-support INTERFACE
  TIERLINE_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(tierline-test-support INTERFACE tierline::core Catch2::Catch2WithMain)

add_executable(tierline-unit-tests
  unit/test_money.cpp
  unit/test_decimal.cpp
  unit/test_rules.cpp
  unit/test_federal_tax.cpp
  unit/test_medicare_irmaa.cpp
  unit/test_rmd.cpp
  unit/test_social_security_tax.cpp)
target_link_libraries(tierline-unit-tests PRIVATE tierline-test-support)
tierline_set_warnings(tierline-unit-tests)
catch_discover_tests(tierline-unit-tests TEST_PREFIX "unit:")

add_executable(tierline-golden-tests
  golden/test_household.cpp
  golden/test_real_world.cpp)
target_link_libraries(tierline-golden-tests PRIVATE tierline-test-support)
tierline_set_warnings(tierline-golden-tests)
catch_discover_tests(tierline-golden-tests TEST_PREFIX "golden:")

if(TIERLINE_BUILD_CLI)
  file(GLOB TIERLINE_RULE_FILES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/rules/us-*/*.json)
  add_test(NAME cli:validate-rules COMMAND tierline-cli validate ${TIERLINE_RULE_FILES})
endif()
