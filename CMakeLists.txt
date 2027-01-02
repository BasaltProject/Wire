# Wire: the network layer shared by Basalt Server and Basalt Proxy.
#
# Builds standalone, and is also pulled in with add_subdirectory() by both consumers. Wire owns
# the shared cmake modules and vcpkg overlays, so whichever side is on top, these come from here.

cmake_minimum_required(VERSION 3.28)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

if(NOT DEFINED PROJECT_NAME)
    include(BasaltVcpkg)
    project(basalt-wire LANGUAGES C CXX)
    set(BASALT_WIRE_STANDALONE ON)
endif()

include(BasaltCcache)

option(BASALT_BUILD_TESTS "Build the test executables" ON)
option(BASALT_BUILD_BENCH "Build the benchmark executables" OFF)
option(BASALT_WERROR "Treat warnings as errors" OFF)
set(BASALT_SANITIZE "" CACHE STRING "Comma-separated sanitizers: address, undefined, thread")

if(NOT TARGET basalt_warnings)
    include(BasaltWarnings)
    include(BasaltParity)
    include(BasaltSanitizers)
    include(BasaltPlatform)
    include(BasaltModule)
    include(BasaltEmbed)
    include(BasaltWasmAbi)
    include(BasaltWasmHost)
    # The script half of basalt_embed_text(), named here so a consumer that pulled Wire in with
    # add_subdirectory() still finds it.
    set(BASALT_EMBED_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/cmake/BasaltEmbedText.cmake CACHE INTERNAL "")
    include(BasaltDependencies)

    if(BASALT_BUILD_TESTS)
        enable_testing()
    endif()
endif()

add_subdirectory(wire-common)
add_subdirectory(wire-nbt)
add_subdirectory(wire-text)
add_subdirectory(wire-io)
add_subdirectory(wire-packs)
add_subdirectory(wire-remote)
add_subdirectory(wire-protocol)
add_subdirectory(wire-auth)
add_subdirectory(wire-holder)
add_subdirectory(wire-chat)
add_subdirectory(wire-multiversion)
add_subdirectory(wire-plugins)
add_subdirectory(wire-market)
add_subdirectory(wire-wasm)
add_subdirectory(wire-lua)
add_subdirectory(wire-permissions)
add_subdirectory(wire-sqlite)
add_subdirectory(wire-config)
add_subdirectory(wire-storage)
add_subdirectory(wire-bedrock)
add_subdirectory(wire-packhost)

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/BasaltJni.cmake)
if(BASALT_JNI_INCLUDE_DIR)
    add_subdirectory(wire-java)
endif()
