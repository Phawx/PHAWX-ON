/* fake inpoutx64.dll: the PCI configuration of the memory controller behind ports CF8h/CFCh, and its
   registers at MCHBAR. "io_off 1" = Windows refuses the driver, "mmio_hidden 1" = MCHBAR is switched off.
   The page is a file mapping, C:\hw\mchbar.bin, so a case can read it with mmio (see case_intelextra.sh). */
#include "hw.h"
#define X __declspec(dllexport)
static ULONG addr;
static int on(const char *k) { unsigned long long v = 0; return st_get(k, &v) && v; }
X BOOL __stdcall IsInpOutDriverOpen(void) { return !on("io_off"); }
X void __stdcall DlPortWritePortUlong(ULONG port, ULONG v) { if (port == 0xCF8) addr = v; else hlog("OUT %lx %lx", port, v); }
X ULONG __stdcall DlPortReadPortUlong(ULONG port)
{
    if (port == 0xCF8) return addr;
    if (port != 0xCFC) return ~0u;
    switch (addr) {
    case 0x80000000: return 0x46018086;
    case 0x80000048: return 0xFEDC0000 | !on("mmio_hidden");
    case 0x8000004C: return 0;
    }
    return ~0u;
}
X PBYTE __stdcall MapPhysToLin(PBYTE phys, DWORD n, HANDLE *sec)
{
    hlog("MAP %llx %lx", (unsigned long long)(ULONG_PTR)phys, n);
    if ((ULONG_PTR)phys != 0xFEDC5000 || n != 0x1000) return NULL;
    HANDLE f = CreateFileA("C:\\hw\\mchbar.bin", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    *sec = CreateFileMappingA(f, NULL, PAGE_READWRITE, 0, 0x1000, NULL);
    CloseHandle(f);
    return *sec ? MapViewOfFile(*sec, FILE_MAP_WRITE, 0, 0, 0x1000) : NULL;
}
X BOOL __stdcall UnmapPhysicalMemory(HANDLE sec, PBYTE p) { hlog("UNMAP"); UnmapViewOfFile(p); return CloseHandle(sec); }
