basalt_embed_text(wire-packs-tables
    NAMESPACE basalt::wire::packs::tables
    HEADER basalt/wire/packs/PackTables.hpp
    SUFFIX Json
    FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/renames.json
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/moves.json
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/lang_1.json
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/lang_2.json
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/slices.json
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/bedrock_textures_1.json
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/bedrock_textures_2.json
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/bedrock_sounds.json
)

basalt_module(wire-packs
    SOURCES
        src/Archive.cpp
        src/BedrockInput.cpp
        src/BedrockOutput.cpp
        src/Convert.cpp
        src/Flattening.cpp
        src/Image.cpp
        src/ItemModels.cpp
        src/LayoutSteps.cpp
        src/Merge.cpp
        src/PackJson.cpp
        src/PackMeta.cpp
        src/Slicing.cpp
        src/Tables.cpp
    DEPENDS basalt::wire-common basalt::wire-io
    PRIVATE_DEPENDS basalt::wire-packs-tables basalt::zlib
)

basalt_test(wire-packs-test
    SOURCES
        test/PackTest.cpp
    DEPENDS basalt::wire-packs
)

option(BASALT_BUILD_TOOLS "Build the developer tools that are not part of the server" OFF)
if(BASALT_BUILD_TOOLS)
    add_executable(basalt-pack-convert tools/Convert.cpp)
    target_link_libraries(basalt-pack-convert PRIVATE basalt::wire-packs basalt::warnings basalt::sanitizers
                                                      basalt::parity basalt::platform)
    set_target_properties(basalt-pack-convert PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
endif()
