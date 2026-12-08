// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later

#include "xfrontend/control_flow.hpp"
#include "xfrontend/lifetime.hpp"
#include "xfrontend/linear_scan_allocator.hpp"
#include "xfrontend/module_resolver.hpp"
#include "xfrontend/native_cfg_bridge.hpp"
#include "xfrontend/parser.hpp"
#include "xfrontend/semantic.hpp"
#include "xfrontend/x64_codegen.hpp"
#include "test_report.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace xfrontend;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void run_case(const std::string& id, const std::function<void()>& body,
              int& passed, int& failed) {
    if (!xfrontend_test_report::should_run(id)) return;
    const auto started = std::chrono::steady_clock::now();
    try {
        body();
        ++passed;
        xfrontend_test_report::record(id, true, "", std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started).count());
    } catch (const std::exception& error) {
        ++failed;
        xfrontend_test_report::record(id, false, error.what(), std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started).count());
    }
}

ParseResult parse(const std::string& source) {
    return parse_source(source);
}

CompilationUnit parse_unit(const std::string& source) {
    auto parsed = parse(source);
    require(parsed.succeeded(), parsed.diagnostics.empty()
        ? "N115 parser failed without a diagnostic"
        : "N115 parser failed: " + parsed.diagnostics.front().code + " " +
            parsed.diagnostics.front().message + " | SOURCE=" + source);
    return std::move(parsed.unit);
}

const Expression* find_return_expression(const CompilationUnit& unit) {
    require(!unit.functions.empty() && unit.functions.front().body,
        "N115 test source has no function body");
    const Statement& body = *unit.functions.front().body;
    std::function<const Expression*(const Statement&)> visit = [&](const Statement& statement) -> const Expression* {
        if (statement.kind == StatementKind::Return && !statement.expressions.empty() && statement.expressions[0])
            return statement.expressions[0].get();
        for (const auto& child : statement.statements) {
            if (child) if (const auto* found = visit(*child)) return found;
        }
        if (statement.else_branch) return visit(*statement.else_branch);
        return nullptr;
    };
    return visit(body);
}

struct CompiledFixture {
    CompilationUnit unit;
    ControlFlowResult flow;
    X64CodegenResult codegen;
    std::vector<std::uint8_t> code;
};

CompiledFixture compile_fixture(const std::string& source, bool persistent_xmm = false) {
    CompiledFixture fixture;
    fixture.unit = parse_unit(source);
    const auto semantic = analyze_semantics(fixture.unit);
    require(semantic.succeeded(), semantic.diagnostics.empty()
        ? "N115 semantic analysis failed without a diagnostic"
        : "N115 semantic analysis failed: " + semantic.diagnostics.front().code + " " +
            semantic.diagnostics.front().message);
    fixture.flow = analyze_control_flow(fixture.unit);
    require(fixture.flow.succeeded(), fixture.flow.diagnostics.empty()
        ? "N115 CFG analysis failed without a diagnostic"
        : "N115 CFG analysis failed: " + fixture.flow.diagnostics.front().code + " " +
            fixture.flow.diagnostics.front().message);
    X64CodegenOptions options{"n115_typed_conditional_expression", make_coff_x86_64_object_target()};
    options.capture_n114_persistent_flow_xmm_expression_edges = persistent_xmm;
    fixture.codegen = compile_x64_coff_object(fixture.unit, std::move(options));
    require(fixture.codegen.succeeded(), fixture.codegen.diagnostics.empty()
        ? "N115 native code generation failed without a diagnostic"
        : "N115 native code generation failed: " + fixture.codegen.diagnostics.front().code + " " +
            fixture.codegen.diagnostics.front().message);
    const auto text_section = std::find_if(fixture.codegen.native_object.object_file.sections.begin(),
        fixture.codegen.native_object.object_file.sections.end(), [](const ObjectSection& section) {
            return section.kind == ObjectSectionKind::Text;
        });
    require(text_section != fixture.codegen.native_object.object_file.sections.end(),
        "N115 COFF object has no .text section");
    fixture.code = text_section->contents;
    return fixture;
}

const ControlFlowGraph& first_graph(const CompiledFixture& fixture) {
    require(!fixture.flow.functions.empty(), "N115 CFG result contains no function graph");
    return fixture.flow.functions.front();
}

