#include <windows.h>
#include <type_traits>
#include <new>
#include "xfrontend/exception_abi.hpp"

namespace {
using namespace xfrontend;
constexpr DWORD x_exception_code = 0xe0580001U;
thread_local ExceptionObject* pending = nullptr;
thread_local ExceptionObject emergency{};

bool is_pending_exception(const EXCEPTION_RECORD* record) {
    return pending && record->ExceptionCode == x_exception_code && record->NumberParameters == 1 &&
           record->ExceptionInformation[0] == reinterpret_cast<ULONG_PTR>(pending);
}

[[noreturn]] void raise_object(ExceptionObject* object) {
    pending = object;
    const ULONG_PTR argument = reinterpret_cast<ULONG_PTR>(object);
    RaiseException(x_exception_code, EXCEPTION_NONCONTINUABLE, 1, &argument);
    TerminateProcess(GetCurrentProcess(), x_exception_code);
    __assume(0);
}
}

extern "C" void __x_eh_release(xfrontend::ExceptionObject* object) {
    if (object != nullptr && !(object->header.flags & xfrontend::kExceptionFlagEmergencyStorage)) {
        delete object;
    }
}

extern "C" void __x_eh_out_of_memory() {
    ExceptionEmergencyStorage storage;
    initialize_emergency_out_of_memory(storage);
    emergency.header = read_exception_object_header(storage.bytes);
    emergency.message = read_exception_message(storage.bytes);
    raise_object(&emergency);
}

extern "C" void __x_eh_throw(unsigned type, const char* message, unsigned length) {
    using namespace xfrontend;
    const auto* descriptor = standard_exception_descriptor(static_cast<ExceptionStandardType>(type));
    if (!descriptor) RaiseFailFastException(nullptr, nullptr, 0);
    auto* object = new (std::nothrow) ExceptionObject{};
    if (!object) {
        __x_eh_out_of_memory();
        return;
    } else {
        object->header = {descriptor->type_id, descriptor, kExceptionFlagBorrowedMessage,
                          sizeof(ExceptionMessage), 0};
        object->message = {message, length};
    }
    raise_object(object);
}

extern "C" void __x_eh_rethrow(xfrontend::ExceptionObject* object) {
    raise_object(object);
}

extern "C" int __x_eh_filter(const EXCEPTION_POINTERS* info) {
    return is_pending_exception(info->ExceptionRecord) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

extern "C" int __x_eh_unhandled() {
    auto* object = pending;
    pending = nullptr;
    const auto output = GetStdHandle(STD_ERROR_HANDLE);
    const auto write = [output](const char* data, DWORD size) {
        DWORD written = 0;
        WriteFile(output, data, size, &written, nullptr);
    };
    const auto* descriptor = object->header.descriptor;
    constexpr char prefix[] = "Unhandled X exception: ";
    write(prefix, sizeof(prefix) - 1);
    write(descriptor->canonical_name, descriptor->name_length);
    if (object->message.length) {
        write(": ", 2);
        write(object->message.data, static_cast<DWORD>(object->message.length));
    }
    write("\r\n", 2);
    __x_eh_release(object);
    return 70;
}

extern "C" EXCEPTION_DISPOSITION __cdecl __x_eh_personality(
    EXCEPTION_RECORD* record, void* frame, CONTEXT*, void* raw_dispatch) {
    using namespace xfrontend;
    if (!is_pending_exception(record) ||
        (record->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND)))
        return ExceptionContinueSearch;
    auto* dispatch = static_cast<DISPATCHER_CONTEXT*>(raw_dispatch);
    const auto* table = static_cast<const DWORD*>(dispatch->HandlerData);
    if (!table || table[0] != 0x31484558U) return ExceptionContinueSearch;
    const auto base = dispatch->ImageBase + dispatch->FunctionEntry->BeginAddress;
    const auto pc = dispatch->ControlPc - base;
    for (DWORD index = 0; index < table[1]; ++index) {
        const auto* entry = table + 2 + 4 * index;
        if (pc <= entry[0] || pc > entry[1]) continue;
        if (entry[2] != 0xffffffffU && !exception_type_matches(pending->header.descriptor,
            standard_exception_descriptor(static_cast<ExceptionStandardType>(entry[2])))) continue;
        auto* object = pending;
        pending = nullptr;
        CONTEXT unwind_context{};
        RtlUnwindEx(frame, reinterpret_cast<void*>(base + entry[3]), record, object,
                    &unwind_context, dispatch->HistoryTable);
        RaiseFailFastException(nullptr, nullptr, 0);
    }
    return ExceptionContinueSearch;
}

static_assert(std::is_same_v<decltype(&__x_eh_personality), PEXCEPTION_ROUTINE>);
