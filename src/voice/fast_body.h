// The kernels' bodies, included twice by fast.c: plain (NAME(x) = x##_c) and for AVX2
// (NAME(x) = x##_avx, ATTR = the avx2/fma target, DOT = the AVX2 dot product).

// y[t][o] = x[t] . w[o] + b[o], for one block of rows o and one block of tokens t
ATTR static void NAME(lin)(int p, void *v) {
    const Lin *a = v;
    int ob = p % a->oblocks, tb = p / a->oblocks;
    int o0 = ob * LIN_OB, o1 = o0 + LIN_OB < a->out ? o0 + LIN_OB : a->out;
    int t0 = tb * LIN_TB, t1 = t0 + LIN_TB < a->n ? t0 + LIN_TB : a->n;
    for (int t = t0; t < t1; t++) {
        const float *xr = a->x + (size_t)t * a->in;
        float *yr = a->y + (size_t)t * a->out;
        for (int o = o0; o < o1; o++) yr[o] = (a->b ? a->b[o] : 0.0f) + DOT(a->w + (size_t)o * a->in, xr, a->in);
    }
}

// conv1d (causal: left padding k - stride), for one output channel and one stretch of time:
// the same sums as ptts_conv1d_forward, in the same order, with the bounds worked out once
// per tap instead of checked on every multiply, so the inner loop is a plain vector loop
ATTR static void NAME(c1)(int p, void *v) {
    const Conv *a = v;
    int oc = p / a->tblocks, tb = p % a->tblocks;
    int t0 = tb * CONV_TB, t1 = t0 + CONV_TB < a->out_len ? t0 + CONV_TB : a->out_len;
    int s = a->stride, k = a->k, left = k - s, in_base = (oc / a->opg) * a->ipg;
    float *yr = a->y + (size_t)oc * a->out_len;
    float bias = a->b ? a->b[oc] : 0.0f;
    for (int t = t0; t < t1; t++) yr[t] = bias;
    const float *wb = a->w + (size_t)oc * a->ipg * k;
    for (int ic = 0; ic < a->ipg; ic++) {
        const float *xc = a->x + (size_t)(in_base + ic) * a->T;
        for (int kk = 0; kk < k; kk++) {
            float w = wb[ic * k + kk];
            int off = kk - left, lo = t0, hi = t1;          // reads x[t*s + off], 0 <= it < T
            if (off < 0) { int m = (-off + s - 1) / s; if (lo < m) lo = m; }
            if (a->T - 1 - off < 0) continue;
            { int m = (a->T - 1 - off) / s + 1; if (hi > m) hi = m; }
            if (s == 1) { const float *xs = xc + off; for (int t = lo; t < hi; t++) yr[t] += w * xs[t]; }
            else for (int t = lo; t < hi; t++) yr[t] += w * xc[(size_t)t * s + off];
        }
    }
}

// transposed conv1d, for one output channel and one stretch of output: input t adds to
// outputs t*s .. t*s+k-1; only the inputs that reach this stretch, in the same order
ATTR static void NAME(ct)(int p, void *v) {
    const Conv *a = v;
    int oc = p / a->tblocks, ob = p % a->tblocks;
    int o0 = ob * CONV_TB, o1 = o0 + CONV_TB < a->out_len ? o0 + CONV_TB : a->out_len;
    int s = a->stride, k = a->k, ocg = oc % a->opg, in_base = (oc / a->opg) * a->ipg;
    float *yr = a->y + (size_t)oc * a->out_len;
    float bias = a->b ? a->b[oc] : 0.0f;
    for (int o = o0; o < o1; o++) yr[o] = bias;
    int tlo = o0 - k + 1 <= 0 ? 0 : (o0 - k + 1 + s - 1) / s;
    int thi = (o1 - 1) / s;
    if (thi > a->T - 1) thi = a->T - 1;
    for (int i = 0; i < a->ipg; i++) {
        int ic = in_base + i;
        const float *xc = a->x + (size_t)ic * a->T;
        const float *wr = a->w + ((size_t)ic * a->opg + ocg) * k;
        for (int t = tlo; t <= thi; t++) {
            int base = t * s, k0 = o0 - base, k1 = o1 - base;
            if (k0 < 0) k0 = 0;
            if (k1 > k) k1 = k;
            float xv = xc[t];
            float *yy = yr + base;
            for (int kk = k0; kk < k1; kk++) yy[kk] += wr[kk] * xv;
        }
    }
}
