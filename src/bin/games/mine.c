// Mine: a little floating garden to reshape, one block at a time.
// Explore, combine materials, and build something of your own. No borrowed assets.
#include "game.h"

ABOUT("[seed | random]", "a first-person sky garden: walk, jump and build (F1 controls, saves on quit)")

enum { NX = 96, NY = 40, NZ = 96, SAVE_VERSION = 3 };
// Existing material numbers stay fixed: saved worlds store these byte values directly.
enum { AIR, MOSS, STONE, TIMBER, CLAY, LAMP, EARTH, LEAVES, SAND, SNOW, BRICK,
       SLATE, MARBLE, COBBLE, BASALT, SANDSTONE, COPPER, IRON, BRASS, CRYSTAL,
       BLUE_TILE, WHITE_TILE, RED_TILE, PLASTER, CORK, CARVED,
       BLOOM, GRASS, MUSHROOM, FERN, SLAB,
       COPPER_ORE, IRON_ORE, CRYSTAL_ORE, GLOWCAP, GLASS, MATERIALS, BEDROCK = MATERIALS };
#define PI 3.14159265f
#define SAVE_PATH "/home/.cairn"
#define REACH 7.0f
#define RADIUS 0.22f
#define EYE_HEIGHT 1.4f

// Keep the original header and material numbers; version 1 grids migrate row by row.
// Coordinates are the eyes. Falling velocity is deliberately not persisted.
static struct {
    u32 magic, version;
    float x, y, z, yaw, pitch;
    u32 selected;
    u8 block[NY][NZ][NX];
    u32 seed;
} g;
static char save_path[48] = SAVE_PATH;
static u32 new_seed;
typedef struct { int x, y, z, nx, ny, nz, type; float t; } Hit;
static int W, H, ui, help = 1, changed, redraw = 1;
static u32 *pic;
static char notice[64];
static u64 notice_until;
static float velocity_y;
static float walk_phase;
static float swing_time = -1;
static u32 chips;               // colour of what the last strike broke off, or 0
static int menu, cursor, zoom;
static float day = 0.15f;       // 0 sunrise, DUSK sunset, 1 the next sunrise; each visit starts in the morning
#define DUSK 0.65f
#define DAY_SECONDS 720
static const short ore_sound[] = { 190, 35, 740, 50, 990, 70, 0, 0 };
static const short mine_sound[] = { 190, 35, 110, 45, 0, 0 };
static const short place_sound[] = { 390, 30, 520, 40, 0, 0 };
static const short craft_sound[] = { 523, 65, 659, 65, 784, 100, 0, 0 };
static const short jump_sound[] = { 280, 35, 420, 45, 0, 0 };
static const short travel_sound[] = { 440, 65, 660, 65, 880, 140, 0, 0 };
static const struct { int a, b, result; } recipes[] = {
    { TIMBER, STONE, CARVED }, { CLAY, SAND, BRICK }, { COPPER, CRYSTAL, LAMP },
    { SAND, SNOW, WHITE_TILE }, { STONE, LEAVES, MOSS },
    { STONE, SAND, SANDSTONE }, { COPPER, IRON, BRASS }, { SNOW, CLAY, PLASTER },
    { TIMBER, LEAVES, CORK }, { CRYSTAL, CLAY, RED_TILE },
    { COPPER_ORE, TIMBER, COPPER }, { IRON_ORE, TIMBER, IRON }, { CRYSTAL_ORE, STONE, CRYSTAL },
    { SAND, TIMBER, GLASS }, { MUSHROOM, CRYSTAL, GLOWCAP }
};
enum { RECIPES = sizeof recipes / sizeof recipes[0] };
static const u32 colors[MATERIALS + 1] = {
    0, 0x83b96a, 0xa5b3b8, 0xc69c68, 0xd8846c, 0xffd585, 0x93745d, 0x4e9880,
    0xe5cf8d, 0xf1f7fa, 0xba6555, 0x697a96, 0xe0d9d1, 0x929c8a, 0x515969,
    0xd5b17c, 0xc88158, 0xc2ccd0, 0xd8b555, 0xa19ee6, 0x598fbf, 0xe7ece1,
    0xbe786c, 0xf0d9b6, 0xb99968, 0x9c714e,
    0xf6bc65, 0x78b66d, 0xd88c78, 0x5da78c, 0xa5b3b8,
    0xbb8c72, 0xc9b9a0, 0x9a93d0, 0x7fe0d0, 0xcfe9ee, 0x56616b
};
static const char *names[MATERIALS + 1] = {
    "AIR", "MOSS", "STONE", "TIMBER", "CLAY", "LANTERN", "EARTH", "LEAVES",
    "SAND", "SNOW", "BRICK", "SLATE", "MARBLE", "COBBLE", "BASALT", "SANDSTONE",
    "COPPER", "IRON", "BRASS", "CRYSTAL", "BLUE TILE", "WHITE TILE", "RED TILE",
    "PLASTER", "CORK", "CARVED WOOD", "SUNBLOOM", "GRASS TUFT", "MUSHROOM", "FERN", "STONE SLAB",
    "COPPER ORE", "IRON ORE", "CRYSTAL ORE", "GLOWCAP", "GLASS", "BEDROCK"
};

static int inside(int x, int y, int z) { return x >= 0 && x < NX && y >= 0 && y < NY && z >= 0 && z < NZ; }
static int block_at(int x, int y, int z) {
    if (inside(x, y, z)) return g.block[y][z][x];
    // The shell sits outside the editable grid, preserving even old edge builds.
    if (x >= -1 && x <= NX && z >= -1 && z <= NZ && y >= -1 && y < NY) return BEDROCK;
    return AIR;
}
static void set_block(int x, int y, int z, int type) { if (inside(x, y, z)) g.block[y][z][x] = (u8)type; }
static int plant(int type) { return (type >= BLOOM && type <= FERN) || type == GLOWCAP; }
static int floori(float x) { int i = (int)x; return x < i ? i - 1 : i; }
static float absf(float x) { return x < 0 ? -x : x; }
static u32 blend(u32 a, u32 b, int t) {
    // Red and blue together, 16 bits apart. Every pixel comes through here several times.
    u32 to = (u32)(t + (t >> 7)), from = 256 - to;     // 0..255 becomes 0..256
    return (((a & 0xff00ff) * from + (b & 0xff00ff) * to) >> 8 & 0xff00ff) |
           (((a & 0x00ff00) * from + (b & 0x00ff00) * to) >> 8 & 0x00ff00);
}
static void message(const char *s) {
    scpy(notice, s); notice_until = time_us() + 3000000; redraw = 1;
}
static int clear_at(float x, float y, float z) {
    if (x < RADIUS || x > NX - RADIUS || y < EYE_HEIGHT || y > NY - RADIUS || z < RADIUS || z > NZ - RADIUS) return 0;
    for (int by = floori(y - EYE_HEIGHT); by <= floori(y + RADIUS); by++)
        for (int dz = -1; dz <= 1; dz += 2)
            for (int dx = -1; dx <= 1; dx += 2)
                {
                    int type = block_at(floori(x + dx * RADIUS), by, floori(z + dz * RADIUS));
                    if (type && !plant(type) && y - EYE_HEIGHT < by + (type == SLAB ? 0.5f : 1)) return 0;
                }
    return 1;
}

