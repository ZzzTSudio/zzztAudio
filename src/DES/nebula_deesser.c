#include "nebula_deesser.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define NEBULA_MAX_LOOKAHEAD_MS 20.0
#define NEBULA_KNEE_DB 4.0

static double nebula_ftz(double x) {
    union {
        double d;
        unsigned long long u;
    } z;
    z.d = x;
    if ((z.u & 0x7FF0000000000000ULL) == 0)
        return 0.0;
    return x;
}

static double db_to_lin(double db) { return pow(10.0, db / 20.0); }

static double lin_to_db(double x) {
    if (x <= 1e-10)
        return -200.0;
    return 20.0 * log10(x);
}

typedef struct {
    double b0, b1, b2, a1, a2;
} BiquadCoeffs;

typedef struct {
    double x1, x2, y1, y2;
} BiquadState;

static void biquad_reset(BiquadState *s) { memset(s, 0, sizeof(*s)); }

static BiquadCoeffs biquad_highpass(double f, double q, double sr) {
    double w = 2.0 * M_PI * f / sr;
    double c = cos(w), s = sin(w);
    double a = s / (2.0 * q);
    double b0 = (1.0 + c) / 2.0, b1 = -(1.0 + c), b2 = b0;
    double a0 = 1.0 + a;
    BiquadCoeffs k = {b0 / a0, b1 / a0, b2 / a0, (-2.0 * c) / a0, (1.0 - a) / a0};
    return k;
}

static BiquadCoeffs biquad_lowpass(double f, double q, double sr) {
    double w = 2.0 * M_PI * f / sr;
    double c = cos(w), s = sin(w);
    double a = s / (2.0 * q);
    double b0 = (1.0 - c) / 2.0, b1 = 1.0 - c, b2 = b0;
    double a0 = 1.0 + a;
    BiquadCoeffs k = {b0 / a0, b1 / a0, b2 / a0, (-2.0 * c) / a0, (1.0 - a) / a0};
    return k;
}

static BiquadCoeffs biquad_bandpass_peak(double f, double q, double sr) {
    double w = 2.0 * M_PI * f / sr;
    double c = cos(w), s = sin(w);
    double a = s / (2.0 * q);
    double a0 = 1.0 + a;
    BiquadCoeffs k = {(s / 2.0) / a0, 0.0, -(s / 2.0) / a0, (-2.0 * c) / a0, (1.0 - a) / a0};
    return k;
}

static BiquadCoeffs biquad_bell(double f, double q, double gain_db, double sr) {
    double w = 2.0 * M_PI * f / sr;
    double c = cos(w), s = sin(w);
    double a = pow(10.0, gain_db / 40.0);
    double alpha = s / (2.0 * q);
    double a0 = 1.0 + alpha / a;
    BiquadCoeffs k = {(1.0 + alpha * a) / a0,
                      (-2.0 * c) / a0,
                      (1.0 - alpha * a) / a0,
                      (-2.0 * c) / a0,
                      (1.0 - alpha / a) / a0};
    return k;
}

static double biquad_process(const BiquadCoeffs *c, BiquadState *st, double x) {
    double y = c->b0 * x + c->b1 * st->x1 + c->b2 * st->x2 - c->a1 * st->y1 - c->a2 * st->y2;
    st->x2 = nebula_ftz(st->x1);
    st->x1 = nebula_ftz(x);
    st->y2 = nebula_ftz(st->y1);
    st->y1 = nebula_ftz(y);
    return st->y1;
}

typedef struct {
    double attack_coeff, release_coeff, envelope;
} EnvelopeFollower;

static double env_time_coeff_ms(double ms, double sr) {
    if (ms <= 0.0)
        return 0.0;
    return exp(-1.0 / (ms * 0.001 * sr));
}

static void env_set(EnvelopeFollower *e, double attack_ms, double release_ms, double sr) {
    e->attack_coeff = env_time_coeff_ms(attack_ms, sr);
    e->release_coeff = env_time_coeff_ms(release_ms, sr);
    e->envelope = 0.0;
}

static double env_process(EnvelopeFollower *e, double x) {
    double a = fabs(x);
    if (a > e->envelope)
        e->envelope = e->attack_coeff * (e->envelope - a) + a;
    else
        e->envelope = e->release_coeff * (e->envelope - a) + a;
    e->envelope = nebula_ftz(e->envelope);
    return e->envelope;
}

typedef struct {
    double att_coeff, rel_coeff;
    double stage[3];
    double current;
} GainSmoother;

static void gs_set(GainSmoother *g, double attack_ms, double release_ms, double sr) {
    g->att_coeff = env_time_coeff_ms(attack_ms, sr);
    g->rel_coeff = env_time_coeff_ms(release_ms, sr);
    g->stage[0] = g->stage[1] = g->stage[2] = 1.0;
    g->current = 1.0;
}

