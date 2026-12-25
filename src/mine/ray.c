// ray.c: finding what a line of sight meets. Part of src/bin/games/mine.c.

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
    } else if (type == SEEDS) {
        if (v < 3 && (u * 5 + v * 3) % 7 < 2) return v == 2 ? 0x8fc87b : 0xe0cf8a;
    } else if (type == SPROUT) {
        if (u % 4 == 1 && v < 6) return 0x7dbf6a;
        if ((u % 4 == 2 && v == 4) || (u % 4 == 0 && v == 5)) return 0xa3d983;
    } else if (type == STALKS || type == WHEAT) {
        // Four stalks; ripe ones are gold with heavy ears.
        int ripe = type == WHEAT, tall = 12 + u / 4 % 2 * 2, ear = v > tall - 6 && v <= tall;
        if (ripe && ear && u % 4 != 3 && (u % 4 == 1 || v % 2)) return v % 3 == 0 ? 0xb98a35 : 0xf0cd62;
        if (u % 4 == 1 && v <= tall) return ripe ? 0xcfa84c : 0x86b85a;
        if (!ripe && u % 4 == 2 && v % 4 == 1 && v < tall) return 0xa9cf74;
    } else if (type == BREAD) {
        int du = absf(u - 7.5f), top = du < 5 ? 8 : du < 7 ? 6 : -1;
        if (v <= top) return v == 0 ? 0x8a5a2e : v >= 4 && v < 8 && (u + v) % 5 == 0 ? 0xf6dba6 : v >= top - 1 ? 0xe0a561 : 0xc98a4b;
    } else if (type == PIE) {
        int du = absf(u - 7.5f);
        if (v < 4 && du < 5 + v / 2) return u % 2 ? 0xb9c2c6 : 0x98a4a9;
        if (v >= 4 && v < 6 && du < 8) return 0xd9ab66;
        if (v >= 6 && v < 9 && du < 7 - (v - 6) * 2) return (u + v) % 4 == 0 ? 0xf6c07a : 0xe07f2f;
    } else if (type == BERRIES || type == BUSH) {
        int dx = u - 8, dy = v - 6, d = dx * dx + dy * dy;
        if (d < 48) {
            int ru = u % 5, rv = (v + u / 5 * 2) % 5;
            if (type == BERRIES && ru < 2 && rv < 2) return ru && rv ? 0xff8fa3 : 0xd93a5c;
            return (u * 3 + v * 5) % 7 < 3 ? 0x4b8f58 : 0x66ad66;
        }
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
// Visit grid cells in ray order. The entry normal also gives the empty cell for placing.
// Sight (through = 1) passes glass panes and water, noting the water. Aiming stops at
// glass, and at a spring only while water is the chosen material. Aiming to mine (-1) also
// takes the gaps between a crop's stalks for the crop, or a harvest would dig up its soil.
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
    Hit h = { .wet = 1e20f };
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
                if (u < 0 || u >= 1 || v < 0 || v >= 1) continue;
                int whole = through < 0 && crop(h.type) && v < (h.type == SPROUT ? 0.375f : 0.875f);
                if (!whole && !plant_pixel(h.type, (int)(u * 16), (int)(v * 16))) continue;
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
            if (through < 1) { if (h.type == WATER && g.selected == WATER) return h; }
            else if (h.wet > 1e19f) {
                float p[3] = { g.x - x, g.y - y, g.z - z }, inv[3] = { sx * ax, sy * ay, sz * az };
                Box box[9];
                int axis = 0;
                boxes(h.type, x, y, z, 0, box);
                float t = into_box(p, inv, box, &axis);
                if (t >= 0) { h.wet = t; h.wet_top = axis == 1 && t > 0; }
            }
        } else if (thin(h.type) || (low(h.type) && h.type != SLAB)) {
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
        } else if (h.type == GLASS && through > 0) {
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
    return cast((float)m_sin(g.yaw) * cp, (float)m_sin(g.pitch), (float)m_cos(g.yaw) * cp, REACH, -1);
}
