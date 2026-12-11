// tread: a tank battle in 3D wireframe, at night on a violet plain under a ringed planet.
// Crawler tanks hunt you and fire shells you can dodge; drones fly in over the spires;
// later, rolling seekers come straight at you. Hide behind the crystals and obelisks.
//
//   up / W       faster (press again for more; it stays at that speed)
//   down / S     slower, then backwards          X   stop
//   left / A, right / D   turn (a press turns a little; hold to keep turning)
//   Space        fire (one shell in the air at a time)
//   p pause    m sound on/off    q quit
//
// The world is 4000 units square and wraps around at its edges. Everything is drawn as
// lines with the shared 3D kit in gfx.c: a camera at the tank's eye, and models that are
// lists of points and the lines between them.
#include "game.h"

ABOUT("", "a tank battle in 3D wireframe (arrows drive, Space fires)")

enum { WORLD = 4000, NOBS = 80, MAXE = 4, MAXSHOT = 10, MAXBITS = 200, PEAKS = 80, STARS = 90 };
#define HALF (WORLD / 2.0f)
#define PI 3.14159265f
#define EYE 6.0f
#define SEE 1600.0f                         // how far you can see
#define BIG 1.5f                            // models are drawn this much bigger than they're written

enum { TANK, DRONE, SEEKER };
typedef struct { float x, z, r, yaw; int kind; } Obstacle;
typedef struct { float x, z, yaw, y; int kind, alive, reload, timer; float dodge, spin; } Enemy;
typedef struct { float x, z, vx, vz; int life, mine; } Shot;
typedef struct { Vec3 p, v; float a, b, va, vb, len; int life; u32 c; } Bit;   // a flying piece

static Obstacle obs[NOBS];
static Enemy en[MAXE];
static Shot shot[MAXSHOT];
static Bit bit[MAXBITS];
static float peak[PEAKS], star_a[STARS], star_y[STARS];
static float px, pz, pyaw;                  // you
static int throttle, turn_dir, turn_t, lives, score, best, next_life, hit_timer, frame_no;
static int spawn_timer, bumped, turn_frames, previous_turn;
static float cracks[40][4];
static int ncracks;
static int W, H, CX, CY;
static float S, FOCAL;
static u32 *pic, *bg;
static Camera cam;

// ---------------------------------------------------------------- models
// Crawler tank: a flared hull, a turret and a long barrel; the front is +z.
static const float tank_v[] = {
    -5, 0, -7,  5, 0, -7,  5, 0, 7,  -5, 0, 7,                  // hull bottom
    -6, 2.5f, -8,  6, 2.5f, -8,  6, 2.5f, 7.5f,  -6, 2.5f, 7.5f,  // hull top
    -3.5f, 2.5f, -4,  3.5f, 2.5f, -4,  3.5f, 2.5f, 2,  -3.5f, 2.5f, 2,   // turret
    -2, 5, -3,  2, 5, -3,  2, 5, 1,  -2, 5, 1,
    -0.4f, 3.8f, 1.5f,  0.4f, 3.8f, 1.5f,  -0.4f, 3.8f, 11,  0.4f, 3.8f, 11,   // barrel
};
static const unsigned char tank_e[] = {
    0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7,
    8,9, 9,10, 10,11, 11,8, 12,13, 13,14, 14,15, 15,12, 8,12, 9,13, 10,14, 11,15,
    16,18, 17,19, 18,19,
};
// Seeker: a spinning diamond, rolling along the ground.
static const float seek_v[] = { -4, 4, 0,  4, 4, 0,  0, 4, -4,  0, 4, 4,  0, 8.5f, 0,  0, -0.5f, 0 };
static const unsigned char seek_e[] = { 0,2, 2,1, 1,3, 3,0, 4,0, 4,1, 4,2, 4,3, 5,0, 5,1, 5,2, 5,3 };
// Obelisk: tall and thin, with a pointed cap.
static const float obel_v[] = { -3, 0, -3,  3, 0, -3,  3, 0, 3,  -3, 0, 3,  -2, 24, -2,  2, 24, -2,  2, 24, 2,  -2, 24, 2,  0, 29, 0 };
static const unsigned char obel_e[] = { 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7, 4,8, 5,8, 6,8, 7,8 };
// Crystal: a long eight-sided gem standing on its point, with a small one leaning on it.
static const float crys_v[] = { 0, 0, 0,  7, 9, 0,  0, 9, 7,  -7, 9, 0,  0, 9, -7,  0, 26, 0,
                                4, 0, 5,  9, 4, 7,  6, 4, 10,  11, 10, 12 };
static const unsigned char crys_e[] = { 0,1, 0,2, 0,3, 0,4, 1,2, 2,3, 3,4, 4,1, 5,1, 5,2, 5,3, 5,4,
                                        6,7, 6,8, 7,8, 7,9, 8,9 };
