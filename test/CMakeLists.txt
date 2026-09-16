cmake_minimum_required(VERSION 3.20)

set(This LimitOrderBookTests)

set(Sources
    LimitOrderBookTests.cpp
    ExampleOrdersTests.cpp
    ObjectPoolTests.cpp
    FlatHashMapTests.cpp
)

add_executable(${This} ${Sources})
target_link_libraries(${This} PUBLIC
    GTest::gtest_main
    LimitOrderBook_lib
)

add_test(
    NAME ${This}
    COMMAND ${This}
)
