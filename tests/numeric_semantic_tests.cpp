// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later
#include "xfrontend/semantic.hpp"
#include "test_report.hpp"

#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

xfrontend::SemanticResult analyze(const std::string& source) {
    const auto parsed = xfrontend::parse_source(source);
    if (!parsed.succeeded()) {
        throw std::runtime_error("source failed to parse: " + parsed.diagnostics.front().code +
                                 " " + parsed.diagnostics.front().message);
    }
    return xfrontend::analyze_semantics(parsed.unit);
}

xfrontend::ProgramFile program_file(const std::string& name, const std::string& source) {
    auto parsed = xfrontend::parse_source(source);
    if (!parsed.succeeded()) {
        throw std::runtime_error("module source failed to parse: " + parsed.diagnostics.front().code +
                                 " " + parsed.diagnostics.front().message);
    }
    xfrontend::ProgramFile file;
    file.display_name = name;
    file.unit = std::make_shared<xfrontend::CompilationUnit>(std::move(parsed.unit));
    return file;
}

bool has_code(const xfrontend::SemanticResult& result, const std::string& code) {
    for (const auto& diagnostic : result.diagnostics) {
        if (diagnostic.code == code) return true;
    }
    return false;
}


void run_case(const char* id, const std::function<void()>& body,
              int& passed, int& failed) {
    if (!xfrontend_test_report::should_run(id)) return;
    const auto start = std::chrono::steady_clock::now();
    try {
        body();
        ++passed;
        std::cout << "PASS " << id << '\n';
        xfrontend_test_report::record(id, true, "", std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count());
    } catch (const std::exception& error) {
        ++failed;
        std::cout << "FAIL " << id << ": " << error.what() << '\n';
        xfrontend_test_report::record(id, false, error.what(), std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count());
    }
}

} // namespace

