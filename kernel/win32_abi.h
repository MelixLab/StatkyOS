#pragma once
// Shared between the PE loader (loader.c) and the Win32 kernel subsystem
// (win32.h included by core.c). Only the metadata that crosses translation
// units lives here.
#define WIN_MAX_IMPORTS 96
#define WIN_META_SIZE 16
#define WIN_THUNK_SIZE 16
#define WIN_DATA_OFF 0x3D0000u
#define WIN_IMAGE_LIMIT 0x3C0000u
struct WinLoad {
    unsigned active;
    unsigned image_end;     // end of mapped PE image (offset from BASE)
    unsigned thunk_va;      // absolute VA of generated stdcall thunks
    unsigned imports_va;    // absolute VA of per-import metadata
    unsigned import_count;
    unsigned heap_start;    // absolute VA, contiguous after the import tables
    unsigned heap_end;      // absolute VA (WIN_DATA_OFF guard)
    unsigned data_va;       // absolute VA of the fixed parameter block
};
extern struct WinLoad win_load;
// Implemented in core.c via win32.h. Returns a handler index, or -1 when the
// API is unknown (loader then installs a default-zero stub).
int win32_api_lookup(const char *name,unsigned *argbytes,unsigned *flags);
