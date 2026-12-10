# HolicFX - a StreamFX fork (GPLv2 or later) reduced to the video filters, built for OBS 33.
# Original StreamFX CMake file: CMakeLists.streamfx-original.txt
cmake_minimum_required(VERSION 3.26)
project(HolicFX VERSION 0.9.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(OBS_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third-party/obs-studio" CACHE PATH "OBS Studio source")
set(OBS_BUILD_DIR "${OBS_SOURCE_DIR}/build_x64" CACHE PATH "libobs build folder")
set(HOLICFX_COMPONENTS blur color-grade dynamic-mask mirror reaction sdf-effects shader transform)

# --- libobs (built from OBS_SOURCE_DIR) ---
add_library(OBS::libobs SHARED IMPORTED)
set_target_properties(OBS::libobs PROPERTIES
	IMPORTED_IMPLIB "${OBS_BUILD_DIR}/libobs/RelWithDebInfo/obs.lib"
	IMPORTED_LOCATION "${OBS_BUILD_DIR}/libobs/RelWithDebInfo/obs.dll"
	INTERFACE_INCLUDE_DIRECTORIES "${OBS_SOURCE_DIR}/libobs;${OBS_BUILD_DIR}/config"
)

# --- generated headers ---
set(D_PLATFORM_OS "windows")
set(D_PLATFORM_WINDOWS 1)
set(D_PLATFORM_INSTR "x86")
set(D_PLATFORM_INSTR_X86 ON)
set(D_PLATFORM_BITS 64)
set(D_PLATFORM_BITS_PTR 64)
set(PROJECT_VERSION_TWEAK 0)
set(_VERSION_PRERELEASE "")
set(_VERSION_BUILD "0")
set(_VERSION_THIN "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}")
set(PROJECT_AUTHORS "opeeh (based on StreamFX by Xaymar)")
set(PROJECT_TITLE "HolicFX")
set(PROJECT_DESCRIPTION "Video filters for OBS Studio (a StreamFX fork).")
configure_file(templates/config.hpp.in "${PROJECT_BINARY_DIR}/generated/config.hpp")
configure_file(templates/version.hpp.in "${PROJECT_BINARY_DIR}/generated/version.hpp")
configure_file(templates/module.cpp.in "${PROJECT_BINARY_DIR}/generated/module.cpp")

# --- sources ---
file(GLOB_RECURSE HOLICFX_CORE CONFIGURE_DEPENDS
	"source/*.cpp" "source/*.hpp")
list(FILTER HOLICFX_CORE EXCLUDE REGEX "/source/ui/")
list(FILTER HOLICFX_CORE EXCLUDE REGEX "/source/obs/browser/")
list(FILTER HOLICFX_CORE EXCLUDE REGEX "/source/updater\.(c|h)pp$")
list(FILTER HOLICFX_CORE EXCLUDE REGEX "/source/util/util-curl\.(c|h)pp$")
list(FILTER HOLICFX_CORE EXCLUDE REGEX "/source/obs/obs-encoder-factory\.(c|h)pp$")

set(HOLICFX_COMPONENT_SOURCES "")
set(HOLICFX_COMPONENT_INCLUDES "")
foreach(c ${HOLICFX_COMPONENTS})
	file(GLOB_RECURSE _s CONFIGURE_DEPENDS "components/${c}/source/*.cpp" "components/${c}/source/*.hpp")
	list(APPEND HOLICFX_COMPONENT_SOURCES ${_s})
	list(APPEND HOLICFX_COMPONENT_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/components/${c}/source")
endforeach()

add_library(holicfx MODULE
	${HOLICFX_CORE}
	${HOLICFX_COMPONENT_SOURCES}
	"${PROJECT_BINARY_DIR}/generated/module.cpp"
	third-party/khronos/glad/src/gl.c
	third-party/khronos/glad/src/wgl.c
)
set_target_properties(holicfx PROPERTIES PREFIX "" OUTPUT_NAME "holicfx")
target_include_directories(holicfx PRIVATE
	source
	${HOLICFX_COMPONENT_INCLUDES}
	"${PROJECT_BINARY_DIR}/generated"
	third-party/nlohmann-json/single_include
	third-party/khronos/glad/include
)
target_link_libraries(holicfx PRIVATE OBS::libobs opengl32)
target_compile_definitions(holicfx PRIVATE
	__STDC_WANT_LIB_EXT1__=1 _CRT_SECURE_NO_WARNINGS _ENABLE_EXTENDED_ALIGNED_STORAGE
	NOMINMAX NOINOUT WIN32_LEAN_AND_MEAN
)
target_compile_options(holicfx PRIVATE /utf-8 /MP /W3)
# Record only the PDB file name in the DLL, not the build machine's folder (debuggers still find it next to the DLL).
target_link_options(holicfx PRIVATE "/PDBALTPATH:holicfx.pdb")

# --- install layout: dist/obs-plugins/64bit + dist/data/obs-plugins/holicfx ---
set(HOLICFX_DIST "${PROJECT_BINARY_DIR}/dist")
add_custom_command(TARGET holicfx POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory "${HOLICFX_DIST}/obs-plugins/64bit"
	COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:holicfx>" "${HOLICFX_DIST}/obs-plugins/64bit/"
	COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data" "${HOLICFX_DIST}/data/obs-plugins/holicfx"
)

# --- headless load test (test/load-test.cpp) ---
add_executable(holicfx-test test/load-test.cpp)
target_link_libraries(holicfx-test PRIVATE OBS::libobs)
target_compile_definitions(holicfx-test PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)

# --- GPU cost benchmark (test/benchmark.cpp) ---
add_executable(holicfx-benchmark test/benchmark.cpp)
target_link_libraries(holicfx-benchmark PRIVATE OBS::libobs dxgi d3d11)
target_compile_definitions(holicfx-benchmark PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN)
target_compile_options(holicfx-benchmark PRIVATE /utf-8)

# --- filter output verification (test/verify-filters.cpp) ---
add_executable(holicfx-verify test/verify-filters.cpp)
target_link_libraries(holicfx-verify PRIVATE OBS::libobs)
target_compile_definitions(holicfx-verify PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN)
target_compile_options(holicfx-verify PRIVATE /utf-8)

# --- long-running stability soak (test/soak.cpp) ---
add_executable(holicfx-soak test/soak.cpp)
target_link_libraries(holicfx-soak PRIVATE OBS::libobs dxgi d3d11)
target_compile_definitions(holicfx-soak PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN)
target_compile_options(holicfx-soak PRIVATE /utf-8)

# --- README demo images (test/showcase.cpp, docs/images/make-images.py) ---
add_executable(holicfx-showcase test/showcase.cpp)
target_link_libraries(holicfx-showcase PRIVATE OBS::libobs)
target_compile_definitions(holicfx-showcase PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN)
target_compile_options(holicfx-showcase PRIVATE /utf-8)
