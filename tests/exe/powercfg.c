/* fake powercfg.exe: what the Sleep page asks of it. Requests come from C:\hw\req.txt (see powrprof.c), overrides go into the
 * registry as Windows' own does it ("overno 1": it says yes and does nothing), /sleepstudy writes a page ("nostudy 1": none) */
#include "hw.h"
#include <string.h>
static int flag(const char *k) { unsigned long long v = 0; st_get(k, &v); return v != 0; }
int main(int c, char **v)
{
    char l[400] = "";
    for (int i = 1; i < c; i++) { strcat(l, " "); strcat(l, v[i]); }
    hlog("POWERCFG%s", l);
#define IS(s) (c > 1 && !strcmp(v[1], s))
    if (IS("/requests")) {
        static const char *const part[] = {"DISPLAY", "SYSTEM", "AWAYMODE", "EXECUTION", "PERFBOOST", "ACTIVELOCKSCREEN"};
        for (int p = 0; p < 6; p++) {
            FILE *f = fopen("C:\\hw\\req.txt", "r");
            char k, n[200];
            int b, any = 0;
            printf("%s:\n", part[p]);
            while (f && fscanf(f, " %c %d %199[^\r\n]", &k, &b, n) == 3) {
                if (p > 3 || !(b >> p & 1)) continue;
                any = 1;
                if (k == 'D') printf("[DRIVER] %s (HDAUDIO\\FUNC_01&VEN_10EC\\4&2)\nAn audio stream is currently in use.\n", n);
                else if (k == 'S') printf("[SERVICE] \\Device\\HarddiskVolume3\\Windows\\System32\\svchost.exe (%s)\n", n);
                else printf("[PROCESS] \\Device\\HarddiskVolume3\\%s\n", n);
            }
            if (f) fclose(f);
            printf(any ? "\n" : "None.\n\n");
        }
        return 0;
    }
    if (IS("/requestsoverride") && c >= 4) {
        char key[200];
        DWORD m = 0;
        HKEY h;
        for (int i = 4; i < c; i++) m |= !strcmp(v[i], "display") ? 1 : !strcmp(v[i], "system") ? 2 : !strcmp(v[i], "awaymode") ? 4 : 256;
        if (m & 256) return 1;                      /* Microsoft documents these three only */
        if (flag("overno")) m = 0;
        sprintf(key, "SYSTEM\\CurrentControlSet\\Control\\Power\\PowerRequestOverride\\%c%s", v[2][0] - 32, v[2] + 1);
        if (RegCreateKeyA(HKEY_LOCAL_MACHINE, key, &h)) return 1;
        if (m) RegSetValueExA(h, v[3], 0, REG_DWORD, (BYTE *)&m, 4);
        else RegDeleteValueA(h, v[3]);
        return 0;
    }
    if (IS("/hibernate") && flag("hiberno")) return 1;        /* "hiberno 1": a policy forbids any change */
    if (IS("/hibernate") && c > 3 && !strcmp(v[2], "/type")) { st_set("reduced", !strcmp(v[3], "reduced")); return 0; }
    if (IS("/hibernate") && c > 2) { st_set("nohiber", !strcmp(v[2], "off")); return 0; }
    if (IS("/sleepstudy") && !flag("nostudy")) {
        FILE *f = fopen(v[c - 1], "w");
        if (!f) return 1;
        fputs("<html>study</html>", f);
        fclose(f);
        return 0;
    }
    return 1;
}
