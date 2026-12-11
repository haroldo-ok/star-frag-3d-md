/* Star Frag 3D - Mega Drive edition.  A two-player split-screen deathmatch.
 *
 * main.c: VDP set-up, title, match setup, the frame loop, pause and results.
 */
#include "game.h"

u8 game_state;          /* 0 title, 1 menu, 2 playing, 3 results, 4 paused (for tests) */
u16 frame_no;
u16 frames_drawn;
/* profiling: scanlines spent per stage (read from a RAM dump by tests/profile.sh) */
u32 prof[8];

static u16 flips_issued;
static u8 menu_sel;
static u8 opt_skin[2] = { 0, 3 };
static u8 opt_cpu = 1;
static const u8 limits[] = { 5, 10, 15, 20, 30 };
static const u8 time_mins[] = { 0, 3, 5, 10 };
/* one Brutal Doom track per arena (D_DM08 doubles as the title theme) */
static const u8 arena_song[NARENAS] = { MUS_DM05, MUS_DM06, MUS_DM07, MUS_TITLE, MUS_DM10,
                                        MUS_DM06, MUS_DM05, MUS_DM10, MUS_TITLE, MUS_DM07 };

#define T_TITLE 600

/* ------------------------------------------------------------ helpers */
static void clear_press(void) { pad_press[0] = pad_press[1] = 0; }

static void wait_flip_slot(void)
{
    while ((u16)(flips_issued - flips_done) > 1) ;
}

static void present(void)
{
    vq_flip(cur_buf, sat_buf[cur_buf]);
    flips_issued++;
    cur_buf ^= 1;
    frame_no++;
}

static void load_common_tiles(void)
{
    VDP_fillTileData(0, 0, 1, TRUE);
    VDP_loadTileData(font_tiles, T_FONT, 128, DMA);
    VDP_loadTileData(bigdig_tiles, T_BIGDIG, 26, DMA);
    VDP_loadTileData(panel_tiles, T_PANEL, NPANEL_TILES, DMA);
    VDP_loadTileData(grad_tiles, T_GRAD, 16, DMA);
    VDP_loadTileData(arrow_tiles, T_ARROW, 16, DMA);
    VDP_loadTileData(radar_tiles, T_RADAR, 16, DMA);
    VDP_loadTileData(radar_tiles, T_RADAR + 16, 16, DMA);
    PAL_setColors(16, gen_pal, 16, DMA);
}

static void begin_setup(void)
{
    vq_wait_empty();
    vq_halt = 1;
    SYS_disableInts();
    VDP_setEnable(FALSE);
    SYS_enableInts();
    memset(sat_buf, 0, sizeof(sat_buf));
    DMA_doDma(DMA_VRAM, sat_buf[0], SAT_ADDR, 80 * 4, 2);
}

static void end_setup(void)
{
    SYS_disableInts();
    VDP_setEnable(TRUE);
    SYS_enableInts();
    vq_halt = 0;
    flips_issued = flips_done;
    cur_buf = 0;
}

static void fill_plane(u16 addr, u16 v)
{
    static u16 row[PLANE_W];
    u8 y, x;
    for (x = 0; x < PLANE_W; x++) row[x] = v;
    for (y = 0; y < 32; y++) VDP_setTileMapData(addr, row, y * PLANE_W, PLANE_W, 2, DMA);
}

