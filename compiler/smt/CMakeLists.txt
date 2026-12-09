# KEEL-043: cvc5 is optional (cmake/KeelCvc5.cmake); without it, a stand-in with no backend.
if(KEEL_HAVE_CVC5)
    set(KEEL_SMT_CVC5 src/cvc5.cpp)
else()
    set(KEEL_SMT_CVC5 src/cvc5_none.cpp)
endif()
keel_add_library(smt
    SOURCES      src/smt.cpp ${KEEL_SMT_CVC5}
    PUBLIC_DEPS  logic
    EXTERNAL     Z3::libz3)
if(KEEL_HAVE_CVC5)
    target_link_libraries(keel_smt PRIVATE cvc5::cvc5)
endif()
