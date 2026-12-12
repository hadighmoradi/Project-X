// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later
#include "xfrontend/numeric_types.hpp"
#include "test_report.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <string>

namespace {
using xfrontend::BuiltinTypeId;
using xfrontend::NumericLiteralInfo;
using xfrontend::NumericLiteralKind;
using xfrontend::NumericLiteralSuffix;
using xfrontend::TargetInfo;

void run_case(const char* id, const char* description, bool (*check)(),
              int& passed, int& failed) {
    const std::string name(id);
    if (!xfrontend_test_report::should_run(name)) return;
    const auto start = std::chrono::steady_clock::now();
    bool ok = false;
    std::string message;
    try {
        ok = check();
        message = ok ? description : std::string("Contract mismatch: ") + description;
    } catch (const std::exception& ex) {
        message = std::string("Exception: ") + ex.what();
    } catch (...) {
        message = "Unknown exception";
    }
    const auto end = std::chrono::steady_clock::now();
    const double elapsed = std::chrono::duration<double, std::milli>(end - start).count();
    xfrontend_test_report::record(name, ok, message, elapsed);
    if (ok) ++passed;
    else ++failed;
}

bool aliases_share_canonical_identity() {
    using xfrontend::resolve_builtin_type;
    return resolve_builtin_type("int") == BuiltinTypeId::Int32 &&
           resolve_builtin_type("INT32") == BuiltinTypeId::Int32 &&
           resolve_builtin_type("integer") == BuiltinTypeId::Int32 &&
           resolve_builtin_type("uint") == BuiltinTypeId::UInt32 &&
           resolve_builtin_type("float") == BuiltinTypeId::Float32 &&
           resolve_builtin_type("f32") == BuiltinTypeId::Float32;
}

bool short_long_are_not_core_builtins() {
    using xfrontend::resolve_builtin_type;
    return !resolve_builtin_type("short") && !resolve_builtin_type("long");
}

bool target_sized_widths_follow_target() {
    using xfrontend::describe_builtin_type;
    const auto i32 = describe_builtin_type(BuiltinTypeId::ISize, TargetInfo{32U});
    const auto u32 = describe_builtin_type(BuiltinTypeId::USize, TargetInfo{32U});
    const auto i64 = describe_builtin_type(BuiltinTypeId::ISize, TargetInfo{64U});
    const auto u64 = describe_builtin_type(BuiltinTypeId::USize, TargetInfo{64U});
    return i32 && u32 && i64 && u64 && i32->width_bits == 32U &&
           u32->width_bits == 32U && i64->width_bits == 64U &&
           u64->width_bits == 64U && i32->target_sized && u64->target_sized;
}

bool invalid_target_width_is_rejected() {
    return !xfrontend::describe_builtin_type(BuiltinTypeId::ISize, TargetInfo{16U});
}

bool integer_literal_defaults_respect_int32_boundary() {
    return xfrontend::default_integer_literal_type(2147483647ULL) == BuiltinTypeId::Int32 &&
           xfrontend::default_integer_literal_type(2147483648ULL) == BuiltinTypeId::Int64;
}

bool integer_literal_defaults_respect_int64_boundary() {
    return xfrontend::default_integer_literal_type(9223372036854775807ULL) == BuiltinTypeId::Int64 &&
           !xfrontend::default_integer_literal_type(9223372036854775808ULL);
}

bool direct_negative_literal_handles_signed_minima() {
    return xfrontend::default_integer_literal_type(2147483648ULL, true) == BuiltinTypeId::Int32 &&
           xfrontend::default_integer_literal_type(9223372036854775808ULL, true) == BuiltinTypeId::Int64 &&
           !xfrontend::default_integer_literal_type(9223372036854775809ULL, true);
}

bool integer_suffix_resolves_fixed_width_types() {
    NumericLiteralInfo literal;
    literal.kind = NumericLiteralKind::Integer;
    literal.suffix = NumericLiteralSuffix::U64;
    return xfrontend::resolve_integer_literal_type(literal) == BuiltinTypeId::UInt64;
}

bool unsuffixed_float_literal_defaults_to_double() {
    NumericLiteralInfo literal;
    literal.kind = NumericLiteralKind::Floating;
    return xfrontend::resolve_floating_literal_type(literal) == BuiltinTypeId::Float64;
}

bool f32_float_suffix_resolves_float32() {
    NumericLiteralInfo literal;
    literal.kind = NumericLiteralKind::Floating;
    literal.suffix = NumericLiteralSuffix::F32;
    return xfrontend::resolve_floating_literal_type(literal) == BuiltinTypeId::Float32;
}

bool floating_literal_parser_honors_target_precision_and_underflow() {
    NumericLiteralInfo f32;
    f32.kind = NumericLiteralKind::Floating;
    f32.suffix = NumericLiteralSuffix::F32;
    f32.spelling = "1.00000006f32";
    double rounded_f32 = 0.0;
    if (!xfrontend::parse_floating_literal_value(f32, rounded_f32)) return false;
    if (rounded_f32 != static_cast<double>(static_cast<float>(rounded_f32))) return false;

    NumericLiteralInfo underflow;
    underflow.kind = NumericLiteralKind::Floating;
    underflow.suffix = NumericLiteralSuffix::F32;
    underflow.spelling = "1e-50f32";
    double underflow_value = 1.0;
    if (!xfrontend::parse_floating_literal_value(underflow, underflow_value)) return false;
    if (underflow_value != 0.0) return false;

    NumericLiteralInfo overflow;
    overflow.kind = NumericLiteralKind::Floating;
    overflow.suffix = NumericLiteralSuffix::F32;
    overflow.spelling = "1e39f32";
    double overflow_value = 0.0;
    return !xfrontend::parse_floating_literal_value(overflow, overflow_value);
}

bool malformed_separator_literal_is_rejected_by_type_resolution() {
    NumericLiteralInfo literal;
    literal.kind = NumericLiteralKind::Integer;
    literal.integer_magnitude = 12U;
    literal.separators_valid = false;
    return !xfrontend::resolve_integer_literal_type(literal);
}

bool contextual_integer_literal_fits_signed_and_unsigned_targets() {
    return xfrontend::can_contextualize_integer_literal(127U, BuiltinTypeId::Int8) &&
           !xfrontend::can_contextualize_integer_literal(128U, BuiltinTypeId::Int8) &&
           xfrontend::can_contextualize_integer_literal(255U, BuiltinTypeId::UInt8) &&
           !xfrontend::can_contextualize_integer_literal(256U, BuiltinTypeId::UInt8) &&
           !xfrontend::can_contextualize_integer_literal(1U, BuiltinTypeId::UInt8,
                                                         TargetInfo{}, true);
}

bool contextual_integer_literal_handles_signed_minimum() {
    return xfrontend::can_contextualize_integer_literal(128U, BuiltinTypeId::Int8,
                                                        TargetInfo{}, true) &&
           !xfrontend::can_contextualize_integer_literal(128U, BuiltinTypeId::Int8);
}

bool contextual_float32_requires_exact_integer_value() {
    return xfrontend::can_contextualize_integer_literal(16777218U, BuiltinTypeId::Float32) &&
           !xfrontend::can_contextualize_integer_literal(16777217U, BuiltinTypeId::Float32);
}

bool contextual_float64_requires_exact_integer_value() {
    return xfrontend::can_contextualize_integer_literal(9007199254740994ULL,
                                                        BuiltinTypeId::Float64) &&
           !xfrontend::can_contextualize_integer_literal(9007199254740993ULL,
                                                         BuiltinTypeId::Float64);
}

bool typed_integer_variable_conversion_is_not_literal_contextualization() {
    return !xfrontend::implicit_conversion_allowed(BuiltinTypeId::Int32, BuiltinTypeId::Float32) &&
           xfrontend::implicit_conversion_allowed(BuiltinTypeId::Int32, BuiltinTypeId::Float64);
}

bool integer_to_integer_conversion_requires_full_range_fit() {
    return xfrontend::implicit_conversion_allowed(BuiltinTypeId::UInt8, BuiltinTypeId::Int16) &&
           xfrontend::implicit_conversion_allowed(BuiltinTypeId::Int32, BuiltinTypeId::Int64) &&
           xfrontend::implicit_conversion_allowed(BuiltinTypeId::UInt32, BuiltinTypeId::Int64) &&
           !xfrontend::implicit_conversion_allowed(BuiltinTypeId::Int32, BuiltinTypeId::UInt32) &&
           !xfrontend::implicit_conversion_allowed(BuiltinTypeId::UInt32, BuiltinTypeId::Int32) &&
           !xfrontend::implicit_conversion_allowed(BuiltinTypeId::Int64, BuiltinTypeId::UInt64) &&
           !xfrontend::implicit_conversion_allowed(BuiltinTypeId::UInt64, BuiltinTypeId::Int64);
}

bool approved_integer_to_float_allowlist_is_exact() {
    return xfrontend::implicit_conversion_allowed(BuiltinTypeId::Int16, BuiltinTypeId::Float32) &&
           xfrontend::implicit_conversion_allowed(BuiltinTypeId::UInt16, BuiltinTypeId::Float32) &&
           xfrontend::implicit_conversion_allowed(BuiltinTypeId::Int32, BuiltinTypeId::Float64) &&
           xfrontend::implicit_conversion_allowed(BuiltinTypeId::UInt32, BuiltinTypeId::Float64) &&
           !xfrontend::implicit_conversion_allowed(BuiltinTypeId::Int32, BuiltinTypeId::Float32) &&
           !xfrontend::implicit_conversion_allowed(BuiltinTypeId::Int64, BuiltinTypeId::Float64);
}

bool floating_and_boolean_conversion_rules_are_preserved() {
    return xfrontend::implicit_conversion_allowed(BuiltinTypeId::Float32, BuiltinTypeId::Float64) &&
           !xfrontend::implicit_conversion_allowed(BuiltinTypeId::Float64, BuiltinTypeId::Float32) &&
           !xfrontend::implicit_conversion_allowed(BuiltinTypeId::Bool, BuiltinTypeId::Int32) &&
           !xfrontend::implicit_conversion_allowed(BuiltinTypeId::Char, BuiltinTypeId::UInt32);
}

bool small_integer_arithmetic_promotion_is_int32() {
    return xfrontend::promote_integer_type(BuiltinTypeId::Int8) == BuiltinTypeId::Int32 &&
           xfrontend::promote_integer_type(BuiltinTypeId::UInt8) == BuiltinTypeId::Int32 &&
           xfrontend::promote_integer_type(BuiltinTypeId::Int16) == BuiltinTypeId::Int32 &&
           xfrontend::promote_integer_type(BuiltinTypeId::UInt16) == BuiltinTypeId::Int32 &&
           xfrontend::promote_integer_type(BuiltinTypeId::UInt32) == BuiltinTypeId::UInt32 &&
           !xfrontend::promote_integer_type(BuiltinTypeId::Bool);
}

bool common_integer_type_uses_full_range_cover() {
    return xfrontend::common_integer_type(BuiltinTypeId::Int32, BuiltinTypeId::UInt32) ==
               BuiltinTypeId::Int64 &&
           xfrontend::common_integer_type(BuiltinTypeId::Int16, BuiltinTypeId::UInt16) ==
               BuiltinTypeId::Int32 &&
           !xfrontend::common_integer_type(BuiltinTypeId::Int64, BuiltinTypeId::UInt64);
}

bool common_integer_type_preserves_size_types_on_x64() {
    return xfrontend::common_integer_type(BuiltinTypeId::ISize, BuiltinTypeId::Int32,
                                          TargetInfo{64U}) == BuiltinTypeId::ISize &&
           xfrontend::common_integer_type(BuiltinTypeId::USize, BuiltinTypeId::UInt32,
                                          TargetInfo{64U}) == BuiltinTypeId::USize &&
           xfrontend::common_integer_type(BuiltinTypeId::ISize, BuiltinTypeId::UInt32,
                                          TargetInfo{64U}) == BuiltinTypeId::Int64;
}

bool common_integer_type_resolves_size_types_on_x86() {
    return xfrontend::common_integer_type(BuiltinTypeId::ISize, BuiltinTypeId::UInt32,
                                          TargetInfo{32U}) == BuiltinTypeId::Int64 &&
           xfrontend::common_integer_type(BuiltinTypeId::USize, BuiltinTypeId::Int32,
                                          TargetInfo{32U}) == std::nullopt &&
           xfrontend::common_integer_type(BuiltinTypeId::ISize, BuiltinTypeId::USize,
                                          TargetInfo{32U}) == std::nullopt;
}

bool usize_with_signed_fixed_width_has_no_common_type() {
    return !xfrontend::common_integer_type(BuiltinTypeId::USize, BuiltinTypeId::Int32,
                                           TargetInfo{64U}) &&
           !xfrontend::common_integer_type(BuiltinTypeId::USize, BuiltinTypeId::Int64,
                                           TargetInfo{64U});
}

bool size_type_preserves_only_explicitly_approved_x64_joins() {
    return xfrontend::common_integer_type(BuiltinTypeId::ISize, BuiltinTypeId::Int32,
                                          TargetInfo{64U}) == BuiltinTypeId::ISize &&
           xfrontend::common_integer_type(BuiltinTypeId::USize, BuiltinTypeId::UInt32,
                                          TargetInfo{64U}) == BuiltinTypeId::USize &&
           xfrontend::common_integer_type(BuiltinTypeId::ISize, BuiltinTypeId::Int32,
                                          TargetInfo{32U}) == BuiltinTypeId::Int32 &&
           xfrontend::common_integer_type(BuiltinTypeId::USize, BuiltinTypeId::UInt32,
                                          TargetInfo{32U}) == BuiltinTypeId::UInt32;
}

bool size_type_with_wider_fixed_integer_uses_fixed_width_identity() {
    return xfrontend::common_integer_type(BuiltinTypeId::ISize, BuiltinTypeId::Int64,
                                          TargetInfo{64U}) == BuiltinTypeId::Int64 &&
           xfrontend::common_integer_type(BuiltinTypeId::USize, BuiltinTypeId::UInt64,
                                          TargetInfo{64U}) == BuiltinTypeId::UInt64;
}

bool common_numeric_type_promotes_integer_float_to_double() {
    return xfrontend::common_numeric_type(BuiltinTypeId::Int32, BuiltinTypeId::Float32) ==
               BuiltinTypeId::Float64 &&
           xfrontend::common_numeric_type(BuiltinTypeId::UInt32, BuiltinTypeId::Float32) ==
               BuiltinTypeId::Float64 &&
           xfrontend::common_numeric_type(BuiltinTypeId::Int16, BuiltinTypeId::Float32) ==
               BuiltinTypeId::Float64;
}

bool common_numeric_type_refuses_lossy_wide_integer_float_join() {
    return !xfrontend::common_numeric_type(BuiltinTypeId::Int64, BuiltinTypeId::Float64) &&
           !xfrontend::common_numeric_type(BuiltinTypeId::UInt64, BuiltinTypeId::Float32) &&
           !xfrontend::common_numeric_type(BuiltinTypeId::ISize, BuiltinTypeId::Float64);
}

bool common_numeric_float_join_prefers_double() {
    return xfrontend::common_numeric_type(BuiltinTypeId::Float32, BuiltinTypeId::Float64) ==
           BuiltinTypeId::Float64;
}

bool unary_small_unsigned_negation_promotes_to_signed_int32() {
    return xfrontend::unary_minus_result_type(BuiltinTypeId::UInt8) == BuiltinTypeId::Int32 &&
           xfrontend::unary_minus_result_type(BuiltinTypeId::UInt16) == BuiltinTypeId::Int32;
}

bool unary_wide_unsigned_negation_preserves_unsigned_width() {
    return xfrontend::unary_minus_result_type(BuiltinTypeId::UInt32) == BuiltinTypeId::UInt32 &&
           xfrontend::unary_minus_result_type(BuiltinTypeId::UInt64) == BuiltinTypeId::UInt64 &&
           xfrontend::unary_minus_result_type(BuiltinTypeId::USize) == BuiltinTypeId::USize;
}

bool unary_bitwise_complement_only_accepts_integer() {
    return xfrontend::bitwise_not_result_type(BuiltinTypeId::Int8) == BuiltinTypeId::Int32 &&
           xfrontend::bitwise_not_result_type(BuiltinTypeId::UInt64) == BuiltinTypeId::UInt64 &&
           !xfrontend::bitwise_not_result_type(BuiltinTypeId::Float32) &&
           !xfrontend::bitwise_not_result_type(BuiltinTypeId::Bool);
}

bool binary_bitwise_uses_range_aware_common_type() {
    return xfrontend::bitwise_binary_result_type(BuiltinTypeId::Int32,
                                                 BuiltinTypeId::UInt32) == BuiltinTypeId::Int64 &&
           xfrontend::bitwise_binary_result_type(BuiltinTypeId::UInt8,
                                                 BuiltinTypeId::Int16) == BuiltinTypeId::Int32 &&
           !xfrontend::bitwise_binary_result_type(BuiltinTypeId::Int64,
                                                 BuiltinTypeId::UInt64);
}

bool shift_promotes_small_left_operand_before_width_check() {
    return xfrontend::shift_result_type(BuiltinTypeId::UInt8, BuiltinTypeId::Int32) ==
           BuiltinTypeId::Int32 &&
           xfrontend::valid_shift_count(8U, BuiltinTypeId::UInt8) &&
           xfrontend::valid_shift_count(31U, BuiltinTypeId::UInt8) &&
           !xfrontend::valid_shift_count(32U, BuiltinTypeId::UInt8);
}

bool shift_count_is_checked_against_promoted_operand_width() {
    return xfrontend::valid_shift_count(31U, BuiltinTypeId::UInt32) &&
           !xfrontend::valid_shift_count(32U, BuiltinTypeId::UInt32) &&
           xfrontend::valid_shift_count(63U, BuiltinTypeId::UInt64) &&
           !xfrontend::valid_shift_count(64U, BuiltinTypeId::UInt64);
}

bool shift_rejects_negative_counts_and_non_integer_count_types() {
    return !xfrontend::valid_shift_count(std::int64_t{-1}, BuiltinTypeId::Int32) &&
           !xfrontend::shift_result_type(BuiltinTypeId::Int32, BuiltinTypeId::Float32) &&
           !xfrontend::shift_result_type(BuiltinTypeId::Bool, BuiltinTypeId::Int32);
}

} // namespace