std::vector<X64ExpressionBranchAnchor> anchors_for_function(
    const std::vector<X64ExpressionBranchAnchor>& source) {
    std::vector<X64ExpressionBranchAnchor> result;
    for (const auto& item : source) if (item.function_index == 0U) result.push_back(item);
    return result;
}

std::vector<X64ExpressionEdgeOccupancyCapture> occupancy_for_function(
    const std::vector<X64ExpressionEdgeOccupancyCapture>& source) {
    std::vector<X64ExpressionEdgeOccupancyCapture> result;
    for (const auto& item : source) if (item.function_index == 0U) result.push_back(item);
    return result;
}

std::vector<X64PersistentFlowXmmEdgeCapture> persistent_for_function(
    const std::vector<X64PersistentFlowXmmEdgeCapture>& source) {
    std::vector<X64PersistentFlowXmmEdgeCapture> result;
    for (const auto& item : source) if (item.function_index == 0U) result.push_back(item);
    return result;
}

void validate_anchors(const CompiledFixture& fixture) {
    const auto& graph = first_graph(fixture);
    const auto anchors = anchors_for_function(fixture.codegen.flow_expression_branch_anchors);
    const auto validation = validate_x64_expression_branch_anchors(
        fixture.code, graph.expression_controls, graph.edges, anchors, 0U);
    require(validation.succeeded, validation.diagnostics.empty()
        ? "N115 branch-anchor validation failed without a diagnostic"
        : "N115 branch-anchor validation failed: " + validation.diagnostics.front());
}

const X64ExpressionBranchAnchor& find_anchor(
    const std::vector<X64ExpressionBranchAnchor>& anchors,
    FlowExpressionId expression_id, FlowEdgeKind kind) {
    const auto found = std::find_if(anchors.begin(), anchors.end(), [&](const auto& anchor) {
        return anchor.expression_id == expression_id && anchor.edge_kind == kind;
    });
    require(found != anchors.end(), "N115 required branch anchor is missing");
    return *found;
}

void test_n115c01_parser_precedence_right_associativity_and_errors() {
    const std::string source =
        "module N115C01; public function Main() returns int { return true || false ? 1 : false ? 2 : 3; }";
    auto unit = parse_unit(source);
    const Expression* root = find_return_expression(unit);
    require(root != nullptr && root->kind == ExprKind::Conditional && root->text == "?:",
        "N115C01 top-level conditional node is missing");
    require(root->children.size() == 3U, "N115C01 conditional AST must have exactly three ordered children");
    require(root->children[0]->kind == ExprKind::Binary && root->children[0]->text == "||",
        "N115C01 conditional precedence must be lower than logical OR");
    require(root->children[2]->kind == ExprKind::Conditional,
        "N115C01 false arm must be recursively parsed for right associativity");
    require(root->span.start.byte_offset <= root->children[0]->span.start.byte_offset &&
            root->span.end.byte_offset == root->children[2]->span.end.byte_offset,
        "N115C01 outer conditional source span does not cover its complete expression");

    const auto missing_arm = parse(
        "module N115C01Bad; public function Main() returns int { return true ? : 3; }");
    require(!missing_arm.succeeded(), "N115C01 parser accepted a missing true arm");
    const auto missing_false = parse(
        "module N115C01Bad2; public function Main() returns int { return true ? 1 : ; }");
    require(!missing_false.succeeded(), "N115C01 parser accepted a missing false arm");
    const auto missing_colon = parse(
        "module N115C01Bad3; public function Main() returns int { return true ? 1; }");
    require(!missing_colon.succeeded(), "N115C01 parser accepted a conditional without ':'");
}

void test_n115c02_semantic_numeric_join_and_alias_promotion() {
    const std::vector<std::pair<std::string, std::string>> fixtures = {
        {"module N115C02A; public function Main(bool c) { return c ? 1 : 2; }", "int"},
        {"module N115C02B; public function Main(bool c, float f) { return c ? 1 : f; }", "float"},
        {"module N115C02C; public function Main(bool c, double d) { return c ? d : 2; }", "double"},
        {"module N115C02D; public function Main(bool c, integer i) { return c ? i : 2; }", "int"}
    };
    for (const auto& item : fixtures) {
        auto unit = parse_unit(item.first);
        const auto semantic = analyze_semantics(unit);
        require(semantic.succeeded(), semantic.diagnostics.empty()
            ? "N115C02 semantic analysis failed"
            : "N115C02 semantic error: " + semantic.diagnostics.front().code + " " + semantic.diagnostics.front().message);
        require(!semantic.functions.empty(), "N115C02 SemanticResult omitted function metadata");
        require(semantic.functions.front().inferred_return_type == item.second,
            "N115C02 expected numeric conditional return promotion to '" + item.second +
                "' but observed '" + semantic.functions.front().inferred_return_type + "'");
    }
}

