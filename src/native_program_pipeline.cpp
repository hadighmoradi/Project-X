// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later

#include "xfrontend/native_program_pipeline.hpp"

#include "xfrontend/module_resolver.hpp"
#include "xfrontend/semantic.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace xfrontend {
namespace {
void add_error(std::vector<Diagnostic>& diagnostics, const char* code, const std::string& message) {
    diagnostics.push_back(Diagnostic{code, message, {}});
}
std::string fold_ascii(std::string value) {
    for (char& ch : value) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (byte >= static_cast<unsigned char>('A') && byte <= static_cast<unsigned char>('Z'))
            ch = static_cast<char>(byte - static_cast<unsigned char>('A') + static_cast<unsigned char>('a'));
    }
    return value;
}
NativeSymbolDeclaration make_export_declaration(const CompilationUnit& unit,
                                                  std::size_t index) {
    const auto& function = unit.functions[index];
    NativeSymbolDeclaration declaration;
    declaration.symbol_id = fold_ascii(unit.module_name) + "#function#" + std::to_string(index);
    declaration.module_name = unit.module_name;
    declaration.source_name = function.name;
    declaration.return_type = function.return_type.empty() ? "void" : function.return_type;
    declaration.visibility = DropSymbolVisibility::Public;
    declaration.linkage = DropSymbolLinkage::External;
    declaration.entity_kind = NativeSymbolEntityKind::Function;
    declaration.defined = function.has_body;
    for (const auto& parameter : function.parameters)
        declaration.parameters.push_back(NativeSymbolParameter{parameter.type_name, DropParameterPassing::Value});
    return declaration;
}

// Deep copies of the parsed AST. The pipeline receives read-only units, so the
// semantic return-type inference is materialised into private copies instead of
// mutating caller-owned trees.
std::unique_ptr<Expression> clone_expression(const Expression* source) {
    if (source == nullptr) return nullptr;
    auto copy = std::make_unique<Expression>();
    copy->kind = source->kind;
    copy->text = source->text;
    copy->span = source->span;
    copy->numeric_literal = source->numeric_literal;
    copy->character_value = source->character_value;
    copy->children.reserve(source->children.size());
    for (const auto& child : source->children) copy->children.push_back(clone_expression(child.get()));
    return copy;
}

std::unique_ptr<Statement> clone_statement(const Statement* source) {
    if (source == nullptr) return nullptr;
    auto copy = std::make_unique<Statement>();
    copy->kind = source->kind;
    copy->name = source->name;
    copy->type_name = source->type_name;
    copy->operation = source->operation;
    copy->explicit_type = source->explicit_type;
    copy->span = source->span;
    copy->expressions.reserve(source->expressions.size());
    for (const auto& expression : source->expressions) copy->expressions.push_back(clone_expression(expression.get()));
    copy->statements.reserve(source->statements.size());
    for (const auto& statement : source->statements) copy->statements.push_back(clone_statement(statement.get()));
    copy->else_branch = clone_statement(source->else_branch.get());
    return copy;
}

std::shared_ptr<CompilationUnit> clone_unit(const CompilationUnit& source) {
    auto copy = std::make_shared<CompilationUnit>();
    copy->module_name = source.module_name;
    copy->imports = source.imports;
    copy->import_spans = source.import_spans;
    copy->functions.reserve(source.functions.size());
    for (const auto& function : source.functions) {
        FunctionDeclaration item;
        item.name = function.name;
        item.visibility = function.visibility;
        item.generic_parameters = function.generic_parameters;
        item.return_type = function.return_type;
        item.has_body = function.has_body;
        item.body = clone_statement(function.body.get());
        item.span = function.span;
        item.parameters.reserve(function.parameters.size());
        for (const auto& parameter : function.parameters) {
            Parameter p;
            p.name = parameter.name;
            p.type_name = parameter.type_name;
            p.passing_mode = parameter.passing_mode;
            p.default_value = clone_expression(parameter.default_value.get());
            p.span = parameter.span;
            item.parameters.push_back(std::move(p));
        }
        copy->functions.push_back(std::move(item));
    }
    return copy;
}

// Language rule (syntax spec §2): a function with a body infers its return type
// from its return statements; `returns Type` is only required on body-less
// declarations. The native backend consumes explicit types, so the inferred
// type from the whole-program semantic pass is written into each body-carrying
// function that did not declare one.
void apply_inferred_return_types(CompilationUnit& unit, const SemanticResult& semantic) {
    const std::string module_key = fold_ascii(unit.module_name);
    for (auto& function : unit.functions) {
        if (!function.has_body || !function.return_type.empty()) continue;
        const std::string signature = semantic_function_signature(function);
        for (const auto& info : semantic.functions) {
            if (info.signature != signature || fold_ascii(info.module_name) != module_key) continue;
            const std::string& inferred = info.inferred_return_type;
            if (!inferred.empty() && inferred.front() != '<') function.return_type = inferred;
            break;
        }
    }
}
}

