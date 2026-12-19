// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later

#include "xfrontend/x64_codegen.hpp"
#include "xfrontend/parser.hpp"
#include "test_report.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace xfrontend;

void n48_require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void n48_case(const std::string& id, const std::function<void()>& body, int& passed, int& failed) {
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

CompilationUnit parse_unit(const std::string& source) {
    auto parsed = parse_source(source);
    if (!parsed.succeeded())
        throw std::runtime_error("N48 source parse failed: " + parsed.diagnostics.front().code + " " + parsed.diagnostics.front().message);
    return std::move(parsed.unit);
}

void compile_literal_case(std::size_t index) {
    const std::string source = "module App; public function Main() returns int { return " +
        std::to_string(static_cast<long long>(index) - 250LL) + "; }";
    const auto result = compile_x64_coff_object(parse_unit(source), X64CodegenOptions{"n48_literal", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "integer literal did not lower to a valid COFF object");
    n48_require(std::count_if(result.native_object.object_file.sections.begin(), result.native_object.object_file.sections.end(), [](const ObjectSection& section) { return section.kind == ObjectSectionKind::Text; }) == 1U, "literal program must emit one function text section");
    n48_require(result.native_object.object_file.sections[0U].comdat, "Win64 function section must be COMDAT");
    n48_require(result.native_object.object_file.sections[0U].contents.size() >= 20U, "machine-code prologue/body/epilogue is unexpectedly short");
    n48_require(result.object_bytes.size() > result.native_object.object_file.sections[0U].contents.size(), "serialized COFF object is missing headers/symbol data");
}

void compile_call_arithmetic_case(std::size_t index) {
    const auto unit = parse_unit(
        "module App;\n"
        "public function Main() returns int { int left = 17; int right = 25; return Add(left, right); }\n"
        "private function Add(int left, int right) returns int { return left * 2 + right / 1 - left % 2; }\n");
    const auto result = compile_x64_coff_object(unit, X64CodegenOptions{"n48_call_" + std::to_string(index), make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "Win64 function call or arithmetic lowering failed");
    n48_require(std::count_if(result.native_object.object_file.sections.begin(), result.native_object.object_file.sections.end(), [](const ObjectSection& section) { return section.kind == ObjectSectionKind::Text; }) == 2U, "Main and Add must each have a separate COMDAT text section");
    n48_require(std::count_if(result.native_object.object_file.relocations.begin(), result.native_object.object_file.relocations.end(), [](const ObjectRelocation& relocation) { return relocation.kind == ObjectRelocationKind::CoffRelative32; }) == 1, "direct function call must produce one COFF REL32 relocation");
    n48_require(result.native_object.object_file.relocations.front().kind == ObjectRelocationKind::CoffRelative32,
                "Win64 call must use AMD64 COFF REL32 relocation");
    const auto roundtrip = read_binary_object(result.object_bytes);
    n48_require(roundtrip.succeeded(), "N48 COFF object must survive binary roundtrip");
    n48_require(std::count_if(roundtrip.object_file.relocations.begin(), roundtrip.object_file.relocations.end(), [](const ObjectRelocation& relocation) { return relocation.kind == ObjectRelocationKind::CoffRelative32; }) == 1, "COFF roundtrip lost call relocation");
}

void compile_control_flow_case(std::size_t index) {
    const auto unit = parse_unit(
        "module Flow;\n"
        "public function Main() returns int {\n"
        "  int value = " + std::to_string(index % 11U) + ";\n"
        "  if (value < 5) { value = value + 7; } else { value = value - 2; }\n"
        "  while (value > 9) { value = value - 1; }\n"
        "  return value;\n"
        "}\n");
    const auto result = compile_x64_coff_object(unit, X64CodegenOptions{"n48_flow_" + std::to_string(index), make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "if/else/while x64 lowering failed");
    const auto& code = result.native_object.object_file.sections.front().contents;
    n48_require(std::find(code.begin(), code.end(), 0x0FU) != code.end(), "conditional branch opcode was not emitted");
    n48_require(std::find(code.begin(), code.end(), 0xE9U) != code.end(), "control-flow jump opcode was not emitted");
}

void compile_four_arg_and_external_case(std::size_t index) {
    const auto four_arg = parse_unit(
        "module Abi;\n"
        "public function Main() returns int { return Sum4(1, 2, 3, 4); }\n"
        "private function Sum4(int a, int b, int c, int d) returns int { return a + b + c + d; }\n");
    const auto four_result = compile_x64_coff_object(four_arg,
        X64CodegenOptions{"n48_four_arg_" + std::to_string(index), make_coff_x86_64_object_target()});
    n48_require(four_result.succeeded(), "four-register Win64 call lowering failed");
    n48_require(std::count_if(four_result.native_object.object_file.relocations.begin(), four_result.native_object.object_file.relocations.end(), [](const ObjectRelocation& relocation) { return relocation.kind == ObjectRelocationKind::CoffRelative32; }) == 1,
                "four-register call must emit one relocation");

    const auto external = parse_unit(
        "module ExternalApp;\n"
        "public function External(int value) returns int;\n"
        "public function Main() returns int { return External(7); }\n");
    const auto external_result = compile_x64_coff_object(external,
        X64CodegenOptions{"n48_external_" + std::to_string(index), make_coff_x86_64_object_target()});
    n48_require(external_result.succeeded(), "declared external function must lower to an unresolved COFF symbol");
    n48_require(std::count_if(external_result.native_object.object_file.relocations.begin(), external_result.native_object.object_file.relocations.end(), [](const ObjectRelocation& relocation) { return relocation.kind == ObjectRelocationKind::CoffRelative32; }) == 1,
                "external function call must emit one relocation");
    n48_require(std::any_of(external_result.native_object.object_file.symbols.begin(),
        external_result.native_object.object_file.symbols.end(), [](const ObjectSymbol& symbol) {
            return symbol.kind == ObjectSymbolKind::Function && !symbol.defined;
        }), "external function call must preserve an undefined COFF function symbol");
}

void reject_public_codegen_non_pointer_dereference() {
    const auto invalid = parse_unit(
        "module Guard;\n"
        "public function Main(bool flag) { bool value = *flag; }\n");
    const auto result = compile_x64_coff_object(
        invalid, X64CodegenOptions{"n48-semantic-validation-guard", make_coff_x86_64_object_target()});
    n48_require(!result.succeeded(),
                "public object codegen must reject invalid dereference before emitting an object");
    n48_require(std::any_of(result.diagnostics.begin(), result.diagnostics.end(), [](const Diagnostic& diagnostic) {
        return diagnostic.code == "XSEM0037";
    }), "public object codegen must preserve the XSEM0037 semantic diagnostic");
    n48_require(result.object_bytes.empty() && result.native_object.object_file.sections.empty(),
                "invalid source must not produce object bytes or sections");
}

void reject_unsupported_case(std::size_t index) {
    const auto float_unit = parse_unit("module FloatSmoke; public function Main() returns double { double value = 1.5; return value + 2.5; }");
    const auto float_result = compile_x64_coff_object(float_unit, X64CodegenOptions{"n48_float_extension_" + std::to_string(index), make_coff_x86_64_object_target()});
    n48_require(float_result.succeeded(), "N51 floating-point extension must preserve N48 backend entry point");
    const std::vector<std::uint8_t> add_sd{0xF2U, 0x0FU, 0x58U};
    const bool has_scalar_fp = std::any_of(float_result.native_object.object_file.sections.begin(), float_result.native_object.object_file.sections.end(), [&add_sd](const ObjectSection& section) {
        return std::search(section.contents.begin(), section.contents.end(), add_sd.begin(), add_sd.end()) != section.contents.end();
    });
    n48_require(has_scalar_fp, "double expression must lower to a scalar SSE2 instruction");

    const auto abi_unit = parse_unit("module Bad; public function Main(int a, int b, int c, int d, int e) returns int { return a; }");
    const auto abi_result = compile_x64_coff_object(abi_unit, X64CodegenOptions{"n48_bad_abi_" + std::to_string(index), make_coff_x86_64_object_target()});
    n48_require(!abi_result.succeeded() && !abi_result.diagnostics.empty(), "more than four Win64 register arguments must be rejected in N48 initial subset");

    const auto missing_return = parse_unit("module Bad; public function Main() returns int { int value = 1; }");
    const auto return_result = compile_x64_coff_object(missing_return, X64CodegenOptions{"n48_bad_return_" + std::to_string(index), make_coff_x86_64_object_target()});
    n48_require(!return_result.succeeded() && !return_result.diagnostics.empty(), "non-void fallthrough must be rejected, not silently return zero");
}

void compile_radix_and_suffix_integer_literal() {
    const auto unit = parse_unit(
        "module NumericCodegen; public function Main() returns int { return 0xFF_FFi32; }");
    const auto result = compile_x64_coff_object(
        unit, X64CodegenOptions{"numeric_hex_suffix", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "hex integer suffix literal must lower through x64 codegen");
}

void compile_exponent_only_double_literal() {
    const auto unit = parse_unit(
        "module NumericExponent; public function Main() returns double { double value = 1e3; return value; }");
    const auto result = compile_x64_coff_object(
        unit, X64CodegenOptions{"numeric_exponent_double", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "exponent-only unsuffixed literal must be lowered as double");
}

void compile_float32_suffix_and_folded_expression() {
    const auto unit = parse_unit(
        "module NumericFloat32; public function Main() returns float { float value = 1.25f32 + 2.5f32; return value; }");
    const auto result = compile_x64_coff_object(
        unit, X64CodegenOptions{"numeric_float32_fold", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "f32 literals and folded f32 expressions must lower successfully");
    const auto& text = result.native_object.object_file.sections.front().contents;
    n48_require(std::find(text.begin(), text.end(), 0xF3U) != text.end(),
                "float32 lowering should contain a single-precision instruction prefix");
}



void compile_octal_integer_literal() {
    const auto unit = parse_unit(
        "module NumericOctal; public function Main() returns int { return 0o377i32; }");
    const auto result = compile_x64_coff_object(
        unit, X64CodegenOptions{"numeric_octal_suffix", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "octal integer suffix literal must lower through x64 codegen");
}


bool n48_has_sequence(const std::vector<std::uint8_t>& bytes,
                      const std::vector<std::uint8_t>& sequence) {
    return std::search(bytes.begin(), bytes.end(), sequence.begin(), sequence.end()) != bytes.end();
}

std::vector<std::uint8_t> n48_text_bytes(const X64CodegenResult& result) {
    for (const auto& section : result.native_object.object_file.sections)
        if (section.kind == ObjectSectionKind::Text) return section.contents;
    return {};
}

std::vector<std::uint8_t> n48_mov_rax_imm64(std::uint64_t value) {
    std::vector<std::uint8_t> sequence{0x48U, 0xB8U};
    for (unsigned int shift = 0U; shift < 64U; shift += 8U) {
        sequence.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFFU));
    }
    return sequence;
}

void n48_require_folded_integer_constant(const std::string& source,
                                         std::uint64_t expected_bits,
                                         const std::string& label) {
    const auto result = compile_x64_coff_object(
        parse_unit(source), X64CodegenOptions{label, make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), label + ": constant expression must compile");
    n48_require(result.stats.constant_folded_expressions > 0U,
                label + ": integer constant expression must be folded");
    n48_require(n48_has_sequence(n48_text_bytes(result), n48_mov_rax_imm64(expected_bits)),
                label + ": folded result bits do not match the fixed-width expectation");
}

void compile_fixed_width_integer_arithmetic() {
    const auto signed_unit = parse_unit(
        "module FixedWidth; public function Add(int32 left, int32 right) returns int32 { return left + right; }");
    const auto signed_result = compile_x64_coff_object(
        signed_unit, X64CodegenOptions{"fixed_width_add_i32", make_coff_x86_64_object_target()});
    n48_require(signed_result.succeeded(), "int32 arithmetic must compile");
    const auto signed_code = n48_text_bytes(signed_result);
    n48_require(n48_has_sequence(signed_code, {0x01U, 0xC8U}), "int32 add must use 32-bit ADD, not qword ADD");
    n48_require(n48_has_sequence(signed_code, {0x48U, 0x63U, 0xC0U}), "int32 result must be sign-extended canonically");

    const auto narrow_unit = parse_unit(
        "module FixedWidth; public function AddSmall(int8 left, int8 right) returns int32 { return left + right; }");
    const auto narrow_result = compile_x64_coff_object(
        narrow_unit, X64CodegenOptions{"fixed_width_add_i8", make_coff_x86_64_object_target()});
    n48_require(narrow_result.succeeded(), "int8 parameters must promote into int32 arithmetic");
    n48_require(n48_has_sequence(n48_text_bytes(narrow_result), {0x48U, 0x0FU, 0xBEU, 0xC0U}),
                "signed int8 parameter must be sign-extended before promotion");
}

void compile_unsigned_division_and_comparison() {
    const auto divide_unit = parse_unit(
        "module FixedWidth; public function Divide(uint32 left, uint32 right) returns uint32 { return left / right; }");
    const auto divide_result = compile_x64_coff_object(
        divide_unit, X64CodegenOptions{"fixed_width_div_u32", make_coff_x86_64_object_target()});
    n48_require(divide_result.succeeded(), "uint32 division must compile");
    n48_require(n48_has_sequence(n48_text_bytes(divide_result), {0x31U, 0xD2U, 0xF7U, 0xF1U}),
                "uint32 division must use zero-extended DIV ECX, not signed IDIV");

    const auto compare_unit = parse_unit(
        "module FixedWidth; public function Less(uint32 left, uint32 right) returns bool { return left < right; }");
    const auto compare_result = compile_x64_coff_object(
        compare_unit, X64CodegenOptions{"fixed_width_cmp_u32", make_coff_x86_64_object_target()});
    n48_require(compare_result.succeeded(), "uint32 comparison must compile");
    n48_require(n48_has_sequence(n48_text_bytes(compare_result), {0x0FU, 0x92U, 0xC0U}),
                "uint32 less-than must use unsigned SETB");
}

void compile_signed_shift_and_runtime_count_guard() {
    const auto unit = parse_unit(
        "module FixedWidth; public function Shift(int32 value, int32 count) returns int32 { return value >> count; }");
    const auto result = compile_x64_coff_object(
        unit, X64CodegenOptions{"fixed_width_sar_i32", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "signed int32 shift must compile");
    const auto code = n48_text_bytes(result);
    n48_require(n48_has_sequence(code, {0xD3U, 0xF8U}), "signed int32 right shift must use SAR EAX,CL");
    n48_require(n48_has_sequence(code, {0x0FU, 0x0BU}), "dynamic invalid shift count must have a native trap block");
    n48_require(n48_has_sequence(code, {0x48U, 0x83U, 0xF9U, 0x20U}), "dynamic shift count must be checked against promoted width 32");
}

void compile_integer_division_runtime_traps() {
    const auto signed_unit = parse_unit(
        "module FixedWidth; public function Divide(int32 left, int32 right) returns int32 { return left / right; }");
    const auto signed_result = compile_x64_coff_object(
        signed_unit, X64CodegenOptions{"fixed_width_div_i32_runtime_trap", make_coff_x86_64_object_target()});
    n48_require(signed_result.succeeded(), "signed int32 division must compile");
    const auto signed_code = n48_text_bytes(signed_result);
    n48_require(n48_has_sequence(signed_code, {0x48U, 0x85U, 0xC9U}),
                "runtime division must test the divisor before IDIV");
    n48_require(n48_has_sequence(signed_code, {0x3DU, 0x00U, 0x00U, 0x00U, 0x80U}),
                "signed int32 division must guard INT32_MIN");
    n48_require(n48_has_sequence(signed_code, {0x83U, 0xF9U, 0xFFU}),
                "signed int32 division must guard divisor -1");
    n48_require(n48_has_sequence(signed_code, {0x0FU, 0x0BU}),
                "division by zero and signed overflow must branch to a deterministic trap");

    const auto signed64_unit = parse_unit(
        "module FixedWidth; public function Divide(int64 left, int64 right) returns int64 { return left / right; }");
    const auto signed64_result = compile_x64_coff_object(
        signed64_unit, X64CodegenOptions{"fixed_width_div_i64_runtime_trap", make_coff_x86_64_object_target()});
    n48_require(signed64_result.succeeded(), "signed int64 division must compile");
    const auto signed64_code = n48_text_bytes(signed64_result);
    n48_require(n48_has_sequence(signed64_code,
        {0x48U, 0xBAU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x80U}),
        "signed int64 division must guard INT64_MIN");
    n48_require(n48_has_sequence(signed64_code, {0x48U, 0x39U, 0xD0U}),
        "signed int64 division must compare the dividend against INT64_MIN");
    n48_require(n48_has_sequence(signed64_code, {0x48U, 0x83U, 0xF9U, 0xFFU}),
        "signed int64 division must guard divisor -1");
    n48_require(n48_has_sequence(signed64_code, {0x48U, 0x99U, 0x48U, 0xF7U, 0xF9U}),
        "signed int64 division must use CQO and IDIV RCX");
    n48_require(n48_has_sequence(signed64_code, {0x0FU, 0x0BU}),
        "signed int64 division faults must branch to a deterministic trap");

    const auto signed64_remainder_unit = parse_unit(
        "module FixedWidth; public function Remainder(int64 left, int64 right) returns int64 { return left % right; }");
    const auto signed64_remainder_result = compile_x64_coff_object(
        signed64_remainder_unit,
        X64CodegenOptions{"fixed_width_rem_i64_runtime_trap", make_coff_x86_64_object_target()});
    n48_require(signed64_remainder_result.succeeded(), "signed int64 remainder must compile");
    const auto signed64_remainder_code = n48_text_bytes(signed64_remainder_result);
    n48_require(n48_has_sequence(signed64_remainder_code,
        {0x48U, 0xBAU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x80U}),
        "signed int64 remainder must guard INT64_MIN");
    n48_require(n48_has_sequence(signed64_remainder_code, {0x48U, 0x39U, 0xD0U}),
        "signed int64 remainder must compare the dividend against INT64_MIN");
    n48_require(n48_has_sequence(signed64_remainder_code, {0x48U, 0x83U, 0xF9U, 0xFFU}),
        "signed int64 remainder must guard divisor -1");
    n48_require(n48_has_sequence(signed64_remainder_code, {0x48U, 0x99U, 0x48U, 0xF7U, 0xF9U}),
        "signed int64 remainder must use CQO and IDIV RCX");
    n48_require(n48_has_sequence(signed64_remainder_code, {0x48U, 0x89U, 0xD0U}),
        "signed int64 remainder must move the remainder from RDX to RAX");
    n48_require(n48_has_sequence(signed64_remainder_code, {0x0FU, 0x0BU}),
        "signed int64 remainder faults must branch to a deterministic trap");

    const auto unsigned_unit = parse_unit(
        "module FixedWidth; public function Divide(uint64 left, uint64 right) returns uint64 { return left / right; }");
    const auto unsigned_result = compile_x64_coff_object(
        unsigned_unit, X64CodegenOptions{"fixed_width_div_u64_runtime_trap", make_coff_x86_64_object_target()});
    n48_require(unsigned_result.succeeded(), "unsigned int64 division must compile");
    const auto unsigned_code = n48_text_bytes(unsigned_result);
    n48_require(n48_has_sequence(unsigned_code, {0x48U, 0x85U, 0xC9U}),
                "unsigned runtime division must test its divisor");
    n48_require(n48_has_sequence(unsigned_code, {0x48U, 0xF7U, 0xF1U}),
                "uint64 division must use unsigned DIV");
    n48_require(n48_has_sequence(unsigned_code, {0x0FU, 0x0BU}),
                "unsigned divide-by-zero must branch to a deterministic trap");
}

void compile_fixed_width_constant_wrapping() {
    const auto unit = parse_unit(
        "module FixedWidth; public function Wrap() returns int32 { return 2147483647i32 + 1i32; }");
    const auto result = compile_x64_coff_object(
        unit, X64CodegenOptions{"fixed_width_constant_wrap_i32", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "fixed-width constant arithmetic must compile");
    n48_require(result.stats.constant_folded_expressions > 0U,
                "constant integer expression should be folded");
    const auto code = n48_text_bytes(result);
    n48_require(n48_has_sequence(code, {0x48U, 0xB8U, 0x00U, 0x00U, 0x00U, 0x80U,
                                         0x00U, 0x00U, 0x00U, 0x00U}),
                "int32 constant fold must materialize the low 32-bit wrapped result");
    n48_require(n48_has_sequence(code, {0x48U, 0x63U, 0xC0U}),
                "int32 constant fold must sign-extend its wrapped result after materialization");
}

void compile_integer_shaped_float32_literal() {
    const auto unit = parse_unit(
        "module NumericFloat32IntegerShape; public function Main() returns float { return 1f32; }");
    const auto result = compile_x64_coff_object(
        unit, X64CodegenOptions{"numeric_float32_integer_shape", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "integer-shaped f32 literal must lower to float32 native code");
}

void compile_uint64_full_range_literals_and_arithmetic() {
    const auto literal_unit = parse_unit(
        "module NumericUInt64; public function Max() returns uint64 { "
        "return 18446744073709551615u64; }");
    const auto literal_result = compile_x64_coff_object(
        literal_unit, X64CodegenOptions{"numeric_uint64_max_literal", make_coff_x86_64_object_target()});
    n48_require(literal_result.succeeded(), "uint64 maximum literal must lower to native code");
    n48_require(n48_has_sequence(n48_text_bytes(literal_result),
        {0x48U, 0xB8U, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU}),
        "uint64 maximum literal must preserve all 64 bits in its immediate");

    const auto wrap_unit = parse_unit(
        "module NumericUInt64; public function Wrap(uint64 value) returns uint64 { "
        "return value + 1u64; }");
    const auto wrap_result = compile_x64_coff_object(
        wrap_unit, X64CodegenOptions{"numeric_uint64_wrap", make_coff_x86_64_object_target()});
    n48_require(wrap_result.succeeded(), "uint64 runtime wrap must compile");
    n48_require(n48_has_sequence(n48_text_bytes(wrap_result), {0x48U, 0x01U, 0xC8U}),
        "uint64 runtime addition must use 64-bit arithmetic and retain modulo-2^64 semantics");

    const auto compare_unit = parse_unit(
        "module NumericUInt64; public function Greater(uint64 value) returns bool { "
        "return value > 9223372036854775808u64; }");
    const auto compare_result = compile_x64_coff_object(
        compare_unit, X64CodegenOptions{"numeric_uint64_unsigned_compare", make_coff_x86_64_object_target()});
    n48_require(compare_result.succeeded(), "uint64 comparison across the signed boundary must compile");
    n48_require(n48_has_sequence(n48_text_bytes(compare_result), {0x0FU, 0x97U, 0xC0U}),
        "uint64 greater-than must use unsigned SETA across INT64_MAX");
}

void compile_ieee_signed_zero_and_floating_division_by_zero() {
    const auto zero_unit = parse_unit(
        "module NumericIEEE; public function NegativeZero() returns double { return -0.0; }");
    const auto zero_result = compile_x64_coff_object(
        zero_unit, X64CodegenOptions{"numeric_ieee_negative_zero", make_coff_x86_64_object_target()});
    n48_require(zero_result.succeeded(), "negative floating zero must compile");
    n48_require(n48_has_sequence(n48_text_bytes(zero_result),
        {0x48U, 0xB8U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x80U}),
        "negative zero must preserve the IEEE-754 sign bit");

    const auto division_unit = parse_unit(
        "module NumericIEEE; public function DivideByZero() returns double { return 1.0 / 0.0; }");
    const auto division_result = compile_x64_coff_object(
        division_unit, X64CodegenOptions{"numeric_ieee_divide_by_zero", make_coff_x86_64_object_target()});
    n48_require(division_result.succeeded(), "floating division by zero must remain IEEE-754-valid");
    const auto division_code = n48_text_bytes(division_result);
    // Left operand is in xmm1 and right operand in xmm0, so the quotient is
    // computed as DIVSD xmm1, xmm0 (ModRM 0xC8) and then moved to xmm0.
    n48_require(n48_has_sequence(division_code, {0xF2U, 0x0FU, 0x5EU, 0xC8U, 0x66U, 0x0FU, 0x28U, 0xC1U}),
        "double division by zero must lower to DIVSD left/right and move the quotient to xmm0");
    n48_require(!n48_has_sequence(division_code, {0x0FU, 0x0BU}),
        "floating division by zero must not emit the integer arithmetic trap");
}

void compile_ieee_nan_comparison() {
    const auto unit = parse_unit(
        "module NumericIEEE; public function NaNNotEqual() returns bool { "
        "double value = 0.0 / 0.0; return value != value; }");
    const auto result = compile_x64_coff_object(
        unit, X64CodegenOptions{"numeric_ieee_nan_compare", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "IEEE NaN comparison must compile");
    const auto code = n48_text_bytes(result);
    n48_require(n48_has_sequence(code, {0x66U, 0x0FU, 0x2EU}),
        "double comparison must use unordered-aware UCOMISD");
    n48_require(n48_has_sequence(code, {0x0FU, 0x9AU, 0xC1U}),
        "NaN != must include SETP so unordered comparison evaluates true");
}

void compile_constant_arithmetic_wraps_at_each_expression_width() {
    const auto signed_unit = parse_unit(
        "module NumericFold; public function Main() returns int32 { "
        "return (2147483647i32 + 1i32) / 2i32; }");
    const auto signed_result = compile_x64_coff_object(
        signed_unit, X64CodegenOptions{"numeric_fold_i32_wrapping_intermediate", make_coff_x86_64_object_target()});
    n48_require(signed_result.succeeded(), "signed fixed-width intermediate wrap must compile");
    n48_require(signed_result.stats.constant_folded_expressions > 0U,
        "signed fixed-width nested constant expression must be folded");
    n48_require(n48_has_sequence(n48_text_bytes(signed_result),
        {0x48U, 0xB8U, 0x00U, 0x00U, 0x00U, 0xC0U, 0x00U, 0x00U, 0x00U, 0x00U}),
        "int32 wrap must occur before division; expected -1073741824 constant");

    const auto unsigned32_unit = parse_unit(
        "module NumericFold; public function Main() returns uint32 { "
        "return (4294967295u32 + 1u32) / 2u32; }");
    const auto unsigned32_result = compile_x64_coff_object(
        unsigned32_unit, X64CodegenOptions{"numeric_fold_u32_wrapping_intermediate", make_coff_x86_64_object_target()});
    n48_require(unsigned32_result.succeeded(), "uint32 fixed-width intermediate wrap must compile");
    n48_require(unsigned32_result.stats.constant_folded_expressions > 0U,
        "uint32 nested constant expression must be folded");
    n48_require(n48_has_sequence(n48_text_bytes(unsigned32_result),
        {0x48U, 0xB8U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U}),
        "uint32 wrap must occur before division; expected zero constant");

    const auto signed64_unit = parse_unit(
        "module NumericFold; public function Main() returns int64 { "
        "return (9223372036854775807i64 + 1i64) / 2i64; }");
    const auto signed64_result = compile_x64_coff_object(
        signed64_unit, X64CodegenOptions{"numeric_fold_i64_wrapping_intermediate", make_coff_x86_64_object_target()});
    n48_require(signed64_result.succeeded(), "signed int64 intermediate wrap must compile");
    n48_require(n48_has_sequence(n48_text_bytes(signed64_result),
        {0x48U, 0xB8U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0xC0U}),
        "int64 wrap must occur before division; expected INT64_MIN / 2");

    const auto unsigned64_unit = parse_unit(
        "module NumericFold; public function Main() returns uint64 { "
        "return (18446744073709551615u64 + 1u64) / 2u64; }");
    const auto unsigned64_result = compile_x64_coff_object(
        unsigned64_unit, X64CodegenOptions{"numeric_fold_u64_wrapping_intermediate", make_coff_x86_64_object_target()});
    n48_require(unsigned64_result.succeeded(), "uint64 full-range intermediate wrap must compile");
    n48_require(unsigned64_result.stats.constant_folded_expressions > 0U,
        "uint64 full-range nested constant expression must be folded");
    n48_require(n48_has_sequence(n48_text_bytes(unsigned64_result),
        {0x48U, 0xB8U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U}),
        "uint64 wrap must occur before division; expected zero constant");

    const auto unsigned64_division_unit = parse_unit(
        "module NumericFold; public function Main() returns uint64 { "
        "return 18446744073709551615u64 / 2u64; }");
    const auto unsigned64_division = compile_x64_coff_object(
        unsigned64_division_unit, X64CodegenOptions{"numeric_fold_u64_unsigned_division", make_coff_x86_64_object_target()});
    n48_require(unsigned64_division.succeeded(), "uint64 full-range constant division must compile");
    n48_require(n48_has_sequence(n48_text_bytes(unsigned64_division),
        {0x48U, 0xB8U, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0x7FU}),
        "uint64 constant division must preserve unsigned magnitude above INT64_MAX");

    const auto unsigned64_shift_unit = parse_unit(
        "module NumericFold; public function Main() returns uint64 { return 1u64 << 63u64; }");
    const auto unsigned64_shift = compile_x64_coff_object(
        unsigned64_shift_unit, X64CodegenOptions{"numeric_fold_u64_shift", make_coff_x86_64_object_target()});
    n48_require(unsigned64_shift.succeeded(), "uint64 constant shift into high bit must compile");
    n48_require(n48_has_sequence(n48_text_bytes(unsigned64_shift),
        {0x48U, 0xB8U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x80U}),
        "uint64 constant shift must retain the high bit without signed conversion");

    const auto signed_shift_unit = parse_unit(
        "module NumericFold; public function Main() returns int32 { return -8i32 >> 2i32; }");
    const auto signed_shift = compile_x64_coff_object(
        signed_shift_unit, X64CodegenOptions{"numeric_fold_i32_arithmetic_shift", make_coff_x86_64_object_target()});
    n48_require(signed_shift.succeeded(), "signed constant right shift must compile");
    const auto signed_shift_code = n48_text_bytes(signed_shift);
    n48_require(n48_has_sequence(signed_shift_code,
        {0x48U, 0xB8U, 0xFEU, 0xFFU, 0xFFU, 0xFFU, 0x00U, 0x00U, 0x00U, 0x00U}) &&
        n48_has_sequence(signed_shift_code, {0x48U, 0x63U, 0xC0U}),
        "signed constant right shift must sign-extend its normalized int32 result");

    // The four narrow integer types promote to int32 before constant folding.
    // These checks complement the fixed-width int32/uint32/int64/uint64 wrap tests above.
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns int32 { return 127i8 + 1i8; }",
        128U, "numeric_fold_i8_promotes_to_i32");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns int32 { return 255u8 + 1u8; }",
        256U, "numeric_fold_u8_promotes_to_i32");
    {
        const auto i16_promoted_unit = parse_unit(
            "module NumericFold; public function Main() returns int32 { return -32767i16 - 2i16; }");
        const auto i16_promoted_result = compile_x64_coff_object(
            i16_promoted_unit,
            X64CodegenOptions{"numeric_fold_i16_promotes_to_i32", make_coff_x86_64_object_target()});
        n48_require(i16_promoted_result.succeeded(),
                    "numeric_fold_i16_promotes_to_i32: constant expression must compile");
        n48_require(i16_promoted_result.stats.constant_folded_expressions > 0U,
                    "numeric_fold_i16_promotes_to_i32: expression must be constant-folded");
        const auto i16_promoted_code = n48_text_bytes(i16_promoted_result);
        n48_require(n48_has_sequence(i16_promoted_code,
                                     n48_mov_rax_imm64(0x00000000FFFF7FFFULL)),
                    "numeric_fold_i16_promotes_to_i32: folded int32 raw bits must be zero-extended in the immediate");
        n48_require(n48_has_sequence(i16_promoted_code, {0x48U, 0x63U, 0xC0U}),
                    "numeric_fold_i16_promotes_to_i32: promoted signed int32 result must be sign-extended with MOVSXD");
    }
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns int32 { return 65535u16 + 1u16; }",
        65536U, "numeric_fold_u16_promotes_to_i32");

    // Explicit operation coverage at the upper fixed widths: modulo arithmetic,
    // signed remainder, unsigned remainder, bitwise inversion and logical shift.
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint32 { return 4294967295u32 * 2u32; }",
        0x00000000FFFFFFFEULL, "numeric_fold_u32_multiply_wrap");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns int64 { return 4611686018427387904i64 * 2i64; }",
        0x8000000000000000ULL, "numeric_fold_i64_multiply_wrap");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint64 { return 0u64 - 1u64; }",
        0xFFFFFFFFFFFFFFFFULL, "numeric_fold_u64_subtract_wrap");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint64 { return 18446744073709551615u64 % 10u64; }",
        5U, "numeric_fold_u64_remainder_full_range");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns int64 { return -7i64 % 3i64; }",
        0xFFFFFFFFFFFFFFFFULL, "numeric_fold_i64_remainder_toward_zero");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint64 { return (~0u64) & 255u64; }",
        255U, "numeric_fold_u64_bitwise_not_and_mask");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint64 { return 9223372036854775808u64 >> 63u64; }",
        1U, "numeric_fold_u64_logical_right_shift");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint32 { return 4294967295u32 ^ 65535u32; }",
        0x0000FFFF0000ULL, "numeric_fold_u32_bitwise_xor");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint64 { return 18446744073709551615u64 * 2u64; }",
        0xFFFFFFFFFFFFFFFEULL, "numeric_fold_u64_multiply_wrap_full_range");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint64 { return 9223372036854775808u64 << 1u64; }",
        0U, "numeric_fold_u64_left_shift_wrap_at_width");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint64 { return 17293822569102704640u64 | 1080863910568919041u64; }",
        0xFF00000000000001ULL, "numeric_fold_u64_bitwise_or_full_range");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint64 { return 13835058055282163712u64 & 9223372036854775808u64; }",
        0x8000000000000000ULL, "numeric_fold_u64_bitwise_and_high_bit");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns int64 { return -7i64 / 3i64; }",
        0xFFFFFFFFFFFFFFFEULL, "numeric_fold_i64_division_toward_zero");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns int64 { return (-9223372036854775807i64 - 1i64) >> 63i64; }",
        0xFFFFFFFFFFFFFFFFULL, "numeric_fold_i64_arithmetic_right_shift_high_bit");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns bool { return 18446744073709551615u64 > 9223372036854775808u64; }",
        1U, "numeric_fold_u64_unsigned_comparison_full_range");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns bool { return -1i64 < 0i64; }",
        1U, "numeric_fold_i64_signed_comparison_negative");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns int32 { return (-2147483647i32 - 1i32) - 1i32; }",
        0x000000007FFFFFFFULL, "numeric_fold_i32_subtraction_wrap");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint32 { return 0u32 - 1u32; }",
        0x00000000FFFFFFFFULL, "numeric_fold_u32_subtraction_wrap");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns uint32 { return 1u32 << 31u32; }",
        0x0000000080000000ULL, "numeric_fold_u32_left_shift_high_bit");
    n48_require_folded_integer_constant(
        "module NumericFold; public function Main() returns int64 { return (-9223372036854775807i64 - 2i64); }",
        0x7FFFFFFFFFFFFFFFULL, "numeric_fold_i64_subtraction_wrap");
}

} // namespace

