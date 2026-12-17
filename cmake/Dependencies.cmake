include(FindHelper)
include(ThirdPartySources)

if (USE_GPIOD)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_GPIOD)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBGPIOD REQUIRED libgpiod)
    target_include_directories(${PROJECT_NAME} PRIVATE ${LIBGPIOD_INCLUDE_DIRS})
    target_link_libraries(${PROJECT_NAME} PRIVATE ${LIBGPIOD_LIBRARIES})
    # Extract major version for compile-time API selection (v1 vs v2)
    string(REGEX MATCH "^[0-9]+" GPIOD_VERSION_MAJOR "${LIBGPIOD_VERSION}")
    if (GPIOD_VERSION_MAJOR)
        target_compile_definitions(${PROJECT_NAME} PRIVATE GPIOD_VERSION_MAJOR=${GPIOD_VERSION_MAJOR})
        message(STATUS "libgpiod version: ${LIBGPIOD_VERSION} (major: ${GPIOD_VERSION_MAJOR})")
    endif ()
endif ()

if (USE_IPC_SOCKET)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_IPC_SOCKET)
    message(STATUS "IPC control socket enabled")
endif ()

if (USE_OPENGL)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_OPENGL)
    if(IOS)
        # iOS: OpenGLES framework is linked via AMIBERRY_PLATFORM_LIBS in StandardProjectSettings.cmake
        target_compile_definitions(${PROJECT_NAME} PRIVATE USE_GLES3)
    elseif (NOT ANDROID)
        if (USE_GLES)
            # IMGUI_IMPL_OPENGL_ES3 is needed here (not just on the imgui
            # target) because main_window.cpp includes imgui_impl_opengl3.h
            # directly to drive ImGui through the emulator's GL context when
            # the GUI shares its window — see issue #1974.
            target_compile_definitions(${PROJECT_NAME} PRIVATE USE_GLES3 IMGUI_IMPL_OPENGL_ES3)
            target_link_libraries(${PROJECT_NAME} PRIVATE GLESv2 EGL)
        else()
            find_package(OpenGL REQUIRED)
            target_link_libraries(${PROJECT_NAME} PRIVATE OpenGL::GL)
            if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
                # ES fallback tier (context ladder modes 4/5 in gfx_window.cpp):
                # last-resort GLES 3.0 context for hosts whose only hardware
                # driver is GLES. No extra link-time dependency — SDL loads
                # libGLESv2 via EGL and glvnd dispatches our direct GL entry
                # calls to the current context. Linux/FreeBSD only: Windows/
                # macOS have no GLES driver story (ANGLE breaks opengl32
                # stub dispatch).
                target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_GLES_FALLBACK)
                message(STATUS "OpenGL ES fallback tier enabled (GLES 3.0 context retry on desktop GL failure)")
            endif()
        endif()
    else()
        target_link_libraries(${PROJECT_NAME} PRIVATE GLESv3 EGL)
    endif()
endif ()

if (USE_VULKAN)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_VULKAN)
    target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_SOURCE_DIR}/external/VulkanMemoryAllocator/include)
    find_package(Vulkan REQUIRED)
    target_link_libraries(${PROJECT_NAME} PRIVATE Vulkan::Vulkan)
    message(STATUS "Vulkan renderer enabled (experimental)")
    if (CMAKE_BUILD_TYPE STREQUAL "Debug")
        message(STATUS "  Vulkan validation layers will be requested (Debug build)")
    endif()
endif ()

# iOS: SDL3's static lib exports a dependency on -lGLESv2 (Linux library name).
# On iOS, GLES is provided via -framework OpenGLES. Create an alias so the linker
# doesn't fail on the missing library name.
if(IOS)
    if(NOT TARGET GLESv2)
        add_library(GLESv2 INTERFACE IMPORTED)
        # OpenGLES framework is already linked via AMIBERRY_PLATFORM_LIBS
    endif()
endif()

# SDL3
target_compile_definitions(${PROJECT_NAME} PRIVATE USE_SDL3)
message(STATUS "Using SDL3")

if(USE_VIDEOGRAB)
    target_compile_definitions(${PROJECT_NAME} PRIVATE VIDEOGRAB)
    message(STATUS "Genlock video/camera input enabled")
endif()

if(USE_FFMPEG AND MACOS_DEPS_FROM_SOURCE)
    include(${CMAKE_SOURCE_DIR}/cmake/macos/external_libraries.cmake)
    amiberry_macos_ffmpeg()
    target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_WITH_FFMPEG)
    target_include_directories(${PROJECT_NAME} PRIVATE "${AMIBERRY_FFMPEG_INCLUDE_DIR}")
    target_link_libraries(${PROJECT_NAME} PRIVATE ${AMIBERRY_FFMPEG_LIBRARIES})
    if(AMIBERRY_FFMPEG_DEPENDS)
        add_dependencies(${PROJECT_NAME} ${AMIBERRY_FFMPEG_DEPENDS})
    endif()
    set(AMIBERRY_WITH_FFMPEG ON)
    message(STATUS "FFmpeg media decoding enabled (built from source)")
elseif(USE_FFMPEG)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET
            libavformat>=59.27
            libavcodec>=59.37
            libavutil>=57.28
            libswscale>=6.7
            libswresample>=4.7
        )
    endif()

    if(TARGET PkgConfig::FFMPEG)
        target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_WITH_FFMPEG)
        target_link_libraries(${PROJECT_NAME} PRIVATE PkgConfig::FFMPEG)
        set(AMIBERRY_WITH_FFMPEG ON)
        message(STATUS "FFmpeg 5.1+ media decoding enabled")
    else()
        find_package(FFMPEG QUIET)
        if(FFMPEG_FOUND
            AND FFMPEG_libavformat_VERSION VERSION_GREATER_EQUAL "59.27"
            AND FFMPEG_libavcodec_VERSION VERSION_GREATER_EQUAL "59.37"
            AND FFMPEG_libavutil_VERSION VERSION_GREATER_EQUAL "57.28"
            AND FFMPEG_libswscale_VERSION VERSION_GREATER_EQUAL "6.7"
            AND FFMPEG_libswresample_VERSION VERSION_GREATER_EQUAL "4.7")
            target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_WITH_FFMPEG)
            target_include_directories(${PROJECT_NAME} PRIVATE ${FFMPEG_INCLUDE_DIRS})
            target_link_libraries(${PROJECT_NAME} PRIVATE ${FFMPEG_LIBRARIES})
            set(AMIBERRY_WITH_FFMPEG ON)
            message(STATUS "FFmpeg 5.1+ media decoding enabled")
        else()
            message(STATUS "FFmpeg 5.1+ development libraries not found; FFmpeg media decoding disabled")
        endif()
    endif()
else()
    message(STATUS "FFmpeg media decoding disabled")
endif()

if(USE_ZZ9000_CRYPTO AND MACOS_DEPS_FROM_SOURCE)
    include(${CMAKE_SOURCE_DIR}/cmake/macos/external_libraries.cmake)
    amiberry_macos_openssl()
    target_sources(${PROJECT_NAME} PRIVATE src/zz9000_sdk_crypto.cpp)
    target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_WITH_OPENSSL_CRYPTO)
    target_include_directories(${PROJECT_NAME} PRIVATE "${AMIBERRY_OPENSSL_INCLUDE_DIR}")
    target_link_libraries(${PROJECT_NAME} PRIVATE ${AMIBERRY_OPENSSL_LIBRARIES})
    if(AMIBERRY_OPENSSL_DEPENDS)
        add_dependencies(${PROJECT_NAME} ${AMIBERRY_OPENSSL_DEPENDS})
    endif()
    set(AMIBERRY_WITH_OPENSSL_CRYPTO ON)
    message(STATUS "ZZ9000 SDK crypto offload enabled (OpenSSL 3, built from source)")
