#include "win64_exception_codegen.hpp"
#include "xfrontend/exception_abi.hpp"
#include "xfrontend/native_cfg_bridge.hpp"
#include <charconv>
#include <cctype>

namespace xfrontend {

bool has_exception_statement(const Statement& statement) {
    if (statement.kind == StatementKind::Try || statement.kind == StatementKind::Throw) return true;
    for (const auto& child : statement.statements)
        if (child && has_exception_statement(*child)) return true;
    return statement.else_branch && has_exception_statement(*statement.else_branch);
}

namespace {

std::string folded(std::string text) {
    for (auto& character : text)
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return text;
}

std::uint32_t type_number(const std::string& name) {
    const auto* descriptor = find_standard_exception_descriptor(name);
    for (unsigned index = 0; index <= static_cast<unsigned>(ExceptionStandardType::FileException); ++index)
        if (descriptor == standard_exception_descriptor(static_cast<ExceptionStandardType>(index))) return index;
    return UINT32_MAX;
}

}

bool has_unique_local(const Statement& statement) {
    if (statement.kind == StatementKind::VariableDeclaration &&
        folded(statement.type_name).rfind("unique[", 0) == 0) return true;
    for (const auto& child : statement.statements)
        if (child && has_unique_local(*child)) return true;
    for (const auto& clause : statement.catches)
        if (clause.body && has_unique_local(*clause.body)) return true;
    return statement.else_branch && has_unique_local(*statement.else_branch);
}

namespace {

struct Emitter {
    const CompilationUnit& unit;
    NativeFunctionCodeArtifact& artifact;
    std::vector<std::uint8_t>& code;
    const Win64OwnerFrame* owners;
    std::uint8_t frame_size;
    std::vector<FlowVariableId> active;

    static std::uint8_t slot(FlowVariableId id) {
        return static_cast<std::uint8_t>(48 + 8 * id);
    }

    bool save_parameters(const FunctionDeclaration& function) {
        if (function.parameters.empty()) return true;
        if (!owners || owners->runtime_int || function.parameters.size() > 4) return false;
        for (std::size_t index = 0; index < function.parameters.size(); ++index) {
            const auto& variable = owners->graph.variables.at(index);
            if (!variable.is_parameter || !variable.is_unique_owner ||
                folded(variable.passing_mode) != "take" || function.parameters[index].default_value)
                return false;
            constexpr std::uint8_t registers[] = {0x4c, 0x54, 0x44, 0x4c};
            code.push_back(index < 2 ? 0x48 : 0x4c);
            code.insert(code.end(), {0x89, registers[index], 0x24, slot(variable.id)});
            active.push_back(variable.id);
        }
        return true;
    }

    bool create_local(const Statement& statement) {
        if (!owners || !owners->runtime_int || folded(statement.type_name) != "unique[int]") return false;
        for (const auto& local : owners->graph.variables) {
            if (local.is_parameter || !local.is_unique_owner || local.name != statement.name ||
                local.declaration_span.start.byte_offset != statement.span.start.byte_offset) continue;
            if (statement.expressions.empty()) {
                active.push_back(local.id);
                return true;
            }
            const auto& value = *statement.expressions.front();
            if (value.kind != ExprKind::Call || value.children.empty() || value.children.size() > 2)
                return false;
            const auto& method = *value.children.front();
            if (method.kind != ExprKind::Member || folded(method.text) != "create" ||
                method.children.size() != 1) return false;
            const auto& target = *method.children.front();
            if (target.kind != ExprKind::Index || target.children.size() != 2 ||
                target.children[0]->kind != ExprKind::Identifier || folded(target.children[0]->text) != "unique" ||
                target.children[1]->kind != ExprKind::Identifier || folded(target.children[1]->text) != "int")
                return false;
            int initial = 0;
            if (value.children.size() == 2) {
                const auto& argument = *value.children[1];
                if (argument.kind != ExprKind::Literal) return false;
                const auto* end = argument.text.data() + argument.text.size();
                const auto parsed = std::from_chars(argument.text.data(), end, initial);
                if (parsed.ec != std::errc{} || parsed.ptr != end) return false;
            }
            code.push_back(0xb9);
            word(static_cast<std::uint32_t>(initial));
            call("__x_unique_int_create", "win64(i32)->ptr");
            code.insert(code.end(), {0x48, 0x89, 0x44, 0x24, slot(local.id)});
            active.push_back(local.id);
            return true;
        }
        return false;
    }

