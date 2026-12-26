// screens.c: what is drawn over the world: tool, blocks, menus, map and help. Part of src/bin/games/mine.c.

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
        if (type == COAT) {
            gfx_rect(x - 5 * ui, y - 3 * ui, 11 * ui, 15 * ui, 0xf3ece0); gfx_rect(x - 9 * ui, y - 3 * ui, 4 * ui, 10 * ui, 0xd9cfbe);
            gfx_rect(x + 6 * ui, y - 3 * ui, 4 * ui, 10 * ui, 0xd9cfbe); gfx_rect(x, y - 3 * ui, ui, 15 * ui, 0xa8845f);
            return;
        }
        if (type == TART) {
            gfx_circle(x, y + 5 * ui, 9 * ui, 0xd2ae74); gfx_circle(x, y + 5 * ui, 7 * ui, 0xf6bc65); gfx_circle(x, y + 5 * ui, 3 * ui, 0xe8706a);
            return;
        }
        if (type > WEAPON) {
            u32 blade = type == WEAPON + 1 ? 0xc69c68 : type == WEAPON + 2 ? 0xe39a69 : 0xc9a0ff;
            for (int i = 0; i < 15; i++) gfx_rect(x - 8 * ui + i * ui, y + 11 * ui - i * ui, 3 * ui, 2 * ui, i < 4 ? 0x71513a : blade);
            if (type == WEAPON + WAND) { gfx_circle(x + 7 * ui, y - 2 * ui, 4 * ui, 0xffe27a); gfx_circle(x + 7 * ui, y - 2 * ui, 2 * ui, 0xffffff); }
            else for (int i = 0; i < 7; i++) gfx_rect(x - 7 * ui + i * ui, y + 4 * ui + i * ui, 2 * ui, ui, 0xffdf8a);
            return;
        }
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
    int height = low(type) ? a / 2 : a;
    float xs[4] = { x, x + a, x, x - a }, ys[4] = { y - b, y, y + b, y };
    gfx_poly(xs, ys, 4, colors[type]);
    float lx[4] = { x - a, x, x, x - a }, ly[4] = { y, y + b, y + b + height, y + height };
    gfx_poly(lx, ly, 4, blend(colors[type], 0x253741, 65));
    float rx[4] = { x, x + a, x + a, x }, ry[4] = { y + b, y, y + height, y + height + b };
    gfx_poly(rx, ry, 4, blend(colors[type], 0x253741, 110));
    if (type == BED) {          // its pillow
        float px[4] = { x, x + a, x + a * 0.6f, x - a * 0.4f }, py[4] = { y - b, y, y + b * 0.4f, y - b * 0.6f };
        gfx_poly(px, py, 4, 0xffffff);
    }
    if (type == CAKE) { gfx_circle(x, y, 2 * ui, colors[BERRIES]); gfx_rect(x - a, y + ui, ui, ui, colors[BERRIES]); }
    if (type == PUMPKIN) gfx_rect(x - ui, y - 4 * ui, 3 * ui, 4 * ui, 0x6f8f45);
    if (type == CRATE) gfx_rect(x - 6 * ui, y + 5 * ui, 2 * ui, 4 * ui, 0xffdf8a);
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
    static const float blade[][2] = { {-19,-34}, {-29,-122}, {-22,-141}, {-10,-125}, {-1,-37} };
    static const float edge[][2] = { {-19,-34}, {-29,-122}, {-22,-141}, {-20,-120}, {-12,-36} };
    static const float guard[][2] = { {-33,-30}, {-32,-38}, {13,-42}, {14,-34} };
    static const float grip[][2] = { {-14,-36}, {-3,-37}, {9,30}, {-2,32} };
    static const float stick[][2] = { {-16,-112}, {-9,-113}, {8,34}, {0,36} };
    static const float star[][2] = { {-13,-146}, {-5,-126}, {15,-125}, {0,-112}, {6,-92}, {-12,-103}, {-29,-90}, {-25,-110}, {-41,-122}, {-20,-126} };
    static const float gleam[][2] = { {-13,-129}, {-4,-117}, {-12,-106}, {-22,-116} };
    // Your best weapon comes to hand while visitors are near.
    int armed = g.survival && g.weapon && visitors_within(14);
    // Steel in a garden; in survival, whatever you have made so far.
    static const u32 metals[5][3] = { {0x5c432c, 0xb08a5e, 0x86653f}, {0x4d5557, 0xa3adb0, 0x737e82},
        {0x7a4229, 0xe39a69, 0xb06a43}, {0x566c78, 0xc6d8db, 0x829ba4}, {0x57488f, 0xd6ccff, 0x9382d6} };
    if (armed && g.weapon == WAND) {
        tool_shape(stick, 4, 0x9a78d8, angle, ox, oy);
        tool_shape(star, 10, 0xffd75e, angle, ox, oy);
        tool_shape(gleam, 4, 0xfffbe0, angle, ox, oy);
    } else if (armed) {
        const u32 *metal = metals[g.weapon == 1 ? 0 : 2];
        tool_shape(grip, 4, 0x71513a, angle, ox, oy);
        tool_shape(blade, 5, metal[2], angle, ox, oy);
        tool_shape(edge, 5, metal[1], angle, ox, oy);
        tool_shape(guard, 4, 0xffcf4a, angle, ox, oy);
    } else {
        const u32 *metal = metals[g.survival ? g.tier : 3];
        tool_shape(shaft, 4, 0x71513a, angle, ox, oy);
        tool_shape(grain, 4, 0xd2ae74, angle, ox, oy);
        tool_shape(head, 11, metal[0], angle, ox, oy);
        tool_shape(crown, 12, metal[1], angle, ox, oy);
        tool_shape(cheek, 9, metal[2], angle, ox, oy);
        tool_shape(socket, 4, 0xb17a50, angle, ox, oy);
        tool_shape(socket_light, 4, 0xe2b17a, angle, ox, oy);
    }
    int coat = g.survival && g.coat;
    tool_shape(arm, 5, coat ? 0xd9cfbe : 0x365f60, angle, ox, oy);
    tool_shape(cuff, 4, coat ? 0xf8f3ea : 0x6b9c8e, angle, ox, oy);
    tool_shape(hand, 8, 0xb97e58, angle, ox, oy);
    tool_shape(thumb, 5, 0xe1ac7c, angle, ox, oy);
    tool_shape(fingers, 5, 0xe6b586, angle, ox, oy);
    tool_shape(knuckles, 5, 0xd19a6e, angle, ox, oy);
}
static const char *made_name(int made) {
    return made == TART ? "SUNBLOOM TART - ALL HEARTS BACK" : made == COAT ? "WOOL COAT - TAKES HALF THE BUMPS" :
           made > WEAPON ? weapons[made - WEAPON] : made == STEW ? "MUSHROOM STEW - EAT IT NOW" :
           made > PICKAXE ? pickaxes[made - PICKAXE] : names[made];
}
static void draw_menu(Hit target) {
    // The grid of blocks has to fit 640 x 360, which is a 720-line screen at double size.
    int grid = menu != 2, rows = (MATERIALS - 2) / PICK_ROW + 1;
    int cx = W / 2, bw = (grid ? 24 + PICK_ROW * 78 : 484) * ui, bh = (grid ? 81 + rows * 31 : 299) * ui;
    int x = cx - bw / 2, y = H / 2 - bh / 2;
    gfx_rect(x + 3 * ui, y + 4 * ui, bw, bh, 0x172b34);
    gfx_rect(x, y, bw, bh, 0x243c43); frame(x, y, bw, bh, 0xd6b980);
    gfx_text_center(cx, y + 12 * ui, 2 * ui, 0xffdfa1, menu == 1 ? "CHOOSE A BLOCK" : menu == 4 ? "STORAGE BOX" : "WORKSHOP");
    char have[48];
    scpy(have, "YOU HAVE A "); scat(have, pickaxes[g.tier]);
    gfx_text_center(cx, y + 34 * ui, ui, 0xb5d9c9, menu == 1 ? "ARROWS OR MOUSE CHOOSE   ENTER OR CLICK TAKES   ESC CLOSES" :
        menu == 4 ? "ENTER OR CLICK PUTS YOURS IN, OR TAKES THEM OUT   X TAKES OUT   ESC CLOSES" :
        g.survival ? have : "AIM AT AN INGREDIENT WITH ITS PARTNER TOUCHING IT");
    if (grid) {
        for (int i = 0; i < MATERIALS - 1; i++) {
            int bx = x + (12 + i % PICK_ROW * 78) * ui, by = y + (51 + i / PICK_ROW * 31) * ui;
            int stored = menu == 4 ? g.crate[box].bag[i + 1] : 0, none = g.survival && !g.bag[i + 1] && !stored;
            gfx_rect(bx, by, 76 * ui, 30 * ui, i == cursor ? 0x425b59 : 0x30494f);
            frame(bx, by, 76 * ui, 30 * ui, i == cursor ? 0xffdb92 : 0x617a7b);
            cube(bx + 38 * ui, by + 6 * ui, i + 1);
            gfx_text_center(bx + 38 * ui, by + 21 * ui, ui, none ? 0x90aaa8 : 0xfff1d6, names[i + 1]);
            // With a box open, the bag's count is on the left and the box's on the right.
            if (g.survival && g.bag[i + 1]) number(bx + (menu == 4 ? 23 : 73) * ui, by + 4 * ui, g.bag[i + 1], 0xffdf9e);
            if (stored) number(bx + 73 * ui, by + 4 * ui, stored, 0x9fe0ff);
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
            scpy(line, made_name(made));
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
            gfx_text(x + 426 * ui, by + 14 * ui, ui, ready ? 0xffdf9e : 0x90aaa8, ready ? "READY" : owned(made) ? "MADE" : "NEEDS");
        }
        gfx_text_center(cx, y + 254 * ui, ui, 0xb5d9c9, g.survival ? "USES BLOCKS FROM YOUR BAG. MAKE AS MANY AS YOU LIKE." :
            "COMBINES THE PAIR AT YOUR CROSSHAIR. USES BOTH BLOCKS.");
        char page[] = "RECIPES 1/5";
        page[8] += cursor / 5; page[10] = '0' + recipe_count() / 5;
        gfx_text_center(cx, y + 266 * ui, ui, 0xffdf9e, page);
    }
    gfx_text_center(cx, y + bh - 18 * ui, ui, 0xffdf9e, menu == 1 ?
        g.survival ? "MINE AND CRAFT TO FILL YOUR BAG" : "ALL MATERIALS ARE UNLIMITED" :
        menu == 4 ? "GOLD NUMBERS ARE IN YOUR BAG, BLUE ONES IN THE BOX" : "UP/DOWN CHOOSE  1-5/ENTER CRAFT  B NEXT FIVE  C/ESC CLOSE");
}
static void draw_map(void) {
    int bw = 324 * ui, bh = 354 * ui, cx = W / 2;
    int x = cx - bw / 2, y = (H - bh) / 2, size = 240 * ui;
    int left = x + 42 * ui, top = y + 56 * ui;
    gfx_rect(x + 3 * ui, y + 4 * ui, bw, bh, 0x172b34);
    gfx_rect(x, y, bw, bh, 0x243c43); frame(x, y, bw, bh, 0xd6b980);
    gfx_text_center(cx, y + 12 * ui, 2 * ui, 0xffdfa1, "YOUR WORLD");
    gfx_text_center(cx, y + 32 * ui, ui, 0xb5d9c9, "ARROW: YOU   GOLD: LINKS   RED: CHESTS   BLUE: BED");
    for (int v = 0; v < size / ui; v++) for (int u = 0; u < size / ui; u++) {
        int bx = u * NX * ui / size, z = v * NZ * ui / size, height = top_at(bx, z);
        u32 color = height < 0 ? 0x172b34 : blend(colors[item(block_at(bx, height, z))], 0x172b34, 110 - height * 2 > 0 ? 110 - height * 2 : 0);
        gfx_rect(left + u * ui, top + v * ui, ui, ui, color);
    }
    // The buried chests stay a secret.
    for (int by = 1; by < NY; by++) for (int z = 0; z < NZ; z++) for (int bx = 0; bx < NX; bx++) {
        int type = g.block[by][z][bx], link = type == LAMP && lantern_link(bx, by, z);
        if (!link && !(type == CHEST && by == top_at(bx, z))) continue;
        int px = left + (bx * 2 + 1) * size / (NX * 2), py = top + (z * 2 + 1) * size / (NZ * 2);
        gfx_circle(px, py, 3 * ui, link ? 0xffdb92 : 0xffffff); gfx_circle(px, py, link ? ui : 2 * ui, link ? 0x243c43 : 0xe8486a);
    }
    if (bed_part(block_at((int)g.home[0], (int)g.home[1], (int)g.home[2])) >= 0) {
        int px = left + (int)g.home[0] * size / NX, py = top + (int)g.home[2] * size / NZ;
        gfx_rect(px - 3 * ui, py - 3 * ui, 7 * ui, 7 * ui, 0xffffff); gfx_rect(px - 2 * ui, py - 2 * ui, 5 * ui, 5 * ui, 0x3d7be0);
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
    scat(position, "   CHESTS "); scat(position, num(n, (int)g.found)); scat(position, " OF "); scat(position, num(n, (int)g.found + chests_left()));
    gfx_text_center(cx, y + 328 * ui, ui, 0xb5d9c9, position);
    gfx_text_center(cx, y + 341 * ui, ui, 0xffdf9e, "V OR ESC CLOSES - YOUR WORLD IS PAUSED");
}
// Ten hearts, or more with treasure, and ten mushrooms; the spent ones go dark.
static void draw_health(int left, int right, int y) {
    static const char *shapes[2][6] = { { ".#.#.", "#####", "#####", ".###.", "..#..", "....." },
                                        { ".###.", "#####", "#####", "..#..", "..#..", "....." } };
    for (int kind = 0; kind < 2; kind++) for (int i = 0; i < (kind ? MOST : (int)g.hearts); i++) {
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
    if (sparkling > 0) sparks_draw(4 * ui);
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
    if (animal >= 0) { scpy(label, animal_names[critter(animal)->kind]); scat(label, animal < ANIMALS ? " - F TO STROKE" : " - X TO BOP, F TO FEED"); }
    else if (target.type) scpy(label, lantern_link(target.x, target.y, target.z) ? "LANTERN LINK - T TO TRAVEL" :
        target.type == WATER ? "WATER - X SCOOPS IT UP" : door(target.type) ? "DOOR - F OPENS AND SHUTS" :
        bed_part(target.type) >= 0 ? "BED - F TO SLEEP" : target.type == CRATE ? "STORAGE BOX - F TO OPEN" :
        target.type == BERRIES ? "BERRIES - F TO PICK" : target.type == BUSH ? "BERRY BUSH" : cake(target.type) ? "CAKE - F FOR A SLICE" :
        target.type == SPROUT || target.type == STALKS ? "YOUNG WHEAT" : target.type == WHEAT ? "RIPE WHEAT" : target.type == SOIL ? "SOIL" :
        target.type == CHEST ? "TREASURE CHEST - F TO OPEN" : target.type == CHEST_OPEN ? "EMPTY CHEST" : names[item(target.type)]);
    if (label[0]) gfx_text_center(cx, cy + 13 * ui, ui, 0xfff5db, label);
    int sw = 77 * ui, sh = 42 * ui, bx = cx - sw * 5 / 2, by = H - 62 * ui;
    int first = (g.selected - 1) / 5 * 5 + 1;
    char bank[40] = "MATERIALS ", digits[12];
    scat(bank, num(digits, (int)(g.selected - 1) / 5 + 1)); scat(bank, "/"); scat(bank, num(digits, (MATERIALS - 1) / 5));
    scat(bank, "   B OR WHEEL FOR MORE");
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
    gfx_text_center(cx, H - 10 * ui, ui, 0xd7e1d4, "WASD WALK  MOUSE LOOK, MINE, PLACE  SPACE JUMP  SHIFT RUN  F USE, EAT  I BLOCKS  C CRAFT  V MAP");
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
        gfx_text_center(cx, y + 56 * ui, ui, 0xb5d9c9, "YOUR OWN LITTLE WORLD");
        const char *lines[] = {
            g.survival ? "Survival. You start with nothing at all." : "A whole land. An endless bag of blocks.",
            !g.survival ? "No hurry. Make a place you would like to stay." :
            g.creatures ? "Craft a pickaxe, and a sword before dark." : "Fell a tree, then craft a stone pickaxe.",
            "W A S D     walk, hold SHIFT to sprint", "CTRL        sneak safely along ledges",
            "MOUSE       look around (so do the arrows)",
            "LEFT / X    mine the block you aim at", "RIGHT / E   place a block, or use a thing",
            "F           doors, beds, boxes, animals, eat", "SPACE       jump, or swim up",
            "B / 1 - 5   next five blocks, choose one", "I           open the full block picker",
            "P           match the block you aim at",
            g.survival ? "C           craft from your bag" : "C           craft with two touching blocks",
            "V           map: your world from above",
            "T           travel: lantern on copper",
            "N           skip to night, or to morning",
            "Z / M       closer view / sound off or on",
            "F5          save your world",
            "Q / ESC     save and return to the title"
        };
        for (int i = 0; i < 19; i++) gfx_text(x + 14 * ui, y + (75 + i * 11) * ui, ui, i < 2 ? 0xadd0c3 : 0xf2e9d5, lines[i]);
        gfx_text_center(cx, y + 295 * ui, ui, 0xffdf9e, "ENTER TO PLAY    F1 SHOWS THESE CONTROLS");
    }
    gfx_show();
}
