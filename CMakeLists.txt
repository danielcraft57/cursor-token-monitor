cmake_minimum_required(VERSION 3.20)
project(cursor_token_monitor LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Prefer vendored sqlite amalgamation
set(SQLITE_DIR "${CMAKE_SOURCE_DIR}/third_party/sqlite")
file(GLOB SQLITE_AMALG_DIRS LIST_DIRECTORIES true "${SQLITE_DIR}/sqlite-amalgamation-*")
if(SQLITE_AMALG_DIRS)
  list(GET SQLITE_AMALG_DIRS 0 SQLITE_SRC_DIR)
elseif(EXISTS "${SQLITE_DIR}/sqlite3.c")
  set(SQLITE_SRC_DIR "${SQLITE_DIR}")
else()
  message(FATAL_ERROR "sqlite3 amalgamation introuvable dans third_party/sqlite")
endif()

add_library(sqlite3_amalg STATIC ${SQLITE_SRC_DIR}/sqlite3.c)
target_include_directories(sqlite3_amalg PUBLIC ${SQLITE_SRC_DIR})

add_executable(cursor-token-monitor WIN32
  src/main.cpp
  src/app_window.cpp
  src/token.cpp
  src/billing.cpp
  src/billing_daily.cpp
  src/history.cpp
  src/settings.cpp
  src/notify_win10.cpp
  src/stats.cpp
  src/paint.cpp
  src/app.rc
)

target_include_directories(cursor-token-monitor PRIVATE
  src
  ${CMAKE_SOURCE_DIR}/third_party
)

target_link_libraries(cursor-token-monitor PRIVATE
  sqlite3_amalg
  winhttp
  crypt32
  bcrypt
  gdiplus
  gdi32
  user32
  shell32
  ole32
  winmm
  comctl32
  dwmapi
  comdlg32
  uuid
  propsys
  shlwapi
  shell32
  advapi32
)

if(MINGW)
  target_compile_options(cursor-token-monitor PRIVATE -Wall -Wextra)
  target_link_options(cursor-token-monitor PRIVATE -static-libgcc -static-libstdc++ -mwindows -municode)
endif()

enable_testing()
add_executable(ctm_tests
  tests/test_main.cpp
  tests/test_token.cpp
  tests/test_billing.cpp
  src/token.cpp
  src/billing.cpp
  src/billing_daily.cpp
)
target_include_directories(ctm_tests PRIVATE
  src
  ${CMAKE_SOURCE_DIR}/third_party
)
target_link_libraries(ctm_tests PRIVATE
  sqlite3_amalg
  winhttp
  crypt32
  bcrypt
)
add_test(NAME ctm_tests COMMAND ctm_tests)
