# Qt 6 Widgets desktop shell. Placeholder in 0.1.0: the engine comes first.
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)
qt_standard_project_setup()
qt_add_executable(retiretier main.cpp)
target_link_libraries(retiretier PRIVATE retiretier::core Qt6::Widgets)
