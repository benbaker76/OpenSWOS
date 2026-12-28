/*
 * amiga_os_alive.c -- a match with AmigaDOS left running (docs/AMIGA_NETPLAY.md).
 *
 * The game takes the machine: its own level 1-5 vectors, every other interrupt off. A network
 * stack cannot live with that -- bsdsocket.library (Roadshow, AmiTCP_NG...) is tasks, signals,
 * timer.device and a driver's interrupts. So for an online match OsAlive_Enter gives exec its
 * vectors and interrupts back and puts the game's two handlers under it: the VBlank's work as
 * a VERTB interrupt server, the sprite queue's (Int3Handler's first half) as the BLIT vector.
 * The display, the blitter (OwnBlitter) and the audio stay the game's. Not under WHDLoad: no OS.
 */
#include "swos_types.h"

#if !defined(SWOS_SDL_BUILD) && defined(SWOS_OS_ALIVE)

#include "amiga_os_alive.h"
#include "match_step.h"

#define SYSBASE         (*(uint32_t *)4)
#define INTB_VERTB      5
#define INTB_BLIT       6
#define VECTOR(n)       (*(volatile uint32_t *)(_S_VBR + 0x60u + 4u * (n)))
#define CUSTOM16(o)     (*(volatile uint16_t *)(0xDFF000u + (o)))
#define INTENA_W        0x09A
#define INTREQ_W        0x09C

typedef struct {                /* exec's struct Interrupt */
    uint32_t succ, pred;
    uint8_t  type;
    int8_t   pri;
    const char *name;
    void    *data;
    void    *code;
} __attribute__((packed, aligned(2))) ExecInterrupt;

extern uint32_t _S_VBR, S_GfxBase;
extern uint32_t S_SavedInt1, S_SavedInt2, S_SavedInt3, S_SavedInt4, S_SavedInt5;
extern uint16_t S_SavedIntEna;
extern uint8_t  s_swos_stack[];

int32_t g_osAlive, g_stepInput;
static ExecInterrupt s_vertb, s_blit;
static uint32_t s_oldBlit, s_oldLower, s_oldUpper;

/* A library call: base in a6, the arguments in their registers, d0 back. */
/* noipa: a clone of it with a constant argument dropped would read the wrong stack slots. */
__attribute__((naked, noipa)) uint32_t OsAlive_Call(uint32_t base, int32_t lvo, const OsRegs *r)
{
    __asm__ volatile (
        "movem.l %d2-%d7/%a2-%a6,-(%sp)\n\t"
        "movea.l 48(%sp),%a6\n\t"
        "movea.l 52(%sp),%a4\n\t"
        "movea.l 56(%sp),%a5\n\t"
        "movem.l (%a5),%d0-%d3/%a0-%a2\n\t"
        "jsr     (%a6,%a4.l)\n\t"
        "movem.l (%sp)+,%d2-%d7/%a2-%a6\n\t"
        "rts");
}
#define CALL(base, lvo, ...) OsAlive_Call((uint32_t)(base), lvo, &(const OsRegs){ __VA_ARGS__ })
#define U(p) ((uint32_t)(p))

/* The VBlank server: the game's work, then on to the next server (Z set). */
__attribute__((naked, used)) static void vertb_server(void)
{
    __asm__ volatile (
        "movem.l %d2-%d7/%a2-%a6,-(%sp)\n\t"
        "jsr     _Int3TimerHandler\n\t"
        "movem.l (%sp)+,%d2-%d7/%a2-%a6\n\t"
        "lea     0xDFF000,%a0\n\t"
        "moveq   #0,%d0\n\t"
        "rts");
}

/* The BLIT vector: Int3Handler's first half (swos_amiga_func_stubs.c), as exec calls it. */
__attribute__((naked, used)) static void blit_handler(void)
{
    __asm__ volatile (
        "lea     0xDFF000,%a0\n\t"
        "move.w  #0x0040,0x9C(%a0)\n\t"
        "tst.w   g_blitQActive\n\t"
        "beq.s   2f\n\t"
        "movea.l g_blitQPtr,%a1\n\t"
        "move.l  (%a1)+,%d0\n\t"
        "bmi.s   1f\n\t"
        "move.l  %d0,0x50(%a0)\n\t"
        "move.l  (%a1)+,0x54(%a0)\n\t"
        "move.w  (%a1)+,%d0\n\t"
        "bclr    #15,%d0\n\t"
        "beq.s   4f\n\t"
        "clr.w   0x64(%a0)\n\t"
        "bra.s   5f\n\t"
        "4:\n\t"
        "move.w  %d0,0x64(%a0)\n\t"
        "5:\n\t"
        "move.w  %d0,0x66(%a0)\n\t"
        "move.w  (%a1)+,0x58(%a0)\n\t"
        "move.l  %a1,g_blitQPtr\n\t"
        "rts\n\t"
        "1:\n\t"
        "move.w  #0x0040,0x9A(%a0)\n\t"
        "clr.w   g_blitQActive\n\t"
        "2:\n\t"
        "rts");
}

