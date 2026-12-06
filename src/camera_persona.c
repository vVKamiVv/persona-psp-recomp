/* See camera_persona.h. The dungeon struct (its address at 0x08CCBD5C) holds
 * the camera as an eye at +0x00 and a point looked at at +0x0C, with the up
 * vector at +0x18; the dungeon draw (0x08854448) sets VIEW to RotZ(roll) then
 * sceGumLookAt on them, roll being the float at 0x08A5DD0C. */

#include "camera_persona.h"

#include <psprecomp/mem.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DUNGEON_PTR 0x08CCBD5Cu
#define ROLL        0x08A5DD0Cu
#define TURN_K      0x08A5DD40u /* two floats: the angle to radians is angle * k0 * 2 * k1 */
#define TRIG_SCALE  0x08A66358u /* a double: sin and cos are scaled by it and cut to int */
#define STAIR_WAY   0x08B93E44u /* low 4 bits: 1 a walk down the stairs, 2 up; cleared near its end */

typedef struct {
    float eye[3], at[3], up[3], roll;
} cam;

/* VIEW as the game builds it: RotZ(roll), then LookAt, in the GE's 4x3
 * column order. */
static void view_of(const cam *c, float m[12]) {
    float f[3], s[3], u[3];
    for (int i = 0; i < 3; i++) f[i] = c->at[i] - c->eye[i];
    float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int i = 0; i < 3; i++) f[i] /= l;
    s[0] = f[1] * c->up[2] - f[2] * c->up[1];
    s[1] = f[2] * c->up[0] - f[0] * c->up[2];
    s[2] = f[0] * c->up[1] - f[1] * c->up[0];
    l = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    for (int i = 0; i < 3; i++) s[i] /= l;
    u[0] = s[1] * f[2] - s[2] * f[1];
    u[1] = s[2] * f[0] - s[0] * f[2];
    u[2] = s[0] * f[1] - s[1] * f[0];
    const float row[3][3] = { { s[0], s[1], s[2] }, { u[0], u[1], u[2] }, { -f[0], -f[1], -f[2] } };
    float L[12];
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) L[k * 3 + r] = row[r][k];
        L[9 + r] = -(row[r][0] * c->eye[0] + row[r][1] * c->eye[1] + row[r][2] * c->eye[2]);
    }
    const float cs = cosf(c->roll), sn = sinf(c->roll);
    for (int k = 0; k < 4; k++) {       /* RotZ times L: rows 0 and 1 turn, row 2 stays */
        const float x = L[k * 3], y = L[k * 3 + 1];
        m[k * 3] = cs * x - sn * y;
        m[k * 3 + 1] = sn * x + cs * y;
        m[k * 3 + 2] = L[k * 3 + 2];
    }
}

static int read_cam(uint32_t d, cam *c) {
    for (int i = 0; i < 3; i++) {
        c->eye[i] = psp_read_f32(d + 4u * (uint32_t)i);
        c->at[i] = psp_read_f32(d + 0x0Cu + 4u * (uint32_t)i);
        c->up[i] = psp_read_f32(d + 0x18u + 4u * (uint32_t)i);
    }
    c->roll = psp_read_f32(ROLL);
    return c->eye[0] != c->at[0] || c->eye[2] != c->at[2];
}

/* What persona_camera_move needs: the camera as drawn and how it moves on. */
typedef struct {
    cam c;
    int turn;                   /* 0: a walk or a bump, 1: a turn */
    float to[3];                /* walk: where the eye stops; bump: where it rests */
    int bump, axis;             /* bump: 1, and the axis it moves along */
    float phase, way;           /* bump: frames into it (of 2 * BUMP_OUT), and +1 or -1 out */
    int cell[2];                /* turn: the cell, x and y */
    int angle, dir;             /* turn: the angle drawn (1024 a right angle) and its way, +1 or -1 */
    float k[2];                 /* turn: TURN_K */
    double scale;               /* turn: TRIG_SCALE */
    int steps;                  /* stairs: frames left in path, 0 if not on stairs */
    float sign[2];              /* stairs: +1 or -1, along axis and in height */
    float path[6][2];           /* stairs: along axis and in height, at each next frame */
} state;
_Static_assert(sizeof(state) <= 256, "BPR_CAMERA_STATE");

#define CELL      300.0f        /* a cell's size; its centre is at (300 x, -300 y) */
#define WALK      30.0f         /* walked per game frame: 10 frames a cell */
#define TURN_STEP 126           /* turned per game frame, of 1024 a right angle */
#define BUMP      18.0f         /* a bump moves the eye this much per game frame... */
#define BUMP_OUT  3             /* ...for 3 frames out, then 3 back (measured: RAM at each flip) */

