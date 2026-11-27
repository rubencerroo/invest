cmake_minimum_required(VERSION 3.20)
project(invest C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(INVEST_WERROR      "Tratar los avisos como errores" OFF)
option(INVEST_CONVERSION  "Activar -Wconversion (ruidoso)" OFF)
option(INVEST_SANITIZE    "Compilar con ASan+UBSan"        OFF)

# Reproducibilidad: NUNCA -ffast-math. Un backtest debe dar el mismo bit
# siempre; vale más que un 3% de velocidad.
if(MSVC)
  add_compile_options(/W4 /fp:precise)
  if(INVEST_WERROR)
    add_compile_options(/WX)
  endif()
else()
  add_compile_options(
    -Wall -Wextra -Wshadow -Wvla -Wpointer-arith -Wstrict-prototypes
    -Wmissing-prototypes -Wcast-qual -Wundef -Wdouble-promotion
    -fno-fast-math -fno-strict-aliasing)
  if(INVEST_CONVERSION)
    add_compile_options(-Wconversion -Wsign-conversion)
  endif()
  if(INVEST_WERROR)
    add_compile_options(-Werror)
  endif()
  if(INVEST_SANITIZE)
    # El GCC de MSYS2/UCRT64 no trae libasan/libubsan. Se comprueba de verdad
    # (compilar Y enlazar) en vez de asumirlo, y si no está se avisa alto y
    # claro: creer que estás corriendo con sanitizers sin estarlo es peor que
    # no tenerlos.
    include(CheckCSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
    set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=address,undefined")
    check_c_source_compiles("int main(void){return 0;}" HAVE_SANITIZERS)
    unset(CMAKE_REQUIRED_FLAGS)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(HAVE_SANITIZERS)
      add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
      add_link_options(-fsanitize=address,undefined)
    else()
      message(WARNING
        "Sanitizers NO disponibles en este toolchain (falta libasan/libubsan).\n"
        "  Para tenerlos: pacman -S mingw-w64-clang-x86_64-clang  y compilar con clang64.\n"
        "  El build de debug continua SIN sanitizers.")
    endif()
  endif()
endif()

# Revisión de git estampada en el binario: cada informe debe poder decir con
# qué versión exacta se generó.
find_package(Git QUIET)
set(INVEST_BUILD_REV "dev")
if(GIT_FOUND AND EXISTS "${CMAKE_SOURCE_DIR}/.git")
  execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
                  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                  OUTPUT_VARIABLE INVEST_BUILD_REV
                  OUTPUT_STRIP_TRAILING_WHITESPACE
                  ERROR_QUIET)
endif()

# Preferimos SQLite estático: el objetivo es un .exe que se copia y funciona,
# sin DLLs sueltas que se desincronicen con el binario.
option(INVEST_STATIC_SQLITE "Enlazar SQLite estaticamente" ON)
find_package(SQLite3 REQUIRED)
if(INVEST_STATIC_SQLITE)
  find_library(SQLITE3_STATIC NAMES libsqlite3.a sqlite3.lib
               HINTS ${SQLite3_INCLUDE_DIRS}/../lib)
  if(SQLITE3_STATIC)
    set(SQLite3_LIBRARIES ${SQLITE3_STATIC})
    message(STATUS "SQLite estatico: ${SQLITE3_STATIC}")
  else()
    message(WARNING "No se encontro libsqlite3.a; se enlaza la DLL")
  endif()
endif()

add_library(invest_core STATIC
  src/core/err.c
  src/core/mem.c
  src/core/date.c
  src/core/log.c
  src/core/money.c
  src/core/vec.c
  src/data/csv.c
  src/data/db.c
  src/data/http.c
  src/data/validate.c
  src/data/src_stooq.c
  src/data/src_tiingo.c
  src/data/src_yahoo.c
  src/data/json.c
  src/data/concepts.c
  src/data/src_edgar.c
  src/analytics/stats.c
  src/analytics/fundamentals.c
  src/analytics/scores.c
  src/analytics/valuation.c
  src/data/sectors.c
  src/analytics/risk.c
  src/model/factor.c
  src/model/universe.c
  src/report/ficha.c
  src/report/screen.c
  src/analytics/cov.c
  src/portfolio/lots.c
  src/portfolio/book.c
  src/report/portfolio.c
  src/model/optimize.c
  src/model/rules.c
  src/model/core.c
  src/model/holdings.c
  src/model/plan.c
  src/model/advice.c
  src/portfolio/tax_es.c
  src/report/rebalance.c
  src/backtest/costs.c
  src/backtest/metrics.c
  src/backtest/engine.c
  src/report/backtest.c
  src/report/html.c
  src/report/reports.c
  src/report/dashboard.c
)
target_include_directories(invest_core PUBLIC ${CMAKE_SOURCE_DIR}/src ${SQLite3_INCLUDE_DIRS})
target_link_libraries(invest_core PUBLIC ${SQLite3_LIBRARIES})
if(WIN32)
  target_link_libraries(invest_core PUBLIC winhttp)
endif()
if(UNIX)
  target_link_libraries(invest_core PUBLIC m)
endif()

add_executable(invest src/main.c)
target_compile_definitions(invest PRIVATE INVEST_BUILD_REV="${INVEST_BUILD_REV}")
target_link_libraries(invest PRIVATE invest_core)
if(MINGW)
  target_link_options(invest PRIVATE -static-libgcc)
endif()

# GUI nativa: subsistema WINDOWS para que no abra consola al hacer doble clic.
# Enlaza solo contra DLLs que vienen en el propio Windows.
if(WIN32)
  add_executable(invest-gui WIN32 src/gui/gui.c)
  target_compile_definitions(invest-gui PRIVATE INVEST_BUILD_REV="${INVEST_BUILD_REV}")
  target_link_libraries(invest-gui PRIVATE invest_core comctl32 shell32 gdi32)
  if(MINGW)
    target_link_options(invest-gui PRIVATE -static-libgcc -mwindows)
  endif()
endif()

enable_testing()
foreach(t test_core test_data test_json test_edgar test_analytics test_model test_portfolio test_optimize test_backtest)
  add_executable(${t} tests/${t}.c)
  target_link_libraries(${t} PRIVATE invest_core)
  add_test(NAME ${t} COMMAND ${t} WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endforeach()
