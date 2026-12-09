// Positive control for the layering laws: all public headers compile together in one translation
// unit (no clashing names or macros). Each header compiling on its own is checked by its library's
// own src/<lib>.cpp, which includes that header first.
#include "keel/ast.h"
#include "keel/cgen.h"
#include "keel/diag.h"
#include "keel/driver.h"
#include "keel/erase.h"
#include "keel/fmt.h"
#include "keel/hir.h"
#include "keel/lex.h"
#include "keel/logic.h"
#include "keel/lsp.h"
#include "keel/own.h"
#include "keel/parse.h"
#include "keel/proof.h"
#include "keel/resolve.h"
#include "keel/smt.h"
#include "keel/support.h"
#include "keel/types.h"
#include "keel/vc.h"

int main() {
    return 0;
}
