/* render.c - ray-cast views drawn into a RAM copy of their tiles.
 *
 * Split screen: two 152 x 128 views of 76 rays.  Single player (vmode 1): one
 * 304 x 128 view of 152 rays.  Both use 38 tile columns, so buffers, VRAM banks
 * and uploads are identical; only the plane A map and the ray tables differ.
 *
 * Only the top half (64 rows) of each view is drawn: wall textures are
 * symmetric about the horizon, so plane A shows the bottom half with the same
 * tiles V-flipped.  Sky and floor pixels are colour 0 and let plane B's
 * gradient show through.  Each view is 76 rays, 2 px wide; a ray is one byte per
 * row in a column-major tile buffer (stride 4).  Walls are drawn by compiled
 * scalers (src/gen/scalers.s).
 *
 * There are two RAM buffers matching two VRAM banks.  A frame is drawn into
 * buffer b, its changed tile columns are uploaded to bank b, then a FLIP job
 * points plane A at bank b.  Per buffer we remember what each ray holds, so an
 * unchanged ray costs nothing and only changed columns are uploaded.
 */
#include "game.h"

#define COLBYTES 256
#define NCOLS    (2 * VIEW_TC)
#define BUFBYTES (NCOLS * COLBYTES)

static u8 vbuf0[BUFBYTES] __attribute__((aligned(4)));
static u8 vbuf1[BUFBYTES] __attribute__((aligned(4)));
u8 *viewbuf[2] = { vbuf0, vbuf1 };
u8 cur_buf;
u16 zbuf[NRAYS1];
u8 vmode;
u16 view_a[2];                    /* view angle incl. camera shake (sprites use it too) */

/* per buffer, per global ray (view * 76 + ray, or the single view's ray) */
static u16 sig[2][NRAYS1];        /* hh | u << 8 */
static u8 stex[2][NRAYS1];
static u8 ptop[2][NRAYS1];        /* first wall row drawn (64 = none) */

/* cast results per view */
typedef struct {
    u8 hh[NRAYS1], u[NRAYS1], tex[NRAYS1];
    u8 nr;                /* rays in this view */
    u16 cell[NRAYS1];     /* cell | side << 15 */
    u16 hc[NRAYS1];       /* hit position along the wall line (8.8 world) */
    u16 *z;               /* zbuf row */
    const s16 *ro;        /* ray angle offsets */
    const u16 *rc;        /* ray cosines (fish-eye correction) */
    u16 px, py, a;
} RayBuf;
static RayBuf rays[2];
static u16 cam_x[2], cam_y[2], cam_a[2];
static u8 cam_ok[2];
static const u8 * const *texp;
static const u16 * const *ptexp;
extern const u16 * const * const lvl_ptex[];

extern const void * const sc_tab[256], * const sw_tab[256];

void render_invalidate(void)
{
    u8 b, i;
    for (b = 0; b < 2; b++)
        for (i = 0; i < NRAYS1; i++) { sig[b][i] = 0xFFFF; stex[b][i] = 0xFF; }
    cam_ok[0] = cam_ok[1] = 0;
}

void render_init(u8 lvl)
{
    u8 b, i;
    texp = (const u8 * const *)lvl_tex[lvl];
    ptexp = (const u16 * const *)lvl_ptex[lvl];
    memset(vbuf0, 0, BUFBYTES);
    memset(vbuf1, 0, BUFBYTES);
    for (b = 0; b < 2; b++)
        for (i = 0; i < NRAYS1; i++) ptop[b][i] = 64;
    for (b = 0; b < 2; b++) {
        rays[b].nr = vmode ? NRAYS1 : NRAYS;
        rays[b].ro = vmode ? rayoff1 : rayoff;
        rays[b].rc = vmode ? raycos1 : raycos;
        rays[b].z = zbuf + b * NRAYS;
    }
    render_invalidate();
    cur_buf = 0;
}

static inline s32 muls16(s16 a, s16 b)
{
    s32 r = a;
    __asm__("muls.w %1,%0" : "+d"(r) : "dm"(b) : "cc");
    return r;
}
static inline u32 mulu16(u16 a, u16 b)
{
    u32 r = a;
    __asm__("mulu.w %1,%0" : "+d"(r) : "dm"(b) : "cc");
    return r;
}

