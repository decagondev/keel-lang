// keel built without cvc5 (cmake/KeelCvc5.cmake, KEEL-043): no backend, and an empty version.
#include "keel/smt.h"

namespace keel::smt {

std::string cvc5_version() {
    return {};
}

std::unique_ptr<ISolver> make_cvc5_solver() {
    return nullptr;
}

} // namespace keel::smt