/* The CIA interrupt masks, which InitHardwareAtFrameStart cleared: each cia.resource knows
 * what its owners have on (AbleICR 0 reads it), and the chip is told again. */
static void cia_masks_back(void)
{
    const uint32_t a = CALL(SYSBASE, -498, .a1 = U("ciaa.resource"));
    const uint32_t b = CALL(SYSBASE, -498, .a1 = U("ciab.resource"));
    if (a) *(volatile uint8_t *)0xBFED01 = (uint8_t)(0x80 | CALL(a, -18, .d0 = 0));
    if (b) *(volatile uint8_t *)0xBFDD00 = (uint8_t)(0x80 | CALL(b, -18, .d0 = 0));
}

/* ---- the keyboard, and the mouse's silence ----
 * An input.device handler ahead of Intuition's: the keys are the match's, and neither they nor
 * the stick in the mouse port reach the Workbench behind it. */
typedef struct InputEvent {
    struct InputEvent *next;
    uint8_t  cls, subclass;
    uint16_t code, qualifier;
    int16_t  x, y;
    uint32_t secs, micros;
} __attribute__((packed, aligned(2))) InputEvent;

extern uint8_t _keycodeLut[128];
static volatile uint8_t s_keyHeld, s_keyTapped;     /* raw code + 1; 0 none */
static volatile uint8_t s_ring[16], s_ringIn, s_ringOut;    /* keys for the menus (repeats too) */
extern volatile uint8_t _gAmigaShiftHeld;
extern uint8_t  _keyexit;               /* DEL (resload.c, KBHook) */
extern uint16_t _quitToDos;
static ExecInterrupt    s_inputHandler;
static uint32_t         s_inputIo;

__attribute__((used)) static InputEvent *input_events(InputEvent *list)
{
    InputEvent **at = &list, *e;
    while ((e = *at) != 0) {
        if (e->cls != 1 && e->cls != 2) {           /* not RAWKEY, not RAWMOUSE */
            at = &e->next;
            continue;
        }
        if (e->cls == 1) {
            const uint8_t key = (uint8_t)((e->code & 0x7F) + 1);
            if (key - 1 == 0x60 || key - 1 == 0x61) _gAmigaShiftHeld = !(e->code & 0x80);
            /* DEL quits, as KBHook has it (Playaveli, SWOS United 2e4845b1); not in a live match. */
            if (key - 1 == _keyexit && !(e->code & 0x80) && !g_stepInput) _quitToDos = 1;
            if (!(e->code & 0x80) && (uint8_t)(s_ringIn - s_ringOut) < sizeof s_ring)
                s_ring[s_ringIn++ % sizeof s_ring] = (uint8_t)(key - 1);
            if (!(e->code & 0x80)) s_keyHeld = s_keyTapped = key;
            else if (s_keyHeld == key) s_keyHeld = 0;
        }
        *at = e->next;
    }
    return list;
}

/* Into the game's own key buffer, from its own task (GetKey), so that nothing else writes it. */
void OsAlive_FeedKeys(void)
{
    extern volatile uint8_t  _keyBuffer[];
    extern volatile uint16_t _keyCount;
    while (s_ringOut != s_ringIn) {
        if (!g_stepInput && _keyCount < 9)
            _keyBuffer[_keyCount++] = s_ring[s_ringOut % sizeof s_ring];
        s_ringOut++;
    }
}

__attribute__((naked, used)) static void input_handler(void)
{
    __asm__ volatile (
        "move.l  %a0,-(%sp)\n\t"
        "jsr     input_events\n\t"
        "addq.l  #4,%sp\n\t"
        "rts");
}

static void input_command(uint16_t command, uint32_t data, uint32_t length)
{
    *(uint16_t *)(s_inputIo + 28) = command;
    *(uint32_t *)(s_inputIo + 36) = length;
    *(uint32_t *)(s_inputIo + 40) = data;
    CALL(SYSBASE, -456, .a1 = s_inputIo);           /* DoIO */
}

