#include "xfrontend/win64_cleanup_codegen.hpp"
#include "win64_exception_codegen.hpp"

#include "xfrontend/native_cfg_bridge.hpp"
#include "xfrontend/native_object_emitter.hpp"
#include "xfrontend/semantic.hpp"
#include "xfrontend/target_abi.hpp"

#include <limits>
#include <utility>

namespace xfrontend {
namespace {

void append32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
}

void emit_call(NativeFunctionCodeArtifact& artifact, const std::string& link_name,
               const std::string& signature) {
    artifact.code.push_back(0xe8);
    NativeObjectRelocationInput relocation;
    relocation.kind = ObjectRelocationKind::CoffRelative32;
    relocation.offset = artifact.code.size();
    relocation.target_link_name = link_name;
    relocation.target_signature_key = signature;
    artifact.relocations.push_back(std::move(relocation));
    append32(artifact.code, 0);
}

bool supported_destructor(const TargetAbiCallPlan& call, const DropCallBinding& binding) {
    if (call.abi_kind != TargetAbiKind::Win64 || call.shadow_space_size != 32U ||
        call.stack_argument_size != 32U || call.arguments.size() != 1U ||
        call.invocation_kind != DropInvocationKind::DestructorCall ||
        call.failure_mode != DropFailureMode::NoThrow ||
        binding.linkage != DropSymbolLinkage::External || binding.signature_key.empty() ||
        call.variable_id > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()) / 8U)
        return false;
    const auto& receiver = call.arguments.front();
    return receiver.passing == DropParameterPassing::BorrowMut &&
           receiver.physical_type_kind == AbiTypeKind::Pointer &&
           receiver.locations.size() == 1U &&
           receiver.locations.front().kind == TargetLocationKind::GeneralPurposeRegister &&
           receiver.locations.front().register_index == 0U && receiver.locations.front().size == 8U;
}

void emit_drop(NativeFunctionCodeArtifact& artifact, const TargetAbiCallPlan& call,
               const DropCallBinding& binding) {
    auto& bytes = artifact.code;
    const auto offset = static_cast<std::uint32_t>(call.variable_id * 8U);
    bytes.insert(bytes.end(), {0x48, 0x8b, 0x44, 0x24, 0x20, 0x48, 0x8b, 0x88});
    append32(bytes, offset);
    bytes.insert(bytes.end(), {0x48, 0x85, 0xc9, 0x74, 0x10, 0x48, 0xc7, 0x80});
    append32(bytes, offset);
    append32(bytes, 0);
    emit_call(artifact, call.linkage_name, binding.signature_key);
}

void finish_pad(NativeFunctionCodeArtifact& artifact, const Win64CleanupPad& pad) {
    auto& bytes = artifact.code;
    bytes.insert(bytes.end(), {0x48, 0x8b, 0x4c, 0x24, 0x28, 0x48, 0x8b, 0x54, 0x24, 0x20});
    bytes.insert(bytes.end(), {0x41, 0xb8});
    append32(bytes, static_cast<std::uint32_t>(pad.function_index));
    bytes.insert(bytes.end(), {0x41, 0xb9});
    append32(bytes, static_cast<std::uint32_t>(pad.destination));
    emit_call(artifact, pad.escapes_function ? "__x_eh_resume" : "__x_eh_dispatch",
              "win64(ptr,ptr,u32,u32)->noreturn");
    bytes.insert(bytes.end(), {0x0f, 0x0b});
}

FunctionDeclaration pad_declaration(const Win64CleanupPad& pad) {
    FunctionDeclaration declaration;
    declaration.name = "cleanup_" + std::to_string(pad.function_index) + "_" +
                       std::to_string(pad.source);
    declaration.visibility = Visibility::Public;
    declaration.has_body = true;
    declaration.return_type = "void";
    for (const auto* name : {"slots", "exception"}) {
        Parameter parameter;
        parameter.name = name;
        parameter.type_name = "void*";
        declaration.parameters.push_back(std::move(parameter));
    }
    return declaration;
}

}