/* plane B: metal panel everywhere (text screens) or around the views (game) */
static void panel_plane(u8 game)
{
    static u16 row[PLANE_W];
    u8 y, x;
    for (y = 0; y < 28; y++) {
        for (x = 0; x < PLANE_W; x++) {
            u16 t;
            if (game && y < HUD_ROW) {
                if (vmode) {
                    if (x == 0 || x == 39) t = TILE_ATTR_FULL(1, 1, 0, 0, T_PANEL + 6 + (x == 39));
                    else t = TILE_ATTR_FULL(0, 0, 0, 0, T_GRAD + y);
                } else if (x == 19 || x == 20) t = TILE_ATTR_FULL(1, 1, 0, 0, T_PANEL + 6 + (x - 19));
                else t = TILE_ATTR_FULL(0, 0, 0, 0, T_GRAD + y);
            } else {
                if (game && (x == 19 || x == 20)) t = TILE_ATTR_FULL(1, 1, 0, 0, T_PANEL + 6 + (x - 19));
                else if (y == (game ? HUD_ROW : 0)) t = TILE_ATTR_FULL(1, 1, 0, 0, T_PANEL + 2);
                else if (y == 27) t = TILE_ATTR_FULL(1, 1, 0, 0, T_PANEL + 3);
                else if (!game && (x == 0 || x == 39)) t = TILE_ATTR_FULL(1, 1, 0, 0, T_PANEL + 6 + (x == 39));
                else t = TILE_ATTR_FULL(1, 1, 0, 0, T_PANEL + ((x + y) & 1));
            }
            row[x] = t;
        }
        VDP_setTileMapData(PLANEB_ADDR, row, y * PLANE_W, PLANE_W, 2, DMA);
    }
}

/* ------------------------------------------------------------ game screen */
static void game_screen(void)
{
    static u16 row[PLANE_W];
    u8 b, y, x;
    begin_setup();
    load_common_tiles();
    VDP_fillTileData(0, T_VIEW0, 2 * 2 * VIEW_TC * 8, TRUE);
    PAL_setColors(0, &lvl_pals[level * 16], 16, DMA);
    PAL_setColors(32, &skin_pals[pl[0].skin * 16], 16, DMA);
    PAL_setColors(48, &skin_pals[pl[1].skin * 16], 16, DMA);
    VDP_setBackgroundColor(17);
    panel_plane(1);
    for (b = 0; b < 2; b++) {
        u16 base = b ? T_VIEW1 : T_VIEW0;
        u16 addr = b ? PLANEA1_ADDR : PLANEA0_ADDR;
        fill_plane(addr, 0);
        for (y = 0; y < 16; y++) {
            for (x = 0; x < PLANE_W; x++) row[x] = 0;
            for (x = 0; x < 40; x++) {
                s8 c;      /* buffer tile column (0..37) shown at screen column x */
                if (vmode) c = (x >= 1 && x <= 38) ? x - 1 : -1;
                else c = x < 19 ? x : (x >= 21 ? x - 21 + VIEW_TC : -1);
                if (c < 0) continue;
                if (y < 8) row[x] = TILE_ATTR_FULL(0, 0, 0, 0, base + c * 8 + y);
                else row[x] = TILE_ATTR_FULL(0, 0, 1, 0, base + c * 8 + 15 - y);
            }
            VDP_setTileMapData(addr, row, y * PLANE_W, PLANE_W, 2, DMA);
        }
    }
    VDP_setBGAAddress(PLANEA0_ADDR);
    render_init(level);
    sprites_init();
    end_setup();
    hud_full();
}

/* ------------------------------------------------------------ text screens */
static void text_screen(void)
{
    begin_setup();
    load_common_tiles();
    PAL_setColors(32, &skin_pals[opt_skin[0] * 16], 16, DMA);
    PAL_setColors(48, &skin_pals[opt_skin[1] * 16], 16, DMA);
    VDP_setBackgroundColor(17);
    VDP_setBGAAddress(PLANEA0_ADDR);
    fill_plane(PLANEA0_ADDR, 0);
    panel_plane(0);
    sprites_init();
    end_setup();
}

static void center(u8 y, const char *s, u8 yellow)
{
    u8 n = 0;
    while (s[n]) n++;
    print_at((40 - n) >> 1, y, s, yellow);
}

