// survival.c: hearts, food, using things and crafting. Part of src/bin/games/mine.c.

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
