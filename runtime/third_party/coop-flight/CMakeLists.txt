# coop-flight: the co-op flight recorder of coop-anything (MIT, tools/flight/cpp, C++17, standard library only), vendored unchanged but for Recorder::setSchema
# (noted at the top of cofr.h and cofr.cpp; clean under /W4). Its tests, example and CMakeLists are not vendored. src/net/coop_flight.cpp (nxrt/coop_flight.h)
# is the runtime's one recorder; the channel taps, the dumps and the crash handler call it.
add_library(nxrt_coop_flight STATIC cofr.cpp)
target_include_directories(nxrt_coop_flight PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(nxrt_coop_flight PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if(MSVC)
    target_compile_options(nxrt_coop_flight PRIVATE /W4)
endif()