/* between autotdp_sim.c (the machine, the game) and sim_fps.c (the real fps.c) */
#ifndef PH_SIM_H
#define PH_SIM_H
#include "phawx.h"
#include <stdlib.h>

typedef struct { DWORD pid; double start, ft, cpu, gpu; } sim_frame;    /* ms */
#define SIM_FRAMES 4096
extern sim_frame sim_frames[SIM_FRAMES];
extern uint32_t sim_nframes;

/* covers its screen (1920x1200), in a window, maximized with a title bar; without a frame: 1920x1080 in the middle,
   one line short, maximized above the taskbar; with a frame: 1920x1080 */
enum { SIM_FULL, SIM_WINDOW, SIM_ZOOMED, SIM_BARS, SIM_LINE, SIM_WORK, SIM_WIDE };
enum { APP_GAME, APP_BROWSER, APP_OTHER, SIM_APPS };
typedef struct { DWORD pid; const wchar_t *exe; int kind; } sim_app;
extern sim_app sim_apps[SIM_APPS];
extern int sim_front;               /* the program in front */

void simfps_init(void);
void simfps_run(void);
int  simfps_take(HANDLE h);         /* wait for one of fps.c's events: 1 if it was set */
extern int simfps_wakes;            /* times its worker woke */
#endif