// Slab: a low wall to hide behind.
static const float slab_v[] = { -11, 0, -3,  11, 0, -3,  11, 0, 3,  -11, 0, 3,  -11, 9, -3,  11, 9, -3,  11, 9, 3,  -11, 9, 3 };
static const unsigned char slab_e[] = { 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7 };
// Drone: two rings of six and a spike above and below (made in setup).
static float drone_v[14 * 3];
static unsigned char drone_e[30 * 2];

static const Model M_TANK = { tank_v, 20, tank_e, 27 }, M_SEEK = { seek_v, 6, seek_e, 12 };
static const Model M_OBEL = { obel_v, 9, obel_e, 16 }, M_CRYS = { crys_v, 10, crys_e, 17 };
static const Model M_SLAB = { slab_v, 8, slab_e, 12 };
static Model M_DRONE = { drone_v, 14, drone_e, 30 };

static void make_drone(void) {
    int ne = 0;
    for (int i = 0; i < 6; i++) {
        float a = i * PI / 3;
        drone_v[i * 3] = 7 * (float)m_cos(a); drone_v[i * 3 + 1] = 0; drone_v[i * 3 + 2] = 7 * (float)m_sin(a);
        drone_v[18 + i * 3] = 3 * (float)m_cos(a + PI / 6); drone_v[19 + i * 3] = 1.8f; drone_v[20 + i * 3] = 3 * (float)m_sin(a + PI / 6);
    }
    drone_v[36] = 0; drone_v[37] = 4.5f; drone_v[38] = 0;
    drone_v[39] = 0; drone_v[40] = -2; drone_v[41] = 0;
    for (int i = 0; i < 6; i++) {
        unsigned char a = (unsigned char)i, b = (unsigned char)((i + 1) % 6);
        drone_e[ne++] = a; drone_e[ne++] = b;                       // outer ring
        drone_e[ne++] = (unsigned char)(6 + a); drone_e[ne++] = (unsigned char)(6 + b);   // inner ring
        drone_e[ne++] = a; drone_e[ne++] = (unsigned char)(6 + a);  // spokes
        drone_e[ne++] = (unsigned char)(6 + a); drone_e[ne++] = 12; // to the top spike
        drone_e[ne++] = a; drone_e[ne++] = 13;                      // to the bottom spike
    }
}

// ---------------------------------------------------------------- sounds
static const short S_LIFE[] = { 659, 80, 880, 80, 1047, 80, 1319, 200, 0, 0 };
static const short S_START[] = { 220, 120, 0, 40, 220, 120, 0, 40, 330, 300, 0, 0 };
static const short S_CONTACT[] = { 1400, 40, 0, 60, 1400, 40, 0, 0 };

// ---------------------------------------------------------------- helpers
static float wrapd(float d) { while (d >= HALF) d -= WORLD; while (d < -HALF) d += WORLD; return d; }
static float wrapw(float v) { while (v >= WORLD) v -= WORLD; while (v < 0) v += WORLD; return v; }
static float wrap_angle(float a) { while (a > PI) a -= 2 * PI; while (a < -PI) a += 2 * PI; return a; }
static float dist(float dx, float dz) { return (float)m_sqrt(dx * dx + dz * dz); }
static int sc(float v) { return (int)(v * S); }
// A colour faded with distance, so far things glow less.
static u32 dim(u32 c, float d) {
    float f = 1 - d / SEE;
    if (f < 0.22f) f = 0.22f;
    if (f > 1) f = 1;
    u32 r = (u32)(((c >> 16) & 255) * f), g = (u32)(((c >> 8) & 255) * f), b = (u32)((c & 255) * f);
    return r << 16 | g << 8 | b;
}
static int blocked(float x, float z, float r) {          // inside an obstacle?
    for (int i = 0; i < NOBS; i++)
        if (dist(wrapd(obs[i].x - x), wrapd(obs[i].z - z)) < obs[i].r + r) return i + 1;
    return 0;
}

// ---------------------------------------------------------------- the world
static void make_world(void) {
    for (int i = 0; i < NOBS; i++) {
        Obstacle *o = &obs[i];
        do { o->x = (float)rnd(WORLD); o->z = (float)rnd(WORLD); }
        while (dist(wrapd(o->x - HALF), wrapd(o->z - HALF)) < 150);
        o->kind = rnd(3);
        o->r = (o->kind == 0 ? 6 : o->kind == 1 ? 10 : 12) * BIG;
        o->yaw = gfx_frand(0, 2 * PI);
    }
    // Far mountains: a jagged ring, rough at two scales.
    for (int i = 0; i < PEAKS; i++) peak[i] = 10 + rnd(30) + (i % 5 == 0 ? 25 + rnd(30) : 0);
    for (int i = 0; i < STARS; i++) { star_a[i] = gfx_frand(0, 2 * PI); star_y[i] = gfx_frand(40, 380); }
}

