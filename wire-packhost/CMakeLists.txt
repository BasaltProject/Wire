basalt_module(wire-packhost
    SOURCES
        src/PackCatalogue.cpp
        src/PackDownloads.cpp
        src/PackSettings.cpp
    DEPENDS basalt::wire-common basalt::wire-io basalt::wire-bedrock
    PRIVATE_DEPENDS basalt::wire-packs basalt::wire-multiversion basalt::mbedtls
)
