/* fx_pitch.c — 變速／變調（Time-stretch / Pitch-shift）
 *
 *   stretch <ratio>        長度變為 ratio 倍，音高不變（2.0 = 慢一倍）
 *   pitch <semitones>      音高移動 semitones 個半音，長度不變（+12 = 高八度）
 *
 * ---------------------------------------------------------------------
 * 方法一：取樣率轉換（最簡單，但速度與音高一起變）
 *
 *   把訊號以 L/M 倍重新取樣後，仍用原本的 fs 播放：
 *   長度變成 L/M 倍，所有頻率變成 M/L 倍（像改變唱盤轉速）。
 *
 *   x[n] → ↑L → 低通（增益 L，截止 min(π/L, π/M)）→ ↓M → y[n]     （HW3／HW4 的系統）
 *
 *   半音與頻率比：β = 2^(semitones/12)。要用 L/M 逼近 1/β，L、M 可能很大，
 *   可改用非整數延遲內插（線性或 windowed-sinc）直接計算 x(n·β)。
 *
 * ---------------------------------------------------------------------
 * 方法二：Phase vocoder（長度與音高可以分開控制）
 *
 * 分析（STFT，視窗 w[n] 長度 N，分析 hop R_a）：
 *
 *   X[m, k] = Σ_{n=0}^{N-1} x[n + m R_a] w[n] e^{-j2πkn/N}
 *
 * 合成時改用 hop R_s = α R_a（α = stretch ratio），振幅不變，相位要重新累加：
 *
 *   ω_k = 2πk/N                                         第 k 個 bin 的中心頻率
 *   Δφ[m, k] = ∠X[m, k] - ∠X[m-1, k] - ω_k R_a          實際相位增量與預期值的差
 *   Δφ_p = princarg(Δφ)                                  折回 (-π, π]
 *   ω̂[m, k] = ω_k + Δφ_p / R_a                           估計的瞬時頻率
 *   ψ[m, k] = ψ[m-1, k] + R_s · ω̂[m, k]                  合成相位（ψ[0, k] = ∠X[0, k]）
 *   Y[m, k] = |X[m, k]| e^{jψ[m, k]}
 *
 * 每個 frame 做 IFFT、乘上合成視窗後以 hop R_s overlap-add：
 *
 *   y[n] = Σ_m w_s[n - m R_s] · IFFT{Y[m, ·]}[n - m R_s]
 *
 *   視窗與 hop 須滿足 overlap-add 條件（例如 Hann 視窗、hop = N/4），
 *   並除以 Σ_m w[n - m R_s] w_s[n - m R_s] 做振幅正規化。
 *
 * 變調 = 變速 + 重新取樣：
 *   先用 phase vocoder 把長度變成 β 倍（音高不變），再以取樣率轉換把長度縮回 1/β
 *   （音高變成 β 倍）。
 *
 * 想一想：為什麼直接沿用原相位會有「相位不連續」的問題、
 * N 與 hop 的選擇對暫態（鼓聲）模糊與頻率解析度的影響。
 *
 * 實作細節：N = 2048、Hann 視窗、合成 hop 固定 N/4，分析 hop = 合成 hop / ratio；
 * pitch 用方法二變速後以線性內插重新取樣（升調時先低通）。兩個聲道各自處理。
 * 已知限制：沒有做 phase locking，輸出振幅會比輸入略小、聲音略帶「相位感」（phasiness）；
 * 鼓聲之類的暫態會變模糊。改進方法見 [14]。
 *
 * 參考文獻：
 *   [12] J. L. Flanagan and R. M. Golden, "Phase vocoder,"
 *        Bell System Technical Journal, vol. 45, no. 9, pp. 1493–1509, 1966.
 *   [13] M. Dolson, "The phase vocoder: A tutorial,"
 *        Computer Music Journal, vol. 10, no. 4, pp. 14–27, 1986.
 *   [14] J. Laroche and M. Dolson, "Improved phase vocoder time-scale modification of audio,"
 *        IEEE Trans. Speech and Audio Processing, vol. 7, no. 3, pp. 323–332, 1999.
 *   [2]  Oppenheim & Schafer, Discrete-Time Signal Processing, 3rd ed.,
 *        Sec. 4.6（取樣率轉換）、Sec. 10.3（The Time-Dependent Fourier Transform）。
 *   [3]  U. Zölzer (ed.), DAFX: Digital Audio Effects, 2nd ed., Wiley, 2011,
 *        Ch. 6（Time-segment processing）、Ch. 7（Time-frequency processing）。
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "fx.h"
#include "dsp_util.h"

#define PV_N   2048          /* frame 長度（FFT 點數） */
#define PV_RS  (PV_N / 4)    /* 合成 hop：Hann 視窗、75% 重疊 */

