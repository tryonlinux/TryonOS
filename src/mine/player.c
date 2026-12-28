// player.c: walking, jumping, swimming and climbing. Part of src/bin/games/mine.c.

static int swimming(void) { return water(block_at(floori(g.x), floori(g.y - EYE_HEIGHT + 0.5f), floori(g.z))); }
static int on_ladder(void) {
    return ladder(block_at(floori(g.x), floori(g.y - EYE_HEIGHT + 0.1f), floori(g.z))) ||
           ladder(block_at(floori(g.x), floori(g.y - 0.5f), floori(g.z)));
}
static MOUSE mouse;             // since the last frame
// The mouse in a menu: a push moves the choice like an arrow key. The key it stands for, or -1.
static int mouse_key(void) {
    static int x, y;
    const int push = 45;
    if (mouse.pressed) { x = y = 0; int k = mouse.pressed & 1 ? '\r' : K_ESC; mouse.pressed = 0; return k; }
    if (mouse.wheel) { int k = mouse.wheel > 0 ? K_DOWN : K_UP; mouse.wheel = 0; return k; }
    x += mouse.dx; y += mouse.dy; mouse.dx = mouse.dy = 0;
    int along = absf(x) > absf(y), *way = along ? &x : &y;
    if (absf(*way) < push) return -1;
    int k = along ? x > 0 ? K_RIGHT : K_LEFT : y > 0 ? K_DOWN : K_UP;
    *way += *way > 0 ? -push : push;
    *(along ? &y : &x) = 0;
    return k;
}
static void move_player(float dt, int jump) {
    float oldx = g.x, oldy = g.y, oldz = g.z, oldyaw = g.yaw, oldpitch = g.pitch;
    float turn = zoom ? 0.0015f : 0.003f;
    int across = mouse.dx > 600 ? 600 : mouse.dx < -600 ? -600 : mouse.dx;      // less than half a turn a frame
    g.yaw += game_axis(K_LEFT, K_RIGHT, 0, 0) * dt * 1.7f + across * turn;
    g.pitch += game_axis(K_DOWN, K_UP, 0, 0) * dt * 1.4f - mouse.dy * turn;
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
