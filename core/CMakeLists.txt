add_library(tierline-core
  src/money.cpp
  src/decimal.cpp
  src/date.cpp
  src/rules.cpp
  src/federal_tax.cpp
  src/irmaa.cpp
  src/medicare.cpp
  src/rmd.cpp
  src/social_security_tax.cpp
  src/projection.cpp
  src/filing.cpp
  src/senior_deduction.cpp
  src/household_tax.cpp
  src/wisconsin_tax.cpp
  src/plan.cpp)
add_library(tierline::core ALIAS tierline-core)

target_include_directories(tierline-core
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${PROJECT_BINARY_DIR}/generated)
target_link_libraries(tierline-core PUBLIC nlohmann_json::nlohmann_json)
target_compile_features(tierline-core PUBLIC cxx_std_20)
tierline_set_warnings(tierline-core)
