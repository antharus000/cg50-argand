/* Minimal SH-4A (no FPU, big-endian) interpreter: runs the real SDK-built add-in logic.
 * usage: sh4emu image.bin keys.txt log.txt [ppm_key_index out.ppm]
 * Faults on: unaligned 16/32-bit access, access outside mapped regions, write to ROM,
 * VRAM overrun, unimplemented opcode. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROM_BASE 0x00300000u
#define ROM_SIZE 0x00100000u
#define RAM_BASE 0x08100000u
#define RAM_SIZE 0x00080000u
#define BSS_SIZE_GUARD 0
#define VRAM_BASE 0x0C000000u
#define VRAM_SIZE (384u * 216u * 2u)
#define STACK_TOP (RAM_BASE + RAM_SIZE)

static uint8_t rom[ROM_SIZE], ram[RAM_SIZE], vram[VRAM_SIZE];
static uint32_t R[16], PC, PR, GBR, VBR, MACH, MACL, SSR, SPC;
static int T, S, Q, M;
static unsigned long long icount, seg_start, wcount, rcount, seg_w, seg_r;
static uint32_t min_sp = STACK_TOP, seg_min_sp = STACK_TOP;
static FILE *logf_;
static int *keys;
static int nkeys, keyi;
static int ppm_at = -1;
static const char *ppm_path;

static void die(const char *what, uint32_t a)
{
    fprintf(stderr, "FAULT: %s addr=%08x PC=%08x PR=%08x r15=%08x key=%d icount=%llu\n", what, a, PC, PR, R[15], keyi, icount);
    { int i; for (i = 0; i < 16; i++) fprintf(stderr, "r%d=%08x%s", i, R[i], i % 4 == 3 ? "\n" : " "); fprintf(stderr, "macl=%08x mach=%08x T=%d\n", MACL, MACH, T); }
    if (logf_) {
        fprintf(logf_, "FAULT: %s addr=%08x PC=%08x PR=%08x r15=%08x key=%d\n", what, a, PC, PR, R[15], keyi);
        fclose(logf_);
    }
    exit(3);
}

static uint8_t *map(uint32_t a, unsigned sz, int wr)
{
    if (a >= ROM_BASE && a + sz <= ROM_BASE + ROM_SIZE) {
        if (wr)
            die("write to ROM", a);
        return rom + (a - ROM_BASE);
    }
    if (a >= RAM_BASE && a + sz <= RAM_BASE + RAM_SIZE)
        return ram + (a - RAM_BASE);
    if (a >= VRAM_BASE && a + sz <= VRAM_BASE + VRAM_SIZE)
        return vram + (a - VRAM_BASE);
    die(wr ? "write out of map" : "read out of map", a);
    return 0;
}

static uint32_t rd8(uint32_t a) { rcount++; return *map(a, 1, 0); }
static uint32_t rd16(uint32_t a)
{
    uint8_t *p;
    rcount++;
    if (a & 1)
        die("UNALIGNED 16-bit read", a);
    p = map(a, 2, 0);
    return (uint32_t)p[0] << 8 | p[1];
}
static uint32_t rd32(uint32_t a)
{
    uint8_t *p;
    rcount++;
    if (a & 3)
        die("UNALIGNED 32-bit read", a);
    p = map(a, 4, 0);
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void wr8(uint32_t a, uint32_t v) { wcount++; *map(a, 1, 1) = (uint8_t)v; }
static void wr16(uint32_t a, uint32_t v)
{
    uint8_t *p;
    wcount++;
    if (a & 1)
        die("UNALIGNED 16-bit write", a);
    p = map(a, 2, 1);
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}
static void wr32(uint32_t a, uint32_t v)
{
    uint8_t *p;
    wcount++;
    if (a & 3)
        die("UNALIGNED 32-bit write", a);
    p = map(a, 4, 1);
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t sx8(uint32_t v) { return (uint32_t)(int32_t)(int8_t)v; }
static uint32_t sx16(uint32_t v) { return (uint32_t)(int32_t)(int16_t)v; }

static uint32_t fnv(void)
{
    uint32_t h = 2166136261u;
    unsigned i;
    for (i = 0; i < VRAM_SIZE; i++)
        h = (h ^ vram[i]) * 16777619u;
    return h;
}

static void write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i;
    fprintf(f, "P6\n384 216\n255\n");
    for (i = 0; i < 384 * 216; i++) {
        unsigned c = vram[2 * i] << 8 | vram[2 * i + 1];
        fputc((c >> 11) * 255 / 31, f);
        fputc(((c >> 5) & 63) * 255 / 63, f);
        fputc((c & 31) * 255 / 31, f);
    }
    fclose(f);
}

static void next_key(void)
{
    /* The segment ending now is everything since the previous key was handed out. */
    fprintf(logf_, "%d %d %llu %u %llu %llu %08x\n", keyi - 1, keyi > 0 ? keys[keyi - 1] : 0, icount - seg_start,
            STACK_TOP - seg_min_sp, wcount - seg_w, rcount - seg_r, fnv());
    if (keyi - 1 == ppm_at)
        write_ppm(ppm_path);
    seg_start = icount;
    seg_w = wcount;
    seg_r = rcount;
    seg_min_sp = R[15];
    if (keyi >= nkeys) {
        fprintf(logf_, "END total=%llu peak_stack=%u\n", icount, STACK_TOP - min_sp);
        fclose(logf_);
        printf("done keys=%d total_instr=%llu peak_stack=%u\n", nkeys, icount, STACK_TOP - min_sp);
        exit(0);
    }
    R[0] = (uint32_t)keys[keyi++];
}

