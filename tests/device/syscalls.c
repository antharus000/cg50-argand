/*
 * Stand-ins for the OS calls the add-in makes. The same file is built for SH, to run the
 * real SDK-linked image under sh4emu.c, and with HOST for the host build whose frames
 * that image must match. Keys are read from a file of key codes, one frame logged for each.
 */
#include <stdint.h>

#ifdef HOST
#include <stdio.h>
#include <stdlib.h>

void ui_run(void);

static unsigned short g_vram[384 * 216];
static FILE *g_log;
static FILE *g_keys;
static int g_index = -1;

static uint32_t hash_frame(void)
{
    uint32_t h = 2166136261u;
    int i;

    for (i = 0; i < 384 * 216; i++) {
        h = (h ^ (uint32_t)(g_vram[i] >> 8)) * 16777619u;
        h = (h ^ (uint32_t)(g_vram[i] & 255)) * 16777619u;
    }
    return h;
}

void *GetVRAMAddress(void)
{
    return g_vram;
}

int GetKey(int *key)
{
    int v;

    fprintf(g_log, "%d %08x\n", g_index, (unsigned)hash_frame());
    g_index++;
    if (fscanf(g_keys, "%d", &v) != 1) {
        fclose(g_log);
        exit(0);
    }
    *key = v;
    return 1;
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    g_keys = fopen(argv[1], "r");
    g_log = fopen(argv[2], "w");
    if (g_keys == NULL || g_log == NULL)
        return 2;
    ui_run();
    return 0;
}

#else

void *GetVRAMAddress(void)
{
    return (void *)0x0C000000;
}

/* The emulator treats trapa #4 as "wait for a key": it logs the frame, returns the key. */
int GetKey(int *key)
{
    register int r0 __asm__("r0");

    __asm__ volatile("trapa #4" : "=r"(r0) : : "memory");
    *key = r0;
    return 1;
}

#endif

void EnableStatusArea(int mode)
{
    (void)mode;
}

void Bdisp_EnableColor(int n)
{
    (void)n;
}

int FrameColor(int mode, unsigned short colour)
{
    (void)mode;
    (void)colour;
    return 0;
}

void DrawFrame(int colour)
{
    (void)colour;
}

void Bdisp_PutDisp_DD(void)
{
}
unsigned char GetSetupSetting(unsigned int setting)
{
    (void)setting;
    return 0;
}

#ifndef HOST
extern int main(void);
extern unsigned long bbss[] __asm__("_bbss");
extern unsigned long ebss[] __asm__("_ebss");
extern unsigned long sdata[] __asm__("_sdata");
extern unsigned long edata[] __asm__("_edata");
extern unsigned long datald[] __asm__("_datald");

/* What the SDK's crt0 does: the linker script puts .pretext first in the image. */
__attribute__((section(".pretext"))) void initialize(void)
{
    unsigned long *p;
    const unsigned long *q;

    for (p = bbss; p < ebss; p++)
        *p = 0;
    q = datald;
    for (p = sdata; p < edata; p++)
        *p = *q++;
    main();
    for (;;)
        __asm__ volatile("trapa #1");
}
#endif

/* The frame timer of gfx.c: nothing fires here, so installing it must simply succeed. */
int Timer_Install(int id, void (*handler)(void), int elapse)
{
    (void)id;
    (void)handler;
    (void)elapse;
    return 0;
}

int Timer_Deinstall(int id)
{
    (void)id;
    return 0;
}

int Timer_Start(int id)
{
    (void)id;
    return 0;
}

int Timer_Stop(int id)
{
    (void)id;
    return 0;
}

void SetQuitHandler(void (*handler)(void))
{
    (void)handler;
}
