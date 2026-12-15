add_executable(retiretier-cli main.cpp)
target_link_libraries(retiretier-cli PRIVATE retiretier::core)
retiretier_set_warnings(retiretier-cli)