elseif(USE_ZZ9000_CRYPTO)
    find_package(OpenSSL 3.0 QUIET COMPONENTS Crypto)
    if(OpenSSL_FOUND AND TARGET OpenSSL::Crypto)
        target_sources(${PROJECT_NAME} PRIVATE src/zz9000_sdk_crypto.cpp)
        target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_WITH_OPENSSL_CRYPTO)
        target_link_libraries(${PROJECT_NAME} PRIVATE OpenSSL::Crypto)
        set(AMIBERRY_WITH_OPENSSL_CRYPTO ON)
        message(STATUS "ZZ9000 SDK crypto offload enabled (OpenSSL 3)")
    else()
        message(STATUS "OpenSSL 3 development libraries not found; ZZ9000 SDK crypto offload disabled")
    endif()
endif()

# Android, iOS and macOS with MACOS_DEPS_FROM_SOURCE (the Mac App Store and
# the Intel release builds) build their third-party libraries from source
# instead of taking the system's.
if(ANDROID OR IOS OR MACOS_DEPS_FROM_SOURCE)
    set(AMIBERRY_DEPS_FROM_SOURCE ON)
else()
    set(AMIBERRY_DEPS_FROM_SOURCE OFF)
endif()
# Archive downloads get extraction-time timestamps (CMP0135); Android's
# CMake 3.22 predates the keyword.
set(AMIBERRY_URL_TIMESTAMP "")
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
    set(AMIBERRY_URL_TIMESTAMP DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
endif()

if(USE_WEBP AND ANDROID)
    # SDL_image's vendored libwebp, linked in the Android section below.
elseif(USE_WEBP AND AMIBERRY_DEPS_FROM_SOURCE)
    include(FetchContent)
    set(WEBP_BUILD_ANIM_UTILS OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_CWEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_DWEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_GIF2WEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_IMG2WEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_VWEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_WEBPINFO OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_WEBPMUX OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        libwebp
        GIT_REPOSITORY https://github.com/webmproject/libwebp.git
        GIT_TAG        v1.6.0
    )
    FetchContent_MakeAvailable(libwebp)
    target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_WITH_WEBP)
    target_link_libraries(${PROJECT_NAME} PRIVATE webp webpdemux)
    set(AMIBERRY_WITH_WEBP ON)
    message(STATUS "libwebp still and animated WebP decoding enabled (built from source)")
elseif(USE_WEBP)
    find_package(WebP CONFIG QUIET)
    if(TARGET WebP::webp AND TARGET WebP::webpdemux)
        target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_WITH_WEBP)
        target_link_libraries(${PROJECT_NAME} PRIVATE WebP::webp WebP::webpdemux)
        set(AMIBERRY_WITH_WEBP ON)
        message(STATUS "libwebp still and animated WebP decoding enabled")
    else()
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(WEBP QUIET IMPORTED_TARGET libwebp libwebpdemux)
        endif()

        if(TARGET PkgConfig::WEBP)
            target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_WITH_WEBP)
            target_link_libraries(${PROJECT_NAME} PRIVATE PkgConfig::WEBP)
            set(AMIBERRY_WITH_WEBP ON)
            message(STATUS "libwebp still and animated WebP decoding enabled")
        else()
            message(STATUS "libwebp and libwebpdemux development libraries not found; WebP decoding disabled")
        endif()
    endif()
else()
    message(STATUS "WebP decoding disabled")
endif()

