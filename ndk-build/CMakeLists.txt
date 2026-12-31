cmake_minimum_required(VERSION 3.20)
project(mobilecad)

message(STATUS "CMAKE_SYSROOT=${CMAKE_SYSROOT}")
message(STATUS "NDK_ROOT=${NDK_ROOT}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Compiler warnings
add_compile_options(-Wall -Wextra -Wpedantic)

# Debug builds are still optimised: geometry rebuilds (ours and Manifold's, added below) run on every
# edit step and are several times slower at -O0. Symbols (-g) and asserts stay on.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_options(-O2)
endif()

# ----------------------------------------------------------------------
# NDK paths from toolchain or environment
# ----------------------------------------------------------------------
if(NOT DEFINED NDK_ROOT)
    if(DEFINED ANDROID_NDK)
        set(NDK_ROOT "${ANDROID_NDK}")
    elseif(DEFINED ENV{ANDROID_NDK_HOME})
        set(NDK_ROOT "$ENV{ANDROID_NDK_HOME}")
    elseif(DEFINED ENV{ANDROID_NDK_ROOT})
        set(NDK_ROOT "$ENV{ANDROID_NDK_ROOT}")
    else()
        message(FATAL_ERROR "NDK_ROOT not set by toolchain file or environment")
    endif()
endif()

# API-level library directory (matches target triple aarch64-linux-android34)
set(NDK_LIB_DIR "${NDK_ROOT}/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/34")
message(STATUS "NDK_LIB_DIR=${NDK_LIB_DIR}")

# Locate Clang resource library directory
file(GLOB CLANG_VERSION_DIRS "${NDK_ROOT}/toolchains/llvm/prebuilt/linux-x86_64/lib/clang/*")
if(CLANG_VERSION_DIRS)
    list(GET CLANG_VERSION_DIRS 0 CLANG_DIR)
else()
    set(CLANG_DIR "${NDK_ROOT}/toolchains/llvm/prebuilt/linux-x86_64/lib/clang/17")
endif()
message(STATUS "CLANG_DIR=${CLANG_DIR}")

# ----------------------------------------------------------------------
# Prepare isolated vk_video headers (avoid duplicate Vulkan C++ binding)
# The NDK's vulkan_core.h includes vk_video headers. The NDK's copy is incomplete.
# Use the full set from include/vk_video (or Slang build deps fallback).
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../include/vk_video")
    set(VULKAN_VIDEO_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../include/vk_video")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../external/slang/build/_deps/vulkan_headers-src/include/vk_video")
    set(VULKAN_VIDEO_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../external/slang/build/_deps/vulkan_headers-src/include/vk_video")
else()
    message(FATAL_ERROR "vk_video headers not found at include/vk_video or external/slang")
endif()
set(VULKAN_VIDEO_DST "${CMAKE_BINARY_DIR}/include")
file(MAKE_DIRECTORY "${VULKAN_VIDEO_DST}")
file(COPY "${VULKAN_VIDEO_SRC}" DESTINATION "${VULKAN_VIDEO_DST}")
message(STATUS "Copied vk_video headers from ${VULKAN_VIDEO_SRC} to ${VULKAN_VIDEO_DST}/vk_video")

# ----------------------------------------------------------------------
# Find system libraries (android, log, vulkan) from NDK
# ----------------------------------------------------------------------
find_library(android-lib android PATHS "${NDK_LIB_DIR}" NO_DEFAULT_PATH)
find_library(log-lib     log    PATHS "${NDK_LIB_DIR}" NO_DEFAULT_PATH)

# Vulkan: provide hint for library location, then find package (for imported target)
set(Vulkan_LIBRARY "${NDK_LIB_DIR}/libvulkan.so" CACHE FILEPATH "Path to Vulkan library")
message(STATUS "Vulkan_LIBRARY hint set to: ${Vulkan_LIBRARY}")
if(NOT EXISTS "${Vulkan_LIBRARY}")
    message(WARNING "Vulkan library NOT found at: ${Vulkan_LIBRARY}")
endif()
find_package(Vulkan REQUIRED)
message(STATUS "Vulkan found: ${Vulkan_FOUND}, library: ${Vulkan_LIBRARY}")

# ----------------------------------------------------------------------
# Build android_native_app_glue from NDK source
# ----------------------------------------------------------------------
set(ANDROID_NATIVE_APP_GLUE_SRC "${NDK_ROOT}/sources/android/native_app_glue/android_native_app_glue.c")
add_library(android_native_app_glue STATIC ${ANDROID_NATIVE_APP_GLUE_SRC})
target_include_directories(android_native_app_glue PUBLIC "${NDK_ROOT}/sources/android/native_app_glue")

# ----------------------------------------------------------------------
# Manifold 3D CSG library
# ----------------------------------------------------------------------
set(MANIFOLD_PAR OFF CACHE BOOL "" FORCE)
set(MANIFOLD_TEST OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PYBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_JSBIND OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../external/manifold manifold EXCLUDE_FROM_ALL)

# ----------------------------------------------------------------------
# Shared library (loaded by com.mobilecad.MainActivity, a NativeActivity)
# ----------------------------------------------------------------------
set(SOURCES
    ../src/main.cpp
    ../src/platform/AndroidInsets.cpp
    ../src/platform/FilePicker.cpp
    ../src/platform/WebPage.cpp
    ../src/platform/TouchRouter.cpp
    ../src/app/CADApp.cpp
    ../src/app/CADAppRender.cpp
    ../src/app/CADAppScene.cpp
    ../src/app/CADAppTools.cpp
    ../src/geometry/ModelOps.cpp
    ../src/scene/PartBuilder.cpp
    ../src/app/CADAppIO.cpp
    ../src/app/CADAppExport.cpp
    ../src/app/CADAppInput.cpp
    ../src/app/CADAppView.cpp
    ../src/scene/BimRules.cpp
    ../src/ui/UiWidgets.cpp
    ../src/ui/UiControls.cpp
    ../src/ui/UiStyle.cpp
    ../src/ui/Popups.cpp
    ../src/ui/PopupImport.cpp
    ../src/ui/Overlays.cpp
    ../src/ui/PanelHelp.cpp
    ../src/ui/TabParts.cpp
    ../src/ui/TabAdd.cpp
    ../src/ui/TabEdit.cpp
    ../src/ui/TabView.cpp
    ../src/ui/TabFile.cpp
    ../src/ui/Shell.cpp
    ../src/ui/ModeBar.cpp
    ../src/ui/PanelBim.cpp
    ../src/ui/PanelShape.cpp
    ../src/ui/PanelTools.cpp
    ../src/rendering/VulkanContext.cpp
    ../src/rendering/Swapchain.cpp
    ../src/rendering/Pipeline.cpp
    ../src/rendering/MeshBuffer.cpp
    ../external/imgui/imgui.cpp
    ../external/imgui/imgui_draw.cpp
    ../external/imgui/imgui_tables.cpp
    ../external/imgui/imgui_widgets.cpp
    ../external/imgui/backends/imgui_impl_android.cpp
    ../external/imgui/backends/imgui_impl_vulkan.cpp
)

# Test builds only: writes the labels and places of the controls on screen to a file, so that phone
# tests can tap controls by name (tests/ui_probe.cpp)
option(MOBILECAD_UI_PROBE "Let test scripts find controls by name" OFF)
if(MOBILECAD_UI_PROBE)
    list(APPEND SOURCES ../tests/ui_probe.cpp)
    add_compile_definitions(IMGUI_ENABLE_TEST_ENGINE)
endif()

add_library(mobilecad SHARED ${SOURCES})

# The version shown in Help comes from scripts/version.env, like the APK's
set(VERSION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/version.env")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${VERSION_FILE}")
file(STRINGS "${VERSION_FILE}" VERSION_LINE REGEX "^VERSION_NAME=")
string(REPLACE "VERSION_NAME=" "" MOBILECAD_VERSION "${VERSION_LINE}")
set_source_files_properties(../src/ui/PanelHelp.cpp PROPERTIES
    COMPILE_DEFINITIONS "MOBILECAD_VERSION=\"${MOBILECAD_VERSION}\"")

# Include directories: source tree first
target_include_directories(mobilecad PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../external/imgui
    ${CMAKE_CURRENT_SOURCE_DIR}/../external/imgui/backends
    ${CMAKE_CURRENT_SOURCE_DIR}/../external/manifold/include
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../external/vulkan-headers/include")
    target_include_directories(mobilecad PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../external/vulkan-headers/include")
endif()


# Then add Vulkan include paths with explicit ordering:
# 1) NDK sysroot's C++ bindings (must come first)
# 2) isolated vk_video headers (afterwards)
target_compile_options(mobilecad PRIVATE
    "-I${CMAKE_SYSROOT}/usr/include"
    "-I${VULKAN_VIDEO_DST}"
)

target_link_libraries(mobilecad PRIVATE
    ${android-lib}
    ${log-lib}
    "-Wl,--whole-archive" android_native_app_glue "-Wl,--no-whole-archive"
    Vulkan::Vulkan
    manifold
)

# Use compiler-rt and libunwind instead of libgcc, and point to NDK's clang resource libs
target_link_options(mobilecad PRIVATE
    "-Wl,-z,max-page-size=16384"
    "-rtlib=compiler-rt"
    "-unwindlib=libunwind"
    "-resource-dir=${CLANG_DIR}"
    "-L${CLANG_DIR}/lib/linux"
    "-L${CLANG_DIR}/lib/linux/aarch64"
    "-L${CMAKE_SYSROOT}/usr/lib/aarch64-linux-android/34"
    "-L${CMAKE_SYSROOT}/usr/lib/aarch64-linux-android"
)
