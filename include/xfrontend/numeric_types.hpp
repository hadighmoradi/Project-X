// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace xfrontend {

// These identifiers are language-level identities. They are deliberately not
// register classes, ABI classes, or spellings from the source program.
enum class BuiltinTypeId : std::uint8_t {
    Bool,
    Char,
    String,
    Int8,
    Int16,
    Int32,
    Int64,
    UInt8,
    UInt16,
    UInt32,
    UInt64,
    Float32,
    Float64,
    ISize,
    USize
};

enum class BuiltinTypeCategory : std::uint8_t {
    Boolean,
    Character,
    String,
    SignedInteger,
    UnsignedInteger,
    Floating
};

struct TargetInfo {
    std::uint8_t pointer_width_bits = 64U;

    bool is_valid() const noexcept {
        return pointer_width_bits == 32U || pointer_width_bits == 64U;
    }
};

struct BuiltinTypeDescriptor {
    BuiltinTypeId id = BuiltinTypeId::Bool;
    std::string_view canonical_name;
    BuiltinTypeCategory category = BuiltinTypeCategory::Boolean;
    std::uint8_t width_bits = 0U;
    std::uint8_t precision_bits = 0U;
    bool target_sized = false;
};

enum class NumericLiteralKind : std::uint8_t {
    Integer,
    Floating
};

enum class NumericLiteralSuffix : std::uint8_t {
    None,
    I8,
    I16,
    I32,
    I64,
    U8,
    U16,
    U32,
    U64,
    F32,
    F64
};

// The lexer/parser will populate this record. It intentionally preserves the
// source spelling and lexical facts instead of assigning a type from text in
// Semantic or Codegen. The integer magnitude is unsigned so UINT64_MAX and the
// signed-minimum magnitude (2^63 before unary minus) remain representable.
struct NumericLiteralInfo {
    std::string spelling;
    NumericLiteralKind kind = NumericLiteralKind::Integer;
    std::uint8_t radix = 10U;
    NumericLiteralSuffix suffix = NumericLiteralSuffix::None;
    bool has_fraction = false;
    bool has_exponent = false;
    bool separators_valid = true;
    std::uint64_t integer_magnitude = 0U;
    bool integer_magnitude_overflow = false;
};

std::optional<BuiltinTypeId> resolve_builtin_type(std::string_view spelling) noexcept;
std::string_view builtin_type_name(BuiltinTypeId id) noexcept;
std::optional<BuiltinTypeDescriptor> describe_builtin_type(
    BuiltinTypeId id, TargetInfo target = {}) noexcept;

bool is_integer_type(BuiltinTypeId id) noexcept;
bool is_signed_integer_type(BuiltinTypeId id) noexcept;
bool is_unsigned_integer_type(BuiltinTypeId id) noexcept;
bool is_floating_type(BuiltinTypeId id) noexcept;
bool is_numeric_type(BuiltinTypeId id) noexcept;

std::optional<BuiltinTypeId> type_for_numeric_suffix(
    NumericLiteralSuffix suffix, NumericLiteralKind kind) noexcept;
std::optional<BuiltinTypeId> resolve_integer_literal_type(
    const NumericLiteralInfo& literal, bool directly_negated = false) noexcept;
std::optional<BuiltinTypeId> resolve_floating_literal_type(
    const NumericLiteralInfo& literal) noexcept;
// Parses and rounds a floating literal in the format selected by its suffix.
// Finite overflow is rejected; IEEE underflow to subnormal or signed zero is valid.
bool parse_floating_literal_value(const NumericLiteralInfo& literal, double& value);
std::optional<BuiltinTypeId> default_integer_literal_type(
    std::uint64_t magnitude, bool directly_negated = false) noexcept;

// Checks the literal value itself against an expected destination. This is a
// distinct operation from converting a value that already has a static type.
bool can_represent_integer_literal(
    std::uint64_t magnitude,
    BuiltinTypeId destination,
    TargetInfo target = {},
    bool negative = false) noexcept;
bool can_contextualize_integer_literal(
    std::uint64_t magnitude,
    BuiltinTypeId expected_type,
    TargetInfo target = {},
    bool negative = false) noexcept;