if(ANDROID)
    include(FetchContent)

    # Android doesn't provide ALSA. Disable ALSA backends in bundled deps that try to detect it.
    set(SDL_ALSA OFF CACHE BOOL "Disable ALSA for Android" FORCE)
    set(SDL_ALSA_SHARED OFF CACHE BOOL "Disable ALSA shared loading for Android" FORCE)

    # -------------------------------------------------------------------------
    # Android: build third-party deps from source via FetchContent (pinned tags)
    # -------------------------------------------------------------------------
    # Note: Desktop builds use system packages (see non-ANDROID branch below).
    # Android release builds must not reuse stale FetchContent checkouts when
    # a pinned dependency tag changes; SDL's Java/JNI shims must stay in lockstep.
    set(FETCHCONTENT_UPDATES_DISCONNECTED OFF)

    # SDL3 / SDL3_image (built from source on Android)
    FetchContent_Declare(
        sdl3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        release-3.4.16
    )
    FetchContent_Declare(
        sdl3_image
        GIT_REPOSITORY https://github.com/libsdl-org/SDL_image.git
        GIT_TAG        release-3.4.6
    )
    set(SDLIMAGE_AVIF OFF CACHE BOOL "Disable AVIF support in Android vendored SDL_image" FORCE)
    set(SDLIMAGE_PNG_LIBPNG OFF CACHE BOOL "Use SDL's PNG helpers instead of SDL_image's vendored libpng on Android" FORCE)

    # Zstd
    set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "Build zstd programs" FORCE)
    set(ZSTD_BUILD_SHARED OFF CACHE BOOL "Build zstd shared lib" FORCE)
    set(ZSTD_BUILD_STATIC ON CACHE BOOL "Build zstd static lib" FORCE)
    FetchContent_Declare(
        zstd
        GIT_REPOSITORY https://github.com/facebook/zstd.git
        GIT_TAG        v1.5.6
        SOURCE_SUBDIR  build/cmake
    )

    # FLAC
    set(BUILD_PROGRAMS OFF CACHE BOOL "Build and install programs" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "Build and install examples" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "Build tests" FORCE)
    set(BUILD_DOCS OFF CACHE BOOL "Build and install doxygen documents" FORCE)
    set(INSTALL_MANPAGES OFF CACHE BOOL "Install MAN pages" FORCE)
    set(WITH_OGG OFF CACHE BOOL "ogg support" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared libs" FORCE)
    FetchContent_Declare(
        flac
        GIT_REPOSITORY https://github.com/xiph/flac.git
        GIT_TAG        1.5.0
    )

    # libpng
    set(PNG_SHARED OFF CACHE BOOL "Build shared lib" FORCE)
    set(PNG_STATIC ON CACHE BOOL "Build static lib" FORCE)
    set(PNG_TESTS OFF CACHE BOOL "Build tests" FORCE)
    FetchContent_Declare(
        libpng
        GIT_REPOSITORY https://github.com/pnggroup/libpng.git
        GIT_TAG        v1.6.59
    )

    # mbedTLS (SSL backend for curl — Android NDK doesn't ship OpenSSL)
    set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
    set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
    set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        mbedtls
        GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
        GIT_TAG        v3.6.8
    )

    # libcurl
    set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
    set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
    set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
    # curl requires libpsl unless told otherwise; the NDK has none.
    set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        curl
        GIT_REPOSITORY https://github.com/curl/curl.git
        GIT_TAG        curl-8_24_0
    )

    # nlohmann-json (header-only)
    set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG        v3.11.3
    )

    # Materialize mbedTLS first so curl can find it
    FetchContent_GetProperties(mbedtls)
    if(NOT mbedtls_POPULATED)
        FetchContent_Populate(mbedtls)
        add_subdirectory(${mbedtls_SOURCE_DIR} ${mbedtls_BINARY_DIR} EXCLUDE_FROM_ALL)
    endif()
    # Pre-set cache vars as FILE PATHS (not target names) so curl's
    # install(EXPORT CURLTargets) doesn't pull mbedtls targets into
    # the export set — file-path link deps don't need export entries.
    set(MBEDTLS_INCLUDE_DIR "${mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
    set(MBEDTLS_LIBRARY "${mbedtls_BINARY_DIR}/library/libmbedtls.a" CACHE FILEPATH "" FORCE)
    set(MBEDX509_LIBRARY "${mbedtls_BINARY_DIR}/library/libmbedx509.a" CACHE FILEPATH "" FORCE)
    set(MBEDCRYPTO_LIBRARY "${mbedtls_BINARY_DIR}/library/libmbedcrypto.a" CACHE FILEPATH "" FORCE)

    # Materialize curl
    FetchContent_GetProperties(curl)
    if(NOT curl_POPULATED)
        FetchContent_Populate(curl)
        add_subdirectory(${curl_SOURCE_DIR} ${curl_BINARY_DIR} EXCLUDE_FROM_ALL)
    endif()
    # File-path linking skips automatic target dependency tracking,
    # so explicitly ensure mbedTLS is built before curl links against it.
    if(TARGET libcurl_static)
        add_dependencies(libcurl_static mbedtls mbedx509 mbedcrypto)
    elseif(TARGET libcurl)
        add_dependencies(libcurl mbedtls mbedx509 mbedcrypto)
    endif()

    # Materialize remaining deps (order matters: SDL first for *_image)
    FetchContent_MakeAvailable(sdl3 sdl3_image flac libpng zstd nlohmann_json)
    if(USE_WEBP)
        # SDL_image's vendored libwebp: shared libraries the APK ships anyway.
        target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_WITH_WEBP)
        target_link_libraries(${PROJECT_NAME} PRIVATE WebP::webp WebP::webpdemux)
        message(STATUS "libwebp still and animated WebP decoding enabled (SDL_image's vendored libwebp)")
    endif()

    # Make zstd discoverable for the rest of this file (later FindHelper/pkg-config logic).
    if(TARGET libzstd_static)
        set(ZSTD_FOUND TRUE)
        set(ZSTD_LIBRARIES libzstd_static)
        if(EXISTS "${zstd_SOURCE_DIR}/lib")
            set(ZSTD_INCLUDE_DIRS "${zstd_SOURCE_DIR}/lib")
        endif()
    elseif(TARGET zstd)
        set(ZSTD_FOUND TRUE)
        set(ZSTD_LIBRARIES zstd)
        if(EXISTS "${zstd_SOURCE_DIR}/lib")
            set(ZSTD_INCLUDE_DIRS "${zstd_SOURCE_DIR}/lib")
        endif()
    endif()

    # --- Android link hygiene ------------------------------------------------
    # Some upstream CMake projects can propagate a raw "SDL3" or "pthread"
    # library name via INTERFACE properties.
    function(amiberry_android_sanitize_target _tgt)
        if(NOT TARGET ${_tgt})
            return()
        endif()

        # If this is an ALIAS target (e.g. SDL3::SDL3), resolve to the real target.
        get_target_property(_aliased ${_tgt} ALIASED_TARGET)
        if(_aliased)
            set(_tgt ${_aliased})
        else()
            set(_tgt ${_tgt})
        endif()

        foreach(_prop IN ITEMS INTERFACE_LINK_LIBRARIES INTERFACE_LINK_OPTIONS)
            get_target_property(_val ${_tgt} ${_prop})
            if(_val)
                # Remove raw library names and common flag spellings.
                list(REMOVE_ITEM _val SDL3 SDL3_image pthread -lSDL3 -lSDL3_image -pthread)
                set_target_properties(${_tgt} PROPERTIES ${_prop} "${_val}")
            endif()
        endforeach()
    endfunction()

    # -------------------------------------------------------------------------

    # ZLIB is usually available in NDK
    find_package(ZLIB REQUIRED)

    # Link SDL3 + extensions
    # Use real CMake targets to avoid generating raw '-lSDL3' flags on Android.
    set(AMIBERRY_SDL_TARGET "")
    if(TARGET SDL3::SDL3)
        set(AMIBERRY_SDL_TARGET SDL3::SDL3)
    elseif(TARGET SDL3-static)
        set(AMIBERRY_SDL_TARGET SDL3-static)
    elseif(TARGET SDL3)
        set(AMIBERRY_SDL_TARGET SDL3)
    endif()
    if(AMIBERRY_SDL_TARGET STREQUAL "")
        message(FATAL_ERROR "SDL3 target not found (expected SDL3::SDL3, SDL3-static, or SDL3)")
    endif()

    # Resolve SDL3_image target (shared or static depending on BUILD_SHARED_LIBS)
    set(AMIBERRY_SDL_IMAGE_TARGET "")
    if(TARGET SDL3_image::SDL3_image)
        set(AMIBERRY_SDL_IMAGE_TARGET SDL3_image::SDL3_image)
    elseif(TARGET SDL3_image-static)
        set(AMIBERRY_SDL_IMAGE_TARGET SDL3_image-static)
    elseif(TARGET SDL3_image)
        set(AMIBERRY_SDL_IMAGE_TARGET SDL3_image)
    endif()

    # Resolve alias to real target for modification (target_link_libraries, sanitize)
    set(_SDL_IMAGE_REAL_TARGET ${AMIBERRY_SDL_IMAGE_TARGET})
    if(NOT _SDL_IMAGE_REAL_TARGET STREQUAL "")
        get_target_property(_aliased ${_SDL_IMAGE_REAL_TARGET} ALIASED_TARGET)
        if(_aliased)
            set(_SDL_IMAGE_REAL_TARGET ${_aliased})
        endif()
        target_link_libraries(${_SDL_IMAGE_REAL_TARGET} PRIVATE ${AMIBERRY_SDL_TARGET})
    endif()

    # Sanitize known SDL-related targets so they can't inject raw -lSDL3/-pthread
    amiberry_android_sanitize_target(${AMIBERRY_SDL_IMAGE_TARGET})
    amiberry_android_sanitize_target(${AMIBERRY_SDL_TARGET})

    target_link_libraries(${PROJECT_NAME} PRIVATE ${AMIBERRY_SDL_TARGET} ${AMIBERRY_SDL_IMAGE_TARGET})
    target_link_libraries(${PROJECT_NAME} PRIVATE CURL::libcurl nlohmann_json::nlohmann_json)

    # Defensive: ensure we never add raw SDL3/pthread libraries or flags on Android.
    # Some transitive/legacy paths may still append plain library names or link options.
    foreach(_prop IN ITEMS LINK_LIBRARIES LINK_OPTIONS INTERFACE_LINK_LIBRARIES INTERFACE_LINK_OPTIONS)
        get_target_property(_amiberry_val ${PROJECT_NAME} ${_prop})
        if(_amiberry_val)
            list(REMOVE_ITEM _amiberry_val SDL3 pthread -lSDL3 -lSDL3_image -pthread)
            set_target_properties(${PROJECT_NAME} PROPERTIES ${_prop} "${_amiberry_val}")
        endif()
    endforeach()

    # libpng (headers are exported by the target, but keep compatible include behavior)
    if(EXISTS "${libpng_SOURCE_DIR}")
        target_include_directories(${PROJECT_NAME} PRIVATE "${libpng_SOURCE_DIR}")
    endif()
    # pnglibconf.h is generated into libpng's binary dir; include it so png.h can find it.
    if(EXISTS "${libpng_BINARY_DIR}/pnglibconf.h")
        target_include_directories(${PROJECT_NAME} PRIVATE "${libpng_BINARY_DIR}")
    endif()
    # zstd headers
    if(EXISTS "${zstd_SOURCE_DIR}/lib")
        target_include_directories(${PROJECT_NAME} PRIVATE "${zstd_SOURCE_DIR}/lib")
    endif()


    # --- PortMidi ---
    if(USE_PORTMIDI)
        # PortMidi decides whether to use ALSA based on the LINUX_DEFINES cache var.
        # On Android, ALSA is unavailable, so force PortMidi to build with PMNULL.
        set(LINUX_DEFINES "PMNULL" CACHE STRING "Disable PortMidi ALSA backend on Android" FORCE)

        # PortTime: PortMidi's "ptlinux" backend includes sys/timeb.h which is not available
        # on Android NDK. Force PortTime to use the null backend for Android builds.
        set(PT_BACKEND "ptnull" CACHE STRING "PortTime backend" FORCE)

        FetchContent_Declare(
            portmidi
            GIT_REPOSITORY https://github.com/PortMidi/portmidi.git
            GIT_TAG        v2.0.4
            # FetchContent may download a tarball snapshot. Don't rely on git being available
            # in <SOURCE_DIR>. Apply Android fixes via a deterministic CMake script.
            PATCH_COMMAND  ${CMAKE_COMMAND} -E echo "Fixing PortMidi for Android" &&
                           ${CMAKE_COMMAND} -DPORTMIDI_SOURCE_DIR=<SOURCE_DIR>
                                          -DAMIBERRY_SOURCE_DIR=${CMAKE_SOURCE_DIR}
                                          -P "${CMAKE_SOURCE_DIR}/cmake/portmidi_fix_android.cmake"
         )
         FetchContent_MakeAvailable(portmidi)

        target_link_libraries(${PROJECT_NAME} PRIVATE portmidi)

        # Amiberry includes porttime.h directly; ensure PortMidi's porttime headers are visible.
        if (EXISTS "${portmidi_SOURCE_DIR}/porttime/porttime.h")
            target_include_directories(${PROJECT_NAME} PRIVATE "${portmidi_SOURCE_DIR}/porttime")
        endif()

        # Amiberry includes portmidi.h directly; it's located in PortMidi's pm_common directory.
        if (EXISTS "${portmidi_SOURCE_DIR}/pm_common/portmidi.h")
            target_include_directories(${PROJECT_NAME} PRIVATE "${portmidi_SOURCE_DIR}/pm_common")
        endif()
    endif()

    # --- ENet ---
    if(USE_LIBENET)
        FetchContent_Declare(
            enet
            GIT_REPOSITORY https://github.com/lsalzman/enet
            GIT_TAG        v1.3.18
        )
        # ENet doesn't export a target in older versions, so we might need to be careful
        # But lsalzman/enet usually has CMake support.
        FetchContent_MakeAvailable(enet)
        target_link_libraries(${PROJECT_NAME} PRIVATE enet)

        # Ensure the enet/enet.h header is visible when compiling amiberry on Android.
        if (EXISTS "${enet_SOURCE_DIR}/include/enet/enet.h")
            target_include_directories(${PROJECT_NAME} PRIVATE "${enet_SOURCE_DIR}/include")
        endif()
    endif()

    # --- LibSerialPort ---
    if(USE_LIBSERIALPORT)
        # Use a CMake-friendly fork
        FetchContent_Declare(
            libserialport
            GIT_REPOSITORY https://github.com/scottmudge/libserialport-cmake
            GIT_TAG        c82d28deb05185df8c4dafea96dd520a3c0db7c9
            PATCH_COMMAND  ${CMAKE_COMMAND} -E echo "Fixing libserialport for Android" &&
                           ${CMAKE_COMMAND} -DLIBSERIALPORT_SOURCE_DIR=<SOURCE_DIR>
                                          -P "${CMAKE_SOURCE_DIR}/cmake/libserialport_fix_android.cmake"
        )
        FetchContent_MakeAvailable(libserialport)

        # Link to the produced CMake target to avoid raw '-lserialport' flags.
        # scottmudge/libserialport-cmake defines project(serialport) and creates:
        #   - serialport-static
        #   - serialport-shared
        # Other libserialport setups may use different target names, so keep fallbacks.
        set(AMIBERRY_LIBSERIALPORT_TARGET "")
        if(TARGET serialport-static)
            set(AMIBERRY_LIBSERIALPORT_TARGET serialport-static)
        elseif(TARGET serialport)
            set(AMIBERRY_LIBSERIALPORT_TARGET serialport)
        elseif(TARGET serialport-shared)
            set(AMIBERRY_LIBSERIALPORT_TARGET serialport-shared)
        elseif(TARGET libserialport)
            set(AMIBERRY_LIBSERIALPORT_TARGET libserialport)
        elseif(TARGET libserialport-static)
            set(AMIBERRY_LIBSERIALPORT_TARGET libserialport-static)
        endif()

        if(AMIBERRY_LIBSERIALPORT_TARGET STREQUAL "")
            message(FATAL_ERROR "libserialport target was not created (tried: serialport-static, serialport-shared, serialport, libserialport, libserialport-static)")
        endif()

        target_link_libraries(${PROJECT_NAME} PRIVATE ${AMIBERRY_LIBSERIALPORT_TARGET})

        # The serialport target doesn't consistently propagate public include dirs across toolchains.
        # Ensure the header (<libserialport.h>) is visible when compiling amiberry on Android.
        if (EXISTS "${libserialport_SOURCE_DIR}/libserialport.h")
            target_include_directories(${PROJECT_NAME} PRIVATE "${libserialport_SOURCE_DIR}")
        elseif (EXISTS "${libserialport_SOURCE_DIR}/libserialport")
            target_include_directories(${PROJECT_NAME} PRIVATE "${libserialport_SOURCE_DIR}")
        endif()
    endif()

    # --- Existing dependencies ---