static void input_open(void)
{
    const uint32_t port = CALL(SYSBASE, -666, 0);   /* CreateMsgPort, CreateIORequest */
    s_inputIo = CALL(SYSBASE, -654, .a0 = port, .d0 = 48);
    if (!s_inputIo)
        return;
    if (CALL(SYSBASE, -444, .a0 = U("input.device"), .d0 = 0, .a1 = s_inputIo, .d1 = 0)) {
        s_inputIo = 0;
        return;
    }
    s_keyHeld = s_keyTapped = 0;
    s_inputHandler = (ExecInterrupt){ .type = 2, .pri = 100, .name = "OpenSWOS", .code = input_handler };
    input_command(9, U(&s_inputHandler), 0);        /* IND_ADDHANDLER */
}

static void input_close(void)
{
    if (!s_inputIo)
        return;
    input_command(10, U(&s_inputHandler), 0);       /* IND_REMHANDLER */
    CALL(SYSBASE, -450, .a1 = s_inputIo);           /* CloseDevice */
    s_inputIo = 0;
}

void OsAlive_ReadInput(uint8_t out[2])
{
    extern uint16_t Input_SecondButtons(void);
    const uint16_t joy = CUSTOM16(0x00C), v = joy ^ (joy >> 1);
    const uint8_t  raw = s_keyHeld ? s_keyHeld : s_keyTapped;
    uint8_t c = 0, key = raw ? _keycodeLut[raw - 1] : 0;
    s_keyTapped = 0;
    if (v & 0x0100)   c |= MATCH_UP;
    if (v & 0x0001)   c |= MATCH_DOWN;
    if (joy & 0x0200) c |= MATCH_LEFT;
    if (joy & 0x0002) c |= MATCH_RIGHT;
    if (!(*(volatile uint8_t *)0xBFE001 & 0x80)) c |= MATCH_FIRE;
    if (Input_SecondButtons() & 1) c |= MATCH_BENCH;
    out[0] = c;
    out[1] = key == 0x3F ? 0 : key;                 /* (0x3F: a key the game does not know) */
}

void OsAlive_Enter(void)
{
    uint32_t task;
    if (g_osAlive)
        return;
    CUSTOM16(INTENA_W) = 0x4000;                    /* master off while the vectors change */
    if (S_GfxBase)
        CALL(S_GfxBase, -456, 0);                   /* OwnBlitter */
    /* Every one of the game's off, not only the master: it has RBF on (SetupInterrupts), which
     * exec has no handler for -- its level 5 jumped to 0. */
    CUSTOM16(INTENA_W) = 0x7FFF;
    CUSTOM16(INTREQ_W) = 0x7FFF;
    VECTOR(1) = S_SavedInt1; VECTOR(2) = S_SavedInt2; VECTOR(3) = S_SavedInt3;
    VECTOR(4) = S_SavedInt4; VECTOR(5) = S_SavedInt5;
    task = CALL(SYSBASE, -294, .a1 = 0);            /* FindTask(0): its stack is ours */
    s_oldLower = *(uint32_t *)(task + 58); s_oldUpper = *(uint32_t *)(task + 62);
    *(uint32_t *)(task + 58) = U(s_swos_stack); *(uint32_t *)(task + 62) = U(s_swos_stack) + SWOS_STACK_BYTES;
    s_vertb = (ExecInterrupt){ .type = 2, .pri = 9, .name = "OpenSWOS", .code = vertb_server };
    s_blit  = (ExecInterrupt){ .type = 2, .name = "OpenSWOS", .code = blit_handler };
    s_oldBlit = CALL(SYSBASE, -162, .d0 = INTB_BLIT, .a1 = U(&s_blit));    /* SetIntVector */
    CALL(SYSBASE, -168, .d0 = INTB_VERTB, .a1 = U(&s_vertb));              /* AddIntServer */
    cia_masks_back();
    g_osAlive = 1;
    CUSTOM16(INTENA_W) = (uint16_t)((S_SavedIntEna & ~0x0040u) | 0xC020u);
    input_open();
}

void OsAlive_Leave(void)
{
    uint32_t task;
    if (!g_osAlive)
        return;
    input_close();
    g_stepInput = 0;
    while (CUSTOM16(0x002) & 0x4000) ;              /* the last blit */
    CUSTOM16(INTENA_W) = 0x0040;
    CALL(SYSBASE, -174, .d0 = INTB_VERTB, .a1 = U(&s_vertb));              /* RemIntServer */
    CALL(SYSBASE, -162, .d0 = INTB_BLIT, .a1 = s_oldBlit);
    if (S_GfxBase)
        CALL(S_GfxBase, -462, 0);                   /* DisownBlitter */
    task = CALL(SYSBASE, -294, .a1 = 0);
    *(uint32_t *)(task + 58) = s_oldLower; *(uint32_t *)(task + 62) = s_oldUpper;
    g_osAlive = 0;
}

