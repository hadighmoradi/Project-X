#pragma once

#include "xfrontend/native_object_emitter.hpp"
#include "xfrontend/control_flow.hpp"

namespace xfrontend {
struct Win64OwnerFrame {
    const ControlFlowGraph& graph;
    std::vector<NativeObjectRelocationInput> destructors;
    bool runtime_int = false;
};

bool bind_win64_runtime_owners(const CompilationUnit& unit, const ControlFlowResult& flow,
    std::vector<Win64OwnerFrame>& frames, std::vector<Diagnostic>& diagnostics);
bool has_unique_local(const Statement& statement);
bool has_exception_statement(const Statement& statement);
bool emit_win64_exception_function(const CompilationUnit& unit, std::size_t index,
    NativeFunctionCodeArtifact& artifact, std::vector<Diagnostic>& diagnostics,
    const Win64OwnerFrame* owners = nullptr);
}
