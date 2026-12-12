// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later
#include "xfrontend/numeric_types.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace xfrontend {
namespace {

constexpr BuiltinTypeDescriptor kBool{
    BuiltinTypeId::Bool, "bool", BuiltinTypeCategory::Boolean, 8U, 0U, false};
constexpr BuiltinTypeDescriptor kChar{
    BuiltinTypeId::Char, "char", BuiltinTypeCategory::Character, 32U, 0U, false};
constexpr BuiltinTypeDescriptor kString{
    BuiltinTypeId::String, "string", BuiltinTypeCategory::String, 0U, 0U, false};
constexpr BuiltinTypeDescriptor kInt8{
    BuiltinTypeId::Int8, "int8", BuiltinTypeCategory::SignedInteger, 8U, 0U, false};
constexpr BuiltinTypeDescriptor kInt16{
    BuiltinTypeId::Int16, "int16", BuiltinTypeCategory::SignedInteger, 16U, 0U, false};
constexpr BuiltinTypeDescriptor kInt32{
    BuiltinTypeId::Int32, "int32", BuiltinTypeCategory::SignedInteger, 32U, 0U, false};
constexpr BuiltinTypeDescriptor kInt64{
    BuiltinTypeId::Int64, "int64", BuiltinTypeCategory::SignedInteger, 64U, 0U, false};
constexpr BuiltinTypeDescriptor kUInt8{
    BuiltinTypeId::UInt8, "uint8", BuiltinTypeCategory::UnsignedInteger, 8U, 0U, false};
constexpr BuiltinTypeDescriptor kUInt16{
    BuiltinTypeId::UInt16, "uint16", BuiltinTypeCategory::UnsignedInteger, 16U, 0U, false};
constexpr BuiltinTypeDescriptor kUInt32{
    BuiltinTypeId::UInt32, "uint32", BuiltinTypeCategory::UnsignedInteger, 32U, 0U, false};
constexpr BuiltinTypeDescriptor kUInt64{
    BuiltinTypeId::UInt64, "uint64", BuiltinTypeCategory::UnsignedInteger, 64U, 0U, false};
constexpr BuiltinTypeDescriptor kFloat32{
    BuiltinTypeId::Float32, "float", BuiltinTypeCategory::Floating, 32U, 24U, false};
constexpr BuiltinTypeDescriptor kFloat64{
    BuiltinTypeId::Float64, "double", BuiltinTypeCategory::Floating, 64U, 53U, false};
constexpr BuiltinTypeDescriptor kISize32{
    BuiltinTypeId::ISize, "isize", BuiltinTypeCategory::SignedInteger, 32U, 0U, true};
constexpr BuiltinTypeDescriptor kISize64{
    BuiltinTypeId::ISize, "isize", BuiltinTypeCategory::SignedInteger, 64U, 0U, true};
constexpr BuiltinTypeDescriptor kUSize32{
    BuiltinTypeId::USize, "usize", BuiltinTypeCategory::UnsignedInteger, 32U, 0U, true};
constexpr BuiltinTypeDescriptor kUSize64{
    BuiltinTypeId::USize, "usize", BuiltinTypeCategory::UnsignedInteger, 64U, 0U, true};

constexpr std::array<BuiltinTypeId, 4U> kSmallIntegers{
    BuiltinTypeId::Int8, BuiltinTypeId::UInt8,
    BuiltinTypeId::Int16, BuiltinTypeId::UInt16};
constexpr std::array<BuiltinTypeId, 4U> kFixedIntegerCandidates{
    BuiltinTypeId::Int32, BuiltinTypeId::UInt32,
    BuiltinTypeId::Int64, BuiltinTypeId::UInt64};

bool equals_ascii_case_insensitive(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) return false;
    for (std::size_t index = 0U; index < lhs.size(); ++index) {
        unsigned char left = static_cast<unsigned char>(lhs[index]);
        unsigned char right = static_cast<unsigned char>(rhs[index]);
        if (left >= static_cast<unsigned char>('A') && left <= static_cast<unsigned char>('Z')) {
            left = static_cast<unsigned char>(left - static_cast<unsigned char>('A') +
                                              static_cast<unsigned char>('a'));
        }
        if (right >= static_cast<unsigned char>('A') && right <= static_cast<unsigned char>('Z')) {
            right = static_cast<unsigned char>(right - static_cast<unsigned char>('A') +
                                               static_cast<unsigned char>('a'));
        }
        if (left != right) return false;
    }
    return true;
}

