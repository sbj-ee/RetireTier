# Qt 6 Widgets desktop app. Qt 6.2 is the oldest supported (Ubuntu 22.04).
find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Concurrent)

set(CMAKE_AUTOMOC ON)

add_library(retiretier-app-lib STATIC
  src/annotated_charts.cpp
  src/chart.cpp
  src/format.cpp
  src/models.cpp
  src/passphrase_dialog.cpp
  src/plan_editor.cpp
  src/plan_session.cpp
  src/privacy_dialog.cpp
  src/explain_dialog.cpp
  src/references_view.cpp
  src/main_window.cpp)
target_include_directories(retiretier-app-lib PUBLIC src)
target_link_libraries(retiretier-app-lib PUBLIC retiretier::core Qt6::Widgets Qt6::Concurrent)
# A development build finds the source tree's rules/ when nothing else is set.
target_compile_definitions(retiretier-app-lib PRIVATE RETIRETIER_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
  RETIRETIER_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/retiretier")
retiretier_set_warnings(retiretier-app-lib)

add_executable(retiretier main.cpp)
target_link_libraries(retiretier PRIVATE retiretier-app-lib)
retiretier_set_warnings(retiretier)

install(TARGETS retiretier RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES retiretier.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES retiretier.svg DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")

if(RETIRETIER_BUILD_TESTS)
  find_package(Qt6 6.2 REQUIRED COMPONENTS Test)
  add_executable(retiretier-app-tests tests/test_app.cpp)
  target_link_libraries(retiretier-app-tests PRIVATE retiretier-app-lib Qt6::Test)
  target_compile_definitions(retiretier-app-tests PRIVATE RETIRETIER_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    RETIRETIER_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/retiretier")
  retiretier_set_warnings(retiretier-app-tests)
  add_test(NAME app:tests COMMAND retiretier-app-tests)
  set_tests_properties(app:tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)
endif()
