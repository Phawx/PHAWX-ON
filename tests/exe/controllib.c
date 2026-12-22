/* fake ControlLib.dll (IGCL): an Intel GPU with the built-in screen and a socket where "two 1" plugs another one in.
 * Only its screens: what gpu/intel_display.c calls. The structs follow its layout. */
#include "hw.h"
#include <stdint.h>
#define X __declspec(dllexport)
static int g(const char *k, int d)
{
    unsigned long long v;
    return st_get(k, &v) ? (int)v : d;
}
static int on(void *o) { return o == (void *)1 || (o == (void *)2 && g("two", 0)); }
static char *key(void *o, const char *k)
{
    static char b[32];
    sprintf(b, "igcl%d_%s", (int)(intptr_t)o, k);
    return b;
}
X int ctlInit(void *a, void **api)
{
    *api = (void *)1;
    return 0;
}
X int ctlClose(void *api) { return 0; }
X int ctlEnumerateDevices(void *api, uint32_t *n, void **d)
{
    if (d) d[0] = (void *)7;
    *n = 1;
    return 0;
}
typedef struct {
    uint32_t size;
    uint8_t ver;
    void *id;
    uint32_t idn, type, sub;
    uint64_t drv, fw[3];
    uint32_t ven, dev, rev, eu, ss, sl;
    char name[100];
    uint32_t flags;
} dprops;
X int ctlGetDeviceProperties(void *d, dprops *p)
{
    p->type = 1;
    p->ven = 0x8086;
    p->dev = 0x7d55;
    p->flags = 1;
    strcpy(p->name, "Fake Arc Graphics");
    return 0;
}
X int ctlEnumerateDisplayOutputs(void *d, uint32_t *n, void **o)
{
    if (o)
        for (int i = 0; i < 2; i++) o[i] = (void *)(intptr_t)(i + 1);
    *n = 2;
    return 0;
}
X int ctlGetDisplayProperties(void *o, uint8_t *p)
{
    *(uint32_t *)(p + 8) = (uint32_t)(intptr_t)o;
    *(uint32_t *)(p + 0x30) = on(o);
    *(uint32_t *)(p + 0x58) = 1920;
    *(uint32_t *)(p + 0x5c) = 1080;
    return 0;
}
typedef struct {
    uint32_t size;
    uint8_t ver;
    uint32_t types;
} caps;
X int ctlGetSupportedScalingCapability(void *o, caps *c)
{
    c->types = 15;
    return on(o) ? 0 : 0x40000001;
}
typedef struct {
    uint32_t size;
    uint8_t ver, enable;
    uint32_t type, x, y;
    uint8_t modeset;
    uint32_t pref;
} scaling;
X int ctlGetCurrentScaling(void *o, scaling *s)
{
    s->enable = 1;
    s->type = g(key(o, "fit"), 1);
    return 0;
}
X int ctlSetCurrentScaling(void *o, scaling *s)
{
    st_set(key(o, "fit"), s->type);
    hlog("IGCL %d scaling %u", (int)(intptr_t)o, s->type);
    return 0;
}
X int ctlGetSupportedRetroScalingCapability(void *d, caps *c)
{
    c->types = 3;
    return 0;
}
typedef struct {
    uint32_t size;
    uint8_t ver, get, enable;
    uint32_t type;
} retro;
X int ctlGetSetRetroScaling(void *d, retro *r)
{
    if (r->get) {
        r->enable = g("igcl_retro", 0) != 0;
        r->type = g("igcl_retro", 1);
        return 0;
    }
    st_set("igcl_retro", r->enable ? r->type : 0);
    hlog("IGCL flash");
    return 0;
}
typedef struct {
    uint32_t size;
    uint8_t ver;
    uint32_t op, n;
    uint32_t *l;
} modes;
X int ctlGetSetCustomMode(void *o, modes *m)
{
    int w = g(key(o, "mode"), 0);
    if (m->op == 0) {
        if (m->l && w) {
            m->l[0] = w >> 16;
            m->l[1] = w & 0xffff;
        }
        m->n = w != 0;
        return 0;
    }
    st_set(key(o, "mode"), m->op == 1 ? m->l[0] << 16 | m->l[1] : 0);
    hlog("IGCL %d mode %s %ux%u", (int)(intptr_t)o, m->op == 1 ? "add" : "remove", m->l[0], m->l[1]);
    return 0;
}
