#pragma once

#include "xfrontend/native_object_emitter.hpp"

namespace xfrontend {
bool has_exception_statement(const Statement& statement);
bool emit_win64_exception_function(const CompilationUnit& unit, std::size_t index,
    NativeFunctionCodeArtifact& artifact, std::vector<Diagnostic>& diagnostics);
}
