/* save.c - battery-backed SRAM: settings, campaign progress (which also
 * unlocks arenas 5-10 for versus play) and player 1's lifetime stats.
 *
 * The ROM is larger than 2 MB, so the SRAM shares $200000 with the ROM: it is
 * switched in with the standard Sega mapper bit ($A130F1) only while we read or
 * write it.  The Z80 is held during that time, because the sound driver could
 * otherwise read the cartridge bank that is temporarily replaced. */
#include "game.h"

SaveData save;

static u8 checksum(const SaveData *d)
{
    const u8 *b = (const u8 *)d;
    u8 s = 0x5A;
    u16 i;
    for (i = 0; i < __builtin_offsetof(SaveData, sum); i++) s = (u8)((s << 1) | (s >> 7)) ^ b[i];
    return s;
}

static void defaults(void)
{
    memset(&save, 0, sizeof(save));
    save.magic[0] = 'S'; save.magic[1] = 'F';
    save.skin[0] = 0; save.skin[1] = 3;
    save.cpu = 1; save.skill = 1; save.lim_idx = 1;
}

static void sram_on(void)
{
    SYS_disableInts();
    Z80_requestBus(TRUE);
    SRAM_enable();
}

static void sram_off(void)
{
    SRAM_disable();
    Z80_releaseBus();
    SYS_enableInts();
}

void save_load(void)
{
    u8 *b = (u8 *)&save;
    u16 i;
    sram_on();
    for (i = 0; i < sizeof(SaveData); i++) b[i] = SRAM_readByte(i);
    sram_off();
    if (save.magic[0] != 'S' || save.magic[1] != 'F' || save.sum != checksum(&save)) defaults();
}

void save_write(void)
{
    const u8 *b = (const u8 *)&save;
    u16 i;
    save.magic[0] = 'S'; save.magic[1] = 'F';
    save.sum = checksum(&save);
    sram_on();
    for (i = 0; i < sizeof(SaveData); i++) SRAM_writeByte(i, b[i]);
    sram_off();
}

/* arenas 1-4 are always open; arena n (5..10) opens once the campaign reaches it */
u8 arena_unlocked(u8 a)
{
    return a < 4 || save.campaign >= a;
}