void test_n115c03_non_boolean_condition_is_rejected() {
    auto unit = parse_unit(
        "module N115C03; public function Main() returns int { return 1 ? 2 : 3; }");
    const auto semantic = analyze_semantics(unit);
    require(!semantic.succeeded(), "N115C03 semantic analyzer accepted a numeric conditional condition");
    require(std::any_of(semantic.diagnostics.begin(), semantic.diagnostics.end(), [](const Diagnostic& diagnostic) {
        return diagnostic.code == "XSEM0040";
    }), "N115C03 missing XSEM0040 conditional-bool diagnostic");
}

void test_n115c04_boolean_string_and_pointer_arms_are_rejected() {
    const std::vector<std::string> sources = {
        "module N115C04A; public function Main(bool c) returns int { return c ? true : 3; }",
        "module N115C04B; public function Main(bool c) returns int { return c ? 2 : false; }",
        "module N115C04C; public function Main(bool c) returns int { return c ? \"text\" : 3; }",
        "module N115C04D; public function Main(bool c, int* p) returns int { return c ? p : 3; }"
    };
    for (const auto& source : sources) {
        auto unit = parse_unit(source);
        const auto semantic = analyze_semantics(unit);
        require(!semantic.succeeded(), "N115C04 semantic analyzer accepted a non-numeric conditional arm");
        require(std::any_of(semantic.diagnostics.begin(), semantic.diagnostics.end(), [](const Diagnostic& diagnostic) {
            return diagnostic.code == "XSEM0041" || diagnostic.code == "XSEM0042";
        }), "N115C04 missing numeric-arm diagnostic");
    }
}

void test_n115c05_cfg_has_four_independent_conditional_edges_and_bridge() {
    auto unit = parse_unit(
        "module N115C05; public function Main(int x) returns int { return true ? x : 7; }");
    const auto flow = analyze_control_flow(unit);
    require(flow.succeeded(), flow.diagnostics.empty() ? "N115C05 CFG failed" : flow.diagnostics.front().message);
    require(flow.functions.size() == 1U, "N115C05 expected one function graph");
    const auto& graph = flow.functions.front();
    require(graph.expression_controls.size() == 1U, "N115C05 expected one conditional expression control");
    const auto& control = graph.expression_controls.front();
    require(control.kind == ExprKind::Conditional && control.operator_text == "?:" &&
            control.ast_expression != nullptr && control.ast_expression->children.size() == 3U,
        "N115C05 control identity is not bound to the exact three-child conditional AST");
    std::vector<const FlowEdge*> split_true, split_false, merge_true, merge_false;
    for (const auto& edge : graph.edges) {
        if (edge.domain != FlowEdgeDomain::Expression || edge.expression_id != control.id) continue;
        if (edge.kind == FlowEdgeKind::ConditionalEvaluateTrue) split_true.push_back(&edge);
        if (edge.kind == FlowEdgeKind::ConditionalEvaluateFalse) split_false.push_back(&edge);
        if (edge.kind == FlowEdgeKind::ConditionalTrueMerge) merge_true.push_back(&edge);
        if (edge.kind == FlowEdgeKind::ConditionalFalseMerge) merge_false.push_back(&edge);
    }
    require(split_true.size() == 1U && split_false.size() == 1U &&
            merge_true.size() == 1U && merge_false.size() == 1U,
        "N115C05 expected exactly four dedicated conditional edges");
    require(split_true[0]->from_block_id == split_false[0]->from_block_id &&
            split_true[0]->to_block_id != split_false[0]->to_block_id &&
            split_true[0]->analysis_feasible && !split_false[0]->analysis_feasible &&
            merge_true[0]->to_block_id == merge_false[0]->to_block_id &&
            merge_true[0]->from_block_id != merge_false[0]->from_block_id,
        "N115C05 conditional edges do not form a distinct-entry/common-merge topology");
    const auto native = lower_control_flow_to_native_register_ir(unit);
    require(native.succeeded, native.diagnostics.empty()
        ? "N115C05 native CFG bridge failed"
        : "N115C05 native CFG bridge failed: " + native.diagnostics.front().message);
    require(native.functions.size() == 1U && native.functions.front().expression_controls.size() == 1U,
        "N115C05 native bridge dropped conditional identity");
}

