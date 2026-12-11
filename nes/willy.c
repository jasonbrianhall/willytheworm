/*
 * Willy the Worm - NES port in C for cc65 (NROM-256, mapper 0)
 *
 * Ported from the C++ version at
 *   https://github.com/jasonbrianhall/willytheworm/tree/main/cpp
 * (original game by Alan Farmer, 1985). Written as a test ROM for nes2cpp.
 *
 * The 40x25 playfield is wider than the screen, so it spans two nametables
 * (vertical mirroring) and scrolls sideways to follow Willy; crt0.s does a
 * sprite-0 split so the status bar stays still.
 *
 * Build:
 *   python3 make_assets.py
 *   cl65 -t nes -Oirs -C nrom256.cfg -o willy.nes crt0.s willy.c
 *
 * Controls: D-pad run/climb, A jump, B stop, Start pause.
 * Title: Up/Down = starting level, Select = new levels (32) or the
 * original 1985 levels (8), Start = play.
 */

#include <string.h>

typedef unsigned char u8;
typedef signed char   s8;
typedef unsigned int  u16;

/* ---- hardware -------------------------------------------------------- */
#define PPU_CTRL   (*(volatile u8 *)0x2000)
#define PPU_MASK   (*(volatile u8 *)0x2001)
#define PPU_STATUS (*(volatile u8 *)0x2002)
#define PPU_SCROLL (*(volatile u8 *)0x2005)
#define PPU_ADDR   (*(volatile u8 *)0x2006)
#define PPU_DATA   (*(volatile u8 *)0x2007)
#define OAM_ADDR   (*(volatile u8 *)0x2003)
#define OAM_DMA    (*(volatile u8 *)0x4014)
#define APU(n)     (*(volatile u8 *)(0x4000 + (n)))
#define JOY1       (*(volatile u8 *)0x4016)
#define OAM        ((u8 *)0x0200)

#define BTN_A     0x80
#define BTN_B     0x40
#define BTN_SEL   0x20
#define BTN_START 0x10
#define BTN_UP    0x08
#define BTN_DOWN  0x04
#define BTN_LEFT  0x02
#define BTN_RIGHT 0x01

/* ---- shared with crt0.s --------------------------------------------- */
extern u8 frame, nmi_ready, ppu_on, split_on, scroll_x, pal_bg, vq_len;
extern u8 status_buf[64];
#pragma zpsym("frame")
#pragma zpsym("nmi_ready")
#pragma zpsym("ppu_on")
#pragma zpsym("split_on")
#pragma zpsym("scroll_x")
#pragma zpsym("pal_bg")
#pragma zpsym("vq_len")
#pragma zpsym("status_buf")
extern u8 vq_hi[8], vq_lo[8], vq_t[8];
void wait_nmi(void);
void wait_frame(void);

/* ---- tiles (CHR index == grid code, see make_assets.py) ----------------- */
#define T_LINE    0x01
#define T_MASK    0x02
#define T_EMPTY   0x20
#define T_WILLYR  0x80
#define T_PRESENT 0x82
#define T_LADDER  0x83
#define T_TACK    0x84
#define T_UPSPR   0x85
#define T_SIDESPR 0x86
#define T_BALL    0x87
#define T_BELL    0x88
#define T_PIPE_LO 0xB3          /* PIPE1  */
#define T_PIPE18  0xC4          /* breaks when Willy walks off it */
#define T_PIPE_HI 0xDA          /* PIPE40 */
#define T_PIT     0xFE
#define IS_PIPE(t) ((u8)((t) - T_PIPE_LO) <= (T_PIPE_HI - T_PIPE_LO))

#define ROWS        25          /* W_ROWS: visible/walkable */
#define GRIDROWS    26          /* W_MAXROWS: row 25 is the floor */
#define COLS        40
#define MAXBALLS    9
#define TICK_FRAMES 6           /* 10 Hz logic, like the C++ tick_rate */
#define FIRST_ROW   4           /* nametable row of grid row 0 */
#define NEWLIFE     2000

enum { ST_TITLE, ST_PLAY, ST_DEAD, ST_WIN, ST_OVER };