/* 把相位折回 [-π, π) */
static double princarg(double p)
{
    return p - 2.0 * M_PI * floor((p + M_PI) / (2.0 * M_PI));
}

/* Phase vocoder：把 x（n 點，間隔 xs）的長度變成 ratio 倍，寫出 ny 點到 y（間隔 ys）。
 * 合成 hop 固定為 R_s，分析 hop R_a = R_s / ratio。
 * 每個 frame 以中心對齊：第 m 個 frame 的中心在輸入的 m·R_a、輸出的 m·R_s。 */
static int pv_stretch(const double *x, size_t n, int xs, double ratio, double *y, size_t ny, int ys)
{
    const int N = PV_N, Rs = PV_RS;
    double Ra = Rs / ratio;
    size_t M  = (size_t)(((double)n + N / 2) / Ra) + 1;       /* frame 數 */
    size_t acc_len = M * (size_t)Rs + (size_t)N;

    double *w    = malloc((size_t)N * sizeof(double));
    double *re   = malloc((size_t)N * sizeof(double));
    double *im   = malloc((size_t)N * sizeof(double));
    double *prev = calloc((size_t)N, sizeof(double));         /* 上一個 frame 的分析相位 */
    double *psi  = calloc((size_t)N, sizeof(double));         /* 合成相位 ψ[m, k] */
    double *acc  = calloc(acc_len, sizeof(double));           /* overlap-add 的累加結果 */
    double *norm = calloc(acc_len, sizeof(double));           /* Σ w² ，用來正規化振幅 */
    int rc = FX_ENOMEM;
    if (!w || !re || !im || !prev || !psi || !acc || !norm) goto done;
    window_fill(w, N, WIN_HANN);

    long a_prev = 0;
    for (size_t m = 0; m < M; m++) {
        /* 分析：取出以 m·R_a 為中心的 frame，加窗後做 FFT */
        long a = (long)floor((double)m * Ra + 0.5) - N / 2;
        for (int i = 0; i < N; i++) {
            long idx = a + i;
            re[i] = (idx >= 0 && (size_t)idx < n) ? w[i] * x[(size_t)idx * (size_t)xs] : 0.0;
            im[i] = 0.0;
        }
        fft(re, im, N, 0);

        long hop = a - a_prev;                                /* 這一步實際的分析 hop */
        for (int k = 0; k < N; k++) {
            double mag = sqrt(re[k] * re[k] + im[k] * im[k]);
            double ph  = atan2(im[k], re[k]);
            if (m == 0 || hop <= 0) {
                psi[k] = ph;                                  /* 第一個 frame 沿用原相位 */
            } else {
                double wk  = 2.0 * M_PI * k / N;              /* bin 的中心頻率 ω_k */
                double dph = princarg(ph - prev[k] - wk * (double)hop);
                double w_inst = wk + dph / (double)hop;       /* 估計的瞬時頻率 ω̂ */
                psi[k] = princarg(psi[k] + Rs * w_inst);      /* ψ[m] = ψ[m-1] + R_s ω̂ */
            }
            prev[k] = ph;
            re[k] = mag * cos(psi[k]);                        /* 振幅不變，換上新的相位 */
            im[k] = mag * sin(psi[k]);
        }

        /* 合成：IFFT、乘上合成視窗、以 hop R_s overlap-add */
        fft(re, im, N, 1);
        for (int i = 0; i < N; i++) {
            acc[m * (size_t)Rs + (size_t)i]  += w[i] * re[i];
            norm[m * (size_t)Rs + (size_t)i] += w[i] * w[i];
        }
        a_prev = a;
    }

    /* acc 的第 N/2 點對應輸出的第 0 點（frame 以中心對齊） */
    for (size_t j = 0; j < ny; j++) {
        size_t idx = j + (size_t)(N / 2);
        y[j * (size_t)ys] = (idx < acc_len && norm[idx] > 1e-6) ? acc[idx] / norm[idx] : 0.0;
    }
    rc = FX_OK;

done:
    free(w); free(re); free(im); free(prev); free(psi); free(acc); free(norm);
    return rc;
}

