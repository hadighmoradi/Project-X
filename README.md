<!-- SPDX-FileCopyrightText: 2026 Hector Moradi -->
<!-- SPDX-License-Identifier: CC-BY-SA-4.0 -->

<div align="center">

# Project X

[🌐 Visit the live project site](https://hadighmoradi.github.io/Project-X/)

### An experimental language and native toolchain

**C++17** · **CMake** · **x64 (x86-64)** · **Windows/Linux roadmap; macOS later**

<a href="README_FA.md">فارسی</a>

</div>

I started Project X to explore a compiled, native language and the tools around it. This repository snapshot contains **Native Frontend v1.48.0**. The work is still in progress; this is not a finished product.

## What exists in this snapshot

- A C++17 frontend and a currently active x64 (x86-64) native code-generation path.
- Parsing through `parse_source`, separate from `compile_x64_coff_program`, which accepts parsed `CompilationUnit` values.
- Windows x64 COFF object-module generation and a deterministic link plan; the platform linker creates the final PE executable.
- CMake-based build targets and a substantial regression-test suite.

## Compile a small program on Windows x64

Save this as `Sum.src`. When the module declaration is omitted, `xc` uses the filename stem as the module name. It must be a valid identifier, not a keyword.

```text
function Main() {
    total = 0;
    for number in 1..6 {
        total = total + number;
    }
    return total;
}
```

In an x64 Visual Studio Developer PowerShell with CMake and `link.exe` available:

```powershell
cmake -S . -B build -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --target xc
.\build\xc.exe Sum.src -o Sum.exe
.\Sum.exe
$LASTEXITCODE
```

The program returns **15**. The first assignment infers the local's type. The integer range evaluates its bounds once and excludes the upper bound, so the loop adds 1 through 5. Native iteration over collections and floating-point ranges is not supported.

## Target platform roadmap and current support

My plan is to support **x86-32 (X32) and x86-64 (X64)** on Windows and Linux, with macOS later. This is a roadmap, not a claim that every target works today.

| Target | Evidence in the current workspace |
|---|---|
| Windows x64 (x86-64) | Implemented compiler path: `compile_x64_coff_program` emits AMD64 COFF objects and a link plan; a platform linker produces the PE32+ executable. |
| Linux x64 (x86-64) | ELF64 object/image components and scoped Linux-host LLD evidence exist. A complete source-to-native-ELF compiler path is not established by the current compile API. |
| X32 (x86-32) | Roadmap target; the current target model/backend does not expose an x86-32 code-generation path. Here X32 means 32-bit x86, not Linux's x32 ABI. |
| macOS | Future target. Some target metadata is modeled, but the current workspace does not serialize Mach-O or establish macOS validation. |

“AMD64” is a conventional technical name for the x86-64 architecture and the COFF machine type used by the current Windows path; it does not mean the project is restricted to AMD processors. Build-host portability and generated-target support are separate questions.

## Project vision and name

I started this project because I want fast programs and small native executables without making code hard to write. The compiler is still experimental, so these are goals to work toward, not results I can claim today.

I call the project **X** for now; its final name is still open. The repository is public and GitHub Discussions are open. You can suggest a name in [Ideas](https://github.com/hadighmoradi/Project-X/discussions/categories/ideas), one idea per discussion, and briefly explain why it fits. After the community has discussed the suggestions, I will shortlist candidates and open a poll in [Polls](https://github.com/hadighmoradi/Project-X/discussions/categories/polls). The name with the most votes when the poll closes will replace X. See [Project vision and naming](docs/PROJECT_VISION_AND_NAMING.md).

## Current development

Recent compiler work includes explicit control-flow paths for short-circuit logical expressions and the typed conditional expression `condition ? when_true : when_false`. The conditional requires a boolean condition and numeric scalar result arms; the result follows the compiler's existing numeric promotion rules. Its two arms are represented as alternative expression paths, and lifetime analysis combines their resulting states.

These are compiler implementation milestones, not a claim that the complete X language, runtime, standard library, IDE, or visual form designer is finished. See the [N114 expression control-flow milestone](docs/milestones/N114_EXPRESSION_CONTROL_FLOW_2026-11-27.md), the [N115 typed conditional expression milestone](docs/milestones/N115_TYPED_CONDITIONAL_EXPRESSION.md), and the [current project status](docs/STATUS.md).

## Architecture

```text
X source
   │
   ▼
parse_source ──► CompilationUnit
                    │
                    ▼
       compile_x64_coff_program
                    │
                    ▼
        AMD64 COFF objects + link plan
                    │
                    ▼
             platform linker
```

The active backend is custom x64 (x86-64) code, not LLVM. The current Windows path uses AMD64 COFF objects; the platform toolchain links the final executable. See the platform matrix above for the distinction between current support and roadmap targets.

## Build and test

See [Getting started](docs/GETTING_STARTED.md) for the requirements, CMake configuration, build commands, and test target.

## Development history

The [development history](docs/DEVELOPMENT_HISTORY.md) summarizes the main stages in the evolution of the X language frontend, compiler architecture, and native code generation.

## Project status and architecture

- [Current engineering status](docs/STATUS.md)
- [Architecture](docs/ARCHITECTURE.md)
- [Licensing policy and release gaps](docs/LICENSE_POLICY.md)
- [Live project page](https://hadighmoradi.github.io/Project-X/)
- [Project vision and naming](docs/PROJECT_VISION_AND_NAMING.md)
- [Readable project guide](https://hadighmoradi.github.io/Project-X/project-guide.html)

## Licensing

- Compiler, backend, tests, development tools, build scripts, and project-owned source fixtures: **GPL-3.0-or-later**.
- Project documentation and website content: **CC BY-SA 4.0**.
- Standalone examples are GPL-3.0-or-later unless an individual file explicitly declares another license, such as MIT.
- The runtime is not included in this snapshot. Its planned LGPL-3.0-or-later policy and X Runtime Linking Exception are not final or in effect yet.

The compiler's GPL license does not automatically make every independently written program compiled with it GPL-licensed. See [the full licensing policy](docs/LICENSE_POLICY.md), [copyright scope](COPYRIGHT.md), and [contributor guide](CONTRIBUTING.md).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for contribution requirements, file notices, third-party material, and the licenses that apply to code and documentation. When reporting engineering results, include the exact source revision, host toolchain, command, and test scope.



## Explore the language

Visit the [language design page](language-design.html) for design goals, syntax examples, and the current compiler implementation. The [project guide](project-guide.html) explains the build requirements and compiler architecture.