void run_numeric_semantic_tests(int& passed, int& failed) {
    run_case("NSM001", [&] {
        const auto result = analyze("function Value() { return 1.25; }");
        require(result.succeeded(), "unsuffixed floating literal should be accepted");
        require(result.functions.size() == 1U, "one function expected");
        require(result.functions[0].inferred_return_type == "double",
                "unsuffixed floating literal must infer double");
    }, passed, failed);

    run_case("NSM002", [&] {
        const auto result = analyze("function Mix(int left, float right) { return left + right; }");
        require(result.succeeded(), "int32 + float32 has approved double common type");
        require(result.functions[0].inferred_return_type == "double",
                "int32 + float32 must produce double");
    }, passed, failed);

    run_case("NSM003", [&] {
        const auto result = analyze("function Main(int source) { float target = source; }");
        require(!result.succeeded(), "typed int32 to float32 implicit conversion must be rejected");
        require(has_code(result, "XSEM0013"), "initializer conversion diagnostic expected");
    }, passed, failed);

    run_case("NSM004", [&] {
        const auto result = analyze("function Main(int source) { double target = source; }");
        require(result.succeeded(), "int32 to double is in the approved implicit-conversion allowlist");
    }, passed, failed);

    run_case("NSM005", [&] {
        const auto result = analyze("function Main(integer source) { int32 target = source; }");
        require(result.succeeded(), "integer and int32 must share one canonical identity");
    }, passed, failed);

    run_case("NSM006", [&] {
        const auto result = analyze("function Main(int8 left, int8 right) returns int32 { return left + right; }");
        require(result.succeeded(), "small integer operands should promote to int32");
        require(result.functions[0].inferred_return_type == "int32",
                "the explicit int32 return contract should remain canonical-equivalent");
    }, passed, failed);

    run_case("NSM007", [&] {
        const auto result = analyze("function Add(int32 left, uint32 right) { return left + right; }");
        require(result.succeeded(), "int32 plus uint32 should have int64 common type");
        require(result.functions[0].inferred_return_type == "int64",
                "mixed signed/unsigned 32-bit arithmetic must yield int64");
    }, passed, failed);

    run_case("NSM008", [&] {
        const auto result = analyze("function Add(int64 left, uint64 right) { return left + right; }");
        require(!result.succeeded(), "int64 plus uint64 has no implicit common type");
        require(has_code(result, "XSEM0030"), "arithmetic common-type diagnostic expected");
    }, passed, failed);

    run_case("NSM009", [&] {
        const auto result = analyze("function Add(isize left, usize right) { return left + right; }");
        require(!result.succeeded(), "isize plus usize requires explicit conversion");
        require(has_code(result, "XSEM0030"), "size-type common-type diagnostic expected");
    }, passed, failed);

    run_case("NSM010", [&] {
        const auto result = analyze("function Combine(int32 left, uint32 right) returns int64 { return left & right; }");
        require(result.succeeded(), "bitwise mixed signed/unsigned operands should use common type");
    }, passed, failed);

    run_case("NSM011", [&] {
        const auto result = analyze("function Shift(uint8 value, int32 count) returns int32 { return value << count; }");
        require(result.succeeded(), "shift result should use promoted left operand type");
    }, passed, failed);

    run_case("NSM012", [&] {
        const auto result = analyze("function Compare(int64 left, double right) { return left < right; }");
        require(!result.succeeded(), "int64 and double do not have an implicit common numeric type");
        require(has_code(result, "XSEM0027"), "comparison common-type diagnostic expected");
    }, passed, failed);

    run_case("NSM013", [&] {
        const auto result = xfrontend::analyze_program({
            program_file("lib.src", "module Lib; public function Accept(double value) {}"),
            program_file("app.src", "module App; import Lib; function Main(int value) { Lib.Accept(value); }")});
        require(result.succeeded(), "imported call should use shared int32-to-double relation");
    }, passed, failed);

    run_case("NSM014", [&] {
        const auto result = xfrontend::analyze_program({
            program_file("lib.src", "module Lib; public function Accept(float value) {}"),
            program_file("app.src", "module App; import Lib; function Main(int value) { Lib.Accept(value); }")});
        require(!result.succeeded(), "imported call must reject typed int32-to-float32 conversion");
        require(has_code(result, "XSEM0035"), "imported overload mismatch diagnostic expected");
    }, passed, failed);

    run_case("NSM015", [&] {
        const auto result = xfrontend::resolve_modules({
            program_file("lib.src", "module Lib; public function Accept(float value) {}"),
            program_file("app.src", "module App; import Lib; function Main() { Lib.Accept(1.25); }")});
        require(!result.succeeded(), "unsuffixed floating literal is double and cannot narrow to float");
    }, passed, failed);

    run_case("NSM016", [&] {
        const auto result = analyze("function Main() { float exact = 16777216; }");
        require(result.succeeded(), "exact integer literal should contextualize to float32");
    }, passed, failed);

    run_case("NSM017", [&] {
        const auto result = analyze("function Main() { float rounded = 16777217; }");
        require(!result.succeeded(), "inexact integer literal must not contextualize to float32");
        require(has_code(result, "XSEM0013"), "contextual literal exactness diagnostic expected");
    }, passed, failed);

    run_case("NSM018", [&] {
        const auto result = analyze("function Main() { int8 minimum = -128; }");
        require(result.succeeded(), "direct negative literal should admit int8 minimum");
    }, passed, failed);

    run_case("NSM019", [&] {
        const auto result = analyze("function Main() { int8 outside = -129; }");
        require(!result.succeeded(), "direct negative literal outside int8 range must fail");
        require(has_code(result, "XSEM0013"), "signed literal range diagnostic expected");
    }, passed, failed);

    run_case("NSM020", [&] {
        const auto result = analyze("function Accept(float value) {} function Main() { Accept(2); }");
        require(result.succeeded(), "unique local overload may contextualize exact integer argument");
    }, passed, failed);

    run_case("NSM021", [&] {
        const auto result = analyze("function Accept(float value) {} function Main() { Accept(16777217); }");
        require(!result.succeeded(), "local call must reject inexact float32 contextual integer literal");
        require(has_code(result, "XSEM0033"), "local overload mismatch diagnostic expected");
    }, passed, failed);

    run_case("NSM022", [&] {
        const auto result = xfrontend::analyze_program({
            program_file("lib.src", "module Lib; public function Accept(float value) {}"),
            program_file("app.src", "module App; import Lib; function Main() { Lib.Accept(2); }")});
        require(result.succeeded(), "imported call with a unique overload may contextualize an exact integer literal");
    }, passed, failed);

    run_case("NSM023", [&] {
        const auto result = analyze("function Main(bool condition, float value) returns float { return condition ? 1 : value; }");
        require(result.succeeded(), "conditional integer arm should contextually adopt the unique float arm type");
        require(result.functions[0].inferred_return_type == "float", "conditional expression should retain float type");
    }, passed, failed);

    run_case("NSM024", [&] {
        const auto result = analyze("function Main(bool condition) { float value = condition ? 1 : 2; }");
        require(result.succeeded(), "outer explicit destination should contextualize both integer conditional arms");
    }, passed, failed);

    run_case("NSM025", [&] {
        const auto result = analyze("function Main() returns int8 { return -128; }");
        require(result.succeeded(), "explicit return type should contextualize direct negative minimum literal");
    }, passed, failed);

    run_case("NSM026", [&] {
        const auto result = analyze("function Main() { int8 value = -1; value = -128; }");
        require(result.succeeded(), "assignment target should contextualize direct integer literal");
    }, passed, failed);

    run_case("NSM027", [&] {
        const auto result = xfrontend::analyze_program({
            program_file("lib.src", "module Lib; public function Accept(float value) {}"),
            program_file("app.src", "module App; import Lib; function Main() { Lib.Accept(16777217); }")});
        require(!result.succeeded(), "imported call must reject inexact contextual integer literal");
        require(has_code(result, "XMOD0012") || has_code(result, "XSEM0035"),
                "imported literal range mismatch diagnostic expected");
    }, passed, failed);

    run_case("NSM028", [&] {
        const auto result = analyze("function Pick(int value) {} function Pick(float value) {} function Main() { Pick(2); }");
        require(result.succeeded(), "exact type overload should outrank contextual literal overload");
    }, passed, failed);

    run_case("NSM029", [&] {
        const auto result = analyze("function Pick(float value) {} function Pick(double value) {} function Main() { Pick(2); }");
        require(!result.succeeded(), "two equally ranked contextual targets must remain ambiguous");
        require(has_code(result, "XSEM0034"), "ambiguous contextual overload diagnostic expected");
    }, passed, failed);

    run_case("NSM030", [&] {
        const auto result = analyze("function Main(int32 value) { int32 shifted = value << 32; }");
        require(!result.succeeded(), "constant shift count equal to the promoted width must fail");
        require(has_code(result, "XSEM0045"), "constant shift-width diagnostic expected");
    }, passed, failed);

    run_case("NSM031", [&] {
        const auto result = analyze("function Main(int32 value) { int32 shifted = value << -1; }");
        require(!result.succeeded(), "negative constant shift count must fail");
        require(has_code(result, "XSEM0045"), "negative shift-count diagnostic expected");
    }, passed, failed);

    run_case("NSM032", [&] {
        const auto result = analyze("function Main(uint8 value) { int32 shifted = value << 31; }");
        require(result.succeeded(), "promoted uint8 shift count 31 must be accepted for int32 width");
    }, passed, failed);
    run_case("NSM033_hexadecimal_suffix_uses_numeric_metadata", [&] {
        const auto result = analyze("function Main() { uint16 value = 0xFF_FFu16; }");
        require(result.succeeded(), "hexadecimal literal with u16 suffix should type as uint16");
    }, passed, failed);

    run_case("NSM034_binary_literal_suffix_uses_numeric_metadata", [&] {
        const auto result = analyze("function Main() { uint8 value = 0b1111_1111u8; }");
        require(result.succeeded(), "binary literal with u8 suffix should type as uint8");
    }, passed, failed);

    run_case("NSM035_integer_suffix_range_is_checked", [&] {
        const auto result = analyze("function Main() { uint8 value = 256u8; }");
        require(!result.succeeded(), "u8 suffix must reject values above 255");
    }, passed, failed);

    run_case("NSM036_floating_suffix_selects_float32", [&] {
        const auto result = analyze("function Main() returns float { return 1.25f32; }");
        require(result.succeeded(), "f32 suffix should select float32 without narrowing");
    }, passed, failed);

    run_case("NSM037_floating_exponent_without_suffix_is_double", [&] {
        const auto result = analyze("function Main() returns double { return 1e3; }");
        require(result.succeeded(), "exponent-only literal should be recognized as double");
    }, passed, failed);

    run_case("NSM038_contextual_literal_works_with_radix_payload", [&] {
        const auto result = analyze("function Main() { uint8 value = 0xff; }");
        require(result.succeeded(), "unsuffixed hexadecimal integer should contextualize by exact range");
    }, passed, failed);

    run_case("NSM039_float32_literal_overflow_is_compile_time_error", [&] {
        const auto result = analyze("function Main() returns float { return 1e39f32; }");
        require(!result.succeeded(), "finite float32 literal overflow must be rejected at compile time");
        require(has_code(result, "XSEM0046"), "floating literal range diagnostic expected");
    }, passed, failed);

    run_case("NSM040_float64_literal_overflow_is_compile_time_error", [&] {
        const auto result = analyze("function Main() returns double { return 1e309; }");
        require(!result.succeeded(), "finite float64 literal overflow must be rejected at compile time");
        require(has_code(result, "XSEM0046"), "floating literal range diagnostic expected");
    }, passed, failed);

    run_case("NSM041_float32_underflow_is_ieee_valid", [&] {
        const auto result = analyze("function Main() returns float { return 1e-50f32; }");
        require(result.succeeded(), "IEEE underflow to zero is permitted for floating literals");
    }, passed, failed);

    run_case("NSM042_integer_shaped_f32_literal_is_float32", [&] {
        const auto result = analyze("function Main() returns float { return 1f32; }");
        require(result.succeeded(), "1f32 should be accepted as an explicitly typed float32 literal");
    }, passed, failed);

    run_case("NSM043_octal_literal_with_u8_suffix_is_range_checked", [&] {
        const auto result = analyze("function Main() { uint8 value = 0o377u8; }");
        require(result.succeeded(), "octal literal 377u8 should resolve to 255 and fit uint8");
    }, passed, failed);

    run_case("NSM044_negative_signed_minimum_with_suffix_is_accepted", [&] {
        const auto result = analyze("function Main() { int8 value = -128i8; }");
        require(result.succeeded(), "direct negative signed-minimum literal with i8 suffix should be accepted");
    }, passed, failed);

    run_case("NSM045_imported_call_uses_contextual_radix_literal", [&] {
        const auto result = xfrontend::analyze_program({
            program_file("lib.src", "module Lib; public function Accept(uint8 value) {}"),
            program_file("app.src", "module App; import Lib; function Main() { Lib.Accept(0xff); }")});
        require(result.succeeded(), "imported call must contextualize a radix literal after unique selection");
    }, passed, failed);

    run_case("NSM046_imported_call_rejects_overflowed_numeric_literal", [&] {
        const auto result = xfrontend::analyze_program({
            program_file("lib.src", "module Lib; public function Accept(double value) {}"),
            program_file("app.src", "module App; import Lib; function Main() { Lib.Accept(1e309); }")});
        require(!result.succeeded(), "imported interface must not treat an overflowed float literal as unknown-valid");
    }, passed, failed);

    run_case("NSM047_imported_call_rejects_out_of_range_suffixed_integer", [&] {
        const auto result = xfrontend::analyze_program({
            program_file("lib.src", "module Lib; public function Accept(uint8 value) {}"),
            program_file("app.src", "module App; import Lib; function Main() { Lib.Accept(256u8); }")});
        require(!result.succeeded(), "imported interface must reject out-of-range integer suffix payloads");
    }, passed, failed);

    run_case("NSM048_integer_division_by_zero_is_compile_error", [&] {
        const auto result = analyze("function Main() returns int32 { return 10i32 / 0i32; }");
        require(!result.succeeded(), "integer division by constant zero must be rejected");
        require(has_code(result, "XSEM0047"), "division-by-zero diagnostic expected");
    }, passed, failed);

    run_case("NSM049_integer_remainder_by_radix_zero_is_compile_error", [&] {
        const auto result = analyze("function Main() returns int32 { return 10i32 % 0x0i32; }");
        require(!result.succeeded(), "integer remainder by hexadecimal zero must be rejected");
        require(has_code(result, "XSEM0047"), "remainder-by-zero diagnostic expected");
    }, passed, failed);

    run_case("NSM050_signed_minimum_divided_by_negative_one_is_compile_error", [&] {
        const auto result = analyze(
            "function Main() returns int32 { return -2147483648i32 / -1i32; }");
        require(!result.succeeded(), "signed minimum divided by negative one must be rejected");
        require(has_code(result, "XSEM0048"), "signed division overflow diagnostic expected");
    }, passed, failed);

    run_case("NSM051_signed_int64_minimum_division_overflow_is_compile_error", [&] {
        const auto result = analyze(
            "function Main() returns int64 { return -9223372036854775808i64 / -1i64; }");
        require(!result.succeeded(), "signed int64 minimum divided by negative one must be rejected");
        require(has_code(result, "XSEM0048"), "int64 division overflow diagnostic expected");
    }, passed, failed);

    run_case("NSM052_integer_nonzero_divisor_remains_valid", [&] {
        const auto result = analyze("function Main() returns int32 { return 10i32 / 2i32; }");
        require(result.succeeded(), "nonzero integer division must remain valid");
    }, passed, failed);

    run_case("NSM053_signed_minimum_remainder_by_negative_one_is_compile_error", [&] {
        const auto result = analyze(
            "function Main() returns int32 { return -2147483648i32 % -1i32; }");
        require(!result.succeeded(), "signed minimum remainder by negative one must be rejected");
        require(has_code(result, "XSEM0048"), "signed remainder overflow diagnostic expected");
    }, passed, failed);

    run_case("NSM054_computed_constant_zero_divisor_is_compile_error", [&] {
        const auto result = analyze(
            "function Main() returns int32 { return 12i32 / (2i32 - 2i32); }");
        require(!result.succeeded(), "computed constant zero divisor must be rejected");
        require(has_code(result, "XSEM0047"), "computed divide-by-zero diagnostic expected");
    }, passed, failed);

    run_case("NSM055_computed_constant_zero_remainder_is_compile_error", [&] {
        const auto result = analyze(
            "function Main() returns int32 { return 12i32 % (3i32 * 0i32); }");
        require(!result.succeeded(), "computed zero remainder divisor must be rejected");
        require(has_code(result, "XSEM0047"), "computed remainder-by-zero diagnostic expected");
    }, passed, failed);

    run_case("NSM056_suffixed_constant_shift_out_of_range_is_compile_error", [&] {
        const auto result = analyze(
            "function Main(uint8 value) returns int32 { return value << 32i32; }");
        require(!result.succeeded(), "suffixed constant shift count equal to width must be rejected");
        require(has_code(result, "XSEM0045"), "constant shift range diagnostic expected");
    }, passed, failed);

    run_case("NSM057_suffixed_small_shift_count_is_valid", [&] {
        const auto result = analyze(
            "function Main(uint8 value) returns int32 { return value << 8u8; }");
        require(result.succeeded(), "small unsigned shift count should be valid after promotion");
    }, passed, failed);

    run_case("NSM058_computed_constant_shift_out_of_range_is_compile_error", [&] {
        const auto result = analyze(
            "function Main(uint8 value) returns int32 { return value << (16i32 * 2i32); }");
        require(!result.succeeded(), "computed constant shift count must be range-checked");
        require(has_code(result, "XSEM0045"), "computed constant shift range diagnostic expected");
    }, passed, failed);

    run_case("NSM059_uint64_constant_shift_count_is_compile_error", [&] {
        const auto result = analyze(
            "function Main(uint8 value) returns int32 { return value << 18446744073709551615u64; }");
        require(!result.succeeded(), "full-width uint64 shift count must be range-checked");
        require(has_code(result, "XSEM0045"), "uint64 shift range diagnostic expected");
    }, passed, failed);

    run_case("NSM060_character_literal_has_char_type", [&] {
        const auto result = analyze(u8"function Main() { char value = 'م'; }");
        require(result.succeeded(), "one Unicode scalar character literal should have char type");
    }, passed, failed);

    run_case("NSM061_character_literal_is_not_implicitly_numeric", [&] {
        const auto result = analyze("function Main() { int32 value = 'A'; }");
        require(!result.succeeded(), "char must not implicitly convert to numeric types");
        require(has_code(result, "XSEM0013"), "char/numeric conversion diagnostic expected");
    }, passed, failed);

    run_case("NSM062_string_literal_is_not_char", [&] {
        const auto result = analyze("function Main() { char value = \"A\"; }");
        require(!result.succeeded(), "string must not implicitly convert to char");
        require(has_code(result, "XSEM0013"), "string/char conversion diagnostic expected");
    }, passed, failed);

    run_case("NSM063_character_comparison_is_valid", [&] {
        const auto result = analyze(u8"function Main() returns bool { return 'ا' < 'ب'; }");
        require(result.succeeded(), "char values may be compared without numeric conversion");
    }, passed, failed);

    run_case("NSM064_uint32_wrapped_constant_zero_divisor_is_compile_error", [&] {
        const auto result = analyze(
            "function Main() returns uint32 { return 10u32 / (4294967295u32 + 1u32); }");
        require(!result.succeeded(), "uint32 constant arithmetic must wrap before zero-divisor validation");
        require(has_code(result, "XSEM0047"), "wrapped uint32 zero divisor diagnostic expected");
    }, passed, failed);

    run_case("NSM065_uint64_wrapped_constant_zero_divisor_is_compile_error", [&] {
        const auto result = analyze(
            "function Main() returns uint64 { return 10u64 / (18446744073709551615u64 + 1u64); }");
        require(!result.succeeded(), "uint64 constant arithmetic must wrap before zero-divisor validation");
        require(has_code(result, "XSEM0047"), "wrapped uint64 zero divisor diagnostic expected");
    }, passed, failed);

    run_case("NSM066_unsigned_unary_wrap_zero_divisor_is_compile_error", [&] {
        const auto result = analyze(
            "function Main() returns uint32 { return 10u32 / (-1u32 + 1u32); }");
        require(!result.succeeded(), "unsigned unary negation must wrap before divisor validation");
        require(has_code(result, "XSEM0047"), "unsigned unary-wrap zero divisor diagnostic expected");
    }, passed, failed);

    run_case("NSM067_negative_constant_shift_count_is_compile_error", [&] {
        const auto result = analyze(
            "function Main(int32 value) returns int32 { return value << (-1i32); }");
        require(!result.succeeded(), "negative constant shift count must be rejected");
        require(has_code(result, "XSEM0045"), "negative shift count diagnostic expected");
    }, passed, failed);

}
