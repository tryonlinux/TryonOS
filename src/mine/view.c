// view.c: drawing the world. Part of src/bin/games/mine.c.

// Corners gather shade: darker towards any edge of a face that meets another block.
static int solid_at(int x, int y, int z) {
    int type = block_at(x, y, z);
    return full(type) && type != GLASS && !glows(type);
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
// What the home and farm blocks look like at u, v of a face; dark adds to its shade.
static u32 home_pixel(Hit h, int u, int v, int *dark) {
    u32 c = colors[item(h.type)];
    int part = bed_part(h.type), top = h.ny > 0;
    if (part >= 0) {
        int way = part & 3, along = way == 0 ? v : way == 1 ? u : way == 2 ? 15 - v : 15 - u, across = way & 1 ? v : u;
        if (h.ny < 0 || (!top && v < 4)) c = colors[TIMBER];
        else if (!top) c = part > 3 && v > 5 ? 0xf3ece0 : c;
        else if (part > 3 && along > 7) { c = across > 1 && across < 14 && along < 15 ? 0xffffff : 0xdcd2c4; *dark /= 3; }
        else if (part > 3 && along > 4) c = 0xf3ece0;
        else if (along % 6 == 2) c = 0xf2b8a0;
    } else if (cake(h.type)) {
        if (top) c = (u * 5 + v * 3) % 17 == 0 ? colors[BERRIES] : c;
        else if (h.nx < 0 && h.type != CAKE) c = v == 3 ? colors[BERRIES] : v > 5 ? c : 0xe9b96e;     // where a slice came out
        else c = v > 4 || (v > 2 && u % 4 < 2) ? c : 0xe9b96e;
        *dark /= 2;
    } else if (h.type == CRATE) {
        int rim = u < 2 || u > 13 || v < 2 || v > 13;
        if (rim) { c = 0x8a5c33; if ((u < 3 || u > 12) && (v < 3 || v > 12)) c = 0xb9c4c8; }
        else if (v % 4 == 1) *dark += 50;
        if (!h.ny && u > 6 && u < 9 && v > 6 && v < 11) { c = 0xffdf8a; *dark = 0; }
    } else if (h.type == PUMPKIN) {
        if (top && u > 5 && u < 10 && v > 5 && v < 10) c = 0x6f8f45;
        else if (u % 5 == 0) *dark += 60;
    } else if (h.type == CACTUS) {
        if (h.ny) c = u > 2 && u < 13 && v > 2 && v < 13 ? 0x7dbf78 : c;
        else if (u % 4 == 0) *dark += 60;
        else if (u % 4 == 2 && (v + u) % 5 == 0) c = 0xe8f0c0;
    } else if (h.type == SOIL && top) { c = 0x6e4f38; if (v % 4 == 0) *dark += 70; }
    return c;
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
    if (h.type == GOLD) {
        c = blend(c, 0xfff6c8, (15 - u) * 7);
        if (u == 0 || v == 0 || u == 15 || v == 15) dark += 60;
    }
    if (h.type == RUBY || h.type == JADE) {      // a cut stone: four slopes to a flat middle
        int du = absf(u - 7.5f), dv = absf(v - 7.5f);
        c = blend(c, 0xffffff, du < 4 && dv < 4 ? 70 : v > 7 && dv > du ? 110 : u < 8 && du > dv ? 50 : 0);
    }
    if (h.type == RAINBOW) { c = gfx_bright[(v / 2 + (h.ny ? u / 2 : 0)) & 7]; dark = noise % 8; }
    if ((h.type >= BED && h.type < BEDROCK) || h.type > CHEST_OPEN) c = home_pixel(h, u, v, &dark);
    if (h.type == CHEST || h.type == CHEST_OPEN) {
        int lid = h.type == CHEST_OPEN && h.ny > 0 && u > 1 && u < 14 && v > 1 && v < 14;
        if (u % 4 == 0) dark += 35;
        if (u < 2 || u > 13 || v == 9 || v == 10 || v == 0) c = 0xf2c14e;
        if (!h.ny && h.type == CHEST && u > 5 && u < 10 && v > 5 && v < 10) { c = 0xfff0a8; dark = 0; }
        if (lid) { c = 0x2c2436; dark = 0; }
    }
    if (h.type == STARSTONE) {
        int du = absf(u - 7.5f), dv = absf(v - 7.5f);
        c = du + dv < 4 || (du < 1 && dv < 6) || (dv < 1 && du < 6) ? 0xfffbe0 : noise % 11 == 0 ? 0xffffff : 0x7fa8e8;
        dark = 0;
    } else if (h.type == LAMP) {
        c = (u < 2 || u > 13 || v < 2 || v > 13) ? 0x9e704c : 0xffe2a0;
        dark = (u == 7 || u == 8 || v == 7 || v == 8) ? 0 : 12;
    } else dark += h.ny > 0 ? 0 : h.nx ? 40 : 65;
    if (!glows(h.type) && h.type != GLASS && !thin(h.type) && !(low(h.type) && h.ny > 0)) dark += corner_shade(h, u, v);
    // Cracks spread from the middle of a block you are part way through.
    if (selected && strikes && struck.type == h.type) {
        int reach = strikes * 9 / strikes_for(h.type) + 1, cu = absf(u - 7.5f), cv = absf(v - 7.5f);
        if (cu <= reach && cv <= reach && ((u * 3 + v * 5 + (u & v)) % 7 == 0 || cu == (cv * 3 + 1) % 8)) dark += 130;
    }
    c = blend(c, 0x253741, dark > 255 ? 255 : dark);
    if (!glows(h.type)) c = blend(c, NIGHT, dim);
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
static const Part animals[6][10] = {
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
      { {-6,0,2}, {-3,3,5}, 0xb39c69 }, { {3,0,2}, {6,3,5}, 0xb39c69 } },
    // A grumple is all fur and frown, a wobble is jelly, and a sneezle is mostly nose.
    { { {-6,2,-5}, {6,13,5}, 0x9a6fd0 }, { {-5,13,-2}, {-3,16,0}, 0xffdf8a }, { {3,13,-2}, {5,16,0}, 0xffdf8a },
      { {-5,10,5}, {-1,11,6}, 0x5a3f8a }, { {1,10,5}, {5,11,6}, 0x5a3f8a }, { {-3,4,5}, {3,5,6}, 0xf6e6ff },
      { {-5,0,-3}, {-1,2,5}, 0xf0a04c }, { {1,0,-3}, {5,2,5}, 0xf0a04c } },
    { { {-5,0,-5}, {5,9,5}, 0xff8fbe }, { {-4,9,-4}, {4,11,4}, 0xffb6d5 }, { {-1,11,-1}, {1,14,1}, 0xe85f98 },
      { {-2,2,5}, {2,3,6}, 0xb8386e } },
    { { {-4,2,-4}, {4,14,4}, 0x7fd06a }, { {-2,5,4}, {2,8,9}, 0xff6a5a }, { {-3,14,-1}, {-2,16,0}, 0x4c9a45 },
      { {0,14,-1}, {1,16,0}, 0x4c9a45 }, { {2,14,-1}, {3,16,0}, 0x4c9a45 }, { {-6,5,-1}, {-4,10,1}, 0x9be284 },
      { {4,5,-1}, {6,10,1}, 0x9be284 }, { {-4,0,-2}, {-1,2,4}, 0xffd05a }, { {1,0,-2}, {4,2,4}, 0xffd05a } }
};
static u32 in_water(u32 c, float through, int lit_sky, float sun) {
    u32 tint = blend(WATER_COLOR, NIGHT, dimness(lit_sky, sun));
    int amount = (int)(95 + through * 26);
    return blend(c, tint, amount > 200 ? 200 : amount);
}
static void draw_animals(int rw, int rh, float field, float aspect, float sy, float cy, float sp, float cp, float sun, u32 far_sky) {
    for (int i = 0; i < CRITTERS; i++) {
        Critter *a = critter(i);
        if (!a) continue;
        float rx = a->x - g.x, ry = a->y + 0.45f - g.y, rz = a->z - g.z;
        float ahead = rx * sy * cp + ry * sp + rz * cy * cp;
        if (ahead < 0.2f || ahead > 38) continue;
        float mx = rw / 2 * (1 + (rx * cy - rz * sy) / (ahead * field * aspect));
        float my = rh / 2 * (1 - (ry * cp - rx * sy * sp - rz * cy * sp) / (ahead * field));
        // Its size on the screen, from its nearest corner; taller when seen from above.
        float size = rh / 2 / ((ahead > 1 ? ahead - 0.5f : ahead / 2) * field), wide = size * 0.85f + 1, tall = size * (0.6f + absf(sp) * 0.45f) + 1;
        if (mx + wide < 0 || mx - wide > rw || my + tall < 0 || my - tall > rh) continue;
        sees_animals = 1;
        // Turn the ray into the animal's own directions, in sixteenths.
        float as = (float)m_sin(a->yaw), ac = (float)m_cos(a->yaw);
        float p[3] = { (-rx * ac + rz * as) * 16, (g.y - a->y) * 16, (-rx * as - rz * ac) * 16 };
        int kind = (int)a->kind, silly = kind >= GRUMPLE, cx = floori(a->x), cz = floori(a->z), at = floori(a->y + 0.1f);
        int lit = inside(cx, at, cz) ? light[at][cz][cx] : 15 << 4, dim = dimness(lit, sun);
        if (silly) dim /= 2;            // they come in the dark, but never as a surprise
        // The boxes once for the whole animal, and one around them all to rule most pixels out.
        Box part_box[10], around = { {-6, 0, -6}, {6, 16, 10} };
        int parts = 0;
        for (; parts < 10 && animals[kind][parts].color; parts++)
            for (int j = 0; j < 3; j++) { part_box[parts].a[j] = animals[kind][parts].a[j]; part_box[parts].b[j] = animals[kind][parts].b[j]; }
        if (kind == 0 && mood[i].bare > 0)      // freshly brushed
            for (int j = 0; j < 3; j++) { part_box[0].a[j] += 1.5f; part_box[0].b[j] -= j == 1 ? 2 : 1.5f; }
        if (kind == WOBBLE) {                   // never quite still
            float lift = (float)m_sin(day * DAY_SECONDS * 5 + i);
            part_box[0].b[1] += lift; part_box[1].a[1] += lift; part_box[1].b[1] += lift; part_box[2].a[1] += lift; part_box[2].b[1] += lift;
        }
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
                if (silly) {        // big round eyes that show in the dark
                    int low = kind == GRUMPLE ? 7 : kind == WOBBLE ? 4 : 9;
                    float ex = absf(hx) - 2.4f, ey = hy - low - 1.5f, r = ex * ex + ey * ey;
                    if (part == 0 && side == 2 && d[2] < 0 && r < 2.4f) c = r < 0.6f ? 0x1d262b : 0xffffff;
                    else c = blend(c, NIGHT, dim);
                } else {
                    if (part == head && side == 2 && d[2] < 0 && floori(hy) == eye && absf(hx) > 1 && absf(hx) < 2.2f) c = 0x1d262b;
                    c = blend(c, NIGHT, dim);
                }
                int fog = (int)(best * 4);
                c = blend(c, far_sky, fog * (lit >> 4) / 15);
                if (water_at[y][x] < best) c = in_water(c, best - water_at[y][x], lit, sun);
                view[y][x] = c; depth[y][x] = best;
            }
        }
    }
}
#define SIGHT 48                 // how far off the world fades into the sky
// What every row of a view shares, worked out once for each.
static struct {
    Hit target;
    int rw, rh, first;
    float sy, cy, sp, cp, aspect, field, sun, ss, cs;
    u32 skies[256];             // the sky by height
    u8 dims[256], warm[256];    // how dim, and how warm, each mix of lights leaves a face
} look;
// How much of the sky's colour covers something this far away, 0 to 255.
static int haze(float t, int most) {
    int fog = (int)(t * 4);
    if (fog > most) fog = most;
    if (t > SIGHT - 12) fog += (int)((t - (SIGHT - 12)) * 10);
    return fog > 255 ? 255 : fog;
}
// One row, on whichever core is free.
static void draw_row(int i, void *unused) {
    (void)unused;
    int y = look.first + i, rw = look.rw;
    float sy = look.sy, cy = look.cy, sp = look.sp, cp = look.cp, sun = look.sun, ss = look.ss, cs = look.cs;
    Hit target = look.target;
    float v = (1 - 2 * (y + 0.5f) / look.rh) * look.field;
    for (int x = 0; x < rw; x++) {
        float u = (2 * (x + 0.5f) / rw - 1) * look.field * look.aspect;
        float dx = sy * cp + u * cy - v * sy * sp;
        float dy = sp + v * cp;
        float dz = cy * cp - u * sy - v * cy * sp;
        int sky_t = (int)(135 - dy * 110);
        if (sky_t < 0) sky_t = 0;
        if (sky_t > 255) sky_t = 255;
        u32 sky = look.skies[sky_t], c = sky;
        Hit h = cast(dx, dy, dz, SIGHT, 1);
        int lit_sky = 15 << 4;
        float soak = h.wet;
        depth[y][x] = h.type ? h.t : 1e20f;
        if (h.type) {
            int selected = target.type && h.x == target.x && h.y == target.y && h.z == target.z;
            int lit = lit_sky = light_on(h);
            c = texture(h, dx, dy, dz, selected, look.dims[lit]);
            if (look.warm[lit]) c = blend(c, 0xffb25e, look.warm[lit]);
            c = blend(c, sky, haze(h.t, 175) * (lit >> 4) / 15);     // no haze where the sky doesn't reach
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
            if (h.wet_top) {      // slow bands of light on the surface
                int ripple = floori(wx + (float)m_sin(wz * 0.7f + drift) * 1.5f) + floori(wz * 0.5f);
                if (ripple % 5 == 0) c = blend(c, shine, 60);
            } else if (soak > 0) {      // and streaks running down its sides
                int strand = floori(wx * 2) + floori(wz * 2), at = floori((g.y + dy * soak) * 3 + drift * 5 + (strand * 7 & 15));
                if ((at * 5 + strand * 3 & 7) < 3) c = blend(c, shine, 50);
            }
            c = blend(c, sky, haze(soak, 160));
        }
        view[y][x] = c;
    }
}
static void draw_view(Hit target) {
    int rw = W / 2, rh = H / 2;
    if (rw > 512) rw = 512;
    if (rh > 320) rh = 320;
    sees_water = sees_animals = 0;
    if (light_stale) relight();
    look.target = target; look.rw = rw; look.rh = rh;
    look.sy = (float)m_sin(g.yaw); look.cy = (float)m_cos(g.yaw);
    look.sp = (float)m_sin(g.pitch); look.cp = (float)m_cos(g.pitch);
    look.aspect = (float)W / H; look.field = zoom ? 0.33f : 0.66f;
    look.sun = daylight(); look.ss = (float)m_sin(sun_angle()); look.cs = (float)m_cos(sun_angle());
    float glow = 1 - absf(look.ss) * 3;
    for (int i = 0; i < 256; i++) {
        u32 c = blend(blend(0x0e1930, 0x2c4062, i), blend(0x609dae, 0xf6dcc0, i), (int)(look.sun * 255));
        look.skies[i] = glow > 0 ? blend(c, 0xf0905c, (int)(glow * (i < 180 ? i * 1.2f : 216))) : c;
        float a = (i >> 4) / 15.0f * (0.3f + 0.7f * look.sun), b = (i & 15) / 15.0f;
        look.dims[i] = (u8)dimness(i, look.sun);
        float w = b - a < b - 0.55f ? b - a : b - 0.55f;    // near a lantern, and only where it outshines the sky
        look.warm[i] = w > 0 ? (u8)(w * 130) : 0;
    }
    for (look.first = 0; look.first < rh; look.first += 32) {
        parallel(draw_row, rh - look.first < 32 ? rh - look.first : 32, 0);
        keys_poll(); sound_tick();
    }
    draw_animals(rw, rh, look.field, look.aspect, look.sy, look.cy, look.sp, look.cp, look.sun, look.skies[150]);
    for (int y = 0; y < rh; y++) {
        int y0 = y * H / rh, y1 = (y + 1) * H / rh;
        u32 *row = pic + (u64)y0 * W;
        for (int x = 0; x < rw; x++) {
            int x1 = (x + 1) * W / rw;
            for (int k = x * W / rw; k < x1; k++) row[k] = view[y][x];
        }
        for (int k = y0 + 1; k < y1; k++) memcpy(pic + (u64)k * W, row, (u64)W * 4);
    }
    if (fireflies()) draw_fireflies(look.field, look.aspect, look.sy, look.cy, look.sp, look.cp);
}