/* ------------------------------------------------------------ title */
static void title_screen(void)
{
    u16 t = 0, i;
    static u16 pal[64];
    static u16 row[PLANE_W];
    game_state = 0;
    begin_setup();
    load_common_tiles();
    VDP_loadTileData(title_tiles, T_TITLE, NTITLE_TILES, DMA);
    for (i = 0; i < 28; i++) {
        u8 x;
        for (x = 0; x < 40; x++) {
            u16 e = title_map[i * 40 + x];
            row[x] = TILE_ATTR_FULL(2 + (e >> 13), 0, 0, 0, T_TITLE + (e & 0x7FF));
        }
        for (; x < PLANE_W; x++) row[x] = 0;
        VDP_setTileMapData(PLANEB_ADDR, row, i * PLANE_W, PLANE_W, 2, DMA);
    }
    fill_plane(PLANEA0_ADDR, 0);
    VDP_setBGAAddress(PLANEA0_ADDR);
    memcpy(pal, title_pal, 64);
    PAL_setColors(32, title_pal, 32, DMA);
    VDP_setBackgroundColor(32 + 1);
    end_setup();
    center(16, "MEGA DRIVE EDITION", 1);
    center(18, "WEAPONS AND SOUNDS FROM BRUTAL DOOM", 0);
    center(24, "1 OR 2 PLAYERS - SPLIT SCREEN", 0);
    music_play(MUS_TITLE);
    clear_press();
    for (;;) {
        vq_sync();
        t++;
        if ((t & 3) == 0) {
            u8 ph = (t >> 2) % 7;
            for (i = 0; i < 7; i++) pal[16 + 9 + i] = title_pal[16 + 9 + (i + ph) % 7];
            for (i = 0; i < 4; i++) pal[5 + i] = title_pal[5 + ((i + (t >> 3)) & 3)];
            vq_cram(pal, 32, 32);
        }
        if (t == 1 || (t & 31) == 0)
            print_at(15, 21, (t & 32) ? "          " : "PRESS START", 1);
        if (t > 30 && ((pad_press[0] | pad_press[1]) & (K_START | K_FIRE | K_NEXT))) break;
        if (t > 1800) break;          /* attract: go to the menu anyway */
        clear_press();
    }
    vq_wait_empty();
    sfx(SFX_RESPAWN, 0);
}

/* ------------------------------------------------------------ match setup */
static void opt_line(u8 row, const char *label, const char *val, u8 sel)
{
    char buf[18];
    u8 i = 0;
    print_at(8, row, sel ? ">" : " ", 1);
    print_at(10, row, label, sel);
    buf[0] = '<';
    while (val[i] && i < 14) { buf[i + 1] = val[i]; i++; }
    while (i < 14) buf[++i] = ' ';
    buf[15] = '>';
    buf[16] = 0;
    print_at(22, row, buf, 0);
}

static const char * const cpu_names[] = { "HUMAN", "CPU" };
static const char * const skill_names[] = { "EASY", "NORMAL", "HARD" };
static const char * const style_names[] = { "BALANCED", "CAMPER", "RUSHER", "SNIPER" };
static const char * const time_names[] = { "NONE", "3 MIN", "5 MIN", "10 MIN" };
static const char * const rule_names[] = { "DEATHMATCH", "LAST MAN", "INSTAGIB", "PISTOLS" };
static const char * const onoff[] = { "OFF", "ON" };
static const char * const detail_names[] = { "HIGH", "LOW (FAST)" };
static const char * const mode_names[] = { "VERSUS", "CAMPAIGN" };

/* campaign ladder: arena = stage; opponent skin, style, skill, frags to win */
typedef struct { u8 skin, style, skill, frags; } Stage;
static const Stage stages[NARENAS] = {
    { 3, B_BALANCED, 0, 5 }, { 2, B_RUSHER, 0, 5 }, { 4, B_SNIPER, 0, 5 }, { 5, B_CAMPER, 1, 5 },
    { 11, B_RUSHER, 1, 7 }, { 6, B_BALANCED, 1, 7 }, { 8, B_CAMPER, 1, 7 }, { 7, B_SNIPER, 2, 7 },
    { 10, B_RUSHER, 2, 10 }, { 1, B_BALANCED, 2, 10 },
};
static u8 stage;