bool integer_range_fits(BuiltinTypeId source, BuiltinTypeId destination,
                        TargetInfo target) noexcept {
    const auto source_info = describe_builtin_type(source, target);
    const auto destination_info = describe_builtin_type(destination, target);
    if (!source_info || !destination_info ||
        !is_integer_type(source) || !is_integer_type(destination)) {
        return false;
    }

    const bool source_signed = source_info->category == BuiltinTypeCategory::SignedInteger;
    const bool destination_signed =
        destination_info->category == BuiltinTypeCategory::SignedInteger;
    if (source_signed && destination_signed) {
        return destination_info->width_bits >= source_info->width_bits;
    }
    if (!source_signed && !destination_signed) {
        return destination_info->width_bits >= source_info->width_bits;
    }
    if (!source_signed && destination_signed) {
        return destination_info->width_bits > source_info->width_bits;
    }
    return false;
}

bool covers_integer_range(BuiltinTypeId candidate, BuiltinTypeId value,
                          TargetInfo target) noexcept {
    return integer_range_fits(value, candidate, target);
}

unsigned int bit_width(std::uint64_t value) noexcept {
    unsigned int width = 0U;
    while (value != 0U) {
        ++width;
        value >>= 1U;
    }
    return width;
}

unsigned int trailing_zero_count(std::uint64_t value) noexcept {
    if (value == 0U) return 64U;
    unsigned int count = 0U;
    while ((value & 1U) == 0U) {
        ++count;
        value >>= 1U;
    }
    return count;
}

bool integer_is_exactly_representable(std::uint64_t magnitude,
                                      unsigned int precision_bits) noexcept {
    if (magnitude == 0U) return true;
    const unsigned int width = bit_width(magnitude);
    const unsigned int zeros = trailing_zero_count(magnitude);
    return width - zeros <= precision_bits;
}

bool is_small_integer(BuiltinTypeId type) noexcept {
    for (const auto candidate : kSmallIntegers) {
        if (candidate == type) return true;
    }
    return false;
}

} // namespace

std::optional<BuiltinTypeId> resolve_builtin_type(std::string_view spelling) noexcept {
    if (equals_ascii_case_insensitive(spelling, "bool")) return BuiltinTypeId::Bool;
    if (equals_ascii_case_insensitive(spelling, "char")) return BuiltinTypeId::Char;
    if (equals_ascii_case_insensitive(spelling, "string")) return BuiltinTypeId::String;
    if (equals_ascii_case_insensitive(spelling, "int8")) return BuiltinTypeId::Int8;
    if (equals_ascii_case_insensitive(spelling, "int16")) return BuiltinTypeId::Int16;
    if (equals_ascii_case_insensitive(spelling, "int32") ||
        equals_ascii_case_insensitive(spelling, "int") ||
        equals_ascii_case_insensitive(spelling, "integer")) {
        return BuiltinTypeId::Int32;
    }
    if (equals_ascii_case_insensitive(spelling, "int64")) return BuiltinTypeId::Int64;
    if (equals_ascii_case_insensitive(spelling, "uint8")) return BuiltinTypeId::UInt8;
    if (equals_ascii_case_insensitive(spelling, "uint16")) return BuiltinTypeId::UInt16;
    if (equals_ascii_case_insensitive(spelling, "uint32") ||
        equals_ascii_case_insensitive(spelling, "uint")) return BuiltinTypeId::UInt32;
    if (equals_ascii_case_insensitive(spelling, "uint64")) return BuiltinTypeId::UInt64;
    if (equals_ascii_case_insensitive(spelling, "float") ||
        equals_ascii_case_insensitive(spelling, "f32")) return BuiltinTypeId::Float32;
    if (equals_ascii_case_insensitive(spelling, "double") ||
        equals_ascii_case_insensitive(spelling, "f64")) return BuiltinTypeId::Float64;
    if (equals_ascii_case_insensitive(spelling, "isize")) return BuiltinTypeId::ISize;
    if (equals_ascii_case_insensitive(spelling, "usize")) return BuiltinTypeId::USize;
    // `short` and `long` are intentionally not core-language builtins.
    return std::nullopt;
}

