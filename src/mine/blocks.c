// blocks.c: the materials, the world and everything about one block, running water and light. Part of src/bin/games/mine.c.

enum { NX = 256, NY = 64, NZ = 256, MAGIC = 0x454e494d /* "MINE" */, SAVE_VERSION = 3, ANIMALS = 32, CRATES = 32, MOST = 10, MOST_HEARTS = 15, BAG_MOST = 999 };
// Existing material numbers stay fixed: saved worlds store these byte values directly.
enum { AIR, MOSS, STONE, TIMBER, CLAY, LAMP, EARTH, LEAVES, SAND, SNOW, BRICK,
       SLATE, MARBLE, COBBLE, BASALT, SANDSTONE, COPPER, IRON, BRASS, CRYSTAL,
       BLUE_TILE, WHITE_TILE, RED_TILE, PLASTER, CORK, CARVED,
       BLOOM, GRASS, MUSHROOM, FERN, SLAB,
       COPPER_ORE, IRON_ORE, CRYSTAL_ORE, GLOWCAP, GLASS,
       DOOR, LADDER, FENCE, WATER, WOOL,
       GOLD, RUBY, JADE, STARSTONE, RAINBOW,        // in survival, only from treasure chests
       BED, CRATE, SEEDS, WHEAT, PUMPKIN,           // home and farm
       BREAD, PIE, CAKE, CACTUS, BERRIES,
       MATERIALS, BEDROCK = MATERIALS,
       // Forms the pieces above take in the world, never chosen directly. A door lies along
       // the low z or low x side of its cell, and opening it swaps the two. A ladder hangs
       // on the block at low z, high z, low x or high x. Water runs 4 cells out, then falls.
       DOOR_SIDE, LADDER_S, LADDER_W, LADDER_E, FLOW1, FLOW2, FLOW3, FLOW4, FALL,
       CHEST, CHEST_OPEN,
       // Seeds grow through two stages into wheat, on earth that turns to soil under them. A
       // cake goes in three helpings, and a picked bush grows its berries back. A bed's foot
       // is a BED; these are its head and foot by which way the head lies: +z, +x, -z, -x.
       SPROUT, STALKS, SOIL, CAKE2, CAKE3, BUSH, BED_X, BED_BACK_Z, BED_BACK_X,
       HEAD_Z, HEAD_X, HEAD_BACK_Z, HEAD_BACK_X, STATES };
#define PI 3.14159265f
#define REACH 7.0f
#define RADIUS 0.22f
#define EYE_HEIGHT 1.4f
#define MOST_SEED 2147483647u