static double gs_process(GainSmoother *g, double t) {
    for (int i = 0; i < 3; i++) {
        double c = (t < g->stage[i]) ? g->att_coeff : g->rel_coeff;
        g->stage[i] = c * (g->stage[i] - t) + t;
        g->stage[i] = nebula_ftz(g->stage[i]);
    }
    double x = g->stage[2];
    if (x < 0.0)
        x = 0.0;
    if (x > 1.0)
        x = 1.0;
    g->current = x;
    return g->current;
}

static void gs_reset(GainSmoother *g) {
    g->stage[0] = g->stage[1] = g->stage[2] = 1.0;
    g->current = 1.0;
}

typedef struct {
    BiquadState lp1, lp2, lp3;
} SplitState;

typedef struct {
    double *buf;
    size_t cap;
    size_t delay;
    size_t w;
} Lookahead;

static int la_init(Lookahead *la, double max_ms, double sr) {
    size_t n = (size_t)ceil(max_ms * 0.001 * sr) + 2;
    if (n < 2)
        n = 2;
    la->buf = (double *)calloc(n, sizeof(double));
    if (!la->buf)
        return -1;
    la->cap = n;
    la->delay = 0;
    la->w = 0;
    return 0;
}

static void la_free(Lookahead *la) {
    free(la->buf);
    la->buf = NULL;
    la->cap = 0;
}

static void la_set_delay(Lookahead *la, double ms, double sr) {
    size_t d = (size_t)(ms * 0.001 * sr + 0.5);
    if (la->cap > 1 && d > la->cap - 1)
        d = la->cap - 1;
    la->delay = d;
}

static void la_reset(Lookahead *la) {
    if (la->buf && la->cap)
        memset(la->buf, 0, la->cap * sizeof(double));
    la->w = 0;
}

static double la_process(Lookahead *la, double x) {
    la->buf[la->w] = x;
    size_t r;
    if (la->w >= la->delay)
        r = la->w - la->delay;
    else
        r = la->cap - la->delay + la->w;
    la->w = (la->w + 1) % la->cap;
    return la->buf[r];
}

typedef struct {
    BiquadState hp1, hp2, hp3, lp1, lp2, lp3, peak;
    SplitState split;
    BiquadState bell1, bell2;
    EnvelopeFollower detect_env, full_env;
    GainSmoother gain_smoother;
    Lookahead lookahead_audio;
} ChannelState;

struct NebulaDeesser {
    double sr;
    NebulaDeesserParams par;

    BiquadCoeffs hp_c[3], lp_c[3], pk_c;
    BiquadCoeffs split_lp_c[3];
    BiquadCoeffs bell_c[2];

    double center_freq;
    double cut_q;
    double cut_depth_db;

    ChannelState ch[2];
    int la_ok;
};

static const double BW6Q[3] = {0.5176, 0.7071, 1.9319};

static void make_hp_chain(BiquadCoeffs out[3], double f, double sr) {
    out[0] = biquad_highpass(f, BW6Q[0], sr);
    out[1] = biquad_highpass(f, BW6Q[1], sr);
    out[2] = biquad_highpass(f, BW6Q[2], sr);
}

static void make_lp_chain(BiquadCoeffs out[3], double f, double sr) {
    out[0] = biquad_lowpass(f, BW6Q[0], sr);
    out[1] = biquad_lowpass(f, BW6Q[1], sr);
    out[2] = biquad_lowpass(f, BW6Q[2], sr);
}

static double compute_gain_reduction(double det, double thr, double mx, double knee) {
    double o = det - thr;
    if (o <= -knee * 0.5)
        return 0.0;
    if (o <= knee * 0.5) {
        double k = (o + knee * 0.5) / knee;
        return -k * k * fabs(mx);
    }
    return -fabs(mx);
}

static void detect_filter(NebulaDeesser *d, int ch, int use_peak, double x, double *out) {
    ChannelState *c = &d->ch[ch];
    if (use_peak) {
        *out = biquad_process(&d->pk_c, &c->peak, x);
        return;
    }
    double h = biquad_process(&d->hp_c[0], &c->hp1, x);
    h = biquad_process(&d->hp_c[1], &c->hp2, h);
    h = biquad_process(&d->hp_c[2], &c->hp3, h);
    double l = biquad_process(&d->lp_c[0], &c->lp1, h);
    l = biquad_process(&d->lp_c[1], &c->lp2, l);
    *out = biquad_process(&d->lp_c[2], &c->lp3, l);
}