#include "levels.h"

/* ---- sound: (period lo, period hi, frames); 0,0 = rest; 0 frames = end -- */
#define PER(f)  (1789773UL / (16UL * (f)) - 1)
#define N(f, n) (u8)(PER(f) & 0xFF), (u8)(PER(f) >> 8), n
#define REST(n) 0, 0, n
#define END     0, 0, 0

static const u8 sfx_win[] = {
    N(2000,3), REST(2), N(2000,3), REST(2), N(2000,3), REST(2),
    N(2000,3), REST(2), N(2000,3), REST(2), END };
static const u8 sfx_splat[] = {
    N(800,1), N(760,1), N(720,1), N(680,1), N(640,1), N(600,1), N(560,1),
    N(520,1), N(480,1), N(440,1), N(400,1), N(360,1), N(320,1), N(280,1),
    N(240,1), N(200,1), N(160,1), N(120,1), N(80,1), REST(4), END };
static const u8 sfx_pts[]  = { N(1200,1), N(1660,1), END };
static const u8 sfx_life[] = {
    N(500,1), N(600,1), N(700,1), N(800,1), N(900,1), N(1000,1),
    N(1100,1), N(1200,1), N(1300,1), N(1400,1), N(1500,1), END };
/* climb/jump blip for row r: (25-r)*100 Hz, 6 bytes per row */
#define CL(f) N(f,1), END
static const u8 sfx_climb[] = {
    CL(2500), CL(2400), CL(2300), CL(2200), CL(2100), CL(2000), CL(1900),
    CL(1800), CL(1700), CL(1600), CL(1500), CL(1400), CL(1300), CL(1200),
    CL(1100), CL(1000), CL(900),  CL(800),  CL(700),  CL(600),  CL(500),
    CL(400),  CL(300),  CL(200),  CL(100),  REST(1), END };

static const u8 palette[32] = {
    0x02,0x30,0x30,0x30, 0x02,0x30,0x30,0x30, 0x02,0x30,0x30,0x30, 0x02,0x30,0x30,0x30,
    0x02,0x30,0x02,0x30, 0x02,0x30,0x02,0x30, 0x02,0x30,0x02,0x30, 0x02,0x30,0x02,0x30 };

static const char status_tmpl[] =
    "  SCORE 000000      BONUS 0000  "
    "  LEVEL 00   WORMS 00           ";

/* willy.py's score_desc, wrapped to 32 columns (up to 3 lines) */
static const char * const score_desc[7][3] = {
    { "Didn't you even read the", "instructions?", 0 },
    { "If you can't say anything", "nice...", 0 },
    { "Okay. Maybe you're not so bad", "after all.", 0 },
    { "Wow! Absolutely mediocre!", 0, 0 },
    { "Pretty darn good, for a", "vertebrate!", 0 },
    { "Well done! Do you often eat", "garbage?", 0 },
    { "Absolutely fantastic! You", "should consider a career as", "an earthworm!" },
};

/* ---- state ------------------------------------------------------------ */
static u8 grid[GRIDROWS * COLS];
#define G(i) (grid + (i) * COLS)
static u8 * const rowptr[GRIDROWS] = {
    G(0),  G(1),  G(2),  G(3),  G(4),  G(5),  G(6),  G(7),  G(8),
    G(9),  G(10), G(11), G(12), G(13), G(14), G(15), G(16), G(17),
    G(18), G(19), G(20), G(21), G(22), G(23), G(24), G(25) };

static u8 score[6];             /* decimal digits, [0] = hundred thousands */
static u8 hiscore[6];
static u8 bonus[4];             /* decimal digits, [0] = thousands */
static u8 b_row[MAXBALLS], b_col[MAXBALLS];
static s8 b_dir[MAXBALLS];      /* 0 none, 1 right, -1 left */