typedef struct { float x, y, z, yaw; u32 kind; } Critter;       // y is at the feet
// Exactly what a save holds. Coordinates are the eyes. Falling velocity is deliberately
// not persisted.
static struct {
    u32 magic, version;
    float x, y, z, yaw, pitch;
    u32 selected;
    u32 saved;                                  // when, as packed by clock_now
    u32 seed;
    u32 survival, tier, health, food;           // a garden ignores all of these, and the bag
    u32 hearts, creatures, weapon, coat;        // most health, whether visitors come at night, what you made
    u32 found;                                  // treasure chests opened
    u32 start[2];                               // the column you begin in
    u32 home[3];                                // the bed you wake in, or all 0
    u16 bag[64];
    Critter animal[ANIMALS];
    u32 animals;
    struct { u32 at; u16 bag[64]; } crate[CRATES];  // storage chests: 1 + the cell, or 0, and what is inside
    u8 block[NY][NZ][NX];                       // last: a save packs it
} g;
static char save_path[48];
// What a ray met. On the way it may have entered water: how far off (1e20: none), and whether by its surface.
typedef struct { int x, y, z, nx, ny, nz, type; float t, wet; int wet_top; } Hit;
static int W, H, ui, help = 1, changed, redraw = 1;
static u32 *pic;
static char notice[80];
static u64 notice_until;
static float velocity_y;
static float walk_phase;
static float swing_time = -1;
static u32 chips;               // colour of what the last strike broke off, or 0
static int menu, cursor, zoom;  // menu: 1 blocks, 2 recipes, 3 map, 4 a storage box
enum { PICK_ROW = 7 };          // blocks across the grid of all of them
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
static const short bop_sound[] = { 520, 30, 780, 45, 0, 0 };
static const short giggle_sound[] = { 880, 45, 1100, 45, 880, 45, 1320, 45, 1760, 90, 0, 0 };
static const short treasure_sound[] = { 523, 80, 659, 80, 784, 80, 1047, 120, 784, 80, 1047, 220, 0, 0 };
static const short sleep_sound[] = { 392, 200, 330, 200, 262, 320, 330, 120, 392, 120, 523, 260, 0, 0 };
static const short calls[6][8] = {
    { 330, 90, 290, 120, 0, 0 }, { 1180, 35, 1480, 45, 1320, 35, 0, 0 }, { 180, 110, 220, 90, 0, 0 },
    { 240, 70, 300, 70, 240, 90, 0, 0 }, { 420, 40, 620, 60, 0, 0 }, { 700, 50, 900, 50, 300, 90, 0, 0 }
};
// In a garden, two touching blocks make one. In survival, the amounts come out of the bag.
// The page before those is for the home and the kitchen. The last two pages are only for
// survival, and shown first there: pickaxes and weapons, by tier, a coat, and
// food that is eaten at once.
enum { PICKAXE = 100, STEW = 110, WEAPON = 120, WAND = 3, COAT = WEAPON + WAND + 1, TART };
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
    { WOOL,3, TIMBER,3, BED,1 }, { TIMBER,4, CARVED,1, CRATE,1 },
    { WHEAT,2, WHEAT,1, BREAD,1 }, { PUMPKIN,1, WHEAT,1, PIE,1 }, { WHEAT,2, BERRIES,2, CAKE,1 },
    { STONE,3, TIMBER,2, PICKAXE + 1,1 }, { COPPER,3, TIMBER,2, PICKAXE + 2,1 },
    { IRON,3, TIMBER,2, PICKAXE + 3,1 }, { CRYSTAL,3, TIMBER,2, PICKAXE + 4,1 },
    { MUSHROOM,1, BLOOM,1, STEW,1 },
    { TIMBER,3, LEAVES,1, WEAPON + 1,1 }, { COPPER,3, TIMBER,1, WEAPON + 2,1 }, { CRYSTAL,2, COPPER,1, WEAPON + WAND,1 },
    { WOOL,4, GRASS,1, COAT,1 }, { BLOOM,2, GRASS,1, TART,1 }
};
enum { ALL_RECIPES = sizeof recipes / sizeof recipes[0], GARDEN_RECIPES = ALL_RECIPES - 10 };
static const char *pickaxes[] = { "WOODEN PICKAXE", "STONE PICKAXE", "COPPER PICKAXE", "IRON PICKAXE", "CRYSTAL PICKAXE" };
static const char *weapons[] = { "", "WOODEN SWORD", "COPPER SWORD", "SPARKLE WAND" };
static const u32 colors[MATERIALS + 1] = {
    0, 0x83b96a, 0xa5b3b8, 0xc69c68, 0xd8846c, 0xffd585, 0x93745d, 0x4e9880,
    0xe5cf8d, 0xf1f7fa, 0xba6555, 0x697a96, 0xe0d9d1, 0x929c8a, 0x515969,
    0xd5b17c, 0xc88158, 0xc2ccd0, 0xd8b555, 0xa19ee6, 0x598fbf, 0xe7ece1,
    0xbe786c, 0xf0d9b6, 0xb99968, 0x9c714e,
    0xf6bc65, 0x78b66d, 0xd88c78, 0x5da78c, 0xa5b3b8,
    0xbb8c72, 0xc9b9a0, 0x9a93d0, 0x7fe0d0, 0xcfe9ee,
    0xa87850, 0xc29a62, 0xb58c5c, 0x4a9cc4, 0xf3ece0,
    0xffcf4a, 0xe8486a, 0x3fc98a, 0xbfe4ff, 0xff9ad5,
    0xd9534f, 0xb07a45, 0xb9c36a, 0xe3bf57, 0xe88a35,
    0xc98a4b, 0xd9924a, 0xfbeee0, 0x4f9a56, 0xc9405f, 0x56616b
};
static const char *names[MATERIALS + 1] = {
    "AIR", "MOSS", "STONE", "TIMBER", "CLAY", "LANTERN", "EARTH", "LEAVES",
    "SAND", "SNOW", "BRICK", "SLATE", "MARBLE", "COBBLE", "BASALT", "SANDSTONE",
    "COPPER", "IRON", "BRASS", "CRYSTAL", "BLUE TILE", "WHITE TILE", "RED TILE",
    "PLASTER", "CORK", "CARVED WOOD", "SUNBLOOM", "GRASS TUFT", "MUSHROOM", "FERN", "STONE SLAB",
    "COPPER ORE", "IRON ORE", "CRYSTAL ORE", "GLOWCAP", "GLASS",
    "DOOR", "LADDER", "FENCE", "WATER", "WOOL",
    "GOLD", "RUBY", "JADE", "STARSTONE", "RAINBOW",
    "BED", "STORAGE BOX", "SEEDS", "WHEAT", "PUMPKIN",
    "BREAD", "PUMPKIN PIE", "CAKE", "CACTUS", "BERRIES", "BEDROCK"
};

