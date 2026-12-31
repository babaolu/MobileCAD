# Laptop tests (x86_64 or any desktop): geometry and file formats, without Android or Vulkan drivers
cmake_minimum_required(VERSION 3.20)
project(MobileCADTests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()


set(MANIFOLD_CROSS_SECTION OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PAR OFF CACHE BOOL "" FORCE)
set(MANIFOLD_TEST OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CBIND OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(../external/manifold manifold EXCLUDE_FROM_ALL)

add_library(model_ops STATIC ../src/geometry/ModelOps.cpp)
target_include_directories(model_ops PUBLIC ../src)
target_link_libraries(model_ops PUBLIC manifold)
target_compile_options(model_ops PRIVATE -Wall -Wextra -Wpedantic)

# Parts and file formats; stubs/ stands in for the Android log and the Vulkan buffers
add_library(parts STATIC ../src/scene/PartBuilder.cpp ../src/scene/BimRules.cpp stubs/stubs.cpp)
target_include_directories(parts PUBLIC stubs ../external/vulkan-headers/include
                                        ../external/vulkan-headers)
target_link_libraries(parts PUBLIC model_ops)
target_compile_options(parts PRIVATE -Wall -Wextra -Wpedantic)

enable_testing()
add_executable(test_model_ops test_model_ops.cpp)
target_link_libraries(test_model_ops PRIVATE model_ops)
target_compile_options(test_model_ops PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME model_ops COMMAND test_model_ops)
add_test(NAME model_ops_walls COMMAND test_model_ops walls)
foreach(seed RANGE 1 5)
    add_test(NAME model_ops_random_${seed} COMMAND test_model_ops random 1000 ${seed})
endforeach()

add_executable(test_files test_files.cpp)
target_link_libraries(test_files PRIVATE parts)
target_compile_options(test_files PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME files COMMAND test_files)

add_executable(test_objects test_objects.cpp)
target_link_libraries(test_objects PRIVATE parts)
target_compile_options(test_objects PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME objects COMMAND test_objects)

add_executable(test_view test_view.cpp)
target_include_directories(test_view PRIVATE ../src)
target_compile_options(test_view PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME view COMMAND test_view)
