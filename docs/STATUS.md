<!-- SPDX-FileCopyrightText: 2026 Hector Moradi -->
<!-- SPDX-License-Identifier: CC-BY-SA-4.0 -->

# Project status

Project X is an experimental compiled-language project. The current repository contains a C++17 frontend and a custom x64 native-code backend. The language, runtime, and development tools are still evolving.

## Implemented in the current compiler

- Source text can be parsed into a `CompilationUnit`.
- The frontend performs semantic and control-flow analysis for the implemented language constructs.
- The control-flow model represents statement branches and expression-level paths for short-circuit logical operators, including `&&` and `||`.
- Typed conditional expressions (`condition ? when_true : when_false`) require a boolean condition and numeric scalar result arms; the result follows the compiler's numeric promotion rules.
- Lifetime analysis treats conditional arms as alternative paths and combines their resulting states after the expression.
- The Windows x64 code-generation path emits AMD64 COFF object modules and a deterministic link plan. The platform linker produces the final PE32+ executable.
- The repository includes regression suites for the frontend, control-flow analysis, native code generation, and object emission.

## Recent development

N114 made short-circuit expression paths explicit in the control-flow model. N115 adds typed conditional expressions: a boolean condition selects between two numeric scalar arms, with the result determined by the compiler's existing numeric promotion rules. The two arms are represented as separate expression paths, and lifetime analysis combines the states produced by those alternatives.

See the [N114 expression control-flow milestone](milestones/N114_EXPRESSION_CONTROL_FLOW_2026-11-27.md) and the [N115 typed conditional expression milestone](milestones/N115_TYPED_CONDITIONAL_EXPRESSION.md) for technical overviews.

## Still in development

- A complete, stable language specification and the full set of language features.
- A modular runtime and standard library.
- Integrated IDE support and the visual Windows form designer.
- A complete source-to-native-ELF compiler path for Linux x64.
- x86-32 code generation and macOS native output.

## Platform direction

| Target | Current state |
|---|---|
| Windows x64 | The integrated compiler path emits AMD64 COFF objects and a link plan for PE32+ linking. |
| Linux x64 | ELF64 object/image components exist; a complete source-to-ELF compiler path is still in development. |
| X32 / x86-32 | Planned; not implemented in the current backend. |
| macOS | Future target; Mach-O output is not implemented. |

The project is not presented as a finished or production-certified language. Features described as goals or work in progress should not be treated as available compiler features.
