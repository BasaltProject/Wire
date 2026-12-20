include(BasaltLuaAbi)

get_filename_component(_abi_dir ${CMAKE_CURRENT_SOURCE_DIR}/../wire-wasm/abi ABSOLUTE)

basalt_lua_abi(${_abi_dir} ${CMAKE_CURRENT_BINARY_DIR}/LuaAbiServer.cpp serverAbi server)
basalt_lua_abi(${_abi_dir} ${CMAKE_CURRENT_BINARY_DIR}/LuaAbiProxy.cpp proxyAbi proxy)

basalt_module(wire-lua
    SOURCES
        src/LuaArgs.cpp
        src/LuaCall.cpp
        src/LuaRef.cpp
        src/LuaFailure.cpp
        src/LuaGuest.cpp
        src/LuaProfile.cpp
        src/LuaSandbox.cpp
        src/LuaValues.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/LuaAbiServer.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/LuaAbiProxy.cpp
    DEPENDS basalt::wire-common basalt::wire-wasm
    PRIVATE_DEPENDS basalt::lua
)

basalt_test(wire-lua-call-test
    SOURCES
        test/LuaCallTest.cpp
    DEPENDS basalt::wire-lua
)

basalt_test(wire-lua-test
    SOURCES
        test/LuaTest.cpp
    DEPENDS basalt::wire-lua
)

basalt_test(wire-lua-abi-test
    SOURCES
        test/LuaAbiTest.cpp
    DEPENDS basalt::wire-lua
)