#pragma bss-name(push, "ZEROPAGE")
static u8 state, timer, paused, pack, level, nlevels, start_level;
static u8 pad, pad_prev, pad_new;
static u16 seed;
static const u8 *sfx_ptr;
static u8 sfx_timer;
/* Willy, mirroring WillyWoprState */
static u8 wy, wx, pwy, pwx, wdir;   /* wdir: 0 right, 1 left (= tile offset) */
static s8 vy;                       /* willy_velocity_y */
static u8 jumping, fall, moving, grab, up_held, down_held;
static s8 mdir;                     /* continuous_direction: 1 / -1 */
static s8 lives;
static u16 life_add;
static u8 maxb, nballs, bcount, tickc, spawn_t, spawn_d, pit_r, pit_c, cam_t;
static u8 i, j, t, k;               /* scratch */
#pragma bss-name(pop)

/* ---- helpers ---------------------------------------------------------- */
static u8 rand8(void)
{
    for (k = 0; k < 8; ++k)
        seed = (seed & 0x8000) ? (seed << 1) ^ 0x39 : (seed << 1);
    return (u8)seed;
}

static void play_sfx(const u8 *p)
{
    sfx_ptr = p;
    sfx_timer = 0;
}

static void sound_update(void)
{
    if (!sfx_ptr) return;
    if (sfx_timer && --sfx_timer) return;
    if (!sfx_ptr[2]) {
        APU(0) = 0x30;
        sfx_ptr = 0;
        return;
    }
    sfx_timer = sfx_ptr[2];
    if (sfx_ptr[0] | sfx_ptr[1]) {
        APU(0) = 0xB8;                  /* 50% duty, constant volume 8 */
        APU(1) = 0x08;
        APU(2) = sfx_ptr[0];
        APU(3) = sfx_ptr[1] | 0x08;
    } else {
        APU(0) = 0x30;
    }
    sfx_ptr += 3;
}

static void snd_climb(u8 row)
{
    if (row > 25) row = 25;
    play_sfx(sfx_climb + row * 6);
}

/* wg(): out of range reads as EMPTY */
static u8 __fastcall__ gt(u8 r, u8 c)
{
    if (r >= GRIDROWS || c >= COLS) return T_EMPTY;
    return rowptr[r][c];
}

/* ws(): also queues the nametable write for the NMI */
static void st(u8 r, u8 c, u8 tile)
{
    u16 a;
    rowptr[r][c] = tile;
    if (r >= ROWS || vq_len >= 8) return;
    a = 0x2000 + (r + FIRST_ROW) * 32 + (c & 31);
    if (c >= 32) a += 0x400;        /* columns 32-39: second nametable */
    vq_hi[vq_len] = a >> 8;
    vq_lo[vq_len] = (u8)a;
    vq_t[vq_len] = tile;
    ++vq_len;
}

static u8 __fastcall__ can_move(u8 r, u8 c)
{
    if (r >= ROWS || c >= COLS) return 0;
    return !IS_PIPE(rowptr[r][c]);
}

static u8 on_solid(u8 ladder_counts)
{
    if (wy >= GRIDROWS - 1) return 1;
    if (ladder_counts && gt(wy, wx) == T_LADDER) return 1;
    return IS_PIPE(gt(wy + 1, wx));
}

static void add_digit(u8 v, u8 x)
{
    for (;;) {
        v += score[x];
        if (v < 10) { score[x] = v; return; }
        score[x] = v - 10;
        if (x == 0) { memset(score, 9, 6); return; }
        --x;
        v = 1;
    }
}

static void dec_bonus(void)         /* bonus -= 10 */
{
    for (i = 2; i != 0xFF; --i) {
        if (bonus[i]) { --bonus[i]; return; }
        bonus[i] = 9;
    }
    memset(bonus, 0, 4);
}

static void die(void)
{
    --lives;
    play_sfx(sfx_splat);
    state = ST_DEAD;
    timer = 60;
}

static void complete(void)
{
    for (i = 4; i-- != 0; )
        add_digit(bonus[i], i + 2);
    play_sfx(sfx_win);
    state = ST_WIN;
    timer = 48;
}

static void do_jump(void)
{
    if (vy) return;
    t = gt(wy, wx);
    if (t == T_UPSPR || t == T_LADDER || IS_PIPE(gt(wy + 1, wx)) || wy == GRIDROWS - 1) {
        jumping = 1;
        vy = (t == T_UPSPR) ? -4 : -3;
        snd_climb(wy ? wy - 1 : 0);
    }
}