/* menu lines: which rows exist depends on the mode */
enum { M_MODE, M_P1, M_P2, M_P2CPU, M_SKILL, M_STYLE, M_ARENA, M_RULES, M_LIMIT, M_TIME, M_STAY, M_DETAIL, M_STAGE, M_START, M_N };
static const u8 versus_rows[] = { M_MODE, M_P1, M_P2, M_P2CPU, M_SKILL, M_STYLE, M_ARENA, M_RULES, M_LIMIT, M_TIME, M_STAY, M_DETAIL, M_START };
static const u8 campaign_rows[] = { M_MODE, M_P1, M_STAGE, M_DETAIL, M_START };
static u8 nrows(void) { return save.mode ? sizeof(campaign_rows) : sizeof(versus_rows); }
static u8 row_id(u8 k) { return save.mode ? campaign_rows[k] : versus_rows[k]; }

static void num2(char *b, u8 v) { b[0] = v >= 10 ? '0' + v / 10 : ' '; b[1] = '0' + v % 10; b[2] = 0; }

static void menu_draw(void)
{
    u8 k, y;
    char num[3], st[18];
    for (y = 4; y <= 18; y++) print_at(8, y, "                                ", 0);
    for (k = 0, y = 4; k < nrows(); k++) {
        u8 id = row_id(k), sel = menu_sel == k;
        if (id == M_START) { y++; print_at(8, y, sel ? ">" : " ", 1); print_at(10, y, save.mode ? "START STAGE" : "START MATCH", sel); break; }
        switch (id) {
        case M_MODE: opt_line(y, "MODE", mode_names[save.mode], sel); break;
        case M_P1: opt_line(y, "PLAYER 1", skin_names[save.skin[0]], sel); break;
        case M_P2: opt_line(y, "PLAYER 2", skin_names[save.skin[1]], sel); break;
        case M_P2CPU: opt_line(y, "PLAYER 2 IS", cpu_names[save.cpu], sel); break;
        case M_SKILL: opt_line(y, "CPU SKILL", save.cpu ? skill_names[save.skill] : "-", sel); break;
        case M_STYLE: opt_line(y, "CPU STYLE", save.cpu ? style_names[save.style] : "-", sel); break;
        case M_ARENA: opt_line(y, "ARENA", arena_unlocked(save.arena) ? level_names[save.arena] : "LOCKED", sel); break;
        case M_RULES: opt_line(y, "RULES", rule_names[save.rules], sel); break;
        case M_LIMIT: num2(num, limits[save.lim_idx]); opt_line(y, save.rules == R_LMS ? "LIVES" : "FRAG LIMIT", num, sel); break;
        case M_TIME: opt_line(y, "TIME LIMIT", time_names[save.time_idx], sel); break;
        case M_STAY: opt_line(y, "WEAPON STAY", onoff[save.stay], sel); break;
        case M_DETAIL: opt_line(y, "DETAIL", detail_names[save.detail], sel); break;
        case M_STAGE: {
            const char *nm = level_names[stage];
            u8 j = 0, q;
            num2(num, stage + 1);
            if (num[0] != ' ') st[j++] = num[0];
            st[j++] = num[1]; st[j++] = ' ';
            for (q = 0; nm[q] && j < 14; q++) st[j++] = nm[q];
            st[j] = 0;
            opt_line(y, "STAGE", st, sel);
            break;
        }
        }
        y++;
    }
    {
        /* lifetime stats (player 1) */
        static char b[40];
        char *p = b;
        u16 vals[4] = { save.won, save.played, save.frags, save.campaign };
        const char *lab[4] = { "WINS ", "/", "  FRAGS ", "  STAGES " };
        u8 k;
        for (k = 0; k < 4; k++) {
            const char *t = lab[k];
            char tmp[6];
            u8 n = 0;
            u16 v = vals[k];
            while (*t) *p++ = *t++;
            do { tmp[n++] = '0' + v % 10; v /= 10; } while (v);
            while (n) *p++ = tmp[--n];
        }
        *p = 0;
        print_at(2, 26, "                                    ", 0);
        print_at((40 - (p - b)) >> 1, 26, b, 0);
    }
}

