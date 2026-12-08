<!-- SPDX-FileCopyrightText: 2026 Hector Moradi -->
<!-- SPDX-License-Identifier: CC-BY-SA-4.0 -->

# N115: Typed conditional expressions

**Status:** Implemented in the current compiler's Windows x64 path.

N115 adds the conditional expression operator `condition ? when_true : when_false` to the X frontend and compiler.

```x
module Example;
public function Main(bool ready) returns int {
    return ready ? 1 : 2;
}
```

## Syntax and type rules

- The condition must have type `bool`.
- Both result arms must have numeric scalar types. The result type is selected using the compiler's existing numeric promotion rules.
- Boolean, string, and pointer values are not valid result arms; this operator does not implicitly convert Boolean values to numbers.
- The conditional operator has lower precedence than logical OR and groups from right to left.

The parser represents a conditional as an expression node with three ordered children: the condition, the true arm, and the false arm.

## Control flow and code generation

The control-flow model represents evaluation of the true and false arms as distinct expression paths that rejoin after the selected arm. The native x64 lowering emits the corresponding conditional and unconditional branches and records branch locations associated with the expression paths.

## Lifetime analysis

The two arms are alternatives, not sequential evaluations. Lifetime analysis carries the state from the condition into each arm, evaluates the alternatives independently, and combines the resulting state after the conditional. Regression coverage checks branch-local state isolation and detection of an invalidated alias after the conditional. The synthetic lifetime-only fixture used for that check is passed only to Lifetime analysis; it is not treated as a semantically valid X program and is not passed through semantic analysis, CFG construction, or code generation.

## Scope

This milestone records an implemented compiler feature; it is not a claim that the complete X language or toolchain is finished. The runtime, standard library, integrated IDE, visual form designer, and complete non-Windows source-to-native compiler paths remain in development.