static void land_reset(void)
{
    if (fall > 1) snd_climb(wy);
    fall = 0;
    vy = 0;
    jumping = 0;
}

/* nearest column with a ladder at Willy's row or row wy+drow, left first.
   filt: 0 both ways, 1 right only, -1 left only. 255 = none. */
static u8 seek_ladder(s8 filt, s8 drow)
{
    u8 r2 = wy + drow, dc, nc;
    if (r2 >= ROWS) r2 = 255;
    for (dc = 1; dc < COLS; ++dc) {
        if (filt != 1 && wx >= dc) {
            nc = wx - dc;
            if (gt(wy, nc) == T_LADDER || gt(r2, nc) == T_LADDER) return nc;
        }
        if (filt != -1) {
            nc = wx + dc;
            if (nc < COLS && (gt(wy, nc) == T_LADDER || gt(r2, nc) == T_LADDER)) return nc;
        }
    }
    return 255;
}

static u8 step_toward(u8 col)
{
    u8 nx = col > wx ? wx + 1 : wx - 1;
    if (!can_move(wy, nx)) return 0;
    wdir = col < wx;
    wx = nx;
    return 1;
}

/* ---- ww_tick (the C++ port's default, non-authentic rules) ------------ */
static void tick(void)
{
    u8 on_lad, moved, was_air, snap, lo, hi;

    /* bonus countdown: 10 points every 15 ticks */
    if (++bcount == 15) {
        bcount = 0;
        dec_bonus();
        if (!(bonus[0] | bonus[1] | bonus[2])) { die(); return; }
    }

    pwy = wy; pwx = wx;
    moved = 0;
    on_lad = gt(wy, wx) == T_LADDER;

    /* up: climb, or walk towards the nearest ladder */
    if (up_held) {
        if (on_lad) moving = 0;
        if (wy) {
            if (gt(wy - 1, wx) == T_LADDER && can_move(wy - 1, wx)) {
                --wy; vy = 0; moving = 0; moved = 1;
                snd_climb(wy);
            } else if (!on_lad && vy == 0 && on_solid(1)) {
                k = seek_ladder(moving ? mdir : 0, -1);
                if (k != 255) moved = step_toward(k);
            }
        }
    }
    /* down */
    if (down_held && !moved && wy < ROWS - 1) {
        if (can_move(wy + 1, wx) && (on_lad || gt(wy + 1, wx) == T_LADDER)) {
            ++wy; vy = 0; moving = 0; moved = 1;
            snd_climb(wy);
        } else if (!on_lad) {
            k = seek_ladder(0, 1);
            if (k != 255 && on_solid(1)) moved = step_toward(k);
        }
    }

    /* running persists through jumps */
    if (!moved && moving) {
        k = wx + mdir;
        if (can_move(wy, k)) wx = k;
        else moving = 0;
    }

    /* gravity / jump */
    on_lad = gt(wy, wx) == T_LADDER;
    was_air = vy != 0;
    snap = on_lad && was_air && grab;   /* a press in mid-air grabs a ladder */
    if (snap) { vy = 0; jumping = 0; moving = 0; }
    grab = 0;
    if (!(on_lad && (snap || !was_air))) {
        if (vy < 0) {
            if (can_move(wy - 1, wx)) --wy;
            ++vy;
            fall = 0;
        } else if (!on_solid(0)) {
            if (vy < 100) ++vy;
            if (can_move(wy + 1, wx)) { ++wy; ++fall; }
        } else if (vy > 0 || jumping) {
            land_reset();
            if (moving) {               /* landing doesn't cost a step */
                k = wx + mdir;
                if (can_move(wy, k)) wx = k;
            }
        }
    } else {
        land_reset();
    }

    /* walking off PIPE18 breaks it */
    if (pwx != wx && pwy + 1 < ROWS && gt(pwy + 1, pwx) == T_PIPE18) {
        st(pwy + 1, pwx, T_EMPTY);
        add_digit(5, 4);
    }

    /* balls: same cell, or passed through each other vertically */
    lo = pwy < wy ? pwy : wy;
    hi = pwy < wy ? wy : pwy;
    for (j = 0; j < nballs; ++j) {
        if (gt(b_row[j], b_col[j]) == T_PIT || b_col[j] != wx) continue;
        if (b_row[j] == wy || (b_row[j] > lo && b_row[j] < hi)) { die(); return; }
    }

    /* tiles */
    t = gt(wy, wx);
    if (t == T_TACK) { die(); return; }
    if (t == T_BELL) { complete(); return; }
    if (t == T_PRESENT) {
        st(wy, wx, T_EMPTY);
        add_digit(1, 3);
        life_add += 100;
        if (life_add >= NEWLIFE) {
            life_add -= NEWLIFE;
            ++lives;
            play_sfx(sfx_life);
        } else {
            play_sfx(sfx_pts);
        }
    } else if (t == T_UPSPR) {          /* always bounces, even mid-air */
        jumping = 1;
        vy = -4;
        fall = 0;
        snd_climb(wy ? wy - 1 : 0);
    } else if (t == T_SIDESPR) {
        if (moving) { mdir = -mdir; wdir = mdir < 0; }
        else wdir ^= 1;
    }

    /* jumping over a ball: 20 points */
    if (jumping || vy) {
        for (i = 1; i < 5 && wy + i < ROWS; ++i)
            for (j = 0; j < nballs; ++j)
                if (b_row[j] == wy + i && b_col[j] == wx) {
                    add_digit(2, 4);
                    play_sfx(sfx_pts);
                    break;
                }
    }

    /* ---- update_balls ---- */
    for (j = 0; j < nballs; ++j)        /* other pits feed the main one */
        if (gt(b_row[j], b_col[j]) == T_PIT && (b_row[j] != pit_r || b_col[j] != pit_c)) {
            b_row[j] = pit_r; b_col[j] = pit_c; b_dir[j] = 0;
        }
    for (j = 0; j < nballs; ++j) {
        if (b_row[j] >= ROWS) continue;
        if (!IS_PIPE(gt(b_row[j] + 1, b_col[j]))) {
            ++b_row[j];                 /* fall */
            b_dir[j] = 0;
            continue;
        }
        if (!b_dir[j]) b_dir[j] = (rand8() & 1) ? 1 : -1;
        if (b_dir[j] > 0) {
            if (b_col[j] + 1 < COLS && !IS_PIPE(gt(b_row[j], b_col[j] + 1))) ++b_col[j];
            else b_dir[j] = -1;
        } else {
            if (b_col[j] > 0 && !IS_PIPE(gt(b_row[j], b_col[j] - 1))) --b_col[j];
            else b_dir[j] = 1;
        }
    }

    /* a ball rolled onto Willy */
    if (gt(wy, wx) == T_PIT) return;
    for (j = 0; j < nballs; ++j)
        if (b_row[j] == wy && b_col[j] == wx && gt(b_row[j], b_col[j]) != T_PIT) { die(); return; }
}