static int inside(int x, int y, int z) { return x >= 0 && x < NX && y >= 0 && y < NY && z >= 0 && z < NZ; }
static int block_at(int x, int y, int z) {
    if (inside(x, y, z)) return g.block[y][z][x];
    // The shell sits outside the editable grid, preserving even old edge builds.
    if (x >= -1 && x <= NX && z >= -1 && z <= NZ && y >= -1 && y < NY) return BEDROCK;
    return AIR;
}
// How much light has to be worked out again: none, a box of columns around what changed, or all.
enum { LIT, PATCH, ALL };
static int light_stale = ALL, patch_x0, patch_x1, patch_z0, patch_z1;
// Water is only worked out near what changed: a box that grows a cell a step while anything still runs.
static int water_stale, wet_x0, wet_x1, wet_z0, wet_z1;
static void disturb(int x, int z) {
    if (!water_stale) { wet_x0 = wet_x1 = x; wet_z0 = wet_z1 = z; water_stale = 1; }
    if (x < wet_x0) wet_x0 = x;
    if (x > wet_x1) wet_x1 = x;
    if (z < wet_z0) wet_z0 = z;
    if (z > wet_z1) wet_z1 = z;
}
static void set_block(int x, int y, int z, int type) {
    if (!inside(x, y, z)) return;
    g.block[y][z][x] = (u8)type;
    disturb(x, z);
    if (light_stale == ALL) return;
    if (light_stale == LIT) { patch_x0 = patch_x1 = x; patch_z0 = patch_z1 = z; light_stale = PATCH; }
    if (x < patch_x0) patch_x0 = x;
    if (x > patch_x1) patch_x1 = x;
    if (z < patch_z0) patch_z0 = z;
    if (z > patch_z1) patch_z1 = z;
}
static int crop(int type) { return type == SEEDS || type == SPROUT || type == STALKS || type == WHEAT; }
static int plant(int type) {    // drawn as two crossed pictures, and walked through
    return (type >= BLOOM && type <= FERN) || type == GLOWCAP || crop(type) || type == BREAD || type == PIE || type == BERRIES || type == BUSH;
}
static int cake(int type) { return type == CAKE || type == CAKE2 || type == CAKE3; }
// Which way a bed's head lies, 0 to 3, or -1 if it is no bed. Its head half is 4 to 7.
static int bed_part(int type) { return type == BED ? 0 : type >= BED_X && type <= HEAD_BACK_X ? type - BED_X + 1 : -1; }
static int low(int type) { return type == SLAB || cake(type) || bed_part(type) >= 0; }      // something on the floor of its cell
static int water(int type) { return type == WATER || (type >= FLOW1 && type <= FALL); }
static int door(int type) { return type == DOOR || type == DOOR_SIDE; }
static int ladder(int type) { return type == LADDER || (type >= LADDER_S && type <= LADDER_E); }
static int thin(int type) { return type == FENCE || door(type) || ladder(type); }
static int glows(int type) { return type == LAMP || type == STARSTONE; }
static int full(int type) { return type && !plant(type) && !water(type) && !thin(type) && !low(type); }
// The material a block is made of, whichever form it has in the world.
static int item(int type) { return water(type) ? WATER : door(type) ? DOOR : ladder(type) ? LADDER : type == CHEST || type == CHEST_OPEN ? TIMBER :
    type == SPROUT || type == STALKS ? SEEDS : type == SOIL ? EARTH : type == BUSH ? BERRIES : cake(type) ? CAKE : bed_part(type) >= 0 ? BED : type; }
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
static float sparkling;                      // how many seconds the sparkles have left to fly
static void sparkles(void) { sparks_add(W / 2, H / 2, 60, 4 * ui, 0); sparkling = 1.4f; redraw = 1; }
typedef struct { float a[3], b[3]; } Box;    // two corners, within a cell or an animal
// The boxes a block fills. To a walker a fence has solid sides and is too tall to jump.
static int boxes(int type, int x, int y, int z, int walker, Box *box) {
    static const int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
    Box whole = { {0, 0, 0}, {1, 1, 1} };
    int n = 1;
    if (type == SLAB || bed_part(type) >= 0) whole.b[1] = 0.5f;
    else if (cake(type)) {
        whole.a[0] = 0.0625f + (type == CAKE ? 0 : type == CAKE2 ? 0.1875f : 0.375f);    // the middle stays, to aim at
        whole.b[0] = whole.b[2] = 0.9375f; whole.a[2] = 0.0625f; whole.b[1] = 0.4375f;
    }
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
    int n = 0, x0 = wet_x0 > 2 ? wet_x0 - 2 : 0, x1 = wet_x1 < NX - 3 ? wet_x1 + 2 : NX - 1;
    int z0 = wet_z0 > 2 ? wet_z0 - 2 : 0, z1 = wet_z1 < NZ - 3 ? wet_z1 + 2 : NZ - 1;
    water_stale = 0;
    for (int y = 0; y < NY; y++) for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
        if (!water(g.block[y][z][x])) continue;
        for (int d = 0; d < 6; d++) {
            int cx = x + dirs[d][0], cy = y + dirs[d][1], cz = z + dirs[d][2];
            if (!inside(cx, cy, cz)) continue;
            int now = g.block[cy][cz][cx];
            if (now && (now < FLOW1 || now > FALL)) continue;
            int next = flow_into(cx, cy, cz);
            if (next != now && n < NX * NY * NZ) queue[n++] = (u32)((cy * NZ + cz) * NX + cx) * 256 + next;
        }
    }
    for (int i = 0; i < n; i++) {
        int at = (int)(queue[i] / 256);
        g.block[at / (NX * NZ)][at / NX % NZ][at % NX] = (u8)queue[i];
        disturb(at % NX, at / NX % NZ);
    }
    return n;
}