elseif(IOS OR MACOS_DEPS_FROM_SOURCE)
    # iOS, and macOS with MACOS_DEPS_FROM_SOURCE: the libraries are built
    # from source via FetchContent with the same pinned tags as the Android
    # build, for the app's deployment target, and linked statically. A clean
    # checkout configures with nothing but Xcode and the SDK (plus NASM for
    # FFmpeg's x86 code). FFmpeg and OpenSSL come from
    # cmake/macos/external_libraries.cmake, libserialport from the
    # desktop section below. Most optional codecs and network libs are
    # unavailable or unnecessary on iOS.
    include(FetchContent)
    set(SDL_STATIC ON CACHE BOOL "Build SDL3 as a static library" FORCE)
    set(SDL_SHARED OFF CACHE BOOL "The app links SDL3 statically" FORCE)
    if(IOS)
        # iOS permission strings (ITMS-90683): Amiberry drives game controllers
        # through GameController (SDL_INIT_GAMEPAD) and uses neither the raw
        # SDL_hid API nor SDL's sensor API. SDL3's iOS hidapi backend is a
        # Steam-Controller-over-Bluetooth implementation (CoreBluetooth) and its
        # sensor backend is CoreMotion; leaving them enabled would reference
        # CBCentralManager and CMMotionManager, which App Store processing then
        # flags as requiring NSBluetoothAlwaysUsageDescription and motion
        # permission. The camera (SDL_INIT_CAMERA, the genlock capture source)
        # and audio capture (the sampler, the sound cards' recording input)
        # are real features: their usage strings are in iOSBundleInfo.plist.in.
        set(SDL_HIDAPI OFF CACHE BOOL "No raw HID on iOS: controllers come via GameController" FORCE)
        set(SDL_SENSOR OFF CACHE BOOL "No SDL sensor API use on iOS (CoreMotion)" FORCE)
    endif()
    FetchContent_Declare(
        sdl3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        release-3.4.16
    )
    # SDL_image defines BUILD_SHARED_LIBS (default ON) via cmake_dependent_option,
    # which would make it expect a shared SDL3 (SDL3::SDL3-shared) that is not
    # built here. Pin it OFF up front; the app links only static libraries.
    # (capsimage is unaffected: it builds SHARED explicitly.)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "Static third-party libraries" FORCE)
    FetchContent_Declare(
        sdl3_image
        GIT_REPOSITORY https://github.com/libsdl-org/SDL_image.git
        GIT_TAG        release-3.4.6
    )
    set(SDLIMAGE_AVIF OFF CACHE BOOL "Disable AVIF support in the vendored SDL_image" FORCE)
    set(SDLIMAGE_PNG_LIBPNG OFF CACHE BOOL "Use SDL's PNG helpers instead of SDL_image's vendored libpng" FORCE)
    # Amiberry decodes WebP with libwebp itself (USE_WEBP); SDL_image would
    # only find a package-manager copy to load at run time.
    set(SDLIMAGE_WEBP OFF CACHE BOOL "No WebP in the vendored SDL_image" FORCE)
    FetchContent_MakeAvailable(sdl3 sdl3_image)
    # SDL3_image's CONFIG package links SDL3 transitively; the FetchContent
    # static targets may not, so link SDL3 explicitly.
    if(TARGET SDL3::SDL3-static)
        target_link_libraries(${PROJECT_NAME} PRIVATE SDL3::SDL3-static)
    elseif(TARGET SDL3-static)
        target_link_libraries(${PROJECT_NAME} PRIVATE SDL3-static)
    endif()
    find_package(ZLIB REQUIRED)
    # libpng (same vendored build as Android): the genlock test card decodes
    # its PNG in-process (src/specialmonitors.cpp), and iOS has no system
    # libpng. Linked via the generic png_static target handling below.
    set(PNG_SHARED OFF CACHE BOOL "Build shared lib" FORCE)
    set(PNG_STATIC ON CACHE BOOL "Build static lib" FORCE)
    set(PNG_TESTS OFF CACHE BOOL "Build tests" FORCE)
    FetchContent_Declare(
        libpng
        GIT_REPOSITORY https://github.com/pnggroup/libpng.git
        GIT_TAG        v1.6.59
    )
    FetchContent_MakeAvailable(libpng)
    if(EXISTS "${libpng_SOURCE_DIR}")
        target_include_directories(${PROJECT_NAME} PRIVATE "${libpng_SOURCE_DIR}")
    endif()
    # pnglibconf.h is generated into libpng's binary dir at build time; include
    # it so png.h can find it. It does not exist yet when a clean tree is
    # configured, so the directory is added unconditionally.
    target_include_directories(${PROJECT_NAME} PRIVATE "${libpng_BINARY_DIR}")

    # nlohmann_json: header-only, fetch if not found
    find_package(nlohmann_json CONFIG QUIET)
    if(NOT nlohmann_json_FOUND)
        include(FetchContent)
        FetchContent_Declare(json
            GIT_REPOSITORY https://github.com/nlohmann/json.git
            GIT_TAG v3.11.3
            GIT_SHALLOW TRUE
        )
        set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(json)
    endif()
    target_link_libraries(${PROJECT_NAME} PRIVATE nlohmann_json::nlohmann_json)

    # FLAC (same vendored build as Android): CHD compressed-disk images use
    # libFLAC (src/blkdev_cdimage.cpp, src/archivers/chd).
    set(BUILD_PROGRAMS OFF CACHE BOOL "Build and install programs" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "Build and install examples" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "Build and install tests" FORCE)
    set(BUILD_DOCS OFF CACHE BOOL "Build and install doxygen documents" FORCE)
    set(INSTALL_MANPAGES OFF CACHE BOOL "Install MAN pages" FORCE)
    set(WITH_OGG OFF CACHE BOOL "ogg support" FORCE)
    FetchContent_Declare(
        flac
        GIT_REPOSITORY https://github.com/xiph/flac.git
        GIT_TAG        1.5.0
    )
    FetchContent_MakeAvailable(flac)

    if(IOS)
        # No curl on iOS: download_file() uses NSURLSession
        # (amiberry_download_ios.mm).
    else()
        # curl, zlib and libpcap come from the macOS SDK.
        find_package(CURL REQUIRED)
    endif()

    if(USE_ZSTD)
        set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "Build zstd programs" FORCE)
        set(ZSTD_BUILD_SHARED OFF CACHE BOOL "Build zstd shared lib" FORCE)
        set(ZSTD_BUILD_STATIC ON CACHE BOOL "Build zstd static lib" FORCE)
        FetchContent_Declare(
            zstd
            GIT_REPOSITORY https://github.com/facebook/zstd.git
            GIT_TAG        v1.5.6
            SOURCE_SUBDIR  build/cmake
        )
        FetchContent_MakeAvailable(zstd)
    endif()

    if(USE_LIBENET)
        FetchContent_Declare(
            enet
            GIT_REPOSITORY https://github.com/lsalzman/enet
            GIT_TAG        v1.3.18
        )
        FetchContent_MakeAvailable(enet)
        target_include_directories(${PROJECT_NAME} PRIVATE "${enet_SOURCE_DIR}/include")
    endif()

    if(USE_PORTMIDI)
        FetchContent_Declare(
            portmidi
            GIT_REPOSITORY https://github.com/PortMidi/portmidi.git
            GIT_TAG        v2.0.4
        )
        # PortMidi puts CMAKE_OSX_DEPLOYMENT_TARGET 10.9 in the cache when
        # it is not there, and the next configure would then build all of
        # Amiberry for 10.9. The app's own value goes in first.
        set(CMAKE_OSX_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}" CACHE STRING "Minimum macOS version")
        FetchContent_MakeAvailable(portmidi)
        target_include_directories(${PROJECT_NAME} PRIVATE
            "${portmidi_SOURCE_DIR}/pm_common" "${portmidi_SOURCE_DIR}/porttime")
    endif()