/* ---- screens ---------------------------------------------------------- */
static void ppu_off(void)
{
    ppu_on = 0;
    split_on = 0;
    wait_frame();
    PPU_MASK = 0;
}

static void ppu_enable(void)
{
    wait_frame();
    PPU_CTRL = 0x80;
    t = PPU_STATUS;
    PPU_SCROLL = 0;
    PPU_SCROLL = 0;
    PPU_MASK = 0x1E;
    ppu_on = 1;
}

static void vram_addr(u16 a)
{
    PPU_ADDR = a >> 8;
    PPU_ADDR = (u8)a;
}

static void clear_screen(void)          /* both nametables, palette, sprites */
{
    u16 n;
    t = PPU_STATUS;
    vram_addr(0x2000);
    for (n = 0; n < 0x800; ++n) PPU_DATA = 0;
    vram_addr(0x3F00);
    for (i = 0; i < 32; ++i) PPU_DATA = palette[i];
    memset(OAM, 0xFF, 256);
    pal_bg = 0x02;
}

static void text_at(u8 row, u8 col, const char *s)
{
    vram_addr(0x2000 + row * 32 + col);
    while (*s) PPU_DATA = *s++;
}

static void text_center(u8 row, const char *s)
{
    text_at(row, (32 - strlen(s)) / 2, s);
}

