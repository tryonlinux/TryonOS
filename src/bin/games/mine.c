// Mine: a little floating garden to reshape, one block at a time.
// Explore, combine materials, and build something of your own. No borrowed assets.
#include "game.h"

ABOUT("", "a first-person sky garden: walk, jump, build or survive (F1 controls, saves on quit)")

enum { NX = 96, NY = 40, NZ = 96, MAGIC = 0x454e494d /* "MINE" */, SAVE_VERSION = 1, ANIMALS = 16, MOST = 10, BAG_MOST = 999 };
// Existing material numbers stay fixed: saved worlds store these byte values directly.
enum { AIR, MOSS, STONE, TIMBER, CLAY, LAMP, EARTH, LEAVES, SAND, SNOW, BRICK,
       SLATE, MARBLE, COBBLE, BASALT, SANDSTONE, COPPER, IRON, BRASS, CRYSTAL,
       BLUE_TILE, WHITE_TILE, RED_TILE, PLASTER, CORK, CARVED,
       BLOOM, GRASS, MUSHROOM, FERN, SLAB,
       COPPER_ORE, IRON_ORE, CRYSTAL_ORE, GLOWCAP, GLASS,
       DOOR, LADDER, FENCE, WATER, WOOL, MATERIALS, BEDROCK = MATERIALS,
       // Forms the pieces above take in the world, never chosen directly. A door lies along
       // the low z or low x side of its cell, and opening it swaps the two. A ladder hangs
       // on the block at low z, high z, low x or high x. Water runs 4 cells out, then falls.
       DOOR_SIDE, LADDER_S, LADDER_W, LADDER_E, FLOW1, FLOW2, FLOW3, FLOW4, FALL, STATES };
#define PI 3.14159265f
#define REACH 7.0f
#define RADIUS 0.22f
#define EYE_HEIGHT 1.4f
#define MOST_SEED 2147483647u

