#include <windows.h>

extern "C" int __x_eh_main();
extern "C" int __x_eh_filter(const EXCEPTION_POINTERS*);
extern "C" int __x_eh_unhandled();

int main() {
    __try {
        return __x_eh_main();
    } __except (__x_eh_filter(GetExceptionInformation())) {
        return __x_eh_unhandled();
    }
}