static void place_enemy(Enemy *e, int kind) {
    e->kind = kind; e->alive = 1; e->timer = 0; e->dodge = 0; e->spin = 0;
    e->reload = 120 + rnd(60);
    e->y = kind == DRONE ? 13 : 0;
    do {
        float a = gfx_frand(0, 2 * PI), d = gfx_frand(500, 800);
        e->x = wrapw(px + d * (float)m_sin(a)); e->z = wrapw(pz + d * (float)m_cos(a));
    } while (kind != DRONE && blocked(e->x, e->z, 10));
    e->yaw = gfx_frand(0, 2 * PI);
    sound_play(S_CONTACT);
}
static int alive_count(void) { int n = 0; for (int i = 0; i < MAXE; i++) n += en[i].alive; return n; }
static void spawn(void) {
    for (int i = 0; i < MAXE; i++)
        if (!en[i].alive) {
            int r = rnd(10), kind = TANK;
            if (score >= 8000 && r < 2) kind = SEEKER;
            else if (score >= 3000 && r < 5) kind = DRONE;
            place_enemy(&en[i], kind);
            return;
        }
}

static void fire(float x, float z, float yaw, int mine) {
    for (int i = 0; i < MAXSHOT; i++)
        if (shot[i].life <= 0) {
            int level = score / 10000;
            float v = mine ? 9 : 4.2f + level * 0.4f;
            shot[i] = (Shot){ x + 18 * (float)m_sin(yaw), z + 18 * (float)m_cos(yaw), v * (float)m_sin(yaw), v * (float)m_cos(yaw), mine ? 95 : 220, mine };
            if (mine) sound_slide(1700, 250, 170);
            else sound_slide(420, 700, 90);
            return;
        }
}

static void burst(float x, float y, float z, int n, u32 c) {    // pieces fly off
    for (int k = 0; k < n; k++)
        for (int i = 0; i < MAXBITS; i++)
            if (bit[i].life <= 0) {
                Bit *b = &bit[i];
                b->p = (Vec3){ x, y + 3, z };
                b->v = (Vec3){ gfx_frand(-1.5f, 1.5f), gfx_frand(0.6f, 2.6f), gfx_frand(-1.5f, 1.5f) };
                b->a = gfx_frand(0, 6.3f); b->b = gfx_frand(0, 6.3f);
                b->va = gfx_frand(-0.3f, 0.3f); b->vb = gfx_frand(-0.3f, 0.3f);
                b->len = gfx_frand(1.5f, 4);
                b->life = 70 + rnd(50);
                b->c = c;
                break;
            }
}

static void you_are_hit(void) {
    if (hit_timer) return;
    hit_timer = 110;
    throttle = 0; turn_t = 0;
    sound_noise(40, 220, 1000);
    // Cracks spread from where it hit, as wandering lines.
    ncracks = 0;
    float ox = CX + gfx_frand(-W * 0.2f, W * 0.2f), oy = CY + gfx_frand(-H * 0.15f, H * 0.1f);
    for (int arm = 0; arm < 8 && ncracks < 40; arm++) {
        float a = arm * PI / 4 + gfx_frand(-0.3f, 0.3f), x = ox, y = oy;
        for (int k = 0; k < 5 && ncracks < 40; k++) {
            float len = gfx_frand(30, 90) * S, nx = x + len * (float)m_cos(a), ny = y + len * (float)m_sin(a);
            cracks[ncracks][0] = x; cracks[ncracks][1] = y; cracks[ncracks][2] = nx; cracks[ncracks][3] = ny;
            ncracks++;
            x = nx; y = ny; a += gfx_frand(-0.5f, 0.5f);
        }
    }
}

// ---------------------------------------------------------------- each frame
static void turn_you(void) {
    int direction = turn_t > 0 ? turn_dir : 0;
    if (!direction || direction != previous_turn) turn_frames = 0;
    previous_turn = direction;
    if (!direction) return;
    turn_t--;
    // Fine taps, then a gradual ramp for traversing the battlefield. No inertia.
    float step = 0.004f;
    if (keys_direct()) {
        if (turn_frames < 32) turn_frames++;
        if (turn_frames > 8) step += (turn_frames - 8) * (0.030f / 24);
    }
    pyaw = wrap_angle(pyaw + direction * step);
}

static void move_you(void) {
    turn_you();
    float v = throttle >= 0 ? throttle * 0.9f : throttle * 0.6f;
    float nx = wrapw(px + v * (float)m_sin(pyaw)), nz = wrapw(pz + v * (float)m_cos(pyaw));
    int hit = blocked(nx, nz, 6);
    for (int i = 0; i < MAXE && !hit; i++)
        if (en[i].alive && en[i].kind == TANK && dist(wrapd(en[i].x - nx), wrapd(en[i].z - nz)) < 20) hit = 1;
    if (hit) {
        if (!bumped) { beep(70, 90); bumped = 1; }
        throttle = 0;
    } else { px = nx; pz = nz; bumped = 0; }
}

