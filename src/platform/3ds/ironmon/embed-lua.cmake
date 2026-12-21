# ironmon-3ds: turns a Lua source file into a C header holding it as a NUL-terminated char array.
# cmake -DIN=<file.lua> -DOUT=<file.h> -DNAME=<array name> -P embed-lua.cmake
file(READ "${IN}" hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
get_filename_component(base "${IN}" NAME)
file(WRITE "${OUT}" "/* Generated from ${base} by embed-lua.cmake. Do not edit. */\nstatic const char ${NAME}[] = {${hex}0x00};\n")