/* ---- the test: one datagram a frame to 127.0.0.1:19777 (FS-UAE's host), and a timer ---- */
static uint32_t s_sock, s_timerIo;
static int32_t  s_fd = -1;
static uint32_t s_n[8];     /* sent, answered, wrong, worst round trip (frames), timer ticks, dispatches */
static struct { uint16_t family, port; uint32_t addr, zero[2]; } s_to = { 2, 19777, 0x7F000001, { 0, 0 } };

static void timer_start(void)
{
    *(uint16_t *)(s_timerIo + 28) = 9;              /* TR_ADDREQUEST, 100 ms */
    *(uint32_t *)(s_timerIo + 32) = 0;
    *(uint32_t *)(s_timerIo + 36) = 100000;
    CALL(SYSBASE, -462, .a1 = s_timerIo);           /* SendIO */
}

int32_t OsAlive_TestStart(void)
{
    static uint32_t on = 1;
    const uint32_t port = CALL(SYSBASE, -666, 0);   /* CreateMsgPort */
    s_timerIo = CALL(SYSBASE, -654, .a0 = port, .d0 = 40);
    if (CALL(SYSBASE, -444, .a0 = U("timer.device"), .d0 = 0, .a1 = s_timerIo, .d1 = 0))
        return 1;
    timer_start();
    s_n[6] = *(uint32_t *)(SYSBASE + 284);          /* DispCount */
    s_sock = CALL(SYSBASE, -552, .a1 = U("bsdsocket.library"), .d0 = 0);
    if (!s_sock)
        return 2;
    s_fd = (int32_t)CALL(s_sock, -30, .d0 = 2, .d1 = 2, .d2 = 0);
    if (s_fd < 0)
        return 3;
    CALL(s_sock, -114, .d0 = (uint32_t)s_fd, .d1 = 0x8004667Eu, .a0 = U(&on));  /* FIONBIO */
    return 0;
}

void OsAlive_TestFrame(uint32_t frame, uint32_t hash)
{
    uint32_t m[4] = { 0x46524D45, frame, hash, 0 }, r[4];
    if (s_fd >= 0) {
        if (CALL(s_sock, -60, .d0 = (uint32_t)s_fd, .a0 = U(m), .d1 = 16, .d2 = 0, .a1 = U(&s_to), .d3 = 16) == 16)
            s_n[0]++;
        while (CALL(s_sock, -78, .d0 = (uint32_t)s_fd, .a0 = U(r), .d1 = 16, .d2 = 0) == 16) {
            s_n[1]++;
            if (r[0] != 0x46524D45 || r[3] != (r[1] ^ r[2])) s_n[2]++;
            else if (frame - r[1] > s_n[3]) s_n[3] = frame - r[1];
        }
    }
    {   /* the keyboard: S typed through input.device for 5 frames in 50, and read back */
        static InputEvent ev;
        uint8_t in[2];
        if (s_inputIo && (frame % 50 == 10 || frame % 50 == 15)) {
            ev = (InputEvent){ .cls = 1, .code = (uint16_t)(frame % 50 == 10 ? 0x21 : 0xA1) };
            input_command(11, U(&ev), sizeof ev);   /* IND_WRITEEVENT */
        }
        OsAlive_ReadInput(in);
        if (in[1] == _keycodeLut[0x21]) s_n[7]++;
        else if (in[1]) s_n[7] += 0x10000;
    }
    if (s_timerIo && CALL(SYSBASE, -468, .a1 = s_timerIo)) {    /* CheckIO */
        CALL(SYSBASE, -474, .a1 = s_timerIo);                   /* WaitIO: off the port */
        s_n[4]++;
        timer_start();
    }
}

const uint32_t *OsAlive_TestEnd(void)
{
    s_n[5] = *(uint32_t *)(SYSBASE + 284) - s_n[6];
    if (s_timerIo) {
        CALL(SYSBASE, -480, .a1 = s_timerIo);       /* AbortIO */
        CALL(SYSBASE, -474, .a1 = s_timerIo);
        CALL(SYSBASE, -450, .a1 = s_timerIo);       /* CloseDevice */
        s_timerIo = 0;
    }
    if (s_fd >= 0) CALL(s_sock, -120, .d0 = (uint32_t)s_fd);
    if (s_sock) CALL(SYSBASE, -414, .a1 = s_sock);
    s_fd = -1; s_sock = 0;
    return s_n;
}

#endif
