// Shared library loaded by the in-kernel dynamic linker (see kernel/loader.c).
// Freestanding: no glibc, no Statky headers. Exports lib_add for a client ELF.
int lib_add(int a, int b) { return a + b; }
int lib_mul(int a, int b) { return a * b; }
