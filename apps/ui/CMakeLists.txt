include(FetchContent)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG 1ddd7ee13d12cf2663ca175141e38398fab39711 SOURCE_SUBDIR none)  # v1.93.1
FetchContent_Declare(implot GIT_REPOSITORY https://github.com/epezent/implot.git
  GIT_TAG 819f200639455a58b6b3d4156b70e4271aeb2d00 SOURCE_SUBDIR none)  # v1.1
FetchContent_MakeAvailable(imgui implot)
add_library(fs_imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp ${implot_SOURCE_DIR}/implot.cpp ${implot_SOURCE_DIR}/implot_items.cpp)
target_include_directories(fs_imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${implot_SOURCE_DIR})
target_compile_options(fs_imgui PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/EHsc /utf-8>)
target_link_libraries(fs_imgui PUBLIC d3d11 d3dcompiler dxgi dwmapi)

add_library(fs_ui STATIC window.cpp panels.cpp)
target_include_directories(fs_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(fs_ui PUBLIC fs_imgui fs_platform PRIVATE fs_options)