static void move_enemy(Enemy *e) {
    float dx = wrapd(px - e->x), dz = wrapd(pz - e->z), d = dist(dx, dz);
    float want = (float)m_atan2(dx, dz), level = score / 10000.0f;
    e->timer++;
    if (e->reload > 0) e->reload--;
    if (e->kind == SEEKER) {                // straight at you, slipping round obstacles
        e->spin += 0.15f;
        float sp = 1.6f + level * 0.2f, a = want + e->dodge;
        float nx = wrapw(e->x + sp * (float)m_sin(a)), nz = wrapw(e->z + sp * (float)m_cos(a));
        if (blocked(nx, nz, 5)) e->dodge = e->dodge > 0 ? -1.2f : 1.2f;
        else { e->x = nx; e->z = nz; if (e->timer % 40 == 0) e->dodge *= 0.5f; }
        if (d < 15) { e->alive = 0; burst(e->x, 0, e->z, 10, 0xff3040); you_are_hit(); }
        return;
    }
    if (e->kind == DRONE) {                 // fast, weaving, circling when close
        e->y = 13 + 3 * (float)m_sin(e->timer * 0.07f);
        float a = d > 260 ? want + 0.6f * (float)m_sin(e->timer * 0.025f) : want + PI / 2;
        float turn = wrap_angle(a - e->yaw);
        e->yaw = wrap_angle(e->yaw + (turn > 0.05f ? 0.05f : turn < -0.05f ? -0.05f : turn));
        e->x = wrapw(e->x + 2.1f * (float)m_sin(e->yaw)); e->z = wrapw(e->z + 2.1f * (float)m_cos(e->yaw));
        float aim = wrap_angle(want - e->yaw);
        if (e->reload <= 0 && d < 750 && aim > -0.12f && aim < 0.12f) { fire(e->x, e->z, want, 0); e->reload = 100; }
        return;
    }
    // A crawler tank: turn toward you, close in, keep its distance, now and then swerve.
    if (e->timer % 200 == 0) e->dodge = rnd(3) ? 0 : gfx_frand(-0.9f, 0.9f);
    float aim = wrap_angle(want + e->dodge - e->yaw), rate = 0.013f + level * 0.003f;
    e->yaw = wrap_angle(e->yaw + (aim > rate ? rate : aim < -rate ? -rate : aim));
    float sp = d > 320 ? 0.75f : d < 170 ? -0.45f : 0;
    if (aim > 0.7f || aim < -0.7f) sp *= 0.3f;
    float nx = wrapw(e->x + sp * (float)m_sin(e->yaw)), nz = wrapw(e->z + sp * (float)m_cos(e->yaw));
    if (blocked(nx, nz, 13)) e->dodge = e->dodge > 0 ? -1.1f : 1.1f;
    else { e->x = nx; e->z = nz; }
    float face = wrap_angle(want - e->yaw);
    if (e->reload <= 0 && d < 900 && face > -0.05f && face < 0.05f) {
        fire(e->x, e->z, e->yaw, 0);
        int r = 150 - (int)(level * 15);
        e->reload = (r < 70 ? 70 : r) + rnd(40);
    }
}

// Shared by shells and the sight: obstacles win, then the same enemy hit circles.
static int shot_contact(float x, float z) {
    if (blocked(x, z, 0)) return -1;
    for (int i = 0; i < MAXE; i++) {
        float dx = wrapd(en[i].x - x), dz = wrapd(en[i].z - z);
        float r = en[i].kind == DRONE ? 14 : 12;
        if (en[i].alive && dx * dx + dz * dz <= r * r) return i + 1;
    }
    return 0;
}

static int sight_target(void) {
    float sx = (float)m_sin(pyaw), sz = (float)m_cos(pyaw);
    float x = px + 18 * sx, z = pz + 18 * sz;
    // Match the player's 95-frame shell, including its three collision steps.
    // This is current alignment, not a prediction of moving enemies.
    for (int i = 0; i < 95 * 3; i++) {
        x = wrapw(x + 3 * sx); z = wrapw(z + 3 * sz);
        int contact = shot_contact(x, z);
        if (contact) return contact > 0;
    }
    return 0;
}