NativeProgramBuildResult compile_x64_coff_program(
    const std::vector<NativeProgramModuleInput>& modules,
    X64CodegenOptions options) {
    NativeProgramBuildResult result;
    if (modules.empty()) {
        add_error(result.diagnostics, "XN53P0001", "native program requires at least one source module");
        return result;
    }
    std::set<std::string> module_names;
    std::vector<ProgramFile> semantic_files;
    semantic_files.reserve(modules.size());
    for (std::size_t index = 0U; index < modules.size(); ++index) {
        const auto& input = modules[index];
        if (!input.unit || input.unit->module_name.empty()) {
            add_error(result.diagnostics, "XN53P0002", "every native program input must contain a named module");
            continue;
        }
        const std::string key = fold_ascii(input.unit->module_name);
        if (!module_names.insert(key).second) {
            add_error(result.diagnostics, "XN53P0003", "this pipeline accepts one merged CompilationUnit per module");
            continue;
        }
        ProgramFile file;
        file.display_name = input.display_name.empty() ? input.unit->module_name : input.display_name;
        file.source_id = static_cast<SourceFileId>(index + 1U);
        file.unit = input.unit;
        semantic_files.push_back(std::move(file));
    }
    if (!result.diagnostics.empty()) return result;

    const SemanticResult semantic = analyze_program(semantic_files);
    if (!semantic.succeeded()) {
        result.diagnostics = semantic.diagnostics;
        return result;
    }

    // Materialise inferred return types into private copies of the units.
    std::vector<NativeProgramModuleInput> resolved;
    resolved.reserve(modules.size());
    for (const auto& input : modules) {
        auto unit = clone_unit(*input.unit);
        apply_inferred_return_types(*unit, semantic);
        resolved.push_back(NativeProgramModuleInput{input.display_name, std::move(unit)});
    }

    std::vector<X64ExternalFunctionSignature> exports;
    for (const auto& input : resolved) {
        std::vector<NativeSymbolDeclaration> declarations;
        std::vector<std::size_t> indices;
        for (std::size_t index = 0U; index < input.unit->functions.size(); ++index) {
            const auto& function = input.unit->functions[index];
            if (function.visibility != Visibility::Public || !function.has_body || !function.generic_parameters.empty()) continue;
            declarations.push_back(make_export_declaration(*input.unit, index));
            indices.push_back(index);
        }
        const auto symbols = build_native_symbol_table(declarations);
        if (!symbols.succeeded()) {
            result.diagnostics.insert(result.diagnostics.end(), symbols.diagnostics.begin(), symbols.diagnostics.end());
            continue;
        }
        for (std::size_t symbol_index = 0U; symbol_index < indices.size(); ++symbol_index) {
            const auto& function = input.unit->functions[indices[symbol_index]];
            const auto& symbol = symbols.symbols[symbol_index];
            X64ExternalFunctionSignature signature;
            signature.module_name = input.unit->module_name;
            signature.name = function.name;
            signature.return_type = function.return_type.empty() ? "void" : function.return_type;
            signature.mangled_name = symbol.mangled_name;
            signature.signature_key = symbol.signature_key;
            for (const auto& parameter : function.parameters) signature.parameter_types.push_back(parameter.type_name);
            exports.push_back(std::move(signature));
        }
    }
    if (!result.diagnostics.empty()) return result;

    std::vector<ObjectFile> objects;
    result.modules.reserve(resolved.size());
    objects.reserve(resolved.size());
    for (const auto& input : resolved) {
        X64CodegenOptions module_options = options;
        module_options.object_id = input.unit->module_name + "-native-object";
        module_options.skip_semantic_validation_ = true;
        module_options.imported_functions.clear();
        for (const auto& import : input.unit->imports) {
            for (const auto& exported : exports) {
                if (fold_ascii(import) == fold_ascii(exported.module_name))
                    module_options.imported_functions.push_back(exported);
            }
        }
        X64CodegenResult compiled = compile_x64_coff_object(*input.unit, std::move(module_options));
        if (!compiled.succeeded()) {
            result.diagnostics.insert(result.diagnostics.end(), compiled.diagnostics.begin(), compiled.diagnostics.end());
            continue;
        }
        objects.push_back(compiled.native_object.object_file);
        NativeProgramModuleOutput output;
        output.module_name = input.unit->module_name;
        output.codegen = std::move(compiled);
        result.modules.push_back(std::move(output));
    }
    if (!result.diagnostics.empty()) return result;
    result.link_plan = build_object_link_plan(options.target, objects);
    if (!result.link_plan.succeeded()) result.diagnostics = result.link_plan.diagnostics;
    return result;
}

NativeDataCodeArtifact make_native_global_data_artifact(
    const std::string& module_name, const std::string& name,
    const std::string& type_name, const std::vector<std::uint8_t>& initial_bytes,
    std::size_t alignment, bool read_only, bool linker_root) {
    NativeDataCodeArtifact artifact;
    artifact.declaration.symbol_id = fold_ascii(module_name) + "#global#" + fold_ascii(name);
    artifact.declaration.module_name = module_name;
    artifact.declaration.source_name = name;
    artifact.declaration.return_type = type_name;
    artifact.declaration.visibility = DropSymbolVisibility::Public;
    artifact.declaration.linkage = DropSymbolLinkage::External;
    artifact.declaration.entity_kind = NativeSymbolEntityKind::Global;
    artifact.declaration.defined = true;
    artifact.contents = initial_bytes;
    artifact.logical_size = initial_bytes.size();
    artifact.alignment = alignment;
    artifact.read_only = read_only;
    artifact.linker_root = linker_root;
    return artifact;
}

} // namespace xfrontend
