add_executable(fs_scene main.cpp sky.hpp)
target_link_libraries(fs_scene PRIVATE fs_options d3d11 d3dcompiler dxgi user32 winmm)