static void move_shots(void) {
    for (int i = 0; i < MAXSHOT; i++) {
        Shot *s = &shot[i];
        if (s->life <= 0) continue;
        for (int step = 0; step < 3 && s->life > 0; step++) {      // small steps: no passing through
            s->x = wrapw(s->x + s->vx / 3); s->z = wrapw(s->z + s->vz / 3);
            int o = blocked(s->x, s->z, 0);
            if (o) { burst(s->x, 0, s->z, 3, 0x30e8ff); s->life = 0; if (s->mine) beep(300, 40); break; }
            if (s->mine) {
                int contact = shot_contact(s->x, s->z);
                for (int k = 0; k < MAXE; k++) {
                    Enemy *e = &en[k];
                    if (contact != k + 1) continue;
                    e->alive = 0; s->life = 0;
                    u32 c = e->kind == TANK ? 0xff4fd8 : e->kind == DRONE ? 0xffa030 : 0xff3040;
                    burst(e->x, e->y, e->z, 16, c);
                    score += e->kind == TANK ? 1000 : e->kind == DRONE ? 2500 : 2000;
                    if (score > best) best = score;
                    sound_noise(50, 420, 650);
                    spawn_timer = 90;
                    if (score >= next_life) { lives++; next_life += 25000; sound_play(S_LIFE); }
                    break;
                }
            } else if (dist(wrapd(px - s->x), wrapd(pz - s->z)) < 6) { s->life = 0; you_are_hit(); }
        }
        s->life--;
    }
}

static void move_bits(void) {
    for (int i = 0; i < MAXBITS; i++) {
        Bit *b = &bit[i];
        if (b->life <= 0) continue;
        b->life--;
        b->p.x += b->v.x; b->p.y += b->v.y; b->p.z += b->v.z;
        b->v.y -= 0.06f;
        if (b->p.y < 0) { b->p.y = 0; b->v.y *= -0.35f; b->v.x *= 0.6f; b->v.z *= 0.6f; b->va *= 0.5f; b->vb *= 0.5f; }
        b->a += b->va; b->b += b->vb;
    }
}

// ---------------------------------------------------------------- drawing
static void paint_background(void) {
    for (int y = 0; y < H; y++) {
        u32 c;
        if (y < CY) {                       // sky: deep violet, warmer near the horizon
            int t = y * 255 / CY;
            c = (u32)(10 + t * 48 / 255) << 16 | (u32)(6 + t * 18 / 255) << 8 | (u32)(32 + t * 56 / 255);
        } else {                            // ground: dark, fading into the distance
            int t = (y - CY) * 255 / (H - CY);
            c = (u32)(28 - t * 18 / 255) << 16 | (u32)(20 - t * 12 / 255) << 8 | (u32)(48 - t * 26 / 255);
        }
        gfx_rect(0, y, W, 1, c);
    }
    memcpy(bg, pic, (u64)W * H * 4);
}

static int sky_x(float azimuth, float *rel) {           // where a direction is across the view
    *rel = wrap_angle(azimuth - pyaw);
    return CX + (int)((float)m_sin(*rel) / (float)m_cos(*rel) * FOCAL);
}

static void draw_sky(void) {
    float rel;
    for (int i = 0; i < STARS; i++) {
        int x = sky_x(star_a[i], &rel);
        if (rel > -1.2f && rel < 1.2f) gfx_rect(x, CY - sc(star_y[i]), 1 + (i % 4 == 0), 1 + (i % 4 == 0), i % 3 ? 0x9088c8 : 0xe0e0ff);
    }
    // The ringed planet: the back of the ring, the planet, then the front of the ring.
    int x = sky_x(0.7f, &rel);
    if (rel > -1.3f && rel < 1.3f) {
        int y = CY - sc(165), r = sc(44);
        for (int half = 0; half < 2; half++) {
            if (half) {
                gfx_circle(x, y, r, 0x241654);
                gfx_oval(x - r / 3, y - r / 3, r / 2, r / 3, 0x2e1e68);
                for (int k = 0; k < 64; k++) {
                    float a0 = k * PI / 32, a1 = (k + 1) * PI / 32;
                    gfx_line(x + (int)(r * m_cos(a0)), y + (int)(r * m_sin(a0)), x + (int)(r * m_cos(a1)), y + (int)(r * m_sin(a1)), 0xa080ff);
                }
            }
            for (int k = 0; k < 32; k++) {
                float a0 = k * PI / 32 + (half ? 0 : PI), a1 = a0 + PI / 32;
                float rx = r * 1.9f, ry = r * 0.32f, tilt = 0.25f;
                int x0 = x + (int)(rx * m_cos(a0)), y0 = y + (int)(ry * m_sin(a0) + rx * m_cos(a0) * tilt);
                int x1 = x + (int)(rx * m_cos(a1)), y1 = y + (int)(ry * m_sin(a1) + rx * m_cos(a1) * tilt);
                gfx_line(x0, y0, x1, y1, 0xd0b0ff);
            }
        }
    }
    // The mountains all round the horizon.
    for (int i = 0; i < PEAKS; i++) {
        float r0, r1;
        int x0 = sky_x(i * 2 * PI / PEAKS, &r0), x1 = sky_x((i + 1) * 2 * PI / PEAKS, &r1);
        if (r0 < -1.25f || r0 > 1.25f || r1 < -1.25f || r1 > 1.25f) continue;
        int y0 = CY - sc(peak[i]), y1 = CY - sc(peak[(i + 1) % PEAKS]);
        gfx_line(x0, y0, x1, y1, 0x8060f0);
        if (i % 5 == 0) gfx_line(x0, y0, x0 + (x1 - x0) / 2, CY - sc(8), 0x4a36a0);   // a ridge running down
    }
    gfx_line(0, CY, W, CY, 0x7048d8);       // the horizon
}

