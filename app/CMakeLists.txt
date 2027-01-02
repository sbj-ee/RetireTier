# Qt 6 Widgets desktop app. Qt 6.2 is the oldest supported (Ubuntu 22.04).
find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Concurrent Network PrintSupport)

option(RETIRETIER_MACOS_BUNDLE "Build retiretier as a macOS .app bundle" OFF)

set(CMAKE_AUTOMOC ON)

add_library(retiretier-app-lib STATIC
  src/annotated_charts.cpp
  src/best_plan_page.cpp
  src/claiming_page.cpp
  src/compare_plans_dialog.cpp
  src/sankey_chart.cpp
  src/chart.cpp
  src/format.cpp
  src/help_dialog.cpp
  src/labels.cpp
  src/models.cpp
  src/new_plan_dialog.cpp
  src/passphrase_dialog.cpp
  src/pdf_report.cpp
  src/edit_plan_dialog.cpp
  src/plan_editor.cpp
  src/plan_checklist.cpp
  src/plan_library.cpp
  src/plan_library_dialog.cpp
  src/plan_needs.cpp
  src/plan_snapshots.cpp
  src/snapshots_dialog.cpp
  src/plan_session.cpp
  src/privacy_dialog.cpp
  src/explain_dialog.cpp
  src/references_view.cpp
  src/theme.cpp
  src/update_dialog.cpp
  src/mac_update.cpp
  src/main_window.cpp)
target_include_directories(retiretier-app-lib PUBLIC src)
target_link_libraries(retiretier-app-lib PUBLIC retiretier::core Qt6::Widgets Qt6::Concurrent Qt6::Network Qt6::PrintSupport)
# A development build finds the source tree's rules/ when nothing else is set.
target_compile_definitions(retiretier-app-lib PRIVATE RETIRETIER_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
  RETIRETIER_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/retiretier")
retiretier_set_warnings(retiretier-app-lib)
# The plan "Try an example" copies, so it works wherever the app is installed.
qt_add_resources(retiretier-app-lib examples PREFIX /examples BASE ${PROJECT_SOURCE_DIR}/docs
  FILES ${PROJECT_SOURCE_DIR}/docs/example-compare.json)
# Help, readable offline: the guide, the glossary and the docs they link to.
qt_add_resources(retiretier-app-lib help PREFIX /docs BASE ${PROJECT_SOURCE_DIR}/docs FILES
  ${PROJECT_SOURCE_DIR}/docs/guide.md
  ${PROJECT_SOURCE_DIR}/docs/glossary.md
  ${PROJECT_SOURCE_DIR}/docs/desktop.md
  ${PROJECT_SOURCE_DIR}/docs/social-security.md
  ${PROJECT_SOURCE_DIR}/docs/aca.md
  ${PROJECT_SOURCE_DIR}/docs/best-plan.md
  ${PROJECT_SOURCE_DIR}/docs/strategy-search.md
  ${PROJECT_SOURCE_DIR}/docs/stress-test.md
  ${PROJECT_SOURCE_DIR}/docs/encryption.md
  ${PROJECT_SOURCE_DIR}/docs/plan-format.md
  ${PROJECT_SOURCE_DIR}/docs/report.md
)

if(APPLE AND RETIRETIER_MACOS_BUNDLE)
  configure_file(macos/Info.plist.in ${CMAKE_CURRENT_BINARY_DIR}/Info.plist @ONLY)
  add_executable(retiretier MACOSX_BUNDLE main.cpp)
  set_target_properties(retiretier PROPERTIES
    OUTPUT_NAME "RetireTier"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist")
  target_link_libraries(retiretier PRIVATE retiretier-app-lib)
  retiretier_set_warnings(retiretier)
  install(TARGETS retiretier BUNDLE DESTINATION ".")
else()
  add_executable(retiretier main.cpp)
  target_link_libraries(retiretier PRIVATE retiretier-app-lib)
  retiretier_set_warnings(retiretier)
  install(TARGETS retiretier RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
  # The updater runs this as root through pkexec, at this fixed path
  # (kInstallHelperPath in src/update_dialog.cpp).
  install(PROGRAMS linux/install-update DESTINATION "lib/retiretier")
  install(FILES retiretier.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
  install(FILES retiretier.svg DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
endif()

if(RETIRETIER_BUILD_TESTS)
  find_package(Qt6 6.2 REQUIRED COMPONENTS Test)
  add_executable(retiretier-app-tests tests/test_app.cpp)
  add_executable(retiretier-mac-update-tests tests/test_mac_update.cpp)
  target_link_libraries(retiretier-mac-update-tests PRIVATE retiretier-app-lib Qt6::Test)
  retiretier_set_warnings(retiretier-mac-update-tests)
  add_test(NAME app:mac-update COMMAND retiretier-mac-update-tests)
  set_tests_properties(app:mac-update PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)
  target_link_libraries(retiretier-app-tests PRIVATE retiretier-app-lib Qt6::Test ${RETIRETIER_LIBSODIUM_TARGET})
  target_include_directories(retiretier-app-tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
  target_compile_definitions(retiretier-app-tests PRIVATE RETIRETIER_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    RETIRETIER_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/retiretier")
  retiretier_set_warnings(retiretier-app-tests)
  add_test(NAME app:tests COMMAND retiretier-app-tests)
  if(NOT APPLE)
    add_test(NAME app:install-update-refuses
      COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/install_update_test.sh
              ${CMAKE_CURRENT_SOURCE_DIR}/linux/install-update)
  endif()
  set_tests_properties(app:tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTEST_FUNCTION_TIMEOUT=900000" TIMEOUT 900)
endif()
