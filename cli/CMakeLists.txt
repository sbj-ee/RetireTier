add_executable(tierline-cli main.cpp)
target_link_libraries(tierline-cli PRIVATE tierline::core)
tierline_set_warnings(tierline-cli)