    bool take_local(const Statement& statement) {
        if (!owners || statement.expressions.size() != 1) return false;
        const auto& value = *statement.expressions.front();
        if (value.kind != ExprKind::Call || value.children.size() != 1) return false;
        const auto& method = *value.children.front();
        if (method.kind != ExprKind::Member || folded(method.text) != "take" ||
            method.children.size() != 1 || method.children.front()->kind != ExprKind::Identifier)
            return false;
        const auto name = folded(method.children.front()->text);
        for (const auto& local : owners->graph.variables) {
            if (local.is_parameter || !local.is_unique_owner || local.name != statement.name ||
                local.declaration_span.start.byte_offset != statement.span.start.byte_offset) continue;
            for (auto current = active.rbegin(); current != active.rend(); ++current) {
                const auto& source = owners->graph.variables[*current];
                if (folded(source.name) != name) continue;
                if (folded(source.type_name) != folded(local.type_name)) return false;
                code.insert(code.end(), {0x31, 0xc0, 0x48, 0x87, 0x44, 0x24, slot(source.id),
                                        0x48, 0x89, 0x44, 0x24, slot(local.id)});
                active.push_back(local.id);
                return true;
            }
        }
        return false;
    }

    void drop(FlowVariableId id) {
        const auto& target = owners->destructors[id];
        if (target.target_link_name.empty()) return;
        code.insert(code.end(), {0x31, 0xc9, 0x48, 0x87, 0x4c, 0x24, slot(id),
                                0x48, 0x85, 0xc9, 0x74, 0x05});
        call(target.target_link_name.c_str(), target.target_signature_key.c_str());
    }

    bool reset(const Expression& value) {
        if (!owners || value.kind != ExprKind::Call || value.children.size() != 1) return false;
        const auto& method = *value.children.front();
        if (method.kind != ExprKind::Member || folded(method.text) != "reset" ||
            method.children.size() != 1 || method.children.front()->kind != ExprKind::Identifier) return false;
        for (auto current = active.rbegin(); current != active.rend(); ++current) {
            if (folded(owners->graph.variables[*current].name) != folded(method.children.front()->text)) continue;
            drop(*current);
            return true;
        }
        return false;
    }

    void cleanup(std::size_t first) {
        for (auto end = active.size(); end > first; --end) drop(active[end - 1]);
    }

    void word(std::uint32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8)
            code.push_back(static_cast<std::uint8_t>(value >> shift));
    }

    void call(const char* name, const char* signature, std::size_t target = InvalidNativeFunctionIndex) {
        code.push_back(0xe8);
        NativeObjectRelocationInput input;
        input.kind = ObjectRelocationKind::CoffRelative32;
        input.offset = code.size();
        input.target_function_index = target;
        input.target_link_name = name;
        input.target_signature_key = signature;
        artifact.relocations.push_back(std::move(input));
        word(0);
    }

    void release() {
        code.insert(code.end(), {0x48, 0x8b, 0x4c, 0x24, 0x20});
        call("__x_eh_release", "win64(ptr)->void");
    }

