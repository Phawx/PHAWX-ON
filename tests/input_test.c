/* Gamepads over HID, with the real src/input.c and named pipes as pads: one going away
   must not take another with it. Needs Windows, so off Windows it runs under wine
   (make sim). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static char typed[64];
static UINT type(UINT n, INPUT *in, int z);
#define SendInput(n, in, z) type(n, in, z)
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
static uint32_t recorded;
static int refuse;
const wchar_t *hotkeys_pad_of(uint32_t m, int a) { (void)m; (void)a; return NULL; }
int hotkeys_pad_set(int a, uint32_t m) { (void)a; recorded = m; return refuse; }

static UINT type(UINT n, INPUT *in, int z)
{
    (void)z;
    for (UINT i = 0; i < n; i++) {
        char c = in[i].ki.wVk == VK_SHIFT ? 's' : in[i].ki.wVk == VK_TAB ? 't' : in[i].ki.wVk == VK_RETURN ? 'e' : in[i].ki.wVk == VK_ESCAPE ? 'x' : in[i].ki.wVk == VK_DOWN ? 'd' : '?';
        int k = (int)strlen(typed);
        typed[k] = (char)(in[i].ki.dwFlags & KEYEVENTF_KEYUP ? c - 32 : c); typed[k + 1] = 0;
    }
    return n;
}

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

/* what a pad (no. 0) holds now, one poll, and what the app was told: 'm' the menu, '0' + n an
   action, 'n' the menu's navigation, 'r' a repeat of it */
static const char *poll(uint32_t b)
{
    static char got[16];
    int n = 0;
    uint8_t r[64] = { 1, 128, 128, 128, 128 };
    static const uint8_t hat[16] = { [HP_UP] = 0, [HP_RIGHT] = 2, [HP_DOWN] = 4, [HP_LEFT] = 6 };
    r[5] = (uint8_t)((b & 15 ? hat[b & 15] : 8) | (b & HP_X ? 0x10 : 0) | (b & HP_A ? 0x20 : 0) | (b & HP_B ? 0x40 : 0) | (b & HP_Y ? 0x80 : 0));
    r[6] = (uint8_t)((b & HP_LB ? 1 : 0) | (b & HP_RB ? 2 : 0) | (b & HP_BACK ? 0x10 : 0) | (b & HP_START ? 0x20 : 0));
    r[7] = b & HP_GUIDE ? 1 : 0;
    r[9] = b & HP_RT ? 255 : 0;
    DWORD w;
    WriteFile(srv[0], r, 64, &w, NULL);
    Sleep(5);
    input_on_timer();
    MSG m;
    while (PeekMessageW(&m, owner, 0, 0, PM_REMOVE)) {
        if (m.message == WM_PH_TOGGLE) got[n++] = 'm';
        if (m.message == WM_PH_PAD) got[n++] = (char)('0' + m.wParam);
        if (m.message == WM_PH_NAV) got[n++] = m.wParam >> 8 ? 'r' : 'n';
    }
    got[n] = 0;
    return got;
}
static int bad;
#define SAYS(b, want) do { const char *g = poll(b); if (strcmp(g, want)) { bad++; printf("  FAIL input_test.c:%d: \"%s\", should be \"%s\"\n", __LINE__, g, want); } } while (0)