static void digits6(u8 row, u8 col, const u8 *d)
{
    vram_addr(0x2000 + row * 32 + col);
    for (i = 0; i < 6; ++i) PPU_DATA = '0' + d[i];
}

static void title_choice(void);

static void show_title(void)
{
    ppu_off();
    clear_screen();
    text_center(3, "WILLY THE WORM");
    vram_addr(0x2000 + 3 * 32 + 7);  PPU_DATA = T_WILLYR;
    vram_addr(0x2000 + 3 * 32 + 24); PPU_DATA = T_BELL;
    text_center(5, "By Jason Hall");
    text_center(6, "(original by Alan Farmer 1985)");
    text_at(9,  1, "Meet Willy the Worm. Willy is");
    text_at(10, 1, "a fun-loving invertebrate who");
    text_at(11, 1, "likes to climb ladders, bounce");
    text_at(12, 1, "on springs, and find his");
    text_at(13, 1, "presents. But more than");
    text_at(14, 1, "anything, Willy loves to ring");
    text_at(15, 1, "bells!");
    text_at(17, 1, "D-pad: run and climb");
    text_at(18, 1, "A: jump  B: stop  START: pause");
    text_at(20, 1, "Don't let Willy step on a tack");
    text_at(21, 1, "or get run over by a ball!");
    text_at(23, 1, "UP/DOWN - starting level");
    text_at(24, 1, "SELECT  - new / 1985 levels");
    text_at(25, 1, "START   - play");
    text_at(27, 2, "LEVEL SET:        LEVEL:");
    text_at(28, 4, "HIGH SCORE");
    digits6(28, 15, hiscore);
    if (!start_level) start_level = 1;
    nlevels = pack ? LVOLD_COUNT : LVNEW_COUNT;
    scroll_x = 0;
    state = ST_TITLE;
    title_choice();
    APU(0) = 0x30;
    ppu_enable();
}

/* The level-select line (row 27) while rendering is on: queue the six
   changing characters for the NMI. */
static void title_queue(u8 n, u8 col, u8 ch)
{
    vq_hi[n] = 0x23;                    /* row 27 = $2360 */
    vq_lo[n] = 0x60 + col;
    vq_t[n] = ch;
}

static void title_choice(void)
{
    static const char names[2][5] = { "NEW ", "1985" };
    const char *name = names[pack];
    vq_len = 0;
    title_queue(0, 13, name[0]);
    title_queue(1, 14, name[1]);
    title_queue(2, 15, name[2]);
    title_queue(3, 16, name[3]);
    title_queue(4, 27, '0' + start_level / 10);
    title_queue(5, 28, '0' + start_level % 10);
    vq_len = 6;
}

static void show_game_over(void)
{
    u8 newhi = memcmp(score, hiscore, 6) > 0;
    if (newhi) memcpy(hiscore, score, 6);
    ppu_off();
    clear_screen();
    text_center(7, "GAME OVER");
    text_at(10, 9, "SCORE");
    digits6(10, 16, score);
    k = (score[0] | score[1]) ? 6 : score[2];
    if (k > 6) k = 6;
    for (j = 0; j < 3 && score_desc[k][j]; ++j)
        text_center(13 + j, score_desc[k][j]);
    if (newhi) text_center(17, "NEW HIGH SCORE!");
    text_at(20, 4, "HIGH SCORE");
    digits6(20, 16, hiscore);
    text_center(25, "PRESS START");
    state = ST_OVER;
    ppu_enable();
}

static void build_status(void);
static void build_oam(void);

static void camera_target(void)         /* keep Willy centred; scroll 0..64 */
{
    if (wx < 16) cam_t = 0;
    else if (wx >= 24) cam_t = 64;
    else cam_t = wx * 8 - 124;
}