// Implements the language's approved implicit-conversion rules. Integer to
// integer uses whole-source-range containment; integer-to-floating uses only
// the explicit v0.45 allowlist. It does not use per-value literal exactness.
bool implicit_conversion_allowed(
    BuiltinTypeId source,
    BuiltinTypeId destination,
    TargetInfo target = {}) noexcept;

std::optional<BuiltinTypeId> promote_integer_type(
    BuiltinTypeId type) noexcept;
std::optional<BuiltinTypeId> common_integer_type(
    BuiltinTypeId lhs,
    BuiltinTypeId rhs,
    TargetInfo target = {}) noexcept;
std::optional<BuiltinTypeId> common_numeric_type(
    BuiltinTypeId lhs,
    BuiltinTypeId rhs,
    TargetInfo target = {}) noexcept;

std::optional<BuiltinTypeId> unary_plus_result_type(
    BuiltinTypeId operand) noexcept;
std::optional<BuiltinTypeId> unary_minus_result_type(
    BuiltinTypeId operand) noexcept;
std::optional<BuiltinTypeId> bitwise_not_result_type(
    BuiltinTypeId operand) noexcept;
std::optional<BuiltinTypeId> bitwise_binary_result_type(
    BuiltinTypeId lhs,
    BuiltinTypeId rhs,
    TargetInfo target = {}) noexcept;
std::optional<BuiltinTypeId> shift_result_type(
    BuiltinTypeId lhs,
    BuiltinTypeId rhs) noexcept;

bool valid_shift_count(
    std::int64_t count,
    BuiltinTypeId shifted_operand,
    TargetInfo target = {}) noexcept;
bool valid_shift_count(
    std::uint64_t count,
    BuiltinTypeId shifted_operand,
    TargetInfo target = {}) noexcept;

// Parses the currently supported decimal integer token spelling without
// overflowing the host integer type. The lexer/AST can later call a radix-aware
// decoder that fills NumericLiteralInfo for the complete literal grammar.
bool parse_decimal_integer_magnitude(
    std::string_view spelling, std::uint64_t& magnitude) noexcept;

// Shared adapters for compiler layers that still carry source type spellings.
// Numeric identity and all conversion/promotion decisions remain owned by the
// BuiltinTypeId overloads above; these helpers only resolve names and format
// their canonical public spelling.
std::string canonical_builtin_type_name(std::string_view spelling);
bool is_integer_type_name(std::string_view spelling) noexcept;
bool is_numeric_type_name(std::string_view spelling) noexcept;
bool is_boolean_type_name(std::string_view spelling) noexcept;
bool implicit_conversion_allowed(
    std::string_view source, std::string_view destination,
    TargetInfo target = {}) noexcept;
std::optional<std::string> common_integer_type_name(
    std::string_view lhs, std::string_view rhs, TargetInfo target = {});
std::optional<std::string> common_numeric_type_name(
    std::string_view lhs, std::string_view rhs, TargetInfo target = {});
std::optional<std::string> unary_plus_result_type_name(std::string_view operand);
std::optional<std::string> unary_minus_result_type_name(std::string_view operand);
std::optional<std::string> bitwise_not_result_type_name(std::string_view operand);
std::optional<std::string> bitwise_binary_result_type_name(
    std::string_view lhs, std::string_view rhs, TargetInfo target = {});
std::optional<std::string> shift_result_type_name(
    std::string_view lhs, std::string_view rhs);

template <typename Integer,
          std::enable_if_t<std::is_integral_v<Integer> &&
                               !std::is_same_v<std::remove_cv_t<Integer>, std::int64_t> &&
                               !std::is_same_v<std::remove_cv_t<Integer>, std::uint64_t>,
                           int> = 0>
bool valid_shift_count(Integer count, BuiltinTypeId shifted_operand,
                       TargetInfo target = {}) noexcept {
    if constexpr (std::is_signed_v<Integer>) {
        return valid_shift_count(static_cast<std::int64_t>(count), shifted_operand, target);
    } else {
        return valid_shift_count(static_cast<std::uint64_t>(count), shifted_operand, target);
    }
}

} // namespace xfrontend
