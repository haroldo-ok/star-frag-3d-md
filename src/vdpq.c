/* vdpq.c - every VRAM/CRAM write during play goes through this job ring and
 * is done by DMA in the VBlank interrupt, with a byte budget per VBlank.
 * A FLIP job switches plane A to the other view bank and uploads the matching
 * sprite table, so a frame appears only after all of its tiles have landed.
 * The interrupt also latches both pads. */
#include "game.h"

#define NJOBS 96
#define BUDGET 4800
enum { J_VRAM, J_CRAM, J_FLIP };

typedef struct {
    const u8 *src;
    u16 dst;
    u16 len;          /* bytes */
    u8 type, arg;
} Job;

static Job jobs[NJOBS];
static volatile u8 jhead, jtail;
volatile u16 vbl_count;
volatile u16 flips_done;
volatile u8 pad_held[2], pad_press[2];
volatile u8 vq_halt;
volatile u8 pad_grp[2];
volatile s16 mouse_dx, mouse_dy;
u8 mouse_port;
static u16 joy_prev[2];
static s16 mouse_px, mouse_py;

static u8 map_pad(u16 j)
{
    u8 k = 0;
    if (j & BUTTON_UP) k |= K_UP;
    if (j & BUTTON_DOWN) k |= K_DOWN;
    if (j & BUTTON_LEFT) k |= K_LEFT;
    if (j & BUTTON_RIGHT) k |= K_RIGHT;
    if (j & BUTTON_B) k |= K_FIRE;
    if (j & BUTTON_A) k |= K_STRAFE;
    if (j & BUTTON_C) k |= K_NEXT;
    if (j & BUTTON_START) k |= K_START;
    return k;
}

static void vint(void)
{
    s16 budget = BUDGET;
    u8 p;
    vbl_count++;
    while (!vq_halt && jhead != jtail && budget > 0) {
        Job *j = &jobs[jhead];
        if (j->type == J_FLIP) {
            VDP_setBGAAddress(j->arg ? PLANEA1_ADDR : PLANEA0_ADDR);
            DMA_doDma(DMA_VRAM, (void *)j->src, SAT_ADDR, 80 * 4, 2);
            budget -= 640;
            flips_done++;
            jhead = (jhead + 1) % NJOBS;
            continue;
        }
        {
            u16 n = j->len;
            if ((s16)n > budget) n = budget & ~1;
            if (j->type == J_VRAM) DMA_doDma(DMA_VRAM, (void *)j->src, j->dst, n >> 1, 2);
            else DMA_doDma(DMA_CRAM, (void *)j->src, j->dst, n >> 1, 2);
            budget -= n;
            if (n == j->len) jhead = (jhead + 1) % NJOBS;
            else { j->src += n; j->dst += n; j->len -= n; }
        }
    }
    JOY_update();
    for (p = 0; p < 2; p++) {
        u16 v = JOY_readJoypad(p ? JOY_2 : JOY_1);
        u8 k;
        if (mouse_port == p + 1) {
            /* Sega Mouse: left = fire, right = next weapon, middle = strafe;
               it always steers player 1 (a pad in the other port can move) */
            s16 mx = JOY_readJoypadX(p ? JOY_2 : JOY_1), my = JOY_readJoypadY(p ? JOY_2 : JOY_1);
            mouse_dx += mx - mouse_px; mouse_dy += my - mouse_py;
            mouse_px = mx; mouse_py = my;
            k = 0;
            if (v & BUTTON_LMB) k |= K_FIRE;
            if (v & BUTTON_RMB) k |= K_NEXT;
            if (v & BUTTON_MMB) k |= K_STRAFE;
            if (v & BUTTON_START) k |= K_START;
            pad_press[0] |= k & ~pad_held[0];
            pad_held[0] = k | (p ? pad_held[0] & ~(K_FIRE | K_NEXT | K_STRAFE | K_START) : 0);
            joy_prev[p] = v;
            continue;
        }
        k = map_pad(v);
        if (mouse_port == 2 - p && p == 0) k |= pad_held[0] & (K_FIRE | K_NEXT | K_STRAFE);
        pad_press[p] |= k & ~map_pad(joy_prev[p]);
        {
            u16 nw = v & ~joy_prev[p];
            if (nw & BUTTON_X) pad_grp[p] |= 1;
            if (nw & BUTTON_Y) pad_grp[p] |= 2;
            if (nw & BUTTON_Z) pad_grp[p] |= 4;
        }
        pad_held[p] = k;
        joy_prev[p] = v;
    }
}

static void push(const void *src, u16 dst, u16 len, u8 type, u8 arg)
{
    u8 nt;
    for (;;) {
        nt = (jtail + 1) % NJOBS;
        if (nt != jhead) break;     /* ring full: wait for the VBlank to drain it */
    }
    jobs[jtail].src = src;
    jobs[jtail].dst = dst;
    jobs[jtail].len = len;
    jobs[jtail].type = type;
    jobs[jtail].arg = arg;
    jtail = nt;
}

void vq_vram(const void *src, u16 dst, u16 bytes) { if (bytes) push(src, dst, bytes, J_VRAM, 0); }
void vq_cram(const u16 *src, u16 index, u16 count) { push(src, index * 2, count * 2, J_CRAM, 0); }
void vq_flip(u8 bank, const void *sat) { push(sat, 0, 0, J_FLIP, bank); }
u16 vq_pending(void) { return (u8)(jtail - jhead + NJOBS) % NJOBS; }
void vq_wait_empty(void) { while (jhead != jtail) ; }
void vq_sync(void) { u16 v = vbl_count; while (v == vbl_count) ; }

void vq_init(void)
{
    jhead = jtail = 0;
    {
        u8 port;
        mouse_port = 0;
        for (port = 0; port < 2; port++)
            if (JOY_getPortType(port ? PORT_2 : PORT_1) == PORT_TYPE_MOUSE) {
                JOY_setSupport(port ? PORT_2 : PORT_1, JOY_SUPPORT_MOUSE);
                mouse_port = port + 1;
                break;
            }
    }
    SYS_setVIntCallback(vint);
    VDP_setScreenWidth320();
    VDP_setPlaneSize(64, 32, FALSE);
    VDP_setBGAAddress(PLANEA0_ADDR);
    VDP_setBGBAddress(PLANEB_ADDR);
    VDP_setWindowAddress(WINDOW_ADDR);
    VDP_setHScrollTableAddress(HSCROLL_ADDR);
    VDP_setSpriteListAddress(SAT_ADDR);
    VDP_setScrollingMode(HSCROLL_PLANE, VSCROLL_PLANE);
    VDP_setWindowHPos(FALSE, 0);
    VDP_setWindowVPos(FALSE, 0);
}