/* one ray: fills hh, u, tex, cell, hc and z for ray i of R */
static void cast_ray(RayBuf *R, u8 i)
{
    u16 ang = (R->a + R->ro[i]) & 1023;
    u16 px = R->px, py = R->py;
    s16 ca = sin14[(ang + 256) & 1023], sa = sin14[ang];
    u16 ddx = ddtab[ang], ddy = ddtab[(ang - 256) & 1023];
    u16 fx = px & 255, fy = py & 255;
    u16 sdx, sdy, dist, hc;
    s16 sx, sy;
    u16 cell = ((py >> 8) << 5) | (px >> 8);
    u8 side, m, u;
    if (ca >= 0) { sx = 1; sdx = mulu16(256 - fx, ddx) >> 8; }
    else { sx = -1; sdx = mulu16(fx, ddx) >> 8; }
    if (sa >= 0) { sy = 32; sdy = mulu16(256 - fy, ddy) >> 8; }
    else { sy = -32; sdy = mulu16(fy, ddy) >> 8; }
    {
        /* DDA in 68000 assembly: ~44 cycles per cell crossed (map borders are
           always walls, so the cell index never leaves 0..1023).  On exit sdx
           holds the distance and ddx the side (0 = x face, 1 = y face). */
        u16 r_ddx = ddx;
        __asm__ volatile(
            "1:  cmp.w   %[sdy],%[sdx]\n"
            "    bcc.s   2f\n"
            "    add.w   %[ddx],%[sdx]\n"
            "    add.w   %[sx],%[cell]\n"
            "    tst.b   0(%[map],%[cell].w)\n"
            "    beq.s   1b\n"
            "    sub.w   %[ddx],%[sdx]\n"
            "    moveq   #0,%[ddx]\n"
            "    bra.s   3f\n"
            "2:  add.w   %[ddy],%[sdy]\n"
            "    add.w   %[sy],%[cell]\n"
            "    tst.b   0(%[map],%[cell].w)\n"
            "    beq.s   1b\n"
            "    sub.w   %[ddy],%[sdy]\n"
            "    move.w  %[sdy],%[sdx]\n"
            "    moveq   #1,%[ddx]\n"
            "3:\n"
            : [cell] "+d"(cell), [sdx] "+d"(sdx), [sdy] "+d"(sdy), [ddx] "+d"(r_ddx)
            : [ddy] "d"(ddy), [sx] "d"(sx), [sy] "d"(sy), [map] "a"(map)
            : "cc");
        dist = sdx; side = (u8)r_ddx;
        m = map[cell];
    }
    {
        u16 perp = mulu16(dist, R->rc[i]) >> 8;
        u16 k = perp >> 2;
        if (k > 2047) k = 2047;
        R->hh[i] = hhtab[k];
        R->z[i] = perp;
        if (side == 0) {
            hc = py + (s16)(muls16((s16)dist, sa) >> 14);
            u = (hc & 255) >> 2;
            if (ca < 0) u = 63 - u;
        } else {
            hc = px + (s16)(muls16((s16)dist, ca) >> 14);
            u = (hc & 255) >> 2;
            if (sa > 0) u = 63 - u;
        }
        R->hc[i] = hc;
        R->u[i] = u;
        R->tex[i] = (m << 1) | side;
        R->cell[i] = cell | ((u16)side << 15);
    }
}

/* can rays a..b be interpolated?  Both must hit the same straight wall line
   (same side, same x or y), every cell between them on that line must be the
   same wall, and every cell in front of it (viewer side) must be empty. */
