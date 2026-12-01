# Writes the header that carries the FM patch files under this folder inside the app:
#     cmake -DROOT=<this folder> -DOUT=<header> -P embed.cmake
# Run by the build (native/CMakeLists.txt) whenever a file here changes; nothing it writes is kept in git.

include(${CMAKE_CURRENT_LIST_DIR}/files.cmake)
fm_preset_files(files "${ROOT}")

set(body "")
set(table "")
set(n 0)
foreach(f IN LISTS files)
    file(RELATIVE_PATH rel "${ROOT}" "${f}")
    string(REGEX MATCH "[^ -~]" odd "${rel}")
    if(odd)
        message(FATAL_ERROR "A file name under ${ROOT} must be plain ASCII: ${rel}")
    endif()
    string(REPLACE "\\" "\\\\" rel "${rel}")
    string(REPLACE "\"" "\\\"" rel "${rel}")
    file(READ "${f}" hex HEX)
    string(REGEX REPLACE "(................................................................................)" "\\1\n" hex "${hex}")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
    string(APPEND body "const unsigned char f${n}[] = {\n${hex}\n};\n")
    string(APPEND table "    {\"${rel}\", f${n}, sizeof f${n}},\n")
    math(EXPR n "${n} + 1")
endforeach()

file(WRITE "${OUT}.tmp" "// Written by native/presets/fm/embed.cmake from the files in that folder, at build time.

namespace fm_bank_files {

${body}
struct File {
    const char*          path;    // the mode's folder first
    const unsigned char* bytes;
    unsigned             size;
};

const File FILES[] = {
${table}};

}  // namespace fm_bank_files
")
# Only a changed header is touched, so a re-run that changes nothing recompiles nothing.
file(COPY_FILE "${OUT}.tmp" "${OUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUT}.tmp")