static void draw_world(void) {
    cam_set(&cam, px, EYE, pz, pyaw, FOCAL, CX, CY);
    // Little marks on the ground, so you can feel yourself moving.
    float gx0 = (float)m_floor((px - 900) / 150) * 150, gz0 = (float)m_floor((pz - 900) / 150) * 150;
    for (int i = 0; i < 13; i++)
        for (int k = 0; k < 13; k++) {
            float x = gx0 + i * 150, z = gz0 + k * 150, d = dist(x - px, z - pz);
            if (d > 950) continue;
            Vec3 v = cam_view(&cam, (Vec3){ x, 0, z });
            if (v.z < 5) continue;
            u32 c = dim(0x5048a0, d * 1.6f);
            line3d(&cam, (Vec3){ x - 3, 0, z }, (Vec3){ x + 3, 0, z }, c);
            line3d(&cam, (Vec3){ x, 0, z - 3 }, (Vec3){ x, 0, z + 3 }, c);
        }
    for (int i = 0; i < NOBS; i++) {
        Obstacle *o = &obs[i];
        float x = px + wrapd(o->x - px), z = pz + wrapd(o->z - pz), d = dist(x - px, z - pz);
        if (d > SEE || cam_view(&cam, (Vec3){ x, 0, z }).z < -30) continue;
        const Model *m = o->kind == 0 ? &M_OBEL : o->kind == 1 ? &M_CRYS : &M_SLAB;
        model_draw(&cam, m, x, 0, z, o->yaw, BIG, dim(0x30e8ff, d));
    }
    for (int i = 0; i < MAXE; i++) {
        Enemy *e = &en[i];
        if (!e->alive) continue;
        float x = px + wrapd(e->x - px), z = pz + wrapd(e->z - pz), d = dist(x - px, z - pz);
        if (d > SEE || cam_view(&cam, (Vec3){ x, 0, z }).z < -30) continue;
        if (e->kind == TANK) model_draw(&cam, &M_TANK, x, 0, z, e->yaw, BIG, dim(0xff4fd8, d));
        if (e->kind == DRONE) model_draw(&cam, &M_DRONE, x, e->y, z, e->timer * 0.05f, BIG, dim(0xffa030, d));
        if (e->kind == SEEKER) model_draw(&cam, &M_SEEK, x, 0, z, e->spin, BIG, dim(0xff3040, d));
    }
    for (int i = 0; i < MAXSHOT; i++) {
        Shot *s = &shot[i];
        if (s->life <= 0) continue;
        float x = px + wrapd(s->x - px), z = pz + wrapd(s->z - pz), y = s->mine ? 3.5f : 4;
        u32 c = s->mine ? 0xfff070 : 0xff6060;
        line3d(&cam, (Vec3){ x, y, z }, (Vec3){ x - s->vx * 0.7f, y, z - s->vz * 0.7f }, c);
        int sx, sy;
        if (cam_project(&cam, (Vec3){ x, y, z }, &sx, &sy)) {
            float d = dist(x - px, z - pz);
            int r = (int)(FOCAL * 0.9f / (d + 1));
            gfx_circle(sx, sy, r < 1 ? 1 : r > 6 ? 6 : r, c);
        }
    }
    for (int i = 0; i < MAXBITS; i++) {
        Bit *b = &bit[i];
        if (b->life <= 0) continue;
        float ca = (float)m_cos(b->a), cb = (float)m_cos(b->b);
        Vec3 h = { ca * cb * b->len, (float)m_sin(b->b) * b->len, (float)m_sin(b->a) * cb * b->len };
        float x = px + wrapd(b->p.x - px), z = pz + wrapd(b->p.z - pz);
        line3d(&cam, (Vec3){ x - h.x, b->p.y - h.y, z - h.z }, (Vec3){ x + h.x, b->p.y + h.y, z + h.z }, b->life > 25 ? b->c : dim(b->c, 1000));
    }
}

