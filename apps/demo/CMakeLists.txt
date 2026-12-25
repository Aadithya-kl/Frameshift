add_executable(fs_demo main.cpp)
target_include_directories(fs_demo PRIVATE ${PROJECT_SOURCE_DIR}/apps/scene)
target_link_libraries(fs_demo PRIVATE fs_ui fs_options)