std::string_view builtin_type_name(BuiltinTypeId id) noexcept {
    switch (id) {
    case BuiltinTypeId::Bool: return kBool.canonical_name;
    case BuiltinTypeId::Char: return kChar.canonical_name;
    case BuiltinTypeId::String: return kString.canonical_name;
    case BuiltinTypeId::Int8: return kInt8.canonical_name;
    case BuiltinTypeId::Int16: return kInt16.canonical_name;
    case BuiltinTypeId::Int32: return kInt32.canonical_name;
    case BuiltinTypeId::Int64: return kInt64.canonical_name;
    case BuiltinTypeId::UInt8: return kUInt8.canonical_name;
    case BuiltinTypeId::UInt16: return kUInt16.canonical_name;
    case BuiltinTypeId::UInt32: return kUInt32.canonical_name;
    case BuiltinTypeId::UInt64: return kUInt64.canonical_name;
    case BuiltinTypeId::Float32: return kFloat32.canonical_name;
    case BuiltinTypeId::Float64: return kFloat64.canonical_name;
    case BuiltinTypeId::ISize: return kISize64.canonical_name;
    case BuiltinTypeId::USize: return kUSize64.canonical_name;
    }
    return {};
}

std::optional<BuiltinTypeDescriptor> describe_builtin_type(
    BuiltinTypeId id, TargetInfo target) noexcept {
    if (!target.is_valid()) return std::nullopt;
    switch (id) {
    case BuiltinTypeId::Bool: return kBool;
    case BuiltinTypeId::Char: return kChar;
    case BuiltinTypeId::String: return kString;
    case BuiltinTypeId::Int8: return kInt8;
    case BuiltinTypeId::Int16: return kInt16;
    case BuiltinTypeId::Int32: return kInt32;
    case BuiltinTypeId::Int64: return kInt64;
    case BuiltinTypeId::UInt8: return kUInt8;
    case BuiltinTypeId::UInt16: return kUInt16;
    case BuiltinTypeId::UInt32: return kUInt32;
    case BuiltinTypeId::UInt64: return kUInt64;
    case BuiltinTypeId::Float32: return kFloat32;
    case BuiltinTypeId::Float64: return kFloat64;
    case BuiltinTypeId::ISize: return target.pointer_width_bits == 32U ? kISize32 : kISize64;
    case BuiltinTypeId::USize: return target.pointer_width_bits == 32U ? kUSize32 : kUSize64;
    }
    return std::nullopt;
}

bool is_integer_type(BuiltinTypeId id) noexcept {
    switch (id) {
    case BuiltinTypeId::Int8:
    case BuiltinTypeId::Int16:
    case BuiltinTypeId::Int32:
    case BuiltinTypeId::Int64:
    case BuiltinTypeId::UInt8:
    case BuiltinTypeId::UInt16:
    case BuiltinTypeId::UInt32:
    case BuiltinTypeId::UInt64:
    case BuiltinTypeId::ISize:
    case BuiltinTypeId::USize:
        return true;
    default:
        return false;
    }
}

bool is_signed_integer_type(BuiltinTypeId id) noexcept {
    switch (id) {
    case BuiltinTypeId::Int8:
    case BuiltinTypeId::Int16:
    case BuiltinTypeId::Int32:
    case BuiltinTypeId::Int64:
    case BuiltinTypeId::ISize:
        return true;
    default:
        return false;
    }
}

bool is_unsigned_integer_type(BuiltinTypeId id) noexcept {
    switch (id) {
    case BuiltinTypeId::UInt8:
    case BuiltinTypeId::UInt16:
    case BuiltinTypeId::UInt32:
    case BuiltinTypeId::UInt64:
    case BuiltinTypeId::USize:
        return true;
    default:
        return false;
    }
}

bool is_floating_type(BuiltinTypeId id) noexcept {
    return id == BuiltinTypeId::Float32 || id == BuiltinTypeId::Float64;
}

bool is_numeric_type(BuiltinTypeId id) noexcept {
    return is_integer_type(id) || is_floating_type(id);
}

