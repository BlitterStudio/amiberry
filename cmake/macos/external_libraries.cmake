# FFmpeg and OpenSSL built from source for macOS (MACOS_DEPS_FROM_SOURCE).
#
# Neither has a CMake build, so they are configured with their own scripts
# through ExternalProject and installed as static libraries into
# AMIBERRY_MACOS_DEPS_DIR. Each install goes into a directory named after the
# version, the architecture and a hash of its configure options; a directory
# that holds a finished install is used as it is, so CI keeps that folder in
# its cache and builds them only when one of those changes.
#
# One architecture per build: the Intel and Apple silicon slices are built
# separately and merged into the universal app afterwards. Building for an
# architecture other than the build machine's cross-compiles.
#
# The functions set, in the caller's scope:
#   AMIBERRY_<NAME>_INCLUDE_DIR  headers (exists once the build has run)
#   AMIBERRY_<NAME>_LIBRARIES    static libraries and their system libraries
#   AMIBERRY_<NAME>_DEPENDS      the ExternalProject target to depend on, or
#                                empty when a finished install was found

include_guard(GLOBAL)
include(ExternalProject)

set(AMIBERRY_MACOS_DEPS_DIR "${CMAKE_BINARY_DIR}/macos-deps" CACHE PATH
    "Install folder for FFmpeg and OpenSSL built from source; keep it between builds to skip rebuilding them")