static void draw_level(void)
{
    ppu_off();
    clear_screen();
    for (i = 0; i < ROWS; ++i) {
        const u8 *row = rowptr[i];
        vram_addr(0x2000 + (i + FIRST_ROW) * 32);
        for (j = 0; j < 32; ++j) PPU_DATA = row[j];
        vram_addr(0x2400 + (i + FIRST_ROW) * 32);
        for (; j < COLS; ++j) PPU_DATA = row[j];
    }
    vram_addr(0x2060);                  /* separator under the status bar */
    for (j = 0; j < 32; ++j) PPU_DATA = T_LINE;
    build_status();
    build_oam();
    OAM_ADDR = 0;
    OAM_DMA = 0x02;
    ppu_enable();
    split_on = 1;
}

static void load_level(void)
{
    const u8 *src = pack ? lvold[level - 1] : lvnew[level - 1];
    u8 *dst = grid;
    u8 n;
    wy = src[0]; wx = src[1]; pit_r = src[2]; pit_c = src[3];
    src += 4;
    while ((n = *src++) != 0) {         /* (count, tile) runs */
        t = *src++;
        memset(dst, t, n);
        dst += n;
    }
    wdir = 0; vy = 0; jumping = 0; fall = 0; moving = 0; grab = 0; mdir = 1;
    nballs = 0; bcount = 0; tickc = 0; spawn_t = 0; spawn_d = 60; paused = 0;
    vq_len = 0;
    bonus[0] = 1; bonus[1] = bonus[2] = bonus[3] = 0;
    state = ST_PLAY;
    camera_target();
    scroll_x = cam_t;
    draw_level();
}

static void start_game(void)
{
    nlevels = pack ? LVOLD_COUNT : LVNEW_COUNT;
    memset(score, 0, 6);
    life_add = 0;
    lives = 5;
    maxb = 6;
    level = start_level;
    load_level();
}

/* ---- per-frame -------------------------------------------------------- */
static void read_pad(void)
{
    pad_prev = pad;
    JOY1 = 1;
    JOY1 = 0;
    pad = 0;
    for (i = 0; i < 8; ++i) pad = (pad << 1) | (JOY1 & 1);
    pad_new = pad & ~pad_prev;
}

static void go(s8 d)
{
    moving = 1;
    mdir = d;
    wdir = d < 0;
}

static void state_play(void)
{
    if (pad_new & BTN_START) { paused ^= 1; APU(0) = 0x30; }
    if (paused) return;

    /* input, like willy_game_on_key_press / keyup */
    if (pad_new && (vy || jumping)) grab = 1;
    if (pad_new & BTN_A) do_jump();
    if (pad_new & BTN_B) { moving = 0; vy = 0; jumping = 0; }
    if (pad_new & BTN_LEFT) go(-1);
    if (pad_new & BTN_RIGHT) go(1);
    t = pad_prev & ~pad;                /* released */
    if ((t & BTN_LEFT) && mdir < 0) moving = 0;
    if ((t & BTN_RIGHT) && mdir > 0) moving = 0;
    if (!moving) {                      /* key repeat after a wall/ladder */
        if (pad & BTN_LEFT) go(-1);
        else if (pad & BTN_RIGHT) go(1);
    }
    up_held = pad & BTN_UP;
    down_held = pad & BTN_DOWN;

    /* ball spawning, every 0.5-2 s while under the limit */
    ++spawn_t;
#ifndef NOBALLS                         /* NOBALLS: test builds only */
    if (pit_r != 0xFF && nballs < maxb && spawn_t >= spawn_d) {
        spawn_t = 0;
        spawn_d = 30 + (rand8() & 63) + (rand8() & 31);
        b_row[nballs] = pit_r;
        b_col[nballs] = pit_c;
        b_dir[nballs] = 0;
        ++nballs;
    }
#endif

    if (++tickc >= TICK_FRAMES) {
        tickc = 0;
        tick();
    }
}

