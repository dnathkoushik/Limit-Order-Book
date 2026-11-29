cmake_minimum_required(VERSION 3.20)

project(LimitOrderBook VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LOB_BUILD_TESTS "Build the GoogleTest unit tests" ON)
option(LOB_BUILD_BENCH "Build the latency benchmark harness" ON)
option(LOB_DIFFERENTIAL_TEST "Replay generated streams through this book and upstream's and compare their state" ON)
option(LOB_SANITIZE "Build everything with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

# Applied before any target is defined, so GoogleTest is instrumented too.
# ObjectPool poisons its free slots when ASan is on (see ObjectPool.hpp).
if(LOB_SANITIZE)
  if(MSVC)
    message(FATAL_ERROR "LOB_SANITIZE is set up for GCC and Clang only")
  endif()
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

set(Headers
    Benchmark/Requests.hpp
    Limit_Order_Book/Book.hpp
    Limit_Order_Book/Limit.hpp
    Limit_Order_Book/Order.hpp
    Limit_Order_Book/FlatHashMap.hpp
    Limit_Order_Book/ObjectPool.hpp
    Process_Orders/OrderPipeline.hpp
    Generate_Orders/GenerateOrders.hpp
)
set(Sources
    Limit_Order_Book/Book.cpp
    Limit_Order_Book/Limit.cpp
    Limit_Order_Book/Order.cpp
    Process_Orders/OrderPipeline.cpp
    Generate_Orders/GenerateOrders.cpp
)

# Core library: the order book, the file-driven pipeline and the data generator.
add_library(${PROJECT_NAME}_lib STATIC ${Sources} ${Headers})
target_include_directories(${PROJECT_NAME}_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# Original driver: replays initialOrders.txt then Orders.txt from the working directory.
add_executable(${PROJECT_NAME} main.cpp)
target_link_libraries(${PROJECT_NAME} PRIVATE ${PROJECT_NAME}_lib)

# Reproducible test-data generator.
add_executable(lob_generate Generate_Orders/generate_main.cpp)
target_link_libraries(lob_generate PRIVATE ${PROJECT_NAME}_lib)

# Latency / throughput harness (see Benchmark/README.md).
if(LOB_BUILD_BENCH)
  add_executable(lob_bench Benchmark/bench.cpp)
  target_link_libraries(lob_bench PRIVATE ${PROJECT_NAME}_lib)
endif()

# Unit tests. GoogleTest is fetched at configure time, so no vendored copy is needed.
if(LOB_BUILD_TESTS)
  include(FetchContent)
  FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
  )
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)

  enable_testing()
  add_subdirectory(test)
endif()
