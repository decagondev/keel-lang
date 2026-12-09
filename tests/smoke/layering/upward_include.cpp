// Must NOT compile: it is built with keel_lex's own include path, and keel_lex sits below
// keel_proof, so proof's header must not be visible (law LAYER-002).
#include "keel/proof.h"