void test_n115c06_codegen_emits_jz_true_jmp_false_fallthrough_and_anchors() {
    const auto fixture = compile_fixture(
        "module N115C06; public function Main(bool c, int x) returns double { return c ? x : 2.5; }");
    validate_anchors(fixture);
    const auto& graph = first_graph(fixture);
    require(graph.expression_controls.size() == 1U, "N115C06 expected one conditional control");
    const FlowExpressionId id = graph.expression_controls.front().id;
    const auto anchors = anchors_for_function(fixture.codegen.flow_expression_branch_anchors);
    require(anchors.size() == 4U, "N115C06 expected four conditional branch anchors");
    const auto& true_split = find_anchor(anchors, id, FlowEdgeKind::ConditionalEvaluateTrue);
    const auto& false_split = find_anchor(anchors, id, FlowEdgeKind::ConditionalEvaluateFalse);
    const auto& true_merge = find_anchor(anchors, id, FlowEdgeKind::ConditionalTrueMerge);
    const auto& false_merge = find_anchor(anchors, id, FlowEdgeKind::ConditionalFalseMerge);
    require(true_split.encoding == X64ExpressionBranchEncoding::ConditionalRel32 && !true_split.conditional_taken &&
            false_split.encoding == X64ExpressionBranchEncoding::ConditionalRel32 && false_split.conditional_taken &&
            true_merge.encoding == X64ExpressionBranchEncoding::UnconditionalRel32 &&
            false_merge.encoding == X64ExpressionBranchEncoding::Fallthrough,
        "N115C06 codegen branch shape is not JZ / true JMP / false fallthrough");
    require(fixture.code[true_split.instruction_offset] == 0x0FU &&
            fixture.code[true_split.instruction_offset + 1U] == 0x84U &&
            fixture.code[true_merge.instruction_offset] == 0xE9U,
        "N115C06 emitted machine bytes do not contain the expected JZ and JMP opcodes");

    (void)compile_fixture(
        "module N115C06Int; public function Main(bool c) returns int { return c ? 7 : 9; }");
    (void)compile_fixture(
        "module N115C06Float; public function Main(bool c, float f) returns float { return c ? f : 9; }");
    (void)compile_fixture(
        "module N115C06Double; public function Main(bool c, double d) returns double { return c ? d : 9; }");
}

void test_n115c07_legacy_xmm_occupancy_is_live_at_all_logical_seams_inside_conditional() {
    const auto fixture = compile_fixture(
        "module N115C07; public function Main(bool take_left, bool take_right, double seed) returns double { "
        "return seed + ((take_left && take_right) ? 2.0 : 3.0); }");
    const auto& graph = first_graph(fixture);
    require(graph.expression_controls.size() == 2U,
        "N115C07 expected one logical && control and one conditional control");
    const auto logical = std::find_if(graph.expression_controls.begin(), graph.expression_controls.end(), [](const auto& control) {
        return control.kind == ExprKind::Binary && control.operator_text == "&&";
    });
    require(logical != graph.expression_controls.end(), "N115C07 logical condition control is missing");
    const auto captures = occupancy_for_function(fixture.codegen.flow_expression_edge_occupancy_captures);
    require(captures.size() == 4U,
        "N115C07 Legacy Expression occupancy must contain only the four logical edges");
    for (const auto& capture : captures) {
        require(capture.expression_id == logical->id && capture.xmm_depth > 0U &&
                !capture.xmm_stack_order.empty() && !capture.xmm_occupancy.empty(),
            "N115C07 logical seam failed to capture the active parent floating XMM temporary");
    }
    const auto anchors = anchors_for_function(fixture.codegen.flow_expression_branch_anchors);
    require(anchors.size() == 8U,
        "N115C07 expected four logical plus four conditional machine anchors");
    const auto validation = validate_x64_expression_edge_occupancy_captures(
        fixture.code, graph.expression_controls, graph.edges, anchors, captures, 0U);
    require(validation.succeeded, validation.diagnostics.empty()
        ? "N115C07 legacy occupancy validator failed"
        : "N115C07 legacy occupancy validator failed: " + validation.diagnostics.front());
}