static void split_complement(NebulaDeesser *d, int ch, double x, double *lo, double *hi) {
    SplitState *sp = &d->ch[ch].split;
    double l1 = biquad_process(&d->split_lp_c[0], &sp->lp1, x);
    double l2 = biquad_process(&d->split_lp_c[1], &sp->lp2, l1);
    *lo = biquad_process(&d->split_lp_c[2], &sp->lp3, l2);
    *hi = x - *lo;
}

static double apply_bell_cut(NebulaDeesser *d, int ch, double x, double gain_lin) {
    if (gain_lin < 0.0)
        gain_lin = 0.0;
    if (gain_lin > 1.0)
        gain_lin = 1.0;
    double cut_amount = 1.0 - gain_lin;
    if (cut_amount < 1e-6)
        return x;
    ChannelState *c = &d->ch[ch];
    double b1 = biquad_process(&d->bell_c[0], &c->bell1, x);
    double b2 = biquad_process(&d->bell_c[1], &c->bell2, b1);
    return x * (1.0 - cut_amount) + b2 * cut_amount;
}

static double channel_gain(NebulaDeesser *d, int ch, double ed, double ef, double thr_db,
                           double max_red_db, int relative, double *det_db_out) {
    double dd = lin_to_db(ed);
    double fd = lin_to_db(ef);
    double di, ti;
    if (relative) {
        di = dd - fd;
        ti = thr_db - 20.0;
    } else {
        di = dd;
        ti = thr_db;
    }
    double gr = compute_gain_reduction(di, ti, max_red_db, NEBULA_KNEE_DB);
    double t = db_to_lin(gr);
    double g = gs_process(&d->ch[ch].gain_smoother, t);
    if (det_db_out)
        *det_db_out = dd;
    return g;
}

static void reset_channel_filters(ChannelState *c) {
    biquad_reset(&c->hp1);
    biquad_reset(&c->hp2);
    biquad_reset(&c->hp3);
    biquad_reset(&c->lp1);
    biquad_reset(&c->lp2);
    biquad_reset(&c->lp3);
    biquad_reset(&c->peak);
    memset(&c->split, 0, sizeof(c->split));
    biquad_reset(&c->bell1);
    biquad_reset(&c->bell2);
    c->detect_env.envelope = 0.0;
    c->full_env.envelope = 0.0;
    gs_reset(&c->gain_smoother);
    la_reset(&c->lookahead_audio);
}

void nebula_deesser_reset(NebulaDeesser *d) {
    if (!d)
        return;
    reset_channel_filters(&d->ch[0]);
    reset_channel_filters(&d->ch[1]);
}

static void rebuild_filters(NebulaDeesser *d, const NebulaDeesserParams *p) {
    double sr = d->sr;
    double mn = p->freq_min_hz;
    if (mn < 20.0)
        mn = 20.0;
    if (mn > sr * 0.49)
        mn = sr * 0.49;
    double mx = p->freq_max_hz;
    if (mx < mn + 10.0)
        mx = mn + 10.0;
    if (mx > sr * 0.49)
        mx = sr * 0.49;

    double ctr = sqrt(mn * mx);
    double det_q = ctr / fmax(mx - mn, 1.0);
    if (det_q < 0.5)
        det_q = 0.5;
    if (det_q > 6.0)
        det_q = 6.0;

    double cw = p->cut_width;
    if (cw < 0.0)
        cw = 0.0;
    if (cw > 1.0)
        cw = 1.0;
    double q_cut = 0.5 + cw * 5.5;
    if (q_cut < 0.5)
        q_cut = 0.5;
    if (q_cut > 6.0)
        q_cut = 6.0;

    double cd = p->cut_depth;
    if (cd < 0.0)
        cd = 0.0;
    if (cd > 1.0)
        cd = 1.0;
    double depth_db = -(cd * fabs(p->max_reduction_db));

    make_hp_chain(d->hp_c, mn, sr);
    make_lp_chain(d->lp_c, mx, sr);
    d->pk_c = biquad_bandpass_peak(ctr, det_q, sr);
    make_lp_chain(d->split_lp_c, ctr, sr);

    d->center_freq = ctr;
    d->cut_q = q_cut;
    d->cut_depth_db = depth_db;

    d->bell_c[0] = biquad_bell(ctr, q_cut, depth_db * 0.6, sr);
    d->bell_c[1] = biquad_bell(ctr, q_cut * 1.4, depth_db * 0.4, sr);

    double atk = p->env_attack_ms;
    double rel = p->env_release_ms;
    for (int i = 0; i < 2; i++) {
        env_set(&d->ch[i].detect_env, atk, rel, sr);
        env_set(&d->ch[i].full_env, atk, rel, sr);
        double ga = atk > 0.3 ? atk : 0.3;
        gs_set(&d->ch[i].gain_smoother, ga, rel * 1.5, sr);
    }

    double lm = p->lookahead_ms;
    if (lm < 0.0)
        lm = 0.0;
    if (lm > NEBULA_MAX_LOOKAHEAD_MS)
        lm = NEBULA_MAX_LOOKAHEAD_MS;
    la_set_delay(&d->ch[0].lookahead_audio, lm, sr);
    la_set_delay(&d->ch[1].lookahead_audio, lm, sr);
}