static void draw_radar(void) {
    int rx = CX, ry = sc(78), R = sc(62);
    gfx_circle(rx, ry, R, 0x140c30);
    for (int k = 0; k < 48; k++) {
        float a0 = k * PI / 24, a1 = (k + 1) * PI / 24;
        gfx_line(rx + (int)(R * m_cos(a0)), ry + (int)(R * m_sin(a0)), rx + (int)(R * m_cos(a1)), ry + (int)(R * m_sin(a1)), 0xffc040);
    }
    float sw = frame_no * 0.06f;
    gfx_line(rx, ry, rx + (int)(R * m_cos(sw)), ry + (int)(R * m_sin(sw)), 0x806020);
    gfx_line(rx, ry - R / 6, rx - R / 10, ry, 0xffc040);      // you, pointing up the radar
    gfx_line(rx, ry - R / 6, rx + R / 10, ry, 0xffc040);
    for (int i = 0; i < MAXE; i++) {
        Enemy *e = &en[i];
        if (!e->alive) continue;
        Vec3 v = cam_view(&cam, (Vec3){ px + wrapd(e->x - px), 0, pz + wrapd(e->z - pz) });
        float d = dist(v.x, v.z);
        if (d > SEE) continue;
        int dx = rx + (int)(v.x / SEE * R), dy = ry - (int)(v.z / SEE * R);
        gfx_rect(dx - sc(3), dy - sc(3), sc(6) + 1, sc(6) + 1, e->kind == TANK ? 0xff4fd8 : e->kind == DRONE ? 0xffa030 : 0xff3040);
    }
}

static void draw_hud(void) {
    char s[40], n[12];
    // The sight: brightens when something is lined up in it.
    int lined = sight_target();
    u32 sight = lined ? 0xfff070 : 0xffc040;
    int g = sc(22), t = sc(8);
    gfx_line(CX - g, CY - g, CX - g + t, CY - g, sight); gfx_line(CX - g, CY - g, CX - g, CY - g + t, sight);
    gfx_line(CX + g, CY - g, CX + g - t, CY - g, sight); gfx_line(CX + g, CY - g, CX + g, CY - g + t, sight);
    gfx_line(CX - g, CY + g, CX - g + t, CY + g, sight); gfx_line(CX - g, CY + g, CX - g, CY + g - t, sight);
    gfx_line(CX + g, CY + g, CX + g - t, CY + g, sight); gfx_line(CX + g, CY + g, CX + g, CY + g - t, sight);
    gfx_rect(CX - 1, CY - 1, 3, 3, sight);
    draw_radar();
    int ts = H >= 700 ? 3 : 2;
    scpy(s, "SCORE "); scat(s, num(n, score));
    gfx_text_shadow(sc(20), sc(20), ts, 0xffc040, s);
    scpy(s, "BEST "); scat(s, num(n, best));
    gfx_text_shadow(W - gfx_text_width(s, ts) - sc(20), sc(20), ts, 0xa08840, s);
    for (int i = 0; i < lives && i < 8; i++) {             // lives: little tank shapes
        int x = W - sc(40) - i * sc(36), y = sc(60);
        gfx_line(x - sc(12), y, x + sc(12), y, 0xffc040);
        gfx_line(x - sc(14), y - sc(6), x + sc(14), y - sc(6), 0xffc040);
        gfx_line(x - sc(12), y, x - sc(14), y - sc(6), 0xffc040);
        gfx_line(x + sc(12), y, x + sc(14), y - sc(6), 0xffc040);
        gfx_rect(x - sc(5), y - sc(11), sc(10), sc(5), 0xffc040);
        gfx_line(x, y - sc(9), x + sc(12), y - sc(9), 0xffc040);
    }
    // Speed, along the bottom.
    int by = H - sc(36);
    gfx_text_shadow(sc(20), by, 2, 0xa08840, "SPEED");
    for (int i = -2; i <= 3; i++) {
        int x = sc(110) + (i + 2) * sc(22);
        u32 c = (i < 0 && throttle <= i) || (i > 0 && throttle >= i) || (i == 0 && throttle == 0) ? 0xffc040 : 0x403018;
        gfx_rect(x, by - sc(2), sc(18), sc(14), c);
    }
    gfx_text_shadow(sc(110) + 6 * sc(22) + sc(8), by, 2, 0x806830, "REVERSE  STOP  FORWARD");
    // Where's the nearest enemy, if you can't see it?
    float near = 1e9f, nrel = 0;
    for (int i = 0; i < MAXE; i++) {
        if (!en[i].alive) continue;
        float dx = wrapd(en[i].x - px), dz = wrapd(en[i].z - pz), d = dist(dx, dz);
        if (d < near) { near = d; nrel = wrap_angle((float)m_atan2(dx, dz) - pyaw); }
    }
    const char *msg = 0;
    if (near < 1e8f) {
        if (nrel > 2.4f || nrel < -2.4f) msg = "ENEMY BEHIND";
        else if (nrel > 0.62f) msg = "ENEMY TO THE RIGHT";
        else if (nrel < -0.62f) msg = "ENEMY TO THE LEFT";
        else if (near < 750) msg = "ENEMY IN RANGE";
    }
    if (msg && (frame_no / 15) % 2) gfx_text_center(CX, sc(156), 3, 0xff5060, msg);
}

