// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later

#include "xfrontend/lexer.hpp"
#include "xfrontend/source_manager.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <string_view>
#include <utility>

namespace xfrontend {
namespace {

struct DecodedCodePoint {
    std::uint32_t value = 0;
    std::size_t length = 1;
    bool valid = true;
};

DecodedCodePoint decode_utf8(const std::string& text, std::size_t offset) noexcept {
    if (offset >= text.size()) {
        return {0, 0, true};
    }

    const auto byte = [&text](std::size_t index) {
        return static_cast<unsigned char>(text[index]);
    };

    const unsigned char first = byte(offset);
    if (first <= 0x7FU) {
        return {first, 1, true};
    }

    std::size_t length = 0;
    std::uint32_t value = 0;
    std::uint32_t minimum = 0;
    if (first >= 0xC2U && first <= 0xDFU) {
        length = 2;
        value = first & 0x1FU;
        minimum = 0x80U;
    } else if (first >= 0xE0U && first <= 0xEFU) {
        length = 3;
        value = first & 0x0FU;
        minimum = 0x800U;
    } else if (first >= 0xF0U && first <= 0xF4U) {
        length = 4;
        value = first & 0x07U;
        minimum = 0x10000U;
    } else {
        return {0xFFFDU, 1, false};
    }

    if (offset + length > text.size()) {
        return {0xFFFDU, 1, false};
    }

    for (std::size_t index = 1; index < length; ++index) {
        const unsigned char continuation = byte(offset + index);
        if ((continuation & 0xC0U) != 0x80U) {
            return {0xFFFDU, 1, false};
        }
        value = (value << 6U) | (continuation & 0x3FU);
    }

    if (value < minimum || value > 0x10FFFFU ||
        (value >= 0xD800U && value <= 0xDFFFU)) {
        return {0xFFFDU, 1, false};
    }

    return {value, length, true};
}

std::string ascii_lower(std::string text) {
    for (char& character : text) {
        const unsigned char value = static_cast<unsigned char>(character);
        if (value >= static_cast<unsigned char>('A') &&
            value <= static_cast<unsigned char>('Z')) {
            character = static_cast<char>(value - static_cast<unsigned char>('A') +
                                          static_cast<unsigned char>('a'));
        }
    }
    return text;
}

constexpr std::array<std::string_view, 8> kMultiCharacterOperators = {
    "==", "!=", "<=", ">=", "&&", "||", "<<", ">>"
};

} // namespace

const char* token_kind_name(TokenKind kind) noexcept {
    switch (kind) {
    case TokenKind::EndOfFile: return "EndOfFile";
    case TokenKind::Identifier: return "Identifier";
    case TokenKind::Keyword: return "Keyword";
    case TokenKind::IntegerLiteral: return "IntegerLiteral";
    case TokenKind::FloatingLiteral: return "FloatingLiteral";
    case TokenKind::StringLiteral: return "StringLiteral";
    case TokenKind::CharacterLiteral: return "CharacterLiteral";
    case TokenKind::LeftParen: return "LeftParen";
    case TokenKind::RightParen: return "RightParen";
    case TokenKind::LeftBrace: return "LeftBrace";
    case TokenKind::RightBrace: return "RightBrace";
    case TokenKind::LeftBracket: return "LeftBracket";
    case TokenKind::RightBracket: return "RightBracket";
    case TokenKind::Comma: return "Comma";
    case TokenKind::Semicolon: return "Semicolon";
    case TokenKind::Colon: return "Colon";
    case TokenKind::Dot: return "Dot";
    case TokenKind::Operator: return "Operator";
    }
    return "Unknown";
}

Lexer::Lexer(std::string source, SourceFileId source_id)
    : source_(std::move(source)), source_id_(source_id) {
    position_.byte_offset = 0;
    position_.line = 1;
    position_.column = 1;
    validate_utf8();
    skip_initial_bom();
}

LexResult Lexer::run() {
    while (!at_end()) {
        skip_trivia();
        if (at_end()) {
            break;
        }

        const std::uint32_t value = peek_code_point();
        if (is_identifier_start(value)) {
            lex_identifier_or_keyword();
        } else if (is_ascii_digit(value)) {
            lex_number();
        } else if (value == static_cast<std::uint32_t>('"')) {
            lex_string();
        } else if (value == static_cast<std::uint32_t>('\'')) {
            lex_character();
        } else {
            lex_operator_or_punctuation();
        }
    }

    const SourcePosition end = position_;
    result_.tokens.push_back(Token{TokenKind::EndOfFile, std::string(), {end, end, source_id_}, std::nullopt, std::nullopt});
    return std::move(result_);
}

void Lexer::validate_utf8() {
    std::size_t cursor = 0;
    SourcePosition location{};
    if (source_.size() >= 3 &&
        static_cast<unsigned char>(source_[0]) == 0xEFU &&
        static_cast<unsigned char>(source_[1]) == 0xBBU &&
        static_cast<unsigned char>(source_[2]) == 0xBFU) {
        cursor = 3;
        location.byte_offset = 3;
    }

    while (cursor < source_.size()) {
        const DecodedCodePoint decoded = decode_utf8(source_, cursor);
        const SourcePosition start = location;
        if (!decoded.valid) {
            ++cursor;
            ++location.byte_offset;
            ++location.column;
            add_diagnostic("XLEX0001", "Invalid UTF-8 byte sequence", start, location);
            continue;
        }

        cursor += decoded.length;
        location.byte_offset += decoded.length;
        if (decoded.value == 0x000DU) {
            if (cursor < source_.size() && source_[cursor] == '\n') {
                ++cursor;
                ++location.byte_offset;
            }
            ++location.line;
            location.column = 1;
        } else if (decoded.value == 0x000AU || decoded.value == 0x2028U ||
                   decoded.value == 0x2029U) {
            ++location.line;
            location.column = 1;
        } else {
            ++location.column;
        }
    }
}

void Lexer::skip_initial_bom() {
    if (source_.size() >= 3 &&
        static_cast<unsigned char>(source_[0]) == 0xEFU &&
        static_cast<unsigned char>(source_[1]) == 0xBBU &&
        static_cast<unsigned char>(source_[2]) == 0xBFU) {
        offset_ = 3;
        position_.byte_offset = 3;
    }
}

void Lexer::skip_trivia() {
    while (!at_end()) {
        const std::uint32_t value = peek_code_point();
        if (is_unicode_space(value)) {
            advance();
            continue;
        }

        if (value == static_cast<std::uint32_t>('/') &&
            offset_ + 1 < source_.size() && source_[offset_ + 1] == '/') {
            advance();
            advance();
            while (!at_end() && !is_line_break(peek_code_point())) {
                advance();
            }
            continue;
        }
        break;
    }
}

void Lexer::lex_identifier_or_keyword() {
    const SourcePosition start = position_;
    while (!at_end() && is_identifier_continue(peek_code_point())) {
        advance();
    }

    const std::string text = source_.substr(start.byte_offset,
                                             position_.byte_offset - start.byte_offset);
    emit(is_keyword(text) ? TokenKind::Keyword : TokenKind::Identifier, start);
}

void Lexer::lex_number() {
    const SourcePosition start = position_;
    NumericLiteralInfo literal;
    bool is_floating = false;
    bool separators_valid = true;
    std::uint8_t radix = 10U;
    std::size_t digits_begin = start.byte_offset;

    const auto digit_value = [](std::uint32_t value) -> int {
        if (value >= static_cast<std::uint32_t>('0') && value <= static_cast<std::uint32_t>('9')) {
            return static_cast<int>(value - static_cast<std::uint32_t>('0'));
        }
        if (value >= static_cast<std::uint32_t>('a') && value <= static_cast<std::uint32_t>('f')) {
            return static_cast<int>(value - static_cast<std::uint32_t>('a')) + 10;
        }
        if (value >= static_cast<std::uint32_t>('A') && value <= static_cast<std::uint32_t>('F')) {
            return static_cast<int>(value - static_cast<std::uint32_t>('A')) + 10;
        }
        return -1;
    };
    const auto valid_digit = [&](std::uint32_t value, std::uint8_t base) {
        const int digit = digit_value(value);
        return digit >= 0 && digit < static_cast<int>(base);
    };
    const auto scan_digits = [&](std::uint8_t base, bool& saw_digit) {
        bool previous_was_digit = false;
        while (!at_end()) {
            const std::uint32_t value = peek_code_point();
            if (valid_digit(value, base)) {
                advance();
                saw_digit = true;
                previous_was_digit = true;
                continue;
            }
            if (value == static_cast<std::uint32_t>('_')) {
                const bool between_digits = previous_was_digit &&
                    valid_digit(peek_code_point(1U), base);
                if (!between_digits) separators_valid = false;
                advance();
                previous_was_digit = false;
                continue;
            }
            break;
        }
    };

    // Radix-prefixed integers. The prefix is part of the lexeme but not part
    // of the digit payload used to calculate magnitude.
    if (peek_code_point() == static_cast<std::uint32_t>('0') &&
        offset_ + 1U < source_.size()) {
        const char prefix = source_[offset_ + 1U];
        if (prefix == 'x' || prefix == 'X' || prefix == 'b' || prefix == 'B' ||
            prefix == 'o' || prefix == 'O') {
            radix = (prefix == 'x' || prefix == 'X') ? 16U
                : (prefix == 'b' || prefix == 'B') ? 2U : 8U;
            advance();
            advance();
            digits_begin = position_.byte_offset;
            bool saw_digit = false;
            scan_digits(radix, saw_digit);
            if (!saw_digit) {
                add_diagnostic("XLEX0005", "Radix prefix must be followed by at least one valid digit",
                               start, position_);
            }
            if (!at_end() && is_ascii_digit(peek_code_point()) &&
                !valid_digit(peek_code_point(), radix)) {
                while (!at_end() && is_ascii_digit(peek_code_point())) advance();
                add_diagnostic("XLEX0009", "Digit is not valid for the literal radix", start, position_);
            }
        }
    }

    const bool has_radix_prefix = radix != 10U;
    if (!has_radix_prefix) {
        bool saw_digit = false;
        scan_digits(10U, saw_digit);
        if (!at_end() && peek_code_point() == static_cast<std::uint32_t>('.') &&
            offset_ + 1U < source_.size() && source_[offset_ + 1U] >= '0' &&
            source_[offset_ + 1U] <= '9' &&
            !(offset_ + 1U < source_.size() && source_[offset_ + 1U] == '.')) {
            is_floating = true;
            literal.has_fraction = true;
            advance();
            bool fraction_digit = false;
            scan_digits(10U, fraction_digit);
        }
        if (!at_end() && (peek_code_point() == static_cast<std::uint32_t>('e') ||
                          peek_code_point() == static_cast<std::uint32_t>('E'))) {
            const std::size_t exponent_offset = offset_;
            const SourcePosition exponent_position = position_;
            advance();
            if (!at_end() && (peek_code_point() == static_cast<std::uint32_t>('+') ||
                              peek_code_point() == static_cast<std::uint32_t>('-'))) {
                advance();
            }
            bool exponent_digit = false;
            scan_digits(10U, exponent_digit);
            if (exponent_digit) {
                is_floating = true;
                literal.has_exponent = true;
            } else {
                // Preserve the old recovery rule: leave malformed exponent text
                // for the normal identifier/operator parser instead of consuming it.
                offset_ = exponent_offset;
                position_ = exponent_position;
            }
        }
    }

    const std::size_t numeric_core_end = position_.byte_offset;
    std::string suffix;
    if (!at_end() && is_ascii_alpha(peek_code_point())) {
        const std::uint32_t first = peek_code_point();
        const std::uint32_t second = peek_code_point(1U);
        // Preserve the established number-then-identifier rule (for example,
        // `12abc`) unless the spelling is clearly trying to use a numeric suffix.
        const bool suffix_candidate =
            ((first == static_cast<std::uint32_t>('i') ||
              first == static_cast<std::uint32_t>('I') ||
              first == static_cast<std::uint32_t>('u') ||
              first == static_cast<std::uint32_t>('U') ||
              first == static_cast<std::uint32_t>('f') ||
              first == static_cast<std::uint32_t>('F')) && is_ascii_digit(second));
        if (suffix_candidate) {
            const std::size_t suffix_begin = offset_;
            while (!at_end() && (is_ascii_alpha(peek_code_point()) || is_ascii_digit(peek_code_point()))) {
                advance();
            }
            suffix = source_.substr(suffix_begin, offset_ - suffix_begin);
        }
    }

    const auto lower_suffix = [](std::string value) {
        for (char& character : value) {
            const unsigned char byte = static_cast<unsigned char>(character);
            if (byte >= static_cast<unsigned char>('A') && byte <= static_cast<unsigned char>('Z')) {
                character = static_cast<char>(byte - static_cast<unsigned char>('A') +
                                              static_cast<unsigned char>('a'));
            }
        }
        return value;
    };
    const std::string normalized_suffix = lower_suffix(suffix);
    if (normalized_suffix == "f32" || normalized_suffix == "f64") {
        is_floating = true;
    }
    const auto integer_suffix = [&]() -> NumericLiteralSuffix {
        if (normalized_suffix == "i8") return NumericLiteralSuffix::I8;
        if (normalized_suffix == "i16") return NumericLiteralSuffix::I16;
        if (normalized_suffix == "i32") return NumericLiteralSuffix::I32;
        if (normalized_suffix == "i64") return NumericLiteralSuffix::I64;
        if (normalized_suffix == "u8") return NumericLiteralSuffix::U8;
        if (normalized_suffix == "u16") return NumericLiteralSuffix::U16;
        if (normalized_suffix == "u32") return NumericLiteralSuffix::U32;
        if (normalized_suffix == "u64") return NumericLiteralSuffix::U64;
        return NumericLiteralSuffix::None;
    };
    if (is_floating) {
        literal.kind = NumericLiteralKind::Floating;
        if (normalized_suffix.empty()) literal.suffix = NumericLiteralSuffix::None;
        else if (normalized_suffix == "f32") literal.suffix = NumericLiteralSuffix::F32;
        else if (normalized_suffix == "f64") literal.suffix = NumericLiteralSuffix::F64;
        else add_diagnostic("XLEX0006", "Floating literal suffix must be f32 or f64",
                            start, position_);
    } else {
        literal.kind = NumericLiteralKind::Integer;
        literal.suffix = integer_suffix();
        if (!normalized_suffix.empty() && literal.suffix == NumericLiteralSuffix::None) {
            add_diagnostic("XLEX0007", "Integer literal suffix must be i8/i16/i32/i64/u8/u16/u32/u64",
                            start, position_);
        }
    }

    if (is_floating && (literal.suffix == NumericLiteralSuffix::I8 ||
        literal.suffix == NumericLiteralSuffix::I16 || literal.suffix == NumericLiteralSuffix::I32 ||
        literal.suffix == NumericLiteralSuffix::I64 || literal.suffix == NumericLiteralSuffix::U8 ||
        literal.suffix == NumericLiteralSuffix::U16 || literal.suffix == NumericLiteralSuffix::U32 ||
        literal.suffix == NumericLiteralSuffix::U64)) {
        add_diagnostic("XLEX0006", "Floating literal cannot use an integer suffix", start, position_);
    }
    literal.radix = radix;
    literal.separators_valid = separators_valid;
    literal.spelling = source_.substr(start.byte_offset, position_.byte_offset - start.byte_offset);

    if (!separators_valid) {
        add_diagnostic("XLEX0008", "Underscores are allowed only between digits", start, position_);
    }

    if (!is_floating) {
        std::uint64_t magnitude = 0U;
        for (std::size_t index = digits_begin; index < numeric_core_end; ++index) {
            const char character = source_[index];
            if (character == '_') continue;
            const int digit = digit_value(static_cast<unsigned char>(character));
            if (digit < 0 || digit >= static_cast<int>(radix)) {
                literal.integer_magnitude_overflow = true;
                break;
            }
            const std::uint64_t value = static_cast<std::uint64_t>(digit);
            if (magnitude > (UINT64_MAX - value) / radix) {
                literal.integer_magnitude_overflow = true;
                break;
            }
            magnitude = magnitude * radix + value;
        }
        literal.integer_magnitude = magnitude;
    }

    emit(is_floating ? TokenKind::FloatingLiteral : TokenKind::IntegerLiteral,
         start, std::move(literal));
}
void Lexer::lex_string() {
    const SourcePosition start = position_;
    advance(); // Opening quote.
    bool terminated = false;

    while (!at_end()) {
        const std::uint32_t value = peek_code_point();
        if (value == static_cast<std::uint32_t>('"')) {
            advance();
            terminated = true;
            break;
        }
        if (is_line_break(value)) {
            add_diagnostic("XLEX0002", "Line break is not allowed inside a string literal",
                            start, position_);
            break;
        }
        if (value == static_cast<std::uint32_t>('\\')) {
            advance();
            if (!at_end() && !is_line_break(peek_code_point())) {
                advance();
            }
            continue;
        }
        advance();
    }

    if (!terminated) {
        add_diagnostic("XLEX0003", "Unterminated string literal", start, position_);
    }
    emit(TokenKind::StringLiteral, start);
}

void Lexer::lex_character() {
    const SourcePosition start = position_;
    advance(); // Opening apostrophe.
    std::optional<std::uint32_t> scalar;
    bool valid_escape = true;

    if (at_end() || peek_code_point() == static_cast<std::uint32_t>('\'')) {
        add_diagnostic("XLEX0010", "Character literal must contain exactly one Unicode scalar value",
                       start, position_);
    } else if (is_line_break(peek_code_point())) {
        add_diagnostic("XLEX0011", "Line break is not allowed inside a character literal",
                       start, position_);
    } else if (peek_code_point() == static_cast<std::uint32_t>('\\')) {
        advance();
        if (at_end() || is_line_break(peek_code_point())) {
            valid_escape = false;
        } else {
            const std::uint32_t escaped = advance();
            switch (escaped) {
            case '\\': scalar = static_cast<std::uint32_t>('\\'); break;
            case '\'': scalar = static_cast<std::uint32_t>('\''); break;
            case '"': scalar = static_cast<std::uint32_t>('"'); break;
            case 'n': scalar = static_cast<std::uint32_t>('\n'); break;
            case 'r': scalar = static_cast<std::uint32_t>('\r'); break;
            case 't': scalar = static_cast<std::uint32_t>('\t'); break;
            case '0': scalar = 0U; break;
            default: valid_escape = false; break;
            }
        }
    } else {
        const DecodedCodePoint decoded = decode_utf8(source_, offset_);
        if (decoded.valid && decoded.value <= 0x10FFFFU &&
            !(decoded.value >= 0xD800U && decoded.value <= 0xDFFFU)) {
            scalar = advance();
        } else {
            advance();
        }
    }

    if (!valid_escape) {
        add_diagnostic("XLEX0012", "Unsupported or incomplete character escape", start, position_);
    }

    bool terminated = false;
    if (!at_end() && peek_code_point() == static_cast<std::uint32_t>('\'')) {
        advance();
        terminated = true;
    } else if (!at_end() && !is_line_break(peek_code_point())) {
        // Consume any extra scalars so one malformed character token produces
        // one clear arity diagnostic rather than a cascade of punctuation errors.
        while (!at_end() && !is_line_break(peek_code_point()) &&
               peek_code_point() != static_cast<std::uint32_t>('\'')) {
            advance();
        }
        if (!at_end() && peek_code_point() == static_cast<std::uint32_t>('\'')) {
            advance();
            terminated = true;
        }
        scalar.reset();
        add_diagnostic("XLEX0010", "Character literal must contain exactly one Unicode scalar value",
                       start, position_);
    }

    if (!terminated) {
        add_diagnostic("XLEX0013", "Unterminated character literal", start, position_);
        scalar.reset();
    }
    emit(TokenKind::CharacterLiteral, start, std::nullopt, scalar);
}

void Lexer::lex_operator_or_punctuation() {
    const SourcePosition start = position_;
    const std::uint32_t value = peek_code_point();
    TokenKind kind = TokenKind::Operator;

    switch (value) {
    case '(': kind = TokenKind::LeftParen; advance(); emit(kind, start); return;
    case ')': kind = TokenKind::RightParen; advance(); emit(kind, start); return;
    case '{': kind = TokenKind::LeftBrace; advance(); emit(kind, start); return;
    case '}': kind = TokenKind::RightBrace; advance(); emit(kind, start); return;
    case '[': kind = TokenKind::LeftBracket; advance(); emit(kind, start); return;
    case ']': kind = TokenKind::RightBracket; advance(); emit(kind, start); return;
    case ',': kind = TokenKind::Comma; advance(); emit(kind, start); return;
    case ';': kind = TokenKind::Semicolon; advance(); emit(kind, start); return;
    case ':': kind = TokenKind::Colon; advance(); emit(kind, start); return;
    case '.':
        if (match_ascii("..")) {
            advance();
            advance();
        } else {
            advance();
            kind = TokenKind::Dot;
        }
        emit(kind, start);
        return;
    default:
        break;
    }

    constexpr const char* kSingleCharacterOperators = "+-*/%=!<>&|^~?";
    if (value < 0x80U &&
        std::string_view(kSingleCharacterOperators).find(static_cast<char>(value)) !=
            std::string_view::npos) {
        for (const std::string_view op : kMultiCharacterOperators) {
            if (match_ascii(op.data()) &&
                std::char_traits<char>::length(op.data()) == op.size()) {
                for (std::size_t index = 0; index < op.size(); ++index) {
                    advance();
                }
                emit(TokenKind::Operator, start);
                return;
            }
        }
        advance();
        emit(TokenKind::Operator, start);
        return;
    }

    const DecodedCodePoint decoded = decode_utf8(source_, offset_);
    advance();
    if (decoded.valid) {
        add_diagnostic("XLEX0004", "Unexpected character outside a string or comment",
                        start, position_);
    }
}

void Lexer::emit(TokenKind kind, const SourcePosition& start,
                  std::optional<NumericLiteralInfo> numeric_literal,
                  std::optional<std::uint32_t> character_value) {
    const std::size_t begin = start.byte_offset;
    const std::size_t length = position_.byte_offset - begin;
    result_.tokens.push_back(Token{kind, source_.substr(begin, length),
                                   {start, position_, source_id_}, std::move(numeric_literal), character_value});
}

void Lexer::add_diagnostic(const char* code, const char* message,
                           const SourcePosition& start, const SourcePosition& end) {
    result_.diagnostics.push_back(Diagnostic{code, message, {start, end, source_id_}});
}

std::uint32_t Lexer::peek_code_point(std::size_t lookahead) const noexcept {
    std::size_t cursor = offset_;
    for (std::size_t index = 0; index < lookahead; ++index) {
        cursor += decode_utf8(source_, cursor).length;
        if (cursor >= source_.size()) {
            return 0;
        }
    }
    return decode_utf8(source_, cursor).value;
}

bool Lexer::at_end() const noexcept {
    return offset_ >= source_.size();
}

bool Lexer::is_ascii_alpha(std::uint32_t value) const noexcept {
    return (value >= static_cast<std::uint32_t>('a') && value <= static_cast<std::uint32_t>('z')) ||
           (value >= static_cast<std::uint32_t>('A') && value <= static_cast<std::uint32_t>('Z'));
}

bool Lexer::is_ascii_digit(std::uint32_t value) const noexcept {
    return value >= static_cast<std::uint32_t>('0') && value <= static_cast<std::uint32_t>('9');
}

bool Lexer::is_identifier_start(std::uint32_t value) const noexcept {
    return is_ascii_alpha(value) || value == static_cast<std::uint32_t>('_');
}

bool Lexer::is_identifier_continue(std::uint32_t value) const noexcept {
    return is_identifier_start(value) || is_ascii_digit(value);
}

bool Lexer::is_unicode_space(std::uint32_t value) const noexcept {
    return value == 0x0009U || value == 0x000AU || value == 0x000BU ||
           value == 0x000CU || value == 0x000DU || value == 0x0020U ||
           value == 0x0085U || value == 0x00A0U || value == 0x1680U ||
           (value >= 0x2000U && value <= 0x200AU) || value == 0x2028U ||
           value == 0x2029U || value == 0x202FU || value == 0x205FU ||
           value == 0x3000U;
}

bool Lexer::is_line_break(std::uint32_t value) const noexcept {
    return value == 0x000AU || value == 0x000DU || value == 0x2028U || value == 0x2029U;
}

std::uint32_t Lexer::advance() {
    if (at_end()) {
        return 0;
    }

    const DecodedCodePoint decoded = decode_utf8(source_, offset_);
    const std::uint32_t value = decoded.value;
    if (!decoded.valid) {
        ++offset_;
        ++position_.byte_offset;
        ++position_.column;
        return value;
    }

    offset_ += decoded.length;
    position_.byte_offset += decoded.length;
    if (value == 0x000DU) {
        if (offset_ < source_.size() && source_[offset_] == '\n') {
            ++offset_;
            ++position_.byte_offset;
        }
        ++position_.line;
        position_.column = 1;
    } else if (value == 0x000AU || value == 0x2028U || value == 0x2029U) {
        ++position_.line;
        position_.column = 1;
    } else {
        ++position_.column;
    }
    return value;
}

bool Lexer::match_ascii(const char* text) const noexcept {
    const std::size_t length = std::char_traits<char>::length(text);
    return offset_ + length <= source_.size() &&
           source_.compare(offset_, length, text, length) == 0;
}

bool Lexer::is_keyword(const std::string& text) {
    static const std::array<std::string_view, 22> keywords = {
        "function", "module", "import", "public", "private", "internal",
        "returns", "if", "else", "while", "for", "in", "return",
        "break", "continue", "true", "false", "null", "borrow", "try", "catch", "throw"
    };
    const std::string folded = ascii_lower(text);
    if (std::find(keywords.begin(), keywords.end(), folded) != keywords.end()) {
        return true;
    }
    return folded == "mut" || folded == "take" || folded == "copy";
}

LexResult lex_source(const std::string& source) {
    return Lexer(source).run();
}

LexResult lex_source(const SourceManager& sources, SourceFileId source_id) {
    const SourceFile* file = sources.get(source_id);
    if (file == nullptr) {
        LexResult result;
        result.diagnostics.push_back(Diagnostic{
            "XSRC0004", "Unknown SourceFileId passed to lexer", {{}, {}, source_id}});
        return result;
    }
    return Lexer(file->contents, source_id).run();
}

} // namespace xfrontend
