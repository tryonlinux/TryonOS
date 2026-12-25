// actions.c: travelling, mining and placing. Part of src/bin/games/mine.c.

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
               type == TIMBER || type == CORK || type == CARVED || type == PLASTER || type == GLASS || type == CLAY || type == LAMP || thin(type) || type == CHEST_OPEN ? 2 :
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
    if (h.type == CHEST) { message("A TREASURE CHEST - PRESS F TO OPEN IT"); return; }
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
