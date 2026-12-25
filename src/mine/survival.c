// survival.c: hearts, food, using things and crafting. Part of src/bin/games/mine.c.

static float hunger, healing, hurt_time, sprouting, arriving, bumped;
static int night_told;          // whether tonight's visitors have been announced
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
    velocity_y = 0; g.health = g.hearts; if (g.food < 5) g.food = 5;
    visitors_leave(); arriving = -20;
    message("YOU WAKE UP BACK WHERE YOU STARTED, BAG AND ALL");
}
// One more silly visitor, on dark ground a little way off and about level with you.
static void arrive(void) {
    int i = ANIMALS;
    while (i < CRITTERS && critter(i)) i++;
    for (int tries = 0; i < CRITTERS && tries < 40; tries++) {
        float angle = rnd(628) * 0.01f, away = 9 + rnd(6);
        int x = floori(g.x + (float)m_sin(angle) * away), z = floori(g.z + (float)m_cos(angle) * away);
        for (int y = floori(g.y - EYE_HEIGHT) + 3, end = y - 7; y > end; y--) {
            int under = block_at(x, y - 1, z);
            if (!full(under) || !animal_fits(x + 0.5f, y, z + 0.5f) || water(block_at(x, y, z)) || bright(x + 0.5f, y, z + 0.5f)) continue;
            static const int plucks[] = { 6, 4, 3 };
            int kind = rnd(3);
            Critter *a = &visitor[i - ANIMALS];
            a->x = x + 0.5f; a->y = y; a->z = z + 0.5f; a->yaw = 0; a->kind = (u32)(GRUMPLE + kind);
            memset(&mood[i], 0, sizeof mood[i]);
            mood[i].pluck = plucks[kind];
            sound_play(calls[a->kind]); redraw = 1;
            if (!night_told) message("SILLY VISITORS! X BOPS THEM, LANTERNS KEEP THEM AWAY");
            night_told = 1; return;
        }
    }
}
// They come one at a time after dark, bump into you, and are gone by morning.
static void visits(float dt) {
    if (bumped > 0) bumped -= dt;
    if (daylight() > 0.5f) {
        if (visitors_within(100)) message("MORNING! THE VISITORS HAVE ALL GONE HOME");
        visitors_leave(); arriving = 0; night_told = 0; return;
    }
    if (daylight() < 0.2f && (arriving += dt) > 12) { arriving = 0; arrive(); }
    for (int i = ANIMALS; i < CRITTERS; i++) {
        Critter *a = critter(i);
        if (!a || mood[i].shy > 0 || bumped > 0) continue;
        float dx = a->x - g.x, dy = a->y - (g.y - EYE_HEIGHT), dz = a->z - g.z;
        if (dx * dx + dz * dz > 2.5f || absf(dy) > 1.2f) continue;
        mood[i].shy = 2.5f; bumped = 5;     // time to turn round, however many there are
        // A wool coat takes half of the bumps.
        if (g.coat && rnd(2)) { message("BOING! YOUR WOOL COAT TOOK THAT ONE"); sound_play(bop_sound); }
        else hurt(1);
        return;
    }
}
// X on a visitor. Each bop takes some of its pluck; with none left it goes home.
static void bop(int i) {
    int strength = 1 + (int)g.weapon;
    swing_time = 0; chips = 0xffe9a0; redraw = 1;
    if (mood[i].pluck <= strength) { go_home(i); return; }
    mood[i].pluck -= strength; mood[i].shy = 1.5f; mood[i].joy = 1;
    if (g.weapon == WAND) sparkles();
    sound_play(bop_sound);
}
static void open_chest(Hit h) {
    set_block(h.x, h.y, h.z, CHEST_OPEN);
    g.found++; changed = 1;
    int a = GOLD + rnd(5), b = GOLD + (a - GOLD + 1 + rnd(4)) % 5;
    char line[64] = "TREASURE! ";
    if (g.survival) {
        gain(a, 6); gain(b, 4);
        scat(line, "6 "); scat(line, names[a]); scat(line, ", 4 "); scat(line, names[b]);
        // Every third chest holds a heart as well.
        if (g.found % 3 == 0 && g.hearts < MOST_HEARTS) { g.hearts++; g.health = g.hearts; scat(line, " AND A NEW HEART"); }
    } else scat(line, names[a]);
    if (!g.survival) g.selected = (u32)a;
    message(chests_left() ? line : "THAT WAS THE LAST CHEST - YOU FOUND EVERY TREASURE!");
    sparkles(); sound_play(treasure_sound);
}
static void live(float dt) {
    if (hurt_time > 0) { hurt_time -= dt; redraw = 1; }
    if (g.creatures) visits(dt);
    if ((hunger += dt) > 50) {
        hunger = 0;
        if (g.food) { g.food--; changed = redraw = 1; }
        if (g.food == 2) message("YOU ARE GETTING HUNGRY - F EATS MUSHROOMS AND BLOOMS");
    }
    if ((healing += dt) > 6) {
        healing = 0;
        if (g.food >= 4 && g.health < g.hearts) { g.health++; changed = redraw = 1; }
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
// F: stroke an animal, treat a visitor, open a chest, open or shut a door, or eat.
static void use(void) {
    int i = aimed_animal();
    if (i >= ANIMALS) {
        if (!food_in((int)g.selected) || !g.bag[g.selected]) { message("IT LOOKS HUNGRY - MUSHROOMS AND BLOOMS ARE NICE"); return; }
        g.bag[g.selected]--; go_home(i); return;
    }
    if (i >= 0) {
        mood[i].joy = 1; redraw = 1;
        if (g.animal[i].kind == 0 && mood[i].bare <= 0) {
            mood[i].bare = 90; gain(WOOL, 2); changed = 1;
            message(g.survival ? "THE WOOLLY GAVE YOU 2 WOOL" : "THE WOOLLY LOVED THAT");
        } else message(g.animal[i].kind == 2 ? "THE MOSSBACK BLINKS SLOWLY AT YOU" : "THAT MADE A FRIEND");
        sound_play(calls[g.animal[i].kind]); return;
    }
    Hit h = aim();
    if (h.type == CHEST) { open_chest(h); return; }
    if (door(h.type)) {
        int y = door_foot(h);
        set_door(h.x, y, h.z, h.type == DOOR ? DOOR_SIDE : DOOR);
        if (!clear_at(g.x, g.y, g.z)) {
            set_door(h.x, y, h.z, h.type);
            message("YOU ARE STANDING IN THE DOORWAY"); return;
        }
        changed = redraw = 1; sound_play(door_sound); return;
    }
    if (!g.survival) { message("F OPENS DOORS AND CHESTS, AND STROKES ANIMALS"); return; }
    if (!food_in((int)g.selected) || !g.bag[g.selected]) { message("CHOOSE A MUSHROOM, GLOWCAP OR SUNBLOOM TO EAT"); return; }
    if (g.food >= MOST) { message("YOU ARE FULL"); return; }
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
// Whether you already have this tool, or a better one.
static int owned(int made) {
    return made == COAT ? (int)g.coat : made > WEAPON && made <= WEAPON + WAND ? (int)g.weapon >= made - WEAPON :
           made > PICKAXE && made < STEW && (int)g.tier >= made - PICKAXE;
}
static int can_craft(int recipe, Hit target) {
    if (!g.survival) return ingredient(target, recipe).type != AIR;
    int a = recipes[recipe].a, b = recipes[recipe].b;
    if (owned(recipes[recipe].result)) return 0;
    if (a == b) return g.bag[a] >= recipes[recipe].na + recipes[recipe].nb;
    return g.bag[a] >= recipes[recipe].na && g.bag[b] >= recipes[recipe].nb;
}
static void craft(int recipe) {
    if (g.survival) {
        int result = recipes[recipe].result;
        if (!can_craft(recipe, struck)) {
            message(owned(result) ? "YOU ALREADY HAVE ONE AS GOOD" : "YOUR BAG DOES NOT HOLD ENOUGH FOR THAT"); return;
        }
        if (result == STEW && g.food >= MOST) { message("YOU ARE FULL"); return; }
        if (result == TART && g.health >= g.hearts) { message("YOUR HEARTS ARE ALL FULL - SAVE IT FOR LATER"); return; }
        g.bag[recipes[recipe].a] -= recipes[recipe].na; g.bag[recipes[recipe].b] -= recipes[recipe].nb;
        changed = redraw = 1;
        if (result == STEW) { eat(6); message("A GOOD HOT STEW"); return; }
        if (result == TART) { g.health = g.hearts; eat(2); message("DELICIOUS! ALL YOUR HEARTS ARE BACK"); return; }
        if (result == COAT) { g.coat = 1; message("COSY! YOUR COAT TAKES HALF OF THE BUMPS"); }
        else if (result > WEAPON) {
            g.weapon = (u32)(result - WEAPON);
            message(g.weapon == WAND ? "A SPARKLE WAND - IT REACHES A LONG WAY" : "A SWORD - VISITORS GO HOME SOONER");
        }
        else if (result > PICKAXE) { g.tier = (u32)(result - PICKAXE); message("A BETTER PICKAXE - FEWER STRIKES, HARDER ORES"); }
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