// Exactly what a save holds. Coordinates are the eyes. Falling velocity is deliberately
// not persisted.
static struct {
    u32 magic, version;
    float x, y, z, yaw, pitch;
    u32 selected;
    u32 saved;                                  // when, as packed by clock_now
    u8 block[NY][NZ][NX];
    u32 seed;
    u32 survival, tier, health, food;           // a garden ignores all of these, and the bag
    u16 bag[64];
    struct { float x, y, z, yaw; u32 kind; } animal[ANIMALS];   // y is at the feet
    u32 animals;
} g;
static char save_path[48];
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
static const short door_sound[] = { 210, 40, 160, 50, 0, 0 };
static const short splash_sound[] = { 620, 25, 480, 30, 700, 25, 390, 40, 0, 0 };
static const short eat_sound[] = { 300, 40, 260, 30, 340, 40, 280, 30, 420, 60, 0, 0 };
static const short hurt_sound[] = { 240, 70, 150, 110, 0, 0 };
static const short calls[3][8] = {
    { 330, 90, 290, 120, 0, 0 }, { 1180, 35, 1480, 45, 1320, 35, 0, 0 }, { 180, 110, 220, 90, 0, 0 }
};
// In a garden, two touching blocks make one. In survival, the amounts come out of the bag.
// The last page is only for survival: pickaxes, by tier, and a stew that is eaten at once.
enum { PICKAXE = 100, STEW = 110 };
static const struct { int a, na, b, nb, result, n; } recipes[] = {
    { TIMBER,1, STONE,1, CARVED,2 }, { CLAY,1, SAND,1, BRICK,2 }, { COPPER,1, CRYSTAL,1, LAMP,4 },
    { SAND,1, SNOW,1, WHITE_TILE,2 }, { STONE,1, LEAVES,1, MOSS,1 },
    { STONE,1, SAND,1, SANDSTONE,2 }, { COPPER,1, IRON,1, BRASS,2 }, { SNOW,1, CLAY,1, PLASTER,2 },
    { TIMBER,1, LEAVES,1, CORK,2 }, { CRYSTAL,1, CLAY,1, RED_TILE,4 },
    { COPPER_ORE,1, TIMBER,1, COPPER,2 }, { IRON_ORE,1, TIMBER,1, IRON,2 }, { CRYSTAL_ORE,1, STONE,1, CRYSTAL,1 },
    { SAND,1, TIMBER,1, GLASS,2 }, { MUSHROOM,1, CRYSTAL,1, GLOWCAP,2 },
    { STONE,1, STONE,1, SLAB,4 }, { STONE,1, EARTH,1, COBBLE,2 }, { STONE,1, CLAY,1, SLATE,2 },
    { STONE,1, SNOW,1, MARBLE,2 }, { SLATE,1, STONE,1, BASALT,2 },
    { TIMBER,1, CARVED,1, DOOR,1 }, { TIMBER,1, GRASS,1, LADDER,4 }, { TIMBER,1, TIMBER,1, FENCE,4 },
    { WATER,1, EARTH,1, CLAY,4 }, { COPPER,1, CLAY,1, BLUE_TILE,4 },
    { STONE,3, TIMBER,2, PICKAXE + 1,1 }, { COPPER,3, TIMBER,2, PICKAXE + 2,1 },
    { IRON,3, TIMBER,2, PICKAXE + 3,1 }, { CRYSTAL,3, TIMBER,2, PICKAXE + 4,1 },
    { MUSHROOM,1, BLOOM,1, STEW,1 }
};
enum { ALL_RECIPES = sizeof recipes / sizeof recipes[0], GARDEN_RECIPES = ALL_RECIPES - 5 };
static const char *pickaxes[] = { "WOODEN PICKAXE", "STONE PICKAXE", "COPPER PICKAXE", "IRON PICKAXE", "CRYSTAL PICKAXE" };
static const u32 colors[MATERIALS + 1] = {
    0, 0x83b96a, 0xa5b3b8, 0xc69c68, 0xd8846c, 0xffd585, 0x93745d, 0x4e9880,
    0xe5cf8d, 0xf1f7fa, 0xba6555, 0x697a96, 0xe0d9d1, 0x929c8a, 0x515969,
    0xd5b17c, 0xc88158, 0xc2ccd0, 0xd8b555, 0xa19ee6, 0x598fbf, 0xe7ece1,
    0xbe786c, 0xf0d9b6, 0xb99968, 0x9c714e,
    0xf6bc65, 0x78b66d, 0xd88c78, 0x5da78c, 0xa5b3b8,
    0xbb8c72, 0xc9b9a0, 0x9a93d0, 0x7fe0d0, 0xcfe9ee,
    0xa87850, 0xc29a62, 0xb58c5c, 0x4a9cc4, 0xf3ece0, 0x56616b
};
static const char *names[MATERIALS + 1] = {
    "AIR", "MOSS", "STONE", "TIMBER", "CLAY", "LANTERN", "EARTH", "LEAVES",
    "SAND", "SNOW", "BRICK", "SLATE", "MARBLE", "COBBLE", "BASALT", "SANDSTONE",
    "COPPER", "IRON", "BRASS", "CRYSTAL", "BLUE TILE", "WHITE TILE", "RED TILE",
    "PLASTER", "CORK", "CARVED WOOD", "SUNBLOOM", "GRASS TUFT", "MUSHROOM", "FERN", "STONE SLAB",
    "COPPER ORE", "IRON ORE", "CRYSTAL ORE", "GLOWCAP", "GLASS",
    "DOOR", "LADDER", "FENCE", "WATER", "WOOL", "BEDROCK"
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
static int water(int type) { return type == WATER || (type >= FLOW1 && type <= FALL); }
static int door(int type) { return type == DOOR || type == DOOR_SIDE; }
static int ladder(int type) { return type == LADDER || (type >= LADDER_S && type <= LADDER_E); }
static int thin(int type) { return type == FENCE || door(type) || ladder(type); }
static int full(int type) { return type && !plant(type) && !water(type) && !thin(type) && type != SLAB; }
// The material a block is made of, whichever form it has in the world.
static int item(int type) { return water(type) ? WATER : door(type) ? DOOR : ladder(type) ? LADDER : type; }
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
typedef struct { float a[3], b[3]; } Box;    // two corners, within a cell or an animal
// The boxes a block fills. To a walker a fence has solid sides and is too tall to jump.
static int boxes(int type, int x, int y, int z, int walker, Box *box) {
    static const int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
    Box whole = { {0, 0, 0}, {1, 1, 1} };
    int n = 1;
    if (type == SLAB) whole.b[1] = 0.5f;
    else if (type == DOOR) whole.b[2] = 0.1875f;
    else if (type == DOOR_SIDE) whole.b[0] = 0.1875f;
    else if (type == LADDER) whole.b[2] = 0.125f;
    else if (type == LADDER_S) whole.a[2] = 0.875f;
    else if (type == LADDER_W) whole.b[0] = 0.125f;
    else if (type == LADDER_E) whole.a[0] = 0.875f;
    else if (water(type) && !water(block_at(x, y + 1, z)))
        whole.b[1] = type >= FLOW1 && type <= FLOW4 ? (type - FLOW1 + 1) * 0.1875f : 0.875f;
    else if (type == FENCE) {
        whole.a[0] = whole.a[2] = 0.375f; whole.b[0] = whole.b[2] = 0.625f;
        if (walker) whole.b[1] = 1.5f;
        for (int d = 0; d < 4; d++) {
            int next = block_at(x + dirs[d][0], y, z + dirs[d][1]);
            if (next != FENCE && !door(next) && !full(next)) continue;
            Box rail = { {0.4375f, 0, 0.4375f}, {0.5625f, 1.5f, 0.5625f} };
            int axis = dirs[d][0] ? 0 : 2;
            if (dirs[d][0] + dirs[d][1] > 0) { rail.a[axis] = 0.625f; rail.b[axis] = 1; }
            else { rail.a[axis] = 0; rail.b[axis] = 0.375f; }
            for (int i = 0; i < (walker ? 1 : 2); i++) {
                if (!walker) { rail.a[1] = i ? 0.75f : 0.3125f; rail.b[1] = rail.a[1] + 0.1875f; }
                box[n++] = rail;
            }
        }
    }
    box[0] = whole;
    return n;
}
// Whether a body this wide and tall fits, standing at y.
static int body_fits(float x, float y, float z, float radius, float height) {
    if (x < radius || x > NX - radius || y < 0 || y + height > NY || z < radius || z > NZ - radius) return 0;
    int feet = floori(y);
    for (int by = feet - 1; by <= floori(y + height); by++)
        for (int bz = floori(z - radius); bz <= floori(z + radius); bz++)
            for (int bx = floori(x - radius); bx <= floori(x + radius); bx++) {
                int type = block_at(bx, by, bz);
                if (!type || plant(type) || water(type) || ladder(type) || (by < feet && type != FENCE)) continue;
                Box box[9];
                for (int n = boxes(type, bx, by, bz, 1, box); n--;)
                    if (x + radius > bx + box[n].a[0] && x - radius < bx + box[n].b[0] &&
                        y + height > by + box[n].a[1] && y < by + box[n].b[1] &&
                        z + radius > bz + box[n].a[2] && z - radius < bz + box[n].b[2]) return 0;
            }
    return 1;
}
static int clear_at(float x, float y, float z) { return body_fits(x, y - EYE_HEIGHT, z, RADIUS, EYE_HEIGHT + RADIUS); }

// --------------------------------------------------------------- running water
static u32 queue[NX * NY * NZ];
static int water_stale;
static int strength(int type) { return type >= FLOW1 && type <= FLOW4 ? type - FLOW1 + 1 : water(type) ? 5 : 0; }
// What an open cell should hold, given the water around it. Water under water falls;
// otherwise it runs out sideways from any water that rests on something.
static int flow_into(int x, int y, int z) {
    static const int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
    if (water(block_at(x, y + 1, z))) return FALL;
    int best = 0;
    for (int d = 0; d < 4; d++) {
        int nx = x + dirs[d][0], nz = z + dirs[d][1], type = block_at(nx, y, nz), under = block_at(nx, y - 1, nz);
        if (water(type) && (type == WATER || (under && !water(under))) && strength(type) - 1 > best) best = strength(type) - 1;
    }
    return best ? FLOW1 + best - 1 : AIR;
}
// One step everywhere at once. Only springs are placed by hand; the rest follows them and dries up without them.
static int flow(void) {
    static const int dirs[6][3] = { {0,0,0}, {1,0,0}, {-1,0,0}, {0,0,1}, {0,0,-1}, {0,-1,0} };
    int n = 0;
    for (int y = 0; y < NY; y++) for (int z = 0; z < NZ; z++) for (int x = 0; x < NX; x++) {
        if (!water(g.block[y][z][x])) continue;
        for (int d = 0; d < 6; d++) {
            int cx = x + dirs[d][0], cy = y + dirs[d][1], cz = z + dirs[d][2];
            if (!inside(cx, cy, cz)) continue;
            int now = g.block[cy][cz][cx];
            if (now && (now < FLOW1 || now > FALL)) continue;
            int next = flow_into(cx, cy, cz);
            if (next != now && n < NX * NY * NZ) queue[n++] = (u32)((cy * NZ + cz) * NX + cx) * 64 + next;
        }
    }
    for (int i = 0; i < n; i++) {
        int at = (int)(queue[i] / 64);
        g.block[at / (NX * NZ)][at / NX % NZ][at % NX] = queue[i] % 64;
    }
    water_stale = n > 0;
    return n;
}

// --------------------------------------------------------------- light
// Daylight in the high four bits, lantern light in the low four, both 0..15. Worked out
// from the blocks whenever they change and never saved. Each spread visits a cell once.
static u8 light[NY][NZ][NX];
static int queued, light_stale = 1;
static int lets_light(int type) { return !full(type) || type == GLASS || type == LEAVES; }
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
            if (full(type) && type != GLASS) break;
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
    if (full(h.type) || (h.type == SLAB && h.ny <= 0)) { h.x += h.nx; h.y += h.ny; h.z += h.nz; }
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
    g.survival = survival; g.health = g.food = MOST;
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
    if (g.seed > MOST_SEED || g.survival > 1 || g.tier > 4 || g.health < 1 || g.health > MOST || g.food > MOST || g.animals > ANIMALS) return 0;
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
// Where a ray from p first enters a box, or 0 before it if p is inside; -1 for a miss.
// It takes 1 / the ray's direction, so that many boxes share the slow divisions.
static float over(float d) { return absf(d) > 0.000001f ? 1 / d : 1e20f; }
static float into_box(const float *p, const float *inv, const Box *box, int *axis) {
    float from = -1e20f, to = 1e20f;
    for (int i = 0; i < 3; i++) {
        float t0 = (box->a[i] - p[i]) * inv[i], t1 = (box->b[i] - p[i]) * inv[i];
        if (t0 > t1) { float t = t0; t0 = t1; t1 = t; }
        if (t0 > from) { from = t0; *axis = i; }
        if (t1 < to) to = t1;
        if (from > to || to < 0) return -1;
    }
    return from < 0 ? 0 : from;
}
// The holes between a ladder's rungs.
static int ladder_gap(int u, int v) { return u < 2 || u > 13 || (u > 3 && u < 12 && v % 4 != 1 && v % 4 != 2); }
// How far off the last sight ray met water (1e20: none), and whether at its surface.
static float wet;
static int wet_top;
// Visit grid cells in ray order. The entry normal also gives the empty cell for placing.
// Sight (through = 1) passes glass panes and water, noting the water. Aiming stops at
// glass, and at a spring only while water is the chosen material.
static Hit cast(float dx, float dy, float dz, float limit, int through) {
    int before = AIR;
    wet = 1e20f;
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
        } else if (water(h.type)) {
            if (!through) { if (h.type == WATER && g.selected == WATER) return h; }
            else if (wet > 1e19f) {
                float p[3] = { g.x - x, g.y - y, g.z - z }, inv[3] = { sx * ax, sy * ay, sz * az };
                Box box[9];
                int axis = 0;
                boxes(h.type, x, y, z, 0, box);
                float t = into_box(p, inv, box, &axis);
                if (t >= 0) { wet = t; wet_top = axis == 1 && t > 0; }
            }
        } else if (thin(h.type)) {
            float p[3] = { g.x - x, g.y - y, g.z - z }, d[3] = { dx, dy, dz }, inv[3] = { sx * ax, sy * ay, sz * az };
            Box box[9];
            Hit best = h; best.t = 1e20f;
            for (int n = boxes(h.type, x, y, z, 0, box); n--;) {
                int axis = 0;
                float t = into_box(p, inv, &box[n], &axis);
                if (t <= 0 || t >= best.t || t > limit) continue;
                int across = h.type == LADDER || h.type == LADDER_S ? 0 : 2;
                if (ladder(h.type) && axis == 2 - across &&
                    ladder_gap((int)((p[across] + d[across] * t) * 16), (int)((p[1] + dy * t) * 16))) continue;
                best.t = t;
                best.nx = axis == 0 ? -sx : 0; best.ny = axis == 1 ? -sy : 0; best.nz = axis == 2 ? -sz : 0;
            }
            if (best.t <= limit) return best;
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
            if (!full(type) && type != SLAB) continue;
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
static void gain(int type, int n) {
    if (!g.survival) return;
    g.bag[type] = (u16)(g.bag[type] + n > BAG_MOST ? BAG_MOST : g.bag[type] + n);
    if (!g.bag[g.selected]) g.selected = type;
}
// In survival a block takes several strikes, fewer with each better pickaxe.
static Hit struck;
static int strikes;
static int strikes_for(int type) {
    int hard = type == MOSS || type == EARTH || type == SAND || type == SNOW || type == LEAVES || type == WOOL || plant(type) ? 1 :
               type == TIMBER || type == CORK || type == CARVED || type == PLASTER || type == GLASS || type == CLAY || type == LAMP || thin(type) ? 2 :
               type >= COPPER_ORE && type <= CRYSTAL_ORE ? 5 : 4;
    hard -= (int)g.tier;
    return !g.survival || hard < 1 ? 1 : hard;
}
// The lower half of the door this cell belongs to; doors may stand on one another.
static int door_foot(Hit h) {
    int n = 0;
    while (door(block_at(h.x, h.y - n - 1, h.z))) n++;
    return h.y - n % 2;
}
static void set_door(int x, int y, int z, int type) {
    set_block(x, y, z, type);
    if (door(block_at(x, y + 1, z))) set_block(x, y + 1, z, type);
}
static void mine_block(Hit h) {
    swing_time = 0; chips = 0; redraw = 1;
    if (!h.type) { message("AIM AT A BLOCK WITHIN SEVEN PACES"); return; }
    if (h.type == BEDROCK) { message("BEDROCK BOUNDARIES CANNOT BE MINED"); sound_play(mine_sound); return; }
    if (g.survival && h.type >= COPPER_ORE && h.type <= CRYSTAL_ORE && (int)g.tier <= h.type - COPPER_ORE) {
        char line[64];
        scpy(line, names[h.type]); scat(line, " NEEDS A "); scat(line, pickaxes[h.type - COPPER_ORE + 1]);
        message(line); sound_play(mine_sound); return;
    }
    if (light_stale) relight();         // the last strike may have opened this cell since the last frame
    if (h.type != WATER) chips = blend(colors[item(h.type)], NIGHT, dimness(light_on(h), daylight()));
    if (h.x != struck.x || h.y != struck.y || h.z != struck.z || h.type != struck.type) { struck = h; strikes = 0; }
    if (h.type != WATER && ++strikes < strikes_for(h.type)) { sound_play(mine_sound); return; }
    struck.type = strikes = 0;
    if (door(h.type)) set_door(h.x, door_foot(h), h.z, AIR);     // whichever half was struck
    else set_block(h.x, h.y, h.z, AIR);
    gain(item(h.type), 1);
    changed = light_stale = water_stale = 1;
    sound_play(h.type == WATER ? splash_sound : h.type >= COPPER_ORE && h.type <= CRYSTAL_ORE ? ore_sound : mine_sound);
}
static int open_cell(int x, int y, int z) { return inside(x, y, z) && (!block_at(x, y, z) || water(block_at(x, y, z))); }
static void place_block(Hit h) {
    int type = (int)g.selected, on = h.type;
    if (!on) { message("AIM AT A BLOCK WITHIN SEVEN PACES"); return; }
    if (g.survival && !g.bag[type]) { message("NONE LEFT - MINE OR CRAFT SOME MORE"); return; }
    if (type == LADDER && ladder(on)) {     // carry a ladder on upwards
        do h.y++; while (block_at(h.x, h.y, h.z) == on);
        type = on;
    } else {
        h.x += h.nx; h.y += h.ny; h.z += h.nz;
        if (type == LADDER) {
            if (h.ny || !full(on)) { message("HANG LADDERS ON THE SIDE OF A BLOCK"); return; }
            type = h.nz > 0 ? LADDER : h.nz < 0 ? LADDER_S : h.nx > 0 ? LADDER_W : LADDER_E;
        }
    }
    if (type == DOOR && absf((float)m_sin(g.yaw)) > 0.7071f) type = DOOR_SIDE;
    if (!inside(h.x, h.y, h.z)) { message("THAT IS THE EDGE OF YOUR SKY"); return; }
    if (!open_cell(h.x, h.y, h.z)) { message("MINE THAT SPACE CLEAR BEFORE PLACING"); return; }
    if (door(type) && !open_cell(h.x, h.y + 1, h.z)) { message("A DOOR NEEDS A SPACE TWO BLOCKS HIGH"); return; }
    int was = block_at(h.x, h.y, h.z), above = block_at(h.x, h.y + 1, h.z);
    set_block(h.x, h.y, h.z, type);
    if (door(type)) set_block(h.x, h.y + 1, h.z, type);
    if (!clear_at(g.x, g.y, g.z)) {
        set_block(h.x, h.y, h.z, was);
        if (door(type)) set_block(h.x, h.y + 1, h.z, above);
        message("STEP BACK A LITTLE BEFORE PLACING"); return;
    }
    if (g.survival) g.bag[g.selected]--;
    changed = redraw = light_stale = water_stale = 1;
    sound_play(type == WATER ? splash_sound : place_sound);
}
static void edit(int place) { if (place) place_block(aim()); else mine_block(aim()); }

// --------------------------------------------------------------- animals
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

// --------------------------------------------------------------- hearts and food
static float hunger, healing, hurt_time, sprouting;
static int food_in(int type) { return type == MUSHROOM ? 2 : type == GLOWCAP ? 3 : type == BLOOM ? 1 : 0; }
static void eat(int food) {
    g.food = g.food + (u32)food > MOST ? MOST : g.food + (u32)food;
    changed = redraw = 1; sound_play(eat_sound);
}
static void hurt(int n) {
    if (n <= 0) return;
    hurt_time = 0.4f; changed = redraw = 1; sound_play(hurt_sound);
    if ((int)g.health > n) { g.health -= (u32)n; return; }
    // Nothing is lost: you wake at the start with your bag.
    int x = 20, z = 10, y = ground_at(x, z);
    g.x = x + 0.5f; g.z = z + 0.5f;
    for (g.y = y + EYE_HEIGHT + 0.001f; !clear_at(g.x, g.y, g.z) && g.y < NY - 1; g.y += 0.5f);
    velocity_y = 0; g.health = MOST; if (g.food < 5) g.food = 5;
    message("YOU WAKE UP BACK WHERE YOU STARTED, BAG AND ALL");
}
static void live(float dt) {
    if (hurt_time > 0) { hurt_time -= dt; redraw = 1; }
    if ((hunger += dt) > 50) {
        hunger = 0;
        if (g.food) { g.food--; changed = redraw = 1; }
        if (g.food == 2) message("YOU ARE GETTING HUNGRY - F EATS MUSHROOMS AND BLOOMS");
    }
    if ((healing += dt) > 6) {
        healing = 0;
        if (g.food >= 4 && g.health < MOST) { g.health++; changed = redraw = 1; }
        if (!g.food && g.health > 1) { g.health--; hurt_time = 0.4f; changed = redraw = 1; }   // hunger alone never kills
    }
    // Plants, and now and then a tree, grow back on open moss out of your way.
    if ((sprouting += dt) > 12) {
        sprouting = 0;
        for (int tries = 0; tries < 60; tries++) {
            int x = 3 + rnd(NX - 6), z = 3 + rnd(NZ - 6), y = top_at(x, z), room = 1;
            float dx = x - g.x, dz = z - g.z;
            if (y < 0 || y > NY - 8 || block_at(x, y, z) != MOSS || dx * dx + dz * dz < 36) continue;
            for (int by = y + 1; by <= y + 6; by++) for (int bz = z - 3; bz <= z + 3; bz++) for (int bx = x - 3; bx <= x + 3; bx++)
                if (full(block_at(bx, by, bz))) room = 0;
            if (room && rnd(4) == 0) { tree(x, z); light_stale = 1; }
            else set_block(x, y + 1, z, BLOOM + rnd(4));
            changed = redraw = 1; break;
        }
    }
}
// F: stroke an animal, open or shut a door, or eat.
static void use(void) {
    int i = aimed_animal();
    if (i >= 0) {
        mood[i].joy = 1; redraw = 1;
        if (g.animal[i].kind == 0 && mood[i].bare <= 0) {
            mood[i].bare = 90; gain(WOOL, 2); changed = 1;
            message(g.survival ? "THE WOOLLY GAVE YOU 2 WOOL" : "THE WOOLLY LOVED THAT");
        } else message(g.animal[i].kind == 2 ? "THE MOSSBACK BLINKS SLOWLY AT YOU" : "THAT MADE A FRIEND");
        sound_play(calls[g.animal[i].kind]); return;
    }
    Hit h = aim();
    if (door(h.type)) {
        int y = door_foot(h);
        set_door(h.x, y, h.z, h.type == DOOR ? DOOR_SIDE : DOOR);
        if (!clear_at(g.x, g.y, g.z)) {
            set_door(h.x, y, h.z, h.type);
            message("YOU ARE STANDING IN THE DOORWAY"); return;
        }
        changed = redraw = 1; sound_play(door_sound); return;
    }
    if (!g.survival) { message("F OPENS DOORS AND STROKES ANIMALS"); return; }
    if (!food_in((int)g.selected) || !g.bag[g.selected]) { message("CHOOSE A MUSHROOM, GLOWCAP OR SUNBLOOM TO EAT"); return; }
    if (g.food >= MOST) { message("YOU ARE MOST"); return; }
    g.bag[g.selected]--; eat(food_in((int)g.selected));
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
static int recipe_count(void) { return g.survival ? ALL_RECIPES : GARDEN_RECIPES; }
static int can_craft(int recipe, Hit target) {
    if (!g.survival) return ingredient(target, recipe).type != AIR;
    int a = recipes[recipe].a, b = recipes[recipe].b, pickaxe = recipes[recipe].result - PICKAXE;
    if (pickaxe >= 1 && pickaxe <= 4 && (int)g.tier >= pickaxe) return 0;
    if (a == b) return g.bag[a] >= recipes[recipe].na + recipes[recipe].nb;
    return g.bag[a] >= recipes[recipe].na && g.bag[b] >= recipes[recipe].nb;
}
static void craft(int recipe) {
    if (g.survival) {
        int result = recipes[recipe].result;
        if (!can_craft(recipe, struck)) {
            message(result > PICKAXE && result < STEW && (int)g.tier >= result - PICKAXE ? "YOU ALREADY HAVE A PICKAXE AS GOOD" : "YOUR BAG DOES NOT HOLD ENOUGH FOR THAT"); return;
        }
        if (result == STEW && g.food >= MOST) { message("YOU ARE MOST"); return; }
        g.bag[recipes[recipe].a] -= recipes[recipe].na; g.bag[recipes[recipe].b] -= recipes[recipe].nb;
        changed = redraw = 1;
        if (result == STEW) { eat(6); message("A GOOD HOT STEW"); return; }
        if (result > PICKAXE) { g.tier = (u32)(result - PICKAXE); message("A BETTER PICKAXE - FEWER STRIKES, HARDER ORES"); }
        else { gain(result, recipes[recipe].n); g.selected = (u32)result; message("CRAFTED - IT IS IN YOUR BAG"); }
        sound_play(craft_sound); return;
    }
    Hit h = aim(), other = ingredient(h, recipe);
    if (!other.type) { message("RECIPE NEEDS TWO MATCHING BLOCKS TOUCHING FACES"); return; }
    set_block(other.x, other.y, other.z, AIR);
    // Doors and ladders need placing against something, so those are only put in your hand.
    int made = recipes[recipe].result;
    set_block(h.x, h.y, h.z, made == DOOR || made == LADDER ? AIR : made);
    g.selected = recipes[recipe].result;
    changed = redraw = light_stale = water_stale = 1; menu = 0;
    message("CRAFTED - RESULT IS ALSO SELECTED FOR BUILDING");
    sound_play(craft_sound);
}

// Corners gather shade: darker towards any edge of a face that meets another block.
static int solid_at(int x, int y, int z) {
    int type = block_at(x, y, z);
    return full(type) && type != GLASS && type != LAMP;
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
    u32 c = colors[item(h.type)];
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
    if (door(h.type)) {      // boards, a sunk panel, and a brass handle on the lower half
        if (u % 5 == 0) dark += 35;
        if ((u == 2 || u == 13) && v > 2 && v < 13) dark += 60;
        if ((v == 3 || v == 12) && u > 2 && u < 13) dark += 60;
        if ((u == 12 || u == 11) && (v == 14 || v == 15) && door_foot(h) == h.y) { c = 0xffdf8a; dark = 0; }
    }
    if ((h.type == FENCE || ladder(h.type)) && noise % 4 == 0) dark += 25;
    if (h.type == WOOL) dark = (u * 5 + v * 3 + (u ^ v)) % 7 * 7;
    if (h.type == LAMP) {
        c = (u < 2 || u > 13 || v < 2 || v > 13) ? 0x9e704c : 0xffe2a0;
        dark = (u == 7 || u == 8 || v == 7 || v == 8) ? 0 : 12;
    } else dark += h.ny > 0 ? 0 : h.nx ? 40 : 65;
    if (h.type != LAMP && h.type != GLASS && !thin(h.type) && !(h.type == SLAB && h.ny > 0)) dark += corner_shade(h, u, v);
    // Cracks spread from the middle of a block you are part way through.
    if (selected && strikes && struck.type == h.type) {
        int reach = strikes * 9 / strikes_for(h.type) + 1, cu = absf(u - 7.5f), cv = absf(v - 7.5f);
        if (cu <= reach && cv <= reach && ((u * 3 + v * 5 + (u & v)) % 7 == 0 || cu == (cv * 3 + 1) % 8)) dark += 130;
    }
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
// The small picture the world is drawn into, how far off each pixel is, and how far its water.
static u32 view[320][512];
static float depth[320][512], water_at[320][512];
static int sees_water, sees_animals;
#define WATER_COLOR 0x3f93c2
// Animals are a few boxes, in sixteenths of a block, facing along z.
typedef struct { signed char a[3], b[3]; u32 color; } Part;
static const Part animals[3][10] = {
    { { {-5,4,-6}, {5,12,6}, 0xf3ece0 }, { {-3,7,6}, {3,13,10}, 0xd9b48c }, { {-3,12,5}, {3,14,9}, 0xf3ece0 },
      { {-5,10,7}, {-3,12,8}, 0xc49a72 }, { {3,10,7}, {5,12,8}, 0xc49a72 },
      { {-4,0,-5}, {-2,4,-3}, 0xa8845f }, { {2,0,-5}, {4,4,-3}, 0xa8845f },
      { {-4,0,3}, {-2,4,5}, 0xa8845f }, { {2,0,3}, {4,4,5}, 0xa8845f } },
    { { {-3,2,-4}, {3,8,3}, 0x8fc6d8 }, { {-3,6,2}, {3,11,7}, 0xa9d8e4 }, { {-2,3,3}, {2,6,4}, 0xf4f0dc },
      { {-3,11,3}, {-1,15,4}, 0x8fc6d8 }, { {1,11,3}, {3,15,4}, 0x8fc6d8 },
      { {-4,0,-3}, {-1,2,4}, 0x6ba4ba }, { {1,0,-3}, {4,2,4}, 0x6ba4ba }, { {-1,4,-6}, {1,6,-4}, 0xf4f0dc } },
    { { {-6,3,-6}, {6,8,6}, 0x6e8f5a }, { {-4,8,-4}, {4,10,4}, 0x83b96a }, { {-2,3,6}, {2,7,10}, 0xc9b27e },
      { {-1,10,-1}, {0,13,0}, 0x5c9d72 }, { {-2,13,-2}, {1,15,1}, 0xf6bc65 },
      { {-6,0,-5}, {-3,3,-2}, 0xb39c69 }, { {3,0,-5}, {6,3,-2}, 0xb39c69 },
      { {-6,0,2}, {-3,3,5}, 0xb39c69 }, { {3,0,2}, {6,3,5}, 0xb39c69 } }
};
static u32 in_water(u32 c, float through, int lit_sky, float sun) {
    u32 tint = blend(WATER_COLOR, NIGHT, dimness(lit_sky, sun));
    int amount = (int)(95 + through * 26);
    return blend(c, tint, amount > 200 ? 200 : amount);
}
static void draw_animals(int rw, int rh, float field, float aspect, float sy, float cy, float sp, float cp, float sun, u32 haze) {
    for (u32 i = 0; i < g.animals; i++) {
        float rx = g.animal[i].x - g.x, ry = g.animal[i].y + 0.45f - g.y, rz = g.animal[i].z - g.z;
        float ahead = rx * sy * cp + ry * sp + rz * cy * cp;
        if (ahead < 0.2f || ahead > 38) continue;
        float mx = rw / 2 * (1 + (rx * cy - rz * sy) / (ahead * field * aspect));
        float my = rh / 2 * (1 - (ry * cp - rx * sy * sp - rz * cy * sp) / (ahead * field));
        // Its size on the screen, from its nearest corner; taller when seen from above.
        float size = rh / 2 / ((ahead > 1 ? ahead - 0.5f : ahead / 2) * field), wide = size * 0.85f + 1, tall = size * (0.6f + absf(sp) * 0.45f) + 1;
        if (mx + wide < 0 || mx - wide > rw || my + tall < 0 || my - tall > rh) continue;
        sees_animals = 1;
        // Turn the ray into the animal's own directions, in sixteenths.
        float as = (float)m_sin(g.animal[i].yaw), ac = (float)m_cos(g.animal[i].yaw);
        float p[3] = { (-rx * ac + rz * as) * 16, (g.y - g.animal[i].y) * 16, (-rx * as - rz * ac) * 16 };
        int kind = g.animal[i].kind, cx = floori(g.animal[i].x), cz = floori(g.animal[i].z), at = floori(g.animal[i].y + 0.1f);
        int lit = inside(cx, at, cz) ? light[at][cz][cx] : 15 << 4, dim = dimness(lit, sun);
        // The boxes once for the whole animal, and one around them all to rule most pixels out.
        Box part_box[10], around = { {-6, 0, -6}, {6, 16, 10} };
        int parts = 0;
        for (; parts < 10 && animals[kind][parts].color; parts++)
            for (int j = 0; j < 3; j++) { part_box[parts].a[j] = animals[kind][parts].a[j]; part_box[parts].b[j] = animals[kind][parts].b[j]; }
        if (kind == 0 && mood[i].bare > 0)      // freshly brushed
            for (int j = 0; j < 3; j++) { part_box[0].a[j] += 1.5f; part_box[0].b[j] -= j == 1 ? 2 : 1.5f; }
        for (int y = my - tall < 0 ? 0 : (int)(my - tall); y < rh && y <= my + tall; y++) {
            float v = (1 - 2 * (y + 0.5f) / rh) * field;
            for (int x = mx - wide < 0 ? 0 : (int)(mx - wide); x < rw && x <= mx + wide; x++) {
                float u = (2 * (x + 0.5f) / rw - 1) * field * aspect;
                float dx = sy * cp + u * cy - v * sy * sp, dy = sp + v * cp, dz = cy * cp - u * sy - v * cy * sp;
                float d[3] = { (dx * ac - dz * as) * 16, dy * 16, (dx * as + dz * ac) * 16 }, best = depth[y][x];
                float inv[3] = { over(d[0]), over(d[1]), over(d[2]) };
                int side = -1, part = 0, axis = 0;
                float reach = into_box(p, inv, &around, &axis);
                if (reach < 0 || reach >= best) continue;
                for (int k = 0; k < parts; k++) {
                    float t = into_box(p, inv, &part_box[k], &axis);
                    if (t > 0 && t < best) { best = t; side = axis; part = k; }
                }
                if (side < 0) continue;
                float hx = p[0] + d[0] * best, hy = p[1] + d[1] * best, hz = p[2] + d[2] * best;
                u32 c = animals[kind][part].color;
                int grain = (floori(hx) * 5 + floori(hy) * 3 + floori(hz) * 7) & 3;
                c = blend(c, 0x253741, grain * 7 + (side == 1 ? d[1] < 0 ? 0 : 90 : side == 0 ? 40 : 55));
                int head = kind == 2 ? 2 : 1, eye = kind == 0 ? 10 : kind == 1 ? 8 : 5;
                if (part == head && side == 2 && d[2] < 0 && floori(hy) == eye && absf(hx) > 1 && absf(hx) < 2.2f) c = 0x1d262b;
                c = blend(c, NIGHT, dim);
                int fog = (int)(best * 4);
                c = blend(c, haze, fog * (lit >> 4) / 15);
                if (water_at[y][x] < best) c = in_water(c, best - water_at[y][x], lit, sun);
                view[y][x] = c; depth[y][x] = best;
            }
        }
    }
}
static void draw_view(Hit target) {
    int rw = W / 2, rh = H / 2;
    if (rw > 512) rw = 512;
    if (rh > 320) rh = 320;
    sees_water = sees_animals = 0;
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
            int lit_sky = 15 << 4;
            float soak = wet;
            depth[y][x] = h.type ? h.t : 1e20f;
            if (h.type) {
                int selected = target.type && h.x == target.x && h.y == target.y && h.z == target.z;
                int lit = lit_sky = light_on(h);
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
            water_at[y][x] = soak;
            if (soak < h.t) {
                sees_water = 1;
                c = in_water(c, h.t - soak, lit_sky, sun);
                float wx = (g.x + dx * soak) * 4, wz = (g.z + dz * soak) * 4, drift = day * DAY_SECONDS;
                u32 shine = blend(0xd8f2ff, NIGHT, dimness(lit_sky, sun));
                if (wet_top) {      // slow bands of light on the surface
                    int ripple = floori(wx + (float)m_sin(wz * 0.7f + drift) * 1.5f) + floori(wz * 0.5f);
                    if (ripple % 5 == 0) c = blend(c, shine, 60);
                } else if (soak > 0) {      // and streaks running down its sides
                    int strand = floori(wx * 2) + floori(wz * 2), at = floori((g.y + dy * soak) * 3 + drift * 5 + (strand * 7 & 15));
                    if ((at * 5 + strand * 3 & 7) < 3) c = blend(c, shine, 50);
                }
                int fog = (int)(soak * 4);
                c = blend(c, sky, fog > 160 ? 160 : fog);
            }
            view[y][x] = c;
        }
        if (y % 16 == 0) { keys_poll(); sound_tick(); }
    }
    draw_animals(rw, rh, field, aspect, sy, cy, sp, cp, sun, skies[150]);
    for (int y = 0; y < rh; y++) {
        int y0 = y * H / rh, y1 = (y + 1) * H / rh;
        u32 *row = pic + (u64)y0 * W;
        for (int x = 0; x < rw; x++) {
            int x1 = (x + 1) * W / rw;
            for (int k = x * W / rw; k < x1; k++) row[k] = view[y][x];
        }
        for (int k = y0 + 1; k < y1; k++) memcpy(pic + (u64)k * W, row, (u64)W * 4);
    }
    if (fireflies()) draw_fireflies(field, aspect, sy, cy, sp, cp);
}

// --------------------------------------------------------------- interface
static void frame(int x, int y, int w, int h, u32 c) {
    gfx_rect(x, y, w, ui, c); gfx_rect(x, y + h - ui, w, ui, c);
    gfx_rect(x, y, ui, h, c); gfx_rect(x + w - ui, y, ui, h, c);
}
static u32 flat_pixel(int type, int u, int v) {
    if (plant(type)) return plant_pixel(type, u, v);
    u32 c = colors[type], dark = blend(c, 0x253741, 90);
    if (type == LADDER) return ladder_gap(u, v) ? 0 : u < 4 || u > 11 ? dark : c;
    if (type == FENCE) return u % 10 >= 2 && u % 10 <= 4 ? dark : (v >= 4 && v <= 6) || (v >= 10 && v <= 12) ? c : 0;
    if (u < 3 || u > 12) return 0;      // a door
    return u == 3 || u == 12 || v == 0 || v == 15 || v == 7 ? dark : u == 11 && v == 6 ? 0xffdf8a : c;
}
static void number(int right, int y, int n, u32 color) {
    char t[12];
    gfx_text_shadow(right - gfx_text_width(num(t, n), ui), y, ui, color, t);
}
static void cube(int x, int y, int type) {
    if (type >= PICKAXE) {
        static const u32 heads[] = { 0xb08a5e, 0x9aa7ab, 0xd58a5c, 0xd9e2e4, 0xb9a8ff };
        if (type == STEW) { gfx_circle(x, y + 5 * ui, 9 * ui, 0x9c663e); gfx_circle(x, y + 4 * ui, 7 * ui, 0xe0a56a); gfx_circle(x - 2 * ui, y + 3 * ui, 2 * ui, 0xd88c78); return; }
        for (int i = 0; i < 12; i++) gfx_rect(x - 7 * ui + i * ui, y + 11 * ui - i * ui, 2 * ui, 2 * ui, 0x9c6b42);
        gfx_rect(x - 3 * ui, y - 3 * ui, 9 * ui, 3 * ui, heads[type - PICKAXE]); gfx_rect(x + 5 * ui, y - 2 * ui, 3 * ui, 9 * ui, heads[type - PICKAXE]);
        return;
    }
    if (plant(type) || thin(type)) {
        for (int v = 0; v < 16; v++) for (int u = 0; u < 16; u++) {
            u32 c = flat_pixel(type, u, v);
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
    // Steel in a garden; in survival, whatever you have made so far.
    static const u32 metals[5][3] = { {0x5c432c, 0xb08a5e, 0x86653f}, {0x4d5557, 0xa3adb0, 0x737e82},
        {0x7a4229, 0xe39a69, 0xb06a43}, {0x566c78, 0xc6d8db, 0x829ba4}, {0x57488f, 0xd6ccff, 0x9382d6} };
    const u32 *metal = metals[g.survival ? g.tier : 3];
    tool_shape(head, 11, metal[0], angle, ox, oy);
    tool_shape(crown, 12, metal[1], angle, ox, oy);
    tool_shape(cheek, 9, metal[2], angle, ox, oy);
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
    char have[48];
    scpy(have, "YOU HAVE A "); scat(have, pickaxes[g.tier]);
    gfx_text_center(cx, y + 34 * ui, ui, 0xb5d9c9, menu == 1 ?
        "ARROWS CHOOSE  ENTER TAKES  I OR ESC CLOSES" : g.survival ? have : "AIM AT AN INGREDIENT WITH ITS PARTNER TOUCHING IT");
    if (menu == 1) {
        for (int i = 0; i < MATERIALS - 1; i++) {
            int bx = x + (12 + i % 5 * 92) * ui, by = y + (53 + i / 5 * 38) * ui;
            gfx_rect(bx, by, 90 * ui, 36 * ui, i == cursor ? 0x425b59 : 0x30494f);
            frame(bx, by, 90 * ui, 36 * ui, i == cursor ? 0xffdb92 : 0x617a7b);
            cube(bx + 45 * ui, by + 7 * ui, i + 1);
            int none = g.survival && !g.bag[i + 1];
            gfx_text_center(bx + 45 * ui, by + 26 * ui, ui, none ? 0x90aaa8 : 0xfff1d6, names[i + 1]);
            if (g.survival && !none) number(bx + 86 * ui, by + 4 * ui, g.bag[i + 1], 0xffdf9e);
        }
    } else {
        int first = cursor / 5 * 5;
        for (int slot = 0; slot < 5; slot++) {
            int i = first + slot, by = y + (53 + slot * 38) * ui;
            gfx_rect(x + 12 * ui, by, 460 * ui, 35 * ui, i == cursor ? 0x425b59 : 0x30494f);
            frame(x + 12 * ui, by, 460 * ui, 35 * ui, i == cursor ? 0xffdb92 : 0x617a7b);
            char n[] = { '1' + slot, 0 };
            gfx_text(x + 19 * ui, by + 14 * ui, ui, 0xffdf9e, n);
            int made = recipes[i].result, ready = can_craft(i, target);
            cube(x + 46 * ui, by + 9 * ui, made);
            char line[96], t[12];
            scpy(line, made == STEW ? "MUSHROOM STEW - EAT IT NOW" : made > PICKAXE ? pickaxes[made - PICKAXE] : names[made]);
            if (g.survival && recipes[i].n > 1) { scat(line, " X "); scat(line, num(t, recipes[i].n)); }
            gfx_text(x + 66 * ui, by + 7 * ui, ui, 0xfff1d6, line);
            line[0] = 0;
            for (int k = 0; k < 2; k++) {
                int from = k ? recipes[i].b : recipes[i].a;
                if (k) scat(line, " + ");
                if (g.survival) { scat(line, num(t, k ? recipes[i].nb : recipes[i].na)); scat(line, " "); }
                scat(line, names[from]);
                if (g.survival) { scat(line, " (HAVE "); scat(line, num(t, g.bag[from])); scat(line, ")"); }
            }
            gfx_text(x + 66 * ui, by + 21 * ui, ui, 0xb5d9c9, line);
            int owned = g.survival && made > PICKAXE && made < STEW && (int)g.tier >= made - PICKAXE;
            gfx_text(x + 426 * ui, by + 14 * ui, ui, ready ? 0xffdf9e : 0x90aaa8, ready ? "READY" : owned ? "MADE" : "NEEDS");
        }
        gfx_text_center(cx, y + 254 * ui, ui, 0xb5d9c9, g.survival ? "USES BLOCKS FROM YOUR BAG. MAKE AS MANY AS YOU LIKE." :
            "COMBINES THE PAIR AT YOUR CROSSHAIR. USES BOTH BLOCKS.");
        char page[] = "RECIPES 1/5";
        page[8] += cursor / 5; page[10] = '0' + recipe_count() / 5;
        gfx_text_center(cx, y + 266 * ui, ui, 0xffdf9e, page);
    }
    gfx_text_center(cx, y + bh - 18 * ui, ui, 0xffdf9e, menu == 1 ?
        g.survival ? "MINE AND CRAFT TO FILL YOUR BAG" : "ALL MATERIALS ARE UNLIMITED" : "UP/DOWN CHOOSE  1-5/ENTER CRAFT  B NEXT FIVE  C/ESC CLOSE");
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
        u32 color = height < 0 ? 0x172b34 : blend(colors[item(block_at(bx, height, z))], 0x172b34, 100 - height * 2);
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
    scpy(position, "SEED "); scat(position, num(n, (int)g.seed));
    gfx_text_center(cx, y + 328 * ui, ui, 0xb5d9c9, position);
    gfx_text_center(cx, y + 341 * ui, ui, 0xffdf9e, "V OR ESC CLOSES - YOUR GARDEN IS PAUSED");
}
// Ten hearts and ten mushrooms; the spent ones go dark.
static void draw_health(int left, int right, int y) {
    static const char *shapes[2][6] = { { ".#.#.", "#####", "#####", ".###.", "..#..", "....." },
                                        { ".###.", "#####", "#####", "..#..", "..#..", "....." } };
    for (int kind = 0; kind < 2; kind++) for (int i = 0; i < MOST; i++) {
        u32 c = i >= (int)(kind ? g.food : g.health) ? 0x3d5258 : kind ? 0xe0a56a : 0xe8706a;
        int x = kind ? right - (i * 7 + 6) * ui : left + i * 7 * ui;
        for (int v = 0; v < 5; v++) for (int u = 0; u < 5; u++)
            if (shapes[kind][v][u] == '#') gfx_rect(x + u * ui, y + v * ui, ui, ui, c);
    }
}
static void draw(void) {
    Hit target = aim();
    draw_view(target);
    draw_chips();
    draw_tool();
    gfx_rect(10 * ui, 10 * ui, 112 * ui, 31 * ui, 0x243c43);
    gfx_text(17 * ui, 15 * ui, 2 * ui, 0xffedc0, "MINE");
    gfx_text(17 * ui, 32 * ui, ui, changed ? 0xe8c68c : 0xafd8c5, g.survival ? changed ? "UNSAVED WORLD" : "WORLD SAVED" :
             changed ? "UNSAVED GARDEN" : "GARDEN SAVED");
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
    int animal = aimed_animal();
    char label[48] = "";
    if (animal >= 0) { scpy(label, animal_names[g.animal[animal].kind]); scat(label, " - F TO STROKE"); }
    else if (target.type) scpy(label, lantern_link(target.x, target.y, target.z) ? "LANTERN LINK - T TO TRAVEL" :
        target.type == WATER ? "WATER - X SCOOPS IT UP" : door(target.type) ? "DOOR - F OPENS AND SHUTS" : names[item(target.type)]);
    if (label[0]) gfx_text_center(cx, cy + 13 * ui, ui, 0xfff5db, label);
    int sw = 77 * ui, sh = 42 * ui, bx = cx - sw * 5 / 2, by = H - 62 * ui;
    int first = (g.selected - 1) / 5 * 5 + 1;
    char bank[] = "MATERIALS 1/8   B NEXT FIVE";
    bank[10] = '1' + (g.selected - 1) / 5; bank[12] = '0' + (MATERIALS - 1) / 5;
    if (g.survival) {
        gfx_rect(bx, by - 27 * ui, sw * 5 - 2 * ui, 11 * ui, 0x243c43);
        draw_health(bx + 6 * ui, bx + sw * 5 - 8 * ui, by - 24 * ui);
        if (hurt_time > 0) for (int i = 0; i < 4; i++) {
            gfx_rect(i * 2 * ui, i * 2 * ui, W - i * 4 * ui, 2 * ui, 0xb8423e); gfx_rect(i * 2 * ui, H - (i + 1) * 2 * ui, W - i * 4 * ui, 2 * ui, 0xb8423e);
            gfx_rect(i * 2 * ui, i * 2 * ui, 2 * ui, H - i * 4 * ui, 0xb8423e); gfx_rect(W - (i + 1) * 2 * ui, i * 2 * ui, 2 * ui, H - i * 4 * ui, 0xb8423e);
        }
    }
    gfx_rect(bx, by - 16 * ui, sw * 5 - 2 * ui, 14 * ui, 0x243c43);
    gfx_text_center(cx, by - 13 * ui, ui, 0xffdf9e, bank);
    for (int slot = 0; slot < 5; slot++) {
        int i = first + slot, x = bx + slot * sw, mid = x + sw / 2;
        gfx_rect(x, by, sw - 2 * ui, sh, i == (int)g.selected ? 0x425b59 : 0x243c43);
        frame(x, by, sw - 2 * ui, sh, i == (int)g.selected ? 0xffdb92 : 0x617a7b);
        char n[] = { (char)('1' + slot), 0 };
        gfx_text(x + 4 * ui, by + 4 * ui, ui, 0xe5d8bd, n);
        cube(mid, by + 10 * ui, i);
        gfx_text_center(mid, by + 32 * ui, ui, g.survival && !g.bag[i] ? 0x90aaa8 : 0xfff1d6, names[i]);
        if (g.survival && g.bag[i]) number(x + 71 * ui, by + 4 * ui, g.bag[i], 0xffdf9e);
    }
    gfx_rect(0, H - 14 * ui, W, 14 * ui, 0x243c43);
    gfx_text_center(cx, H - 10 * ui, ui, 0xd7e1d4, "WASD WALK  SHIFT RUN  CTRL SNEAK  SPACE JUMP  X/E EDIT  F USE  I BLOCKS  C CRAFT  V MAP  T LINK");
    if (menu == 3) draw_map();
    else if (menu) draw_menu(target);
    if (notice[0]) {
        int w = gfx_text_width(notice, ui) + 16 * ui;
        gfx_rect(cx - w / 2, 16 * ui, w, 17 * ui, 0x243c43);
        gfx_text_center(cx, 21 * ui, ui, 0xffdf9e, notice);
    }
    if (help) {
        int bw = 300 * ui, bh = 314 * ui, x = cx - bw / 2, y = cy - bh / 2;
        gfx_rect(x + 3 * ui, y + 4 * ui, bw, bh, 0x172b34);
        gfx_rect(x, y, bw, bh, 0x243c43); frame(x, y, bw, bh, 0xd6b980);
        gfx_text_center(cx, y + 13 * ui, 5 * ui, 0xffdfa1, "MINE");
        gfx_text_center(cx, y + 56 * ui, ui, 0xb5d9c9, "YOUR OWN LITTLE SKY");
        const char *lines[] = {
            g.survival ? "Survival. You start with nothing at all." : "A floating garden. An endless bag of blocks.",
            g.survival ? "Fell a tree, then craft a stone pickaxe." : "No hurry. Make a place you would like to stay.",
            "W A S D     walk, hold SHIFT to sprint", "CTRL        sneak safely along ledges",
            "ARROWS      look around and up or down",
            "SPACE       jump, walk off an edge to drop", "X / E       remove / place the aimed-at block",
            "F           use doors, stroke animals, eat",
            "B / 1 - 5   next five blocks / choose one", "I           open the full block picker",
            "P           match the block you aim at",
            g.survival ? "C           craft from your bag" : "C           craft with two touching blocks",
            "V           map: your garden from above",
            "T           travel: lantern on copper",
            "N           skip to night, or to morning",
            "Z           toggle a closer 2x view",
            "M           sound off / on", "F5          save your garden",
            "Q / ESC     save and return to the title"
        };
        for (int i = 0; i < 19; i++) gfx_text(x + 14 * ui, y + (75 + i * 11) * ui, ui, i < 2 ? 0xadd0c3 : 0xf2e9d5, lines[i]);
        gfx_text_center(cx, y + 295 * ui, ui, 0xffdf9e, "ENTER TO PLAY    F1 SHOWS THESE CONTROLS");
    }
    gfx_show();
}

static int swimming(void) { return water(block_at(floori(g.x), floori(g.y - EYE_HEIGHT + 0.5f), floori(g.z))); }
static int on_ladder(void) {
    return ladder(block_at(floori(g.x), floori(g.y - EYE_HEIGHT + 0.1f), floori(g.z))) ||
           ladder(block_at(floori(g.x), floori(g.y - 0.5f), floori(g.z)));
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
    static int was_swimming;
    for (int i = 0; i < steps; i++) {
        int swim = swimming(), climb = on_ladder(), up = key_held(' '), blocked = 0;
        if (swim && !was_swimming && velocity_y < -4) sound_play(splash_sound);
        was_swimming = swim;
        float speed = length > 0 ? step * (swim ? pace * 0.6f : pace) / length : 0;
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
            } else blocked = 1;
        }
        // Space, or walking into it, climbs a ladder; Ctrl holds on; otherwise you slide down.
        // In water Space swims up, and out over a bank you are pushing against.
        float pull = 18;
        if (climb) { velocity_y = up || (blocked && forward > 0) ? 3 : sneak ? 0 : -2.5f; pull = 0; }
        else if (swim) {
            if (up && blocked) velocity_y = 5.5f;
            else velocity_y += ((up ? 3 : -1.5f) - velocity_y) * (step * 8 > 1 ? 1 : step * 8);
            pull = 0;
        }
        if (velocity_y <= 0 && !clear_at(g.x, g.y - 0.001f, g.z)) velocity_y = 0;
        else {
            velocity_y -= pull * step;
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
                // Speed tells the height fallen. Up to three blocks does no harm.
                float fell = velocity_y < 0 ? velocity_y * velocity_y / 36 : 0;
                velocity_y = 0;
                if (g.survival && fell > 3.4f) { hurt((int)(fell - 2.4f)); return; }
            }
        }
    }
    walk_phase += (float)m_sqrt((g.x - oldx) * (g.x - oldx) + (g.z - oldz) * (g.z - oldz)) * 5;
    if (walk_phase > 2 * PI) walk_phase -= 2 * PI;
    if (oldx != g.x || oldy != g.y || oldz != g.z || oldyaw != g.yaw || oldpitch != g.pitch) changed = redraw = 1;
}

// --------------------------------------------------------------- title screen
// Every world is a file named after its mode and seed, so those need no opening to list.
enum { WORLDS = 1000, LISTED = 6, SEED_DIGITS = 10 };
static struct { u32 seed, survival, saved; } worlds[WORLDS];
static int world_count;
static void world_path(u32 survival, u32 seed) {
    char n[12];
    scpy(save_path, survival ? "/home/mine/survival-" : "/home/mine/garden-"); scat(save_path, num(n, (int)seed));
}
// Past the word if s starts with it, or 0.
static const char *after(const char *s, const char *word) {
    while (*word) if (*s++ != *word++) return 0;
    return s;
}
static int read_seed(const char *s, u32 *seed) {
    if (!*s) return 0;
    for (*seed = 0; *s; s++) {
        if (*s < '0' || *s > '9' || *seed > (MOST_SEED - (u32)(*s - '0')) / 10) return 0;
        *seed = *seed * 10 + (u32)(*s - '0');
    }
    return 1;
}
// Fills worlds, the last played first.
static void find_worlds(void) {
    static char found[WORLDS][64];
    world_count = 0;
    for (int i = list_dir_abs("/home/mine", found, WORLDS); i--;) {
        const char *number = after(found[i], "survival-");
        u32 seed, survival = number != 0, head[9] = {0};    // as far as g.saved
        if (!number) number = after(found[i], "garden-");
        if (!number || !read_seed(number, &seed)) continue;
        world_path(survival, seed);
        FILE *f = fopen_(save_path, MODE_READ, 0);
        if (!f) continue;
        UINTN n = sizeof head;
        u32 saved = !ERR(f->Read(f, &n, head)) && n == sizeof head && head[0] == MAGIC ? head[8] : 0;
        f->Close(f);
        int at = world_count++;
        for (; at && worlds[at - 1].saved < saved; at--) worlds[at] = worlds[at - 1];
        worlds[at].seed = seed; worlds[at].survival = survival; worlds[at].saved = saved;
    }
}
static void delete_world(void) {
    FILE *f = fopen_(save_path, MODE_READ | MODE_WRITE, 0);
    message(f && !f->Delete(f) ? "WORLD DELETED" : "COULD NOT DELETE THAT WORLD");
}
static char *date_text(char *out, u32 t) {
    static const char *months[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    char n[12];
    int hour = t >> 6 & 31, minute = t & 63;
    if (!t) return scpy(out, "NO DATE"), out;
    scpy(out, num(n, t >> 11 & 31)); scat(out, " "); scat(out, months[((t >> 16 & 15) + 11) % 12]);
    scat(out, " "); scat(out, num(n, t >> 20));
    scat(out, hour < 10 ? " 0" : " "); scat(out, num(n, hour)); scat(out, minute < 10 ? ":0" : ":"); scat(out, num(n, minute));
    return out;
}
enum { TITLE, NEW_WORLD, LOAD_WORLD };
static int screen, pick, confirm;               // the title's page, the row chosen on it, a delete to confirm
static char typed[SEED_DIGITS + 1];
static void title_row(int y, int h, int on) {
    gfx_rect(W / 2 - 153 * ui, y, 306 * ui, h, on ? 0x425b59 : 0x30494f);
    frame(W / 2 - 153 * ui, y, 306 * ui, h, on ? 0xffdb92 : 0x617a7b);
}
static void draw_title(void) {
    int cx = W / 2, bw = 330 * ui, bh = 296 * ui, x = cx - bw / 2, y = H / 2 - bh / 2, left = cx - 143 * ui;
    draw_view((Hit){0});
    gfx_rect(x + 3 * ui, y + 4 * ui, bw, bh, 0x172b34);
    gfx_rect(x, y, bw, bh, 0x243c43); frame(x, y, bw, bh, 0xd6b980);
    gfx_text_center(cx, y + 13 * ui, 5 * ui, 0xffdfa1, "MINE");
    static const char *under[] = { "YOUR OWN LITTLE SKY", "NEW WORLD", "LOAD WORLD" };
    gfx_text_center(cx, y + 56 * ui, ui, 0xb5d9c9, under[screen]);
    const char *hint;
    if (screen == TITLE) {
        static const char *rows[] = { "NEW WORLD", "LOAD WORLD", "QUIT TO THE SHELL" };
        for (int i = 0; i < 3; i++) {
            title_row(y + (86 + i * 50) * ui, 40 * ui, i == pick);
            gfx_text_center(cx, y + (99 + i * 50) * ui, 2 * ui, i == 1 && !world_count ? 0x90aaa8 : 0xfff1d6, rows[i]);
        }
        hint = "UP/DOWN CHOOSE    ENTER OPENS    M SOUND";
    } else if (screen == NEW_WORLD) {
        static const char *modes[][3] = {
            { "GARDEN", "EVERY BLOCK, AS MANY AS YOU LIKE.", "BUILD WHATEVER YOU WANT. NOTHING CAN HURT YOU." },
            { "SURVIVAL", "START WITH NOTHING. MINE, CRAFT AND EAT.", "HEARTS, FOOD AND BETTER PICKAXES. NO MONSTERS." } };
        for (int i = 0; i < 2; i++) {
            int top = y + (76 + i * 62) * ui;
            title_row(top, 54 * ui, i == pick);
            gfx_text(left, top + 8 * ui, 2 * ui, 0xfff1d6, modes[i][0]);
            gfx_text(left, top + 28 * ui, ui, 0xb5d9c9, modes[i][1]);
            gfx_text(left, top + 40 * ui, ui, 0xb5d9c9, modes[i][2]);
        }
        int top = y + 204 * ui, at = left + 40 * ui;
        title_row(top, 38 * ui, 0);
        gfx_text(left, top + 9 * ui, ui, 0xffdf9e, "SEED");
        if (typed[0]) { gfx_text(at, top + 9 * ui, ui, 0xfff1d6, typed); at += gfx_text_width(typed, ui); }
        else gfx_text(at + 8 * ui, top + 9 * ui, ui, 0x90aaa8, "RANDOM");
        gfx_rect(at + 2 * ui, top + 7 * ui, ui, 11 * ui, 0xffdf9e);
        gfx_text(left, top + 23 * ui, ui, 0xb5d9c9, "TYPE A NUMBER. THE SAME SEED IS THE SAME WORLD.");
        gfx_text_center(cx, y + 256 * ui, ui, 0xffdf9e, "ENTER MAKES THIS WORLD");
        hint = "UP/DOWN MODE    0-9 SEED    ESC BACK";
    } else {
        int first = pick / LISTED * LISTED;
        for (int i = first; i < first + LISTED && i < world_count; i++) {
            int top = y + (76 + (i - first) * 28) * ui;
            char line[24], n[12];
            title_row(top, 24 * ui, i == pick);
            gfx_text(left, top + 9 * ui, ui, 0xffdf9e, worlds[i].survival ? "SURVIVAL" : "GARDEN");
            scpy(line, "SEED "); scat(line, num(n, (int)worlds[i].seed));
            gfx_text(left + 62 * ui, top + 9 * ui, ui, 0xfff1d6, line);
            date_text(line, worlds[i].saved);
            gfx_text(cx + 143 * ui - gfx_text_width(line, ui), top + 9 * ui, ui, 0xb5d9c9, line);
        }
        if (!world_count) gfx_text_center(cx, y + 140 * ui, ui, 0xfff1d6, "NO WORLDS YET. ESC, THEN NEW WORLD, MAKES ONE.");
        else {
            char line[32] = "WORLD ", n[12];
            scat(line, num(n, pick + 1)); scat(line, " OF "); scat(line, num(n, world_count));
            gfx_text_center(cx, y + 256 * ui, ui, confirm ? 0xffb080 : 0xffdf9e, confirm ? "DELETE THIS WORLD FOR GOOD? Y DELETES, N KEEPS IT" : line);
        }
        hint = "UP/DOWN CHOOSE   ENTER PLAYS   X DELETES   ESC BACK";
    }
    gfx_text_center(cx, y + 275 * ui, ui, 0xffdf9e, hint);
    if (notice[0]) {
        int w = gfx_text_width(notice, ui) + 16 * ui;
        gfx_rect(cx - w / 2, 16 * ui, w, 17 * ui, 0x243c43);
        gfx_text_center(cx, 21 * ui, ui, 0xffdf9e, notice);
    }
    gfx_show();
}
static void open_screen(int to) {
    screen = to; confirm = 0; typed[0] = 0;
    find_worlds();
    pick = to == TITLE && world_count ? 1 : 0;  // with worlds to go back to, Enter leads there
}
// A world nobody is in, seen from above, for the title to turn over.
static void backdrop(void) {
    make_world(0, (u32)rnd(MOST_SEED));
    g.y += 6; g.pitch = -0.3f; day = 0.15f; light_stale = 1;
}
// 1 once there is a world to play in g, 0 to leave.
static int title(void) {
    open_screen(TITLE);
    u64 last = time_us();
    for (;;) {
        u64 now = time_us();
        float dt = (now - last) / 1000000.0f;
        last = now;
        g.yaw += (dt > 0.15f ? 0.15f : dt) * 0.06f;
        if (g.yaw > PI) g.yaw -= 2 * PI;
        int k;
        while ((k = pollkey()) >= 0) {
            if (k >= 'A' && k <= 'Z') k += 'a' - 'A';
            int enter = k == '\r' || k == '\n' || k == ' ', rows = screen == TITLE ? 3 : screen == NEW_WORLD ? 2 : world_count;
            if (confirm) {
                confirm = 0;
                if (k == 'y') { delete_world(); open_screen(world_count > 1 ? LOAD_WORLD : TITLE); }
            }
            else if (is_mute(k)) message(sound_muted ? "SOUND OFF" : "SOUND ON");
            else if (k == K_UP && rows) pick = (pick + rows - 1) % rows;
            else if (k == K_DOWN && rows) pick = (pick + 1) % rows;
            else if (is_quit(k)) { if (screen == TITLE) return 0; open_screen(TITLE); }
            else if (screen == TITLE) {
                if (k == 'n' || (enter && pick == 0)) open_screen(NEW_WORLD);
                else if (k == 'l' || (enter && pick == 1)) open_screen(LOAD_WORLD);
                else if (enter) return 0;
            } else if (screen == NEW_WORLD) {
                int n = slen(typed);
                u32 seed;
                if (k >= '0' && k <= '9' && n < SEED_DIGITS) {
                    typed[n] = (char)k; typed[n + 1] = 0;
                    if (!read_seed(typed, &seed)) { typed[n] = 0; message("SEEDS GO UP TO 2147483647"); }
                } else if (k == '\b' && n) typed[n - 1] = 0;
                else if (enter) {
                    int chosen = read_seed(typed, &seed);
                    do {
                        if (!chosen) seed = (u32)rnd(MOST_SEED);
                        world_path((u32)pick, seed);
                    } while (!chosen && kind(save_path));
                    if (!kind(save_path)) { make_world((u32)pick, seed); return 1; }
                    message("YOU HAVE THAT WORLD ALREADY - LOAD WORLD OPENS IT");
                }
            } else if (world_count) {
                world_path(worlds[pick].survival, worlds[pick].seed);
                if (k == 'x' || k == K_DEL) confirm = 1;
                else if (enter) {
                    if (load_world()) return 1;
                    message("CANNOT READ THAT WORLD - IT WAS LEFT UNTOUCHED");
                    backdrop();
                }
            }
        }
        if (notice[0] && now >= notice_until) notice[0] = 0;
        draw_title();
        wait_frame(30);
    }
}

// Plays the world in g until it is left.
static void play(void) {
    help = 1; menu = zoom = 0; day = 0.15f; velocity_y = walk_phase = 0; swing_time = -1; notice[0] = 0;
    strikes = struck.type = 0; hunger = healing = hurt_time = sprouting = 0;
    memset(mood, 0, sizeof mood);
    light_stale = water_stale = redraw = 1;
    u64 last = time_us();
    int done = 0;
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
                else if (k == K_UP) cursor = (cursor + (menu == 1 ? MATERIALS - 6 : recipe_count() - 1)) % (menu == 1 ? MATERIALS - 1 : recipe_count());
                else if (k == K_DOWN) cursor = (cursor + (menu == 1 ? 5 : 1)) % (menu == 1 ? MATERIALS - 1 : recipe_count());
                else if (menu == 2 && k == 'b') cursor = (cursor + 5) % recipe_count();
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
                if (save_world() || !ask("SAVE FAILED", 0xffb080, "SPACE: KEEP PLAYING    Q: LEAVE WITHOUT SAVING")) done = 1;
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
            else if (k == 'i' || k == 'c') { menu = k == 'i' ? 1 : 2; cursor = menu == 1 ? (int)g.selected - 1 : g.survival ? GARDEN_RECIPES : 0; redraw = 1; jump = 0; }
            else if (k == 'p') {
                Hit h = aim();
                if (h.type == BEDROCK) message("BEDROCK IS THE PERMANENT WORLD BOUNDARY");
                else if (h.type) { g.selected = item(h.type); changed = redraw = 1; message("MATCHED THE BLOCK AT YOUR CROSSHAIR"); }
                else message("AIM AT A BLOCK WITHIN SEVEN PACES");
            }
            else if (k == 'b') {
                // In survival, on to the next row that holds anything.
                for (int row = 0, any = !g.survival; row < (MATERIALS - 1) / 5; row++) {
                    g.selected = 1 + (g.selected - 1 + 5) % (MATERIALS - 1);
                    for (int i = 0; i < 5; i++) any |= g.bag[(g.selected - 1) / 5 * 5 + 1 + i];
                    if (any) break;
                }
                changed = redraw = 1;
            }
            else if (k == 'f') use();
            else if (k >= '1' && k <= '5') { g.selected = (g.selected - 1) / 5 * 5 + k - '0'; changed = redraw = 1; }
            else if (k == 'x' || k == 'e') edit(k == 'e');
            else if (k == K_F5) save_world();
        }
        if (done) break;
        if (!help && !menu) {
            move_player(dt, jump);
            if (g.survival) live(dt);
            if (g.animals) move_animals(dt);
            static float flowing;
            if ((flowing += dt) > 0.2f) { flowing = 0; if (water_stale && flow()) changed = redraw = 1; }
            // The sky moves on even while you stand still; fireflies, animals and ripples, faster.
            int rate = fireflies() || sees_animals ? DAY_SECONDS * 10 : sees_water ? DAY_SECONDS * 4 : 300, step = (int)(day * rate);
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
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("mine: this screen has no pixel graphics\n"); return 1; }
    ui = H >= 700 && W >= 1100 ? 2 : 1;
    backdrop();
    while (title()) play();
    sound_stop(); gfx_end();
    return 0;
}