std::optional<BuiltinTypeId> type_for_numeric_suffix(
    NumericLiteralSuffix suffix, NumericLiteralKind kind) noexcept {
    if (kind == NumericLiteralKind::Integer) {
        switch (suffix) {
        case NumericLiteralSuffix::I8: return BuiltinTypeId::Int8;
        case NumericLiteralSuffix::I16: return BuiltinTypeId::Int16;
        case NumericLiteralSuffix::I32: return BuiltinTypeId::Int32;
        case NumericLiteralSuffix::I64: return BuiltinTypeId::Int64;
        case NumericLiteralSuffix::U8: return BuiltinTypeId::UInt8;
        case NumericLiteralSuffix::U16: return BuiltinTypeId::UInt16;
        case NumericLiteralSuffix::U32: return BuiltinTypeId::UInt32;
        case NumericLiteralSuffix::U64: return BuiltinTypeId::UInt64;
        case NumericLiteralSuffix::None:
            return std::nullopt;
        case NumericLiteralSuffix::F32:
        case NumericLiteralSuffix::F64:
            return std::nullopt;
        }
    } else {
        switch (suffix) {
        case NumericLiteralSuffix::F32: return BuiltinTypeId::Float32;
        case NumericLiteralSuffix::F64: return BuiltinTypeId::Float64;
        case NumericLiteralSuffix::None: return BuiltinTypeId::Float64;
        default: return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<BuiltinTypeId> resolve_integer_literal_type(
    const NumericLiteralInfo& literal, bool directly_negated) noexcept {
    if (literal.kind != NumericLiteralKind::Integer || literal.integer_magnitude_overflow ||
        !literal.separators_valid) {
        return std::nullopt;
    }
    if (literal.suffix != NumericLiteralSuffix::None) {
        return type_for_numeric_suffix(literal.suffix, NumericLiteralKind::Integer);
    }
    return default_integer_literal_type(literal.integer_magnitude, directly_negated);
}

std::optional<BuiltinTypeId> resolve_floating_literal_type(
    const NumericLiteralInfo& literal) noexcept {
    if (literal.kind != NumericLiteralKind::Floating || !literal.separators_valid) {
        return std::nullopt;
    }
    return type_for_numeric_suffix(literal.suffix, NumericLiteralKind::Floating);
}

bool parse_floating_literal_value(const NumericLiteralInfo& literal, double& value) {
    if (literal.kind != NumericLiteralKind::Floating || !literal.separators_valid ||
        literal.spelling.empty()) return false;
    std::size_t suffix_length = 0U;
    if (literal.suffix == NumericLiteralSuffix::F32 ||
        literal.suffix == NumericLiteralSuffix::F64) suffix_length = 3U;
    else if (literal.suffix != NumericLiteralSuffix::None) return false;
    if (suffix_length > literal.spelling.size()) return false;

    std::string clean;
    clean.reserve(literal.spelling.size() - suffix_length);
    for (std::size_t index = 0U; index < literal.spelling.size() - suffix_length; ++index) {
        if (literal.spelling[index] != '_') clean.push_back(literal.spelling[index]);
    }
    if (clean.empty()) return false;
    char* end = nullptr;
    if (literal.suffix == NumericLiteralSuffix::F32) {
        const float parsed = std::strtof(clean.c_str(), &end);
        if (end == clean.c_str() || end == nullptr || *end != '\0' || !std::isfinite(parsed)) return false;
        value = static_cast<double>(parsed);
        return true;
    }
    const double parsed = std::strtod(clean.c_str(), &end);
    if (end == clean.c_str() || end == nullptr || *end != '\0' || !std::isfinite(parsed)) return false;
    value = parsed;
    return true;
}

std::optional<BuiltinTypeId> default_integer_literal_type(
    std::uint64_t magnitude, bool directly_negated) noexcept {
    constexpr std::uint64_t int32_positive_max =
        static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max());
    constexpr std::uint64_t int32_negative_limit = int32_positive_max + 1U;
    constexpr std::uint64_t int64_positive_max =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    constexpr std::uint64_t int64_negative_limit = int64_positive_max + 1U;

    if (magnitude <= (directly_negated ? int32_negative_limit : int32_positive_max)) {
        return BuiltinTypeId::Int32;
    }
    if (magnitude <= (directly_negated ? int64_negative_limit : int64_positive_max)) {
        return BuiltinTypeId::Int64;
    }
    return std::nullopt;
}

bool can_represent_integer_literal(
    std::uint64_t magnitude, BuiltinTypeId destination,
    TargetInfo target, bool negative) noexcept {
    const auto info = describe_builtin_type(destination, target);
    if (!info) return false;
    if (info->category == BuiltinTypeCategory::SignedInteger) {
        const std::uint64_t positive_max = info->width_bits == 32U
            ? static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max())
            : info->width_bits == 64U
                ? static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())
                : (std::uint64_t{1U} << (info->width_bits - 1U)) - 1U;
        const std::uint64_t negative_limit = positive_max + 1U;
        return magnitude <= (negative ? negative_limit : positive_max);
    }
    if (info->category == BuiltinTypeCategory::UnsignedInteger) {
        if (negative) return false;
        if (info->width_bits == 64U) return true;
        return magnitude <= ((std::uint64_t{1U} << info->width_bits) - 1U);
    }
    if (info->category == BuiltinTypeCategory::Floating) {
        return integer_is_exactly_representable(magnitude, info->precision_bits);
    }
    return false;
}