static u8 same_face(RayBuf *R, u8 a, u8 b)
{
    u16 ca = R->cell[a], cb = R->cell[b];
    u8 side, m, k0, k1, k;
    u16 c;
    s16 step, front;
    if (ca == cb) return 1;
    if (R->tex[a] != R->tex[b] || ((ca ^ cb) & 0x8000)) return 0;
    side = ca >> 15;
    ca &= 1023; cb &= 1023;
    m = map[ca];
    if (side == 0) {
        u8 x = ca & 31;
        if (x != (cb & 31)) return 0;
        k0 = ca >> 5; k1 = cb >> 5;
        step = 32;
        front = (R->px >> 8) < x ? -1 : 1;
    } else {
        u8 y = ca >> 5;
        if (y != (cb >> 5)) return 0;
        k0 = ca & 31; k1 = cb & 31;
        step = 1;
        front = (R->py >> 8) < y ? -32 : 32;
    }
    if (k0 > k1) { u8 t = k0; k0 = k1; k1 = t; c = cb; } else c = ca;
    for (k = k0; k <= k1; k++, c += step)
        if (map[c] != m || map[(c + front) & 1023]) return 0;
    return 1;
}

/* rays a < k < b lie on one flat face: hh (exactly linear on screen for a
   flat wall), hit position and depth are interpolated; b - a is 2, 4 or 8 */
static void interp(RayBuf *R, u8 a, u8 b)
{
    u8 n = b - a, sh = n == 8 ? 3 : n == 4 ? 2 : 1, k;
    s16 h0 = R->hh[a], dh = (s16)R->hh[b] - h0;
    u16 c0 = R->hc[a];
    s16 dc = (s16)(R->hc[b] - c0);
    u16 *z = R->z;
    u16 z0 = z[a];
    s16 dz = (s16)(z[b] - z0);
    u8 t = R->tex[a];
    u16 cell = R->cell[a];
    u8 side = cell >> 15, fl = R->u[a] != ((c0 & 255) >> 2);
    s16 ah = 1 << (sh - 1), ac = 0, az = 0;
    for (k = a + 1; k < b; k++) {
        u16 hc;
        u8 u;
        ah += dh; ac += dc; az += dz;
        hc = c0 + (ac >> sh);
        u = (hc & 255) >> 2;
        R->hh[k] = h0 + (ah >> sh);
        R->u[k] = fl ? 63 - u : u;
        z[k] = z0 + (az >> sh);
        R->tex[k] = t;
        R->cell[k] = side ? (cell & 0xFFE0) | (hc >> 8) : (cell & 0x801F) | ((hc >> 8) << 5);
    }
}

u8 lowdet;                         /* 4-px columns: half the rays */

/* cast the middle of [a, b] unless both ends lie on one face */
static void span(RayBuf *R, u8 a, u8 b, u8 minstep)
{
    u8 m;
    if (b - a <= minstep) return;
    if (same_face(R, a, b)) { interp(R, a, b); return; }
    m = (a + b) >> 1;
    cast_ray(R, m);
    span(R, a, m, minstep);
    span(R, m, b, minstep);
}

static void cast_view(u8 v)
{
    RayBuf *R = &rays[v];
    u8 step = lowdet ? 8 : 4, ms = lowdet ? 2 : 1;
    u8 i, last = (R->nr - 1) / step * step;
    R->px = pl[v].x; R->py = pl[v].y; R->a = view_a[v];
    /* every 4th (8th) ray; a span whose ends hit the same flat face is
       interpolated, otherwise its middle ray is cast and each half checked */
    for (i = 0; i <= last; i += step) cast_ray(R, i);
    for (i = 0; i < last; i += step) span(R, i, i + step, ms);
    for (i = last + 1; i < R->nr; i++)
        if (!lowdet || !(i & 1)) cast_ray(R, i);
    if (lowdet)
        for (i = 1; i < R->nr; i += 2) {
            R->hh[i] = R->hh[i - 1]; R->u[i] = R->u[i - 1]; R->tex[i] = R->tex[i - 1];
            R->cell[i] = R->cell[i - 1]; R->z[i] = R->z[i - 1];
        }
}

/* distance (8.8) to the wall straight ahead from (x, y) facing a */
u16 wall_dist(u16 x, u16 y, u16 a)
{
    static const s16 off0[1] = { 0 };
    static const u16 cos0[1] = { 256 };
    static u16 z0[1];
    static RayBuf T;
    T.ro = off0; T.rc = cos0; T.z = z0; T.nr = 1;
    T.px = x; T.py = y; T.a = a;
    cast_ray(&T, 0);
    return z0[0];
}