void test_n115c08_conditional_branch_anchor_validator_fails_closed() {
    const auto fixture = compile_fixture(
        "module N115C08; public function Main(bool c) returns int { return c ? 11 : 29; }");
    const auto& graph = first_graph(fixture);
    auto anchors = anchors_for_function(fixture.codegen.flow_expression_branch_anchors);
    require(anchors.size() == 4U, "N115C08 baseline anchor count is not four");
    const auto valid = validate_x64_expression_branch_anchors(
        fixture.code, graph.expression_controls, graph.edges, anchors, 0U);
    require(valid.succeeded, "N115C08 unmodified anchors must validate before corruption probes");

    auto missing = anchors;
    missing.pop_back();
    require(!validate_x64_expression_branch_anchors(
        fixture.code, graph.expression_controls, graph.edges, missing, 0U).succeeded,
        "N115C08 validator accepted a missing conditional anchor");

    auto duplicate = anchors;
    duplicate.push_back(duplicate.front());
    require(!validate_x64_expression_branch_anchors(
        fixture.code, graph.expression_controls, graph.edges, duplicate, 0U).succeeded,
        "N115C08 validator accepted a duplicate conditional anchor");

    auto bad_opcode = fixture.code;
    const auto jcc = std::find_if(anchors.begin(), anchors.end(), [](const auto& anchor) {
        return anchor.edge_kind == FlowEdgeKind::ConditionalEvaluateTrue;
    });
    require(jcc != anchors.end(), "N115C08 true split anchor is missing");
    bad_opcode[jcc->instruction_offset + 1U] = 0x85U;
    require(!validate_x64_expression_branch_anchors(
        bad_opcode, graph.expression_controls, graph.edges, anchors, 0U).succeeded,
        "N115C08 validator accepted a JNZ opcode substituted for JZ");

    auto bad_rel32 = fixture.code;
    bad_rel32[jcc->displacement_offset] ^= 0x40U;
    require(!validate_x64_expression_branch_anchors(
        bad_rel32, graph.expression_controls, graph.edges, anchors, 0U).succeeded,
        "N115C08 validator accepted a corrupted conditional rel32 target");
}

std::unique_ptr<Expression> n115c09_identifier(const std::string& name, const SourceSpan& span) {
    auto expression = std::make_unique<Expression>();
    expression->kind = ExprKind::Identifier;
    expression->text = name;
    expression->span = span;
    return expression;
}

std::unique_ptr<Expression> n115c09_synthetic_reset_call(const SourceSpan& span) {
    auto receiver = n115c09_identifier("owner", span);
    auto member = std::make_unique<Expression>();
    member->kind = ExprKind::Member;
    member->text = "Reset";
    member->span = span;
    member->children.push_back(std::move(receiver));

    auto call = std::make_unique<Expression>();
    call->kind = ExprKind::Call;
    call->span = span;
    call->children.push_back(std::move(member));
    return call;
}

std::unique_ptr<Expression> n115c09_synthetic_alias_read_call(const SourceSpan& span) {
    auto call = std::make_unique<Expression>();
    call->kind = ExprKind::Call;
    call->span = span;
    call->children.push_back(n115c09_identifier("PrintLine", span));
    call->children.push_back(n115c09_identifier("alias", span));
    return call;
}