// --------------------------------------------------------------- light
// Daylight in the high four bits, lantern light in the low four, both 0..15. Worked out
// from the blocks whenever they change and never saved. Each spread visits a cell once.
static u8 light[NY][NZ][NX];
static u32 queue[NX * NY * NZ];
static int queued, light_stale = 1;
static int lets_light(int type) { return !type || plant(type) || type == GLASS || type == SLAB || type == LEAVES; }
static void light_from(int x, int y, int z) { queue[queued++] = (u32)((y * NZ + z) * NX + x); }
static void spread(int shift) {
    static const int dirs[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
    for (int i = 0; i < queued; i++) {
        int at = (int)queue[i], x = at % NX, z = at / NX % NZ, y = at / (NX * NZ);
        int level = (light[y][z][x] >> shift & 15) - 1;
        if (level <= 0) continue;
        for (int d = 0; d < 6; d++) {
            int nx = x + dirs[d][0], ny = y + dirs[d][1], nz = z + dirs[d][2];
            if (!inside(nx, ny, nz) || !lets_light(g.block[ny][nz][nx])) continue;
            // A slab fills the bottom of its cell: light reaches its top but not below it.
            if (g.block[ny > y ? ny : y][nz][nx] == SLAB && ny != y) continue;
            u8 *p = &light[ny][nz][nx];
            if ((*p >> shift & 15) >= level) continue;
            *p = (u8)((*p & ~(15 << shift)) | level << shift);
            light_from(nx, ny, nz);
        }
    }
    queued = 0;
}
static void relight(void) {
    static u8 open[NZ][NX];     // the lowest cell in each column that sees the sky (NY: none)
    memset(light, 0, sizeof light);
    for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        int y = NY;
        while (y > 0) {
            int type = g.block[y - 1][z][x];
            if (type && !plant(type) && type != GLASS && type != SLAB) break;
            light[--y][z][x] = 15 << 4;
            if (type == SLAB) break;
        }
        open[z][x] = (u8)y;
    }
    // Only sky cells beside a roofed column, or at the bottom of their own, can light others.
    for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        int to = open[z][x] + 1;
        if (x && open[z][x - 1] > to) to = open[z][x - 1];
        if (x < NX - 1 && open[z][x + 1] > to) to = open[z][x + 1];
        if (z && open[z - 1][x] > to) to = open[z - 1][x];
        if (z < NZ - 1 && open[z + 1][x] > to) to = open[z + 1][x];
        for (int y = open[z][x]; y < to && y < NY; y++) light_from(x, y, z);
    }
    spread(4);
    for (int source = LAMP; source; source = source == LAMP ? GLOWCAP : 0) {
        int level = source == LAMP ? 14 : 9;
        for (int y = 0; y < NY; y++) for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++)
            if (g.block[y][z][x] == source && (light[y][z][x] & 15) < level) {
                light[y][z][x] = (u8)((light[y][z][x] & 0xf0) | level);
                light_from(x, y, z);
            }
        spread(0);
    }
    light_stale = 0;
}
// The light falling on a face is the light in the cell it looks into.
static int light_on(Hit h) {
    if (!plant(h.type) && !(h.type == SLAB && h.ny > 0)) { h.x += h.nx; h.y += h.ny; h.z += h.nz; }
    return inside(h.x, h.y, h.z) ? light[h.y][h.z][h.x] : 15 << 4;
}
static float sun_angle(void) { return day < DUSK ? day / DUSK * PI : PI + (day - DUSK) / (1 - DUSK) * PI; }
static float daylight(void) {
    float d = (float)m_sin(sun_angle()) * 3 + 0.35f;
    return d < 0 ? 0 : d > 1 ? 1 : d;
}
#define NIGHT 0x0b1522           // what unlit things fade to
// How far towards NIGHT a face fades, from its two kinds of light.
static int dimness(int lit, float sun) {
    float a = (lit >> 4) / 15.0f * (0.3f + 0.7f * sun), b = (lit & 15) / 15.0f;
    return (int)((1 - (a > b ? a : b)) * 215);
}