static void step(void);

static void delay_slot(uint32_t slot, uint32_t target)
{
    PC = slot;
    step();
    PC = target;
}

static void div1(int n, int m)
{
    int old_q = Q;
    uint32_t tmp0, tmp1;
    Q = (R[n] >> 31) & 1;
    R[n] = (R[n] << 1) | (uint32_t)T;
    tmp0 = R[n];
    if (old_q == M) {
        R[n] -= R[m];
        tmp1 = R[n] > tmp0;
        if (M == 0)
            Q = Q == 0 ? (int)tmp1 : !tmp1;
        else
            Q = Q == 0 ? !tmp1 : (int)tmp1;
    } else {
        R[n] += R[m];
        tmp1 = R[n] < tmp0;
        if (old_q == 0) /* M == 1 */
            Q = Q == 0 ? !tmp1 : (int)tmp1;
        else /* M == 0 */
            Q = Q == 0 ? (int)tmp1 : !tmp1;
    }
    T = Q == M;
}

static void unimpl(uint32_t op)
{
    char b[64];
    sprintf(b, "unimplemented opcode %04x", op);
    die(b, PC);
}

static void step(void)
{
    uint32_t pc = PC, op, a, b;
    int n, m;
    int32_t d;

    if (pc & 1)
        die("odd PC", pc);
    op = rd16(pc);
    rcount--;
    icount++;
    PC = pc + 2;
    n = (op >> 8) & 15;
    m = (op >> 4) & 15;

    switch (op >> 12) {
    case 0:
        switch (op & 15) {
        case 4: wr8(R[n] + R[0], R[m]); return;
        case 5: wr16(R[n] + R[0], R[m]); return;
        case 6: wr32(R[n] + R[0], R[m]); return;
        case 7: MACL = R[n] * R[m]; return;
        case 12: R[n] = sx8(rd8(R[m] + R[0])); return;
        case 13: R[n] = sx16(rd16(R[m] + R[0])); return;
        case 14: R[n] = rd32(R[m] + R[0]); return;
        case 15: { /* mac.l */
            int64_t x = (int32_t)rd32(R[n]);
            int64_t y;
            uint64_t acc;
            R[n] += 4;
            y = (int32_t)rd32(R[m]);
            R[m] += 4;
            acc = ((uint64_t)MACH << 32) | MACL;
            acc += (uint64_t)(x * y);
            MACH = (uint32_t)(acc >> 32);
            MACL = (uint32_t)acc;
            return;
        }
        default: break;
        }
        switch (op) {
        case 0x0008: T = 0; return;
        case 0x0018: T = 1; return;
        case 0x0009: return;
        case 0x000B: delay_slot(pc + 2, PR); return;
        case 0x0019: M = Q = T = 0; return;
        case 0x0028: MACH = MACL = 0; return;
        case 0x0048: S = 0; return;
        case 0x0058: S = 1; return;
        default: break;
        }
        switch (op & 0xFF) {
        case 0x02: R[n] = (uint32_t)T | (uint32_t)S << 1 | (uint32_t)Q << 8 | (uint32_t)M << 9; return;
        case 0x12: R[n] = GBR; return;
        case 0x22: R[n] = VBR; return;
        case 0x03: a = pc + 4; b = a + R[n]; PR = a; delay_slot(pc + 2, b); return;
        case 0x23: b = pc + 4 + R[n]; delay_slot(pc + 2, b); return;
        case 0x0A: R[n] = MACH; return;
        case 0x1A: R[n] = MACL; return;
        case 0x2A: R[n] = PR; return;
        case 0x29: R[n] = (uint32_t)T; return;
        case 0x83: return; /* pref */
        case 0xE3: return; /* icbi */
        case 0xAB: return; /* synco */
        default: break;
        }
        unimpl(op);
        return;
    case 1:
        wr32(R[n] + (op & 15) * 4, R[m]);
        return;
    case 2:
        switch (op & 15) {
        case 0: wr8(R[n], R[m]); return;
        case 1: wr16(R[n], R[m]); return;
        case 2: wr32(R[n], R[m]); return;
        case 4: a = R[m]; R[n] -= 1; wr8(R[n], a); return;
        case 5: a = R[m]; R[n] -= 2; wr16(R[n], a); return;
        case 6: a = R[m]; R[n] -= 4; wr32(R[n], a);
            if (n == 15 && R[15] < seg_min_sp) seg_min_sp = R[15];
            return;
        case 7: Q = R[n] >> 31; M = R[m] >> 31; T = Q != M; return;
        case 8: T = (R[n] & R[m]) == 0; return;
        case 9: R[n] &= R[m]; return;
        case 10: R[n] ^= R[m]; return;
        case 11: R[n] |= R[m]; return;
        case 12: a = R[n] ^ R[m];
            T = (a >> 24 & 255) == 0 || (a >> 16 & 255) == 0 || (a >> 8 & 255) == 0 || (a & 255) == 0;
            return;
        case 13: R[n] = (R[n] >> 16) | (R[m] << 16); return;
        case 14: MACL = (uint32_t)(uint16_t)R[n] * (uint32_t)(uint16_t)R[m]; return;
        case 15: MACL = (uint32_t)((int32_t)(int16_t)R[n] * (int32_t)(int16_t)R[m]); return;
        default: unimpl(op); return;
        }
    case 3:
        switch (op & 15) {
        case 0: T = R[n] == R[m]; return;
        case 2: T = R[n] >= R[m]; return;
        case 3: T = (int32_t)R[n] >= (int32_t)R[m]; return;
        case 4: div1(n, m); return;
        case 5: { uint64_t p = (uint64_t)R[n] * R[m]; MACH = (uint32_t)(p >> 32); MACL = (uint32_t)p; return; }
        case 6: T = R[n] > R[m]; return;
        case 7: T = (int32_t)R[n] > (int32_t)R[m]; return;
        case 8: R[n] -= R[m]; return;
        case 10: { uint32_t t1 = R[n] - R[m], t0 = R[n]; R[n] = t1 - (uint32_t)T; T = (t0 < t1) || (t1 < R[n]); return; }
        case 11: { int64_t r = (int64_t)(int32_t)R[n] - (int32_t)R[m]; R[n] = (uint32_t)r; T = r != (int32_t)r; return; }
        case 12: R[n] += R[m]; return;
        case 13: { int64_t p = (int64_t)(int32_t)R[n] * (int32_t)R[m]; MACH = (uint32_t)((uint64_t)p >> 32); MACL = (uint32_t)p; return; }
        case 14: { uint32_t t1 = R[n] + R[m], t0 = R[n]; R[n] = t1 + (uint32_t)T; T = (t0 > t1) || (t1 > R[n]); return; }
        case 15: { int64_t r = (int64_t)(int32_t)R[n] + (int32_t)R[m]; R[n] = (uint32_t)r; T = r != (int32_t)r; return; }
        default: unimpl(op); return;
        }
    case 4:
        switch (op & 15) {
        case 12: { /* shad */
            int32_t s = (int32_t)R[m];
            if (s >= 0) R[n] <<= s & 31;
            else if ((s & 31) == 0) R[n] = (uint32_t)((int32_t)R[n] >> 31);
            else R[n] = (uint32_t)((int32_t)R[n] >> ((~s & 31) + 1));
            return;
        }
        case 13: { /* shld */
            int32_t s = (int32_t)R[m];
            if (s >= 0) R[n] <<= s & 31;
            else if ((s & 31) == 0) R[n] = 0;
            else R[n] >>= ((~s & 31) + 1);
            return;
        }
        default: break;
        }
        switch (op & 0xFF) {
        case 0x00: T = R[n] >> 31; R[n] <<= 1; return;
        case 0x20: T = R[n] >> 31; R[n] <<= 1; return;
        case 0x01: T = R[n] & 1; R[n] >>= 1; return;
        case 0x21: T = R[n] & 1; R[n] = (uint32_t)((int32_t)R[n] >> 1); return;
        case 0x04: T = R[n] >> 31; R[n] = (R[n] << 1) | (uint32_t)T; return;
        case 0x05: T = R[n] & 1; R[n] = (R[n] >> 1) | ((uint32_t)T << 31); return;
        case 0x24: a = R[n] >> 31; R[n] = (R[n] << 1) | (uint32_t)T; T = (int)a; return;
        case 0x25: a = R[n] & 1; R[n] = (R[n] >> 1) | ((uint32_t)T << 31); T = (int)a; return;
        case 0x08: R[n] <<= 2; return;
        case 0x18: R[n] <<= 8; return;
        case 0x28: R[n] <<= 16; return;
        case 0x09: R[n] >>= 2; return;
        case 0x19: R[n] >>= 8; return;
        case 0x29: R[n] >>= 16; return;
        case 0x10: R[n] -= 1; T = R[n] == 0; return;
        case 0x11: T = (int32_t)R[n] >= 0; return;
        case 0x15: T = (int32_t)R[n] > 0; return;
        case 0x02: R[n] -= 4; wr32(R[n], MACH); return;
        case 0x12: R[n] -= 4; wr32(R[n], MACL); return;
        case 0x22: R[n] -= 4; wr32(R[n], PR);
            if (n == 15 && R[15] < seg_min_sp) seg_min_sp = R[15];
            return;
        case 0x06: MACH = rd32(R[n]); R[n] += 4; return;
        case 0x16: MACL = rd32(R[n]); R[n] += 4; return;
        case 0x26: PR = rd32(R[n]); R[n] += 4; return;
        case 0x0A: MACH = R[n]; return;
        case 0x1A: MACL = R[n]; return;
        case 0x2A: PR = R[n]; return;
        case 0x1E: GBR = R[n]; return;
        case 0x2E: VBR = R[n]; return;
        case 0x0B: a = pc + 4; b = R[n]; PR = a; delay_slot(pc + 2, b); return;
        case 0x2B: b = R[n]; delay_slot(pc + 2, b); return;
        case 0xA9: { /* movua.l @Rm,R0 */
            uint8_t *p = map(R[n], 4, 0);
            R[0] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
            return;
        }
        case 0xE9: {
            uint8_t *p = map(R[n], 4, 0);
            R[0] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
            R[n] += 4;
            return;
        }
        default: unimpl(op); return;
        }
    case 5:
        R[n] = rd32(R[m] + (op & 15) * 4);
        return;
    case 6:
        switch (op & 15) {
        case 0: R[n] = sx8(rd8(R[m])); return;
        case 1: R[n] = sx16(rd16(R[m])); return;
        case 2: R[n] = rd32(R[m]); return;
        case 3: R[n] = R[m]; if (n == 15 && R[15] < seg_min_sp) seg_min_sp = R[15]; return;
        case 4: a = sx8(rd8(R[m])); R[m] += 1; R[n] = a; return;
        case 5: a = sx16(rd16(R[m])); R[m] += 2; R[n] = a; return;
        case 6: a = rd32(R[m]); R[m] += 4; R[n] = a; return;
        case 7: R[n] = ~R[m]; return;
        case 8: R[n] = (R[m] & 0xFFFF0000u) | ((R[m] & 0xFF) << 8) | ((R[m] >> 8) & 0xFF); return;
        case 9: R[n] = (R[m] << 16) | (R[m] >> 16); return;
        case 10: { uint32_t t = 0 - R[m]; uint32_t r = t - (uint32_t)T; T = (0 < t) || (t < r); R[n] = r; return; }
        case 11: R[n] = 0 - R[m]; return;
        case 12: R[n] = R[m] & 0xFF; return;
        case 13: R[n] = R[m] & 0xFFFF; return;
        case 14: R[n] = sx8(R[m]); return;
        case 15: R[n] = sx16(R[m]); return;
        }
        return;
    case 7:
        R[n] += sx8(op);
        if (n == 15 && R[15] < seg_min_sp) seg_min_sp = R[15];
        return;
    case 8:
        d = (int32_t)sx8(op);
        switch (op >> 8 & 15) {
        case 0: wr8(R[m] + (op & 15), R[0]); return;
        case 1: wr16(R[m] + (op & 15) * 2, R[0]); return;
        case 4: R[0] = sx8(rd8(R[m] + (op & 15))); return;
        case 5: R[0] = sx16(rd16(R[m] + (op & 15) * 2)); return;
        case 8: T = R[0] == sx8(op); return;
        case 9: if (T) PC = pc + 4 + (uint32_t)(d * 2); return;
        case 11: if (!T) PC = pc + 4 + (uint32_t)(d * 2); return;
        case 13: if (T) delay_slot(pc + 2, pc + 4 + (uint32_t)(d * 2)); return;
        case 15: if (!T) delay_slot(pc + 2, pc + 4 + (uint32_t)(d * 2)); return;
        default: unimpl(op); return;
        }
    case 9:
        R[n] = sx16(rd16(pc + 4 + (op & 255) * 2));
        return;
    case 10:
    case 11:
        d = (int32_t)(op & 0xFFF);
        if (d & 0x800)
            d -= 0x1000;
        a = pc + 4 + (uint32_t)(d * 2);
        if (op >> 12 == 11)
            PR = pc + 4;
        delay_slot(pc + 2, a);
        return;
    case 12:
        switch (op >> 8 & 15) {
        case 0: wr8(GBR + (op & 255), R[0]); return;
        case 1: wr16(GBR + (op & 255) * 2, R[0]); return;
        case 2: wr32(GBR + (op & 255) * 4, R[0]); return;
        case 3:
            if ((op & 255) == 1) {
                die("exit trap", R[4]);
            } else if ((op & 255) == 4) {
                next_key();
            } else {
                unimpl(op);
            }
            return;
        case 4: R[0] = sx8(rd8(GBR + (op & 255))); return;
        case 5: R[0] = sx16(rd16(GBR + (op & 255) * 2)); return;
        case 6: R[0] = rd32(GBR + (op & 255) * 4); return;
        case 7: R[0] = ((pc + 4) & ~3u) + (op & 255) * 4; return;
        case 8: T = (R[0] & (op & 255)) == 0; return;
        case 9: R[0] &= op & 255; return;
        case 10: R[0] ^= op & 255; return;
        case 11: R[0] |= op & 255; return;
        default: unimpl(op); return;
        }
    case 13:
        R[n] = rd32(((pc + 4) & ~3u) + (op & 255) * 4);
        return;
    case 14:
        R[n] = sx8(op);
        return;
    default:
        unimpl(op);
        return;
    }
}