/* The stair walk (0x08857F78) over two cells, frame by frame as drawn: the move from
 * frame k to k + 1, along the facing and in height (measured both ways at each flip;
 * the code changes the height by 15 -/+ 10 a frame, then snaps to the half-way level
 * between two drawn frames, hence the 90). Levels are 150 apart. */
#define STAIR_FRAMES 17
static const float STAIR[STAIR_FRAMES][2] = {
    { 30, 0 }, { 30, 0 }, { 30, 0 }, { 30, 0 }, { 30, 25 }, { 30, 5 }, { 30, 25 }, { 30, 5 }, { 90, 40 },
    { 30, 5 }, { 30, 25 }, { 30, 5 }, { 30, 15 }, { 30, 0 }, { 30, 0 }, { 30, 0 }, { 60, 0 },
};

/* The frame of the stair walk the eye's last move v (along axis, height) ends,
 * or 0: by the height above the last level while it climbs, by the distance to the
 * cell walked into while STAIR_WAY is set (way not 0), by the distance to the
 * end after. */
static int stair_frame(float along, float up, float level_off, int way, float to_cell, float to_end) {
    if (up != 0) {
        float h = 0;
        for (int k = 1; k <= 13; k++) {
            h += STAIR[k - 1][1];
            if (STAIR[k - 1][1] > 0 && fabsf(along - STAIR[k - 1][0]) < 0.5f && fabsf(up - STAIR[k - 1][1]) < 0.5f &&
                fabsf(fmodf(h, 150) - level_off) < 0.5f)
                return k;
        }
        return 0;
    }
    if (fabsf(along - 30) >= 0.5f) return 0;
    for (int k = 1; way && k <= 4; k++)
        if (fabsf(to_cell - (300 - 30 * k)) < 0.5f) return k;
    for (int k = 14; k <= 16; k++)
        if (fabsf(to_end - (150 - 30 * (k - 13))) < 0.5f) return k;
    return 0;
}

