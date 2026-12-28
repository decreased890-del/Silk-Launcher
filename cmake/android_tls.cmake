# TLS 1.2 + Crypto for Android: Mbed TLS 3.6.4 and Mozilla's certificate bundle, built from source via CMake.
include(FetchContent)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(GEN_FILES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(mbedtls
    URL      https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.4/mbedtls-3.6.4.tar.bz2
    URL_HASH SHA256=ec35b18a6c593cf98c3e30db8b98ff93e8940a8c4e690e66b41dfc011d678110
)
FetchContent_MakeAvailable(mbedtls)
foreach(library mbedcrypto mbedx509 mbedtls)
    target_compile_definitions(${library} PUBLIC "MBEDTLS_USER_CONFIG_FILE=\"${CMAKE_CURRENT_LIST_DIR}/mbedtls_android_config.h\"")
endforeach()

set(falcon_cacert "${CMAKE_BINARY_DIR}/generated/falcon_cacert.inc")
add_custom_command(OUTPUT "${falcon_cacert}"
    COMMAND ${CMAKE_COMMAND} "-DIN=${CMAKE_SOURCE_DIR}/certs/cacert.pem" "-DOUT=${falcon_cacert}" -P "${CMAKE_CURRENT_LIST_DIR}/embed_certs.cmake"
    DEPENDS "${CMAKE_SOURCE_DIR}/certs/cacert.pem" "${CMAKE_CURRENT_LIST_DIR}/embed_certs.cmake"
    VERBATIM)
target_sources(falcon_base PRIVATE src/platform/tls_mbed.cpp src/platform/http1.cpp "${falcon_cacert}")
target_include_directories(falcon_base PRIVATE "${CMAKE_BINARY_DIR}/generated")
target_compile_definitions(falcon_base PUBLIC FALCON_USE_MBEDTLS=1)
target_link_libraries(falcon_base PUBLIC mbedtls mbedx509 mbedcrypto)