static inline void run_scaler(const void *fn, const u8 *src, u8 *dst)
{
    register const u8 *a0 __asm__("a0") = src;
    register u8 *a1 __asm__("a1") = dst;
    register const void *a2 __asm__("a2") = fn;
    __asm__ volatile("jsr (%2)" : "+a"(a0), "+a"(a1) : "a"(a2) : "d0", "cc", "memory");
}

/* draws both views into buffer cur_buf and queues the changed columns; returns
   the number of columns uploaded */

u8 render_views(void)
{
    u8 b = cur_buf, v, i, ncol = 0, nv = vmode ? 1 : 2;
    u8 *buf = viewbuf[b];
    u8 dirty[NCOLS];
    memset(dirty, 0, sizeof(dirty));
    for (v = 0; v < nv; v++) {
        Player *P = &pl[v];
        RayBuf *R = &rays[v];
        u16 a = P->a;
        if (shake[v] && !P->dead) {
            s16 j = (shake[v] + 1) >> 1;
            a = (a + ((frame_no & 1) ? j : -j)) & 1023;
        }
        view_a[v] = a;
        if (!cam_ok[v] || cam_x[v] != P->x || cam_y[v] != P->y || cam_a[v] != a) {
            u32 t0 = prof_now();
            cam_x[v] = P->x; cam_y[v] = P->y; cam_a[v] = a; cam_ok[v] = 1;
            cast_view(v);
            prof[5] += prof_now() - t0;
        }
        {
            u16 g0 = v * NRAYS;
            u16 *sg = sig[b] + g0;
            u8 *st = stex[b] + g0, *pt = ptop[b] + g0;
            const u8 *rh = R->hh, *ru = R->u, *rt = R->tex;
            u8 *col = buf + v * VIEW_TC * COLBYTES;
            u8 *dc = dirty + v * VIEW_TC;
            u8 nr = R->nr;
            if (lowdet) {
                /* 4-px columns: one ray per byte pair, word writes */
                for (i = 0; i < nr; i += 2) {
                    u8 hh = rh[i], u = ru[i], t = rt[i];
                    u16 s = hh | ((u16)u << 8);
                    u8 top, old;
                    u8 *dst;
                    if (sg[i] == s && st[i] == t) continue;
                    sg[i] = s; st[i] = t;
                    dst = col + (i >> 2) * COLBYTES + (i & 3);
                    top = hh >= 64 ? 0 : 64 - hh;
                    old = pt[i];
                    if (top > old) {
                        u16 *p = (u16 *)(dst + old * 4), *e = (u16 *)(dst + top * 4);
                        do { *p = 0; p += 2; } while (p < e);
                    }
                    pt[i] = top;
                    run_scaler(sw_tab[hh], (const u8 *)(ptexp[t] + (u << 5)), dst);
                    dc[i >> 2] = 1;
                }
            } else for (i = 0; i < nr; i++) {
                u8 hh = rh[i], u = ru[i], t = rt[i];
                u16 s = hh | ((u16)u << 8);
                u8 top, old;
                u8 *dst;
                if (sg[i] == s && st[i] == t) continue;
                sg[i] = s; st[i] = t;
                dst = col + (i >> 2) * COLBYTES + (i & 3);
                top = hh >= 64 ? 0 : 64 - hh;
                old = pt[i];
                if (top > old) {
                    u8 *p = dst + old * 4, *e = dst + top * 4;
                    do { *p = 0; p += 4; } while (p < e);
                }
                pt[i] = top;
                run_scaler(sc_tab[hh], texp[t] + (u << 5), dst);
                dc[i >> 2] = 1;
            }
        }
    }
    /* queue runs of dirty columns (adjacent in RAM and VRAM) */
    {
        u16 tbase = b ? T_VIEW1 : T_VIEW0;
        u8 c = 0;
        while (c < NCOLS) {
            u8 n = 0;
            if (!dirty[c]) { c++; continue; }
            while (c + n < NCOLS && dirty[c + n]) n++;
            vq_vram(buf + c * COLBYTES, (tbase + c * 8) * 32, n * COLBYTES);
            ncol += n;
            c += n;
        }
    }
    return ncol;
}