static void run_state(void)
{
    switch (state) {
    case ST_TITLE:
        rand8();                        /* stir the generator */
        if (pad_new & BTN_START) { start_game(); break; }
        if (pad_new & BTN_SEL) {        /* switch level set */
            pack ^= 1;
            nlevels = pack ? LVOLD_COUNT : LVNEW_COUNT;
            if (start_level > nlevels) start_level = nlevels;
        } else if (pad_new & (BTN_UP | BTN_RIGHT)) {
            start_level = start_level >= nlevels ? 1 : start_level + 1;
        } else if (pad_new & (BTN_DOWN | BTN_LEFT)) {
            start_level = start_level <= 1 ? nlevels : start_level - 1;
        } else break;
        title_choice();
        break;
    case ST_PLAY:
        state_play();
        break;
    case ST_DEAD:                       /* white burst fading back to blue */
        --timer;
        pal_bg = timer >= 52 ? 0x30 : timer >= 44 ? 0x21 : timer >= 36 ? 0x11
               : timer >= 28 ? 0x01 : 0x02;
        if (!timer) {
            if (lives < 0) show_game_over();
            else load_level();
        }
        break;
    case ST_WIN:
        if (--timer) break;
        if (++level > nlevels) {        /* round again with two more balls */
            level = 1;
            maxb += 2;
            if (maxb > MAXBALLS) maxb = MAXBALLS;
        }
        load_level();
        break;
    case ST_OVER:
        if (pad_new & (BTN_START | BTN_A)) show_title();
        break;
    }
}

static void put2(u8 pos, u8 v)
{
    status_buf[pos] = '0' + v / 10;
    status_buf[pos + 1] = '0' + v % 10;
}

static void build_status(void)
{
    memcpy(status_buf, status_tmpl, 64);
    for (i = 0; i < 6; ++i) status_buf[8 + i] = '0' + score[i];
    for (i = 0; i < 4; ++i) status_buf[26 + i] = '0' + bonus[i];
    put2(32 + 8, level);
    put2(32 + 19, lives < 0 ? 0 : lives > 99 ? 99 : lives);
    if (paused) memcpy(status_buf + 32 + 24, "PAUSED", 6);
}

/* grid column -> screen x; 0 if off screen (column 0 is never off screen
   at scroll 0, and x=0 is otherwise unused) */
static u8 col_x;
static u8 __fastcall__ col_to_x(u8 c)
{
    u16 x = c * 8 - scroll_x;
    if (x >= 256) return 0;
    col_x = (u8)x;
    return 1;
}

static void build_oam(void)
{
    u8 o = 4;
    memset(OAM, 0xFF, 256);
    OAM[0] = 23; OAM[1] = T_LINE; OAM[2] = 0; OAM[3] = 200;   /* sprite 0 */
    if (state != ST_DEAD && col_to_x(wx)) {
        OAM[4] = OAM[8] = wy * 8 + FIRST_ROW * 8 - 1;
        OAM[5] = T_WILLYR + wdir;
        OAM[9] = T_MASK;                /* hides the tile under Willy */
        OAM[6] = OAM[10] = 0;
        OAM[7] = OAM[11] = col_x;
        o = 12;
    }
    for (j = 0; j < nballs; ++j) {
        if (b_row[j] >= ROWS || gt(b_row[j], b_col[j]) == T_PIT) continue;
        if (state != ST_DEAD && b_row[j] == wy && b_col[j] == wx) continue;
        if (!col_to_x(b_col[j])) continue;
        OAM[o] = b_row[j] * 8 + FIRST_ROW * 8 - 1;
        OAM[o + 1] = T_BALL;
        OAM[o + 2] = 0;
        OAM[o + 3] = col_x;
        o += 4;
    }
}

static void build_frame(void)
{
    if (state == ST_TITLE || state == ST_OVER) return;
    camera_target();
    if (scroll_x < cam_t) scroll_x += 2;
    else if (scroll_x > cam_t) scroll_x -= 2;
    build_status();
    build_oam();
}

void main(void)
{
    APU(0x15) = 0x01;                   /* pulse 1 only */
    APU(0) = 0x30;
    APU(1) = 0x08;
    seed = 0x5CA7;
    show_title();
    for (;;) {
        read_pad();
        run_state();
        build_frame();
        sound_update();
        wait_nmi();
    }
}
