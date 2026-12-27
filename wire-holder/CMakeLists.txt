basalt_module(wire-holder
    SOURCES
        src/Host.cpp
        src/Link.cpp
        src/Relay.cpp
        src/Supervisor.cpp
    DEPENDS basalt::wire-io
    PRIVATE_DEPENDS basalt::wire-auth basalt::wire-common
)

basalt_test(wire-holder-test
    SOURCES
        test/LinkTest.cpp
    DEPENDS basalt::wire-holder
)