# Settings shared by both builds: architecture, SDK, minimum macOS, jobs.
function(_amiberry_macos_external_settings)
    set(archs ${CMAKE_OSX_ARCHITECTURES})
    if(NOT archs)
        set(archs ${CMAKE_SYSTEM_PROCESSOR})
    endif()
    list(LENGTH archs count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "MACOS_DEPS_FROM_SOURCE builds one architecture at a time (CMAKE_OSX_ARCHITECTURES is \"${CMAKE_OSX_ARCHITECTURES}\")")
    endif()
    if(archs STREQUAL "aarch64")
        set(archs arm64)
    endif()
    set(host ${CMAKE_HOST_SYSTEM_PROCESSOR})
    if(host STREQUAL "aarch64")
        set(host arm64)
    endif()

    # The SDK is passed as SDKROOT, which clang treats like -isysroot: the
    # default /usr/local include and library paths then point into the SDK,
    # so Homebrew's headers and libraries cannot leak into these builds.
    set(sdk "${CMAKE_OSX_SYSROOT}")
    if(NOT IS_ABSOLUTE "${sdk}")
        if(NOT sdk)
            set(sdk macosx)
        endif()
        execute_process(COMMAND xcrun --sdk "${sdk}" --show-sdk-path
            OUTPUT_VARIABLE sdk OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE result)
        if(NOT result EQUAL 0 OR NOT IS_DIRECTORY "${sdk}")
            message(FATAL_ERROR "Could not find the macOS SDK with xcrun")
        endif()
    endif()

    set(flags "")
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        list(APPEND flags "-mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
    endif()

    cmake_host_system_information(RESULT jobs QUERY NUMBER_OF_LOGICAL_CORES)

    set(EXT_ARCH "${archs}" PARENT_SCOPE)
    set(EXT_HOST_ARCH "${host}" PARENT_SCOPE)
    set(EXT_SDK "${sdk}" PARENT_SCOPE)
    set(EXT_FLAGS "${flags}" PARENT_SCOPE)
    set(EXT_JOBS "${jobs}" PARENT_SCOPE)
endfunction()

# Writes <script> that runs <command...> with the SDK and compiler set, each
# argument quoted for sh. A script keeps arguments with spaces intact, which
# ExternalProject's own command lines do not guarantee. The configure step
# depends on the script, so it is rewritten only when its text changes: a
# new timestamp alone would reconfigure, and so rebuild, the library.
function(_amiberry_write_configure_script script)
    set(line "")
    foreach(arg IN LISTS ARGN)
        string(REPLACE "'" "'\\''" arg "${arg}")
        string(APPEND line " '${arg}'")
    endforeach()
    set(text "#!/bin/sh\nset -e\nexport SDKROOT='${EXT_SDK}'\nexport CC='${CMAKE_C_COMPILER}'\nexec${line}\n")
    if(EXISTS "${script}")
        file(READ "${script}" old)
        if(old STREQUAL text)
            return()
        endif()
    endif()
    file(WRITE "${script}" "${text}")
endfunction()

# Install folder for <name> <version> built with <options>: an existing
# finished install of exactly that build is reused.
function(_amiberry_external_install_dir out name version)
    string(SHA1 hash "${EXT_ARCH};${EXT_SDK};${EXT_FLAGS};${CMAKE_C_COMPILER};${ARGN}")
    string(SUBSTRING "${hash}" 0 12 hash)
    set(${out} "${AMIBERRY_MACOS_DEPS_DIR}/${name}-${version}-${EXT_ARCH}-${hash}" PARENT_SCOPE)
endfunction()

function(amiberry_macos_ffmpeg)
    _amiberry_macos_external_settings()

    # Decoders and demuxers only: Amiberry reads genlock video files and
    # decodes the ZZ9000 SDK's media streams; it never encodes, filters or
    # opens network streams. No external codec libraries (FFmpeg's own
    # decoders cover what Amiberry asks for) and no GPL parts, so this
    # build is LGPL-2.1-or-later.
    set(options
        "--cc=${CMAKE_C_COMPILER}"
        --arch=${EXT_ARCH}
        --pkg-config=false
        --enable-static --disable-shared --enable-pic
        --disable-programs --disable-doc --disable-debug
        # --disable-autodetect also turns off threading; decode on threads.
        --disable-autodetect --enable-pthreads --enable-zlib
        --disable-network --disable-avdevice --disable-avfilter
        --disable-encoders --disable-muxers)
    foreach(flag IN LISTS EXT_FLAGS)
        list(APPEND options "--extra-cflags=${flag}" "--extra-ldflags=${flag}")
    endforeach()
    if(NOT EXT_ARCH STREQUAL EXT_HOST_ARCH)
        list(APPEND options --enable-cross-compile --target-os=darwin
            "--extra-cflags=-arch" "--extra-cflags=${EXT_ARCH}"
            "--extra-ldflags=-arch" "--extra-ldflags=${EXT_ARCH}")
    endif()
    if(EXT_ARCH STREQUAL "x86_64")
        # The x86 SIMD code is assembled with NASM. CMake's find_program
        # skips /usr/local here (CMAKE_IGNORE_PREFIX_PATH), so ask the shell.
        execute_process(COMMAND sh -c "command -v nasm"
            OUTPUT_VARIABLE nasm OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE result)
        if(result EQUAL 0 AND nasm)
            list(APPEND options "--x86asmexe=${nasm}")
        else()
            message(WARNING "nasm not found: FFmpeg is built without its x86 SIMD code and decodes slower")
            list(APPEND options --disable-x86asm)
        endif()
    endif()

    set(git_repository https://github.com/FFmpeg/FFmpeg.git)
    set(git_tag n9.1)
    string(REGEX REPLACE "^n" "" version "${git_tag}")
    _amiberry_external_install_dir(install_dir ffmpeg ${version} ${options})

    set(libraries "")
    foreach(lib avformat avcodec swscale swresample avutil)
        list(APPEND libraries "${install_dir}/lib/lib${lib}.a")
    endforeach()

    if(EXISTS "${install_dir}/.amiberry-complete")
        message(STATUS "FFmpeg ${version} (${EXT_ARCH}): using the build in ${install_dir}")
        set(depends "")
    else()
        message(STATUS "FFmpeg ${version} (${EXT_ARCH}): built from source into ${install_dir}")
        # ExternalProject keeps its stamp and build folders under
        # <prefix>/src, so the clone goes next to it, not there.
        set(prefix "${CMAKE_BINARY_DIR}/_ext/ffmpeg")
        set(script "${prefix}/configure.sh")
        _amiberry_write_configure_script("${script}"
            "${prefix}/source/configure" "--prefix=${install_dir}" ${options})
        ExternalProject_Add(amiberry_ffmpeg
            PREFIX "${prefix}"
            SOURCE_DIR "${prefix}/source"
            GIT_REPOSITORY ${git_repository}
            GIT_TAG        ${git_tag}
            GIT_SHALLOW TRUE
            GIT_PROGRESS FALSE
            UPDATE_DISCONNECTED TRUE
            CONFIGURE_COMMAND sh "${script}"
            BUILD_COMMAND make -j${EXT_JOBS}
            INSTALL_COMMAND make install
                COMMAND ${CMAKE_COMMAND} -E touch "${install_dir}/.amiberry-complete"
            BUILD_BYPRODUCTS ${libraries})
        ExternalProject_Add_StepDependencies(amiberry_ffmpeg configure "${script}")
        set(depends amiberry_ffmpeg)
    endif()
    amiberry_record_source_component(ffmpeg
        VERSION ${version} LICENCE LGPL-2.1-or-later
        GIT_REPOSITORY ${git_repository} GIT_TAG ${git_tag})

    set(AMIBERRY_FFMPEG_INCLUDE_DIR "${install_dir}/include" PARENT_SCOPE)
    set(AMIBERRY_FFMPEG_LIBRARIES ${libraries} z PARENT_SCOPE)
    set(AMIBERRY_FFMPEG_DEPENDS "${depends}" PARENT_SCOPE)
endfunction()

function(amiberry_macos_openssl)
    _amiberry_macos_external_settings()

    # libcrypto only (the ZZ9000 SDK's crypto offload); Amiberry's HTTPS
    # goes through the system's curl.
    set(options darwin64-${EXT_ARCH}-cc
        no-shared no-tests no-apps no-docs no-module
        ${EXT_FLAGS})

    set(git_repository https://github.com/openssl/openssl.git)
    set(git_tag openssl-3.5.10)
    string(REGEX REPLACE "^openssl-" "" version "${git_tag}")
    _amiberry_external_install_dir(install_dir openssl ${version} ${options})
    set(library "${install_dir}/lib/libcrypto.a")

    if(EXISTS "${install_dir}/.amiberry-complete")
        message(STATUS "OpenSSL ${version} (${EXT_ARCH}): using the build in ${install_dir}")
        set(depends "")
    else()
        message(STATUS "OpenSSL ${version} (${EXT_ARCH}): built from source into ${install_dir}")
        set(prefix "${CMAKE_BINARY_DIR}/_ext/openssl")
        set(script "${prefix}/configure.sh")
        _amiberry_write_configure_script("${script}"
            perl "${prefix}/source/Configure" ${options}
            "--prefix=${install_dir}" --libdir=lib "--openssldir=${install_dir}/ssl")
        ExternalProject_Add(amiberry_openssl
            PREFIX "${prefix}"
            SOURCE_DIR "${prefix}/source"
            GIT_REPOSITORY ${git_repository}
            GIT_TAG        ${git_tag}
            GIT_SHALLOW TRUE
            GIT_PROGRESS FALSE
            # The test and fuzzing suites are submodules; the library needs none.
            GIT_SUBMODULES ""
            UPDATE_DISCONNECTED TRUE
            CONFIGURE_COMMAND sh "${script}"
            BUILD_COMMAND make -j${EXT_JOBS} build_libs
            INSTALL_COMMAND make install_dev
                COMMAND ${CMAKE_COMMAND} -E touch "${install_dir}/.amiberry-complete"
            BUILD_BYPRODUCTS "${library}")
        ExternalProject_Add_StepDependencies(amiberry_openssl configure "${script}")
        set(depends amiberry_openssl)
    endif()

    set(AMIBERRY_OPENSSL_INCLUDE_DIR "${install_dir}/include" PARENT_SCOPE)
    set(AMIBERRY_OPENSSL_LIBRARIES "${library}" PARENT_SCOPE)
    set(AMIBERRY_OPENSSL_DEPENDS "${depends}" PARENT_SCOPE)
endfunction()