void test_n115c09_conditional_lifetime_side_state_merge() {
    auto unit = parse_unit(
        "module N115C09SideState; public function Main(bool choose) { "
        "Unique[Device] owner = Unique[Device].Create(); "
        "alias = owner.Get(); choose ? 1 : 2; PrintLine alias; }");
    require(unit.functions.size() == 1U && unit.functions[0].body,
        "N115C09 side-state fixture did not parse into one host function");

    Statement& body = *unit.functions[0].body;
    Statement* conditional_statement = nullptr;
    Statement* post_conditional_read = nullptr;
    for (std::size_t i = 0; i < body.statements.size(); ++i) {
        Statement* statement = body.statements[i].get();
        if (statement == nullptr || statement->kind != StatementKind::Expression ||
            statement->expressions.empty() || !statement->expressions[0]) continue;
        Expression& expression = *statement->expressions[0];
        if (expression.kind == ExprKind::Conditional) {
            conditional_statement = statement;
            if (i + 1U < body.statements.size()) post_conditional_read = body.statements[i + 1U].get();
            break;
        }
    }
    require(conditional_statement != nullptr && post_conditional_read != nullptr &&
            post_conditional_read->kind == StatementKind::Expression &&
            !post_conditional_read->expressions.empty() && post_conditional_read->expressions[0],
        "N115C09 side-state fixture is missing the Conditional or following alias read");

    Expression& conditional = *conditional_statement->expressions[0];
    require(conditional.children.size() == 3U && conditional.children[1] && conditional.children[2],
        "N115C09 side-state fixture has a malformed three-child Conditional AST");
    const Expression& post_read_call = *post_conditional_read->expressions[0];
    require(post_read_call.kind == ExprKind::Call && post_read_call.children.size() >= 2U &&
            post_read_call.children[1],
        "N115C09 side-state fixture does not contain a PrintLine alias call");
    const SourceSpan post_read_span = post_read_call.children[1]->span;
    conditional.children[1] = n115c09_synthetic_reset_call(conditional.children[1]->span);
    conditional.children[2] = n115c09_synthetic_alias_read_call(conditional.children[2]->span);

    // Deliberately run only the public Lifetime pass. This synthetic AST is not
    // a semantically valid X program and must never enter Semantic/CFG/Codegen.
    const auto lifetime = analyze_lifetimes(unit);
    std::vector<const Diagnostic*> stale_alias_diagnostics;
    for (const auto& diagnostic : lifetime.diagnostics) {
        if (diagnostic.code == "XLIFE0005") stale_alias_diagnostics.push_back(&diagnostic);
    }
    require(stale_alias_diagnostics.size() == 1U,
        "N115C09 Conditional side-state merge must emit exactly one XLIFE0005");
    require(stale_alias_diagnostics.front()->span.start.byte_offset == post_read_span.start.byte_offset,
        "N115C09 XLIFE0005 must point to the alias read after the Conditional, not the false arm");
}

