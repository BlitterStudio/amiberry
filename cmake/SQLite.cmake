# SQLite, the Game Library's database (src/osdep/library).
#
# Linux, FreeBSD, Haiku and Homebrew macOS builds use the system's SQLite, so
# distribution packages and the Flatpak configure offline. Windows, Android,
# iOS and MACOS_DEPS_FROM_SOURCE builds, and any build that finds no
# development files, compile the pinned amalgamation into a private static
# library. SQLite is in the public domain (https://sqlite.org/copyright.html),
# so it owes no source offer.
#
# To build the bundled copy offline, unpack the archive below and pass
# -DFETCHCONTENT_SOURCE_DIR_SQLITE=<directory holding sqlite3.c>.

set(_sqlite_target "")
if(NOT WIN32 AND NOT AMIBERRY_DEPS_FROM_SOURCE)
    find_package(SQLite3 QUIET)
    # CMake 4.3 renamed the imported target.
    if(TARGET SQLite3::SQLite3)
        set(_sqlite_target SQLite3::SQLite3)
    elseif(TARGET SQLite::SQLite3)
        set(_sqlite_target SQLite::SQLite3)
    endif()
endif()

if(_sqlite_target)
    message(STATUS "Using system SQLite ${SQLite3_VERSION}")
else()
    include(FetchContent)
    FetchContent_Declare(
        sqlite
        URL      https://sqlite.org/2026/sqlite-amalgamation-3550000.zip
        URL_HASH SHA256=c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782
        ${AMIBERRY_URL_TIMESTAMP}
        # No CMakeLists.txt there, so MakeAvailable only unpacks it.
        SOURCE_SUBDIR  no-cmake-build
    )
    FetchContent_MakeAvailable(sqlite)
    find_package(Threads REQUIRED)
    add_library(amiberry_sqlite STATIC "${sqlite_SOURCE_DIR}/sqlite3.c")
    target_include_directories(amiberry_sqlite PUBLIC "${sqlite_SOURCE_DIR}")
    target_compile_definitions(amiberry_sqlite PRIVATE SQLITE_OMIT_LOAD_EXTENSION)
    # Hidden, so this copy cannot interpose the system libsqlite3 that another
    # library in the process may load.
    set_target_properties(amiberry_sqlite PROPERTIES C_VISIBILITY_PRESET hidden)
    target_link_libraries(amiberry_sqlite PRIVATE Threads::Threads)
    set(_sqlite_target amiberry_sqlite)
    message(STATUS "Using bundled SQLite 3.55.0")
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE ${_sqlite_target})
