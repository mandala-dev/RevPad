cmake_minimum_required(VERSION 3.15)
project(RevPadReview LANGUAGES CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

add_library(ReviewScanner STATIC ProjectTools.cpp Scanner.cpp ScannerWin.cpp "${CPPCHECK_SOURCE}/externals/tinyxml2/tinyxml2.cpp")
target_include_directories(ReviewScanner PUBLIC . PRIVATE "${CPPCHECK_SOURCE}/externals/tinyxml2")
target_link_libraries(ReviewScanner PUBLIC ole32 bcrypt)

add_executable(RevPadReview WIN32 ReviewWindow.cpp Review.rc)
target_link_libraries(RevPadReview PRIVATE ReviewScanner comctl32 shell32 uxtheme)

add_executable(ReviewRegression EXCLUDE_FROM_ALL ../../tools/fixtures/ReviewRegression.cpp)
target_link_libraries(ReviewRegression PRIVATE ReviewScanner)