bool can_contextualize_integer_literal(
    std::uint64_t magnitude, BuiltinTypeId expected_type,
    TargetInfo target, bool negative) noexcept {
    return can_represent_integer_literal(magnitude, expected_type, target, negative);
}

bool implicit_conversion_allowed(
    BuiltinTypeId source, BuiltinTypeId destination, TargetInfo target) noexcept {
    if (!describe_builtin_type(source, target) || !describe_builtin_type(destination, target)) {
        return false;
    }
    if (source == destination) return true;
    if (is_integer_type(source) && is_integer_type(destination)) {
        return integer_range_fits(source, destination, target);
    }
    if (source == BuiltinTypeId::Float32 && destination == BuiltinTypeId::Float64) {
        return true;
    }
    // This is the explicit v0.45 allowlist. Do not generalize it by testing
    // individual values; only contextual integer literals use per-value exactness.
    if ((source == BuiltinTypeId::Int16 || source == BuiltinTypeId::UInt16) &&
        destination == BuiltinTypeId::Float32) {
        return true;
    }
    if ((source == BuiltinTypeId::Int32 || source == BuiltinTypeId::UInt32) &&
        destination == BuiltinTypeId::Float64) {
        return true;
    }
    return false;
}

std::optional<BuiltinTypeId> promote_integer_type(BuiltinTypeId type) noexcept {
    return is_small_integer(type) ? std::optional<BuiltinTypeId>{BuiltinTypeId::Int32}
                                  : is_integer_type(type)
                                      ? std::optional<BuiltinTypeId>{type}
                                      : std::nullopt;
}

std::optional<BuiltinTypeId> common_integer_type(
    BuiltinTypeId lhs, BuiltinTypeId rhs, TargetInfo target) noexcept {
    if (!target.is_valid() || !is_integer_type(lhs) || !is_integer_type(rhs)) {
        return std::nullopt;
    }
    // The language deliberately has no implicit common arithmetic type for
    // isize + usize, even when a wider fixed signed type could mathematically
    // cover both ranges. The two target-sized identities must be explicit.
    if ((lhs == BuiltinTypeId::ISize && rhs == BuiltinTypeId::USize) ||
        (lhs == BuiltinTypeId::USize && rhs == BuiltinTypeId::ISize) ||
        (lhs == BuiltinTypeId::USize && is_signed_integer_type(rhs)) ||
        (rhs == BuiltinTypeId::USize && is_signed_integer_type(lhs))) {
        return std::nullopt;
    }
    const auto promoted_lhs = promote_integer_type(lhs);
    const auto promoted_rhs = promote_integer_type(rhs);
    if (!promoted_lhs || !promoted_rhs) return std::nullopt;
    lhs = *promoted_lhs;
    rhs = *promoted_rhs;
    if (lhs == rhs) return lhs;

    const auto lhs_info = describe_builtin_type(lhs, target);
    const auto rhs_info = describe_builtin_type(rhs, target);
    if (!lhs_info || !rhs_info) return std::nullopt;

    // Preserve size identities only for the explicitly approved x64 joins:
    // isize + int32 -> isize and usize + uint32 -> usize. Other joins use
    // canonical fixed-width candidates even if the ranges are equivalent.
    if ((lhs == BuiltinTypeId::ISize && rhs == BuiltinTypeId::Int32) ||
        (rhs == BuiltinTypeId::ISize && lhs == BuiltinTypeId::Int32)) {
        return lhs_info->width_bits == 64U || rhs_info->width_bits == 64U
            ? BuiltinTypeId::ISize : BuiltinTypeId::Int32;
    }
    if ((lhs == BuiltinTypeId::USize && rhs == BuiltinTypeId::UInt32) ||
        (rhs == BuiltinTypeId::USize && lhs == BuiltinTypeId::UInt32)) {
        return lhs_info->width_bits == 64U || rhs_info->width_bits == 64U
            ? BuiltinTypeId::USize : BuiltinTypeId::UInt32;
    }

    for (const auto candidate : kFixedIntegerCandidates) {
        if (covers_integer_range(candidate, lhs, target) &&
            covers_integer_range(candidate, rhs, target)) {
            return candidate;
        }
    }
    return std::nullopt;
}