void compile_numeric_scalar_defaults_are_zero() {
    const std::vector<std::pair<std::string, std::string>> integer_cases{
        {"int32", "int32"}, {"uint64", "uint64"}, {"bool", "bool"}, {"char", "char"}
    };
    for (const auto& item : integer_cases) {
        const std::string source = "module NumericDefaults; public function Main() returns " + item.second +
            " { " + item.first + " value; return value; }";
        const auto result = compile_x64_coff_object(
            parse_unit(source), X64CodegenOptions{"numeric_default_" + item.first, make_coff_x86_64_object_target()});
        std::string diagnostics;
        for (const auto& diagnostic : result.diagnostics) {
            diagnostics += diagnostic.code + ": " + diagnostic.message + "; ";
        }
        n48_require(result.succeeded(), "integer-like scalar default must compile: " + item.first + " [" + diagnostics + "]");
        n48_require(n48_has_sequence(n48_text_bytes(result), {0x31U, 0xC0U}),
            "integer-like scalar default must begin as zero: " + item.first);
    }

    for (const std::string type : {"float", "double"}) {
        const auto result = compile_x64_coff_object(
            parse_unit("module NumericDefaults; public function Main() returns " + type +
                " { " + type + " value; return value; }"),
            X64CodegenOptions{"numeric_default_" + type, make_coff_x86_64_object_target()});
        n48_require(result.succeeded(), "floating scalar default must compile: " + type);
        n48_require(n48_has_sequence(n48_text_bytes(result), {0x0FU, 0x57U, 0xC0U}),
            "floating scalar default must initialize positive zero: " + type);
    }
}