int main(int argc, char **argv)
{
    FILE *f;
    size_t got;
    int cap = 0, v;

    if (argc < 4)
        return 2;
    f = fopen(argv[1], "rb");
    if (!f)
        return 2;
    got = fread(rom, 1, ROM_SIZE, f);
    fclose(f);
    printf("image %u bytes\n", (unsigned)got);
    f = fopen(argv[2], "r");
    if (!f)
        return 2;
    while (fscanf(f, "%d", &v) == 1) {
        if (nkeys >= cap) {
            cap = cap ? cap * 2 : 1024;
            keys = realloc(keys, (size_t)cap * sizeof *keys);
        }
        keys[nkeys++] = v;
    }
    fclose(f);
    logf_ = fopen(argv[3], "w");
    if (argc >= 6) {
        ppm_at = atoi(argv[4]);
        ppm_path = argv[5];
    }
    /* Filler in RAM and VRAM so reads of unwritten memory are not quietly zero. */
    memset(ram, 0xA5, sizeof ram);
    memset(vram, 0x5A, sizeof vram);
    PC = ROM_BASE;
    R[15] = STACK_TOP;
    PR = 0xFFFFFFF0u;
    for (;;) {
        step();
        if (R[15] < seg_min_sp) seg_min_sp = R[15];
        if (seg_min_sp < min_sp) min_sp = seg_min_sp;
    }
}
