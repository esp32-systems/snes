# *******************************************************************************************
# *******************************************************************************************
#
#       Name :      CMakeLists.txt
#       Purpose :   The library, as an ESP-IDF component. Its parts are in parts.cmake.
#       Date :      11th December 2026
#       Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
#
# *******************************************************************************************
# *******************************************************************************************
#
set(LIBDIR ${CMAKE_CURRENT_LIST_DIR})
if (NOT EXISTS ${LIBDIR}/../shared/environment/library.cmake)
    execute_process(COMMAND git submodule update --init source/shared WORKING_DIRECTORY ${LIBDIR}/../..)
endif()
include(${LIBDIR}/../shared/environment/library.cmake)
if (CMAKE_BUILD_EARLY_EXPANSION)
    return()                                                                        # (ESP-IDF was only asking what it needs.)
endif()
#
#       ESP-IDF turns jump tables off, and then an instruction is found by a dozen comparisons. The P4 can read words at any address,
#       and does with the last.
#
set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/snes/src/snes_memory.c ${CMAKE_CURRENT_LIST_DIR}/spc700/src/spc700.c
    ${CMAKE_CURRENT_LIST_DIR}/ppu/src/ppu_draw.c ${CMAKE_CURRENT_LIST_DIR}/ppu/src/ppu_ports.c
    PROPERTIES COMPILE_OPTIONS "-fjump-tables;-O2;-mno-strict-align")
#
#       56K of internal RAM is left for the SD card, USB and network : see COMFastMemory().
#
target_compile_definitions(${COMPONENT_LIB} PRIVATE FAST_LEFT=57344 FAST_ALWAYS=131072)