static int capture(void *out, int log) {
    const uint32_t d = psp_read32(DUNGEON_PTR);
    if (!d) return 0;
    const uint8_t *b = psp_mem_ptr(d + 0x24u, 0x14);
    state s;
    memset(&s, 0, sizeof s);
    if (!b || !read_cam(d, &s.c)) return 0;
    if (log) {
        fprintf(stderr, "persona camera: eye %.3f %.3f %.3f at %.3f %.3f %.3f up %.2f %.2f %.2f roll %g |",
                (double)s.c.eye[0], (double)s.c.eye[1], (double)s.c.eye[2], (double)s.c.at[0], (double)s.c.at[1],
                (double)s.c.at[2], (double)s.c.up[0], (double)s.c.up[1], (double)s.c.up[2], (double)s.c.roll);
        for (int i = 0; i < 0x14; i++) fprintf(stderr, "%s%02X", i % 2 ? "" : " ", b[i]);
        fputc('\n', stderr);
    }
    /* +0x2A x and +0x2C y: the cell; +0x30 the facing, +0x31 the one a turn
     * goes to; +0x32 the last step (1 a walk or a step right, 3 a step left,
     * 2 a bump back; it stays after the step); +0x33 turning; +0x34 the angle. */
    static float prev[3];
    static int have;
    float v[3];
    for (int i = 0; i < 3; i++) v[i] = s.c.eye[i] - prev[i];
    const int had = have;
    memcpy(prev, s.c.eye, sizeof prev);
    have = 1;
    if (b[0x33 - 0x24] == 1) {
        /* The turn (0x0885548C) sets +0x31 = (+0x30 - way) & 3 and adds 126 * way to the angle a frame. */
        s.turn = 1;
        s.dir = ((b[0x31 - 0x24] - b[0x30 - 0x24]) & 3) == 3 ? 1 : -1;
        s.angle = (int32_t)psp_read32(d + 0x34u);
        s.cell[0] = b[0x2A - 0x24];
        s.cell[1] = b[0x2C - 0x24];
        s.k[0] = psp_read_f32(TURN_K);
        s.k[1] = psp_read_f32(TURN_K + 4u);
        const uint64_t q = psp_read32(TRIG_SCALE) | (uint64_t)psp_read32(TRIG_SCALE + 4u) << 32;
        memcpy(&s.scale, &q, sizeof q);
    } else {
        /* Where the eye rests in its cell, learnt while it stands still: the game cuts sin
         * and cos to integers, so it is 3 or 4 units behind the centre depending on the
         * facing. A walk or a side step sets the new cell on its first frame and moves 30
         * a frame towards that rest; a bump (into a wall, forward or back) keeps the cell
         * and moves 18 a frame away from it and back. */
        static float rest_off[4][3];        /* per facing; learnt[f] once one was seen */
        static int learnt[4];
        const float centre[3] = { CELL * b[0x2A - 0x24], 0, -CELL * b[0x2C - 0x24] };
        const int face = b[0x30 - 0x24] & 3;
        if (had && v[0] == 0 && v[1] == 0 && v[2] == 0) {
            const float ox = s.c.eye[0] - centre[0], oz = s.c.eye[2] - centre[2];
            if (fabsf(ox) < 10 && fabsf(oz) < 10) {     /* a rest, not a struct frozen mid-step or garbage */
                rest_off[face][0] = ox;
                rest_off[face][2] = oz;
                learnt[face] = 1;
            }
            return 0;
        }
        const int axis = fabsf(v[0]) > 0 ? 0 : 2, other = 2 - axis;
        static float end[3];                /* where the last stair walk ends, while it goes */
        static int end_axis = -1;
        if (!had || v[other] != 0) return 0;
        {
            const int way = (int)(psp_read32(STAIR_WAY) & 0xF), up_way = way == 2 ? 1 : way == 1 ? -1 : 0;
            const float sa = v[axis] > 0 ? 1.0f : -1.0f;
            const float sy = v[1] > 0 ? 1.0f : v[1] < 0 ? -1.0f : (float)up_way;
            const float level_off = sy != 0 ? fmodf(fmodf(sy * s.c.eye[1], 150) + 150, 150) : 0;
            const float to_cell = learnt[face] ? sa * (centre[axis] + rest_off[face][axis] - s.c.eye[axis]) : -1;
            const float to_end = end_axis == axis ? sa * (end[axis] - s.c.eye[axis]) : -1;
            const int k = stair_frame(fabsf(v[axis]), fabsf(v[1]), level_off, up_way, to_cell, to_end);
            if (log && k) fprintf(stderr, "persona camera: stairs, frame %d of %d\n", k, STAIR_FRAMES);
            if (k) {
                float a = 0, h = 0;
                for (int j = k; j < STAIR_FRAMES && s.steps < 6; j++, s.steps++) {
                    a += STAIR[j][0];
                    h += STAIR[j][1];
                    s.path[s.steps][0] = a;
                    s.path[s.steps][1] = h;
                }
                for (int j = k + s.steps; j < STAIR_FRAMES; j++) a += STAIR[j][0];
                memcpy(end, s.c.eye, sizeof end);
                end[axis] += sa * a;
                end_axis = axis;
                s.axis = axis;
                s.sign[0] = sa;
                s.sign[1] = sy != 0 ? sy : 1;   /* past the last level the height stays */
                memcpy(out, &s, sizeof s);
                return 1;
            }
            if (v[1] != 0) return 0;    /* a height change not known: left to the frames as drawn */
        }
        end_axis = -1;
        if (!learnt[face]) return 0;
        const float rest = centre[axis] + rest_off[face][axis], off = s.c.eye[axis] - rest, speed = fabsf(v[axis]);
        memcpy(s.to, s.c.eye, sizeof s.to);
        s.to[axis] = rest;
        if (fabsf(speed - BUMP) < 0.5f && fabsf(off) <= BUMP * BUMP_OUT + 0.5f && fabsf(off) > 0.5f) {
            s.bump = 1;
            s.axis = axis;
            s.way = off > 0 ? 1.0f : -1.0f;
            s.phase = off * v[axis] > 0 ? fabsf(off) / BUMP : 2 * BUMP_OUT - fabsf(off) / BUMP;
        } else if (!(fabsf(speed - WALK) < 0.5f && off * v[axis] < 0 && fabsf(off) >= 0.5f)) {
            return 0;                                       /* not a step's motion, arrived, or not finite */
        }
    }
    memcpy(out, &s, sizeof s);
    return 1;
}

/* With PERSONA_CAMERA_LOG, each frame also says how far the last one's camera,
 * moved on one game frame, is from this one's: 0 where the motion is known. */
int persona_camera_capture(void *out) {
    static int log = -1, had;
    static unsigned char last[sizeof(state)];
    if (log < 0) log = getenv("PERSONA_CAMERA_LOG") != NULL;
    const int got = capture(out, log);
    if (!log) return got;
    const uint32_t d = psp_read32(DUNGEON_PTR);
    cam c;
    if (had && d && read_cam(d, &c)) {
        float from[12], want[12], is[12], off = 0;
        persona_camera_move(last, 1, from, want);
        view_of(&c, is);
        for (int i = 0; i < 12; i++) off = fmaxf(off, fabsf(want[i] - is[i]));
        fprintf(stderr, "persona camera: a frame ahead, off by %g\n", (double)off);
    }
    had = got;
    if (got) memcpy(last, out, sizeof(state));
    return got;
}