static void draw(void) {
    memcpy(pic, bg, (u64)W * H * 4);
    draw_sky();
    draw_world();
    draw_hud();
    if (hit_timer)                          // the cracked glass
        for (int i = 0; i < ncracks; i++) {
            gfx_line((int)cracks[i][0], (int)cracks[i][1], (int)cracks[i][2], (int)cracks[i][3], 0xffffff);
            gfx_line((int)cracks[i][0] + 1, (int)cracks[i][1], (int)cracks[i][2] + 1, (int)cracks[i][3], 0xb0b0c0);
        }
}

// ---------------------------------------------------------------- the game
static void start_life(void) {
    for (int i = 0; i < MAXSHOT; i++) shot[i].life = 0;
    for (int i = 0; i < MAXE; i++) en[i].alive = 0;
    throttle = 0; turn_t = 0; hit_timer = 0;
    turn_frames = previous_turn = 0;
    while (blocked(px, pz, 8)) px = wrapw(px + 20);
    spawn();
    spawn_timer = 0;
}

static int play(void) {
    px = pz = HALF; pyaw = 0;
    score = 0; lives = 3; next_life = 25000;
    for (int i = 0; i < MAXBITS; i++) bit[i].life = 0;
    start_life();
    sound_play(S_START);
    for (;;) {
        int k, fire_requested = 0;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'p' || k == 'P') { draw(); if (!ask("PAUSED", 0xffc040, "SPACE: GO ON    Q: QUIT")) return 0; }
            if (k == 'm' || k == 'M') { sound_muted = !sound_muted; sound_stop(); }
            if (hit_timer) continue;
            if ((k == K_UP || k == 'w' || k == 'W') && throttle < 3) throttle++;
            if ((k == K_DOWN || k == 's' || k == 'S') && throttle > -2) throttle--;
            if (k == 'x' || k == 'X') throttle = 0;
            if (!keys_direct() && (k == K_LEFT || k == 'a' || k == 'A')) { turn_dir = -1; turn_t = 1; }
            if (!keys_direct() && (k == K_RIGHT || k == 'd' || k == 'D')) { turn_dir = 1; turn_t = 1; }
            if (k == ' ') fire_requested = 1;
        }
        if (keys_direct()) { turn_dir = game_axis(K_LEFT, K_RIGHT, 'a', 'd'); turn_t = turn_dir ? 2 : 0; }
        frame_no++;
        if (hit_timer) {
            if (--hit_timer == 0) {
                if (--lives <= 0) break;
                start_life();
            }
        } else {
            move_you();
            if (fire_requested) {
                int flying = 0;
                for (int i = 0; i < MAXSHOT; i++) if (shot[i].life > 0 && shot[i].mine) flying = 1;
                if (!flying) fire(px, pz, pyaw, 1);
            }
            for (int i = 0; i < MAXE; i++) if (en[i].alive) move_enemy(&en[i]);
            move_shots();
            int want = 1 + score / 10000;
            if (want > 3) want = 3;
            if (alive_count() < want && ++spawn_timer > 100) { spawn(); spawn_timer = 0; }
        }
        move_bits();
        draw();
        gfx_show();
        wait_frame(25);
    }
    save_best("tread", best);
    draw();
    char s[40], n[12];
    scpy(s, "SCORE "); scat(s, num(n, score)); scat(s, "    SPACE: AGAIN    Q: QUIT");
    return ask("GAME OVER", 0xff5060, s);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("tread: this screen has no pixel graphics\n"); return 1; }
    if (!(bg = alloc_big((u64)W * H * 4))) { gfx_end(); print("tread: not enough memory\n"); return 1; }
    S = H / 800.0f;
    CX = W / 2; CY = H * 52 / 100;
    FOCAL = W * 0.78f;
    make_drone();
    make_world();
    paint_background();
    best = load_best("tread");
    px = pz = HALF;
    // A title over the view, with a tank out on the plain.
    for (int i = 0; i < MAXE; i++) en[i].alive = 0;
    en[0] = (Enemy){ HALF + 40, HALF + 160, 2.4f, 0, TANK, 1, 999, 0, 0, 0 };
    draw();
    gfx_text_center(CX, CY - sc(230), 12 * H / 800, 0x30e8ff, "TREAD");
    gfx_text_center(CX, CY - sc(100), 2, 0xffc040, "UP DOWN: SPEED    LEFT RIGHT: TURN    SPACE: FIRE    X: STOP");
    if (ask("", 0, "SPACE: START    Q: QUIT"))
        while (play());
    sound_stop();
    save_best("tread", best);
    gfx_end();
    print("tread: best score %d\n", best);
    return 0;
}
