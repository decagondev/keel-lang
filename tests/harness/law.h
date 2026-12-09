// LAW(id, text, property): a RapidCheck property registered as a doctest case named "<id>: <text>".
// The id must match a row in living/ASSURANCE_LEDGER.md. Cases per law: RC_PARAMS (ctest sets
// max_success=KEEL_LAW_CASES). A failure prints a RapidCheck reproduce string.
#pragma once
#include <doctest/doctest.h>
#include <rapidcheck.h>

#define LAW(id, text, ...)                                                                         \
    TEST_CASE(id ": " text) {                                                                      \
        CHECK(rc::check(id ": " text, __VA_ARGS__));                                               \
    }
