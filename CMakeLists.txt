cmake_minimum_required(VERSION 3.20)
project(CampusRoute VERSION 0.1.0 LANGUAGES C CXX)

add_library(campusroute_warnings INTERFACE)
if(MSVC)
    target_compile_options(campusroute_warnings INTERFACE /W4 /permissive-)
else()
    target_compile_options(campusroute_warnings INTERFACE -Wall -Wextra -Wpedantic)
endif()

add_library(campusroute_core src/project_info.cpp)
target_include_directories(campusroute_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(campusroute_core PUBLIC cxx_std_20)
set_target_properties(campusroute_core PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(campusroute_core PRIVATE campusroute_warnings)

# The graph library uses C++23: std::expected for build results, std::to_underlying,
# std::formattable and the C++20/23 ranges and concepts the public headers rely on.
add_library(campusroute_graph
    src/graph/builder.cpp
    src/graph/graph.cpp
    src/graph/validation.cpp)
target_include_directories(campusroute_graph PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(campusroute_graph PUBLIC cxx_std_23)
target_link_libraries(campusroute_graph PUBLIC campusroute_core PRIVATE campusroute_warnings)
set_target_properties(campusroute_graph PROPERTIES CXX_EXTENSIONS OFF)

# Vendored SQLite amalgamation (public domain). Keeping the C source in the
# build makes the storage layer self-contained on every generator.
add_library(campusroute_sqlite STATIC third_party/sqlite/sqlite3.c)
target_include_directories(campusroute_sqlite PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite>)
target_compile_definitions(campusroute_sqlite PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_OMIT_LOAD_EXTENSION
    SQLITE_DQS=0)
if(MSVC)
    target_compile_options(campusroute_sqlite PRIVATE /w)
else()
    target_compile_options(campusroute_sqlite PRIVATE -w)
endif()

# SQLite is linked directly; no SQLite development package is required.
add_library(campusroute_storage
    src/storage/dataset.cpp
    src/storage/error.cpp
    src/storage/sqlite.cpp)
target_include_directories(campusroute_storage PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(campusroute_storage PUBLIC cxx_std_23)
target_link_libraries(campusroute_storage PUBLIC campusroute_graph PRIVATE campusroute_sqlite campusroute_warnings)
set_target_properties(campusroute_storage PROPERTIES CXX_EXTENSIONS OFF)

# Routing sits above the graph and below the CLI. Dijkstra and A* are header
# templates; the library target holds the cost model and id-based convenience API.
add_library(campusroute_routing
    src/routing/cost.cpp
    src/routing/route.cpp)
target_include_directories(campusroute_routing PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(campusroute_routing PUBLIC cxx_std_23)
target_link_libraries(campusroute_routing PUBLIC campusroute_graph PRIVATE campusroute_warnings)
set_target_properties(campusroute_routing PROPERTIES CXX_EXTENSIONS OFF)

add_executable(campusroute apps/cli/main.cpp)
target_link_libraries(campusroute PRIVATE campusroute_core campusroute_graph campusroute_storage campusroute_routing)
set_target_properties(campusroute PROPERTIES CXX_EXTENSIONS OFF)

enable_testing()

add_executable(campusroute_graph_tests
    tests/graph_tests.cpp
    tests/test_main.cpp)
target_include_directories(campusroute_graph_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
target_link_libraries(campusroute_graph_tests PRIVATE campusroute_graph campusroute_warnings)
set_target_properties(campusroute_graph_tests PROPERTIES CXX_EXTENSIONS OFF)
add_test(NAME campusroute.graph COMMAND campusroute_graph_tests)

add_executable(campusroute_storage_tests
    tests/storage_tests.cpp
    tests/test_main.cpp)
target_include_directories(campusroute_storage_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
target_link_libraries(campusroute_storage_tests PRIVATE campusroute_storage campusroute_warnings)
target_compile_definitions(campusroute_storage_tests PRIVATE
    CAMPUSROUTE_SCHEMA_FILE="${CMAKE_CURRENT_SOURCE_DIR}/db/schema.sql"
    CAMPUSROUTE_TEST_TEMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
set(CAMPUSROUTE_TEST_DATABASE_CANDIDATE
    "${CMAKE_CURRENT_SOURCE_DIR}/data/processed/morningside-v1/campusroute.sqlite")
if(NOT EXISTS "${CAMPUSROUTE_TEST_DATABASE_CANDIDATE}")
    set(CAMPUSROUTE_TEST_DATABASE_CANDIDATE
        "${CMAKE_CURRENT_SOURCE_DIR}/.cache/report-build/campusroute.sqlite")
endif()
if(EXISTS "${CAMPUSROUTE_TEST_DATABASE_CANDIDATE}")
    target_compile_definitions(campusroute_storage_tests PRIVATE
        CAMPUSROUTE_TEST_DATABASE="${CAMPUSROUTE_TEST_DATABASE_CANDIDATE}")
endif()
set_target_properties(campusroute_storage_tests PROPERTIES CXX_EXTENSIONS OFF)
add_test(NAME campusroute.storage COMMAND campusroute_storage_tests)

add_executable(campusroute_routing_tests
    tests/routing_tests.cpp
    tests/test_main.cpp)
target_include_directories(campusroute_routing_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
target_link_libraries(campusroute_routing_tests PRIVATE campusroute_routing campusroute_warnings)
set_target_properties(campusroute_routing_tests PROPERTIES CXX_EXTENSIONS OFF)
add_test(NAME campusroute.routing COMMAND campusroute_routing_tests)

# Local HTTP server for the web front end. The request handlers (api.cpp,
# json.cpp) do not depend on cpp-httplib, so the tests link them directly.
find_package(Threads REQUIRED)

# Vendored cpp-httplib (MIT), header-only, built without TLS. SYSTEM keeps its
# warnings out of our -Wall -Wextra -Wpedantic / /W4 output.
add_library(campusroute_httplib INTERFACE)
target_include_directories(campusroute_httplib SYSTEM INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party/httplib>)
target_link_libraries(campusroute_httplib INTERFACE Threads::Threads)
if(WIN32)
    target_link_libraries(campusroute_httplib INTERFACE ws2_32)
    # Keep <windows.h> from defining min/max macros and pulling in rarely
    # used headers; cpp-httplib needs Windows 10 APIs.
    target_compile_definitions(campusroute_httplib INTERFACE
        NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
endif()

add_library(campusroute_server_api STATIC
    apps/server/api.cpp
    apps/server/json.cpp)
target_include_directories(campusroute_server_api PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/apps/server>)
target_compile_features(campusroute_server_api PUBLIC cxx_std_23)
target_link_libraries(campusroute_server_api
    PUBLIC campusroute_storage campusroute_routing
    PRIVATE campusroute_warnings)
set_target_properties(campusroute_server_api PROPERTIES CXX_EXTENSIONS OFF)

add_executable(campusroute_server apps/server/main.cpp)
target_link_libraries(campusroute_server PRIVATE campusroute_server_api campusroute_httplib campusroute_warnings)
set_target_properties(campusroute_server PROPERTIES CXX_EXTENSIONS OFF)

add_executable(campusroute_server_tests
    tests/server_tests.cpp
    tests/test_main.cpp)
target_include_directories(campusroute_server_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
target_link_libraries(campusroute_server_tests PRIVATE campusroute_server_api campusroute_warnings)
set_target_properties(campusroute_server_tests PROPERTIES CXX_EXTENSIONS OFF)
add_test(NAME campusroute.server COMMAND campusroute_server_tests)