static void sanitize(void)
{
    if (save.skin[0] >= NSKINS) save.skin[0] = 0;
    if (save.skin[1] >= NSKINS) save.skin[1] = 3;
    if (save.skill > 2) save.skill = 1;
    if (save.style >= NBOTSTYLES) save.style = 0;
    if (save.arena >= NARENAS || !arena_unlocked(save.arena)) save.arena = 0;
    if (save.lim_idx > 4) save.lim_idx = 1;
    if (save.time_idx > 3) save.time_idx = 0;
    if (save.rules >= NRULES) save.rules = 0;
    save.cpu &= 1; save.stay &= 1; save.detail &= 1; save.mode &= 1;
    if (save.campaign > NARENAS) save.campaign = 0;
    if (stage > save.campaign || stage >= NARENAS) stage = save.campaign >= NARENAS ? NARENAS - 1 : save.campaign;
}

static void change(u8 id, u8 r)
{
    switch (id) {
    case M_MODE: save.mode ^= 1; menu_sel = 0; break;
    case M_P1: case M_P2: {
        u8 i = id == M_P1 ? 0 : 1;
        save.skin[i] = r ? (save.skin[i] + 1) % NSKINS : (save.skin[i] + NSKINS - 1) % NSKINS;
        break;
    }
    case M_P2CPU: save.cpu ^= 1; break;
    case M_SKILL: save.skill = r ? (save.skill + 1) % 3 : (save.skill + 2) % 3; break;
    case M_STYLE: save.style = r ? (save.style + 1) % NBOTSTYLES : (save.style + NBOTSTYLES - 1) % NBOTSTYLES; break;
    case M_ARENA: {
        u8 k;
        for (k = 0; k < NARENAS; k++) {
            save.arena = r ? (save.arena + 1) % NARENAS : (save.arena + NARENAS - 1) % NARENAS;
            if (arena_unlocked(save.arena)) break;
        }
        break;
    }
    case M_RULES: save.rules = r ? (save.rules + 1) % NRULES : (save.rules + NRULES - 1) % NRULES; break;
    case M_LIMIT: save.lim_idx = r ? (save.lim_idx + 1) % 5 : (save.lim_idx + 4) % 5; break;
    case M_TIME: save.time_idx = r ? (save.time_idx + 1) % 4 : (save.time_idx + 3) % 4; break;
    case M_STAY: save.stay ^= 1; break;
    case M_DETAIL: save.detail ^= 1; break;
    case M_STAGE: {
        u8 top = save.campaign >= NARENAS ? NARENAS - 1 : save.campaign;
        stage = r ? (stage >= top ? 0 : stage + 1) : (stage ? stage - 1 : top);
        break;
    }
    }
}

static void menu_screen(void)
{
    u16 t = 0;
    u8 k, dirty = 1, ps0 = 0xFF, ps1 = 0xFF;
    game_state = 1;
    sanitize();
    opt_skin[0] = save.skin[0]; opt_skin[1] = save.skin[1];
    text_screen();
    center(1, "STAR FRAG 3D - MATCH SETUP", 1);
    center(20, "UP/DOWN: PICK", 0);
    center(21, "LEFT/RIGHT: CHANGE", 0);
    center(22, "START: FIGHT!", 1);
    center(24, "PAD 2 LEFT/RIGHT:", 0);
    center(25, "JOIN AS PLAYER 2", 0);
    clear_press();
    for (;;) {
        u8 rot = (t >> 4) & 7;
        u8 g[2], fl[2], pal[2] = { 2, 3 };
        s16 x[2] = { 36, 284 }, y[2] = { 214, 214 };
        Player tmp;
        u8 r2 = (8 - rot) & 7, n = 2;
        if (dirty) { sanitize(); menu_draw(); dirty = 0; }
        if (ps0 != save.skin[0] || ps1 != save.skin[1]) {
            ps0 = save.skin[0]; ps1 = save.skin[1];
            vq_cram(&skin_pals[ps0 * 16], 32, 16);
            vq_cram(&skin_pals[(save.mode ? stages[stage].skin : ps1) * 16], 48, 16);
        }
        memset(&tmp, 0, sizeof(tmp));
        tmp.skin = save.skin[0]; g[0] = player_graphic(&tmp, rot, &fl[0]);
        tmp.skin = save.mode ? stages[stage].skin : save.skin[1]; g[1] = player_graphic(&tmp, r2, &fl[1]);
        wait_flip_slot();
        menu_sprites(n, g, x, y, fl, pal);
        vq_flip(0, sat_buf[cur_buf]);
        flips_issued++;
        cur_buf ^= 1;
        frame_no++;
        vq_sync();
        t++;
        k = pad_press[0];
        if (k & K_UP) { menu_sel = menu_sel ? menu_sel - 1 : nrows() - 1; dirty = 1; }
        if (k & K_DOWN) { menu_sel = menu_sel + 1 >= nrows() ? 0 : menu_sel + 1; dirty = 1; }
        if (menu_sel >= nrows()) menu_sel = 0;
        if (k & (K_LEFT | K_RIGHT)) {
            u8 m = save.mode;
            change(row_id(menu_sel), (k & K_RIGHT) ? 1 : 0);
            if (m != save.mode) ps1 = 0xFF;
            if (row_id(menu_sel) == M_STAGE) ps1 = 0xFF;
            dirty = 1;
        }
        if (!save.mode && (pad_press[1] & (K_LEFT | K_RIGHT))) {
            change(M_P2, (pad_press[1] & K_RIGHT) ? 1 : 0);
            save.cpu = 0;
            dirty = 1;
        }
        if (dirty) sfx(SFX_MENU, 0);
        if ((k | pad_press[1]) & K_START) break;
        if (k & (K_FIRE | K_NEXT)) {
            if (row_id(menu_sel) == M_START) break;
            menu_sel++;
            dirty = 1;
        }
        clear_press();
    }
    frag_limit = limits[save.lim_idx];
    time_limit = time_mins[save.time_idx];
    save_write();
    music_stop();
    sfx(SFX_RESPAWN, 0);
}