else()
    find_package(SDL3 CONFIG REQUIRED)
    find_package(SDL3_image CONFIG REQUIRED)
    find_package(FLAC REQUIRED)
    if(USE_MPG123)
        find_package(mpg123 REQUIRED)
        target_compile_definitions(${PROJECT_NAME} PRIVATE HAVE_MPG123)
    endif()
    find_package(PNG REQUIRED)
    find_package(ZLIB REQUIRED)
    find_package(CURL REQUIRED)
    find_package(nlohmann_json CONFIG REQUIRED)
endif()

# mpg123: MP3 audio tracks in CD images and the MHI MP3 decoder. After the
# platform sections, which have made BUILD_SHARED_LIBS OFF.
if(USE_MPG123 AND AMIBERRY_DEPS_FROM_SOURCE)
    set(BUILD_LIBOUT123 OFF CACHE BOOL "Build libout123" FORCE)
    # The official release tarball; the git mirror publishes no tags.
    set(_mpg123_url https://www.mpg123.de/download/mpg123-1.33.7.tar.bz2)
    set(_mpg123_hash SHA256=31d0e35a4ca567ec9b5ebda6c3062bb4435d6d3eacd6ef0d95cadd7854dc03ee)
    amiberry_record_source_component(mpg123
        VERSION 1.33.7 LICENCE LGPL-2.1-or-later URL ${_mpg123_url} URL_HASH ${_mpg123_hash})
    FetchContent_Declare(
        mpg123
        URL      ${_mpg123_url}
        URL_HASH ${_mpg123_hash}
        ${AMIBERRY_URL_TIMESTAMP}
        SOURCE_SUBDIR  ports/cmake
        PATCH_COMMAND  ${CMAKE_COMMAND} -DMPG123_SOURCE_DIR=<SOURCE_DIR>
                       -P "${CMAKE_SOURCE_DIR}/cmake/mpg123_fix_android.cmake"
    )
    FetchContent_MakeAvailable(mpg123)
    target_compile_definitions(${PROJECT_NAME} PRIVATE HAVE_MPG123)
    # The target exports only its build directory; the public headers stay
    # in the source tree.
    target_include_directories(${PROJECT_NAME} PRIVATE "${mpg123_SOURCE_DIR}/src/include")
endif()

if (USE_ZSTD)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_ZSTD)

    # Android, iOS and MACOS_DEPS_FROM_SOURCE get zstd via FetchContent
    # above. Prefer its CMake target.
    if(AMIBERRY_DEPS_FROM_SOURCE)
        if(TARGET libzstd_static)
            target_include_directories(${PROJECT_NAME} PRIVATE "${zstd_SOURCE_DIR}/lib")
            target_link_libraries(${PROJECT_NAME} PRIVATE libzstd_static)
        elseif(TARGET zstd)
            target_include_directories(${PROJECT_NAME} PRIVATE "${zstd_SOURCE_DIR}/lib")
            target_link_libraries(${PROJECT_NAME} PRIVATE zstd)
        else()
            message(STATUS "ZSTD enabled but zstd target was not created - CHD compressed disk images will not be supported")
        endif()
    else()
        find_helper(ZSTD libzstd zstd.h zstd)
        if(NOT ZSTD_FOUND)
            message(STATUS "ZSTD library not found - CHD compressed disk images will not be supported")
        else()
            target_include_directories(${PROJECT_NAME} PRIVATE ${ZSTD_INCLUDE_DIRS})
            target_link_libraries(${PROJECT_NAME} PRIVATE ${ZSTD_LIBRARIES})
        endif()
    endif()