void nebula_deesser_set_params(NebulaDeesser *d, const NebulaDeesserParams *p) {
    if (!d || !p)
        return;
    d->par = *p;
    /* Delay buffers are sized at create() for d->sr; keep filters on that rate. */
    d->par.sample_rate_hz = d->sr;
    rebuild_filters(d, &d->par);
}

NebulaDeesser *nebula_deesser_create(double sample_rate_hz) {
    NebulaDeesser *d = (NebulaDeesser *)calloc(1, sizeof(NebulaDeesser));
    if (!d)
        return NULL;
    d->sr = sample_rate_hz;
    d->la_ok = 0;
    if (la_init(&d->ch[0].lookahead_audio, NEBULA_MAX_LOOKAHEAD_MS, sample_rate_hz) != 0)
        goto fail;
    if (la_init(&d->ch[1].lookahead_audio, NEBULA_MAX_LOOKAHEAD_MS, sample_rate_hz) != 0)
        goto fail;
    d->la_ok = 1;

    NebulaDeesserParams def = {0};
    def.sample_rate_hz = sample_rate_hz;
    def.freq_min_hz = 4000.0;
    def.freq_max_hz = 12000.0;
    def.threshold_db = -18.0;
    def.max_reduction_db = 12.0;
    def.relative_threshold = 1;
    def.use_peak_detector = 0;
    def.wide_mode = 0;
    def.cut_width = 0.35;
    def.cut_depth = 1.0;
    def.stereo_link = 0.5;
    def.lookahead_ms = 3.0;
    def.env_attack_ms = 0.5;
    def.env_release_ms = 80.0;
    nebula_deesser_set_params(d, &def);
    return d;

fail:
    la_free(&d->ch[0].lookahead_audio);
    la_free(&d->ch[1].lookahead_audio);
    free(d);
    return NULL;
}

void nebula_deesser_destroy(NebulaDeesser *d) {
    if (!d)
        return;
    la_free(&d->ch[0].lookahead_audio);
    la_free(&d->ch[1].lookahead_audio);
    free(d);
}

void nebula_deesser_process_frame(NebulaDeesser *d, double *left, double *right) {
    if (!d || !left || !right)
        return;

    double l = *left, r = *right;
    double det_l, det_r;
    detect_filter(d, 0, d->par.use_peak_detector, l, &det_l);
    detect_filter(d, 1, d->par.use_peak_detector, r, &det_r);

    double al = la_process(&d->ch[0].lookahead_audio, l);
    double ar = la_process(&d->ch[1].lookahead_audio, r);

    double el = env_process(&d->ch[0].detect_env, det_l);
    double er = env_process(&d->ch[1].detect_env, det_r);
    double fl = env_process(&d->ch[0].full_env, fabs(l));
    double fr = env_process(&d->ch[1].full_env, fabs(r));

    double lnk = d->par.stereo_link;
    if (lnk < 0.0)
        lnk = 0.0;
    if (lnk > 1.0)
        lnk = 1.0;
    double ae = (el + er) * 0.5;
    double af = (fl + fr) * 0.5;
    double ell = el * (1.0 - lnk) + ae * lnk;
    double erl = er * (1.0 - lnk) + ae * lnk;
    double fll = fl * (1.0 - lnk) + af * lnk;
    double frl = fr * (1.0 - lnk) + af * lnk;

    double gl = channel_gain(d, 0, ell, fll, d->par.threshold_db, d->par.max_reduction_db,
                             d->par.relative_threshold, NULL);
    double gr = channel_gain(d, 1, erl, frl, d->par.threshold_db, d->par.max_reduction_db,
                             d->par.relative_threshold, NULL);

    double ol, orr;
    if (d->par.wide_mode) {
        ol = apply_bell_cut(d, 0, al, gl);
        orr = apply_bell_cut(d, 1, ar, gr);
    } else {
        double lo_l, hi_l, lo_r, hi_r;
        split_complement(d, 0, al, &lo_l, &hi_l);
        split_complement(d, 1, ar, &lo_r, &hi_r);
        ol = lo_l + hi_l * gl;
        orr = lo_r + hi_r * gr;
    }

    *left = ol;
    *right = orr;
}

void nebula_deesser_process_block(NebulaDeesser *d, double *left, double *right, size_t n) {
    if (!d || !left || !right)
        return;
    for (size_t i = 0; i < n; i++)
        nebula_deesser_process_frame(d, &left[i], &right[i]);
}