    bool emit_throw(const Statement& statement, bool in_handler) {
        if (statement.is_rethrow()) {
            if (!in_handler) return false;
            code.insert(code.end(), {0x48, 0x8b, 0x4c, 0x24, 0x20});
            call("__x_eh_rethrow", "win64(ptr)->noreturn");
        } else {
            const auto& value = *statement.expressions.front();
            if (value.kind != ExprKind::Call || value.children.empty() || value.children.size() > 2 ||
                value.children[0]->kind != ExprKind::Identifier) return false;
            const auto& name = value.children[0]->text;
            const auto type = type_number(name);
            if (type == UINT32_MAX) return false;
            for (const auto& function : unit.functions)
                if (folded(function.name) == folded(name)) return false;
            std::string message;
            if (value.children.size() == 2) {
                const auto& literal = *value.children[1];
                if (literal.kind != ExprKind::Literal || literal.text.size() < 2 ||
                    literal.text.front() != '"' || literal.text.back() != '"') return false;
                message = literal.text.substr(1, literal.text.size() - 2);
                if (message.size() > INT32_MAX || message.find('\\') != std::string::npos) return false;
            }
            if (in_handler) release();
            code.push_back(0xb9);
            word(type);
            code.insert(code.end(), {0x41, 0xb8});
            word(static_cast<std::uint32_t>(message.size()));
            code.insert(code.end(), {0x48, 0x8d, 0x15});
            word(5);
            code.push_back(0xe9);
            word(static_cast<std::uint32_t>(message.size()));
            code.insert(code.end(), message.begin(), message.end());
            call("__x_eh_throw", "win64(u32,ptr,u32)->noreturn");
        }
        code.insert(code.end(), {0x0f, 0x0b});
        return true;
    }

    bool invoke(const Expression& value, bool needs_value) {
        if (value.kind != ExprKind::Call || value.children.size() != 1 ||
            value.children.front()->kind != ExprKind::Identifier) return false;
        const auto name = folded(value.children.front()->text);
        for (std::size_t index = 0; index < unit.functions.size(); ++index) {
            const auto& target = unit.functions[index];
            if (folded(target.name) != name || !target.parameters.empty() ||
                !target.generic_parameters.empty() || !target.has_body) continue;
            if (needs_value && folded(target.return_type) != "int") return false;
            call("", "", index);
            code.push_back(0x90);
            return true;
        }
        return false;
    }

    void jump(std::vector<std::size_t>& jumps) {
        code.push_back(0xe9);
        jumps.push_back(code.size());
        word(0);
    }

    bool patch_exits(const std::vector<std::size_t>& exits) {
        for (const auto offset : exits) {
            const auto distance = code.size() - offset - 4U;
            if (distance > INT32_MAX) return false;
            for (unsigned index = 0; index < 4; ++index)
                code[offset + index] = static_cast<std::uint8_t>(distance >> (index * 8U));
        }
        return true;
    }

    bool block(const Statement& statement, bool in_handler, std::size_t first) {
        const auto begin = static_cast<std::uint32_t>(code.size());
        for (const auto& child : statement.statements)
            if (!child || !emit(*child, in_handler)) return false;
        if (first == active.size()) return true;
        const auto end = static_cast<std::uint32_t>(code.size());
        cleanup(first);
        std::vector<std::size_t> exits;
        jump(exits);
        auto& data = artifact.win64_handler_data;
        data.insert(data.end(), {begin, end, UINT32_MAX, static_cast<std::uint32_t>(code.size())});
        ++data[1];
        code.insert(code.end(), {0x48, 0x89, 0x44, 0x24, 0x20});
        cleanup(first);
        code.insert(code.end(), {0x48, 0x8b, 0x4c, 0x24, 0x20});
        call("__x_eh_rethrow", "win64(ptr)->noreturn");
        code.insert(code.end(), {0x0f, 0x0b});
        active.resize(first);
        return patch_exits(exits);
    }

    bool emit_try(const Statement& statement) {
        const auto begin = static_cast<std::uint32_t>(code.size());
        for (const auto& body : statement.statements)
            if (!body || !emit(*body, false)) return false;
        const auto end = static_cast<std::uint32_t>(code.size());
        std::vector<std::size_t> exits;
        jump(exits);
        for (const auto& clause : statement.catches) {
            const auto type = type_number(clause.type_name);
            if (!clause.is_catch_all() && type == UINT32_MAX) return false;
            auto& data = artifact.win64_handler_data;
            data.insert(data.end(), {begin, end, type, static_cast<std::uint32_t>(code.size())});
            ++data[1];
            code.insert(code.end(), {0x48, 0x89, 0x44, 0x24, 0x20});
            if (!clause.body || !emit(*clause.body, true)) return false;
            release();
            jump(exits);
        }
        return patch_exits(exits);
    }