static std::vector<Diagnostic> bind_owner_frames(
    const CompilationUnit& unit,
    const ControlFlowResult& flow,
    const std::vector<DropRoutineContract>& contracts,
    const std::vector<DropCallableSymbol>& symbols,
    std::vector<Win64OwnerFrame>& frames) {
    for (const auto& graph : flow.functions)
        frames.push_back({graph, std::vector<NativeObjectRelocationInput>(graph.variables.size())});
    for (const bool unwind : {false, true}) {
        const auto lowered = unwind ? lower_unwind_cleanup(flow) : lower_ownership_cleanup(flow);
        const auto resolved = resolve_ownership_drop_contracts(lowered, contracts);
        const auto bindings = bind_drop_invocations_to_callables(
            resolved, symbols, DropAbiResolutionOptions{unit.module_name});
        const auto plans = lower_drop_bindings_to_target_abi(bindings, make_win64_target(), {});
        if (!plans.succeeded()) return plans.diagnostics;
        for (std::size_t index = 0; index < frames.size(); ++index) {
            const auto& bound = bindings.functions.at(index);
            const auto& plan = plans.functions.at(index);
            for (std::size_t block = 0; block < plan.blocks.size(); ++block) {
                const auto& calls = plan.blocks[block].calls;
                for (std::size_t ordinal = 0; ordinal < calls.size(); ++ordinal) {
                    const auto& call = calls[ordinal];
                    if (call.is_noop || call.guard == OwnershipActionGuard::Never) continue;
                    const auto& binding = bound.blocks.at(block).bindings.at(ordinal);
                    if (!supported_destructor(call, binding))
                        return {{"XEHCG0002", "Expected a non-throwing external destructor", call.span}};
                    auto& target = frames[index].destructors.at(call.variable_id);
                    target.target_link_name = call.linkage_name;
                    target.target_signature_key = binding.signature_key;
                }
            }
        }
    }
    return {};
}

bool bind_win64_runtime_owners(const CompilationUnit& unit, const ControlFlowResult& flow,
    std::vector<Win64OwnerFrame>& frames, std::vector<Diagnostic>& diagnostics) {
    DropCallableSymbol symbol;
    symbol.linkage = DropSymbolLinkage::External;
    symbol.name = "Destroy";
    symbol.symbol_id = symbol.linkage_name = "__x_unique_int_drop";
    symbol.receiver_type = symbol.resource_type = "int";
    diagnostics = bind_owner_frames(unit, flow, {{"int", DropRoutineKind::Destructor, "Destroy"}},
                                    {symbol}, frames);
    for (auto& frame : frames) frame.runtime_int = true;
    return diagnostics.empty();
}

NativeObjectEmissionResult emit_win64_owned_exception_sections(
    const CompilationUnit& unit,
    const std::vector<DropRoutineContract>& contracts,
    const std::vector<DropCallableSymbol>& symbols) {
    const auto semantic = analyze_semantics(unit);
    if (!semantic.succeeded()) return {{}, {}, semantic.diagnostics};
    const auto flow = analyze_control_flow(unit);
    if (!flow.succeeded()) return {{}, {}, flow.diagnostics};
    std::vector<Win64OwnerFrame> frames;
    auto diagnostics = bind_owner_frames(unit, flow, contracts, symbols, frames);
    if (!diagnostics.empty()) return {{}, {}, diagnostics};
    std::vector<NativeFunctionCodeArtifact> artifacts;
    for (std::size_t index = 0; index < unit.functions.size(); ++index) {
        const auto& function = unit.functions[index];
        if (!function.has_body || !function.body) continue;
        NativeFunctionCodeArtifact artifact;
        if (!emit_win64_exception_function(unit, index, artifact, diagnostics, &frames.at(artifacts.size())))
            return {{}, {}, diagnostics};
        artifacts.push_back(std::move(artifact));
    }
    return emit_native_object_sections(unit, artifacts, {},
        NativeObjectEmissionOptions{unit.module_name, make_coff_x86_64_object_target()});
}

