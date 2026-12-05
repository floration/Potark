// Procedural audio: every sound is synthesised; nothing is loaded from disk.
#include "game.h"
#include "platform.h"
#include <atomic>
#include <string.h>

enum { SR = 44100, MAXV = 24, QN = 64 };

struct Ev { int sfx; float vol, pan; };
static Ev s_q[QN];
static std::atomic<unsigned> s_qw{0};
static unsigned s_qr;

struct Voice {
    int sfx;
    float t, vol, pan;
    float ph1, ph2, lp;
    uint32_t seed;
    bool on;
};
static Voice s_v[MAXV];
static float s_padPh[4];
static float s_padT;
static float s_master = 0.8f;
void audio_set_volume(float v) { s_master = v; }

static float noise(uint32_t &s) {
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return (s >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

void audio_play(Sfx s, float vol, float pan) {
    unsigned w = s_qw.load(std::memory_order_relaxed);
    s_q[w % QN] = {(int)s, vol, clampf(pan, -1, 1)};
    s_qw.store(w + 1, std::memory_order_release);
}

static float voice_sample(Voice &v) {
    const float dt = 1.0f / SR;
    float t = v.t, out = 0;
    switch (v.sfx) {
    case SFX_RAIL: {
        // bright zap: falling sweep + ringing harmonic + noise crack
        if (t > 0.9f) { v.on = false; return 0; }
        float f = 220 + 1800 * expf(-t * 9.0f);
        v.ph1 += f * dt;
        v.ph2 += f * 1.502f * dt;
        float env = expf(-t * 5.0f);
        float crack = noise(v.seed) * expf(-t * 40.0f);
        v.lp += (noise(v.seed) - v.lp) * 0.08f;
        out = (sinf(v.ph1 * 2 * PI) * 0.5f + sinf(v.ph2 * 2 * PI) * 0.25f) * env + crack * 0.6f + v.lp * env * 0.6f;
        break;
    }
    case SFX_KILL: {
        if (t > 1.0f) { v.on = false; return 0; }
        float env = expf(-t * 4.0f);
        float f = t < 0.08f ? 880.0f : 1318.5f;
        v.ph1 += f * dt;
        v.ph2 += f * 2.0f * dt;
        out = (sinf(v.ph1 * 2 * PI) * 0.6f + sinf(v.ph2 * 2 * PI) * 0.2f) * env;
        break;
    }
    case SFX_DIE: {
        if (t > 1.4f) { v.on = false; return 0; }
        float f = 140 * expf(-t * 1.5f) + 30;
        v.ph1 += f * dt;
        v.lp += (noise(v.seed) - v.lp) * 0.02f;
        out = (sinf(v.ph1 * 2 * PI) * 0.8f + v.lp * 2.0f) * expf(-t * 2.5f);
        break;
    }
    case SFX_BOOST: {
        if (t > 0.5f) { v.on = false; return 0; }
        float cut = 0.02f + 0.25f * expf(-t * 6.0f);
        v.lp += (noise(v.seed) - v.lp) * cut;
        out = v.lp * 1.6f * sinf(PI * minf(t / 0.5f, 1.0f));
        break;
    }
    case SFX_SPAWN: {
        if (t > 0.8f) { v.on = false; return 0; }
        float f = 300 + 600 * t;
        v.ph1 += f * dt;
        v.ph2 += f * 1.01f * dt;
        out = (sinf(v.ph1 * 2 * PI) + sinf(v.ph2 * 2 * PI)) * 0.25f * sinf(PI * t / 0.8f);
        break;
    }
    case SFX_HIT_GEOM: {
        if (t > 0.6f) { v.on = false; return 0; }
        float f = 600;
        v.ph1 += f * dt;
        out = (sinf(v.ph1 * 2 * PI) * 0.3f + noise(v.seed) * 0.3f) * expf(-t * 9.0f);
        break;
    }
    default: v.on = false; return 0;
    }
    v.t += dt;
    return out * v.vol;
}

static void fill(float *st, int frames) {
    unsigned w = s_qw.load(std::memory_order_acquire);
    while (s_qr != w) {
        Ev e = s_q[s_qr % QN];
        s_qr++;
        int slot = 0;
        float oldest = -1;
        for (int i = 0; i < MAXV; i++) {
            if (!s_v[i].on) { slot = i; oldest = 1e9f; break; }
            if (s_v[i].t > oldest) { oldest = s_v[i].t; slot = i; }
        }
        Voice &v = s_v[slot];
        memset(&v, 0, sizeof(v));
        v.on = true; v.sfx = e.sfx; v.vol = e.vol; v.pan = e.pan;
        v.seed = 0x9e3779b9u ^ (s_qr * 2654435761u);
    }
    const float dt = 1.0f / SR;
    static const float padF[4] = {55.0f, 82.41f, 110.0f, 164.81f};
    for (int i = 0; i < frames; i++) {
        float l = 0, r = 0;
        // slow ambient pad (A minor-ish fifths) breathing under the action
        s_padT += dt;
        float pad = 0;
        for (int k = 0; k < 4; k++) {
            s_padPh[k] += padF[k] * (1.0f + 0.002f * sinf(s_padT * (0.3f + k * 0.11f))) * dt;
            if (s_padPh[k] > 1) s_padPh[k] -= 1;
            pad += sinf(s_padPh[k] * 2 * PI) * (0.5f + 0.5f * sinf(s_padT * (0.07f + 0.05f * k) + k));
        }
        pad *= 0.018f;
        l += pad; r += pad;
        for (int k = 0; k < MAXV; k++) {
            Voice &v = s_v[k];
            if (!v.on) continue;
            float s = voice_sample(v);
            l += s * (1.0f - v.pan) * 0.5f;
            r += s * (1.0f + v.pan) * 0.5f;
        }
        st[i * 2] = l * 0.875f * s_master;
        st[i * 2 + 1] = r * 0.875f * s_master;
    }
}

void audio_init() { plat_audio_start(fill); }
void audio_shutdown() { plat_audio_stop(); }
