---
title: Glossary
section: living
summary: Shared vocabulary for Keel's design and docs.
---

# Glossary

| Term | Meaning |
|---|---|
| **Contract** | `requires` (precondition) and `ensures` (postcondition) attached to a function. |
| **Counterexample** | Concrete input values, found by the solver, under which an obligation is false. |
| **decreases** | A measure that gets strictly smaller on every loop iteration or recursive call. It proves termination. |
| **Erasure** | Removing ghost and spec code after proofs succeed. Proofs cost nothing at run time. |
| **Exec / ghost / spec** | The three modes. Exec is compiled. Ghost is proof-only state and steps. Spec is the logic of contracts. |
| **Havoc** | In verification, forgetting a variable's value (anything is possible) except what invariants say. |
| **HIR / KIR** | High-level IR (typed tree) and Keel IR (control-flow graph used for ownership). |
| **Invariant** | A fact that holds at every loop iteration, or always for a struct. |
| **Law** | A named, universally quantified property stated in Keel and proven by the compiler. |
| **Lemma** | A ghost function whose `ensures` is a proven fact, called to help other proofs. |
| **Modular verification** | Verifying each function using only callee *contracts*, never callee bodies. |
| **Obligation** | One logic formula that must be valid, such as "this addition cannot overflow". |
| **Opaque** | A spec function whose body is hidden from the solver unless `reveal`ed. |
| **Refinement type** | A base type plus a predicate, e.g. `type Port = u16 where self >= 1024`. |
| **Second-class reference** | A reference that cannot be stored in data structures. The basis of Keel's lifetime-free ownership. |
| **SMT solver** | A program (Z3, cvc5) that decides whether logic formulas over integers, arrays and datatypes are satisfiable. |
| **Slice (planning)** | A thin, end-to-end, demoable increment of work inside a wave. |
| **Slice (language)** | `&[T]`, a borrowed view of a contiguous sequence. |
| **TCB** | Trusted computing base: everything that must be correct for proofs to mean something. |
| **Trusted** | Code whose contract is assumed, not proven. Listed by `keel audit`. |
| **Wave** | A release-sized group of slices with an exit gate. |
| **WP** | Weakest precondition: the least an input must satisfy so that code establishes a postcondition. |