/* ------------------------------------------------------------ palette effects */
/* single player only (palettes are shared by both views): red flash on hits,
   gold on pickups, a red tint while Berserk lasts */
static u16 fx_pal[32];
static u8 fx_level = 0xFF, fx_kind = 0xFF;

static u16 tint(u16 c, u8 kind, u8 amt)
{
    s16 r = (c >> 1) & 7, g = (c >> 5) & 7, b = (c >> 9) & 7;
    if (kind == FLASH_PICK) { r += amt; g += amt; }
    else { r += amt; if (amt > 1) { g--; b--; } }
    if (r > 7) r = 7;
    if (g < 0) g = 0; if (g > 7) g = 7;
    if (b < 0) b = 0;
    return (b << 9) | (g << 5) | (r << 1);
}

static void palette_fx(void)
{
    u8 kind = FLASH_NONE, amt = 0, i;
    if (!vmode) return;
    if (flash_t) { kind = flash_kind; amt = flash_t > 8 ? 2 : 1; }
    else if (pl[0].power && !pl[0].dead) { kind = FLASH_HIT; amt = 1; }
    if (!flash_t) flash_kind = FLASH_NONE;
    if (amt == fx_level && kind == fx_kind) return;
    fx_level = amt; fx_kind = kind;
    for (i = 0; i < 16; i++) {
        fx_pal[i] = amt ? tint(lvl_pals[level * 16 + i], kind, amt) : lvl_pals[level * 16 + i];
        fx_pal[16 + i] = gen_pal[i];     /* HUD, weapons and items keep their colours */
    }
    fx_pal[0] = lvl_pals[level * 16];
    vq_cram(fx_pal, 0, 32);
}

/* ------------------------------------------------------------ playing */
static void hud_row_text(u8 x, const char *s)
{
    text_at(hud_map[0], x, s, 1);
    vq_vram(hud_map[0], PLANEA0_ADDR + HUD_ROW * PLANE_W * 2, 80);
    vq_vram(hud_map[0], PLANEA1_ADDR + HUD_ROW * PLANE_W * 2, 80);
}

static void do_pause(void)
{
    u8 s = game_state;
    game_state = 4;
    hud_row_text(17, "PAUSED");
    XGM2_pause();
    clear_press();
    while (!((pad_press[0] | pad_press[1]) & K_START)) vq_sync();
    clear_press();
    hud_row_text(17, "      ");
    XGM2_resume();
    game_state = s;
}