endif ()

# libserialport find/link fallback is for desktop builds.
# On Android, libserialport is built via FetchContent above and linked via the 'serialport' target;
# running FindHelper can inject a raw '-lserialport' link flag, which fails on the NDK.
if (USE_LIBSERIALPORT AND NOT ANDROID)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_LIBSERIALPORT)
    if(WIN32 OR MACOS_DEPS_FROM_SOURCE)
        # vcpkg has no libserialport port, and upstream builds only with
        # autotools or MSBuild, so its few C files are compiled here.
        include(FetchContent)
        FetchContent_Declare(
            libserialport
            GIT_REPOSITORY https://github.com/sigrokproject/libserialport
            GIT_TAG        bc8f88ef3399b76da7992a99badebada419d0e19 # libserialport-0.1.2
        )
        FetchContent_MakeAvailable(libserialport)
        if(WIN32)
            # LIBSERIALPORT_MSBUILD selects the configuration that needs no
            # generated config.h.
            add_library(serialport STATIC
                ${libserialport_SOURCE_DIR}/serialport.c
                ${libserialport_SOURCE_DIR}/timing.c
                ${libserialport_SOURCE_DIR}/windows.c)
            target_compile_definitions(serialport PRIVATE LIBSERIALPORT_MSBUILD)
            target_link_libraries(serialport PRIVATE setupapi cfgmgr32)
        else()
            # macOS: the config.h that upstream's configure writes there.
            amiberry_record_source_component(libserialport
                VERSION 0.1.2 LICENCE LGPL-3.0-or-later
                GIT_REPOSITORY https://github.com/sigrokproject/libserialport
                GIT_TAG bc8f88ef3399b76da7992a99badebada419d0e19)
            file(CONFIGURE OUTPUT "${libserialport_BINARY_DIR}/config/config.h" CONTENT
"#define SP_PACKAGE_VERSION_MAJOR 0
#define SP_PACKAGE_VERSION_MINOR 1
#define SP_PACKAGE_VERSION_MICRO 2
#define SP_PACKAGE_VERSION_STRING \"0.1.2\"
#define SP_LIB_VERSION_CURRENT 1
#define SP_LIB_VERSION_REVISION 1
#define SP_LIB_VERSION_AGE 1
#define SP_LIB_VERSION_STRING \"1:1:1\"
#define SP_API __attribute__((visibility(\"default\")))
#define SP_PRIV __attribute__((visibility(\"hidden\")))
#define HAVE_REALPATH 1
#define HAVE_SYS_FILE_H 1
#define HAVE_FLOCK 1
#define HAVE_CLOCK_GETTIME 1
#define HAVE_STRUCT_TERMIOS_C_ISPEED 1
#define HAVE_STRUCT_TERMIOS_C_OSPEED 1
#define HAVE_TERMIOS_SPEED 1
")
            add_library(serialport STATIC
                ${libserialport_SOURCE_DIR}/serialport.c
                ${libserialport_SOURCE_DIR}/timing.c
                ${libserialport_SOURCE_DIR}/macosx.c)
            target_compile_definitions(serialport PRIVATE LIBSERIALPORT_ATBUILD)
            target_include_directories(serialport PRIVATE "${libserialport_BINARY_DIR}/config")
            target_link_libraries(serialport PRIVATE "-framework IOKit" "-framework CoreFoundation")
        endif()
        target_include_directories(serialport PUBLIC ${libserialport_SOURCE_DIR})
        target_link_libraries(${PROJECT_NAME} PRIVATE serialport)
    else()
        find_helper(LIBSERIALPORT libserialport libserialport.h serialport)
        if(TARGET serialport)
            target_link_libraries(${PROJECT_NAME} PRIVATE serialport)
        elseif(LIBSERIALPORT_FOUND AND LIBSERIALPORT_LIBRARIES)
            target_link_libraries(${PROJECT_NAME} PRIVATE ${LIBSERIALPORT_LIBRARIES})
        else()
            message(STATUS "LibSerialPort enabled but library was not found")
        endif()
    endif()
endif ()

if (USE_PORTMIDI)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_PORTMIDI)
    find_helper(PORTMIDI portmidi portmidi.h portmidi)
    if(TARGET portmidi)
        target_link_libraries(${PROJECT_NAME} PRIVATE portmidi)
    elseif(PORTMIDI_FOUND AND PORTMIDI_LIBRARIES)
        target_link_libraries(${PROJECT_NAME} PRIVATE ${PORTMIDI_LIBRARIES})
    else()
        message(STATUS "PortMidi enabled but library was not found")
    endif()
endif ()

