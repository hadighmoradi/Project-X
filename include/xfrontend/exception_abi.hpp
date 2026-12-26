// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace xfrontend {

// Exception object ABI, layout version 1 (proposed; the ABI decision is not final).
// This header defines the data contract shared by the throw site, the unwinder and
// catch dispatch. It does not allocate, unwind or execute user code.
// See PROJECT_X_EXCEPTION_OBJECT_ABI_2026-12-26_v0.1_FA.md.

using ExceptionTypeId = std::uint64_t;

// Zero is reserved for "no type". A real type id is never zero.
inline constexpr ExceptionTypeId kNoExceptionType = 0U;

enum class ExceptionStandardType : std::uint8_t {
    Exception = 0,
    OutOfMemory,
    InvalidArraySize,
    InvalidArgument,
    InvalidOperation,
    KeyNotFound,
    InputFormatException,
    EndOfInputException,
    FileException
};

// Read-only, static type identity. A descriptor is emitted once per type and
// shared across modules by the linker. Catch matching walks the parent chain and
// compares type ids together with canonical names, never pointer identity.
struct ExceptionTypeDescriptor {
    ExceptionTypeId type_id = kNoExceptionType;
    ExceptionTypeId parent_type_id = kNoExceptionType;
    const ExceptionTypeDescriptor* parent = nullptr;
    const char* canonical_name = nullptr;
    std::uint32_t name_length = 0U;
    std::uint32_t depth = 0U;
};

inline constexpr std::uint32_t kExceptionFlagEmergencyStorage = 0x00000001U;
inline constexpr std::uint32_t kExceptionFlagStaticStorage = 0x00000002U;
inline constexpr std::uint32_t kExceptionFlagBorrowedMessage = 0x00000004U;

// Header placed at offset zero of every exception object.
//   0  type_id       stable identity of the dynamic exception type
//   8  descriptor    pointer to the read-only type descriptor
//  16  flags         kExceptionFlag*
//  20  payload_size  bytes of payload that follow the header
//  24  reserved      must be zero in layout version 1
struct ExceptionObjectHeader {
    ExceptionTypeId type_id;
    const ExceptionTypeDescriptor* descriptor;
    std::uint32_t flags;
    std::uint32_t payload_size;
    std::uint64_t reserved;
};

inline constexpr std::size_t kExceptionHeaderSize = 32U;
inline constexpr std::size_t kExceptionHeaderAlignment = 8U;
inline constexpr std::size_t kExceptionObjectAlignment = 16U;

static_assert(sizeof(ExceptionObjectHeader) == kExceptionHeaderSize,
              "exception header size must stay 32 bytes");
static_assert(alignof(ExceptionObjectHeader) == kExceptionHeaderAlignment,
              "exception header alignment must stay 8 bytes");
static_assert(offsetof(ExceptionObjectHeader, type_id) == 0U, "type_id offset");
static_assert(offsetof(ExceptionObjectHeader, descriptor) == 8U, "descriptor offset");
static_assert(offsetof(ExceptionObjectHeader, flags) == 16U, "flags offset");
static_assert(offsetof(ExceptionObjectHeader, payload_size) == 20U, "payload_size offset");
static_assert(offsetof(ExceptionObjectHeader, reserved) == 24U, "reserved offset");

// Payload of every standard exception type. The message is UTF-8 and is not
// required to be null-terminated. A borrowed message points into static storage
// and is not owned by the exception object.
struct ExceptionMessage {
    const char* data;
    std::uint64_t length;
};

static_assert(sizeof(ExceptionMessage) == 16U, "exception message payload must stay 16 bytes");
static_assert(alignof(ExceptionMessage) == 8U, "exception message payload alignment must stay 8 bytes");

// Standard exception object: header followed by the message payload.
struct alignas(kExceptionObjectAlignment) ExceptionObject {
    ExceptionObjectHeader header;
    ExceptionMessage message;
};

static_assert(sizeof(ExceptionObject) == 48U, "standard exception object must stay 48 bytes");
static_assert(alignof(ExceptionObject) == kExceptionObjectAlignment, "exception object alignment");
static_assert(offsetof(ExceptionObject, header) == 0U, "header must start the object");
static_assert(offsetof(ExceptionObject, message) == kExceptionHeaderSize,
              "message payload must start at the header boundary");

// Layout of an exception object with an arbitrary payload. The payload starts at
// the first offset at or after the header that satisfies payload_alignment. The
// total size is rounded up to object_alignment.
struct ExceptionObjectLayout {
    std::size_t header_size = kExceptionHeaderSize;
    std::size_t payload_offset = kExceptionHeaderSize;
    std::size_t payload_size = 0U;
    std::size_t payload_alignment = 1U;
    std::size_t total_size = kExceptionHeaderSize;
    std::size_t object_alignment = kExceptionObjectAlignment;
};

// Computes the object layout. Returns false for a null output, a zero or
// non-power-of-two payload alignment, or a size overflow.
bool make_exception_object_layout(std::size_t payload_size, std::size_t payload_alignment,
                                  ExceptionObjectLayout* layout) noexcept;

// FNV-1a 64-bit hash of a canonical lowercase ASCII type name. The value zero is
// reserved, so a zero hash maps to 1.
ExceptionTypeId exception_type_id_from_canonical_name(std::string_view canonical_name) noexcept;

// Canonical names use the lowercase form of the type name with an "x." prefix
// for standard types ("x.exception", "x.outofmemory", ...). A user-defined type
// in module M uses "m.<lowercase type name>".
const ExceptionTypeDescriptor* standard_exception_descriptor(ExceptionStandardType type) noexcept;

// Accepts either the canonical name ("x.invalidargument") or the short language
// name ("InvalidArgument"), ASCII case-insensitive. Returns nullptr when unknown.
const ExceptionTypeDescriptor* find_standard_exception_descriptor(std::string_view name) noexcept;

// Validates a descriptor: non-zero id, canonical name present, name length
// matches, id equals the hash of the canonical name, and parent/depth agree.
bool validate_exception_type_descriptor(const ExceptionTypeDescriptor& descriptor,
                                        std::string* reason = nullptr);

// Returns true when the dynamic type described by thrown is the handler type or
// derives from it. Pointer identity is not used.
bool exception_type_matches(const ExceptionTypeDescriptor* thrown,
                            const ExceptionTypeDescriptor* handler) noexcept;

// Emergency storage for the OutOfMemory exception object. The runtime keeps one
// per thread in static storage; filling it performs no allocation.
inline constexpr std::size_t kExceptionEmergencyStorageSize = 64U;

struct ExceptionEmergencyStorage {
    alignas(kExceptionObjectAlignment) unsigned char bytes[kExceptionEmergencyStorageSize];
};

static_assert(sizeof(ExceptionEmergencyStorage) == kExceptionEmergencyStorageSize,
              "emergency storage size mismatch");
static_assert(alignof(ExceptionEmergencyStorage) == kExceptionObjectAlignment,
              "emergency storage alignment mismatch");
static_assert(kExceptionEmergencyStorageSize >= sizeof(ExceptionObject),
              "emergency storage must hold a standard exception object");

// Fills the emergency storage with an OutOfMemory exception object. The header
// and the message payload are written directly; the message points at a static
// literal and no memory is allocated.
void initialize_emergency_out_of_memory(ExceptionEmergencyStorage& storage) noexcept;

// Reads the header and the standard message payload from an object address.
// Reading does not require the address to be aligned and performs no allocation.
ExceptionObjectHeader read_exception_object_header(const unsigned char* object) noexcept;
ExceptionMessage read_exception_message(const unsigned char* object) noexcept;

}  // namespace xfrontend