void compile_character_literal_and_unsigned_comparison() {
    const auto unit = parse_unit(
        u8"module Character; public function Main() returns bool { "
        u8"char first = 'م'; char second = 'ب'; return first < second; }");
    const auto result = compile_x64_coff_object(
        unit, X64CodegenOptions{"character_scalar", make_coff_x86_64_object_target()});
    n48_require(result.succeeded(), "char literals and comparisons must lower to COFF");
    const auto& code = result.native_object.object_file.sections.front().contents;
    n48_require(std::find(code.begin(), code.end(), 0x39U) != code.end(),
                "char comparison must emit a 32-bit compare");
    n48_require(std::find(code.begin(), code.end(), 0x92U) != code.end(),
                "char comparison must use unsigned-below condition code");
}

void run_x64_codegen_tests(int& passed, int& failed) {
    n48_case("N48F_semantic_validation_is_mandatory_for_public_codegen",
             reject_public_codegen_non_pointer_dereference, passed, failed);
    n48_case("N48G_numeric_radix_suffix_integer_lowering", compile_radix_and_suffix_integer_literal, passed, failed);
    n48_case("N51G_exponent_only_unsuffixed_double_lowering", compile_exponent_only_double_literal, passed, failed);
    n48_case("N51H_f32_suffix_and_constant_fold_lowering", compile_float32_suffix_and_folded_expression, passed, failed);
    n48_case("N51I_integer_shaped_f32_literal_lowering", compile_integer_shaped_float32_literal, passed, failed);
    n48_case("N48H_octal_integer_suffix_lowering", compile_octal_integer_literal, passed, failed);
    n48_case("N48J_fixed_width_integer_arithmetic", compile_fixed_width_integer_arithmetic, passed, failed);
    n48_case("N48K_unsigned_division_and_comparison", compile_unsigned_division_and_comparison, passed, failed);
    n48_case("N48L_signed_shift_and_runtime_count_guard", compile_signed_shift_and_runtime_count_guard, passed, failed);
    n48_case("N48M_integer_division_runtime_traps", compile_integer_division_runtime_traps, passed, failed);
    n48_case("N48N_fixed_width_constant_wrapping", compile_fixed_width_constant_wrapping, passed, failed);
    n48_case("N48O_character_literal_and_unsigned_comparison", compile_character_literal_and_unsigned_comparison, passed, failed);
    n48_case("N48P_uint64_full_range_literals_and_arithmetic", compile_uint64_full_range_literals_and_arithmetic, passed, failed);
    n48_case("N51J_ieee_signed_zero_and_floating_division_by_zero", compile_ieee_signed_zero_and_floating_division_by_zero, passed, failed);
    n48_case("N51K_ieee_nan_unordered_comparison", compile_ieee_nan_comparison, passed, failed);
    n48_case("N48Q_constant_folding_wraps_at_each_expression_width", compile_constant_arithmetic_wraps_at_each_expression_width, passed, failed);
    n48_case("N48R_numeric_scalar_defaults_are_zero", compile_numeric_scalar_defaults_are_zero, passed, failed);
    for (std::size_t index = 0U; index < 400U; ++index) {
        n48_case("N48A_literal_" + std::to_string(index), [index] { compile_literal_case(index); }, passed, failed);
        n48_case("N48B_call_arithmetic_" + std::to_string(index), [index] { compile_call_arithmetic_case(index); }, passed, failed);
        n48_case("N48C_control_flow_" + std::to_string(index), [index] { compile_control_flow_case(index); }, passed, failed);
        n48_case("N48D_win64_abi_and_external_" + std::to_string(index), [index] { compile_four_arg_and_external_case(index); }, passed, failed);
        n48_case("N48E_reject_unsupported_" + std::to_string(index), [index] { reject_unsupported_case(index); }, passed, failed);
    }


}
