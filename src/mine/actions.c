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
        if (g.block[y][z][x] != LAMP || !lantern_link(x, y, z)) continue;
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
    int hard = type == MOSS || type == EARTH || type == SAND || type == SNOW || type == LEAVES || type == WOOL || type == SOIL || plant(type) || cake(type) ? 1 :
               type == CRATE || type == PUMPKIN || type == CACTUS || bed_part(type) >= 0 || type == TIMBER || type == CORK || type == CARVED || type == PLASTER || type == GLASS || type == CLAY || type == LAMP || thin(type) || type == CHEST_OPEN ? 2 :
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
// The way you face, as a bed's head would lie: 0 to 3 for +z, +x, -z and -x.
static const int ways[4][2] = { {0,1}, {1,0}, {0,-1}, {-1,0} };
static int facing(void) {
    float s = (float)m_sin(g.yaw), c = (float)m_cos(g.yaw);
    return absf(c) >= absf(s) ? c > 0 ? 0 : 2 : s > 0 ? 1 : 3;
}
// The other half of the bed at h, in h; its type is AIR if that half is missing.
static Hit bed_other(Hit h) {
    int part = bed_part(h.type), step = part < 4 ? 1 : -1;
    h.x += ways[part & 3][0] * step; h.z += ways[part & 3][1] * step;
    h.type = block_at(h.x, h.y, h.z);
    if (bed_part(h.type) != (part ^ 4)) h.type = AIR;
    return h;
}
// The storage box at h: which of g.crate it is. A new one gets the first that is free; -1 if none is.
static int crate_at(Hit h) {
    u32 at = (u32)((h.y * NZ + h.z) * NX + h.x) + 1;
    int free = -1;
    for (int i = CRATES; i--;) {
        if (g.crate[i].at == at) return i;
        if (!g.crate[i].at) free = i;
    }
    if (free >= 0) g.crate[free].at = at;
    return free;
}
// All of one kind from one bag to another, as far as it fits. 1 if none is left behind.
static int move_all(u16 *from, u16 *to, int type) {
    int n = from[type] < BAG_MOST - to[type] ? from[type] : BAG_MOST - to[type];
    from[type] = (u16)(from[type] - n); to[type] = (u16)(to[type] + n);
    return !from[type];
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
    if (g.survival && h.type == CRATE) {    // what is inside comes with it, or it stays
        int box = crate_at(h), empty = 1;
        for (int i = 1; box >= 0 && i < MATERIALS; i++) empty &= move_all(g.crate[box].bag, g.bag, i);
        changed = 1;
        if (!empty) { message("YOUR BAG CANNOT HOLD ALL THAT IS INSIDE"); return; }
        if (box >= 0) g.crate[box].at = 0;
    }
    if (bed_part(h.type) >= 0) {
        Hit other = bed_other(h);
        if (other.type) set_block(other.x, other.y, other.z, AIR);
    }
    if (door(h.type)) set_door(h.x, door_foot(h), h.z, AIR);     // whichever half was struck
    else set_block(h.x, h.y, h.z, AIR);
    if (h.type != CAKE2 && h.type != CAKE3) gain(item(h.type), 1);
    // Tufts hide seeds now and then, and ripe wheat always gives some back.
    if (h.type == WHEAT) gain(SEEDS, 1 + rnd(2));
    else if (h.type == GRASS && rnd(3) == 0) {
        gain(SEEDS, 1);
        if (g.bag[SEEDS] == 1) message("YOU FOUND SEEDS - PLANT THEM NEAR WATER");
    }
    changed = 1;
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
    if (type == BERRIES && g.survival) type = BUSH;         // a bush has to grow its berries
    if (!inside(h.x, h.y, h.z)) { message("THAT IS THE EDGE OF YOUR WORLD"); return; }
    if (!open_cell(h.x, h.y, h.z)) { message("MINE THAT SPACE CLEAR BEFORE PLACING"); return; }
    int under = block_at(h.x, h.y - 1, h.z);
    if (type == SEEDS && under != MOSS && under != EARTH && under != SOIL) { message("SEEDS GROW ON MOSS OR EARTH"); return; }
    // Doors and beds have a second half: above, or further the way you face.
    int second = AIR, x = h.x, y = h.y, z = h.z;
    if (door(type)) { second = type; y++; }
    if (type == BED) {
        int way = facing();
        type = way ? BED_X + way - 1 : BED; second = HEAD_Z + way;
        x += ways[way][0]; z += ways[way][1];
    }
    if (second && !open_cell(x, y, z)) {
        message(door(type) ? "A DOOR NEEDS A SPACE TWO BLOCKS HIGH" : "A BED NEEDS A SPACE TWO BLOCKS LONG"); return;
    }
    int was = block_at(h.x, h.y, h.z), beyond = block_at(x, y, z);
    set_block(h.x, h.y, h.z, type);
    if (second) set_block(x, y, z, second);
    if (!clear_at(g.x, g.y, g.z)) {
        if (second) set_block(x, y, z, beyond);
        set_block(h.x, h.y, h.z, was);
        message("STEP BACK A LITTLE BEFORE PLACING"); return;
    }
    if (g.survival && type == CRATE && crate_at(h) < 0) {
        set_block(h.x, h.y, h.z, was);
        message("YOU HAVE 32 STORAGE BOXES ALREADY"); return;
    }
    if (type == SEEDS) set_block(h.x, h.y - 1, h.z, SOIL);
    if (g.survival) g.bag[g.selected]--;
    changed = redraw = 1;
    sound_play(type == WATER ? splash_sound : place_sound);
}
static void edit(int place) { if (place) place_block(aim()); else mine_block(aim()); }
