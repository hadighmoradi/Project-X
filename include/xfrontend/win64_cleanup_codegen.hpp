#pragma once

#include "xfrontend/binary_object.hpp"
#include "xfrontend/drop_abi.hpp"
#include "xfrontend/native_object_emitter.hpp"

namespace xfrontend {

struct Win64CleanupPad {
    std::size_t function_index = 0;
    FlowBlockId source = InvalidFlowBlockId;
    FlowBlockId destination = InvalidFlowBlockId;
    bool escapes_function = false;
    std::string link_name;
    std::vector<FlowVariableId> dropped_owners;
};

struct Win64CleanupObject {
    std::vector<Win64CleanupPad> pads;
    std::vector<std::uint8_t> bytes;
    std::vector<Diagnostic> diagnostics;
    bool succeeded() const noexcept { return diagnostics.empty() && !bytes.empty(); }
};

Win64CleanupObject compile_win64_cleanup_pads(
    const CompilationUnit& unit,
    const std::vector<DropRoutineContract>& contracts,
    const std::vector<DropCallableSymbol>& symbols);

NativeObjectEmissionResult emit_win64_owned_exception_sections(
    const CompilationUnit& unit,
    const std::vector<DropRoutineContract>& contracts,
    const std::vector<DropCallableSymbol>& symbols);

}
