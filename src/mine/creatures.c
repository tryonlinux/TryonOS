// creatures.c: what lives in the world. Part of src/bin/games/mine.c.

// Animals are saved with the world. The silly visitors of a survival night are not: one is
// here for as long as it has any pluck left, and then goes home.
enum { VISITORS = 3, CRITTERS = ANIMALS + VISITORS, GRUMPLE = 3, WOBBLE, SNEEZLE };
static Critter visitor[VISITORS];
// What each is up to.
static struct { float fall, turn, timer, joy, bare, shy; int walking, pluck; } mood[CRITTERS];
static const char *animal_names[] = { "WOOLLY", "HOPLING", "MOSSBACK", "GRUMPLE", "WOBBLE", "SNEEZLE" };
static Critter *critter(int i) {
    if (i < ANIMALS) return i < (int)g.animals ? &g.animal[i] : 0;
    return mood[i].pluck > 0 ? &visitor[i - ANIMALS] : 0;
}
static int animal_fits(float x, float y, float z) { return body_fits(x, y, z, 0.3f, 0.8f); }
// Visitors won't step into lantern light.
static int bright(float x, float y, float z) {
    int bx = floori(x), by = floori(y + 0.1f), bz = floori(z);
    return inside(bx, by, bz) && (light[by][bz][bx] & 15) >= 7;
}
// Animals like whoever is holding a plant, and visitors like anyone. Otherwise they wander.
// All keep off ledges and out of water.
static void move_animals(float dt) {
    int offers = plant(g.selected) && (!g.survival || g.bag[g.selected]);
    for (int i = 0; i < CRITTERS; i++) {
        Critter *a = critter(i);
        if (!a) continue;
        int silly = i >= ANIMALS;
        float x = a->x, y = a->y, z = a->z;
        float px = g.x - x, py = g.y - EYE_HEIGHT - y, pz = g.z - z, far = (float)m_sqrt(px * px + pz * pz);
        if (far > 40) { mood[i].pluck = 0; continue; }
        if (mood[i].joy > 0) mood[i].joy -= dt;
        if (mood[i].bare > 0) mood[i].bare -= dt;
        if (mood[i].shy > 0) mood[i].shy -= dt;
        if ((mood[i].timer -= dt) <= 0) {
            mood[i].timer = 1 + rnd(30) * 0.1f; mood[i].walking = rnd(5) < 2;
            mood[i].turn = (rnd(628) - 314) * 0.01f;
            if (far < 8 && rnd(12) == 0) sound_play(calls[a->kind]);
        }
        if (silly && mood[i].shy < 1 && bright(x, y, z)) mood[i].shy = 1;     // light sends one off
        int follow = silly ? far < 14 && absf(py) < 4 : offers && far < 9 && absf(py) < 4;
        int walking = follow ? mood[i].shy > 0 || far > (silly ? 1.4f : 1.8f) : mood[i].walking;
        if (follow) mood[i].turn = mood[i].shy > 0 ? (float)m_atan2(-px, -pz) : (float)m_atan2(px, pz);
        float turn = mood[i].turn - a->yaw;
        if (turn > PI) turn -= 2 * PI;
        if (turn < -PI) turn += 2 * PI;
        float most = dt * (silly ? 7 : 4);
        a->yaw += turn > most ? most : turn < -most ? -most : turn;
        if (a->yaw > PI) a->yaw -= 2 * PI;
        if (a->yaw < -PI) a->yaw += 2 * PI;
        // Building on one lifts it out.
        if (!animal_fits(x, y, z)) { y = floori(y) + 1; if (y > NY - 1) y = NY - 1; mood[i].fall = 0; }
        static const float paces[] = { 1.2f, 1.2f, 0.6f, 1.5f, 1.8f, 2.4f };
        float pace = paces[a->kind] * (follow && !silly ? 2 : 1);
        for (float left = dt; left > 0; left -= 0.025f) {
            float step = left < 0.025f ? left : 0.025f;
            int grounded = mood[i].fall <= 0 && !animal_fits(x, y - 0.02f, z);
            if (grounded && mood[i].joy > 0.6f) { mood[i].fall = 4; grounded = 0; }
            if (walking) {
                float nx = x + (float)m_sin(a->yaw) * pace * step, nz = z + (float)m_cos(a->yaw) * pace * step;
                float tx = x + (float)m_sin(a->yaw) * 0.4f, tz = z + (float)m_cos(a->yaw) * 0.4f;
                int ahead = block_at(floori(tx), floori(y), floori(tz)), under = block_at(floori(tx), floori(y - 0.1f), floori(tz));
                int below = block_at(floori(tx), floori(y - 1.1f), floori(tz));
                // On the ground a one-block drop is fine; in mid hop, there must still be land below.
                int safe = !water(ahead) && !water(under) && !water(below) && (!animal_fits(tx, y - 1.1f, tz) ||
                           (!grounded && (!animal_fits(tx, y - 1.9f, tz) || !animal_fits(tx, y - 2.2f, tz))));
                if (silly && mood[i].shy <= 0 && bright(tx, y, tz)) safe = 0;
                if (safe && animal_fits(nx, y, nz)) {
                    x = nx; z = nz;
                    if (grounded && (a->kind == 1 || a->kind == WOBBLE)) { mood[i].fall = 3; grounded = 0; }
                } else if (safe && grounded && animal_fits(x, y + 1.05f, z) && animal_fits(tx, y + 1.05f, tz)) {
                    mood[i].fall = 6.5f; grounded = 0;
                } else if (grounded && !follow) { walking = mood[i].walking = 0; mood[i].timer = 0.3f; }
            }
            if (grounded) { mood[i].fall = 0; continue; }
            mood[i].fall -= 18 * step;
            if (mood[i].fall < -12) mood[i].fall = -12;
            float ny = y + mood[i].fall * step;
            if (ny < 0) ny = 0;
            if (animal_fits(x, ny, z)) y = ny;
            else { if (mood[i].fall < 0 && animal_fits(x, floori(y) + 0.001f, z)) y = floori(y) + 0.001f; mood[i].fall = 0; }
        }
        a->x = x; a->y = y; a->z = z;
    }
}
// The critter at the crosshair, or -1. A sparkle wand reaches visitors further off.
static int aimed_animal(void) {
    float cp = (float)m_cos(g.pitch), dx = (float)m_sin(g.yaw) * cp, dy = (float)m_sin(g.pitch), dz = (float)m_cos(g.yaw) * cp;
    float inv[3] = { over(dx), over(dy), over(dz) }, reach = g.weapon == WAND ? 12 : 4;
    int found = -1;
    Hit h = cast(dx, dy, dz, reach, 0);
    float nearest = h.type && h.t < reach ? h.t : reach;
    // Near enough counts for a visitor, so that small hands can hit one on the move.
    static const Box body = { {-0.4f, 0, -0.4f}, {0.4f, 0.9f, 0.4f} }, roomy = { {-0.8f, -0.3f, -0.8f}, {0.8f, 1.4f, 0.8f} };
    for (int i = 0; i < CRITTERS; i++) {
        Critter *a = critter(i);
        if (!a) continue;
        float p[3] = { g.x - a->x, g.y - a->y, g.z - a->z };
        int axis = 0;
        float t = into_box(p, inv, i < ANIMALS ? &body : &roomy, &axis);
        if (t >= 0 && t < nearest && (i >= ANIMALS || t < 4)) { nearest = t; found = i; }
    }
    return found;
}
static int visitors_within(float d) {
    int n = 0;
    for (int i = ANIMALS; i < CRITTERS; i++) {
        Critter *a = critter(i);
        n += a && (a->x - g.x) * (a->x - g.x) + (a->z - g.z) * (a->z - g.z) < d * d;
    }
    return n;
}
static void visitors_leave(void) { for (int i = ANIMALS; i < CRITTERS; i++) mood[i].pluck = 0; }
// Off it goes in a puff of sparkles, leaving something behind.
static void go_home(int i) {
    static const int left[] = { MUSHROOM, BLOOM, WOOL, GLOWCAP, CRYSTAL };
    int type = left[rnd(5)];
    char line[64];
    scpy(line, "THE "); scat(line, animal_names[critter(i)->kind]); scat(line, " GIGGLES HOME, LEAVING YOU 2 "); scat(line, names[type]);
    mood[i].pluck = 0;
    gain(type, 2); changed = 1;
    message(line); sparkles(); sound_play(giggle_sound);
}
