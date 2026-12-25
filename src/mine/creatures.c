// creatures.c: what lives in the world. Part of src/bin/games/mine.c.

// What each is up to; only where they stand is saved.
static struct { float fall, turn, timer, joy, bare; int walking; } mood[ANIMALS];
static const char *animal_names[] = { "WOOLLY", "HOPLING", "MOSSBACK" };
static int animal_fits(float x, float y, float z) { return body_fits(x, y, z, 0.3f, 0.8f); }
// They like whoever is holding a plant, and otherwise wander, keeping off ledges and out of water.
static void move_animals(float dt) {
    int offers = plant(g.selected) && (!g.survival || g.bag[g.selected]);
    for (u32 i = 0; i < g.animals; i++) {
        float x = g.animal[i].x, y = g.animal[i].y, z = g.animal[i].z;
        float px = g.x - x, py = g.y - EYE_HEIGHT - y, pz = g.z - z, far = (float)m_sqrt(px * px + pz * pz);
        if (far > 40) continue;
        if (mood[i].joy > 0) mood[i].joy -= dt;
        if (mood[i].bare > 0) mood[i].bare -= dt;
        if ((mood[i].timer -= dt) <= 0) {
            mood[i].timer = 1 + rnd(30) * 0.1f; mood[i].walking = rnd(5) < 2;
            mood[i].turn = (rnd(628) - 314) * 0.01f;
            if (far < 8 && rnd(12) == 0) sound_play(calls[g.animal[i].kind]);
        }
        int follow = offers && far < 9 && absf(py) < 4, walking = follow ? far > 1.8f : mood[i].walking;
        if (follow) mood[i].turn = (float)m_atan2(px, pz);
        float turn = mood[i].turn - g.animal[i].yaw;
        if (turn > PI) turn -= 2 * PI;
        if (turn < -PI) turn += 2 * PI;
        float most = dt * 4;
        g.animal[i].yaw += turn > most ? most : turn < -most ? -most : turn;
        if (g.animal[i].yaw > PI) g.animal[i].yaw -= 2 * PI;
        if (g.animal[i].yaw < -PI) g.animal[i].yaw += 2 * PI;
        // Building on one lifts it out.
        if (!animal_fits(x, y, z)) { y = floori(y) + 1; if (y > NY - 1) y = NY - 1; mood[i].fall = 0; }
        float pace = (g.animal[i].kind == 2 ? 0.6f : 1.2f) * (follow ? 2 : 1);
        for (float left = dt; left > 0; left -= 0.025f) {
            float step = left < 0.025f ? left : 0.025f;
            int grounded = mood[i].fall <= 0 && !animal_fits(x, y - 0.02f, z);
            if (grounded && mood[i].joy > 0.6f) { mood[i].fall = 4; grounded = 0; }
            if (walking) {
                float nx = x + (float)m_sin(g.animal[i].yaw) * pace * step, nz = z + (float)m_cos(g.animal[i].yaw) * pace * step;
                float tx = x + (float)m_sin(g.animal[i].yaw) * 0.4f, tz = z + (float)m_cos(g.animal[i].yaw) * 0.4f;
                int ahead = block_at(floori(tx), floori(y), floori(tz)), under = block_at(floori(tx), floori(y - 0.1f), floori(tz));
                int below = block_at(floori(tx), floori(y - 1.1f), floori(tz));
                // On the ground a one-block drop is fine; in mid hop, there must still be land below.
                int safe = !water(ahead) && !water(under) && !water(below) && (!animal_fits(tx, y - 1.1f, tz) ||
                           (!grounded && (!animal_fits(tx, y - 1.9f, tz) || !animal_fits(tx, y - 2.2f, tz))));
                if (safe && animal_fits(nx, y, nz)) {
                    x = nx; z = nz;
                    if (grounded && g.animal[i].kind == 1) { mood[i].fall = 3; grounded = 0; }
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
        g.animal[i].x = x; g.animal[i].y = y; g.animal[i].z = z;
    }
}
static int aimed_animal(void) {
    float cp = (float)m_cos(g.pitch), nearest = aim().t;
    float inv[3] = { over((float)m_sin(g.yaw) * cp), over((float)m_sin(g.pitch)), over((float)m_cos(g.yaw) * cp) };
    int found = -1;
    if (nearest > 4) nearest = 4;
    static const Box body = { {-0.4f, 0, -0.4f}, {0.4f, 0.9f, 0.4f} };
    for (u32 i = 0; i < g.animals; i++) {
        float p[3] = { g.x - g.animal[i].x, g.y - g.animal[i].y, g.z - g.animal[i].z };
        int axis = 0;
        float t = into_box(p, inv, &body, &axis);
        if (t >= 0 && t < nearest) { nearest = t; found = (int)i; }
    }
    return found;
}
