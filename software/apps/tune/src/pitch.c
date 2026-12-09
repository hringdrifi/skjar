#include "pitch.h"

#include <math.h>
#include <string.h>

#define YIN_THRESHOLD   0.15    /* これより小さくなった最初の谷を周期にする */
#define YIN_ACCEPT      0.35    /* どこもこれより小さくならなければ、音の高さはないとする */

void pitch_init(pitch_t *p)
{
    memset(p, 0, sizeof *p);
}

void pitch_push(pitch_t *p, const int16_t *samples, int count)
{
    for (int i = 0; i < count; i++) {
        float v = samples[i] / 32768.0f;
        /* 4 つの移動平均（12 kHz と 24 kHz で 0、5 kHz で半分くらい。2 kHz までの基音はほぼそのまま） */
        p->raw[p->raw_pos % PITCH_RAW_BUF] = 0.25f * (v + p->tap[0] + p->tap[1] + p->tap[2]);
        p->raw_pos++;
        p->tap[2] = p->tap[1];
        p->tap[1] = p->tap[0];
        p->tap[0] = v;
        if (!p->half) {
            p->half_value = v;
            p->half = 1;
            continue;
        }
        p->half = 0;
        /* 2 つの平均：24 kHz にする（12 kHz より上の音を弱める、簡単な低域通過も兼ねる） */
        p->buf[p->pos % PITCH_BUF] = 0.5f * (p->half_value + v);
        p->pos++;
        if (p->filled < PITCH_BUF)
            p->filled++;
    }
}

pitch_result_t pitch_estimate(pitch_t *p, double gate_db)
{
    pitch_result_t r = { false, 0.0, 0.0, -120.0 };
    const int n = PITCH_WINDOW + PITCH_TAU_MAX;
    if (p->filled < (uint32_t)n)
        return r;

    /* 最後の n サンプルを並べ直し、直流を引く */
    static float x[PITCH_WINDOW + PITCH_TAU_MAX];
    uint32_t start = p->pos - (uint32_t)n;
    double mean = 0.0;
    for (int i = 0; i < n; i++) {
        x[i] = p->buf[(start + (uint32_t)i) % PITCH_BUF];
        mean += x[i];
    }
    mean /= n;
    double energy = 0.0;
    for (int i = 0; i < n; i++) {
        x[i] -= (float)mean;
        energy += (double)x[i] * x[i];
    }
    double rms = sqrt(energy / n);
    r.level_db = rms > 1e-6 ? 20.0 * log10(rms) : -120.0;
    if (r.level_db < gate_db)
        return r;

    /* 差の関数 d(τ) = Σ (x[j] − x[j+τ])²。窓の中だけで足す */
    const int tau_min = (int)(PITCH_RATE / PITCH_MAX_HZ);
    float *d = p->d;
    d[0] = 1.0f;
    double running = 0.0;
    for (int tau = 1; tau <= PITCH_TAU_MAX; tau++) {
        float s = 0.0f;
        const float *a = x, *b = x + tau;
        for (int j = 0; j < PITCH_WINDOW; j++) {
            float e = a[j] - b[j];
            s += e * e;
        }
        /* 累積平均で割る（cumulative mean normalized difference） */
        running += s;
        d[tau] = running > 0.0 ? (float)(s * tau / running) : 1.0f;
    }

    /* しきい値より下がった最初の谷。なければ一番深い谷 */
    int best = -1;
    for (int tau = tau_min; tau <= PITCH_TAU_MAX; tau++) {
        if (d[tau] < YIN_THRESHOLD) {
            while (tau + 1 <= PITCH_TAU_MAX && d[tau + 1] < d[tau])
                tau++;
            best = tau;
            break;
        }
    }
    if (best < 0) {
        best = tau_min;
        for (int tau = tau_min + 1; tau <= PITCH_TAU_MAX; tau++)
            if (d[tau] < d[best])
                best = tau;
        if (d[best] >= YIN_ACCEPT)
            return r;
    }
    if (best >= PITCH_TAU_MAX)          /* 範囲の端：もっと低い音かもしれない */
        return r;

    /* 48 kHz のままの音で、周期（2 × best）のまわりだけ差の関数を計算し直し、谷の底を放物線で補う
     * （1 サンプルより細かく。正規化する前の差で補うほうが正確：YIN の論文の 5 章） */
    /* 窓は 50 ms か、周期の 4 つ分の長いほう（低い音は周期が少ししか入らず、雑音に負けやすいので） */
    static float y[PITCH_RAW_BUF];
    const int c2 = 2 * best;
    const int w2 = 2 * PITCH_WINDOW > 4 * c2 ? 2 * PITCH_WINDOW : 4 * c2;
    const int n2 = w2 + c2 + 4;
    if ((uint32_t)n2 > p->raw_pos || n2 > PITCH_RAW_BUF)
        return r;
    uint32_t start2 = p->raw_pos - (uint32_t)n2;
    for (int i = 0; i < n2; i++)
        y[i] = p->raw[(start2 + (uint32_t)i) % PITCH_RAW_BUF];
    double dd[7];
    for (int k = 0; k < 7; k++) {
        int tau = c2 - 3 + k;
        double s = 0.0;
        for (int j = 0; j < w2; j++) {
            double e = (double)y[j] - y[j + tau];
            s += e * e;
        }
        dd[k] = s;
    }
    int m = 1;
    for (int k = 2; k < 6; k++)
        if (dd[k] < dd[m])
            m = k;
    double t2 = c2 - 3 + m;
    double den = dd[m - 1] - 2.0 * dd[m] + dd[m + 1];
    if (den > 1e-12)
        t2 += 0.5 * (dd[m - 1] - dd[m + 1]) / den;
    double t = t2 / 2.0;
    r.hz = PITCH_RATE / t;
    r.clarity = 1.0 - d[best];
    r.voiced = r.hz >= PITCH_MIN_HZ && r.hz <= PITCH_MAX_HZ;
    return r;
}

note_t note_from_hz(double hz, double a4)
{
    static const char letters[12] = { 'C', 'C', 'D', 'D', 'E', 'F', 'F', 'G', 'G', 'A', 'A', 'B' };
    static const bool sharps[12] = { 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0 };
    note_t n;
    double m = 69.0 + 12.0 * log2(hz / a4);
    n.midi = (int)floor(m + 0.5);
    n.cents = (m - n.midi) * 100.0;
    int pc = ((n.midi % 12) + 12) % 12;
    n.letter = letters[pc];
    n.sharp = sharps[pc];
    n.octave = (int)floor(n.midi / 12.0) - 1;
    return n;
}

double note_hz(int midi, double a4)
{
    return a4 * pow(2.0, (midi - 69) / 12.0);
}