static void combos(void)
{
    owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    plug(0);
    SAYS(0, "");
    /* without combinations the menu opens at the press, as ever */
    SAYS(HP_BACK | HP_START, "m"); SAYS(0, ""); Sleep(310);
    input_set_action(1, HP_BACK | HP_UP);
    input_set_action(2, HP_GUIDE | HP_RIGHT);
    SAYS(HP_BACK, ""); SAYS(HP_BACK | HP_UP, "1"); SAYS(HP_BACK | HP_UP, ""); SAYS(HP_BACK, ""); SAYS(HP_BACK | HP_UP, "1"); SAYS(0, "");
    SAYS(HP_BACK | HP_UP | HP_A, ""); SAYS(0, "");                      /* the game's own buttons */
    SAYS(HP_RT | HP_BACK | HP_UP, "1"); SAYS(0, "");                    /* but a trigger is held a lot */
    /* Guide opens the menu: with a combination that has it, once it is let go */
    SAYS(HP_GUIDE, ""); SAYS(HP_GUIDE, ""); SAYS(0, "m"); Sleep(310);
    SAYS(HP_GUIDE, ""); SAYS(HP_GUIDE | HP_RIGHT, "2"); SAYS(HP_GUIDE, ""); SAYS(0, "");
    SAYS(HP_GUIDE | HP_RIGHT, "2"); SAYS(0, "");
    /* the open menu does not move by them */
    input_menu_open(1); SAYS(HP_BACK, ""); SAYS(HP_BACK | HP_UP, "1"); SAYS(HP_BACK | HP_UP, ""); SAYS(0, "");
    SAYS(HP_UP, "n"); Sleep(360); SAYS(HP_UP, "r"); SAYS(0, ""); input_menu_open(0);
    /* a window of Windows' own, a real one: the pad presses keys there, and nothing opens or moves the menu */
    HWND box = CreateWindowExW(0, L"#32770", L"", WS_POPUP | WS_VISIBLE, 0, 0, 50, 50, NULL, NULL, NULL, NULL);
    SetForegroundWindow(box);
    if (GetForegroundWindow() == box) {
        typed[0] = 0; SAYS(HP_A, ""); SAYS(HP_A, ""); SAYS(0, "");      /* the press that opened it */
        if (typed[0]) { bad++; printf("  FAIL typed \"%s\"\n", typed); }
        SAYS(HP_LB, ""); SAYS(0, ""); SAYS(HP_DOWN, ""); SAYS(0, ""); SAYS(HP_A, ""); SAYS(0, ""); SAYS(HP_B, ""); SAYS(0, "");
        if (strcmp(typed, "stTSdDeExX")) { bad++; printf("  FAIL typed \"%s\"\n", typed); }
        typed[0] = 0;
    } else puts("  (no window in front here)");
    DestroyWindow(box); poll(0);
    SAYS(HP_A, ""); SAYS(0, ""); if (typed[0]) { bad++; puts("  FAIL typed into a game"); }
    /* the edge that a swipe starts from */
    static const struct { int sw; float x0, y0, x, y; int from, is; } sw[] = {
        { SW_RIGHT, .99f, .1f, .85f, .12f, 1, 1 }, { SW_RIGHT, .99f, .5f, .85f, .5f, 0, 1 }, { SW_RIGHT, .99f, .1f, .95f, .1f, 1, 0 }, { SW_RIGHT, .99f, .1f, .9f, .35f, 1, -1 },
        { SW_LEFT, .01f, .1f, .2f, .12f, 1, 1 }, { SW_LEFT, .99f, .1f, .8f, .1f, 0, 0 },
        { SW_TOP, .8f, .01f, .82f, .2f, 1, 1 }, { SW_TOP, .2f, .01f, .2f, .2f, 0, 1 }, { SW_TOP, .8f, .01f, .8f, .1f, 1, 0 }, { SW_OFF, .99f, .1f, .8f, .1f, 0, 1 } };
    for (int i = 0; i < PH_ARRAY(sw); i++) {
        input_set_swipe(sw[i].sw);
        if (swipe_from(sw[i].x0, sw[i].y0) != sw[i].from || swipe_now(sw[i].x0, sw[i].y0, sw[i].x, sw[i].y) != sw[i].is) { bad++; printf("  FAIL swipe %d\n", i); }
    }
    /* recording one; the menu stays shut */
    input_set_action(1, 0); input_set_action(2, 0);
    input_capture_combo(1); SAYS(HP_A, ""); SAYS(0, ""); refuse = 1; SAYS(HP_GUIDE, ""); SAYS(0, ""); if (recorded != HP_GUIDE || !cap_phase) { bad++; puts("  FAIL refused"); }
    refuse = 0; SAYS(HP_GUIDE, ""); SAYS(HP_GUIDE | HP_LB, ""); SAYS(0, ""); if (recorded != (HP_GUIDE | HP_LB) || cap_phase) { bad++; puts("  FAIL recorded"); }
    if (!input_combo_ok(HP_BACK | HP_UP) || !input_combo_ok(HP_GUIDE | HP_A) || input_combo_ok(HP_A | HP_LB) || input_combo_ok(HP_START)) { bad++; puts("  FAIL input_combo_ok"); }
    /* a hand that plays, and a button that something in a bag presses over and over */
    input_played(); play_at = 0;
    for (int i = 0; i < 30; i++) { poll(i & 1 ? 0 : HP_X); }
    if (input_played()) { bad++; puts("  FAIL one button is no hand"); }
    for (int i = 0; i < 30; i++) { static const uint32_t b[] = { HP_A, HP_X, HP_LEFT, HP_RIGHT, HP_RB }; poll(i & 1 ? 0 : b[i / 2 % 5]); }
    if (!input_played() || input_played()) { bad++; puts("  FAIL a hand"); }
    if (!input_combo_has(HP_BACK | HP_START) || input_combo_has(HP_BACK | HP_UP)) { bad++; puts("  FAIL input_combo_has"); }
    while (hid_n) hid_drop(0);
    CloseHandle(srv[0]);
    DestroyWindow(owner);
    owner = NULL;
}

int main(void)
{
    combos();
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
