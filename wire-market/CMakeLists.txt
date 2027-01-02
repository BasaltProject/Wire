basalt_module(wire-market
    SOURCES
        src/Marketplace.cpp
        src/MarketDesk.cpp
        src/MarketState.cpp
    DEPENDS basalt::wire-common basalt::wire-plugins
    PRIVATE_DEPENDS basalt::wire-auth basalt::wire-io
)

basalt_test(wire-market-test
    SOURCES test/MarketplaceTest.cpp
    DEPENDS basalt::wire-market basalt::wire-io
)

if(TARGET wire-market-test)
    target_compile_definitions(wire-market-test
        PRIVATE BASALT_TEST_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/test-data")
endif()