void test_n115c09_lifetime_module_inference_and_legacy_channel_isolation() {
    test_n115c09_conditional_lifetime_side_state_merge();
    const std::string source =
        "module N115C09; public function Main(bool take_left, bool take_right, double seed) returns double { "
        "return seed + ((take_left && take_right) ? 2.0 : 3.0); }";
    auto unit = parse_unit(source);
    const auto lifetime = analyze_lifetimes(unit);
    require(lifetime.succeeded(), lifetime.diagnostics.empty()
        ? "N115C09 lifetime analysis failed"
        : "N115C09 lifetime error: " + lifetime.diagnostics.front().code + " " + lifetime.diagnostics.front().message);

    auto conditional_borrow_unit = parse_unit(
        "module N115C09Life; public function Escape(bool condition, borrow *Device borrowed, *Device other) "
        "returns *Device { return condition ? borrowed : other; }");
    const auto conditional_borrow = analyze_lifetimes(conditional_borrow_unit);
    require(std::any_of(conditional_borrow.diagnostics.begin(), conditional_borrow.diagnostics.end(),
        [](const Diagnostic& diagnostic) { return diagnostic.code == "XLIFE0001"; }),
        "N115C09 Lifetime roots did not conservatively include the borrow from both conditional arms");

    auto library = std::make_shared<CompilationUnit>(parse_unit(
        "module N115C09Lib; public function Select(int value) returns int { return value; } "
        "public function Select(double value) returns double { return value; }"));
    auto application = std::make_shared<CompilationUnit>(parse_unit(
        "module N115C09App; import N115C09Lib; public function Main() returns double { "
        "return N115C09Lib.Select(true ? 1 : 2.0); }"));
    const auto modules = resolve_modules({
        ProgramFile{"N115C09Lib.x", InvalidSourceFileId, library},
        ProgramFile{"N115C09App.x", InvalidSourceFileId, application}
    });
    require(modules.succeeded(), modules.diagnostics.empty()
        ? "N115C09 module resolver failed"
        : "N115C09 module resolution error: " + modules.diagnostics.front().code + " " + modules.diagnostics.front().message);

    auto incompatible_library = std::make_shared<CompilationUnit>(parse_unit(
        "module N115C09BadLib; public function Accept(int value) returns int { return value; }"));
    auto incompatible_application = std::make_shared<CompilationUnit>(parse_unit(
        "module N115C09BadApp; import N115C09BadLib; public function Main() returns int { "
        "return N115C09BadLib.Accept(true ? 1 : 2.0); }"));
    const auto incompatible_modules = resolve_modules({
        ProgramFile{"N115C09BadLib.x", InvalidSourceFileId, incompatible_library},
        ProgramFile{"N115C09BadApp.x", InvalidSourceFileId, incompatible_application}
    });
    require(!incompatible_modules.succeeded() &&
            std::any_of(incompatible_modules.diagnostics.begin(), incompatible_modules.diagnostics.end(),
                [](const Diagnostic& diagnostic) { return diagnostic.code == "XMOD0012"; }),
        "N115C09 module resolver failed to infer the floating conditional type and reject int-only overload");

    X64CodegenOptions options{"n115_typed_conditional_expression_persistent_probe", make_coff_x86_64_object_target()};
    options.capture_n114_persistent_flow_xmm_expression_edges = true;
    const auto semantic = analyze_semantics(unit);
    require(semantic.succeeded(), "N115C09 semantic analysis failed before channel isolation probe");
    const auto flow = analyze_control_flow(unit);
    require(flow.succeeded(), "N115C09 CFG analysis failed before channel isolation probe");
    const auto generated = compile_x64_coff_object(unit, options);
    require(generated.succeeded(), generated.diagnostics.empty()
        ? "N115C09 codegen failed"
        : "N115C09 codegen error: " + generated.diagnostics.front().code + " " + generated.diagnostics.front().message);
    const auto& graph = flow.functions.front();
    const auto anchors = anchors_for_function(generated.flow_expression_branch_anchors);
    const auto legacy = occupancy_for_function(generated.flow_expression_edge_occupancy_captures);
    const auto persistent = persistent_for_function(generated.persistent_flow_xmm_edge_captures);
    require(legacy.size() == 4U && persistent.size() == 4U,
        "N115C09 both N114 legacy and persistent channels must remain restricted to four logical edges");
    require(anchors.size() == 8U,
        "N115C09 branch-anchor channel must independently include both four-edge expression domains");
    for (const auto& item : legacy) {
        require(item.edge_kind == FlowEdgeKind::ExpressionEvaluateRhs ||
                item.edge_kind == FlowEdgeKind::ExpressionShortCircuit ||
                item.edge_kind == FlowEdgeKind::ExpressionRhsMerge ||
                item.edge_kind == FlowEdgeKind::ExpressionShortMerge,
            "N115C09 a conditional edge leaked into the Legacy occupancy channel");
    }
    for (const auto& item : persistent) {
        require(item.edge_kind == FlowEdgeKind::ExpressionEvaluateRhs ||
                item.edge_kind == FlowEdgeKind::ExpressionShortCircuit ||
                item.edge_kind == FlowEdgeKind::ExpressionRhsMerge ||
                item.edge_kind == FlowEdgeKind::ExpressionShortMerge,
            "N115C09 a conditional edge leaked into the Persistent Flow-XMM channel");
    }
    const auto persistent_validation = validate_x64_persistent_flow_xmm_edge_captures(
        graph.expression_controls, graph.edges, anchors, persistent, 0U);
    require(persistent_validation.succeeded, persistent_validation.diagnostics.empty()
        ? "N115C09 persistent logical-only validator failed"
        : "N115C09 persistent validator failed: " + persistent_validation.diagnostics.front());
    const NativeRegisterAllocationOptions allocator_defaults;
    require(allocator_defaults.spill_call_crossing,
        "N115C09 default call-crossing spill policy was unexpectedly disabled");
}

} // namespace

void run_n115_typed_conditional_expression_tests(int& passed, int& failed) {
    run_case("N115C01", test_n115c01_parser_precedence_right_associativity_and_errors, passed, failed);
    run_case("N115C02", test_n115c02_semantic_numeric_join_and_alias_promotion, passed, failed);
    run_case("N115C03", test_n115c03_non_boolean_condition_is_rejected, passed, failed);
    run_case("N115C04", test_n115c04_boolean_string_and_pointer_arms_are_rejected, passed, failed);
    run_case("N115C05", test_n115c05_cfg_has_four_independent_conditional_edges_and_bridge, passed, failed);
    run_case("N115C06", test_n115c06_codegen_emits_jz_true_jmp_false_fallthrough_and_anchors, passed, failed);
    run_case("N115C07", test_n115c07_legacy_xmm_occupancy_is_live_at_all_logical_seams_inside_conditional, passed, failed);
    run_case("N115C08", test_n115c08_conditional_branch_anchor_validator_fails_closed, passed, failed);
    run_case("N115C09", test_n115c09_lifetime_module_inference_and_legacy_channel_isolation, passed, failed);
}
