#include <new>

extern "C" void __x_eh_out_of_memory();

extern "C" int* __x_unique_int_create(int value) {
    auto* resource = new (std::nothrow) int(value);
    if (!resource) __x_eh_out_of_memory();
    return resource;
}

extern "C" void __x_unique_int_drop(int* resource) noexcept {
    delete resource;
}