static void play_match(void)
{
    u16 last;
    u8 n, end_t = 0, pal = IS_PAL_SYSTEM, pal_acc = 0;
    level = save.mode ? stage : save.arena;
    if (save.mode) {
        const Stage *S = &stages[stage];
        rules = R_NORMAL; weapon_stay = 0;
        bot_skill = S->skill; bot_style = S->style;
        frag_limit = S->frags; time_limit = 0;
        opt_skin[1] = S->skin == save.skin[0] ? (S->skin + 1) % NSKINS : S->skin;
        opt_cpu = 1;
    } else {
        rules = save.rules; weapon_stay = save.stay;
        bot_skill = save.skill; bot_style = save.style;
        opt_skin[1] = save.skin[1];
        opt_cpu = save.cpu;
    }
    opt_skin[0] = save.skin[0];
    lowdet = save.detail;
    level_load(level);
    pl[0].skin = opt_skin[0];
    pl[1].skin = opt_skin[1];
    pl[0].cpu = 0;
    pl[1].cpu = opt_cpu;
    vmode = opt_cpu;              /* against the CPU: one full-width view */
    match_new();
#ifdef TESTWIN
    game_result = 1;              /* test build: player 1 wins every match at once */
#endif
    game_screen();
    fx_level = fx_kind = 0xFF;
    game_state = 2;
    music_play(arena_song[level]);
    last = vbl_count;
    for (;;) {
        u16 now = vbl_count;
        n = (u8)(now - last > 12 ? 12 : now - last);
        last = now;
        if (pal && n) {
            /* 50 Hz: 6 game ticks per 5 VBlanks keeps the 60 Hz game speed */
            pal_acc += n;
            n += pal_acc / 5;
            pal_acc %= 5;
        }
        if ((pad_press[0] | (opt_cpu ? 0 : pad_press[1])) & K_START) {
            pad_press[0] &= ~K_START; pad_press[1] &= ~K_START;
            do_pause();
            last = vbl_count;
            continue;
        }
        if (!n) { vq_sync(); continue; }
        {
            u32 t0 = prof_now(), t1, t2, t3, t4, t5;
            game_tick(n);
            if (game_result) {
                end_t += n;
                if (end_t > 100) break;
            }
            t1 = prof_now();
            wait_flip_slot();
            t2 = prof_now();
            render_views();
            t3 = prof_now();
            build_sprites();
            t4 = prof_now();
            hud_draw();
            palette_fx();
            present();
            t5 = prof_now();
            prof[0] += t1 - t0; prof[1] += t2 - t1; prof[2] += t3 - t2; prof[3] += t4 - t3; prof[4] += t5 - t4;
        }
        frames_drawn++;
    }
    vq_wait_empty();
    music_stop();
    /* lifetime stats are player 1's */
    if (save.played < 999) save.played++;
    if (game_result == 1 && save.won < 999) save.won++;
    if (pl[0].frags > 0) save.frags = save.frags + pl[0].frags > 9999 ? 9999 : save.frags + pl[0].frags;
    if (save.mode && game_result == 1 && stage + 1 > save.campaign) save.campaign = stage + 1;
    save_write();
}

static void frag_text(char *buf, s8 f)
{
    buf[0] = f < 0 ? '-' : ' ';
    buf[1] = '0' + (f < 0 ? -f : f) / 10 % 10;
    buf[2] = '0' + (f < 0 ? -f : f) % 10; buf[3] = 0;
}