// --------------------------------------------------------------- light
// Daylight in the high four bits, lantern light in the low four, both 0..15. Worked out
// from the blocks whenever they change and never saved. Each spread visits a cell once.
static u8 light[NY][NZ][NX];
static int queued;
static int lets_light(int type) { return !full(type) || type == GLASS || type == LEAVES; }
static void light_from(int x, int y, int z) { if (queued < NX * NY * NZ) queue[queued++] = (u32)((y * NZ + z) * NX + x); }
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
// The cells just outside a box, whose light shines back into it.
static void light_edge(int x0, int x1, int z0, int z1) {
    for (int y = 0; y < NY; y++) {
        for (int x = x0; x <= x1; x++) { if (z0) light_from(x, y, z0 - 1); if (z1 < NZ - 1) light_from(x, y, z1 + 1); }
        for (int z = z0; z <= z1; z++) { if (x0) light_from(x0 - 1, y, z); if (x1 < NX - 1) light_from(x1 + 1, y, z); }
    }
}
static void relight(void) {
    static u8 open[NZ][NX];     // the lowest cell in each column that sees the sky (NY: none)
    // Light carries 15 cells, so further than that from a change it stays as it was.
    int x0 = 0, x1 = NX - 1, z0 = 0, z1 = NZ - 1;
    if (light_stale == PATCH) {
        x0 = patch_x0 > 16 ? patch_x0 - 16 : 0; x1 = patch_x1 < NX - 17 ? patch_x1 + 16 : NX - 1;
        z0 = patch_z0 > 16 ? patch_z0 - 16 : 0; z1 = patch_z1 < NZ - 17 ? patch_z1 + 16 : NZ - 1;
    }
    for (int y = 0; y < NY; y++) for (int z = z0; z <= z1; z++) memset(&light[y][z][x0], 0, (UINTN)(x1 - x0 + 1));
    for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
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
    for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
        int to = open[z][x] + 1;
        if (x && open[z][x - 1] > to) to = open[z][x - 1];
        if (x < NX - 1 && open[z][x + 1] > to) to = open[z][x + 1];
        if (z && open[z - 1][x] > to) to = open[z - 1][x];
        if (z < NZ - 1 && open[z + 1][x] > to) to = open[z + 1][x];
        for (int y = open[z][x]; y < to && y < NY; y++) light_from(x, y, z);
    }
    light_edge(x0, x1, z0, z1);
    spread(4);
    for (int source = LAMP; source; source = source == LAMP ? GLOWCAP : 0) {
        int level = source == LAMP ? 14 : 9;
        if (source == LAMP) light_edge(x0, x1, z0, z1);
        for (int y = 0; y < NY; y++) for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++)
            if ((source == LAMP ? glows(g.block[y][z][x]) : g.block[y][z][x] == source) && (light[y][z][x] & 15) < level) {
                light[y][z][x] = (u8)((light[y][z][x] & 0xf0) | level);
                light_from(x, y, z);
            }
        spread(0);
    }
    light_stale = LIT;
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
