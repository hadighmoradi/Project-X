// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later

#include "xfrontend/exception_abi.hpp"

#include <cstring>
#include <limits>
#include <string>

namespace xfrontend {
namespace {

constexpr std::string_view kExceptionName = "x.exception";
constexpr std::string_view kOutOfMemoryName = "x.outofmemory";
constexpr std::string_view kInvalidArraySizeName = "x.invalidarraysize";
constexpr std::string_view kInvalidArgumentName = "x.invalidargument";
constexpr std::string_view kInvalidOperationName = "x.invalidoperation";
constexpr std::string_view kKeyNotFoundName = "x.keynotfound";
constexpr std::string_view kInputFormatExceptionName = "x.inputformatexception";
constexpr std::string_view kEndOfInputExceptionName = "x.endofinputexception";
constexpr std::string_view kFileExceptionName = "x.fileexception";

constexpr ExceptionTypeId kExceptionId = 0xf4609abee3dd1e14ULL;
constexpr ExceptionTypeId kOutOfMemoryId = 0xf704a7a1c1aff973ULL;
constexpr ExceptionTypeId kInvalidArraySizeId = 0xaa2aae09eaad5caaULL;
constexpr ExceptionTypeId kInvalidArgumentId = 0x508895bf11b12a25ULL;
constexpr ExceptionTypeId kInvalidOperationId = 0xaedcacccf562af7fULL;
constexpr ExceptionTypeId kKeyNotFoundId = 0xeaae5ec912b821b1ULL;
constexpr ExceptionTypeId kInputFormatExceptionId = 0xd8ac7afa15fcd8dfULL;
constexpr ExceptionTypeId kEndOfInputExceptionId = 0x8bc8a07fe26d4b98ULL;
constexpr ExceptionTypeId kFileExceptionId = 0x1c75997407d360f6ULL;

constexpr ExceptionTypeDescriptor kExceptionDescriptor{
    kExceptionId, kNoExceptionType, nullptr, kExceptionName.data(),
    static_cast<std::uint32_t>(kExceptionName.size()), 0U};
constexpr ExceptionTypeDescriptor kOutOfMemoryDescriptor{
    kOutOfMemoryId, kExceptionId, &kExceptionDescriptor, kOutOfMemoryName.data(),
    static_cast<std::uint32_t>(kOutOfMemoryName.size()), 1U};
constexpr ExceptionTypeDescriptor kInvalidArraySizeDescriptor{
    kInvalidArraySizeId, kExceptionId, &kExceptionDescriptor, kInvalidArraySizeName.data(),
    static_cast<std::uint32_t>(kInvalidArraySizeName.size()), 1U};
constexpr ExceptionTypeDescriptor kInvalidArgumentDescriptor{
    kInvalidArgumentId, kExceptionId, &kExceptionDescriptor, kInvalidArgumentName.data(),
    static_cast<std::uint32_t>(kInvalidArgumentName.size()), 1U};
constexpr ExceptionTypeDescriptor kInvalidOperationDescriptor{
    kInvalidOperationId, kExceptionId, &kExceptionDescriptor, kInvalidOperationName.data(),
    static_cast<std::uint32_t>(kInvalidOperationName.size()), 1U};
constexpr ExceptionTypeDescriptor kKeyNotFoundDescriptor{
    kKeyNotFoundId, kExceptionId, &kExceptionDescriptor, kKeyNotFoundName.data(),
    static_cast<std::uint32_t>(kKeyNotFoundName.size()), 1U};
constexpr ExceptionTypeDescriptor kInputFormatExceptionDescriptor{
    kInputFormatExceptionId, kExceptionId, &kExceptionDescriptor, kInputFormatExceptionName.data(),
    static_cast<std::uint32_t>(kInputFormatExceptionName.size()), 1U};
constexpr ExceptionTypeDescriptor kEndOfInputExceptionDescriptor{
    kEndOfInputExceptionId, kExceptionId, &kExceptionDescriptor, kEndOfInputExceptionName.data(),
    static_cast<std::uint32_t>(kEndOfInputExceptionName.size()), 1U};
constexpr ExceptionTypeDescriptor kFileExceptionDescriptor{
    kFileExceptionId, kExceptionId, &kExceptionDescriptor, kFileExceptionName.data(),
    static_cast<std::uint32_t>(kFileExceptionName.size()), 1U};

constexpr const ExceptionTypeDescriptor* kStandardDescriptors[] = {
    &kExceptionDescriptor,
    &kOutOfMemoryDescriptor,
    &kInvalidArraySizeDescriptor,
    &kInvalidArgumentDescriptor,
    &kInvalidOperationDescriptor,
    &kKeyNotFoundDescriptor,
    &kInputFormatExceptionDescriptor,
    &kEndOfInputExceptionDescriptor,
    &kFileExceptionDescriptor
};

constexpr std::size_t kStandardDescriptorCount =
    sizeof(kStandardDescriptors) / sizeof(kStandardDescriptors[0]);

static_assert(kStandardDescriptorCount == 9U, "every standard exception type needs a descriptor");

constexpr char kOutOfMemoryMessage[] = "Out of memory";

bool checked_align_up(std::size_t value, std::size_t alignment, std::size_t* out) noexcept {
    const std::size_t mask = alignment - 1U;
    if (value > std::numeric_limits<std::size_t>::max() - mask) return false;
    *out = (value + mask) & ~mask;
    return true;
}

}  // namespace

bool make_exception_object_layout(std::size_t payload_size, std::size_t payload_alignment,
                                  ExceptionObjectLayout* layout) noexcept {
    if (layout == nullptr) return false;
    if (payload_alignment == 0U || (payload_alignment & (payload_alignment - 1U)) != 0U) return false;

    ExceptionObjectLayout result;
    result.header_size = kExceptionHeaderSize;
    result.payload_size = payload_size;
    result.payload_alignment = payload_alignment;
    result.object_alignment = payload_alignment > kExceptionObjectAlignment
        ? payload_alignment : kExceptionObjectAlignment;

    if (!checked_align_up(kExceptionHeaderSize, payload_alignment, &result.payload_offset)) return false;
    if (payload_size > std::numeric_limits<std::size_t>::max() - result.payload_offset) return false;
    if (!checked_align_up(result.payload_offset + payload_size, result.object_alignment,
                          &result.total_size)) return false;

    *layout = result;
    return true;
}

ExceptionTypeId exception_type_id_from_canonical_name(std::string_view canonical_name) noexcept {
    ExceptionTypeId hash = 14695981039346656037ULL;
    for (const char character : canonical_name) {
        hash ^= static_cast<ExceptionTypeId>(static_cast<unsigned char>(character));
        hash *= 1099511628211ULL;
    }
    return hash == kNoExceptionType ? 1U : hash;
}

const ExceptionTypeDescriptor* standard_exception_descriptor(ExceptionStandardType type) noexcept {
    const auto index = static_cast<std::size_t>(type);
    if (index >= kStandardDescriptorCount) return nullptr;
    return kStandardDescriptors[index];
}

const ExceptionTypeDescriptor* find_standard_exception_descriptor(std::string_view name) noexcept {
    char buffer[64];
    std::size_t length = 0U;
    const bool already_prefixed = name.size() >= 2U &&
        (name[0] == 'x' || name[0] == 'X') && name[1] == '.';
    if (!already_prefixed) {
        buffer[length++] = 'x';
        buffer[length++] = '.';
    }
    for (const char character : name) {
        if (length >= sizeof(buffer)) return nullptr;
        char folded = character;
        if (folded >= 'A' && folded <= 'Z') folded = static_cast<char>(folded - 'A' + 'a');
        buffer[length++] = folded;
    }
    for (std::size_t i = 0U; i < kStandardDescriptorCount; ++i) {
        const ExceptionTypeDescriptor& descriptor = *kStandardDescriptors[i];
        if (descriptor.name_length == length &&
            std::memcmp(descriptor.canonical_name, buffer, length) == 0) {
            return &descriptor;
        }
    }
    return nullptr;
}

bool validate_exception_type_descriptor(const ExceptionTypeDescriptor& descriptor,
                                        std::string* reason) {
    const auto fail = [&](const char* text) {
        if (reason != nullptr) *reason = text;
        return false;
    };
    if (descriptor.type_id == kNoExceptionType) return fail("type id must be non-zero");
    if (descriptor.canonical_name == nullptr || descriptor.name_length == 0U)
        return fail("canonical name is required");
    std::size_t actual_length = 0U;
    while (descriptor.canonical_name[actual_length] != '\0') {
        const char character = descriptor.canonical_name[actual_length];
        if (character >= 'A' && character <= 'Z') return fail("canonical name must be lowercase");
        ++actual_length;
    }
    if (actual_length != descriptor.name_length)
        return fail("canonical name length does not match");
    const std::string_view name(descriptor.canonical_name, descriptor.name_length);
    if (exception_type_id_from_canonical_name(name) != descriptor.type_id)
        return fail("type id does not match the canonical name");
    if (descriptor.parent == nullptr) {
        if (descriptor.depth != 0U || descriptor.parent_type_id != kNoExceptionType)
            return fail("root type must have depth zero and no parent id");
    } else {
        if (descriptor.depth == 0U) return fail("derived type must have positive depth");
        if (descriptor.parent->type_id != descriptor.parent_type_id)
            return fail("parent type id does not match the parent descriptor");
        if (descriptor.depth != descriptor.parent->depth + 1U)
            return fail("depth does not match the parent depth");
    }
    return true;
}

bool exception_type_matches(const ExceptionTypeDescriptor* thrown,
                            const ExceptionTypeDescriptor* handler) noexcept {
    if (thrown == nullptr || handler == nullptr) return false;
    if (handler->type_id == kNoExceptionType) return false;
    if (handler->canonical_name == nullptr) return false;
    const ExceptionTypeDescriptor* current = thrown;
    while (current != nullptr) {
        if (current->type_id == handler->type_id &&
            current->canonical_name != nullptr &&
            current->name_length == handler->name_length &&
            std::memcmp(current->canonical_name, handler->canonical_name,
                        current->name_length) == 0) {
            return true;
        }
        current = current->parent;
    }
    return false;
}

void initialize_emergency_out_of_memory(ExceptionEmergencyStorage& storage) noexcept {
    ExceptionObjectHeader header{};
    header.type_id = kOutOfMemoryId;
    header.descriptor = &kOutOfMemoryDescriptor;
    header.flags = kExceptionFlagEmergencyStorage | kExceptionFlagBorrowedMessage;
    header.payload_size = static_cast<std::uint32_t>(sizeof(ExceptionMessage));
    header.reserved = 0U;

    ExceptionMessage message{};
    message.data = kOutOfMemoryMessage;
    message.length = static_cast<std::uint64_t>(sizeof(kOutOfMemoryMessage) - 1U);

    std::memset(storage.bytes, 0, sizeof(storage.bytes));
    std::memcpy(storage.bytes, &header, sizeof(header));
    std::memcpy(storage.bytes + kExceptionHeaderSize, &message, sizeof(message));
}

ExceptionObjectHeader read_exception_object_header(const unsigned char* object) noexcept {
    ExceptionObjectHeader header{};
    if (object != nullptr) std::memcpy(&header, object, sizeof(header));
    return header;
}

ExceptionMessage read_exception_message(const unsigned char* object) noexcept {
    ExceptionMessage message{};
    if (object != nullptr) std::memcpy(&message, object + kExceptionHeaderSize, sizeof(message));
    return message;
}

}  // namespace xfrontend
