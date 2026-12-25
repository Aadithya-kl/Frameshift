configure_file(${PROJECT_SOURCE_DIR}/include/frameshift/version.hpp.in ${PROJECT_BINARY_DIR}/include/frameshift/version.hpp @ONLY)

# Hardware-independent: builds and is tested anywhere.
add_library(fs_core STATIC core/stats.cpp core/tracker.cpp core/predictor.cpp core/policy.cpp core/simulator.cpp core/config.cpp)
target_include_directories(fs_core PUBLIC ${PROJECT_SOURCE_DIR}/include ${PROJECT_BINARY_DIR}/include)
target_link_libraries(fs_core PRIVATE fs_options)

if(WIN32)
  add_library(fs_platform STATIC platform/windows.cpp platform/monitor.cpp platform/runtime.cpp platform/channel.cpp)
  target_link_libraries(fs_platform PUBLIC fs_core gdi32 dxgi user32 PRIVATE fs_options)
endif()

if(FRAMESHIFT_CUDA)
  enable_language(CUDA)
  find_package(CUDAToolkit REQUIRED)
  include(FetchContent)
  # Sources only: SOURCE_SUBDIR names a directory without a CMakeLists.txt, so the
  # project's own targets and tests are not added to this build.
  FetchContent_Declare(tinyinfer
    GIT_REPOSITORY https://github.com/Aadithya-kl/tinyinfer.git
    GIT_TAG 6487a272243c641d2254d2d278b22f70be363a7a
    SOURCE_SUBDIR include)
  FetchContent_MakeAvailable(tinyinfer)
  set(T ${tinyinfer_SOURCE_DIR})
  add_library(fs_tinyinfer STATIC ${T}/src/model_file.cpp ${T}/src/tokenizer.cpp ${T}/src/sampler.cpp ${T}/src/quant.cpp
    ${T}/src/cuda/kernels.cu ${T}/src/cuda/gpu_engine.cu)
  target_include_directories(fs_tinyinfer SYSTEM PUBLIC ${T}/include ${T}/src/cuda)
  target_compile_definitions(fs_tinyinfer PUBLIC TINF_WITH_CUDA=1 PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
  target_compile_options(fs_tinyinfer PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8 /EHsc>)
  target_link_libraries(fs_tinyinfer PUBLIC CUDA::cudart_static)

  add_library(fs_inference STATIC inference/compute_backend.cu inference/language_backend.cu)
  target_compile_features(fs_inference PRIVATE cuda_std_20)
  target_link_libraries(fs_inference PUBLIC fs_platform PRIVATE fs_tinyinfer)
endif()