std::optional<BuiltinTypeId> common_numeric_type(
    BuiltinTypeId lhs, BuiltinTypeId rhs, TargetInfo target) noexcept {
    if (!target.is_valid() || !is_numeric_type(lhs) || !is_numeric_type(rhs)) {
        return std::nullopt;
    }
    if (is_integer_type(lhs) && is_integer_type(rhs)) {
        return common_integer_type(lhs, rhs, target);
    }
    if (is_floating_type(lhs) && is_floating_type(rhs)) {
        return lhs == BuiltinTypeId::Float64 || rhs == BuiltinTypeId::Float64
            ? BuiltinTypeId::Float64 : BuiltinTypeId::Float32;
    }

    const BuiltinTypeId integer_type = is_integer_type(lhs) ? lhs : rhs;
    const BuiltinTypeId floating_type = is_floating_type(lhs) ? lhs : rhs;
    const auto promoted_integer = promote_integer_type(integer_type);
    if (!promoted_integer) return std::nullopt;

    // The language contract deliberately promotes int32/uint32 + float to
    // double. int64/uint64 require an explicit conversion. Size types have no
    // implicit floating conversion in the approved allowlist.
    if ((*promoted_integer == BuiltinTypeId::Int32 ||
         *promoted_integer == BuiltinTypeId::UInt32) &&
        (floating_type == BuiltinTypeId::Float32 ||
         floating_type == BuiltinTypeId::Float64)) {
        return BuiltinTypeId::Float64;
    }
    return std::nullopt;
}

std::optional<BuiltinTypeId> unary_plus_result_type(BuiltinTypeId operand) noexcept {
    if (is_integer_type(operand)) return promote_integer_type(operand);
    if (is_floating_type(operand)) return operand;
    return std::nullopt;
}

std::optional<BuiltinTypeId> unary_minus_result_type(BuiltinTypeId operand) noexcept {
    if (is_integer_type(operand)) return promote_integer_type(operand);
    if (is_floating_type(operand)) return operand;
    return std::nullopt;
}

std::optional<BuiltinTypeId> bitwise_not_result_type(BuiltinTypeId operand) noexcept {
    return promote_integer_type(operand);
}

std::optional<BuiltinTypeId> bitwise_binary_result_type(
    BuiltinTypeId lhs, BuiltinTypeId rhs, TargetInfo target) noexcept {
    return common_integer_type(lhs, rhs, target);
}

std::optional<BuiltinTypeId> shift_result_type(
    BuiltinTypeId lhs, BuiltinTypeId rhs) noexcept {
    if (!is_integer_type(rhs)) return std::nullopt;
    return promote_integer_type(lhs);
}

bool valid_shift_count(
    std::int64_t count, BuiltinTypeId shifted_operand, TargetInfo target) noexcept {
    if (count < 0) return false;
    return valid_shift_count(static_cast<std::uint64_t>(count), shifted_operand, target);
}

bool valid_shift_count(
    std::uint64_t count, BuiltinTypeId shifted_operand, TargetInfo target) noexcept {
    const auto result_type = promote_integer_type(shifted_operand);
    if (!result_type) return false;
    const auto info = describe_builtin_type(*result_type, target);
    return info && count < static_cast<std::uint64_t>(info->width_bits);
}

