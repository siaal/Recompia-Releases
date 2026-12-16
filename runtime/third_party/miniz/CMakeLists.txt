# miniz 3.0.2 (MIT, https://github.com/richgel999/miniz, release amalgamation miniz.c/miniz.h, unchanged; THIRD_PARTY_NOTICES.md): zlib
# streams for the game's save repair (games/pkp/core/pkp_save_uuid.cpp) and in-memory zips for the world server's gather-logs
# (games/pkp/world/shared/pkp_world_log_files.cpp). Time and stdio are compiled out: zip entries carry no date, and zips are built in
# memory only (the callers write the file themselves, with UTF-8 paths).
add_library(nxrt_miniz STATIC miniz.c)
target_include_directories(nxrt_miniz PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(nxrt_miniz PUBLIC MINIZ_NO_TIME MINIZ_NO_STDIO MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_compile_definitions(nxrt_miniz PRIVATE _CRT_SECURE_NO_WARNINGS)
