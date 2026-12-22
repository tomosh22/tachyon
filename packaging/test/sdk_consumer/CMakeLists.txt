# A customer's project: uses the installed SDK and nothing else of this repository.
cmake_minimum_required(VERSION 3.16)
project(sdk_consumer CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(TachyonSDK 0.9 REQUIRED)
add_executable(consumer_static main.cpp)
target_link_libraries(consumer_static PRIVATE tachyon::sdk)
add_executable(consumer_shared main.cpp)
target_link_libraries(consumer_shared PRIVATE tachyon::sdk_shared)
