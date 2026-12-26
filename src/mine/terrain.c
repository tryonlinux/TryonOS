// terrain.c: making a world from its seed. Part of src/bin/games/mine.c.

static int top_at(int x, int z) {
    if (x < 0 || x >= NX || z < 0 || z >= NZ) return -1;
    for (int y = NY - 1; y >= 0; y--) if (g.block[y][z][x]) return y;
    return -1;
}
// Where something can stand: over the ground, replacing any plant there.
static int ground_at(int x, int z) {
    int y = top_at(x, z);
    return y >= 0 && plant(block_at(x, y, z)) ? y : y + 1;
}
// The sea lies all around the land, and its surface is the top of the blocks at SEA. A world
// from before there was land floats over a meadow in the middle, this far along each axis.
enum { SEA = 22, OLD_X = 96, OLD_Y = 40, OLD_Z = 96, OLD_AT = 80, OLD_UP = SEA + 2 };
static int floating;            // whether there is one, which nothing may grow into
static int kept(int x, int z, int around) {
    return floating && x >= OLD_AT - around && x < OLD_AT + OLD_X + around && z >= OLD_AT - around && z < OLD_AT + OLD_Z + around;
}
// Smooth hills and hollows, 0 to 1, with a random height at every corner of a grid.
static float corner(int x, int z, u32 which) {
    u32 n = (u32)x * 374761393u + (u32)z * 668265263u + (g.seed + which * 7919u) * 2654435761u;
    n = (n ^ n >> 13) * 1274126177u; n = (n ^ n >> 15) * 2246822519u;
    return ((n ^ n >> 16) & 0xffff) / 65535.0f;
}
static float hills(int x, int z, int size, u32 which) {
    int cx = x / size, cz = z / size;
    float u = (float)(x % size) / size, v = (float)(z % size) / size;
    u *= u * (3 - 2 * u); v *= v * (3 - 2 * v);
    float a = corner(cx, cz, which), b = corner(cx + 1, cz, which), c = corner(cx, cz + 1, which), d = corner(cx + 1, cz + 1, which);
    return (a + (b - a) * u) * (1 - v) + (c + (d - c) * u) * v;
}
// How warm a column is: snow in the north, desert in the south, wandering in between.
enum { COLD, MILD, HOT };
static int climate(int x, int z) {
    float warm = (float)z / NZ + (hills(x, z, 60, 5) - 0.5f) * 0.28f + (hills(x, z, 17, 6) - 0.5f) * 0.08f;
    return warm < 0.29f ? COLD : warm > 0.72f ? HOT : MILD;
}
static int height(int x, int z) {
    float h = hills(x, z, 72, 1) * 0.58f + hills(x, z, 30, 2) * 0.3f + hills(x, z, 12, 3) * 0.12f;
    // There is always land in the middle, north and south, and always sea before the walls.
    float dx = (x - NX / 2) / (NX / 2.0f), dz = (z - NZ / 2) / (NZ / 2.0f), out = (float)m_sqrt(dx * dx + dz * dz);
    h += out < 0.45f ? (0.45f - out) * 0.3f : 0;
    float pole = (float)m_sqrt(dx * dx + (absf(dz) - 0.6f) * (absf(dz) - 0.6f));
    h += pole < 0.4f ? (0.4f - pole) * 0.4f : 0;
    float edge = absf(dx) > absf(dz) ? absf(dx) : absf(dz);
    if (edge > 0.72f) h -= (edge - 0.72f) * 1.5f;
    float y = SEA + 0.5f + (h - 0.4f) * (h < 0.4f ? 45 : 24);   // broad plains, easy to walk
    if (h > 0.6f) y += (h - 0.6f) * 80;                 // and mountains
    if (kept(x, z, 20)) {
        int ax = x < OLD_AT ? OLD_AT - x : x - OLD_AT - OLD_X + 1, az = z < OLD_AT ? OLD_AT - z : z - OLD_AT - OLD_Z + 1;
        int far = ax > az ? ax : az;
        y += (OLD_UP - 1 - y) * (far > 0 ? 1 - far / 21.0f : 1);
    }
    return y < 6 ? 6 : y > 48 ? 48 : (int)y;
}
static void land(void) {
    for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        int top = height(x, z), warm = climate(x, z), over = STONE, under = STONE;
        if (kept(x, z, 0)) { over = MOSS; under = EARTH; }
        else if (top <= SEA + 1) { over = top < SEA - 4 && hills(x, z, 9, 7) > 0.6f ? CLAY : SAND; under = SAND; }
        else if (warm == HOT) { over = SAND; under = SANDSTONE; }
        else { over = warm == COLD || top > 41 ? SNOW : MOSS; under = EARTH; }
        for (int y = 0; y <= top; y++) g.block[y][z][x] = (u8)(y == top ? over : y > top - 4 ? under : STONE);
        for (int y = top + 1; y <= SEA; y++) g.block[y][z][x] = WATER;
    }
}
// Islands in the sky taper to a point far below.
static void island(int cx, int cz, int radius, int level) {
    for (int z = cz - radius; z <= cz + radius; z++) for (int x = cx - radius; x <= cx + radius; x++) {
        int dx = x - cx, dz = z - cz, d = dx * dx + dz * dz;
        if (d >= radius * radius) continue;
        int rim = radius * radius - d;
        int top = level + (rim > radius * radius / 2) + (rim > radius * radius * 4 / 5);
        for (int y = top - 2 - rim / radius; y <= top; y++)
            set_block(x, y, z, y == top ? MOSS : y >= top - 2 ? EARTH : STONE);
    }
}
static void leaf(int x, int y, int z) { if (!full(block_at(x, y, z))) set_block(x, y, z, LEAVES); }
static void tree(int x, int z) {
    int y = top_at(x, z) + 1;
    for (int dz = -2; dz <= 2; dz++) for (int dx = -2; dx <= 2; dx++)
        for (int dy = 2; dy <= 4; dy++)
            if (dx * dx + dz * dz + (dy - 3) * (dy - 3) < 7) leaf(x + dx, y + dy, z + dz);
    for (int dy = 0; dy < 4; dy++) set_block(x, y + dy, z, TIMBER);
}
// In the snow they are tall and narrow, in skirts, with snow on top.
static void pine(int x, int z) {
    int y = top_at(x, z) + 1;
    for (int dy = 2; dy <= 7; dy++) {
        int r = dy == 7 ? 0 : dy % 2 ? 1 : 2;
        for (int dz = -r; dz <= r; dz++) for (int dx = -r; dx <= r; dx++)
            if (absf(dx) + absf(dz) <= r + (r == 1 ? 0 : 1)) leaf(x + dx, y + dy, z + dz);
    }
    for (int dy = 0; dy < 6; dy++) set_block(x, y + dy, z, TIMBER);
    set_block(x, y + 8, z, SNOW);
}
static int natural(int type) { return type == MOSS || type == EARTH || type == STONE || (type >= COPPER_ORE && type <= CRYSTAL_ORE); }
static void carve(float cx, float cy, float cz, float r, float ry) {
    static const int beside[5][3] = { {1,0,0}, {-1,0,0}, {0,0,1}, {0,0,-1}, {0,1,0} };
    for (int y = floori(cy - ry); y <= floori(cy + ry); y++)
        for (int z = floori(cz - r); z <= floori(cz + r); z++)
            for (int x = floori(cx - r); x <= floori(cx + r); x++) {
                float dx = (x + 0.5f - cx) / r, dy = (y + 0.5f - cy) / ry, dz = (z + 0.5f - cz) / r;
                if (dx * dx + dy * dy + dz * dz >= 1 || !natural(block_at(x, y, z)) || (kept(x, z, 1) && y > SEA - 4)) continue;
                int damp = 0;           // never let the sea in
                for (int i = 0; i < 5; i++) damp |= water(block_at(x + beside[i][0], y + beside[i][1], z + beside[i][2]));
                if (!damp) set_block(x, y, z, AIR);
            }
}
// A sloping way in from the grass, then a winding passage down through chambers lined with
// crystal. The last one hides a chest.
static void cave(int fromx, int fromz, float heading, int deepest) {
    float x = fromx + 0.5f, z = fromz + 0.5f, y = top_at(fromx, fromz) + 1.5f;
    for (int i = 1; i <= 84; i++) {
        carve(x, y, z, 1.8f, 1.8f);
        if (i % 42 == 0) {
            float room = 3.5f + rnd(3);
            int n = (int)room + 1;
            carve(x, y, z, room, 2.4f);
            for (int by = floori(y) - 3; by <= floori(y) + 3; by++)
                for (int bz = floori(z) - n; bz <= floori(z) + n; bz++)
                    for (int bx = floori(x) - n; bx <= floori(x) + n; bx++)
                        if (block_at(bx, by, bz) == STONE && rnd(5) == 0) set_block(bx, by, bz, CRYSTAL_ORE);
        }
        if (i == 84) break;
        x += (float)m_cos(heading) * 0.8f; z += (float)m_sin(heading) * 0.8f;
        y += i < 14 ? -0.4f : (rnd(3) - 1) * 0.3f - 0.15f;
        if (y < deepest) y = deepest;
        if (x < 12 || x > NX - 12 || z < 12 || z > NZ - 12) heading += PI;
        heading += (rnd(101) - 50) * 0.01f;
    }
    int bx = floori(x), by = floori(y), bz = floori(z);
    if (block_at(bx, by, bz)) return;
    while (!block_at(bx, by - 1, bz)) by--;
    set_block(bx, by, bz, CHEST);
}
static void ores(void) {
    for (int y = 0; y < 50; y++) for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        if (g.block[y][z][x] != STONE || rnd(60)) continue;
        int type = y < 12 && rnd(3) == 0 ? CRYSTAL_ORE : rnd(5) < 3 ? COPPER_ORE : IRON_ORE;
        int p[3] = { x, y, z };
        for (int i = 0; i < 5; i++) {
            if (block_at(p[0], p[1], p[2]) == STONE) set_block(p[0], p[1], p[2], type);
            int axis = rnd(3);
            p[axis] += rnd(2) * 2 - 1;
        }
    }
}
static int by_start(float x, float z, float around) { return absf(x - g.start[0]) < around && absf(z - g.start[1]) < around; }
// A pond sunk into level ground, with a sand and clay bed. With a stream, water runs
// on from it to the edge of the island and over.
static int pond(float cx, float cz, float r, float out, int stream) {
    int low = NY, high = 0;
    for (int z = floori(cz - r - 1); z <= floori(cz + r + 1); z++) for (int x = floori(cx - r - 1); x <= floori(cx + r + 1); x++) {
        int y = top_at(x, z);
        if (y < 0 || block_at(x, y, z) != MOSS || kept(x, z, 0)) return 0;
        if (y < low) low = y;
        if (y > high) high = y;
    }
    if (high - low > 1 || by_start(cx, cz, r + 3)) return 0;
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
        if (y < low - 3) break;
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
            if ((type != MOSS && type != SNOW && type != SAND) || kept(x + dx, z + dz, 0)) y = -NY;
            if (y < low) low = y;
            if (y > high) high = y;
        }
        if (low < 0 || high - low > span / 2 || high > NY - 8 || by_start(x, z, 8)) continue;
        int stone = block_at(x, high, z) == SAND ? SANDSTONE : COBBLE;
        for (int dz = -span; dz <= span; dz++) for (int dx = -span; dx <= span; dx++) {
            int side = absf(dx) == 2, end = absf(dz) == 2, wall = side && end ? 3 + rnd(2) : (side || end) && (dx || dz > 0) ? rnd(4) : 0;
            set_block(x + dx, high + 1, z + dz, AIR);
            for (int y = low; span && y <= high + wall; y++) set_block(x + dx, y, z + dz, rnd(3) ? stone : SLATE);
        }
        set_block(x, high + 1, z, CHEST);
        return;
    }
}
static int chests_left(void) {
    int n = 0;
    for (int i = 0; i < NX * NY * NZ; i++) n += (&g.block[0][0][0])[i] == CHEST;
    return n;
}
// Moves to the nearest place with level ground around it, and this far ahead: grass, or with
// any set, snow or sand too.
static int level_spot(int *atx, int *atz, int any, int ahead) {
    for (int r = 0; r < NX / 2; r++) for (int dz = -r; dz <= r; dz++) for (int dx = -r; dx <= r; dx += dz == -r || dz == r || !r ? 1 : 2 * r) {
        int x = *atx + dx, z = *atz + dz, y = top_at(x, z), good = y > SEA && !kept(x, z, 0);
        for (int bz = z - 2; good && bz <= z + 2 + ahead; bz++) for (int bx = x - 2; bx <= x + 2; bx++) {
            int by = top_at(bx, bz), type = block_at(bx, by, bz);
            if (absf(by - y) > 1 || !(type == MOSS || (any && (type == SNOW || type == SAND)))) { good = 0; break; }
        }
        if (good) { *atx = x; *atz = z; return 1; }
    }
    return 0;
}
// Animals start on open moss, a few near you and the rest anywhere.
static void add_animals(void) {
    u32 n = g.seed * 2654435761u + 77;
    for (int i = 0; i < 4000 && g.animals < ANIMALS; i++) {
        n = n * 1664525u + 1013904223u;
        int near = g.animals < 6 && i < 1000;
        int x = (int)(n >> 8) % NX, z = (int)(n >> 16) % NZ;
        if (near) { x = (int)g.x - 12 + (int)(n >> 8) % 25; z = (int)g.z - 12 + (int)(n >> 17) % 25; }
        int y = ground_at(x, z), dx = x - (int)g.x, dz = z - (int)g.z;
        if (y < 1 || block_at(x, y - 1, z) != MOSS || dx * dx + dz * dz < 9 || !body_fits(x + 0.5f, y, z + 0.5f, 0.3f, 0.8f)) continue;
        u32 a = g.animals++;
        g.animal[a].x = x + 0.5f; g.animal[a].y = y; g.animal[a].z = z + 0.5f;
        g.animal[a].yaw = (float)(a % 6) - 3; g.animal[a].kind = a % 3;
    }
}
// What grows wild on moss: mostly the small plants, and now and then something to farm or pick.
static int wild(void) {
    int n = rnd(40);
    return n == 0 ? WHEAT : n == 1 ? BERRIES : n == 2 ? PUMPKIN : n < 20 ? GRASS : BLOOM + rnd(4);
}
static void lantern_post(int x, int z) {
    int y = ground_at(x, z);
    set_block(x, y, z, COPPER); set_block(x, y + 1, z, LAMP);
}
static void make_world(u32 survival, u32 seed) {
    memset(&g, 0, sizeof g);
    light_stale = ALL;
    g.magic = MAGIC; g.version = SAVE_VERSION;
    g.survival = survival; g.health = g.food = g.hearts = MOST;
    g.seed = seed; seed_ = (u64)seed + 1;
    land();
    // You begin on the grass nearest the middle.
    int sx = NX / 2, sz = NZ / 2;
    if (!level_spot(&sx, &sz, 0, 12) && !level_spot(&sx, &sz, 0, 0)) level_spot(&sx, &sz, 1, 0);
    if (floating) { sx = OLD_AT + 20; sz = OLD_AT + 10; }
    g.start[0] = (u32)sx; g.start[1] = (u32)sz;
    // Three islands still float, over the lowest places found, each with a stream falling from it.
    int links[8][2] = { {sx - 5, sz + 3}, {0}, {0}, {0}, {60, 60}, {NX - 60, 60}, {60, NZ - 60}, {NX - 60, NZ - 60} };
    int radius[3];
    for (int i = 0; i < 3; i++) {
        int best = NY;
        for (int tries = 0; tries < 60; tries++) {
            int x = 34 + rnd(NX - 68), z = 34 + rnd(NZ - 68), y = height(x, z);
            for (int j = 0; j <= i; j++) if (absf(x - links[j][0]) < 40 && absf(z - links[j][1]) < 40) y = NY;
            if (kept(x, z, 14) || y >= best) continue;
            best = y; links[i + 1][0] = x; links[i + 1][1] = z;
        }
        radius[i] = 9 + rnd(4);
        if (best < NY) island(links[i + 1][0], links[i + 1][1], radius[i], 47 + rnd(5));
        else radius[i] = 0;
    }
    ores();
    // The first cave opens a short walk ahead of you; the others have to be found.
    for (int i = 0; i < 12; i++) for (int tries = 0; tries < 60; tries++) {
        float angle = i ? rnd(628) * 0.01f : 0.8f + rnd(140) * 0.01f;       // cos is x, sin is z
        int x = i ? 24 + rnd(NX - 48) : sx + (int)((float)m_cos(angle) * 13), z = i ? 24 + rnd(NZ - 48) : sz + (int)((float)m_sin(angle) * 13);
        int y = top_at(x, z);
        if (y < SEA + 3 || y > 46 || block_at(x, y, z) != MOSS || kept(x, z, 6) || (i && absf(x - sx) < 12 && absf(z - sz) < 12)) continue;
        cave(x, z, angle, 4 + rnd(12)); break;
    }
    // A still pond near the start, more all over the land, and the islands' streams.
    for (int i = 0; i < 3; i++) for (int tries = 0; radius[i] && tries < 40; tries++) {
        float angle = rnd(628) * 0.01f, away = radius[i] * (0.2f + rnd(40) * 0.01f);
        if (pond(links[i + 1][0] + 0.5f + (float)m_cos(angle) * away, links[i + 1][1] + 0.5f + (float)m_sin(angle) * away, 1.8f, angle, 1)) break;
    }
    for (int tries = 0; tries < 60; tries++) {
        float angle = rnd(628) * 0.01f, away = 7 + rnd(9);
        if (pond(sx + (float)m_cos(angle) * away, sz + (float)m_sin(angle) * away, 2.2f, 0, 0)) break;
    }
    for (int i = 0; i < 90; i++) pond(20 + rnd(NX - 40), 20 + rnd(NZ - 40), 1.8f + rnd(3), 0, 0);
    for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        int top = top_at(x, z);
        for (int y = 1; y < top - 1; y++) {
            int below = g.block[y - 1][z][x];
            if (!g.block[y][z][x] && y < 40 && (below == STONE || (below >= COPPER_ORE && below <= CRYSTAL_ORE)) && rnd(9) == 0)
                set_block(x, y, z, GLOWCAP);
        }
    }
    // Lantern links join the start, the islands and the four corners of the land.
    for (int i = 0; i < 8; i++) {
        if (i > 3) level_spot(&links[i][0], &links[i][1], 1, 0);
        if ((!floating || i) && (i < 1 || i > 3 || radius[i - 1])) lantern_post(links[i][0], links[i][1]);
    }
    // Three lantern-topped pillars to begin from.
    for (int i = 0; !floating && i < 3; i++) {
        int x = sx - 1 + i * 3, z = sz + 11 - i * 2, y = ground_at(x, z);
        for (int j = 0; j <= i; j++) set_block(x, y + j, z, CLAY);
        set_block(x, y + i + 1, z, LAMP);
    }
    for (int z = 3; z < NZ - 3; z++) for (int x = 3; x < NX - 3; x++) {
        int y = top_at(x, z), type = block_at(x, y, z);
        // Leave the start and the view ahead clear, even in a forest.
        if (y <= SEA || y > NY - 10 || kept(x, z, 3) || (absf(x - sx) <= 2 && z >= sz - 2 && z <= sz + 6)) continue;
        int near = x > sx - 5 && x < sx + 9 && z > sz && z < sz + 15, wood = hills(x, z, 34, 8) > 0.52f;
        for (int i = 0; i < 8; i++) near |= absf(x - links[i][0]) <= 3 && absf(z - links[i][1]) <= 3;
        if (type == MOSS) {
            if (rnd(wood ? 26 : 260) == 0 && !near) tree(x, z);
            else if (rnd(11) == 0) set_block(x, y + 1, z, wild());
        } else if (type == SNOW) {
            if (rnd(wood ? 34 : 200) == 0 && !near) pine(x, z);
            else if (rnd(70) == 0) set_block(x, y + 1, z, FERN);
        } else if (type == SAND && y > SEA + 1 && climate(x, z) == HOT) {
            if (rnd(90) == 0 && !near) for (int i = 2 + rnd(2); i; i--) set_block(x, y + i, z, CACTUS);
            else if (rnd(120) == 0) set_block(x, y + 1, z, GRASS);
        }
    }
    if (!floating) {
        // Timber and food come first in survival, so some trees, wheat, berries and a pumpkin
        // always grow close by.
        static const u8 first[] = { TIMBER, TIMBER, TIMBER, WHEAT, WHEAT, WHEAT, BERRIES, PUMPKIN };
        for (int i = 0, n = 0; i < 900 && n < 8; i++) {
            int x = sx - 14 + rnd(29), z = sz - 10 + rnd(25), y = ground_at(x, z);
            if (block_at(x, y - 1, z) != MOSS || (n < 3 && i < 600 && x > sx - 9 && x < sx + 9 && z > sz - 3 && z < sz + 15) ||
                (n < 3 && by_start(x, z, 4)) || (absf(x - sx) <= 2 && z <= sz + 7)) continue;
            if (n < 3) { set_block(x, y, z, AIR); tree(x, z); } else set_block(x, y, z, first[n]);
            n++;
        }
    }
    // Treasure in ruins on every island and here and there on the land, besides what the caves hold.
    for (int i = 0; i < 14; i++) {
        if (i < 3 && radius[i]) ruin(links[i + 1][0], links[i + 1][1], radius[i]);
        if (i >= 3) ruin(32 + rnd(NX - 64), 32 + rnd(NZ - 64), 12);
    }
    for (int i = 0; i < 200 && flow(); i++);
    g.x = sx + 0.5f; g.y = ground_at(sx, sz) + EYE_HEIGHT + 0.001f;
    g.z = sz + 0.5f; g.pitch = -0.2f; g.selected = TIMBER;
    add_animals();
    seed_ = 0;                      // what happens from here on is chance again, not the seed
    changed = 1;
}