if (USE_LIBMPEG2)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_LIBMPEG2)
    if(AMIBERRY_DEPS_FROM_SOURCE)
        # libmpeg2 has no CMake build: its two libraries are compiled here
        # from the release tarball, in portable C (no ARCH_* accelerations).
        include(FetchContent)
        set(_libmpeg2_url https://download.videolan.org/contrib/libmpeg2/libmpeg2-0.5.1.tar.gz)
        set(_libmpeg2_hash SHA256=dee22e893cb5fc2b2b6ebd60b88478ab8556cb3b93f9a0d7ce8f3b61851871d4)
        amiberry_record_source_component(libmpeg2
            VERSION 0.5.1 LICENCE GPL-2.0-or-later URL ${_libmpeg2_url} URL_HASH ${_libmpeg2_hash})
        FetchContent_Declare(
            libmpeg2
            URL      ${_libmpeg2_url}
            URL_HASH ${_libmpeg2_hash}
            ${AMIBERRY_URL_TIMESTAMP}
            # No CMakeLists.txt there, so MakeAvailable only unpacks it.
            SOURCE_SUBDIR  no-cmake-build
        )
        FetchContent_MakeAvailable(libmpeg2)
        file(CONFIGURE OUTPUT "${libmpeg2_BINARY_DIR}/config/config.h"
            CONTENT "#define HAVE_BUILTIN_EXPECT 1\n#define ATTRIBUTE_ALIGNED_MAX 64\n")
        set(_mpeg2_src "${libmpeg2_SOURCE_DIR}/libmpeg2")
        add_library(mpeg2 STATIC
            ${_mpeg2_src}/alloc.c ${_mpeg2_src}/cpu_accel.c ${_mpeg2_src}/cpu_state.c
            ${_mpeg2_src}/decode.c ${_mpeg2_src}/header.c ${_mpeg2_src}/idct.c
            ${_mpeg2_src}/motion_comp.c ${_mpeg2_src}/slice.c)
        add_library(mpeg2convert STATIC ${_mpeg2_src}/convert/rgb.c ${_mpeg2_src}/convert/uyvy.c)
        foreach(_mpeg2_target mpeg2 mpeg2convert)
            target_include_directories(${_mpeg2_target} PRIVATE
                "${libmpeg2_BINARY_DIR}/config" "${libmpeg2_SOURCE_DIR}/include" "${_mpeg2_src}")
        endforeach()
        # Amiberry includes "mpeg2dec/mpeg2.h", the installed layout.
        file(COPY "${libmpeg2_SOURCE_DIR}/include/mpeg2.h" "${libmpeg2_SOURCE_DIR}/include/mpeg2convert.h"
            DESTINATION "${libmpeg2_BINARY_DIR}/include/mpeg2dec")
        target_include_directories(${PROJECT_NAME} PRIVATE "${libmpeg2_BINARY_DIR}/include")
        target_link_libraries(${PROJECT_NAME} PRIVATE mpeg2 mpeg2convert)
    else()
        find_helper(LIBMPEG2_CONVERT libmpeg2convert mpeg2convert.h mpeg2convert)
        find_helper(LIBMPEG2 libmpeg2 mpeg2.h mpeg2)
        target_link_libraries(${PROJECT_NAME} PRIVATE ${LIBMPEG2_LIBRARIES} ${LIBMPEG2_CONVERT_LIBRARIES})
    endif()
endif ()

if (USE_LIBENET)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_LIBENET)
    if(TARGET enet)
        # Built from source above (Android, MACOS_DEPS_FROM_SOURCE).
        target_link_libraries(${PROJECT_NAME} PRIVATE enet)
    else()
        find_helper(LIBENET libenet enet/enet.h enet)
        if(NOT LIBENET_FOUND)
            message(STATUS "LibENET library not found - network emulation will not be supported")
        else()
            target_include_directories(${PROJECT_NAME} PRIVATE ${LIBENET_INCLUDE_DIRS})
            target_link_libraries(${PROJECT_NAME} PRIVATE ${LIBENET_LIBRARIES})
        endif()
    endif()
endif ()

if (USE_86BOX)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_86BOX)
endif ()

if (USE_PPC)
    target_compile_definitions(${PROJECT_NAME} PRIVATE WITH_PPC)
endif()

if (USE_86BOX OR USE_PPC)
    target_compile_definitions(${PROJECT_NAME} PRIVATE WITH_QEMU_CPU)
endif()

if (USE_PPC AND USE_QEMU_PPC)
    target_compile_definitions(${PROJECT_NAME} PRIVATE WITH_QEMU_PPC)
endif()

# Add libpcap for uaenet (Linux/macOS)
if (USE_UAENET_PCAP)
    find_path(PCAP_INCLUDE_DIR pcap.h)
    find_library(PCAP_LIBRARY pcap)
    if (PCAP_INCLUDE_DIR AND PCAP_LIBRARY)
        message(STATUS "Found libpcap: ${PCAP_LIBRARY}")
        target_include_directories(${PROJECT_NAME} PRIVATE ${PCAP_INCLUDE_DIR})
        target_link_libraries(${PROJECT_NAME} PRIVATE ${PCAP_LIBRARY})
        target_compile_definitions(${PROJECT_NAME} PRIVATE WITH_UAENET_PCAP)
    else()
        message(FATAL_ERROR "libpcap not found. Please install libpcap-dev (Linux) or brew install libpcap (macOS)")
    endif()
endif()

# Add TAP backend for uaenet (Linux only, no library dependencies)
if (USE_UAENET_TAP)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(${PROJECT_NAME} PRIVATE WITH_UAENET_TAP)
        message(STATUS "TAP uaenet backend enabled")
    else()
        message(STATUS "TAP uaenet backend not available (Linux only)")
    endif()
endif()

# SDL3 include dirs: FetchContent builds may not provide SDL3::SDL3.
set(_SDL_INCLUDE_DIRS "")
if(TARGET SDL3::SDL3)
    get_target_property(_SDL_INCLUDE_DIRS SDL3::SDL3 INTERFACE_INCLUDE_DIRECTORIES)
elseif(TARGET SDL3-static)
    get_target_property(_SDL_INCLUDE_DIRS SDL3-static INTERFACE_INCLUDE_DIRECTORIES)
elseif(TARGET SDL3)
    get_target_property(_SDL_INCLUDE_DIRS SDL3 INTERFACE_INCLUDE_DIRECTORIES)
endif()
if(_SDL_INCLUDE_DIRS)
    target_include_directories(${PROJECT_NAME} PRIVATE ${_SDL_INCLUDE_DIRS})
endif()

# SDL3_image include dirs: FetchContent builds need the include path for <SDL3_image/SDL_image.h>.
if(ANDROID AND DEFINED sdl3_image_SOURCE_DIR)
    target_include_directories(${PROJECT_NAME} PRIVATE "${sdl3_image_SOURCE_DIR}/include")
endif()

# ImGui: everywhere but the native Apple apps and the Android app
# (AMIBERRY_IMGUI).
if(AMIBERRY_IMGUI)
    target_compile_definitions(${PROJECT_NAME} PRIVATE USE_IMGUI)
else()
    # The ImGui overlay and on-screen keyboard calls become inert
    # (imgui_overlay.h, imgui_osk.h).
    target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_NO_IMGUI)
endif()

set(libmt32emu_SHARED FALSE)
add_subdirectory(external/mt32emu)
add_subdirectory(external/lhasa)
if(NOT IOS)
    add_subdirectory(external/floppybridge)
endif()
add_subdirectory(external/capsimage)
# Keep the plugin filenames Amiberry's loader expects (libCAPSImg.dll on
# Windows, libcapsimage.so/.dylib elsewhere), without version suffixes.
if(WIN32)
    set_target_properties(CAPSImage PROPERTIES OUTPUT_NAME CAPSImg PREFIX "lib")
else()
    set_target_properties(CAPSImage PROPERTIES OUTPUT_NAME capsimage)
endif()
set_property(TARGET CAPSImage PROPERTY VERSION)
set_property(TARGET CAPSImage PROPERTY SOVERSION)

# Prefer imported targets from CONFIG mode (vcpkg), fall back to MODULE variables.
# On Android, SDL3_image is already linked via the FetchContent target.
if(ANDROID)
    set(_SDL_IMAGE_LIB "")
elseif(TARGET SDL3_image::SDL3_image)
    set(_SDL_IMAGE_LIB SDL3_image::SDL3_image)
elseif(SDL3_IMAGE_LIBRARIES)
    set(_SDL_IMAGE_LIB ${SDL3_IMAGE_LIBRARIES})
else()
    set(_SDL_IMAGE_LIB SDL3_image)
endif()

# SDL3 itself, which also reached the link through ImGui's static library
# (the native Apple apps build without it). iOS links its static SDL3 above.
if(NOT ANDROID AND NOT IOS AND TARGET SDL3::SDL3)
    target_link_libraries(${PROJECT_NAME} PRIVATE SDL3::SDL3)
endif()

# Direct target linking preserves transitive includes and compile definitions.
target_link_libraries(${PROJECT_NAME} PRIVATE
    mt32emu
    lhasa
    ZLIB::ZLIB
    nlohmann_json::nlohmann_json
    ${CMAKE_DL_LIBS}
)

