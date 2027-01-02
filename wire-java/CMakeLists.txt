# The Java machine (HotSpot or Basalt Shim) loaded through JNI. Added only when a JDK with jni.h is found.
basalt_module(wire-java
    SOURCES
        src/ElfSearchPath.cpp
        src/JavaArchive.cpp
        src/JavaDownload.cpp
        src/JavaInstall.cpp
        src/JavaMachine.cpp
        src/JavaPackages.cpp
        src/JavaStart.cpp
        src/JavaVendors.cpp
        src/MuslLibraryName.cpp
        src/Tar.cpp
    DEPENDS basalt::wire-common
    PRIVATE_DEPENDS basalt::wire-auth basalt::wire-io basalt::monocypher
)
target_include_directories(wire-java SYSTEM PUBLIC ${BASALT_JNI_INCLUDE_DIR} ${BASALT_JNI_INCLUDE_DIR}/linux
                                                   ${BASALT_JNI_INCLUDE_DIR}/darwin ${BASALT_JNI_INCLUDE_DIR}/win32
                                                   ${BASALT_JNI_INCLUDE_DIR}/freebsd)
target_link_libraries(wire-java PUBLIC ${CMAKE_DL_LIBS})
if(ANDROID)
    # Termux, the only source of a Java for Android, packs with xz
    find_package(LibLZMA REQUIRED)
    target_link_libraries(wire-java PRIVATE LibLZMA::LibLZMA)
endif()

basalt_test(wire-java-test
    SOURCES test/JavaInstallTest.cpp
    DEPENDS basalt::wire-java
)

if(TARGET wire-java-test)
    target_include_directories(wire-java-test PRIVATE src)
    target_compile_definitions(wire-java-test
        PRIVATE BASALT_TEST_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/test-data")
endif()
