# Cross-compile-safe replacement for tools/make_blob.cpp (runs on the build host via cmake -P).
#   cmake -DIN=<file> -DOUT=<out.cpp> -DHEADER=<hdr> -DARRAY=<name> -DSIZE=<sizeName> -P cmake/MakeBlob.cmake
file(READ "${IN}" _hex HEX)
string(LENGTH "${_hex}" _hex_len)
if(_hex_len EQUAL 0)
    message(FATAL_ERROR "MakeBlob.cmake: ${IN} is empty")
endif()
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " _bytes "${_hex}")
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f], ){16})" "    \\1\n" _formatted "${_bytes}")
file(WRITE "${OUT}" "// Generated from ${IN} by cmake/MakeBlob.cmake. Do not edit.\n#include \"${HEADER}\"\n\nconst unsigned char ${ARRAY}[] = {\n${_formatted}\n};\nconst std::size_t ${SIZE} = sizeof(${ARRAY});\n")
