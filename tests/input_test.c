/* Gamepads over HID, with the real src/input.c and named pipes as pads: one going away
   must not take another with it. Needs Windows, so off Windows it runs under wine
   (make sim). */
#include "../src/input.c"
#include <stdio.h>
#include <stdlib.h>

ph_platform g_plat;
void ph_log(const char *f, ...) { (void)f; }
void *ph_alloc(size_t n) { return calloc(1, n); }
void ph_free(void *p) { free(p); }
uint64_t ph_ms(void) { return GetTickCount64(); }
int ph_swprintf(wchar_t *b, int n, const wchar_t *f, ...) { (void)f; if (n > 0) b[0] = 0; return 0; }
int cfg_get_int(const char *s, const char *k, int d) { (void)s; (void)k; return d; }
void cfg_set_int(const char *s, const char *k, int v) { (void)s; (void)k; (void)v; }
void ui_toast(const wchar_t *m) { (void)m; }

#define PADS 3
static HANDLE srv[PADS];

static void plug(int i)
{
    wchar_t n[64];
    swprintf(n, 64, L"\\\\.\\pipe\\phawx_pad%d_%lu", i, GetCurrentProcessId());
    srv[i] = CreateNamedPipeW(n, PIPE_ACCESS_OUTBOUND, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, 1, 4096, 4096, 0, NULL);
    hid_pad *p = ph_alloc(sizeof *p);
    p->h = CreateFileW(n, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    p->len = 64;
    p->buf = ph_alloc(64);
    p->ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    p->id = (uint64_t)i;
    p->kind = HP_DS4;
    hpad[hid_n++] = p;
    hid_pump(p);
}

/* presses Cross ten times on pad i and counts the polls that see it */
static int presses(int i)
{
    int seen = 0;
    for (int k = 0; k < 20; k++) {
        uint8_t r[64] = { 1, 128, 128, 128, 128, (uint8_t)(8 | (k & 1 ? 0 : 0x20)) };
        DWORD w;
        WriteFile(srv[i], r, 64, &w, NULL);
        Sleep(5);
        for (int j = 0; j < hid_n; j++) {
            int ok;
            uint32_t b = hid_read(hpad[j], &ok);
            if (hpad[j]->id == (uint64_t)i && (b & HP_A) && !(k & 1)) seen++;
        }
    }
    return seen;
}

int main(void)
{
    int bad = 0;
    for (int gone = 0; gone < PADS; gone++) {
        for (int i = 0; i < PADS; i++) plug(i);
        int k = 0;
        while (hpad[k]->id != (uint64_t)gone) k++;
        hid_drop(k);
        for (int i = 0; i < PADS; i++) {
            int n = i == gone ? 10 : presses(i);
            if (n != 10) { bad++; printf("  FAIL pad %d after pad %d was unplugged: %d of 10 presses\n", i, gone, n); }
        }
        while (hid_n) hid_drop(0);
        for (int i = 0; i < PADS; i++) CloseHandle(srv[i]);
    }
    printf("input: %s\n", bad ? "failed" : "all passed");
    return bad != 0;
}