void run_numeric_types_tests(int& passed, int& failed) {
    run_case("NTM001", "Aliases resolve to canonical builtin identities", aliases_share_canonical_identity, passed, failed);
    run_case("NTM002", "short and long are not core builtins", short_long_are_not_core_builtins, passed, failed);
    run_case("NTM003", "isize and usize use target pointer width", target_sized_widths_follow_target, passed, failed);
    run_case("NTM004", "Invalid target pointer widths are rejected", invalid_target_width_is_rejected, passed, failed);
    run_case("NTM005", "Unsuffixed integer literals choose int32 at its positive limit", integer_literal_defaults_respect_int32_boundary, passed, failed);
    run_case("NTM006", "Unsuffixed integer literals choose int64 at its positive limit", integer_literal_defaults_respect_int64_boundary, passed, failed);
    run_case("NTM007", "Direct unary minus admits signed minimum magnitudes", direct_negative_literal_handles_signed_minima, passed, failed);
    run_case("NTM008", "Integer suffix resolves its fixed-width identity", integer_suffix_resolves_fixed_width_types, passed, failed);
    run_case("NTM009", "Unsuffixed floating literals resolve to double", unsuffixed_float_literal_defaults_to_double, passed, failed);
    run_case("NTM010", "f32 floating suffix resolves to float", f32_float_suffix_resolves_float32, passed, failed);
    run_case("NTM037", "Floating literal parsing rounds in its declared format and permits IEEE underflow", floating_literal_parser_honors_target_precision_and_underflow, passed, failed);
    run_case("NTM011", "Malformed separator metadata rejects literal type resolution", malformed_separator_literal_is_rejected_by_type_resolution, passed, failed);
    run_case("NTM012", "Contextual integer literals obey signed and unsigned ranges", contextual_integer_literal_fits_signed_and_unsigned_targets, passed, failed);
    run_case("NTM013", "Contextual integer literal accepts signed minimum only when negative", contextual_integer_literal_handles_signed_minimum, passed, failed);
    run_case("NTM014", "Contextual float32 integer literal requires exact representation", contextual_float32_requires_exact_integer_value, passed, failed);
    run_case("NTM015", "Contextual float64 integer literal requires exact representation", contextual_float64_requires_exact_integer_value, passed, failed);
    run_case("NTM016", "Typed integer variables do not inherit literal contextual conversion", typed_integer_variable_conversion_is_not_literal_contextualization, passed, failed);
    run_case("NTM017", "Integer conversions require whole-source-range containment", integer_to_integer_conversion_requires_full_range_fit, passed, failed);
    run_case("NTM018", "Integer-to-floating conversions follow the approved allowlist", approved_integer_to_float_allowlist_is_exact, passed, failed);
    run_case("NTM019", "Floating widening is allowed but narrowing and bool/char numeric conversion are not", floating_and_boolean_conversion_rules_are_preserved, passed, failed);
    run_case("NTM020", "Small integer arithmetic operands promote to int32", small_integer_arithmetic_promotion_is_int32, passed, failed);
    run_case("NTM021", "Common integer type covers both complete ranges", common_integer_type_uses_full_range_cover, passed, failed);
    run_case("NTM022", "x64 common integer type preserves compatible size identities", common_integer_type_preserves_size_types_on_x64, passed, failed);
    run_case("NTM023", "x86 size-type common rules use target widths", common_integer_type_resolves_size_types_on_x86, passed, failed);
    run_case("NTM024", "usize has no common type with signed 32/64-bit integers", usize_with_signed_fixed_width_has_no_common_type, passed, failed);
    run_case("NTM025", "Integer and float32 common type promotes to double where approved", common_numeric_type_promotes_integer_float_to_double, passed, failed);
    run_case("NTM026", "Wide integer and floating common type refuses lossy joins", common_numeric_type_refuses_lossy_wide_integer_float_join, passed, failed);
    run_case("NTM027", "Mixed float32 and float64 common type is double", common_numeric_float_join_prefers_double, passed, failed);
    run_case("NTM028", "Unary minus of small unsigned types produces signed int32", unary_small_unsigned_negation_promotes_to_signed_int32, passed, failed);
    run_case("NTM029", "Unary minus of wide unsigned types preserves unsigned width", unary_wide_unsigned_negation_preserves_unsigned_width, passed, failed);
    run_case("NTM030", "Unary bitwise complement promotes small integers and rejects non-integers", unary_bitwise_complement_only_accepts_integer, passed, failed);
    run_case("NTM031", "Binary bitwise operations use range-aware common type", binary_bitwise_uses_range_aware_common_type, passed, failed);
    run_case("NTM032", "Shift promotes small left operands before width validation", shift_promotes_small_left_operand_before_width_check, passed, failed);
    run_case("NTM033", "Shift count is bounded by the promoted left operand width", shift_count_is_checked_against_promoted_operand_width, passed, failed);
    run_case("NTM034", "Shift rejects negative counts and non-integer operands/counts", shift_rejects_negative_counts_and_non_integer_count_types, passed, failed);
    run_case("NTM035", "size type identity is preserved only for the approved x64 joins", size_type_preserves_only_explicitly_approved_x64_joins, passed, failed);
    run_case("NTM036", "wider fixed-width joins retain fixed-width canonical identities", size_type_with_wider_fixed_integer_uses_fixed_width_identity, passed, failed);
}
