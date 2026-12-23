#ifndef PHAWX_SLEEP_H
#define PHAWX_SLEEP_H
/* The Sleep page: sleep.c has its rows and the thread that does what is slow, sleepfacts.c reads
   Windows' log, requests.c who keeps the PC awake, wake.c what may wake it. */

/* where the rows of the page stand; the ones of winpower.c and tweaks.c are placed by hand between them */
enum { SO_LAST = 1, SO_FIX = 10, SO_WHILE = 20, SO_BAG = 30, SO_WAKE = 40, SO_DEVS = 45, SO_ASK = 50, SO_ASKERS = 53, SO_MORE = 54,
       SO_OTHER = 60 };

/* ---------- sleepfacts.c: no Windows call in it (tests/sleep_test.c) ---------- */
#define SF_WAKES 12
typedef struct sf_nap {
    int64_t end;            /* seconds since 1970, 0 = there was none */
    int64_t secs;
    int     used;           /* of the battery, in tenths of a percent; -1 = not known */
    int     mw;             /* what that comes to; -1 */
    int     deep;           /* of the time in the deepest state, in tenths of a percent; -1 */
    int     ac;             /* plugged in when it ended */
    int     reason;         /* what ended it, Windows' number; -1 */
    int     net;            /* 1 = the network was off, 0 = it was not, -1 = not told */
    int     hib;            /* it hibernated then */
    wchar_t by[48];         /* the old kind of sleep: what woke it, by name */
} sf_nap;
typedef struct sf_facts {
    sf_nap last, worst;     /* of the week; worst: on battery and long enough to tell */
    int    n;
    struct { int reason, times; } woke[SF_WAKES];   /* what woke it by itself or by a device */
    /* while reading */
    sf_nap cur;
    int64_t hib_at;
    int    left, full, open;
} sf_facts;
#define SF_SHORT 300        /* a sleep shorter than this is none, unless there is no other */
#define SF_TELL  1800       /* no verdict on less than half an hour */
int     sf_num(const wchar_t *xml, const wchar_t *field, uint64_t *v);  /* a number or true / false out of an event, by its name */
int     sf_str(const wchar_t *xml, const wchar_t *field, wchar_t *b, int n);
int64_t sf_time(const wchar_t *iso);                    /* seconds since 1970, 0 = no date */
int     sf_event(sf_facts *f, const wchar_t *xml);      /* the next older event of the log */
int     sf_tone(const sf_nap *p);                       /* TONE_*; DIM where nothing can be told */
void    sf_len(int64_t secs, wchar_t *b, int n);
void    sf_text(const sf_nap *p, wchar_t *b, int n);    /* "7 h 12 min, 9% used, 0.9 W" */
void    sf_reason(int reason, wchar_t *b, int n);
int     sf_kind(int reason);                            /* SK_* */
enum { SK_USER, SK_POINTER, SK_KEYS, SK_PAD, SK_NET, SK_OTHER };  /* the user or the charger; a device; anything else */

/* ---------- requests.c ---------- */
enum { RQ_DRIVER, RQ_PROCESS, RQ_SERVICE };             /* as Windows counts them */
enum { RQ_SCREEN = 1, RQ_SYSTEM = 2, RQ_AWAY = 4, RQ_RUN = 8 };     /* what is asked for; the bits of an override too */
#define RQ_NAME 120
typedef struct rq_ask {
    uint8_t type, bits;
    uint32_t pid, tag;
    wchar_t name[RQ_NAME];
} rq_ask;
#define RQ_LEGACY L"Legacy Kernel Caller"
/* none of these three calls Windows */
int  rq_list(const uint8_t *b, size_t len, rq_ask *out, int max);       /* the kernel's list; how many ask, -1 = not a layout that is known */
int  rq_words(const wchar_t *text, rq_ask *out, int max);               /* what powercfg /requests prints; -1 = not understood */
int  rq_junk(int type, const wchar_t *name, DWORD mask);                /* an entry as the scripts for handhelds write them */

int   rq_now(rq_ask *out, int max, int slow);           /* who asks now, -1 = Windows does not say; slow: powercfg may be run */
int   rq_state(void);                                   /* the bits that count now, -1 */
DWORD rq_mask(int type, const wchar_t *name);           /* the override Windows has for it, 0 = none */
int   rq_block(int type, const wchar_t *name, int block);   /* 1 = block, 0 = none, also where somebody else did, -1 = as it was, -2 = the same without Windows' tool; returns 0 = Windows has it */
int   rq_ours(int type, const wchar_t *name);
void  rq_end(int crashed);                              /* all of ours as they were */
int   rq_each(int (*got)(void *ctx, int type, const wchar_t *name, DWORD mask), void *ctx);  /* every override there is */
int   rq_clean(void);                                   /* the scripts' entries into the journal and out of Windows; how many */
int   rq_clean_back(void);
int   rq_cleaned(void);                                 /* how many are in the journal */
enum { RG_NONE, RG_AUDIO, RG_NET, RG_BLUETOOTH, RG_INPUT, RG_OTHER, RG_SERVICES, RG_PROGRAMS, RG_N };
int   rq_group(int group, rq_ask *out, int max);        /* what there is of it on this PC, sorted; may be more than max */
extern volatile LONG rq_quit;                           /* rq_run waits no longer */
int   rq_run(const wchar_t *args, char *out, int n, DWORD ms);  /* powercfg.exe; its exit code, -1 = it did not run or not end */

/* ---------- wake.c ---------- */
#define WK_DEVS 32
enum { DC_OTHER, DC_POINTER, DC_KEYS, DC_PAD, DC_USB, DC_NET, DC_FINGER };
typedef struct wk_dev {
    wchar_t name[RQ_NAME];
    uint8_t armed, ours, stuck, cls, picked;  /* may wake it; Phawx ON changed that; it did not take a change; DC_*; the user chose */
} wk_dev;
int  wake_devices(wk_dev *out, int max);                /* slow */
void wake_pick(const wchar_t *name, int may);           /* the user's choice for one */
void wake_sync(void);                                   /* devices that came later, or armed themselves again */
void wake_fix(int on);                                  /* Fix standby drain is on: it stands in for rows at Default */
void wake_forget(void);
int  wake_late(void);                                   /* the screen came on after a while and nothing told of waking up */

/* ---------- sleep.c ---------- */
void sleep_init(void);
void sleep_stop(void);
void sleep_event(int what);                             /* PBT_*, main thread */
void sleep_news(int what);                              /* any thread: the main one looks (WM_PH_SLEEP) */
enum { SN_PAGE, SN_SCREEN };
void sleep_work(int job);                               /* SJ_* */
enum { SJ_LOG = 1, SJ_LIST = 2, SJ_DEVS = 4, SJ_REPORT = 8, SJ_HIBER = 16, SJ_NOHIBER = 32, SJ_WIFI = 64, SJ_NOWIFI = 128, SJ_CLEAN = 256,
       SJ_UNCLEAN = 512, SJ_SYNC = 1024, SJ_REQS = 2048 };
#endif
