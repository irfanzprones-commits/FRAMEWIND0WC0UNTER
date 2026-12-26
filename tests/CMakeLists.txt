# Standalone build of the Geode-free tests:  cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
# (tests/run_all.sh does the same with only a compiler.) The core depends on the analysis library, so both are compiled in.
cmake_minimum_required(VERSION 3.21)
project(GDFWRTests CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../src)
file(GLOB CORE ${SRC}/core/*.cpp)
file(GLOB ANALYSIS ${SRC}/analysis/*.cpp)

add_executable(gdfwr_core_tests test_core.cpp ${CORE} ${ANALYSIS})
target_include_directories(gdfwr_core_tests PRIVATE ${SRC})
add_test(NAME core COMMAND gdfwr_core_tests)

add_executable(gdfwr_view_tests test_view.cpp ${CORE} ${ANALYSIS})
target_include_directories(gdfwr_view_tests PRIVATE ${SRC} ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME view COMMAND gdfwr_view_tests)

<<<<<<< HEAD
add_executable(gdfwr_edit_tests test_edit.cpp ${CORE} ${ANALYSIS})
target_include_directories(gdfwr_edit_tests PRIVATE ${SRC} ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME edit COMMAND gdfwr_edit_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..)

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
file(GLOB ANALYSIS_TESTS ${CMAKE_CURRENT_SOURCE_DIR}/test_analysis_*.cpp)
add_executable(gdfwr_analysis_tests ${ANALYSIS_TESTS} ${ANALYSIS} ${SRC}/core/Util.cpp)
target_include_directories(gdfwr_analysis_tests PRIVATE ${SRC} ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME analysis COMMAND gdfwr_analysis_tests)