/* returns 1 to play on (next stage / retry), 0 for the menu */
static u8 results_screen(void)
{
    u8 w = game_result - 1, ready = 0, cont = 1, faded = 0;
    u16 t, start;
    char buf[4];
    game_state = 3;
    text_screen();
    center(3, save.mode ? (w ? "STAGE FAILED" : (stage + 1 >= NARENAS ? "CAMPAIGN COMPLETE!" : "STAGE CLEAR!")) : "MATCH OVER", 1);
    center(5, w ? "PLAYER 2 WINS!" : "PLAYER 1 WINS!", 0);
    center(7, level_names[level], 1);
    print_at(10, 9, "P1", 1);
    print_at(13, 9, skin_names[pl[0].skin], 0);
    print_at(10, 11, "P2", 1);
    print_at(13, 11, skin_names[pl[1].skin], 0);
    frag_text(buf, pl[0].frags); print_at(22, 9, buf, 0); print_at(26, 9, "FRAGS", 1);
    frag_text(buf, pl[1].frags); print_at(22, 11, buf, 0); print_at(26, 11, "FRAGS", 1);
    if (save.mode) {
        center(13, w ? "START: TRY AGAIN" : (stage + 1 >= NARENAS ? "START: MENU" : "START: NEXT STAGE"), 1);
        center(14, "C: MENU", 0);
    } else center(13, "PRESS START", 1);
    music_play(MUS_WIN);
    clear_press();
    start = vbl_count;
    for (t = 0; ; t++) {
        u8 g[1], fl[1], pal[1];
        s16 x[1] = { 160 }, y[1] = { 212 };
        Player tmp;
        memset(&tmp, 0, sizeof(tmp));
        tmp.skin = pl[w].skin;
        if (t & 32) { tmp.attack_t = 1; g[0] = player_graphic(&tmp, 0, &fl[0]); }
        else g[0] = player_graphic(&tmp, (t >> 3) & 7, &fl[0]);
        pal[0] = 2 + w;
        wait_flip_slot();
        menu_sprites(1, g, x, y, fl, pal);
        vq_flip(0, sat_buf[cur_buf]);
        flips_issued++;
        cur_buf ^= 1;
        frame_no++;
        vq_sync();
        /* the jingle is a 9 s excerpt: fade it out over its last 2 s */
        if (!faded && (u16)(vbl_count - start) > 7 * 60) {
            faded = 1;
            SYS_disableInts();
            XGM2_fadeOutAndStop(110);
            SYS_enableInts();
        }
        if (!ready && (u16)(vbl_count - start) > 60) ready = 1;
        if (ready && ((pad_press[0] | pad_press[1]) & (K_START | K_FIRE))) break;
        if (ready && save.mode && (pad_press[0] & K_NEXT)) { cont = 0; break; }
        if (ready && (u16)(vbl_count - start) > 1800) { cont = save.mode ? 0 : 1; break; }
        clear_press();
    }
    vq_wait_empty();
    music_stop();
    if (!save.mode) return 0;
    if (!w) {
        if (stage + 1 >= NARENAS) return 0;
        stage++;
    }
    return cont;
}

#ifdef BENCH
/* deterministic renderer benchmark: both players spin on their spawn points
   for 128 frames; prof[2] = render lines, prof[3] = sprite lines, prof[7] = done */
static void bench(void)
{
    u16 f;
    level = 0;
    level_load(0);
    pl[0].skin = 0; pl[1].skin = 3; pl[0].cpu = pl[1].cpu = 0;
    match_new();
    pl[1].x = pl[0].x + 0x300; pl[1].y = pl[0].y;
    game_screen();
    for (f = 0; f < 128; f++) {
        u32 t0, t1, t2;
        pl[0].a = (f * 8) & 1023;
        pl[1].a = (512 + f * 8) & 1023;
        pl[0].x += (f & 16) ? -4 : 4;
        wait_flip_slot();
        t0 = prof_now();
        render_views();
        t1 = prof_now();
        build_sprites();
        t2 = prof_now();
        hud_draw();
        present();
        prof[2] += t1 - t0; prof[3] += t2 - t1;
    }
    prof[7] = 1;
    for (;;) vq_sync();
}
#endif

int main(bool hard)
{
    (void)hard;
    SYS_disableInts();
    vq_init();
    SYS_enableInts();
    snd_init();
#ifdef BENCH
    bench();
#endif
    save_load();
    stage = save.campaign >= NARENAS ? NARENAS - 1 : save.campaign;
    title_screen();
    for (;;) {
        menu_screen();
        do {
            play_match();
        } while (results_screen());
        music_play(MUS_TITLE);       /* back to the setup screen with the title theme */
    }
    return 0;
}
