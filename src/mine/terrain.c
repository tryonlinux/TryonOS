// terrain.c: making a world from its seed, and loading and saving it. Part of src/bin/games/mine.c.

static int top_at(int x, int z) {
    for (int y = NY - 1; y >= 0; y--) if (block_at(x, y, z)) return y;
    return -1;
}
// Where something can stand: over the ground, replacing any plant there.
static int ground_at(int x, int z) {
    int y = top_at(x, z);
    return y >= 0 && plant(block_at(x, y, z)) ? y : y + 1;
}
// Islands taper to a point far below, with room inside for caves.
static void island(int cx, int cz, int radius, int level) {
    for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        int dx = x - cx, dz = z - cz, d = dx * dx + dz * dz;
        if (d >= radius * radius) continue;
        int rim = radius * radius - d;
        int top = level + (rim > radius * radius / 2) + (rim > radius * radius * 4 / 5);
        int bottom = top - 2 - rim / radius;
        if (bottom < 1) bottom = 1;
        for (int y = bottom; y <= top; y++)
            set_block(x, y, z, y == top ? MOSS : y >= top - 2 ? EARTH : STONE);
    }
}
static void tree(int x, int z) {
    int y = top_at(x, z) + 1;
    for (int dz = -2; dz <= 2; dz++) for (int dx = -2; dx <= 2; dx++)
        for (int dy = 2; dy <= 4; dy++)
            if (dx * dx + dz * dz + (dy - 3) * (dy - 3) < 7) set_block(x + dx, y + dy, z + dz, LEAVES);
    for (int dy = 0; dy < 4; dy++) set_block(x, y + dy, z, TIMBER);
}
static int natural(int type) { return type == MOSS || type == EARTH || type == STONE || (type >= COPPER_ORE && type <= CRYSTAL_ORE); }
static void carve(float cx, float cy, float cz, float r, float ry) {
    for (int y = floori(cy - ry); y <= floori(cy + ry); y++)
        for (int z = floori(cz - r); z <= floori(cz + r); z++)
            for (int x = floori(cx - r); x <= floori(cx + r); x++) {
                float dx = (x + 0.5f - cx) / r, dy = (y + 0.5f - cy) / ry, dz = (z + 0.5f - cz) / r;
                if (dx * dx + dy * dy + dz * dz < 1 && natural(block_at(x, y, z))) set_block(x, y, z, AIR);
            }
}
// A sloping way in from the grass, a winding passage, then a chamber lined with crystal.
static void cave(int cx, int cz, int radius, int level, float angle) {
    float x = cx + 0.5f + (float)m_cos(angle) * radius * 0.6f, y = level + 1.5f;
    float z = cz + 0.5f + (float)m_sin(angle) * radius * 0.6f, heading = angle + PI;
    float deepest = level - radius * 0.5f;
    if (deepest < 3.5f) deepest = 3.5f;
    for (int i = 0; i < radius * 2 + 8; i++) {
        carve(x, y, z, 1.8f, 1.8f);
        x += (float)m_cos(heading) * 0.8f; z += (float)m_sin(heading) * 0.8f;
        y += i < 14 ? -0.4f : (rnd(3) - 1) * 0.3f;
        if (i >= 14 && y > level - 4) y = level - 4;
        if (y < deepest) y = deepest;
        float ox = cx + 0.5f - x, oz = cz + 0.5f - z;
        if (ox * ox + oz * oz > radius * radius * 0.3f) heading = (float)m_atan2(oz, ox);
        heading += (rnd(101) - 50) * 0.01f;
    }
    float room = radius / 3.0f;
    carve(x, y, z, room, 2.4f);
    int n = (int)room + 1;
    for (int by = floori(y) - 3; by <= floori(y) + 3; by++)
        for (int bz = floori(z) - n; bz <= floori(z) + n; bz++)
            for (int bx = floori(x) - n; bx <= floori(x) + n; bx++)
                if (block_at(bx, by, bz) == STONE && rnd(5) == 0) set_block(bx, by, bz, CRYSTAL_ORE);
}
static void ores(void) {
    for (int y = 0; y < NY; y++) for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        if (block_at(x, y, z) != STONE || rnd(60)) continue;
        int type = y < 8 && rnd(3) == 0 ? CRYSTAL_ORE : rnd(5) < 3 ? COPPER_ORE : IRON_ORE;
        int p[3] = { x, y, z };
        for (int i = 0; i < 5; i++) {
            if (block_at(p[0], p[1], p[2]) == STONE) set_block(p[0], p[1], p[2], type);
            int axis = rnd(3);
            p[axis] += rnd(2) * 2 - 1;
        }
    }
}
// A pond sunk into level ground, with a sand and clay bed. With a stream, water runs
// on from it to the edge of the island and over.
static int pond(float cx, float cz, float r, float out, int stream) {
    int low = NY, high = 0;
    for (int z = floori(cz - r - 1); z <= floori(cz + r + 1); z++) for (int x = floori(cx - r - 1); x <= floori(cx + r + 1); x++) {
        int y = top_at(x, z);
        if (y < 0 || block_at(x, y, z) != MOSS) return 0;
        if (y < low) low = y;
        if (y > high) high = y;
    }
    if (high - low > 1) return 0;
    for (int z = floori(cz - r - 1); z <= floori(cz + r + 1); z++) for (int x = floori(cx - r - 1); x <= floori(cx + r + 1); x++) {
        float dx = x + 0.5f - cx, dz = z + 0.5f - cz, d = dx * dx + dz * dz;
        int y = top_at(x, z);
        if (d < r * r) {
            if (y > low) set_block(x, y, z, AIR);
            set_block(x, low, z, WATER); set_block(x, low - 1, z, rnd(3) ? SAND : CLAY);
            if (!block_at(x, low - 2, z)) set_block(x, low - 2, z, STONE);
        } else if (d < (r + 1) * (r + 1)) set_block(x, y, z, rnd(3) ? SAND : CLAY);
    }
    for (int i = 0; stream && i < 60; i++) {
        int x = floori(cx + (float)m_cos(out) * i * 0.5f), z = floori(cz + (float)m_sin(out) * i * 0.5f), y = top_at(x, z);
        if (y < 0) break;
        if (block_at(x, y, z) != WATER) set_block(x, y, z, WATER);
    }
    return 1;
}
// An old tower, mostly fallen in, around a treasure chest. Where there is no level room
// for one, just the chest.
static void ruin(int cx, int cz, int radius) {
    for (int tries = 0; tries < 160; tries++) {
        int x = cx - radius + rnd(radius * 2 + 1), z = cz - radius + rnd(radius * 2 + 1), span = tries < 120 ? 2 : 0;
        int low = NY, high = 0;
        for (int dz = -span - 1; dz <= span + 1; dz++) for (int dx = -span - 1; dx <= span + 1; dx++) {
            int y = ground_at(x + dx, z + dz) - 1, type = block_at(x + dx, y, z + dz);
            if (type != MOSS && type != SNOW) y = -NY;
            if (y < low) low = y;
            if (y > high) high = y;
        }
        if (low < 0 || high - low > span / 2 || high > NY - 8) continue;
        for (int dz = -span; dz <= span; dz++) for (int dx = -span; dx <= span; dx++) {
            int side = absf(dx) == 2, end = absf(dz) == 2, wall = side && end ? 3 + rnd(2) : (side || end) && (dx || dz > 0) ? rnd(4) : 0;
            set_block(x + dx, high + 1, z + dz, AIR);
            for (int y = low; span && y <= high + wall; y++) set_block(x + dx, y, z + dz, rnd(3) ? COBBLE : SLATE);
        }
        set_block(x, high + 1, z, CHEST);
        return;
    }
}
// Another in a cave: somewhere with a floor, a roof and the island overhead.
static void bury(int cx, int cz, int radius, int level) {
    for (int tries = 0; tries < 4000; tries++) {
        int x = cx - radius + rnd(radius * 2 + 1), z = cz - radius + rnd(radius * 2 + 1), y = 1 + rnd(level);
        if (block_at(x, y, z) || !natural(block_at(x, y - 1, z)) || block_at(x, y + 1, z) || top_at(x, z) < y + 4) continue;
        set_block(x, y, z, CHEST);
        return;
    }
}
static int chests_left(void) {
    int n = 0;
    for (int i = 0; i < NX * NY * NZ; i++) n += (&g.block[0][0][0])[i] == CHEST;
    return n;
}
// Animals start on open moss, a few near you and the rest anywhere.
static void add_animals(void) {
    u32 n = g.seed * 2654435761u + 77;
    for (int i = 0; i < 4000 && g.animals < ANIMALS; i++) {
        n = n * 1664525u + 1013904223u;
        int near = g.animals < 5 && i < 1000;
        int x = (int)(n >> 8) % NX, z = (int)(n >> 16) % NZ;
        if (near) { x = (int)g.x - 12 + (int)(n >> 8) % 25; z = (int)g.z - 12 + (int)(n >> 17) % 25; }
        int y = ground_at(x, z), dx = x - (int)g.x, dz = z - (int)g.z;
        if (y < 1 || block_at(x, y - 1, z) != MOSS || dx * dx + dz * dz < 9 || !body_fits(x + 0.5f, y, z + 0.5f, 0.3f, 0.8f)) continue;
        u32 a = g.animals++;
        g.animal[a].x = x + 0.5f; g.animal[a].y = y; g.animal[a].z = z + 0.5f;
        g.animal[a].yaw = (float)(a % 6) - 3; g.animal[a].kind = a % 3;
    }
}
static void make_world(u32 survival, u32 seed) {
    memset(&g, 0, sizeof g);
    g.magic = MAGIC; g.version = SAVE_VERSION;
    g.survival = survival; g.health = g.food = g.hearts = MOST;
    g.seed = seed; seed_ = (u64)seed + 1;
    struct { int x, z, radius, level; } land[11];
    land[0].x = 20; land[0].z = 17; land[0].radius = 11 + rnd(4); land[0].level = 13 + rnd(4);
    for (int i = 0; i < 2; i++) {
        land[1 + i].x = (i ? 31 : 8) + rnd(3); land[1 + i].z = (i ? 29 : 31) + rnd(i ? 4 : 3);
        land[1 + i].radius = (i ? 6 : 5) + rnd(3); land[1 + i].level = 12 + rnd(6);
    }
    static const int centers[8][2] = {
        {57,19}, {73,63}, {29,72}, {58,44}, {14,54}, {53,79}, {87,27}, {84,87}
    };
    for (int i = 0; i < 8; i++) {
        land[3 + i].x = centers[i][0] + rnd(7) - 3; land[3 + i].z = centers[i][1] + rnd(7) - 3;
        land[3 + i].radius = (i < 3 ? 12 : 6) + rnd(5); land[3 + i].level = 12 + rnd(10);
    }
    for (int i = 0; i < 11; i++) island(land[i].x, land[i].z, land[i].radius, land[i].level);
    ores();
    // The first island's cave opens in view of the spawn; the others have to be found.
    for (int i = 0; i < 11; i++) if (land[i].radius >= 9)
        cave(land[i].x, land[i].z, land[i].radius, land[i].level, i ? rnd(628) * 0.01f : 2.36f);
    // A still pond near the start, and streams falling from the bigger islands.
    for (int i = 0; i < 11; i++) for (int tries = 0; land[i].radius >= 9 && tries < 40; tries++) {
        float angle = i ? rnd(628) * 0.01f : (rnd(240) - 100) * 0.01f, away = land[i].radius * (0.3f + rnd(40) * 0.01f);
        if (pond(land[i].x + 0.5f + (float)m_cos(angle) * away, land[i].z + 0.5f + (float)m_sin(angle) * away,
                 tries < 20 && i ? 2.6f : 1.8f, angle, i > 0)) break;
    }
    for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        int top = top_at(x, z);
        for (int y = 1; y < top - 1; y++) {
            int below = block_at(x, y - 1, z);
            if (!block_at(x, y, z) && (below == STONE || (below >= COPPER_ORE && below <= CRYSTAL_ORE)) && rnd(9) == 0)
                set_block(x, y, z, GLOWCAP);
        }
    }
    // Lantern links join the four main islands, with four more on the bedrock so that
    // a fall leads to a way back up.
    int links[8][2] = { {15,13}, {land[3].x,land[3].z}, {land[4].x,land[4].z}, {land[5].x,land[5].z},
                        {5,8}, {40,36}, {74,42}, {40,58} };
    for (int z = 3; z < NZ - 3; z++) for (int x = 3; x < NX - 3; x++) {
        int y = top_at(x, z);
        if (y < 0 || block_at(x, y, z) != MOSS) continue;
        // Leave the spawn and its forward view clear, even on densely wooded seeds.
        if (x >= 18 && x <= 22 && z >= 8 && z <= 14) continue;
        int near = 0;
        for (int i = 0; i < 4; i++) near |= absf(x - links[i][0]) <= 3 && absf(z - links[i][1]) <= 3;
        if (rnd(95) == 0 && !near) tree(x, z);
        else if (rnd(11) == 0) set_block(x, y + 1, z, BLOOM + rnd(4));
    }
    for (int i = 0; i < 8; i++) {
        int x = links[i][0], z = links[i][1], y = 0;
        if (i < 4) y = ground_at(x, z);
        set_block(x, y, z, COPPER); set_block(x, y + 1, z, LAMP);
    }
    // A few lantern-topped pillars, and stepping stones leading towards the small island.
    for (int i = 0; i < 3; i++) {
        int x = 19 + i * 3, z = 21 - i * 2, y = ground_at(x, z);
        for (int j = 0; j <= i; j++) set_block(x, y + j, z, CLAY);
        set_block(x, y + i + 1, z, LAMP);
    }
    for (int i = 0; i < 4; i++) set_block(16 - i * 2, land[0].level, 26 + i, STONE);
    // Timber is the first thing survival needs, so the first island always has some trees.
    for (int i = 0, trees = 0; i < 200 && trees < 3; i++) {
        int x = land[0].x - 8 + rnd(17), z = land[0].z - 3 + rnd(12), y = top_at(x, z);
        if (y < 0 || block_at(x, y, z) != MOSS || (absf(x - 15) <= 3 && absf(z - 13) <= 3) || (x >= 17 && x <= 27 && z <= 22)) continue;
        tree(x, z); trees++;
    }
    // The highest island is cold enough for snow.
    int high = 3;
    for (int i = 4; i < 11; i++) if (land[i].level > land[high].level) high = i;
    for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) for (int y = land[high].level; y < NY; y++) {
        int dx = x - land[high].x, dz = z - land[high].z;
        if (dx * dx + dz * dz < land[high].radius * land[high].radius && block_at(x, y, z) == MOSS) set_block(x, y, z, SNOW);
    }
    // Treasure on every island but the first, and in every cave.
    for (int i = 0; i < 11; i++) {
        if (i) ruin(land[i].x, land[i].z, land[i].radius);
        if (land[i].radius >= 9) bury(land[i].x, land[i].z, land[i].radius, land[i].level);
    }
    for (int i = 0; i < 200 && flow(); i++);
    g.x = 20.5f; g.y = top_at(20, 10) + 1 + EYE_HEIGHT + 0.001f;
    g.z = 10.5f; g.pitch = -0.42f; g.selected = TIMBER;
    add_animals();
    seed_ = 0;                      // what happens from here on is chance again, not the seed
    changed = 1;
}
// Refuse unreadable or incompatible saves instead of silently replacing someone's garden.
static int load_world(void) {
    UINTN len = 0;
    char *data = read_file(save_path, &len);
    if (data && len == sizeof g) memcpy(&g, data, sizeof g);
    if (data) free(data);
    if (!data || len != sizeof g || g.magic != MAGIC || g.version != SAVE_VERSION) return 0;
    if (g.selected < MOSS || g.selected >= MATERIALS ||
        !(g.x >= RADIUS && g.x <= NX - RADIUS && g.y >= RADIUS && g.y <= NY - RADIUS &&
          g.z >= RADIUS && g.z <= NZ - RADIUS && g.yaw >= -PI && g.yaw <= PI && g.pitch >= -1.2f && g.pitch <= 1.2f)) return 0;
    for (int y = 0; y < NY; y++) for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++)
        if (g.block[y][z][x] >= STATES || g.block[y][z][x] == BEDROCK) return 0;
    if (g.seed > MOST_SEED || g.survival > 1 || g.tier > 4 || g.hearts < MOST || g.hearts > MOST_HEARTS ||
        g.creatures > 1 || g.weapon > WAND || g.coat > 1 || g.found > 99 || g.health < 1 || g.health > g.hearts || g.food > MOST || g.animals > ANIMALS) return 0;
    for (int i = 0; i < MATERIALS; i++) if (g.bag[i] > BAG_MOST) return 0;
    for (u32 i = 0; i < g.animals; i++)
        if (g.animal[i].kind > 2 || !(g.animal[i].x >= 0 && g.animal[i].x <= NX && g.animal[i].y >= 0 && g.animal[i].y <= NY &&
            g.animal[i].z >= 0 && g.animal[i].z <= NZ && g.animal[i].yaw >= -4 && g.animal[i].yaw <= 4)) return 0;
    changed = 0;
    return 1;
}
// The date and time to the minute, in a number that sorts; 0 if the clock can't be read.
static u32 clock_now(void) {
    EFI_TIME t;
    return get_time(&t) ? (((t.Year * 16u + t.Month) * 32 + t.Day) * 32 + t.Hour) * 64 + t.Minute : 0;
}
static int save_world(void) {
    g.saved = clock_now();
    if (!kind("/home/mine")) {
        FILE *folder = fopen_("/home/mine", MODE_READ | MODE_WRITE | MODE_CREATE, ATTR_DIR);
        if (folder) folder->Close(folder);
    }
    if (!write_file(save_path, &g, sizeof g)) { message("SAVE FAILED - CHECK FREE SPACE OR WRITE PROTECTION"); return 0; }
    changed = 0; message(g.survival ? "WORLD SAVED" : "GARDEN SAVED"); return 1;
}
