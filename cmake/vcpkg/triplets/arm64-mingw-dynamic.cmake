set(_amiberry_stock_triplet "${VCPKG_ROOT_DIR}/triplets/community/arm64-mingw-dynamic.cmake")
include("${_amiberry_stock_triplet}")
list(APPEND VCPKG_HASH_ADDITIONAL_FILES "${_amiberry_stock_triplet}")
unset(_amiberry_stock_triplet)

if(PORT STREQUAL "openssl")
    set(_amiberry_openssl_config "${CMAKE_CURRENT_LIST_DIR}/../openssl-config/10-mingwarm64.conf")
    list(APPEND VCPKG_HASH_ADDITIONAL_FILES "${_amiberry_openssl_config}")
    if(DEFINED CURRENT_BUILDTREES_DIR)
        # OpenSSL does not escape spaces in the config path in its generated Makefile.
        # Stage the file beside the port build, not in the Amiberry checkout.
        set(_amiberry_openssl_config_dir "${CURRENT_BUILDTREES_DIR}/amiberry-config")
        configure_file("${_amiberry_openssl_config}" "${_amiberry_openssl_config_dir}/10-mingwarm64.conf" COPYONLY)
        set(ENV{OPENSSL_LOCAL_CONFIG_DIR} "${_amiberry_openssl_config_dir}")
        unset(_amiberry_openssl_config_dir)
    endif()
    unset(_amiberry_openssl_config)
endif()
