/* shared "hardware" state: C:\hw\state.txt, one "key value" per line; every write is logged in C:\hw\log.txt */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SEEN_MAX 24000
static HANDLE mx;
static void lk(void)
{
    if (!mx) mx = CreateMutexA(NULL, FALSE, "hw_state_mx");
    WaitForSingleObject(mx, 2000);
}
static void ul(void) { ReleaseMutex(mx); }
static int st_get(const char *k, unsigned long long *v)
{
    int ok = 0;
    char line[256], kk[128];
    unsigned long long x;
    lk();
    FILE *f = fopen("C:\\hw\\state.txt", "r");
    if (f) {
        while (fgets(line, 256, f))
            if (sscanf(line, "%127s %llx", kk, &x) == 2 && !strcmp(kk, k)) {
                *v = x;
                ok = 1;
            }
        fclose(f);
    }
    ul();
    return ok;
}
static void hlog(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    lk();
    FILE *f = fopen("C:\\hw\\log.txt", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "%02d:%02d:%02d.%03d pid%lu ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                GetCurrentProcessId());
        vfprintf(f, fmt, a);
        fputc('\n', f);
        fclose(f);
    }
    ul();
    va_end(a);
}
static void st_put(const char *k, unsigned long long v, int keep)
{
    static char buf[65536];
    char line[256], kk[128];
    unsigned long long x;
    int n = 0;
    lk();
    buf[0] = 0;
    FILE *f = fopen("C:\\hw\\state.txt", "r");
    if (f) {
        while (fgets(line, 256, f))
            if (sscanf(line, "%127s %llx", kk, &x) == 2 && strcmp(kk, k)) n += sprintf(buf + n, "%s %llx\n", kk, x);
        fclose(f);
    }
    if (keep) n += sprintf(buf + n, "%s %llx\n", k, v);
    f = fopen("C:\\hw\\state.txt", "w");
    if (f) {
        fwrite(buf, 1, n, f);
        fclose(f);
    }
    ul();
}
static void st_set(const char *k, unsigned long long v) { st_put(k, v, 1); }
