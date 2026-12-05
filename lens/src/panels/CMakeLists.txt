# The nine panels lens ships, each a module (src/model/module.hpp): one
# object library, so none of them can be dropped by the linker for want of
# a reference -- each registers itself from a static object.
lens_module(lens-panels
    "${CMAKE_CURRENT_SOURCE_DIR}/help.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/transcript.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/solutions.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/inspector.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/source.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/image.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/catalogue.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/diagnostics.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/trace.cpp"
)
