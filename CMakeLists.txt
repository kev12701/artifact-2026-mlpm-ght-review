cmake_minimum_required(VERSION 3.16)
project(multiple_layer_pattern_matching LANGUAGES C CXX)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# 设置C++标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MLPM_ENABLE_NATIVE_OPTIMIZATIONS "Enable CPU-specific -march=native optimizations" ON)
option(MLPM_ENABLE_IPO "Enable interprocedural optimization / LTO when supported" ON)


# 包含目录
include_directories(src 3rd_party/gdstk/include)


file(GLOB_RECURSE GDSTK_SOURCES CONFIGURE_DEPENDS "3rd_party/gdstk/src/*.cpp")
file(GLOB_RECURSE SRC_SOURCES CONFIGURE_DEPENDS "src/*.cpp")
find_package(Qhull REQUIRED)
find_package(yaml-cpp REQUIRED)

# 添加可执行文件
add_executable(pattern_matching
    ${SRC_SOURCES}
    ${GDSTK_SOURCES}
)
find_package(absl REQUIRED)
find_package(OpenMP REQUIRED)
target_compile_options(pattern_matching PRIVATE
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:RelWithDebInfo>:-O3>
)
if(MLPM_ENABLE_NATIVE_OPTIMIZATIONS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(pattern_matching PRIVATE
        $<$<CONFIG:Release>:-march=native>
        $<$<CONFIG:RelWithDebInfo>:-march=native>
    )
endif()

if(MLPM_ENABLE_IPO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT MLPM_IPO_SUPPORTED OUTPUT MLPM_IPO_ERROR)
    if(MLPM_IPO_SUPPORTED)
        set_property(TARGET pattern_matching PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        set_property(TARGET pattern_matching PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
    else()
        message(STATUS "IPO/LTO not enabled: ${MLPM_IPO_ERROR}")
    endif()
endif()

# 链接CUDA库
target_link_libraries(pattern_matching PRIVATE   OpenMP::OpenMP_CXX
    absl::flat_hash_map
    absl::hash
    absl::raw_hash_set
    absl::city
    absl::wyhash
    absl::hashtablez_sampler
    absl::raw_logging_internal
    yaml-cpp
    qhull_r
    m
    z
)
