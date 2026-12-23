# Record the GPL/LGPL libraries that are built from source and linked
# statically, for the release's source offer.
#
# A static library leaves no dylib in the app bundle, so
# packaging/sources/collect-third-party-sources.py cannot find it by scanning
# the bundle the way it finds Homebrew's dylibs. Each call adds one component
# to ${CMAKE_BINARY_DIR}/third-party-from-source.json, which `scan
# --from-source` reads. Permissively licensed libraries owe no source offer
# and are not recorded.
#
#   amiberry_record_source_component(<catalogue id>
#       VERSION <version> LICENCE <SPDX expression>
#       GIT_REPOSITORY <url> GIT_TAG <tag or commit> | URL <url> URL_HASH SHA256=<hash>)
#
# The id is the component's id in packaging/licences/catalogue.json.

set(AMIBERRY_SOURCE_COMPONENTS_FILE "${CMAKE_BINARY_DIR}/third-party-from-source.json")
set_property(GLOBAL PROPERTY AMIBERRY_SOURCE_COMPONENTS "")

function(amiberry_record_source_component id)
    cmake_parse_arguments(ARG "" "VERSION;LICENCE;GIT_REPOSITORY;GIT_TAG;URL;URL_HASH" "" ${ARGN})
    if(NOT ARG_VERSION OR NOT ARG_LICENCE)
        message(FATAL_ERROR "amiberry_record_source_component(${id}): VERSION and LICENCE are required")
    endif()
    set(json "{}")
    string(JSON json SET "${json}" id "\"${id}\"")
    string(JSON json SET "${json}" version "\"${ARG_VERSION}\"")
    string(JSON json SET "${json}" licence "\"${ARG_LICENCE}\"")
    if(ARG_GIT_REPOSITORY AND ARG_GIT_TAG)
        string(JSON json SET "${json}" git_repository "\"${ARG_GIT_REPOSITORY}\"")
        string(JSON json SET "${json}" git_ref "\"${ARG_GIT_TAG}\"")
    elseif(ARG_URL AND ARG_URL_HASH MATCHES "^SHA256=([0-9a-fA-F]+)$")
        string(JSON json SET "${json}" url "\"${ARG_URL}\"")
        string(JSON json SET "${json}" sha256 "\"${CMAKE_MATCH_1}\"")
    else()
        message(FATAL_ERROR "amiberry_record_source_component(${id}): give GIT_REPOSITORY and GIT_TAG, or URL and URL_HASH SHA256=")
    endif()
    set_property(GLOBAL APPEND PROPERTY AMIBERRY_SOURCE_COMPONENTS "${json}")
endfunction()

# Writes the file; called once all dependencies are declared. A build with
# nothing recorded writes an empty list, so a stale file from an earlier
# configure never survives.
function(amiberry_write_source_components)
    get_property(components GLOBAL PROPERTY AMIBERRY_SOURCE_COMPONENTS)
    set(list "[]")
    set(index 0)
    foreach(component IN LISTS components)
        string(JSON list SET "${list}" ${index} "${component}")
        math(EXPR index "${index} + 1")
    endforeach()
    set(json "{}")
    string(JSON json SET "${json}" schema 1)
    string(JSON json SET "${json}" components "${list}")
    file(WRITE "${AMIBERRY_SOURCE_COMPONENTS_FILE}" "${json}\n")
endfunction()