// --------------------------------------------------------------- islands and trees
static int top_at(int x, int z) {
    for (int y = NY - 1; y >= 0; y--) if (block_at(x, y, z)) return y;
    return -1;
}
// Where something can stand: over the ground, replacing any plant there.
static int ground_at(int x, int z) {
    int y = top_at(x, z);
    return y >= 0 && plant(block_at(x, y, z)) ? y : y + 1;
}
// Deep islands taper to a point far below, with room inside for caves.
static void island(int cx, int cz, int radius, int level, int deep) {
    for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        int dx = x - cx, dz = z - cz, d = dx * dx + dz * dz;
        if (d >= radius * radius) continue;
        int rim = radius * radius - d;
        int top = level + (rim > radius * radius / 2) + (rim > radius * radius * 4 / 5);
        int bottom = top - 2 - rim / (deep ? radius : radius * 2);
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
// These islands never touch the old 40 x 40 footprint, including its empty sky.
static void outer_islands(void) {
    island(57, 19, 17, 8, 0); island(73, 63, 19, 10, 0); island(29, 72, 18, 7, 0);
    island(58, 44, 12, 9, 0); island(14, 54, 11, 8, 0); island(53, 79, 11, 12, 0);
    island(87, 27, 7, 14, 0); island(84, 87, 8, 8, 0);
    tree(52, 17); tree(63, 21); tree(67, 61); tree(79, 69);
    tree(25, 68); tree(35, 77); tree(59, 43); tree(13, 55);
    for (int z = 1; z < NZ - 1; z++) for (int x = 1; x < NX - 1; x++) {
        if (x < 40 && z < 40) continue;
        int y = top_at(x, z);
        unsigned seed = (unsigned)(x * 137 + z * 199);
        if (y >= 0 && block_at(x, y, z) == MOSS && seed % 7 == 0)
            set_block(x, y + 1, z, BLOOM + seed / 7 % 4);
    }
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
static void make_world(u32 seed) {
    memset(&g, 0, sizeof g);
    g.magic = 0x4e524143; g.version = SAVE_VERSION;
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
    for (int i = 0; i < 11; i++) island(land[i].x, land[i].z, land[i].radius, land[i].level, 1);
    ores();
    // The first island's cave opens in view of the spawn; the others have to be found.
    for (int i = 0; i < 11; i++) if (land[i].radius >= 9)
        cave(land[i].x, land[i].z, land[i].radius, land[i].level, i ? rnd(628) * 0.01f : 2.36f);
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
    // A few lantern-topped cairns, and stepping stones leading towards the small island.
    for (int i = 0; i < 3; i++) {
        int x = 19 + i * 3, z = 21 - i * 2, y = ground_at(x, z);
        for (int j = 0; j <= i; j++) set_block(x, y + j, z, CLAY);
        set_block(x, y + i + 1, z, LAMP);
    }
    for (int i = 0; i < 4; i++) set_block(16 - i * 2, land[0].level, 26 + i, STONE);
    g.x = 20.5f; g.y = top_at(20, 10) + 1 + EYE_HEIGHT + 0.001f;
    g.z = 10.5f; g.pitch = -0.42f; g.selected = TIMBER;
    changed = 1;
}
// Refuse unreadable or incompatible saves instead of silently replacing someone's garden.
static int load_world(void) {
    if (!kind(save_path)) { make_world(new_seed); return 1; }
    UINTN len = 0;
    char *data = read_file(save_path, &len);
    if (!data || (len != sizeof g && len != sizeof g - 4 && len != 32 + 24 * 40 * 40)) { if (data) free(data); return 0; }
    memset(&g, 0, sizeof g); memcpy(&g, data, 32);
    int legacy = g.version == 1 && len == 32 + 24 * 40 * 40;
    int expanded = g.version == 2 && len == sizeof g - 4;
    if (g.magic != 0x4e524143 || (!legacy && !expanded && !(g.version == SAVE_VERSION && len == sizeof g))) { free(data); return 0; }
    g.seed = 0xffffffffu; // Older hand-built gardens have no generation seed.
    if (!legacy && !expanded) memcpy(&g.seed, data + 32 + sizeof g.block, 4);
    if (legacy) {
        for (int y = 0; y < 24; y++) for (int z = 0; z < 40; z++)
            memcpy(g.block[y][z], data + 32 + (y * 40 + z) * 40, 40);
    } else memcpy(g.block, data + 32, sizeof g.block);
    free(data);
    if (g.selected < MOSS || g.selected >= (legacy ? BLOOM : MATERIALS) ||
        !(g.x >= RADIUS && g.x <= (legacy ? 40 : NX) - RADIUS && g.y >= RADIUS && g.y <= (legacy ? 24 : NY) - RADIUS &&
          g.z >= RADIUS && g.z <= (legacy ? 40 : NZ) - RADIUS && g.yaw >= -PI && g.yaw <= PI && g.pitch >= -1.2f && g.pitch <= 1.2f)) return 0;
    for (int y = 0; y < NY; y++) for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++)
        if (g.block[y][z][x] >= (legacy ? BLOOM : MATERIALS)) return 0;
    if (g.seed > 2147483647u && g.seed != 0xffffffffu) return 0;
    if (legacy) outer_islands();
    if (legacy || expanded) { g.version = SAVE_VERSION; changed = 1; }
    // The first version let the player fly as a small cube. Lift a loaded eye position
    // just enough to fit the walking body, without changing any blocks in that garden.
    float y = g.y;
    for (int i = 0; i <= 14; i++) {
        g.y = y + i * 0.1f;
        if (clear_at(g.x, g.y, g.z)) return 1;
    }
    return 0;
}
static int save_world(void) {
    if (!write_file(save_path, &g, sizeof g)) { message("SAVE FAILED - CHECK FREE SPACE OR WRITE PROTECTION"); return 0; }
    changed = 0; message("GARDEN SAVED"); return 1;
}

// --------------------------------------------------------------- voxel ray casting
// Two crossed, cut-out surfaces give plants a silhouette rather than a solid cube.
static u32 plant_pixel(int type, int u, int v) {
    if (u < 0 || u > 15 || v < 0 || v > 15) return 0;
    int stem = (u == 7 || u == 8) && v < 11;
    if (type == BLOOM) {
        int dx = u - 8, dy = v - 11;
        if (dx * dx + dy * dy < 6) return 0x9c663e;
        if (absf(dx) + absf(dy) <= 5) return 0xf6bc65;
        if (stem || (v == 4 && u >= 4 && u <= 11)) return 0x5c9d72;
    } else if (type == GRASS) {
        if ((u == 7 && v < 14) || (u == 3 + v / 3 && v < 12) ||
            (u == 12 - v / 3 && v < 10)) return (u & 1) ? 0x8fc87b : 0x5b9d69;
    } else if (type == MUSHROOM) {
        int dx = u - 8, dy = v - 9;
        if (v >= 7 && dx * dx + dy * dy * 3 < 43) return (u + v * 3) % 7 == 0 ? 0xffe5bd : 0xd88c78;
        if (u >= 6 && u <= 9 && v < 8) return 0xdec8a5;
    } else if (type == FERN) {
        if (stem || (v >= 3 && v <= 13 && v % 3 != 0 && absf(u - 7) <= (14 - v) / 2))
            return (v & 1) ? 0x71bc91 : 0x478c77;
    } else if (type == GLOWCAP) {
        int dx = u - 8, dy = v - 7, ex = u - 3, ey = v - 4;
        if ((v >= 7 && dx * dx + dy * dy * 3 < 27) || (v >= 4 && ex * ex + ey * ey * 3 < 8))
            return (u * 3 + v) % 5 == 0 ? 0xe8fff4 : 0x7fe0d0;
        if (((u == 7 || u == 8) && v < 7) || (u == 3 && v < 4)) return 0xb9d8c4;
    }
    return 0;
}
// The solid part of a pane: its edges and a glint. The rest is seen through.
static int glass_pixel(Hit h, float dx, float dy, float dz) {
    float x = g.x + dx * h.t, y = g.y + dy * h.t, z = g.z + dz * h.t;
    float a = h.nx ? z : x, b = h.ny ? z : y;
    int u = (int)((a - floori(a)) * 16), v = (int)((b - floori(b)) * 16);
    return u == 0 || u == 15 || v == 0 || v == 15 || (u - v == 4 && v > 5 && v < 10) || (u - v == 6 && v > 5 && v < 8);
}
// Visit grid cells in ray order. The entry normal also gives the empty cell for placing.
// Sight passes through glass panes; aiming (through = 0) stops at them.
static Hit cast(float dx, float dy, float dz, float limit, int through) {
    int before = AIR;
    int x = (int)g.x, y = (int)g.y, z = (int)g.z;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1, sz = dz < 0 ? -1 : 1;
    float ax = absf(dx) > 0.000001f ? 1 / absf(dx) : 1e20f;
    float ay = absf(dy) > 0.000001f ? 1 / absf(dy) : 1e20f;
    float az = absf(dz) > 0.000001f ? 1 / absf(dz) : 1e20f;
    float tx = (dx < 0 ? g.x - x : x + 1 - g.x) * ax;
    float ty = (dy < 0 ? g.y - y : y + 1 - g.y) * ay;
    float tz = (dz < 0 ? g.z - z : z + 1 - g.z) * az;
    Hit h = {0};
    float reached = 0;
    int crossed = 3;       // the one just crossed, giving the face entered
    while (reached <= limit) {
        // Almost every cell on the way is air, so step through those as directly as possible.
        if ((unsigned)x < NX && (unsigned)y < NY && (unsigned)z < NZ) h.type = g.block[y][z][x];
        else if (x < -1 || x > NX || y < -1 || y >= NY || z < -1 || z > NZ) break;
        else h.type = BEDROCK;
        if (h.type) {
            h.x = x; h.y = y; h.z = z; h.t = reached;
            h.nx = crossed == 0 ? -sx : 0; h.ny = crossed == 1 ? -sy : 0; h.nz = crossed == 2 ? -sz : 0;
        }
        if (plant(h.type)) {
            Hit best = h; best.t = 1e20f;
            for (int axis = 0; axis < 2; axis++) {
                float dir = axis ? dz : dx;
                if (absf(dir) < 0.000001f) continue;
                float t = ((axis ? z : x) + 0.5f - (axis ? g.z : g.x)) / dir;
                if (t < h.t || t > limit || t >= best.t) continue;
                float u = (axis ? g.x + dx * t - x : g.z + dz * t - z), v = g.y + dy * t - y;
                if (u < 0 || u >= 1 || v < 0 || v >= 1 || !plant_pixel(h.type, (int)(u * 16), (int)(v * 16))) continue;
                best.t = t; best.nx = axis ? 0 : dir < 0 ? 1 : -1;
                best.nz = axis ? dir < 0 ? 1 : -1 : 0; best.ny = 0;
            }
            if (best.t <= limit) return best;
        } else if (h.type == SLAB && g.y + dy * h.t >= y + 0.5f) {
            if (dy < -0.000001f) {
                float t = (y + 0.5f - g.y) / dy;
                float px = g.x + dx * t, pz = g.z + dz * t;
                if (t <= limit && px >= x && px < x + 1 && pz >= z && pz < z + 1) {
                    h.t = t; h.nx = h.nz = 0; h.ny = 1; return h;
                }
            }
        } else if (h.type == GLASS && through) {
            if (before != GLASS && glass_pixel(h, dx, dy, dz)) return h;
        } else if (h.type) return h;
        before = h.type;
        if (tx <= ty && tx <= tz) { reached = tx; tx += ax; x += sx; crossed = 0; }
        else if (ty <= tz) { reached = ty; ty += ay; y += sy; crossed = 1; }
        else { reached = tz; tz += az; z += sz; crossed = 2; }
    }
    h.type = 0; h.t = reached; return h;
}
static Hit aim(void) {
    float cp = (float)m_cos(g.pitch);
    return cast((float)m_sin(g.yaw) * cp, (float)m_sin(g.pitch), (float)m_cos(g.yaw) * cp, REACH, 0);
}
static int lantern_link(int x, int y, int z) {
    return block_at(x, y, z) == LAMP && block_at(x, y - 1, z) == COPPER;
}
static void travel(void) {
    Hit h = aim();
    if (!h.type || !lantern_link(h.x, h.y, h.z)) { message("AIM AT A LANTERN ON A COPPER PEDESTAL"); return; }
    int start = (h.y * NZ + h.z) * NX + h.x, found = 0;
    static const int sides[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
    // Cycle in saved-grid order. Neither travel nor a blocked destination edits land.
    for (int n = 1; n < NX * NY * NZ; n++) {
        int at = (start + n) % (NX * NY * NZ), x = at % NX, z = at / NX % NZ, y = at / (NX * NZ);
        if (!lantern_link(x, y, z)) continue;
        found = 1;
        for (int side = 0; side < 4; side++) for (int floor = y; floor >= y - 3; floor--) {
            int px = x + sides[side][0], pz = z + sides[side][1], type = block_at(px, floor, pz);
            if (!type || plant(type)) continue;
            float eye = floor + (type == SLAB ? 0.5f : 1) + EYE_HEIGHT + 0.001f;
            if (!clear_at(px + 0.5f, eye, pz + 0.5f)) continue;
            g.x = px + 0.5f; g.y = eye; g.z = pz + 0.5f;
            g.yaw = (float)m_atan2(-sides[side][0], -sides[side][1]);
            g.pitch = (float)m_atan2(y + 0.5f - eye, 1);
            velocity_y = 0; changed = redraw = 1;
            message("LANTERN LINK - WELCOME TO YOUR NEXT OUTPOST");
            sound_play(travel_sound); return;
        }
    }
    message(found ? "OTHER LINKS NEED A CLEAR SOLID LANDING BESIDE THEM" : "BUILD A SECOND LANTERN ON COPPER TO LINK YOUR OUTPOSTS");
}
static void edit(int place) {
    if (!place) { swing_time = 0; chips = 0; redraw = 1; }
    Hit h = aim();
    if (!h.type) { message("AIM AT A BLOCK WITHIN SEVEN PACES"); return; }
    if (!place && h.type == BEDROCK) { message("BEDROCK BOUNDARIES CANNOT BE MINED"); sound_play(mine_sound); return; }
    if (place) {
        h.x += h.nx; h.y += h.ny; h.z += h.nz;
        if (!inside(h.x, h.y, h.z)) { message("THAT IS THE EDGE OF YOUR SKY"); return; }
        if (block_at(h.x, h.y, h.z)) { message("MINE THAT SPACE CLEAR BEFORE PLACING"); return; }
        if (!plant(g.selected) && g.x + RADIUS > h.x && g.x - RADIUS < h.x + 1 &&
            g.y + RADIUS > h.y && g.y - EYE_HEIGHT < h.y + (g.selected == SLAB ? 0.5f : 1) &&
            g.z + RADIUS > h.z && g.z - RADIUS < h.z + 1) { message("STEP BACK A LITTLE BEFORE PLACING"); return; }
        set_block(h.x, h.y, h.z, g.selected);
    } else {
        chips = blend(colors[h.type], NIGHT, dimness(light_on(h), daylight()));
        set_block(h.x, h.y, h.z, AIR);
    }
    changed = redraw = light_stale = 1;
    sound_play(place ? place_sound : h.type >= COPPER_ORE && h.type <= CRYSTAL_ORE ? ore_sound : mine_sound);
}
// Craft from two face-touching blocks, in either ingredient order. The aimed-at
// block becomes the result; only its one matching neighbour is consumed.
static Hit ingredient(Hit h, int recipe) {
    static const int dirs[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
    Hit other = {0};
    int a = recipes[recipe].a, b = recipes[recipe].b;
    if (h.type != a && h.type != b) return other;
    int needed = h.type == a ? b : a;
    for (int i = 0; i < 6; i++) {
        other.x = h.x + dirs[i][0]; other.y = h.y + dirs[i][1]; other.z = h.z + dirs[i][2];
        if (block_at(other.x, other.y, other.z) == needed) { other.type = needed; return other; }
    }
    return other;
}
static void craft(int recipe) {
    Hit h = aim(), other = ingredient(h, recipe);
    if (!other.type) { message("RECIPE NEEDS TWO MATCHING BLOCKS TOUCHING FACES"); return; }
    set_block(other.x, other.y, other.z, AIR);
    set_block(h.x, h.y, h.z, recipes[recipe].result);
    g.selected = recipes[recipe].result;
    changed = redraw = light_stale = 1; menu = 0;
    message("CRAFTED - RESULT IS ALSO SELECTED FOR BUILDING");
    sound_play(craft_sound);
}

// Corners gather shade: darker towards any edge of a face that meets another block.
static int solid_at(int x, int y, int z) {
    int type = block_at(x, y, z);
    return type && !plant(type) && type != GLASS && type != LAMP && type != SLAB;
}
static int corner_shade(Hit h, int u, int v) {
    int du = u < 5 ? -1 : u > 10, dv = v < 5 ? -1 : v > 10;
    if (!du && !dv) return 0;
    int x = h.x + h.nx, y = h.y + h.ny, z = h.z + h.nz;
    int ux = h.nx ? 0 : du, uz = h.nx ? du : 0, vy = h.ny ? 0 : dv, vz = h.ny ? dv : 0;
    int nu = du < 0 ? 5 - u : u - 10, nv = dv < 0 ? 5 - v : v - 10;     // 1 at the inner end, 5 at the edge
    int a = du && solid_at(x + ux, y, z + uz) ? nu : 0, b = dv && solid_at(x, y + vy, z + vz) ? nv : 0;
    if (!a && !b && du && dv && solid_at(x + ux, y + vy, z + uz + vz)) a = nu < nv ? nu : nv;
    return (a + b) * 12;
}
// Procedural 16 x 16 surfaces; no external textures or assets.
static u32 texture(Hit h, float dx, float dy, float dz, int selected, int dim) {
    float x = g.x + dx * h.t, y = g.y + dy * h.t, z = g.z + dz * h.t;
    float a = h.nx ? z : x, b = h.ny ? z : y;
    int u = (int)((a - floori(a)) * 16), v = (int)((b - floori(b)) * 16);
    if (plant(h.type)) {
        u32 c = plant_pixel(h.type, u, v);
        if (h.type != GLOWCAP) c = blend(c, NIGHT, dim);
        return selected ? blend(c, 0xfff0b8, 75) : c;
    }
    u32 noise = (u32)(h.x * 137 + h.y * 71 + h.z * 199 + u * 17 + v * 43);
    noise ^= noise << 7; noise ^= noise >> 9;
    u32 c = colors[h.type];
    if (h.type == MOSS && h.ny <= 0) c = v >= 13 && h.ny == 0 ? colors[MOSS] : colors[EARTH];
    int dark = (int)(noise % 24);
    if (h.type == BEDROCK) dark += ((u / 3 + v / 4 + h.x + h.z) & 1) ? 70 : 25;
    int ore = h.type >= COPPER_ORE && h.type <= CRYSTAL_ORE;
    if (ore) {
        // Clustered flecks in ordinary stone, arranged differently in every block.
        u32 fleck = (u32)((u / 3) * 29 + (v / 3) * 53 + h.x * 11 + h.y * 23 + h.z * 7);
        fleck ^= fleck >> 3;
        c = colors[STONE];
        if (fleck % 4 == 0) {
            c = h.type == COPPER_ORE ? 0xe08a55 : h.type == IRON_ORE ? 0xf0dcb8 : 0xb9a8ff;
            if (u % 3 == 0 || v % 3 == 0) dark += 45;
            if (h.type == CRYSTAL_ORE) dim = dim * 2 / 3;    // a faint sparkle in the dark
        }
    }
    if ((h.type == STONE || h.type == SLAB || ore) && ((v + h.x * 3) % 8 == 0 || (u + (v / 8) * 5) % 13 == 0)) dark += 30;
    if (h.type == TIMBER && (v % 5 == 0 || u == 0)) dark += 45;
    if ((h.type == CLAY || h.type == BRICK) && (v % 8 == 0 || (u + (v / 8) * 8) % 16 == 0)) dark += 50;
    if (h.type == LEAVES) dark += noise % 5 == 0 ? 60 : 0;
    if (h.type == SAND && (v + u / 5) % 6 == 0) dark += 14;
    if (h.type == SNOW) dark = noise % 8;
    if (h.type == SLATE && v % 4 == 0) dark += 65;
    if (h.type == MARBLE && (u + v / 2 + h.x * 3) % 12 < 2) dark += 55;
    if (h.type == COBBLE && (v % 5 == 0 || (u + (v / 5) * 3) % 6 == 0)) dark += 65;
    if (h.type == BASALT && (u % 5 == 0 || v % 8 == 0)) dark += 60;
    if (h.type == SANDSTONE && v % 4 == 0) dark += 30;
    if (h.type == COPPER || h.type == IRON || h.type == BRASS) {
        c = blend(c, 0xffffff, (15 - u) * 4);
        if (u == 0 || v == 0 || u == 15 || v == 15) dark += 60;
        if ((u == 3 || u == 12) && (v == 3 || v == 12)) dark += 100;
    }
    if (h.type == CRYSTAL) {
        c = blend(c, 0xf0eeff, u > v ? 65 : 0);
        if (u == v || u + v == 15) c = 0xf4efff;
    }
    if (h.type >= BLUE_TILE && h.type <= RED_TILE && (u % 8 == 0 || v % 8 == 0)) dark += 80;
    if (h.type == PLASTER || h.type == GLASS) dark = noise % 6;
    if (h.type == CORK && noise % 7 == 0) dark += 65;
    if (h.type == CARVED && ((int)absf(u - 7) + (int)absf(v - 7)) % 6 == 0) dark += 70;
    if (h.type == LAMP) {
        c = (u < 2 || u > 13 || v < 2 || v > 13) ? 0x9e704c : 0xffe2a0;
        dark = (u == 7 || u == 8 || v == 7 || v == 8) ? 0 : 12;
    } else dark += h.ny > 0 ? 0 : h.nx ? 40 : 65;
    if (h.type != LAMP && h.type != GLASS && !(h.type == SLAB && h.ny > 0)) dark += corner_shade(h, u, v);
    c = blend(c, 0x253741, dark > 255 ? 255 : dark);
    if (h.type != LAMP) c = blend(c, NIGHT, dim);
    if (selected && (u == 0 || u == 15 || v == 0 || v == 15)) c = 0xfff0b8;
    return c;
}
// At night, one firefly drifts over each patch of open moss around you. They follow
// the time of day, so they hold still with it in the menus, and none are saved.
static int fireflies(void) { return daylight() < 0.3f; }
static void draw_fireflies(float field, float aspect, float sy, float cy, float sp, float cp) {
    float time = day * DAY_SECONDS;
    for (int i = 0; i < 121; i++) {
        int px = (int)g.x / 3 + i % 11 - 5, pz = (int)g.z / 3 + i / 11 - 5;
        u32 n = (u32)(px * 73 + pz * 179 + 911) * 2654435761u;
        int x = px * 3 + (int)(n >> 28) % 3, z = pz * 3 + (int)(n >> 24 & 15) % 3;
        float phase = (n >> 16 & 255) / 40.0f;
        float shine = (float)m_sin(time * 1.7f + phase);
        int top = px < 0 || pz < 0 || x >= NX || z >= NZ ? -1 : top_at(x, z);
        if (top >= 0 && plant(block_at(x, top, z))) top--;
        if (shine < 0 || top < 0 || block_at(x, top, z) != MOSS) continue;
        float dx = x + 0.5f + (float)m_sin(time * 0.6f + phase) * 1.2f - g.x;
        float dy = top + 1.9f + (float)m_sin(time * 0.9f + phase * 2) * 0.5f - g.y;
        float dz = z + 0.5f + (float)m_cos(time * 0.5f + phase) * 1.2f - g.z;
        float ahead = dx * sy * cp + dy * sp + dz * cy * cp;
        if (ahead < 0.5f || cast(dx, dy, dz, 1, 1).type) continue;
        int mx = (int)(W / 2 * (1 + (dx * cy - dz * sy) / (ahead * field * aspect)));
        int my = (int)(H / 2 * (1 - (dy * cp - dx * sy * sp - dz * cy * sp) / (ahead * field)));
        int r = (int)(H * 0.07f / (ahead * field)) + 2 * ui;
        for (int y = my - r; y <= my + r; y++) for (int x = mx - r; x <= mx + r; x++) {
            if (x < 0 || x >= W || y < 0 || y >= H) continue;
            float far = ((x - mx) * (x - mx) + (y - my) * (y - my)) / (float)(r * r);
            if (far >= 1) continue;
            u32 *p = pic + (u64)y * W + x;
            *p = blend(*p, far < 0.12f ? 0xfbffd0 : 0xc8f06a, (int)(shine * (far < 0.12f ? 255 : (1 - far) * 130)));
        }
    }
}
static void draw_view(Hit target) {
    int rw = W / 2, rh = H / 2;
    if (rw > 512) rw = 512;
    if (rh > 320) rh = 320;
    float sy = (float)m_sin(g.yaw), cy = (float)m_cos(g.yaw);
    float sp = (float)m_sin(g.pitch), cp = (float)m_cos(g.pitch);
    float aspect = (float)W / H;
    float field = zoom ? 0.33f : 0.66f;
    if (light_stale) relight();
    // One table for the sky by height, and one for how dim each mix of lights leaves a face.
    float sun = daylight(), ss = (float)m_sin(sun_angle()), cs = (float)m_cos(sun_angle());
    float glow = 1 - absf(ss) * 3;
    u32 skies[256];
    u8 dims[256], warm[256];
    for (int i = 0; i < 256; i++) {
        u32 c = blend(blend(0x0e1930, 0x2c4062, i), blend(0x609dae, 0xf6dcc0, i), (int)(sun * 255));
        skies[i] = glow > 0 ? blend(c, 0xf0905c, (int)(glow * (i < 180 ? i * 1.2f : 216))) : c;
        float a = (i >> 4) / 15.0f * (0.3f + 0.7f * sun), b = (i & 15) / 15.0f;
        dims[i] = (u8)dimness(i, sun);
        float w = b - a < b - 0.55f ? b - a : b - 0.55f;    // near a lantern, and only where it outshines the sky
        warm[i] = w > 0 ? (u8)(w * 130) : 0;
    }
    for (int y = 0; y < rh; y++) {
        float v = (1 - 2 * (y + 0.5f) / rh) * field;
        int y0 = y * H / rh, y1 = (y + 1) * H / rh;
        u32 *row = pic + (u64)y0 * W;
        for (int x = 0; x < rw; x++) {
            float u = (2 * (x + 0.5f) / rw - 1) * field * aspect;
            float dx = sy * cp + u * cy - v * sy * sp;
            float dy = sp + v * cp;
            float dz = cy * cp - u * sy - v * cy * sp;
            int sky_t = (int)(135 - dy * 110);
            if (sky_t < 0) sky_t = 0;
            if (sky_t > 255) sky_t = 255;
            u32 sky = skies[sky_t], c = sky;
            Hit h = cast(dx, dy, dz, 40, 1);
            if (h.type) {
                int selected = target.type && h.x == target.x && h.y == target.y && h.z == target.z;
                int lit = light_on(h);
                c = texture(h, dx, dy, dz, selected, dims[lit]);
                if (warm[lit]) c = blend(c, 0xffb25e, warm[lit]);
                int fog = (int)(h.t * 4);
                if (fog > 175) fog = 175;
                c = blend(c, sky, fog * (lit >> 4) / 15);     // no haze where the sky doesn't reach
            } else {
                // A square sun and moon cross the sky, with banks of clouds, and stars at night.
                float h1 = dz * 0.77f - dx * 0.64f, h2 = dx * 0.77f + dz * 0.64f;
                float t = h1 * cs + dy * ss, off = absf(dy * cs - h1 * ss);
                if (t > 0 && off < t * 0.07f && absf(h2) < t * 0.07f) c = 0xffedbc;
                else if (t < 0 && off < t * -0.05f && absf(h2) < t * -0.05f) c = 0xdfe8f2;
                else if (dy > 0.16f && dy < 0.23f && ((floori(dx * 8) + floori(dz * 12)) & 7) < 3)
                    c = blend(sky, 0xfff3df, (int)(25 + 135 * sun));
                else if (sun < 0.4f && dy > 0) {
                    float n = 90 / (float)m_sqrt(dx * dx + dy * dy + dz * dz);
                    u32 star = (u32)(floori(dx * n) * 73 + floori(dy * n) * 179 + floori(dz * n) * 283);
                    star ^= star >> 7; star *= 2654435761u;
                    if (star >> 16 < 200) c = blend(sky, 0xffffff, (int)((0.4f - sun) * 550));
                }
            }
            int x0 = x * W / rw, x1 = (x + 1) * W / rw;
            for (int k = x0; k < x1; k++) row[k] = c;
        }
        for (int k = y0 + 1; k < y1; k++) memcpy(pic + (u64)k * W, row, (u64)W * 4);
        if (y % 16 == 0) { keys_poll(); sound_tick(); }
    }
    if (fireflies()) draw_fireflies(field, aspect, sy, cy, sp, cp);
}

// --------------------------------------------------------------- interface
static void frame(int x, int y, int w, int h, u32 c) {
    gfx_rect(x, y, w, ui, c); gfx_rect(x, y + h - ui, w, ui, c);
    gfx_rect(x, y, ui, h, c); gfx_rect(x + w - ui, y, ui, h, c);
}
static void cube(int x, int y, int type) {
    if (plant(type)) {
        for (int v = 0; v < 16; v++) for (int u = 0; u < 16; u++) {
            u32 c = plant_pixel(type, u, v);
            if (c) gfx_rect(x + (u - 8) * ui, y + (12 - v) * ui, ui, ui, c);
        }
        return;
    }
    int a = 10 * ui, b = 5 * ui;
    int height = type == SLAB ? a / 2 : a;
    float xs[4] = { x, x + a, x, x - a }, ys[4] = { y - b, y, y + b, y };
    gfx_poly(xs, ys, 4, colors[type]);
    float lx[4] = { x - a, x, x, x - a }, ly[4] = { y, y + b, y + b + height, y + height };
    gfx_poly(lx, ly, 4, blend(colors[type], 0x253741, 65));
    float rx[4] = { x, x + a, x + a, x }, ry[4] = { y + b, y, y + height, y + height + b };
    gfx_poly(rx, ry, 4, blend(colors[type], 0x253741, 110));
}
static void tool_shape(const float points[][2], int n, u32 color, float angle, float ox, float oy) {
    float x[12], y[12], s = (float)m_sin(angle), c = (float)m_cos(angle);
    for (int i = 0; i < n; i++) {
        x[i] = ox + (points[i][0] * c - points[i][1] * s) * ui;
        y[i] = oy + (points[i][0] * s + points[i][1] * c) * ui;
    }
    gfx_poly(x, y, n, color);
}
static void draw_chips(void) {
    if (swing_time < 0 || !chips) return;
    float t = swing_time;
    for (int i = 0; i < 16; i++) {
        // Each flies out from around the crosshair, then drops, shrinking as it goes.
        float x = (i * 7 % 5 - 2) * 9 + (i * 37 % 31 - 15) * 11 * t;
        float y = (i * 11 % 5 - 2) * 9 - (40 + i * 53 % 90) * t + 420 * t * t;
        int size = (int)((4 + i % 3 * 2) * (1 - t) * ui);
        gfx_rect(W / 2 + (int)(x * ui), H / 2 + (int)(y * ui), size, size, blend(chips, 0x253741, i % 4 * 30));
    }
}
static void draw_tool(void) {
    // A short backswing, a decisive strike, then a slower return to the resting grip.
    float t = swing_time < 0 ? 0 : swing_time / 0.55f;
    float strike = t < 0.2f ? -t : t < 0.5f ? -0.2f + (t - 0.2f) * 4 : (1 - t) * 2;
    float angle = -0.2f - strike * 0.95f;
    float ox = W - (82 + 27 * strike) * ui;
    float oy = H - (109 - 13 * strike + (float)m_sin(walk_phase) * 2) * ui;
    // Forged steel cheeks, a copper socket and an ash handle. All original geometry.
    static const float shaft[][2] = { {-18,-113}, {-6,-116}, {13,39}, {0,42} };
    static const float grain[][2] = { {-16,-109}, {-12,-110}, {7,36}, {3,37} };
    static const float head[][2] = { {-87,-91}, {-75,-112}, {-49,-129}, {-16,-135},
        {15,-130}, {40,-117}, {52,-97}, {23,-111}, {-8,-117}, {-35,-115}, {-62,-105} };
    static const float crown[][2] = { {-87,-91}, {-75,-112}, {-49,-129}, {-16,-135},
        {15,-130}, {40,-117}, {52,-97}, {34,-114}, {11,-123}, {-18,-126}, {-46,-122}, {-70,-108} };
    static const float cheek[][2] = { {-62,-105}, {-35,-115}, {-8,-117}, {23,-111}, {52,-97},
        {31,-106}, {9,-110}, {-13,-111}, {-38,-108} };
    static const float socket[][2] = { {-24,-127}, {-6,-130}, {-2,-107}, {-20,-104} };
    static const float socket_light[][2] = { {-24,-127}, {-19,-128}, {-15,-105}, {-20,-104} };
    static const float arm[][2] = { {5,8}, {27,2}, {89,73}, {46,85}, {12,35} };
    static const float cuff[][2] = { {2,10}, {25,0}, {35,13}, {10,25} };
    static const float hand[][2] = { {-8,-16}, {1,-23}, {12,-20}, {23,-6}, {24,7}, {12,19}, {0,13}, {-5,1} };
    static const float thumb[][2] = { {-8,-16}, {-1,-19}, {10,-7}, {7,0}, {1,-1} };
    static const float fingers[][2] = { {4,-12}, {11,-14}, {19,-5}, {16,0}, {8,-3} };
    static const float knuckles[][2] = { {8,1}, {17,-1}, {20,6}, {12,13}, {4,8} };
    tool_shape(shaft, 4, 0x71513a, angle, ox, oy);
    tool_shape(grain, 4, 0xd2ae74, angle, ox, oy);
    tool_shape(head, 11, 0x566c78, angle, ox, oy);
    tool_shape(crown, 12, 0xc6d8db, angle, ox, oy);
    tool_shape(cheek, 9, 0x829ba4, angle, ox, oy);
    tool_shape(socket, 4, 0xb17a50, angle, ox, oy);
    tool_shape(socket_light, 4, 0xe2b17a, angle, ox, oy);
    tool_shape(arm, 5, 0x365f60, angle, ox, oy);
    tool_shape(cuff, 4, 0x6b9c8e, angle, ox, oy);
    tool_shape(hand, 8, 0xb97e58, angle, ox, oy);
    tool_shape(thumb, 5, 0xe1ac7c, angle, ox, oy);
    tool_shape(fingers, 5, 0xe6b586, angle, ox, oy);
    tool_shape(knuckles, 5, 0xd19a6e, angle, ox, oy);
}
static void draw_menu(Hit target) {
    int cx = W / 2, bw = 484 * ui, bh = (menu == 1 ? 84 + (MATERIALS - 1) / 5 * 38 : 299) * ui;
    int x = cx - bw / 2, y = H / 2 - bh / 2;
    gfx_rect(x + 3 * ui, y + 4 * ui, bw, bh, 0x172b34);
    gfx_rect(x, y, bw, bh, 0x243c43); frame(x, y, bw, bh, 0xd6b980);
    gfx_text_center(cx, y + 12 * ui, 2 * ui, 0xffdfa1, menu == 1 ? "CHOOSE A BLOCK" : "GARDEN WORKSHOP");
    gfx_text_center(cx, y + 34 * ui, ui, 0xb5d9c9, menu == 1 ?
        "ARROWS CHOOSE  ENTER TAKES  I OR ESC CLOSES" : "AIM AT AN INGREDIENT WITH ITS PARTNER TOUCHING IT");
    if (menu == 1) {
        for (int i = 0; i < MATERIALS - 1; i++) {
            int bx = x + (12 + i % 5 * 92) * ui, by = y + (53 + i / 5 * 38) * ui;
            gfx_rect(bx, by, 90 * ui, 36 * ui, i == cursor ? 0x425b59 : 0x30494f);
            frame(bx, by, 90 * ui, 36 * ui, i == cursor ? 0xffdb92 : 0x617a7b);
            cube(bx + 45 * ui, by + 7 * ui, i + 1);
            gfx_text_center(bx + 45 * ui, by + 26 * ui, ui, 0xfff1d6, names[i + 1]);
        }
    } else {
        int first = cursor / 5 * 5;
        for (int slot = 0; slot < 5; slot++) {
            int i = first + slot, by = y + (53 + slot * 38) * ui;
            gfx_rect(x + 12 * ui, by, 460 * ui, 35 * ui, i == cursor ? 0x425b59 : 0x30494f);
            frame(x + 12 * ui, by, 460 * ui, 35 * ui, i == cursor ? 0xffdb92 : 0x617a7b);
            char n[] = { '1' + slot, 0 };
            gfx_text(x + 19 * ui, by + 14 * ui, ui, 0xffdf9e, n);
            cube(x + 46 * ui, by + 9 * ui, recipes[i].result);
            gfx_text(x + 66 * ui, by + 7 * ui, ui, 0xfff1d6, names[recipes[i].result]);
            char line[48];
            scpy(line, names[recipes[i].a]); scat(line, " + "); scat(line, names[recipes[i].b]);
            gfx_text(x + 66 * ui, by + 21 * ui, ui, 0xb5d9c9, line);
            gfx_text(x + 426 * ui, by + 14 * ui, ui, ingredient(target, i).type ? 0xffdf9e : 0x90aaa8,
                     ingredient(target, i).type ? "READY" : "NEEDS");
        }
        gfx_text_center(cx, y + 254 * ui, ui, 0xb5d9c9, "COMBINES THE PAIR AT YOUR CROSSHAIR. USES BOTH BLOCKS.");
        char page[] = "RECIPES 1/3";
        page[8] += cursor / 5;
        gfx_text_center(cx, y + 266 * ui, ui, 0xffdf9e, page);
    }
    gfx_text_center(cx, y + bh - 18 * ui, ui, 0xffdf9e, menu == 1 ?
        "ALL MATERIALS ARE UNLIMITED" : "UP/DOWN CHOOSE  1-5/ENTER CRAFT  B NEXT FIVE  C/ESC CLOSE");
}
static void draw_map(void) {
    int bw = 324 * ui, bh = 354 * ui, cx = W / 2;
    int x = cx - bw / 2, y = (H - bh) / 2, size = 240 * ui;
    int left = x + 42 * ui, top = y + 56 * ui;
    gfx_rect(x + 3 * ui, y + 4 * ui, bw, bh, 0x172b34);
    gfx_rect(x, y, bw, bh, 0x243c43); frame(x, y, bw, bh, 0xd6b980);
    gfx_text_center(cx, y + 12 * ui, 2 * ui, 0xffdfa1, "YOUR GARDEN");
    gfx_text_center(cx, y + 32 * ui, ui, 0xb5d9c9, "ARROW: YOU  RINGS: LINKS  LIGHTER: HIGHER");
    for (int z = 0; z < NZ; z++) for (int bx = 0; bx < NX; bx++) {
        int height = top_at(bx, z);
        u32 color = height < 0 ? 0x172b34 : blend(colors[block_at(bx, height, z)], 0x172b34, 100 - height * 2);
        int x0 = bx * size / NX, x1 = (bx + 1) * size / NX;
        int y0 = z * size / NZ, y1 = (z + 1) * size / NZ;
        gfx_rect(left + x0, top + y0, x1 - x0, y1 - y0, color);
    }
    for (int z = 0; z < NZ; z++) for (int bx = 0; bx < NX; bx++) for (int by = 1; by < NY; by++)
        if (lantern_link(bx, by, z)) {
            int px = left + (bx * 2 + 1) * size / (NX * 2), py = top + (z * 2 + 1) * size / (NZ * 2);
            gfx_circle(px, py, 3 * ui, 0xffdb92); gfx_circle(px, py, ui, 0x243c43);
        }
    frame(left - ui, top - ui, size + 2 * ui, size + 2 * ui, 0x617a7b);
    gfx_text_center(cx, top - 13 * ui, ui, 0xfff1d6, "N");
    gfx_text_center(cx, top + size + 7 * ui, ui, 0xfff1d6, "S");
    gfx_text(left - 15 * ui, top + size / 2, ui, 0xfff1d6, "W");
    gfx_text(left + size + 10 * ui, top + size / 2, ui, 0xfff1d6, "E");
    float px = left + g.x * size / NX, py = top + g.z * size / NZ;
    float s = (float)m_sin(g.yaw), c = (float)m_cos(g.yaw);
    float ax[3] = { px + s * 7 * ui, px - s * 4 * ui + c * 4 * ui, px - s * 4 * ui - c * 4 * ui };
    float ay[3] = { py + c * 7 * ui, py - c * 4 * ui - s * 4 * ui, py - c * 4 * ui + s * 4 * ui };
    gfx_circle((int)px, (int)py, 6 * ui, 0x172b34);
    gfx_poly(ax, ay, 3, 0xffdb92);
    char position[48], n[12];
    scpy(position, "X "); scat(position, num(n, (int)g.x));
    scat(position, "   Z "); scat(position, num(n, (int)g.z));
    scat(position, "   HEIGHT "); scat(position, num(n, floori(g.y - EYE_HEIGHT)));
    gfx_text_center(cx, y + 315 * ui, ui, 0xb5d9c9, position);
    scpy(position, "SEED ");
    scat(position, g.seed == 0xffffffffu ? "ORIGINAL GARDEN" : num(n, (int)g.seed));
    gfx_text_center(cx, y + 328 * ui, ui, 0xb5d9c9, position);
    gfx_text_center(cx, y + 341 * ui, ui, 0xffdf9e, "V OR ESC CLOSES - YOUR GARDEN IS PAUSED");
}
static void draw(void) {
    Hit target = aim();
    draw_view(target);
    draw_chips();
    draw_tool();
    gfx_rect(10 * ui, 10 * ui, 112 * ui, 31 * ui, 0x243c43);
    gfx_text(17 * ui, 15 * ui, 2 * ui, 0xffedc0, "MINE");
    gfx_text(17 * ui, 32 * ui, ui, changed ? 0xe8c68c : 0xafd8c5, changed ? "UNSAVED GARDEN" : "GARDEN SAVED");
    gfx_text_shadow(W - 100 * ui, 15 * ui, ui, 0xffffff, "F1 CONTROLS");
    gfx_text_shadow(W - 100 * ui, 28 * ui, ui, 0xffffff, "F5 SAVE  Q QUIT");
    int cx = W / 2, cy = H / 2;
    if (zoom) {
        const char *label = "ZOOM 2X - Z RETURNS TO WIDE VIEW";
        int width = gfx_text_width(label, ui) + 16 * ui;
        gfx_rect(cx - width / 2, 45 * ui, width, 17 * ui, 0x243c43);
        gfx_text_center(cx, 50 * ui, ui, 0xffdf9e, label);
    }
    gfx_rect(cx - 5 * ui, cy - ui, 11 * ui, 3 * ui, 0x253741);
    gfx_rect(cx - ui, cy - 5 * ui, 3 * ui, 11 * ui, 0x253741);
    gfx_rect(cx - 4 * ui, cy, 9 * ui, ui, target.type ? 0xffedb0 : 0xffffff);
    gfx_rect(cx, cy - 4 * ui, ui, 9 * ui, target.type ? 0xffedb0 : 0xffffff);
    if (target.type) gfx_text_center(cx, cy + 13 * ui, ui, 0xfff5db,
        lantern_link(target.x, target.y, target.z) ? "LANTERN LINK - T TO TRAVEL" : names[target.type]);
    int sw = 77 * ui, sh = 42 * ui, bx = cx - sw * 5 / 2, by = H - 62 * ui;
    int first = (g.selected - 1) / 5 * 5 + 1;
    char bank[] = "MATERIALS 1/7   B NEXT FIVE";
    bank[10] = '1' + (g.selected - 1) / 5;
    gfx_rect(bx, by - 16 * ui, sw * 5 - 2 * ui, 14 * ui, 0x243c43);
    gfx_text_center(cx, by - 13 * ui, ui, 0xffdf9e, bank);
    for (int slot = 0; slot < 5; slot++) {
        int i = first + slot, x = bx + slot * sw, mid = x + sw / 2;
        gfx_rect(x, by, sw - 2 * ui, sh, i == (int)g.selected ? 0x425b59 : 0x243c43);
        frame(x, by, sw - 2 * ui, sh, i == (int)g.selected ? 0xffdb92 : 0x617a7b);
        char n[] = { (char)('1' + slot), 0 };
        gfx_text(x + 4 * ui, by + 4 * ui, ui, 0xe5d8bd, n);
        cube(mid, by + 10 * ui, i);
        gfx_text_center(mid, by + 32 * ui, ui, 0xfff1d6, names[i]);
    }
    gfx_rect(0, H - 14 * ui, W, 14 * ui, 0x243c43);
    gfx_text_center(cx, H - 10 * ui, ui, 0xd7e1d4, "WASD WALK  SHIFT RUN  CTRL SNEAK  SPACE JUMP  X/E EDIT  I BLOCKS  P MATCH  C CRAFT  V MAP  T LINK");
    if (menu == 3) draw_map();
    else if (menu) draw_menu(target);
    if (notice[0]) {
        int w = gfx_text_width(notice, ui) + 16 * ui;
        gfx_rect(cx - w / 2, 16 * ui, w, 17 * ui, 0x243c43);
        gfx_text_center(cx, 21 * ui, ui, 0xffdf9e, notice);
    }
    if (help) {
        int bw = 300 * ui, bh = 303 * ui, x = cx - bw / 2, y = cy - bh / 2;
        gfx_rect(x + 3 * ui, y + 4 * ui, bw, bh, 0x172b34);
        gfx_rect(x, y, bw, bh, 0x243c43); frame(x, y, bw, bh, 0xd6b980);
        gfx_text_center(cx, y + 13 * ui, 5 * ui, 0xffdfa1, "MINE");
        gfx_text_center(cx, y + 56 * ui, ui, 0xb5d9c9, "YOUR OWN LITTLE SKY");
        static const char *lines[] = {
            "A floating garden. An endless bag of blocks.", "No hurry. Make a place you would like to stay.",
            "W A S D     walk, hold SHIFT to sprint", "CTRL        sneak safely along ledges",
            "ARROWS      look around and up or down",
            "SPACE       jump, walk off an edge to drop", "X / E       remove / place the aimed-at block",
            "B / 1 - 5   next five blocks / choose one", "I           open the full block picker",
            "P           match the block you aim at", "C           craft with two touching blocks",
            "V           map: your garden from above",
            "T           travel: lantern on copper",
            "N           skip to night, or to morning",
            "Z           toggle a closer 2x view",
            "M           sound off / on", "F5          save your garden",
            "Q / ESC     save and return to the shell"
        };
        for (int i = 0; i < 18; i++) gfx_text(x + 14 * ui, y + (75 + i * 11) * ui, ui, i < 2 ? 0xadd0c3 : 0xf2e9d5, lines[i]);
        gfx_text_center(cx, y + 284 * ui, ui, 0xffdf9e, "ENTER TO PLAY    F1 SHOWS THESE CONTROLS");
    }
    gfx_show();
}

static void move_player(float dt, int jump) {
    float oldx = g.x, oldy = g.y, oldz = g.z, oldyaw = g.yaw, oldpitch = g.pitch;
    g.yaw += game_axis(K_LEFT, K_RIGHT, 0, 0) * dt * 1.7f;
    g.pitch += game_axis(K_DOWN, K_UP, 0, 0) * dt * 1.4f;
    if (g.yaw > PI) g.yaw -= 2 * PI;
    if (g.yaw < -PI) g.yaw += 2 * PI;
    if (g.pitch > 1.2f) g.pitch = 1.2f;
    if (g.pitch < -1.2f) g.pitch = -1.2f;
    float forward = key_held('w') - key_held('s'), side = key_held('d') - key_held('a');
    float length = (float)m_sqrt(forward * forward + side * side);
    int sneak = key_held(K_LCTRL) || key_held(K_RCTRL);
    float pace = sneak ? 1.5f : key_held(K_LSHIFT) || key_held(K_RSHIFT) ? 7 : 4;
    if (jump && !clear_at(g.x, g.y - 0.01f, g.z)) { velocity_y = 6.5f; sound_play(jump_sound); }
    // Small physics steps keep falls and jumps from tunnelling through blocks on slow frames.
    int steps = (int)(dt / 0.01f) + 1;
    float step = dt / steps;
    for (int i = 0; i < steps; i++) {
        float speed = length > 0 ? step * pace / length : 0;
        float s = (float)m_sin(g.yaw), c = (float)m_cos(g.yaw);
        float dx = (forward * s + side * c) * speed, dz = (forward * c - side * s) * speed;
        // Guard only grounded steps. Jumping or losing the floor still permits falling.
        int guard = sneak && velocity_y <= 0 && !clear_at(g.x, g.y - 0.02f, g.z);
        // One half-block rise per physics step, with clearance above the entire body.
        // Ground support prevents this from becoming a second jump while airborne.
        float raised = g.y + 0.5f;
        for (int axis = 0; axis < 2; axis++) {
            float x = g.x + (axis ? 0 : dx), z = g.z + (axis ? dz : 0), y = g.y;
            if (!clear_at(x, y, z) && velocity_y <= 0 && !clear_at(g.x, g.y - 0.02f, g.z) &&
                clear_at(g.x, raised, g.z) && clear_at(x, raised, z)) y = raised;
            if (clear_at(x, y, z) && (!guard || !clear_at(x, y - 0.05f, z))) {
                g.x = x; g.y = y; g.z = z;
            }
        }
        if (velocity_y <= 0 && !clear_at(g.x, g.y - 0.001f, g.z)) velocity_y = 0;
        else {
            velocity_y -= 18 * step;
            if (velocity_y < -18) velocity_y = -18;
            float dy = velocity_y * step;
            if (clear_at(g.x, g.y + dy, g.z)) g.y += dy;
            else {
                float lo = 0, hi = 1;
                for (int j = 0; j < 10; j++) {
                    float mid = (lo + hi) * 0.5f;
                    if (clear_at(g.x, g.y + dy * mid, g.z)) lo = mid;
                    else hi = mid;
                }
                g.y += dy * lo;
                velocity_y = 0;
            }
        }
    }
    walk_phase += (float)m_sqrt((g.x - oldx) * (g.x - oldx) + (g.z - oldz) * (g.z - oldz)) * 5;
    if (walk_phase > 2 * PI) walk_phase -= 2 * PI;
    if (oldx != g.x || oldy != g.y || oldz != g.z || oldyaw != g.yaw || oldpitch != g.pitch) changed = redraw = 1;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    new_seed = (u32)rnd(2147483647);
    if (args[0]) {
        int random = seq(args, "random");
        if (!random) {
            new_seed = 0;
            for (const char *p = args; *p; p++) {
                if (*p < '0' || *p > '9' || new_seed > (2147483647u - (*p - '0')) / 10) {
                    print("usage: mine [seed 0..2147483647 | random]\n"); return 1;
                }
                new_seed = new_seed * 10 + *p - '0';
            }
        }
        do {
            char n[12]; scpy(save_path, "/home/.mine-"); scat(save_path, num(n, (int)new_seed));
            if (!random || !kind(save_path)) break;
            new_seed = (u32)rnd(2147483647);
        } while (1);
    }
    if (!load_world()) { print("mine: cannot read this garden; %s was left untouched\n", save_path); return 1; }
    if (!(pic = gfx_start(&W, &H))) { print("mine: this screen has no pixel graphics\n"); return 1; }
    ui = H >= 700 && W >= 1100 ? 2 : 1;
    u64 last = time_us();
    int saved = 0, done = 0;
    while (!done) {
        u64 now = time_us();
        float dt = (now - last) / 1000000.0f;
        last = now;
        if (dt > 0.15f) dt = 0.15f;
        // Read actual press transitions, not keyboard repeat or the held state: even a
        // tap released during a slow render jumps once, while holding Space never flies.
        KEY_EVENT event;
        int jump = 0;
        while (key_event(&event)) if (!help && !menu && event.key == ' ' && event.down) jump = 1;
        int k;
        while ((k = pollkey()) >= 0) {
            if (k >= 'A' && k <= 'Z') k += 'a' - 'A';
            if (is_mute(k)) { message(sound_muted ? "SOUND OFF" : "SOUND ON"); continue; }
            if (menu == 3) {
                if (k == 'v' || k == K_ESC || k == '\r' || k == '\n') menu = 0;
                redraw = 1; jump = 0; continue;
            }
            if (menu) {
                if (k == K_ESC || k == (menu == 1 ? 'i' : 'c')) menu = 0;
                else if (k == K_UP) cursor = (cursor + (menu == 1 ? MATERIALS - 6 : RECIPES - 1)) % (menu == 1 ? MATERIALS - 1 : RECIPES);
                else if (k == K_DOWN) cursor = (cursor + (menu == 1 ? 5 : 1)) % (menu == 1 ? MATERIALS - 1 : RECIPES);
                else if (menu == 2 && k == 'b') cursor = (cursor + 5) % RECIPES;
                else if (menu == 1 && k == K_LEFT) cursor = cursor / 5 * 5 + (cursor % 5 + 4) % 5;
                else if (menu == 1 && k == K_RIGHT) cursor = cursor / 5 * 5 + (cursor % 5 + 1) % 5;
                else if (k == '\r' || k == '\n' || k == ' ' || (menu == 2 && k >= '1' && k <= '5')) {
                    if (menu == 1) { g.selected = cursor + 1; changed = 1; menu = 0; }
                    else craft(k >= '1' && k <= '5' ? cursor / 5 * 5 + k - '1' : cursor);
                }
                redraw = 1; jump = 0;
                continue;
            }
            if (is_quit(k)) {
                saved = save_world();
                if (saved || !ask("SAVE FAILED", 0xffb080, "SPACE: KEEP BUILDING    Q: LEAVE WITHOUT SAVING")) done = 1;
                redraw = 1; break;
            }
            if (k == K_F1) { help = !help; redraw = 1; }
            else if (help) { if (k == '\r' || k == '\n' || k == ' ') { help = 0; redraw = 1; } }
            else if (k == 'z') { zoom = !zoom; redraw = 1; }
            else if (k == 'v') { menu = 3; redraw = 1; jump = 0; }
            else if (k == 't') { travel(); jump = 0; }
            else if (k == 'n') {
                int night = daylight() > 0.5f;
                day = night ? 0.8f : 0.06f;
                message(night ? "NIGHT FALLS - LANTERNS LIGHT THE WAY" : "GOOD MORNING");
            }
            else if (k == 'i' || k == 'c') { menu = k == 'i' ? 1 : 2; cursor = menu == 1 ? (int)g.selected - 1 : 0; redraw = 1; jump = 0; }
            else if (k == 'p') {
                Hit h = aim();
                if (h.type == BEDROCK) message("BEDROCK IS THE PERMANENT WORLD BOUNDARY");
                else if (h.type) { g.selected = h.type; changed = redraw = 1; message("MATCHED THE BLOCK AT YOUR CROSSHAIR"); }
                else message("AIM AT A BLOCK WITHIN SEVEN PACES");
            }
            else if (k == 'b') { g.selected = 1 + (g.selected - 1 + 5) % (MATERIALS - 1); changed = redraw = 1; }
            else if (k >= '1' && k <= '5') { g.selected = (g.selected - 1) / 5 * 5 + k - '0'; changed = redraw = 1; }
            else if (k == 'x' || k == 'e') edit(k == 'e');
            else if (k == K_F5) save_world();
        }
        if (done) break;
        if (!help && !menu) {
            move_player(dt, jump);
            // The sky moves on even while you stand still, and fireflies ten times a second.
            int rate = fireflies() ? DAY_SECONDS * 10 : 300, step = (int)(day * rate);
            day += dt / DAY_SECONDS;
            if (day >= 1) day -= 1;
            if (step != (int)(day * rate)) redraw = 1;
        }
        if (notice[0] && now >= notice_until) { notice[0] = 0; redraw = 1; }
        // Advance with the capped frame step so software-emulated slow frames still
        // show the swing instead of finishing it before the world has rendered.
        if (swing_time >= 0) { redraw = 1; swing_time += dt; if (swing_time >= 0.55f) swing_time = -1; }
        if (redraw) { draw(); redraw = 0; }
        wait_frame(30);
    }
    sound_stop(); gfx_end();
    print(saved ? "mine: garden saved to %s\n" : "mine: left without saving\n", save_path);
    return 0;
}