if(_SDL_IMAGE_LIB)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${_SDL_IMAGE_LIB})
endif()

# CURL is used for self-update (not available on iOS)
if(TARGET CURL::libcurl)
    target_link_libraries(${PROJECT_NAME} PRIVATE CURL::libcurl)
    target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_HAS_CURL)
elseif(CURL_FOUND)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${CURL_LIBRARIES})
    target_compile_definitions(${PROJECT_NAME} PRIVATE AMIBERRY_HAS_CURL)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(NOT CURL_CONFIG_EXECUTABLE)
        find_program(CURL_CONFIG_EXECUTABLE NAMES curl-config)
    endif()
    if(CURL_CONFIG_EXECUTABLE)
        execute_process(
            COMMAND "${CURL_CONFIG_EXECUTABLE}" --ca
            RESULT_VARIABLE AMIBERRY_CURL_CONFIG_RESULT
            OUTPUT_VARIABLE AMIBERRY_CURL_CA_BUNDLE
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if(AMIBERRY_CURL_CONFIG_RESULT EQUAL 0
                AND IS_ABSOLUTE "${AMIBERRY_CURL_CA_BUNDLE}")
            target_compile_definitions(${PROJECT_NAME} PRIVATE
                    AMIBERRY_CURL_CA_BUNDLE="${AMIBERRY_CURL_CA_BUNDLE}")
        endif()
    endif()
endif()

if (NOT ANDROID AND NOT WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE pthread)
endif()

# llvm-mingw (clang) on Windows does not auto-link winpthread.
if (WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE winpthread)
endif()

if(TARGET FLAC::FLAC)
    target_link_libraries(${PROJECT_NAME} PRIVATE FLAC::FLAC)
elseif(TARGET FLAC)
    target_link_libraries(${PROJECT_NAME} PRIVATE FLAC)
elseif(FLAC_FOUND)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${FLAC_LIBRARIES})
endif()

if(TARGET PNG::PNG)
    target_link_libraries(${PROJECT_NAME} PRIVATE PNG::PNG)
elseif(TARGET png_static)
    target_link_libraries(${PROJECT_NAME} PRIVATE png_static)
elseif(TARGET png)
    target_link_libraries(${PROJECT_NAME} PRIVATE png)
elseif(PNG_FOUND)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${PNG_LIBRARIES})
endif()

if(USE_MPG123)
    if(TARGET MPG123::libmpg123)
        target_link_libraries(${PROJECT_NAME} PRIVATE MPG123::libmpg123)
    elseif(TARGET libmpg123)
        target_link_libraries(${PROJECT_NAME} PRIVATE libmpg123)
    elseif(mpg123_FOUND)
        target_link_libraries(${PROJECT_NAME} PRIVATE ${mpg123_LIBRARIES})
    elseif(MPG123_FOUND)
        target_link_libraries(${PROJECT_NAME} PRIVATE ${MPG123_LIBRARIES})
    endif()
endif()

if(TARGET libzstd_static)
    target_link_libraries(${PROJECT_NAME} PRIVATE libzstd_static)
elseif(TARGET zstd)
    target_link_libraries(${PROJECT_NAME} PRIVATE zstd)
elseif(ZSTD_FOUND)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${ZSTD_LIBRARIES})
endif()

if(ANDROID)
    target_link_libraries(${PROJECT_NAME} PRIVATE log android)
endif()

if(AMIBERRY_IMGUI)
    set(IMGUI_USE_OPENGL "${USE_OPENGL}" CACHE BOOL "Build ImGui OpenGL3 backend" FORCE)
    set(IMGUI_USE_VULKAN "${USE_VULKAN}" CACHE BOOL "Build ImGui Vulkan backend" FORCE)
    add_subdirectory(external/imgui)
    target_link_libraries(${PROJECT_NAME} PRIVATE imgui)
endif()

# Native File Dialog Extended (NFD) — OS-native open/save/folder dialogs.
# Excluded on Android (own Kotlin UI) and Haiku (unsupported by NFD).
# Gracefully skipped when the submodule is not initialized (plain git clone
# without --recursive, or GitHub source archives), or when Linux build deps
# (dbus-1) are missing — falls back to the built-in ImGuiFileDialog.
set(NFD_AVAILABLE OFF)
if(NOT ANDROID AND NOT IOS AND NOT CMAKE_SYSTEM_NAME STREQUAL "Haiku"
        AND EXISTS "${CMAKE_SOURCE_DIR}/external/nativefiledialog-extended/CMakeLists.txt")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(NFD_DBUS dbus-1)
            pkg_check_modules(NFD_WAYLAND QUIET wayland-client)
        endif()
        if(NOT NFD_DBUS_FOUND)
            message(STATUS "NFD: dbus-1 not found — native file dialogs disabled (install libdbus-1-dev)")
        else()
            set(NFD_AVAILABLE ON)
            if(NOT NFD_WAYLAND_FOUND)
                set(NFD_WAYLAND OFF CACHE BOOL "Wayland not available" FORCE)
            endif()
        endif()
    else()
        set(NFD_AVAILABLE ON)
    endif()
elseif(NOT ANDROID AND NOT CMAKE_SYSTEM_NAME STREQUAL "Haiku")
    message(STATUS "NFD submodule not found — native file dialogs disabled (use git submodule update --init --recursive)")
endif()
if(NFD_AVAILABLE)
    set(NFD_PORTAL ON CACHE BOOL "Use xdg-desktop-portal on Linux (avoids GTK dep)" FORCE)
    set(NFD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(NFD_INSTALL OFF CACHE BOOL "" FORCE)
    set(NFD_USE_ALLOWEDCONTENTTYPES_IF_AVAILABLE OFF CACHE BOOL "Use legacy allowedFileTypes for broader macOS compat" FORCE)
    set(NFD_OVERRIDE_RECENT_WITH_DEFAULT ON CACHE BOOL "Always open in the specified default directory, not the last-used one" FORCE)
    set(BUILD_SHARED_LIBS_SAVED "${BUILD_SHARED_LIBS}")
    set(BUILD_SHARED_LIBS OFF)
    add_subdirectory(external/nativefiledialog-extended)
    set(BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS_SAVED}")
    target_link_libraries(${PROJECT_NAME} PRIVATE nfd)
    target_compile_definitions(${PROJECT_NAME} PRIVATE HAS_NFD)
endif()

# capsimage and floppybridge are plugins (not linked into amiberry) but are
# copied by post-build commands. Explicit dependencies ensure they are built.
if(IOS)
    add_dependencies(${PROJECT_NAME} CAPSImage)
else()
    add_dependencies(${PROJECT_NAME} floppybridge CAPSImage)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_library(UTIL_LIBRARY util)
    if(UTIL_LIBRARY)
        target_link_libraries(${PROJECT_NAME} PRIVATE ${UTIL_LIBRARY})
    endif()
    target_link_libraries(${PROJECT_NAME} PRIVATE rt)
elseif(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    find_library(UTIL_LIBRARY util REQUIRED)
    # REQUIRED will make sure the build fails earlier if libutil isn't found
    target_link_libraries(${PROJECT_NAME} PRIVATE ${UTIL_LIBRARY})
elseif(CMAKE_SYSTEM_NAME STREQUAL "Haiku")
    target_link_libraries(${PROJECT_NAME} PRIVATE network bsd)
endif()

# Platform system libraries must come AFTER all other dependencies so that
# static libs (enet, etc.) can resolve their system library references.
if(AMIBERRY_PLATFORM_LIBS)
    target_link_libraries(${PROJECT_NAME} PRIVATE ${AMIBERRY_PLATFORM_LIBS})
endif()

amiberry_write_source_components()
