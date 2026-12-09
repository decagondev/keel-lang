cmake_minimum_required(VERSION 3.25)  # script mode (BUG-0001)
# SUP-010 / ADR-0010: a compiler library's object code must not throw, catch, or carry RTTI.
#   cmake -DNM=<nm> -DARCHIVE=<libkeel_x.a> -P check_no_exceptions_rtti.cmake
execute_process(COMMAND ${NM} -A ${ARCHIVE} OUTPUT_VARIABLE syms RESULT_VARIABLE rc ERROR_QUIET)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "nm failed on ${ARCHIVE}")
endif()
set(bad "")
foreach(pattern
        " U __cxa_throw$" " U __cxa_allocate_exception$" " U __cxa_begin_catch$"
        " U __gxx_personality_v0$" " [VRDS] _ZTI" " [VRDS] _ZTS")
    string(REGEX MATCHALL "[^\n]*${pattern}[^\n]*" hits "${syms}")
    list(APPEND bad ${hits})
endforeach()
if(bad)
    list(JOIN bad "\n  " lines)
    message(FATAL_ERROR "exceptions or RTTI found in ${ARCHIVE}:\n  ${lines}")
endif()
message(STATUS "no exceptions or RTTI in ${ARCHIVE}")
