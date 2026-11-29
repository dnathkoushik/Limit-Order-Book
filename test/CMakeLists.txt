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

# --- Differential test against upstream --------------------------------------
#
# replay_digest.cpp is built twice: against this fork's Book and against
# upstream's Book at the commit this fork branched from. Both replay the same
# generated streams and must produce identical digests of the book's state.
# Upstream's sources come from this repository's own history (the commit is an
# ancestor of every branch here), so nothing is downloaded, but a shallow
# clone or a source archive without .git cannot provide them.
if(LOB_DIFFERENTIAL_TEST)
  set(LOB_UPSTREAM_COMMIT af6e5349874649fe196bd6c26653d357f5a751f2)
  set(upstream_root ${CMAKE_CURRENT_BINARY_DIR}/upstream)
  set(upstream_files Book.cpp Book.hpp Limit.cpp Limit.hpp Order.cpp Order.hpp)

  find_package(Git QUIET)
  if(NOT GIT_FOUND)
    message(FATAL_ERROR "The differential test needs git to read upstream's sources. "
                        "Install git or configure with -DLOB_DIFFERENTIAL_TEST=OFF.")
  endif()
  file(MAKE_DIRECTORY ${upstream_root}/Limit_Order_Book)
  set(upstream_sources)
  foreach(f IN LISTS upstream_files)
    execute_process(
      COMMAND ${GIT_EXECUTABLE} -C ${PROJECT_SOURCE_DIR} show ${LOB_UPSTREAM_COMMIT}:Limit_Order_Book/${f}
      OUTPUT_FILE ${upstream_root}/Limit_Order_Book/${f}
      RESULT_VARIABLE rc
      ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
      message(FATAL_ERROR "Cannot read upstream's Limit_Order_Book/${f} at ${LOB_UPSTREAM_COMMIT}: ${err}"
                          "Clone with full history (actions/checkout: fetch-depth: 0) "
                          "or configure with -DLOB_DIFFERENTIAL_TEST=OFF.")
    endif()
    if(f MATCHES "\\.cpp$")
      list(APPEND upstream_sources ${upstream_root}/Limit_Order_Book/${f})
    endif()
  endforeach()

  add_executable(lob_replay_digest differential/replay_digest.cpp)
  target_link_libraries(lob_replay_digest PRIVATE LimitOrderBook_lib)

  # Upstream's directory comes first, so "Limit_Order_Book/Book.hpp" resolves
  # to upstream's header; Benchmark/Requests.hpp still comes from this tree.
  add_executable(lob_replay_digest_upstream differential/replay_digest.cpp ${upstream_sources})
  target_include_directories(lob_replay_digest_upstream PRIVATE ${upstream_root} ${PROJECT_SOURCE_DIR})

  # Stream 1: the shipped 11,000-order initial book and 1,000,000 requests.
  # Stream 2: a different seed starting from a generated book of only 2,000
  # orders, which the generator then fills back up to its working size.
  set(diff_streams "shipped|1000000|7|" "thin|300000|99|2000")
  foreach(spec IN LISTS diff_streams)
    string(REPLACE "|" ";" parts "${spec}")
    list(GET parts 0 name)
    list(GET parts 1 count)
    list(GET parts 2 seed)
    list(GET parts 3 initial)
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/differential/${name})
    file(MAKE_DIRECTORY ${dir})
    set(gen_args --orders ${count} --seed ${seed} --out-dir ${dir})
    if(initial)
      list(APPEND gen_args --initial ${initial} --centre 300)
    else()
      configure_file(${PROJECT_SOURCE_DIR}/Generate_Orders/initialOrders.txt ${dir}/initialOrders.txt COPYONLY)
    endif()

    add_test(NAME differential_generate_${name} COMMAND lob_generate ${gen_args})
    set_tests_properties(differential_generate_${name} PROPERTIES FIXTURES_SETUP lob_stream_${name})

    add_test(NAME differential_vs_upstream_${name}
      COMMAND ${CMAKE_COMMAND}
        -DFORK=$<TARGET_FILE:lob_replay_digest>
        -DUPSTREAM=$<TARGET_FILE:lob_replay_digest_upstream>
        -DINITIAL=${dir}/initialOrders.txt
        -DORDERS=${dir}/orders.txt
        -DOUT_DIR=${dir}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/differential/compare.cmake)
    set_tests_properties(differential_vs_upstream_${name} PROPERTIES FIXTURES_REQUIRED lob_stream_${name})
  endforeach()

  # The benchmark harness must run cleanly on a generated stream too.
  if(LOB_BUILD_BENCH)
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/differential/shipped)
    add_test(NAME bench_smoke
      COMMAND lob_bench --initial ${dir}/initialOrders.txt --orders ${dir}/orders.txt --runs 1)
    set_tests_properties(bench_smoke PROPERTIES FIXTURES_REQUIRED lob_stream_shipped)
  endif()
endif()
