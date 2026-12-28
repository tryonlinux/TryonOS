// saves.c: loading and saving a world. Part of src/bin/games/mine.c.

// A save is everything in g before the blocks as it is, and then the blocks in runs of one
// kind. Each run is a byte, the kind, and if that has its top bit set, how many there are:
// seven bits a byte, the low ones first, with the top bit set on all but the last.
enum { CELLS = NX * NY * NZ };
#define HEAD ((UINTN)((u8 *)g.block - (u8 *)&g))
static UINTN pack(u8 *to) {
    const u8 *from = &g.block[0][0][0];
    u8 *start = to;
    for (u32 at = 0, n; at < CELLS; at += n) {
        for (n = 1; at + n < CELLS && from[at + n] == from[at]; n++);
        *to++ = (u8)(from[at] | (n > 1 ? 128 : 0));
        for (u32 left = n > 1 ? n : 0; left; left >>= 7) *to++ = (u8)((left & 127) | (left > 127 ? 128 : 0));
    }
    return (UINTN)(to - start);
}
// Stops once the world is whole: some firmware won't shorten a file, which leaves the end of
// an older, longer save after it.
static int unpack(const u8 *from, const u8 *end) {
    u32 at = 0;
    while (at < CELLS) {
        if (from == end) return 0;
        int type = *from & 127, more = *from++ & 128;
        u32 n = more ? 0 : 1;
        for (int shift = 0; more; shift += 7) {
            if (from == end || shift > 21) return 0;
            n |= (u32)(*from & 127) << shift; more = *from++ & 128;
        }
        if (type >= STATES || type == BEDROCK || n > CELLS - at) return 0;
        memset(&g.block[0][0][0] + at, type, n); at += n;
    }
    return 1;
}
// Whether everything but the blocks makes sense.
static int sound_state(void) {
    if (g.selected < MOSS || g.selected >= MATERIALS ||
        !(g.x >= RADIUS && g.x <= NX - RADIUS && g.y >= RADIUS && g.y <= NY - RADIUS &&
          g.z >= RADIUS && g.z <= NZ - RADIUS && g.yaw >= -PI && g.yaw <= PI && g.pitch >= -1.2f && g.pitch <= 1.2f)) return 0;
    if (g.seed > MOST_SEED || g.survival > 1 || g.tier > 4 || g.hearts < MOST || g.hearts > MOST_HEARTS ||
        g.creatures > 1 || g.weapon > WAND || g.coat > 1 || g.found > 99 || g.health < 1 || g.health > g.hearts || g.food > MOST ||
        g.animals > ANIMALS || g.start[0] >= NX || g.start[1] >= NZ || g.home[0] >= NX || g.home[1] >= NY || g.home[2] >= NZ) return 0;
    for (int i = 0; i < 64; i++) if (g.bag[i] > BAG_MOST) return 0;
    for (int c = 0; c < CRATES; c++) {
        if (g.crate[c].at > CELLS) return 0;
        for (int i = 0; i < 64; i++) if (g.crate[c].bag[i] > BAG_MOST) return 0;
    }
    for (u32 i = 0; i < g.animals; i++)
        if (g.animal[i].kind > 2 || !(g.animal[i].x >= 0 && g.animal[i].x <= NX && g.animal[i].y >= 0 && g.animal[i].y <= NY &&
            g.animal[i].z >= 0 && g.animal[i].z <= NZ && g.animal[i].yaw >= -4 && g.animal[i].yaw <= 4)) return 0;
    return 1;
}
// Version 2: a smaller world of nothing but islands over bedrock, and ten materials fewer.
typedef struct {
    u32 magic, version;
    float x, y, z, yaw, pitch;
    u32 selected, saved;
    u8 block[OLD_Y][OLD_Z][OLD_X];
    u32 seed, survival, tier, health, food, hearts, creatures, weapon, coat, found;
    u16 bag[64];
    Critter animal[16];
    u32 animals;
} Version2;
// Sets one down whole over new land, with its bedrock floor becoming a meadow.
static int from_version2(const Version2 *v) {
    enum { WAS_MATERIALS = 46, WAS_STATES = 58 };
    if (v->animals > 16 || v->selected >= WAS_MATERIALS || v->survival > 1 || v->seed > MOST_SEED ||
        !(v->x >= 0 && v->x <= OLD_X && v->y >= 0 && v->y <= OLD_Y && v->z >= 0 && v->z <= OLD_Z)) return 0;
    floating = 1; make_world(v->survival, v->seed); floating = 0;
    for (int y = 0; y < OLD_Y; y++) for (int z = 0; z < OLD_Z; z++) for (int x = 0; x < OLD_X; x++) {
        int type = v->block[y][z][x];
        if (type >= WAS_STATES || type == WAS_MATERIALS) return 0;
        if (type) set_block(x + OLD_AT, y + OLD_UP, z + OLD_AT, type > WAS_MATERIALS ? type - WAS_MATERIALS + BEDROCK : type);
    }
    g.x = v->x + OLD_AT; g.y = v->y + OLD_UP; g.z = v->z + OLD_AT; g.yaw = v->yaw; g.pitch = v->pitch;
    g.selected = v->selected; g.saved = v->saved; g.tier = v->tier; g.health = v->health; g.food = v->food;
    g.hearts = v->hearts; g.creatures = v->creatures; g.weapon = v->weapon; g.coat = v->coat; g.found = v->found;
    memcpy(g.bag, v->bag, sizeof v->bag);
    memcpy(g.animal, v->animal, sizeof v->animal);
    for (g.animals = 0; g.animals < v->animals; g.animals++) {
        g.animal[g.animals].x += OLD_AT; g.animal[g.animals].y += OLD_UP; g.animal[g.animals].z += OLD_AT;
    }
    add_animals();
    return 1;
}
// Refuse unreadable or incompatible saves instead of silently replacing someone's world.
static int load_world(void) {
    UINTN len = 0;
    u8 *data = (u8 *)read_file(save_path, &len);
    u32 version = 0;
    if (data && len >= 8 && ((u32 *)data)[0] == MAGIC) version = ((u32 *)data)[1];
    int ok = 0;
    if (version == SAVE_VERSION && len > HEAD) { memcpy(&g, data, HEAD); ok = unpack(data + HEAD, data + len); }
    else if (version == 2 && len == sizeof(Version2)) ok = from_version2((const Version2 *)data);
    if (data) free(data);
    changed = version == 2;
    return ok && sound_state();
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
    // Even with no two blocks alike it would fit where water and light queue their cells.
    u8 *packed = (u8 *)queue;
    memcpy(packed, &g, HEAD);
    if (!write_file(save_path, packed, HEAD + pack(packed + HEAD))) { message("SAVE FAILED - CHECK FREE SPACE OR WRITE PROTECTION"); return 0; }
    changed = 0; message(g.survival ? "WORLD SAVED" : "GARDEN SAVED"); return 1;
}
