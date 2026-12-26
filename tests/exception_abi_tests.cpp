// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later

#include "xfrontend/exception_abi.hpp"
#include "xfrontend/win64_cleanup_codegen.hpp"
#include "xfrontend/pe64_image.hpp"
#include "xfrontend/x64_codegen.hpp"
#include "test_report.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace {
using namespace xfrontend;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void exception_case(const std::string& name, const std::function<void()>& body,
                    int& passed, int& failed) {
    if (!xfrontend_test_report::should_run(name)) return;
    const auto start = std::chrono::steady_clock::now();
    try {
        body();
        ++passed;
        xfrontend_test_report::record(name, true, "",
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    } catch (const std::exception& error) {
        ++failed;
        xfrontend_test_report::record(name, false, error.what(),
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
}

ExceptionTypeDescriptor make_user_descriptor(const std::string& canonical_name,
                                             const ExceptionTypeDescriptor* parent) {
    ExceptionTypeDescriptor descriptor{};
    descriptor.canonical_name = canonical_name.c_str();
    descriptor.name_length = static_cast<std::uint32_t>(canonical_name.size());
    descriptor.type_id = exception_type_id_from_canonical_name(canonical_name);
    descriptor.parent = parent;
    descriptor.parent_type_id = parent != nullptr ? parent->type_id : kNoExceptionType;
    descriptor.depth = parent != nullptr ? parent->depth + 1U : 0U;
    return descriptor;
}

void test_header_layout(int& passed, int& failed) {
    exception_case("EHABI01_header_layout_contract", [&] {
        require(sizeof(ExceptionObjectHeader) == 32U, "header size must be 32 bytes");
        require(alignof(ExceptionObjectHeader) == 8U, "header alignment must be 8 bytes");
        require(offsetof(ExceptionObjectHeader, type_id) == 0U, "type_id must be at offset 0");
        require(offsetof(ExceptionObjectHeader, descriptor) == 8U, "descriptor must be at offset 8");
        require(offsetof(ExceptionObjectHeader, flags) == 16U, "flags must be at offset 16");
        require(offsetof(ExceptionObjectHeader, payload_size) == 20U, "payload_size must be at offset 20");
        require(offsetof(ExceptionObjectHeader, reserved) == 24U, "reserved must be at offset 24");
        require(kExceptionHeaderSize == 32U, "header size constant must be 32");
        require(kExceptionHeaderAlignment == 8U, "header alignment constant must be 8");
        require(kExceptionObjectAlignment == 16U, "object alignment constant must be 16");
        require(sizeof(ExceptionMessage) == 16U, "message payload must be 16 bytes");
        require(offsetof(ExceptionMessage, data) == 0U, "message data must be at offset 0");
        require(offsetof(ExceptionMessage, length) == 8U, "message length must be at offset 8");
        require(sizeof(ExceptionObject) == 48U, "standard exception object must be 48 bytes");
        require(alignof(ExceptionObject) == 16U, "standard exception object must be 16-byte aligned");
        require(offsetof(ExceptionObject, header) == 0U, "header must start the object");
        require(offsetof(ExceptionObject, message) == 32U, "message must start at offset 32");
        require(std::is_trivially_copyable<ExceptionObjectHeader>::value, "header must be trivially copyable");
        require(std::is_trivially_copyable<ExceptionMessage>::value, "message must be trivially copyable");
    }, passed, failed);
}

void test_standard_descriptors(int& passed, int& failed) {
    exception_case("EHABI02_standard_descriptors_valid", [&] {
        const ExceptionTypeDescriptor* base = standard_exception_descriptor(ExceptionStandardType::Exception);
        require(base != nullptr, "base Exception descriptor is missing");
        require(validate_exception_type_descriptor(*base), "base Exception descriptor must validate");
        require(base->type_id == 0xf4609abee3dd1e14ULL, "base Exception type id mismatch");
        require(base->parent == nullptr && base->parent_type_id == kNoExceptionType, "base Exception must be a root");
        require(base->depth == 0U, "base Exception depth must be zero");
        require(std::string(base->canonical_name, base->name_length) == "x.exception", "base canonical name mismatch");

        const ExceptionTypeDescriptor* out_of_memory =
            standard_exception_descriptor(ExceptionStandardType::OutOfMemory);
        require(out_of_memory != nullptr, "OutOfMemory descriptor is missing");
        require(out_of_memory->type_id == 0xf704a7a1c1aff973ULL, "OutOfMemory type id mismatch");

        const std::pair<ExceptionStandardType, const char*> expected[] = {
            {ExceptionStandardType::Exception, "x.exception"},
            {ExceptionStandardType::OutOfMemory, "x.outofmemory"},
            {ExceptionStandardType::InvalidArraySize, "x.invalidarraysize"},
            {ExceptionStandardType::InvalidArgument, "x.invalidargument"},
            {ExceptionStandardType::InvalidOperation, "x.invalidoperation"},
            {ExceptionStandardType::KeyNotFound, "x.keynotfound"},
            {ExceptionStandardType::InputFormatException, "x.inputformatexception"},
            {ExceptionStandardType::EndOfInputException, "x.endofinputexception"},
            {ExceptionStandardType::FileException, "x.fileexception"}
        };
        for (const auto& entry : expected) {
            const ExceptionTypeDescriptor* descriptor = standard_exception_descriptor(entry.first);
            require(descriptor != nullptr, "standard descriptor is missing");
            require(descriptor->canonical_name != nullptr, "standard descriptor has no name");
            require(std::string(descriptor->canonical_name, descriptor->name_length) == entry.second,
                    "standard canonical name mismatch");
            std::string reason;
            require(validate_exception_type_descriptor(*descriptor, &reason),
                    "standard descriptor rejected: " + reason);
            require(descriptor->type_id == exception_type_id_from_canonical_name(entry.second),
                    "standard type id must equal the hash of its canonical name");
            if (entry.first == ExceptionStandardType::Exception) {
                require(descriptor == base, "base descriptor identity mismatch");
            } else {
                require(descriptor->parent == base, "derived standard type must point at Exception");
                require(descriptor->parent_type_id == base->type_id, "derived parent id mismatch");
                require(descriptor->depth == 1U, "derived standard type depth must be one");
            }
        }
        require(standard_exception_descriptor(static_cast<ExceptionStandardType>(9)) == nullptr,
                "out-of-range standard type must return null");
    }, passed, failed);

    exception_case("EHABI03_type_id_hash_vectors", [&] {
        require(exception_type_id_from_canonical_name("") == 0xcbf29ce484222325ULL, "FNV-1a empty vector mismatch");
        require(exception_type_id_from_canonical_name("a") == 0xaf63dc4c8601ec8cULL, "FNV-1a 'a' vector mismatch");
        require(exception_type_id_from_canonical_name("foobar") == 0x85944171f73967e8ULL,
                "FNV-1a 'foobar' vector mismatch");
        require(exception_type_id_from_canonical_name("m.myerror") == 0x08bf551418850c1aULL,
                "FNV-1a user type vector mismatch");
        require(exception_type_id_from_canonical_name("x.exception") != kNoExceptionType,
                "a real type id must never be zero");
        require(exception_type_id_from_canonical_name("m.myerror") != exception_type_id_from_canonical_name("m.other"),
                "different canonical names must hash differently");
    }, passed, failed);

    exception_case("EHABI04_find_standard_descriptor", [&] {
        const ExceptionTypeDescriptor* by_short = find_standard_exception_descriptor("InvalidArgument");
        const ExceptionTypeDescriptor* by_canonical = find_standard_exception_descriptor("x.invalidargument");
        require(by_short != nullptr && by_short == by_canonical, "short and canonical lookup must agree");
        require(by_short == standard_exception_descriptor(ExceptionStandardType::InvalidArgument),
                "lookup must return the standard descriptor");
        require(find_standard_exception_descriptor("InVaLiDaRgUmEnT") == by_short, "lookup must be case-insensitive");
        require(find_standard_exception_descriptor("X.INVALIDARGUMENT") == by_short,
                "canonical lookup must be case-insensitive");
        require(find_standard_exception_descriptor("Exception") ==
                    standard_exception_descriptor(ExceptionStandardType::Exception), "base lookup mismatch");
        require(find_standard_exception_descriptor("OutOfMemory") ==
                    standard_exception_descriptor(ExceptionStandardType::OutOfMemory), "OutOfMemory lookup mismatch");
        require(find_standard_exception_descriptor("") == nullptr, "empty name must not resolve");
        require(find_standard_exception_descriptor("x.") == nullptr, "empty canonical name must not resolve");
        require(find_standard_exception_descriptor("x.exceptionx") == nullptr, "unknown name must not resolve");
        require(find_standard_exception_descriptor("ArithmeticError") == nullptr, "unknown type must not resolve");
        const std::string too_long(70U, 'a');
        require(find_standard_exception_descriptor(too_long) == nullptr, "oversized name must not resolve");
    }, passed, failed);
}

void test_catch_matching(int& passed, int& failed) {
    exception_case("EHABI05_catch_match_standard_hierarchy", [&] {
        const auto* base = standard_exception_descriptor(ExceptionStandardType::Exception);
        const auto* invalid_argument = standard_exception_descriptor(ExceptionStandardType::InvalidArgument);
        const auto* out_of_memory = standard_exception_descriptor(ExceptionStandardType::OutOfMemory);
        const auto* invalid_operation = standard_exception_descriptor(ExceptionStandardType::InvalidOperation);

        require(exception_type_matches(invalid_argument, invalid_argument), "exact type must match");
        require(exception_type_matches(invalid_argument, base), "derived type must match base handler");
        require(exception_type_matches(out_of_memory, base), "every standard type must match Exception");
        require(exception_type_matches(base, base), "base must match itself");
        require(!exception_type_matches(base, invalid_argument), "base must not match a derived handler");
        require(!exception_type_matches(invalid_argument, out_of_memory), "siblings must not match");
        require(!exception_type_matches(invalid_argument, invalid_operation), "siblings must not match");
        require(!exception_type_matches(nullptr, base), "null thrown type must not match");
        require(!exception_type_matches(invalid_argument, nullptr), "null handler type must not match");
    }, passed, failed);

    exception_case("EHABI06_catch_match_user_derived", [&] {
        const auto* base = standard_exception_descriptor(ExceptionStandardType::Exception);
        const auto* invalid_argument = standard_exception_descriptor(ExceptionStandardType::InvalidArgument);
        const auto* out_of_memory = standard_exception_descriptor(ExceptionStandardType::OutOfMemory);

        const std::string my_error_name = "m.myerror";
        const std::string grand_child_name = "m.grandchild";
        const std::string sibling_name = "m.sibling";
        const ExceptionTypeDescriptor my_error = make_user_descriptor(my_error_name, invalid_argument);
        const ExceptionTypeDescriptor grand_child = make_user_descriptor(grand_child_name, &my_error);
        const ExceptionTypeDescriptor sibling = make_user_descriptor(sibling_name, invalid_argument);
        std::string reason;
        require(validate_exception_type_descriptor(my_error, &reason), "user descriptor rejected: " + reason);
        require(validate_exception_type_descriptor(grand_child, &reason), "grandchild descriptor rejected: " + reason);
        require(grand_child.depth == 3U, "grandchild depth must be three");

        require(exception_type_matches(&my_error, &my_error), "user type must match itself");
        require(exception_type_matches(&my_error, invalid_argument), "user type must match its parent");
        require(exception_type_matches(&my_error, base), "user type must match the root");
        require(exception_type_matches(&grand_child, &my_error), "grandchild must match its parent");
        require(exception_type_matches(&grand_child, invalid_argument), "grandchild must match its ancestor");
        require(exception_type_matches(&grand_child, base), "grandchild must match the root");
        require(!exception_type_matches(&my_error, &grand_child), "parent must not match a child handler");
        require(!exception_type_matches(&my_error, &sibling), "sibling user types must not match");
        require(!exception_type_matches(&my_error, out_of_memory), "unrelated standard type must not match");

        // A hash collision must never produce a catch by type id alone.
        ExceptionTypeDescriptor colliding{};
        const std::string other_name = "m.other";
        colliding.canonical_name = other_name.c_str();
        colliding.name_length = static_cast<std::uint32_t>(other_name.size());
        colliding.type_id = my_error.type_id;
        colliding.parent = invalid_argument;
        colliding.parent_type_id = invalid_argument->type_id;
        colliding.depth = 2U;
        require(!exception_type_matches(&colliding, &my_error),
                "equal type ids with different canonical names must not match");
        require(exception_type_matches(&colliding, invalid_argument),
                "a colliding descriptor must still match its real parent");
    }, passed, failed);

    exception_case("EHABI07_descriptor_validation_rejections", [&] {
        const auto* base = standard_exception_descriptor(ExceptionStandardType::Exception);
        const std::string name = "m.derived";
        const ExceptionTypeDescriptor valid = make_user_descriptor(name, base);
        std::string reason;
        require(validate_exception_type_descriptor(valid, &reason), "valid user descriptor rejected: " + reason);

        ExceptionTypeDescriptor bad = valid;
        bad.type_id = kNoExceptionType;
        require(!validate_exception_type_descriptor(bad, &reason), "zero type id must be rejected");

        bad = valid;
        bad.canonical_name = nullptr;
        require(!validate_exception_type_descriptor(bad, &reason), "missing name must be rejected");

        bad = valid;
        bad.name_length = 0U;
        require(!validate_exception_type_descriptor(bad, &reason), "zero name length must be rejected");

        bad = valid;
        bad.name_length = static_cast<std::uint32_t>(name.size()) + 1U;
        require(!validate_exception_type_descriptor(bad, &reason), "name length mismatch must be rejected");

        bad = valid;
        bad.type_id = valid.type_id + 1U;
        require(!validate_exception_type_descriptor(bad, &reason), "type id mismatch must be rejected");

        const std::string upper = "m.Derived";
        bad = valid;
        bad.canonical_name = upper.c_str();
        bad.name_length = static_cast<std::uint32_t>(upper.size());
        bad.type_id = exception_type_id_from_canonical_name(upper);
        require(!validate_exception_type_descriptor(bad, &reason), "uppercase canonical name must be rejected");

        bad = valid;
        bad.parent = nullptr;
        bad.parent_type_id = kNoExceptionType;
        bad.depth = 1U;
        require(!validate_exception_type_descriptor(bad, &reason), "derived type without a parent must be rejected");

        bad = valid;
        bad.parent_type_id = valid.type_id;
        require(!validate_exception_type_descriptor(bad, &reason), "parent id mismatch must be rejected");

        bad = valid;
        bad.depth = 5U;
        require(!validate_exception_type_descriptor(bad, &reason), "depth mismatch must be rejected");

        bad = *base;
        bad.parent_type_id = base->type_id;
        require(!validate_exception_type_descriptor(bad, &reason), "root with a parent id must be rejected");

        bad = *base;
        bad.depth = 1U;
        require(!validate_exception_type_descriptor(bad, &reason), "root with a non-zero depth must be rejected");
    }, passed, failed);
}

void test_layout(int& passed, int& failed) {
    exception_case("EHABI08_layout_matches_standard_object", [&] {
        ExceptionObjectLayout layout;
        require(make_exception_object_layout(sizeof(ExceptionMessage), alignof(ExceptionMessage), &layout),
                "standard message layout must be computable");
        require(layout.header_size == kExceptionHeaderSize, "header size mismatch");
        require(layout.payload_offset == offsetof(ExceptionObject, message), "payload offset mismatch");
        require(layout.payload_size == sizeof(ExceptionMessage), "payload size mismatch");
        require(layout.payload_alignment == alignof(ExceptionMessage), "payload alignment mismatch");
        require(layout.total_size == sizeof(ExceptionObject), "total size mismatch");
        require(layout.object_alignment == alignof(ExceptionObject), "object alignment mismatch");
    }, passed, failed);

    exception_case("EHABI09_layout_rejections", [&] {
        ExceptionObjectLayout layout;
        require(!make_exception_object_layout(8U, 1U, nullptr), "null output must be rejected");
        require(!make_exception_object_layout(8U, 0U, &layout), "zero alignment must be rejected");
        const std::size_t invalid_alignments[] = {3U, 5U, 6U, 7U, 12U, 24U, 48U, 100U};
        for (const std::size_t alignment : invalid_alignments) {
            require(!make_exception_object_layout(8U, alignment, &layout),
                    "non-power-of-two alignment must be rejected");
        }
        const std::size_t maximum = std::numeric_limits<std::size_t>::max();
        require(!make_exception_object_layout(maximum, 16U, &layout), "payload size overflow must be rejected");
        require(!make_exception_object_layout(maximum - 16U, 16U, &layout),
                "payload end overflow must be rejected");
        require(!make_exception_object_layout(16U, std::size_t{1} << 63, &layout),
                "rounded total size overflow must be rejected");
    }, passed, failed);

    const std::size_t alignments[] = {1U, 2U, 4U, 8U, 16U, 32U, 64U, 128U};
    for (const std::size_t alignment : alignments) {
        for (std::size_t payload_size = 0U; payload_size <= 64U; ++payload_size) {
            const std::string name = "EHABI_LAYOUT_matrix_a" + std::to_string(alignment) +
                "_p" + std::to_string(payload_size);
            exception_case(name, [&, alignment, payload_size] {
                ExceptionObjectLayout layout;
                require(make_exception_object_layout(payload_size, alignment, &layout),
                        "valid layout must be computable");
                const std::size_t expected_alignment = alignment > kExceptionObjectAlignment
                    ? alignment : kExceptionObjectAlignment;
                require(layout.header_size == kExceptionHeaderSize, "header size mismatch");
                require(layout.payload_offset >= kExceptionHeaderSize, "payload must follow the header");
                require(layout.payload_offset % alignment == 0U, "payload offset must satisfy its alignment");
                require(layout.payload_offset - kExceptionHeaderSize < alignment,
                        "payload offset must be the first aligned offset");
                require(layout.payload_size == payload_size, "payload size mismatch");
                require(layout.payload_alignment == alignment, "payload alignment mismatch");
                require(layout.object_alignment == expected_alignment, "object alignment mismatch");
                require(layout.total_size >= layout.payload_offset + payload_size,
                        "total size must cover header and payload");
                require(layout.total_size % layout.object_alignment == 0U,
                        "total size must be a multiple of the object alignment");
                require(layout.total_size - (layout.payload_offset + payload_size) < layout.object_alignment,
                        "total size must be the smallest aligned size");
                require(layout.total_size % kExceptionObjectAlignment == 0U,
                        "total size must be a multiple of the exception object alignment");
            }, passed, failed);
        }
    }
}

void test_emergency_and_readers(int& passed, int& failed) {
    exception_case("EHABI10_emergency_out_of_memory_object", [&] {
        ExceptionEmergencyStorage storage;
        initialize_emergency_out_of_memory(storage);
        const auto header = read_exception_object_header(storage.bytes);
        const auto message = read_exception_message(storage.bytes);
        const auto* out_of_memory = standard_exception_descriptor(ExceptionStandardType::OutOfMemory);

        require(reinterpret_cast<std::uintptr_t>(storage.bytes) % kExceptionObjectAlignment == 0U,
                "emergency storage must be aligned to the object alignment");
        require(header.type_id == out_of_memory->type_id, "emergency type id mismatch");
        require(header.descriptor == out_of_memory, "emergency descriptor mismatch");
        require((header.flags & kExceptionFlagEmergencyStorage) != 0U, "emergency flag must be set");
        require((header.flags & kExceptionFlagBorrowedMessage) != 0U, "borrowed message flag must be set");
        require((header.flags & kExceptionFlagStaticStorage) == 0U, "emergency storage is not static storage");
        require(header.payload_size == sizeof(ExceptionMessage), "emergency payload size mismatch");
        require(header.reserved == 0U, "reserved header word must be zero");
        require(message.length == 13U, "OutOfMemory message length mismatch");
        require(message.data != nullptr, "OutOfMemory message is missing");
        require(std::string(message.data, static_cast<std::size_t>(message.length)) == "Out of memory",
                "OutOfMemory message text mismatch");

        const std::uintptr_t storage_begin = reinterpret_cast<std::uintptr_t>(storage.bytes);
        const std::uintptr_t storage_end = storage_begin + sizeof(storage.bytes);
        const std::uintptr_t message_address = reinterpret_cast<std::uintptr_t>(message.data);
        require(message_address < storage_begin || message_address >= storage_end,
                "OutOfMemory message must point outside the emergency storage");
        for (std::size_t i = kExceptionHeaderSize + sizeof(ExceptionMessage); i < sizeof(storage.bytes); ++i) {
            require(storage.bytes[i] == 0U, "emergency storage tail must stay zero");
        }
        require(exception_type_matches(header.descriptor, out_of_memory), "emergency object must match OutOfMemory");
        require(exception_type_matches(header.descriptor, standard_exception_descriptor(ExceptionStandardType::Exception)),
                "emergency object must match Exception");
    }, passed, failed);

    exception_case("EHABI11_readers_accept_null_and_unaligned", [&] {
        const auto zero_header = read_exception_object_header(nullptr);
        const auto zero_message = read_exception_message(nullptr);
        require(zero_header.type_id == kNoExceptionType && zero_header.descriptor == nullptr &&
                    zero_header.flags == 0U && zero_header.payload_size == 0U && zero_header.reserved == 0U,
                "null header read must return a zero header");
        require(zero_message.data == nullptr && zero_message.length == 0U,
                "null message read must return a zero message");

        ExceptionEmergencyStorage storage;
        initialize_emergency_out_of_memory(storage);
        unsigned char unaligned[sizeof(ExceptionObject) + 1U];
        std::memcpy(unaligned + 1U, storage.bytes, sizeof(ExceptionObject));
        const auto aligned_header = read_exception_object_header(storage.bytes);
        const auto aligned_message = read_exception_message(storage.bytes);
        const auto unaligned_header = read_exception_object_header(unaligned + 1U);
        const auto unaligned_message = read_exception_message(unaligned + 1U);
        require(unaligned_header.type_id == aligned_header.type_id &&
                    unaligned_header.descriptor == aligned_header.descriptor &&
                    unaligned_header.flags == aligned_header.flags &&
                    unaligned_header.payload_size == aligned_header.payload_size &&
                    unaligned_header.reserved == aligned_header.reserved,
                "unaligned header read mismatch");
        require(unaligned_message.data == aligned_message.data &&
                    unaligned_message.length == aligned_message.length,
                "unaligned message read mismatch");
    }, passed, failed);
}

void test_cleanup_codegen(int& passed, int& failed) {
    const std::vector<DropRoutineContract> contracts{
        {"Device", DropRoutineKind::Destructor, "Destroy"},
        {"Buffer", DropRoutineKind::Destructor, "Destroy"}};
    std::vector<DropCallableSymbol> symbols;
    for (const auto& contract : contracts) {
        DropCallableSymbol symbol;
        symbol.linkage = DropSymbolLinkage::External;
        symbol.name = contract.routine_name;
        symbol.symbol_id = symbol.linkage_name = "drop_" + contract.resource_type;
        symbol.receiver_type = symbol.resource_type = contract.resource_type;
        symbols.push_back(symbol);
    }
    const auto compile = [&](const std::string& body) {
        const auto parsed = parse_source("module Test; function Fail(take Unique[Device] outer, "
            "take Unique[Buffer] inner, Exception err) { " + body + " }");
        require(parsed.succeeded(), "cleanup program must parse");
        const auto result = compile_win64_cleanup_pads(parsed.unit, contracts, symbols);
        require(result.succeeded(), result.diagnostics.empty() ? "empty cleanup object" :
                result.diagnostics.front().code + ": " + result.diagnostics.front().message);
        return result;
    };
    const auto calls = [](const Win64CleanupObject& result, const Win64CleanupPad& pad) {
        const auto binary = read_binary_object(result.bytes);
        require(binary.succeeded(), "cleanup COFF must round-trip");
        const auto& object = binary.object_file;
        const auto symbol = std::find_if(object.symbols.begin(), object.symbols.end(),
            [&](const auto& item) { return item.defined && item.name == pad.link_name; });
        require(symbol != object.symbols.end(), "missing landing-pad symbol");
        const auto section = std::find_if(object.sections.begin(), object.sections.end(),
            [&](const auto& item) { return item.id == symbol->section_id; });
        require(section != object.sections.end(), "missing landing-pad section");
        const auto& bytes = section->contents;
        std::vector<std::string> names;
        std::size_t previous = 0;
        for (const auto& relocation : object.relocations) {
            if (relocation.section_id != section->id) continue;
            require(relocation.kind == ObjectRelocationKind::CoffRelative32 &&
                    relocation.offset > previous && relocation.offset + 4U <= bytes.size() &&
                    bytes[relocation.offset - 1U] == 0xe8, "expected ordered rel32 calls");
            previous = relocation.offset;
            names.push_back(relocation.target_symbol);
        }
        require(previous + 6U == bytes.size() && bytes.at(previous + 4U) == 0x0f &&
                bytes.at(previous + 5U) == 0x0b, "unexpected return from runtime must trap");
        return names;
    };
    exception_case("EHCG01_reverse_drop_before_resume", [&] {
        const auto result = compile("throw err;");
        require(result.pads.size() == 1U && result.pads.front().escapes_function &&
                calls(result, result.pads.front()) == std::vector<std::string>{
                    "drop_Buffer", "drop_Device", "__x_eh_resume"}, "wrong destructor order");
    }, passed, failed);
    exception_case("EHCG02_nested_transfer", [&] {
        const auto result = compile("{ Unique[Device] local = outer.Take(); throw err; }");
        require(result.pads.size() == 2U && calls(result, result.pads.back()) ==
            std::vector<std::string>{"drop_Device", "drop_Buffer", "__x_eh_resume"},
            "inner local must be destroyed before the remaining parameter, exactly once");
    }, passed, failed);
    exception_case("EHCG03_local_dispatch_then_rethrow", [&] {
        const auto result = compile("try { throw err; } catch { throw; }");
        require(result.pads.size() == 2U && !result.pads.front().escapes_function &&
                calls(result, result.pads.front()) == std::vector<std::string>{"__x_eh_dispatch"} &&
                calls(result, result.pads.back()) == std::vector<std::string>{
                    "drop_Buffer", "drop_Device", "__x_eh_resume"}, "cleanup crossed a handler");
    }, passed, failed);
    exception_case("EHCG04_missing_destructor_rejected", [&] {
        const auto parsed = parse_source("module Test; function Fail(take Unique[Device] owner, "
                                         "Exception err) { throw err; }");
        require(parsed.succeeded(), "negative example must parse");
        const auto result = compile_win64_cleanup_pads(parsed.unit, contracts, {});
        require(!result.succeeded() && result.bytes.empty() && result.pads.empty() &&
                !result.diagnostics.empty() && result.diagnostics.front().code == "XABI0001",
                "missing symbol must reject the entire cleanup object");
    }, passed, failed);
}

void test_win64_personality(int& passed, int& failed) {
    exception_case("EHW01_handler_rva_and_alignment", [&] {
        Pe64ExecutableSpec spec;
        spec.text.resize(64U, 0xc3);
        spec.function_unwind = {
            {32U, 48U, 0U, {}},
            {16U, 32U, 5U, {{1U, Pe64UnwindOperation::PushNonVol, 3U},
                             {5U, Pe64UnwindOperation::AllocSmall, 32U}}, 0U},
            {0U, 16U, 4U, {{4U, Pe64UnwindOperation::AllocSmall, 40U}}, 48U}};
        const auto result = write_pe64_executable_image(spec);
        require(result.succeeded(), "PE with two handlers and a plain frame must serialize");
        const auto& image = result.image;
        const auto offset = [&](const std::string& name) {
            for (const auto& section : image.sections)
                if (section.name == name) return section.raw_offset;
            throw std::runtime_error("missing " + name);
        };
        const auto word = [&](std::size_t position) {
            std::uint32_t value = 0U;
            for (unsigned index = 0; index < 4; ++index)
                value |= static_cast<std::uint32_t>(image.bytes.at(position + index)) << (8U * index);
            return value;
        };
        const auto pdata = offset(".pdata");
        const auto xdata = offset(".xdata");
        require(image.exception_directory_size == 36U &&
                word(pdata + 8U) == image.xdata_rva &&
                word(pdata + 20U) == image.xdata_rva + 12U &&
                word(pdata + 32U) == image.xdata_rva + 24U, "incorrect unwind offsets");
        require(image.bytes.at(xdata) == 9U && image.bytes.at(xdata + 2U) == 1U &&
                word(xdata + 8U) == 0x1030U && image.bytes.at(xdata + 12U) == 9U &&
                word(xdata + 20U) == 0x1000U && word(xdata + 24U) == 1U,
                "wrong EHANDLER flags, slot padding, handler RVA or plain frame");
    }, passed, failed);
    exception_case("EHW02_handler_outside_text", [&] {
        Pe64ExecutableSpec spec;
        spec.text = {0xc3};
        spec.function_unwind = {{0U, 1U, 0U, {}, 1U}};
        const auto result = write_pe64_executable_image(spec);
        require(!result.succeeded() && !result.diagnostics.empty() &&
                result.diagnostics.front().code == "XPE0038" && result.image.bytes.empty(),
                "one-past-end handler must be rejected");
    }, passed, failed);
    exception_case("EHW03_coff_handler_relocations", [&] {
        const auto source = parse_source("module Test; public function Run() returns int { return 42; } "
                                         "public function Other() returns int { return 7; }");
        require(source.succeeded(), "personality sample must parse");
        for (const bool enabled : {false, true}) {
            X64CodegenOptions options{"handler", make_coff_x86_64_object_target()};
            options.emit_win64_exception_handler = enabled;
            const auto compiled = compile_x64_coff_object(source.unit, options);
            require(compiled.succeeded(), "failed to emit handler fixture");
            const auto binary = read_binary_object(compiled.object_bytes);
            require(binary.succeeded(), "handler COFF failed to round-trip");
            const auto& object = binary.object_file;
            std::size_t records = 0;
            for (const auto& section : object.sections) {
                if (section.name.find(".xdata") != 0U) continue;
                ++records;
                const auto& data = section.contents;
                const auto aligned = 4U + ((data.at(2) + 1U) / 2U) * 4U;
                require(data.at(0) == (enabled ? 9U : 1U) &&
                        data.size() == aligned + (enabled ? 8U : 0U), "bad COFF handler size");
                if (enabled) {
                    for (auto offset = aligned + 4U; offset < data.size(); ++offset)
                        require(data.at(offset) == 0U, "registered frame without clauses needs an empty marker");
                }
                std::size_t handlers = 0U;
                for (const auto& relocation : object.relocations) {
                    if (relocation.section_id != section.id) continue;
                    ++handlers;
                    require(relocation.kind == ObjectRelocationKind::CoffAddr32NB &&
                            relocation.offset == aligned && relocation.target_symbol == "__x_eh_personality",
                            "handler must use the image-relative personality relocation");
                }
                require(handlers == (enabled ? 1U : 0U), "missing or duplicate handler");
            }
            require(records == 2U, "expected one record per function");
        }
    }, passed, failed);
    exception_case("EHW04_reject_invalid_handler_records", [&] {
        const auto source = parse_source("module Test; public function Run() {}");
        require(source.succeeded(), "invalid record fixture must parse");
        NativeFunctionCodeArtifact artifact;
        artifact.function_index = 0U;
        artifact.code = {0xc3};
        artifact.win64_exception_handler = true;
        for (const auto& data : std::vector<std::vector<std::uint8_t>>{
                 {}, {1, 0, 1, 0}, {9, 0, 0, 0}, {1, 0, 0, 0, 0, 0, 0, 0}}) {
            artifact.win64_unwind_info = data;
            const auto result = emit_native_object_sections(source.unit, {artifact}, {},
                NativeObjectEmissionOptions{"bad", make_coff_x86_64_object_target()});
            require(!result.succeeded() && result.diagnostics.front().code == "XNOBJ001A",
                    "malformed or pre-extended unwind record must be rejected");
        }
    }, passed, failed);
}

}  // namespace

void run_exception_abi_tests(int& passed, int& failed) {
    test_header_layout(passed, failed);
    test_standard_descriptors(passed, failed);
    test_catch_matching(passed, failed);
    test_layout(passed, failed);
    test_emergency_and_readers(passed, failed);
    test_cleanup_codegen(passed, failed);
    test_win64_personality(passed, failed);
}