/* Eye and target x and z at an angle, as the turn sets them: exact (cut to
 * int, as the game does) or not, for smooth frames in between. */
static void turned(const state *s, float angle, int exact, float out[4]) {
    float th = angle * s->k[0];
    th += th;
    th *= s->k[1];
    const double sn = sin((double)th) * s->scale, cs = cos((double)th) * s->scale;
    const float cx = CELL * (float)s->cell[0], cz = -CELL * (float)s->cell[1];
    if (exact) {
        const int a = (int)sn, b = (int)cs;
        out[0] = cx - (float)((150 * b) >> 12);
        out[1] = cz - (float)((150 * a) >> 12);
        out[2] = out[0] + (float)((5000 * b) >> 12);
        out[3] = out[1] + (float)((5000 * a) >> 12);
    } else {
        out[0] = cx - (float)(150 * cs / 4096);
        out[1] = cz - (float)(150 * sn / 4096);
        out[2] = out[0] + (float)(5000 * cs / 4096);
        out[3] = out[1] + (float)(5000 * sn / 4096);
    }
}

/* The angle n game frames after s's: 126 a frame, and the rest in one when
 * less than another 126 would be left (the seventh step is 142). */
static float angle_after(const state *s, float n) {
    const int m = ((s->angle % 1024) + 1024) % 1024;
    int left = s->dir > 0 ? 1024 - m : (m ? m : 1024);
    float done = 0;
    for (; n > 0 && left > 0; n -= 1) {     /* a frame at a time: any step may be the last */
        const int step = left - TURN_STEP < TURN_STEP ? left : TURN_STEP;
        done += (float)step * fminf(n, 1.0f);
        left -= step;
    }
    return (float)s->angle + (float)s->dir * done;
}

int persona_camera_move(const void *in, float t, float from[12], float to[12]) {
    state s;
    memcpy(&s, in, sizeof s);
    view_of(&s.c, from);
    cam c = s.c;
    if (t < 0) t = 0;
    if (s.turn) {
        /* Smooth in between, exact at whole frames: the game's rounding blended across the frame. */
        const float k = floorf(t), f = t - k;
        float p[4], lo[4], lo_x[4], hi[4], hi_x[4];
        turned(&s, angle_after(&s, t), 0, p);
        turned(&s, angle_after(&s, k), 0, lo);
        turned(&s, angle_after(&s, k), 1, lo_x);
        turned(&s, angle_after(&s, k + 1), 0, hi);
        turned(&s, angle_after(&s, k + 1), 1, hi_x);
        for (int i = 0; i < 4; i++) p[i] += (1 - f) * (lo_x[i] - lo[i]) + f * (hi_x[i] - hi[i]);
        c.eye[0] = p[0];
        c.eye[2] = p[1];
        c.at[0] = p[2];
        c.at[2] = p[3];
    } else if (s.steps) {
        /* Along the measured path, a straight line between its frames. */
        const int n = (int)fminf(floorf(t), (float)s.steps);
        const float f = n < s.steps ? t - (float)n : 0;
        float p[2];
        for (int i = 0; i < 2; i++) {
            const float a = n ? s.path[n - 1][i] : 0, b = n < s.steps ? s.path[n][i] : a;
            p[i] = a + (b - a) * f;
        }
        c.eye[s.axis] += s.sign[0] * p[0];
        c.at[s.axis] += s.sign[0] * p[0];
        c.eye[1] += s.sign[1] * p[1];
        c.at[1] += s.sign[1] * p[1];
    } else if (s.bump) {
        const float q = s.phase + t, out = q >= 2 * BUMP_OUT ? 0 : BUMP * (BUMP_OUT - fabsf(BUMP_OUT - q));
        const float d = s.to[s.axis] + s.way * out - c.eye[s.axis];
        c.eye[s.axis] += d;
        c.at[s.axis] += d;
    } else {
        float d[3], n = 0;
        for (int i = 0; i < 3; i++) { d[i] = s.to[i] - c.eye[i]; n += d[i] * d[i]; }
        n = sqrtf(n);
        const float go = fminf(WALK * t, n);
        for (int i = 0; n > 0 && i < 3; i++) {
            c.eye[i] += d[i] / n * go;
            c.at[i] += d[i] / n * go;
        }
    }
    view_of(&c, to);
    return 1;
}