namespace {

std::optional<BuiltinTypeId> resolve_type_name(std::string_view spelling) noexcept {
    if (equals_ascii_case_insensitive(spelling, "boolean")) return BuiltinTypeId::Bool;
    return resolve_builtin_type(spelling);
}

std::string canonical_type_name(BuiltinTypeId id) {
    // Keep established source-level aliases in semantic/module results while
    // all decisions use the canonical BuiltinTypeId identity.
    if (id == BuiltinTypeId::Int32) return "int";
    if (id == BuiltinTypeId::UInt32) return "uint";
    return std::string(builtin_type_name(id));
}

std::optional<std::string> name_for_result(
    const std::optional<BuiltinTypeId>& result) {
    if (!result) return std::nullopt;
    return canonical_type_name(*result);
}

} // namespace

bool parse_decimal_integer_magnitude(
    std::string_view spelling, std::uint64_t& magnitude) noexcept {
    if (spelling.empty()) return false;
    std::uint64_t value = 0U;
    for (const char character : spelling) {
        if (character < '0' || character > '9') return false;
        const std::uint64_t digit = static_cast<std::uint64_t>(character - '0');
        if (value > (UINT64_MAX - digit) / 10U) return false;
        value = value * 10U + digit;
    }
    magnitude = value;
    return true;
}

std::string canonical_builtin_type_name(std::string_view spelling) {
    const auto id = resolve_type_name(spelling);
    return id ? canonical_type_name(*id) : std::string{};
}

bool is_integer_type_name(std::string_view spelling) noexcept {
    const auto id = resolve_type_name(spelling);
    return id && is_integer_type(*id);
}

bool is_numeric_type_name(std::string_view spelling) noexcept {
    const auto id = resolve_type_name(spelling);
    return id && is_numeric_type(*id);
}

bool is_boolean_type_name(std::string_view spelling) noexcept {
    const auto id = resolve_type_name(spelling);
    return id == BuiltinTypeId::Bool;
}

bool implicit_conversion_allowed(
    std::string_view source, std::string_view destination, TargetInfo target) noexcept {
    const auto source_id = resolve_type_name(source);
    const auto destination_id = resolve_type_name(destination);
    return source_id && destination_id &&
           implicit_conversion_allowed(*source_id, *destination_id, target);
}

std::optional<std::string> common_integer_type_name(
    std::string_view lhs, std::string_view rhs, TargetInfo target) {
    const auto lhs_id = resolve_type_name(lhs);
    const auto rhs_id = resolve_type_name(rhs);
    if (!lhs_id || !rhs_id) return std::nullopt;
    return name_for_result(common_integer_type(*lhs_id, *rhs_id, target));
}

std::optional<std::string> common_numeric_type_name(
    std::string_view lhs, std::string_view rhs, TargetInfo target) {
    const auto lhs_id = resolve_type_name(lhs);
    const auto rhs_id = resolve_type_name(rhs);
    if (!lhs_id || !rhs_id) return std::nullopt;
    return name_for_result(common_numeric_type(*lhs_id, *rhs_id, target));
}

std::optional<std::string> unary_plus_result_type_name(std::string_view operand) {
    const auto id = resolve_type_name(operand);
    if (!id) return std::nullopt;
    return name_for_result(unary_plus_result_type(*id));
}

std::optional<std::string> unary_minus_result_type_name(std::string_view operand) {
    const auto id = resolve_type_name(operand);
    if (!id) return std::nullopt;
    return name_for_result(unary_minus_result_type(*id));
}

std::optional<std::string> bitwise_not_result_type_name(std::string_view operand) {
    const auto id = resolve_type_name(operand);
    if (!id) return std::nullopt;
    return name_for_result(bitwise_not_result_type(*id));
}

std::optional<std::string> bitwise_binary_result_type_name(
    std::string_view lhs, std::string_view rhs, TargetInfo target) {
    const auto lhs_id = resolve_type_name(lhs);
    const auto rhs_id = resolve_type_name(rhs);
    if (!lhs_id || !rhs_id) return std::nullopt;
    return name_for_result(bitwise_binary_result_type(*lhs_id, *rhs_id, target));
}

std::optional<std::string> shift_result_type_name(
    std::string_view lhs, std::string_view rhs) {
    const auto lhs_id = resolve_type_name(lhs);
    const auto rhs_id = resolve_type_name(rhs);
    if (!lhs_id || !rhs_id) return std::nullopt;
    return name_for_result(shift_result_type(*lhs_id, *rhs_id));
}

} // namespace xfrontend
