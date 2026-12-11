cmake_minimum_required(VERSION 3.20)
project(ADDsBling2 CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ONNX Runtime: point ORT_ROOT at an unpacked release (include/ and lib/).
set(ORT_ROOT "" CACHE PATH "ONNX Runtime release folder")
find_path(ORT_INCLUDE onnxruntime_cxx_api.h PATHS ${ORT_ROOT}/include REQUIRED NO_DEFAULT_PATH)
find_library(ORT_LIB onnxruntime PATHS ${ORT_ROOT}/lib REQUIRED NO_DEFAULT_PATH)

add_library(bling_core STATIC core/analyzer.cpp core/imageops.cpp core/retouch.cpp core/cache.cpp)
target_include_directories(bling_core PUBLIC core ${ORT_INCLUDE})
target_link_libraries(bling_core PUBLIC ${ORT_LIB})
set_target_properties(bling_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_executable(bling_cli tools/bling_cli.cpp)
target_include_directories(bling_cli PRIVATE third_party)
target_link_libraries(bling_cli PRIVATE bling_core)
set_target_properties(bling_cli PROPERTIES BUILD_RPATH ${ORT_ROOT}/lib)

add_executable(cache_test tools/cache_test.cpp)
target_link_libraries(cache_test PRIVATE bling_core)
set_target_properties(cache_test PROPERTIES BUILD_RPATH ${ORT_ROOT}/lib)

# The Premiere / After Effects effect. Needs the After Effects SDK (free download from Adobe).
set(AE_SDK "" CACHE PATH "After Effects SDK root (the folder holding Examples/Headers)")
if(AE_SDK)
  add_subdirectory(plugin)
endif()
