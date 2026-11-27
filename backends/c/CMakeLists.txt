cmake_minimum_required(VERSION 3.20)
project(taskly_api C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(TASKLY_SANITIZE "Build with AddressSanitizer + UBSan" OFF)

# Homebrew keeps libpq and OpenSSL keg-only; help CMake find them on macOS.
if(APPLE)
  foreach(pkg libpq openssl@3)
    foreach(prefix /opt/homebrew/opt /usr/local/opt)
      if(EXISTS ${prefix}/${pkg})
        list(APPEND CMAKE_PREFIX_PATH ${prefix}/${pkg})
      endif()
    endforeach()
  endforeach()
endif()

find_package(PostgreSQL REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(CURL REQUIRED)
find_package(Threads REQUIRED)
if(OPENSSL_VERSION VERSION_LESS 3.2)
  message(FATAL_ERROR "OpenSSL >= 3.2 is required for Argon2id (found ${OPENSSL_VERSION})")
endif()

# Migrations come from the shared spec (spec/db/migrations/postgres) and are
# embedded into the binary, so a deployed executable needs no extra files.
set(TASKLY_SPEC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../spec" CACHE PATH "Path to the Taskly spec directory")
file(GLOB MIGRATION_FILES CONFIGURE_DEPENDS "${TASKLY_SPEC_DIR}/db/migrations/postgres/*.sql")
if(NOT MIGRATION_FILES)
  message(FATAL_ERROR "No migrations in ${TASKLY_SPEC_DIR}/db/migrations/postgres (set TASKLY_SPEC_DIR)")
endif()
string(REPLACE ";" "|" MIGRATION_FILES_ARG "${MIGRATION_FILES}")
set(MIGRATIONS_C "${CMAKE_CURRENT_BINARY_DIR}/migrations_embedded.c")
add_custom_command(
  OUTPUT "${MIGRATIONS_C}"
  COMMAND ${CMAKE_COMMAND} -DOUT=${MIGRATIONS_C} -DFILES=${MIGRATION_FILES_ARG}
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_migrations.cmake"
  DEPENDS ${MIGRATION_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_migrations.cmake"
  COMMENT "Embedding database migrations")

add_library(cjson STATIC third_party/cjson/cJSON.c)
target_include_directories(cjson PUBLIC third_party/cjson)

# Everything except main.c, so unit tests can link the same code.
add_library(taskly_core STATIC
  src/app.c
  src/config.c
  src/crypto.c
  src/db.c
  src/handlers_account.c
  src/handlers_auth.c
  src/handlers_sessions.c
  src/handlers_todos.c
  src/http.c
  src/jwt.c
  src/mailer.c
  src/plans.c
  src/ratelimit.c
  src/server.c
  src/util.c
  src/validate.c
  "${MIGRATIONS_C}"
)
target_include_directories(taskly_core PUBLIC src)
target_compile_definitions(taskly_core PUBLIC _POSIX_C_SOURCE=200809L _DEFAULT_SOURCE _DARWIN_C_SOURCE)
target_compile_options(taskly_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wno-unused-parameter)
target_link_libraries(taskly_core PUBLIC
  cjson PostgreSQL::PostgreSQL OpenSSL::Crypto CURL::libcurl Threads::Threads)

if(TASKLY_SANITIZE)
  target_compile_options(taskly_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(taskly_core PUBLIC -fsanitize=address,undefined)
endif()

add_executable(taskly-api src/main.c)
target_link_libraries(taskly-api PRIVATE taskly_core)

enable_testing()
add_executable(unit_tests tests/unit_tests.c)
target_link_libraries(unit_tests PRIVATE taskly_core)
add_test(NAME unit_tests COMMAND unit_tests)

install(TARGETS taskly-api RUNTIME DESTINATION bin)