    bool emit(const Statement& statement, bool in_handler) {
        switch (statement.kind) {
        case StatementKind::Block:
            return block(statement, in_handler, active.size());
        case StatementKind::VariableDeclaration:
            return !in_handler && (create_local(statement) || take_local(statement));
        case StatementKind::Try:
            return !in_handler && emit_try(statement);
        case StatementKind::Throw:
            return emit_throw(statement, in_handler);
        case StatementKind::Expression:
            return !in_handler && statement.expressions.size() == 1 &&
                   (reset(*statement.expressions.front()) || invoke(*statement.expressions.front(), false));
        case StatementKind::Return: {
            if (in_handler) release();
            const auto* value = statement.expressions.empty() ? nullptr : statement.expressions.front().get();
            if (value && value->kind == ExprKind::Call) {
                if (!invoke(*value, true)) return false;
            } else {
                int number = 0;
                if (value) {
                    if (value->kind != ExprKind::Literal) return false;
                    const auto* end = value->text.data() + value->text.size();
                    const auto parsed = std::from_chars(value->text.data(), end, number);
                    if (parsed.ec != std::errc{} || parsed.ptr != end) return false;
                }
                code.push_back(0xb8);
                word(static_cast<std::uint32_t>(number));
            }
            if (!active.empty()) {
                code.insert(code.end(), {0x89, 0x44, 0x24, 0x28});
                cleanup(0);
                code.insert(code.end(), {0x8b, 0x44, 0x24, 0x28});
            }
            code.insert(code.end(), {0x48, 0x83, 0xc4, frame_size, 0xc3});
            return true;
        }
        default: return false;
        }
    }
};

}

bool emit_win64_exception_function(const CompilationUnit& unit, std::size_t index,
    NativeFunctionCodeArtifact& artifact, std::vector<Diagnostic>& diagnostics,
    const Win64OwnerFrame* owners) {
    const auto& function = unit.functions[index];
    artifact.function_index = index;
    const auto count = owners ? owners->graph.variables.size() : 0U;
    if (count > 9U) {
        diagnostics.push_back({"XN48C002F", "Owner frame exceeds nine variable slots", function.span});
        return false;
    }
    const auto frame_size = static_cast<std::uint8_t>(count ? 56 + (count / 2) * 16 : 40);
    artifact.code = {0x48, 0x83, 0xec, frame_size};
    artifact.win64_handler_data = {0x31484558U, 0U};
    Emitter emitter{unit, artifact, artifact.code, owners, frame_size, {}};
    if (owners) {
        for (const auto& variable : owners->graph.variables) {
            if (variable.is_unique_owner && !variable.is_parameter)
                artifact.code.insert(artifact.code.end(),
                    {0x48, 0xc7, 0x44, 0x24, Emitter::slot(variable.id), 0, 0, 0, 0});
        }
    }
    const auto type = folded(function.return_type);
    if (!emitter.save_parameters(function) || !function.generic_parameters.empty() ||
        (type != "int" && type != "void" && !type.empty()) ||
        function.body->kind != StatementKind::Block ||
        !emitter.block(*function.body, false, 0) || artifact.code.size() > INT32_MAX) {
        diagnostics.push_back({"XN48C002F", "Unsupported statement or signature in native exception function",
                               function.span});
        return false;
    }
    artifact.code.insert(artifact.code.end(), {0x31, 0xc0, 0x48, 0x83, 0xc4, frame_size, 0xc3});
    artifact.win64_exception_handler = true;
    const auto plan = build_win64_prologue_unwind_plan(0, artifact.code.size(), 4, 0, 0,
        {Win64PrologueAction{Win64PrologueAction::Kind::AllocateStack, 4, 0, 0, frame_size}});
    if (!plan.succeeded()) {
        diagnostics.insert(diagnostics.end(), plan.diagnostics.begin(), plan.diagnostics.end());
        return false;
    }
    artifact.win64_unwind_info = plan.encoded_unwind_info;
    return true;
}

}
