#include <windows.h>
#include "owned_links.h"

extern "C" int owned_caught(int*, int*, int*);
extern "C" int owned_normal(int*, int*);
extern "C" int owned_escape(int*, int*);
extern "C" int __x_eh_filter(const EXCEPTION_POINTERS*);
extern "C" int __x_eh_unhandled();

static int trace = 0;

extern "C" void drop_device(int* resource) {
    trace = trace * 10 + *resource;
    *resource = 9;
}

int main() {
    int first = 1, second = 2, third = 3;
    if (owned_caught(&first, &second, &third) != 51 || trace != 213) return 1;
    trace = 0;
    first = 1;
    third = 3;
    if (owned_caught(&first, nullptr, &third) != 51 || trace != 13) return 2;
    trace = 0;
    first = 1;
    second = 2;
    if (owned_normal(&first, &second) != 52 || trace != 12) return 3;
    trace = 0;
    first = 1;
    second = 2;
    __try {
        owned_escape(&first, &second);
        return 4;
    } __except (__x_eh_filter(GetExceptionInformation())) {
        if (__x_eh_unhandled() != 70 || trace != 12) return 5;
    }
    return 0;
}