Win64CleanupObject compile_win64_cleanup_pads(
    const CompilationUnit& unit,
    const std::vector<DropRoutineContract>& contracts,
    const std::vector<DropCallableSymbol>& symbols) {
    const auto fail = [](const std::string& message, const SourceSpan& span = {}) {
        return Win64CleanupObject{{}, {}, {Diagnostic{"XEHCG0001", message, span}}};
    };
    if (unit.module_name.empty()) return fail("Cleanup pads require a named module");
    const auto semantic = analyze_semantics(unit);
    if (!semantic.succeeded()) return {{}, {}, semantic.diagnostics};
    const auto flow = analyze_control_flow(unit);
    const auto lowered = lower_unwind_cleanup(flow);
    const auto resolved = resolve_ownership_drop_contracts(lowered, contracts);
    const auto bindings = bind_drop_invocations_to_callables(
        resolved, symbols, DropAbiResolutionOptions{unit.module_name});
    const auto plans = lower_drop_bindings_to_target_abi(bindings, make_win64_target(), {});
    if (!plans.succeeded()) return {{}, {}, plans.diagnostics};

    CompilationUnit helpers;
    helpers.module_name = unit.module_name + ".unwind";
    std::vector<NativeFunctionCodeArtifact> artifacts;
    Win64CleanupObject result;
    std::size_t body_index = 0;
    for (std::size_t index = 0; index < unit.functions.size(); ++index) {
        const auto& function = unit.functions[index];
        if (!function.has_body || !function.body) continue;
        const auto& graph = flow.functions.at(body_index);
        const auto& bound = bindings.functions.at(body_index);
        const auto& plan = plans.functions.at(body_index++);
        std::vector<const FlowEdge*> exits(graph.blocks.size(), nullptr);
        std::vector<bool> cleanup(graph.blocks.size(), false);
        for (const auto& edge : graph.edges) {
            if (edge.kind == FlowEdgeKind::CleanupLanding) cleanup[edge.to_block_id] = true;
            else if (edge.kind != FlowEdgeKind::ExceptionalExit &&
                     edge.kind != FlowEdgeKind::Exceptional) continue;
            if (exits[edge.from_block_id]) return fail("Ambiguous unwind path", edge.span);
            exits[edge.from_block_id] = &edge;
        }
        for (const auto& source : graph.blocks) {
            const auto* edge = exits[source.id];
            if (!edge || cleanup[source.id] || !source.reachable) continue;
            Win64CleanupPad pad;
            pad.function_index = index;
            pad.source = source.id;
            NativeFunctionCodeArtifact artifact;
            artifact.function_index = artifacts.size();
            artifact.code = {0x48, 0x83, 0xec, 0x38, 0x48, 0x89, 0x4c, 0x24, 0x20,
                             0x48, 0x89, 0x54, 0x24, 0x28};
            std::size_t depth = 0;
            while (edge->kind == FlowEdgeKind::CleanupLanding) {
                const auto landing = edge->to_block_id;
                if (++depth > graph.blocks.size() || !exits[landing])
                    return fail("Invalid cleanup chain", edge->span);
                const auto& calls = plan.blocks.at(landing).calls;
                const auto& records = bound.blocks.at(landing).bindings;
                if (calls.size() != records.size()) return fail("Missing cleanup ABI binding", edge->span);
                for (std::size_t ordinal = 0; ordinal < calls.size(); ++ordinal) {
                    const auto& call = calls[ordinal];
                    if (call.is_noop || call.guard == OwnershipActionGuard::Never) continue;
                    if (!supported_destructor(call, records[ordinal]))
                        return fail("Expected an external non-throwing Win64 destructor", call.span);
                    emit_drop(artifact, call, records[ordinal]);
                    pad.dropped_owners.push_back(call.variable_id);
                }
                edge = exits[landing];
            }
            pad.destination = edge->to_block_id;
            pad.escapes_function = edge->kind == FlowEdgeKind::ExceptionalExit;
            if (index > UINT32_MAX || pad.destination > UINT32_MAX)
                return fail("Cleanup destination exceeds the runtime index range", edge->span);
            finish_pad(artifact, pad);
            const auto unwind = build_win64_prologue_unwind_plan(0, artifact.code.size(), 4, 0, 0,
                {Win64PrologueAction{Win64PrologueAction::Kind::AllocateStack, 4, 0, 0, 56}});
            if (!unwind.succeeded()) return fail("Invalid cleanup prologue", edge->span);
            artifact.win64_unwind_info = unwind.encoded_unwind_info;
            helpers.functions.push_back(pad_declaration(pad));
            artifacts.push_back(std::move(artifact));
            result.pads.push_back(std::move(pad));
        }
    }
    if (artifacts.empty()) return fail("No reachable exceptional exits");
    const auto emitted = emit_native_object_sections(helpers, artifacts, {},
        NativeObjectEmissionOptions{helpers.module_name, make_coff_x86_64_object_target()});
    if (!emitted.succeeded()) return {{}, {}, emitted.diagnostics};
    const auto binary = write_binary_object(emitted.object_file);
    if (!binary.succeeded()) return {{}, {}, binary.diagnostics};
    for (std::size_t index = 0; index < result.pads.size(); ++index)
        result.pads[index].link_name = emitted.symbol_table.symbols.at(index).mangled_name;
    result.bytes = binary.bytes;
    return result;
}

}
