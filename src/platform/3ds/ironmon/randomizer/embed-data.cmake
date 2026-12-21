# ironmon-3ds: embeds every file under randomizer/data (offsets ini, text table, IPS patches, custom names, all
# copied from the UPR ZX 4.6.1 jar) into one C header: byte arrays plus a {name, data, size} table.
# cmake -DDIR=<randomizer/data> -DOUT=<file.h> -P embed-data.cmake
file(GLOB_RECURSE files RELATIVE "${DIR}" "${DIR}/*")
list(SORT files)
set(body "/* Generated from randomizer/data by embed-data.cmake. Do not edit. */\n#include <stddef.h>\n")
set(table "")
set(i 0)
foreach(rel IN LISTS files)
  file(READ "${DIR}/${rel}" hex HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
  file(SIZE "${DIR}/${rel}" size)
  string(APPEND body "static const unsigned char IRONMON_UPR_DATA_${i}[] = {${hex}0x00};\n")
  string(APPEND table "\t{ \"${rel}\", IRONMON_UPR_DATA_${i}, ${size} },\n")
  math(EXPR i "${i} + 1")
endforeach()
string(APPEND body "static const struct { const char* name; const unsigned char* data; size_t size; } IRONMON_UPR_DATA[] = {\n${table}\t{ NULL, NULL, 0 }\n};\n")
file(WRITE "${OUT}" "${body}")