int fx_stretch(const audio_t *in, audio_t *out, int argc, char **argv)
{
    double ratio;
    if (argc != 1 || fx_arg_double(argc, argv, 0, 1.0, &ratio) != FX_OK) return FX_EARG;
    if (ratio < 0.25 || ratio > 4.0) {
        fprintf(stderr, "stretch: ratio must be in 0.25..4\n");
        return FX_EARG;
    }

    size_t ny = (size_t)floor((double)in->frames * ratio + 0.5);
    if (audio_alloc(out, in->fs, in->ch, ny) != FX_OK) return FX_ENOMEM;

    /* 每個聲道各自做一次 phase vocoder */
    for (int c = 0; c < in->ch; c++) {
        int rc = pv_stretch(in->data + c, in->frames, in->ch, ratio, out->data + c, ny, in->ch);
        if (rc != FX_OK) { audio_free(out); return rc; }
    }
    return FX_OK;
}

int fx_pitch(const audio_t *in, audio_t *out, int argc, char **argv)
{
    double semitones;
    if (argc != 1 || fx_arg_double(argc, argv, 0, 0.0, &semitones) != FX_OK) return FX_EARG;
    if (semitones < -24.0 || semitones > 24.0) {
        fprintf(stderr, "pitch: semitones must be in -24..24\n");
        return FX_EARG;
    }

    /* 變調 = 變速 + 重新取樣：
     *   1. phase vocoder 把長度變成 β 倍（音高不變）
     *   2. 每隔 β 點讀一點，長度縮回原長，所有頻率變成 β 倍 */
    double beta = pow(2.0, semitones / 12.0);
    size_t N    = in->frames;
    size_t nt   = (size_t)floor((double)N * beta + 0.5);

    enum { P = 65, HALF = (P - 1) / 2 };
    double h[P];
    double *t = calloc(nt + HALF + 2, sizeof(double));   /* 變速後的訊號（後面補零） */
    double *f = calloc(nt + HALF + 2, sizeof(double));   /* 低通後的訊號 */
    if (!t || !f || audio_alloc(out, in->fs, in->ch, N) != FX_OK) {
        free(t); free(f);
        return FX_ENOMEM;
    }
    /* β > 1 時第 2 步是降取樣，先用截止 π/β 的低通防止混疊 */
    if (beta > 1.0) fir_design_lowpass(h, P, M_PI / beta, WIN_HAMMING);

    int rc = FX_OK;
    for (int c = 0; c < in->ch && rc == FX_OK; c++) {
        for (size_t i = 0; i < nt + HALF + 2; i++) t[i] = 0.0;
        rc = pv_stretch(in->data + c, N, in->ch, beta, t, nt, 1);
        if (rc != FX_OK) break;

        const double *src = t;
        if (beta > 1.0) {
            fir_filter(h, P, t, f, nt + HALF, 1);
            src = f + HALF;                              /* 補回 FIR 的延遲 */
        }

        /* 線性內插讀取 src(n·β) */
        for (size_t n = 0; n < N; n++) {
            double pos = (double)n * beta;
            size_t i   = (size_t)pos;
            double fr  = pos - (double)i;
            double s0  = (i     < nt) ? src[i]     : 0.0;
            double s1  = (i + 1 < nt) ? src[i + 1] : 0.0;
            out->data[n * in->ch + c] = (1.0 - fr) * s0 + fr * s1;
        }
    }

    free(t); free(f);
    if (rc != FX_OK) audio_free(out);
    return rc;
}
