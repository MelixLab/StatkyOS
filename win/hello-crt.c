// MinGW-w64 (UCRT) sample for the Win32 compatibility layer. Build with:
//   i686-w64-mingw32-clang -Os -s -o hello-crt.exe win/hello-crt.c
#include <stdio.h>
int main(int argc, char **argv) {
    printf("CRT hello argc=%d argv0=%s\n", argc, argc > 0 ? argv[0] : "");
    puts("puts works");
    return 0;
}
