/* dsp_util.c — 共用 DSP 元件。
 *
 * 每一組函式前面的註解是數學式與參考文獻，函式本體是對應的實作。
 * 全部自己寫，沒有用外部 DSP 函式庫（FFTW、KissFFT、libsamplerate…）。
 */
#include <stdlib.h>
#include <math.h>
#include "fx.h"
#include "dsp_util.h"

/* ====================================================================
 * 二階 IIR（biquad）
 *
 * 系統函數：
 *
 *            b0 + b1 z^-1 + b2 z^-2
 *   H(z) = --------------------------
 *            a0 + a1 z^-1 + a2 z^-2
 *
 * 差分方程（係數已除以 a0）：
 *
 *   y[n] = b0 x[n] + b1 x[n-1] + b2 x[n-2] - a1 y[n-1] - a2 y[n-2]
 *
 * 係數公式（RBJ Audio EQ Cookbook，由類比原型經 bilinear transform 並做頻率預扭曲）：
 *
 *   w0 = 2π f0 / fs，  α = sin(w0) / (2Q)，  A = 10^(gain_dB / 40)（shelving 用）
 *
 *   低通     b0 = (1 - cos w0)/2   b1 =  1 - cos w0     b2 = (1 - cos w0)/2
 *            a0 = 1 + α            a1 = -2 cos w0       a2 = 1 - α
 *
 *   高通     b0 = (1 + cos w0)/2   b1 = -(1 + cos w0)   b2 = (1 + cos w0)/2
 *            a0, a1, a2 同低通
 *
 *   帶通     b0 = α                b1 = 0               b2 = -α        （峰值增益 0 dB）
 *            a0, a1, a2 同低通
 *
 *   低頻 shelving
 *            b0 =    A[(A+1) - (A-1)cos w0 + 2√A α]
 *            b1 =  2A[(A-1) - (A+1)cos w0]
 *            b2 =    A[(A+1) - (A-1)cos w0 - 2√A α]
 *            a0 =      (A+1) + (A-1)cos w0 + 2√A α
 *            a1 =  -2[(A-1) + (A+1)cos w0]
 *            a2 =      (A+1) + (A-1)cos w0 - 2√A α
 *
 *   高頻 shelving
 *            b0 =    A[(A+1) + (A-1)cos w0 + 2√A α]
 *            b1 = -2A[(A-1) + (A+1)cos w0]
 *            b2 =    A[(A+1) + (A-1)cos w0 - 2√A α]
 *            a0 =      (A+1) - (A-1)cos w0 + 2√A α
 *            a1 =   2[(A-1) - (A+1)cos w0]
 *            a2 =      (A+1) - (A-1)cos w0 - 2√A α
 *
 * 想一想：極點在哪裡？穩定條件是什麼（a1、a2 的 stability triangle）？
 * 這裡用 transposed direct form II；換成 direct form I 需要幾個狀態變數？
 *
 * 參考文獻：
 *   [1] R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter coefficients."
 *       （W3C Audio EQ Cookbook：https://www.w3.org/TR/audio-eq-cookbook/）
 *   [2] A. V. Oppenheim and R. W. Schafer, Discrete-Time Signal Processing, 3rd ed.,
 *       Sec. 6.3（IIR 的基本結構）、Sec. 7.2（bilinear transformation）。
 *   [3] U. Zölzer (ed.), DAFX: Digital Audio Effects, 2nd ed., Wiley, 2011, Ch. 2（Filters）。
 * ==================================================================== */

int biquad_design(biquad_t *bq, biquad_type_t type, double fs, double f0, double Q, double gain_db)
{
    if (f0 <= 0.0 || f0 >= fs / 2.0 || Q <= 0.0) return FX_EARG;

    double w0 = 2.0 * M_PI * f0 / fs;
    double c  = cos(w0);
    double al = sin(w0) / (2.0 * Q);
    double A  = pow(10.0, gain_db / 40.0);
    double sq = 2.0 * sqrt(A) * al;
    double b0, b1, b2, a0, a1, a2;

    switch (type) {
    case BQ_LOWPASS:
        b0 = (1 - c) / 2;  b1 = 1 - c;     b2 = (1 - c) / 2;
        a0 = 1 + al;       a1 = -2 * c;    a2 = 1 - al;
        break;
    case BQ_HIGHPASS:
        b0 = (1 + c) / 2;  b1 = -(1 + c);  b2 = (1 + c) / 2;
        a0 = 1 + al;       a1 = -2 * c;    a2 = 1 - al;
        break;
    case BQ_BANDPASS:
        b0 = al;           b1 = 0;         b2 = -al;
        a0 = 1 + al;       a1 = -2 * c;    a2 = 1 - al;
        break;
    case BQ_LOWSHELF:
        b0 =      A * ((A + 1) - (A - 1) * c + sq);
        b1 =  2 * A * ((A - 1) - (A + 1) * c);
        b2 =      A * ((A + 1) - (A - 1) * c - sq);
        a0 =           (A + 1) + (A - 1) * c + sq;
        a1 = -2 *     ((A - 1) + (A + 1) * c);
        a2 =           (A + 1) + (A - 1) * c - sq;
        break;
    case BQ_HIGHSHELF:
        b0 =      A * ((A + 1) + (A - 1) * c + sq);
        b1 = -2 * A * ((A - 1) + (A + 1) * c);
        b2 =      A * ((A + 1) + (A - 1) * c - sq);
        a0 =           (A + 1) - (A - 1) * c + sq;
        a1 =  2 *     ((A - 1) - (A + 1) * c);
        a2 =           (A + 1) - (A - 1) * c - sq;
        break;
    default:
        return FX_EARG;
    }

    /* 除以 a0，使分母首項為 1 */
    bq->b0 = b0 / a0;  bq->b1 = b1 / a0;  bq->b2 = b2 / a0;
    bq->a1 = a1 / a0;  bq->a2 = a2 / a0;
    biquad_reset(bq);
    return FX_OK;
}

void biquad_reset(biquad_t *bq)
{
    bq->z1 = bq->z2 = 0.0;   /* initial rest */
}

double biquad_tick(biquad_t *bq, double x)
{
    /* Transposed direct form II（只需兩個狀態變數）：
     *   y[n]  = b0 x[n] + z1[n-1]
     *   z1[n] = b1 x[n] - a1 y[n] + z2[n-1]
     *   z2[n] = b2 x[n] - a2 y[n]
     */
    double y = bq->b0 * x + bq->z1;
    bq->z1 = bq->b1 * x - bq->a1 * y + bq->z2;
    bq->z2 = bq->b2 * x - bq->a2 * y;
    return y;
}

/* ====================================================================
 * 延遲線（circular buffer）
 *
 * 實現 z^-D。用長度 len 的環狀緩衝區與寫入指標 w：
 *
 *   寫入：buf[w] = x[n]，w = (w + 1) mod len
 *   讀取：x[n - D] = buf[(w - 1 - D) mod len]，0 ≤ D ≤ len - 1
 *         （注意 C 的 % 對負數的行為；size_t 相減會 underflow）
 *
 * 非整數延遲 D = i + f（i 為整數部分，0 ≤ f < 1）：
 *
 *   線性內插    x(n - D) ≈ (1 - f) x[n - i] + f x[n - i - 1]
 *
 * 線性內插等於一個兩點 FIR，H(e^jω) = (1-f) + f e^-jω，高頻會衰減（f = 0.5 時 ω = π 為零點）。
 * 進階可改用 Lagrange 三次內插或一階 all-pass 內插，可以比較三者的頻率響應。
 *
 * 參考文獻：
 *   [4] T. I. Laakso, V. Välimäki, M. Karjalainen, and U. K. Laine,
 *       "Splitting the unit delay: Tools for fractional delay filter design,"
 *       IEEE Signal Processing Magazine, vol. 13, no. 1, pp. 30–60, Jan. 1996.
 *   [5] J. O. Smith III, Physical Audio Signal Processing, online book,
 *       https://ccrma.stanford.edu/~jos/pasp/ （Delay Lines、Delay-Line Interpolation）。
 * ==================================================================== */

int delay_init(delayline_t *d, size_t max_delay)
{
    d->len = max_delay + 2;                  /* 多一格給內插用 */
    d->w   = 0;
    d->buf = calloc(d->len, sizeof(double)); /* 清為 0：initial rest */
    return d->buf ? FX_OK : FX_ENOMEM;
}

void delay_free(delayline_t *d)
{
    free(d->buf);
    d->buf = NULL;
}

void delay_write(delayline_t *d, double x)
{
    d->buf[d->w] = x;
    d->w = (d->w + 1) % d->len;
}

/* 剛寫入的那一點是 D = 0。先加 len 再取餘數，避免 size_t 相減變成很大的數。 */
double delay_read(const delayline_t *d, size_t D)
{
    if (D > d->len - 1) D = d->len - 1;
    return d->buf[(d->w + d->len - 1 - D) % d->len];
}

/* 線性內插：x(n - D) ≈ (1 - f) x[n - i] + f x[n - i - 1]，D = i + f */
double delay_read_frac(const delayline_t *d, double D)
{
    if (D < 0.0) D = 0.0;
    if (D > (double)(d->len - 2)) D = (double)(d->len - 2);
    size_t i = (size_t)D;
    double f = D - (double)i;
    return (1.0 - f) * delay_read(d, i) + f * delay_read(d, i + 1);
}

/* ====================================================================
 * 視窗與 FIR（視窗法）
 *
 * 視窗（n = 0, 1, ..., N-1，令 M = N - 1）：
 *
 *   Rectangular   w[n] = 1
 *   Hann          w[n] = 0.5  - 0.5  cos(2πn/M)
 *   Hamming       w[n] = 0.54 - 0.46 cos(2πn/M)
 *   Blackman      w[n] = 0.42 - 0.5  cos(2πn/M) + 0.08 cos(4πn/M)
 *
 * 線性相位低通（長度 P，延遲 (P-1)/2）：
 *
 *            sin[ωc (n - (P-1)/2)]
 *   h[n] = ------------------------- · w[n]，  n = 0..P-1；n = (P-1)/2 時取極限值 ωc/π
 *              π (n - (P-1)/2)
 *
 * 高通可由 δ[n - (P-1)/2] - h_lp[n] 得到（P 為奇數），帶通為兩個低通相減。
 *
 * 直接卷積：
 *
 *   y[n] = Σ_{k=0}^{P-1} h[k] x[n-k]
 *
 * 每個輸出取樣值 P 次乘法。濾波器很長時改用 FFT overlap-add（HW4）。
 *
 * 參考文獻：
 *   [2] Oppenheim & Schafer, Sec. 7.5（Design of FIR Filters by Windowing）、Table 7.2。
 *   [6] F. J. Harris, "On the use of windows for harmonic analysis with the discrete
 *       Fourier transform," Proc. IEEE, vol. 66, no. 1, pp. 51–83, Jan. 1978.
 * ==================================================================== */

int window_fill(double *w, int N, window_type_t type)
{
    if (N < 1) return FX_EARG;
    double M = (N > 1) ? (double)(N - 1) : 1.0;
    for (int n = 0; n < N; n++) {
        double t = 2.0 * M_PI * n / M;
        switch (type) {
        case WIN_RECT:     w[n] = 1.0;                                        break;
        case WIN_HANN:     w[n] = 0.5  - 0.5  * cos(t);                       break;
        case WIN_HAMMING:  w[n] = 0.54 - 0.46 * cos(t);                       break;
        case WIN_BLACKMAN: w[n] = 0.42 - 0.5  * cos(t) + 0.08 * cos(2.0 * t); break;
        default: return FX_EARG;
        }
    }
    return FX_OK;
}

int fir_design_lowpass(double *h, int P, double wc, window_type_t type)
{
    if (P < 1 || wc <= 0.0 || wc > M_PI) return FX_EARG;
    int rc = window_fill(h, P, type);          /* 先把視窗放進 h，再乘上理想低通 */
    if (rc != FX_OK) return rc;

    double mid = (P - 1) / 2.0;                /* 延遲 (P-1)/2，線性相位 */
    for (int n = 0; n < P; n++) {
        double t = n - mid;
        double ideal = (fabs(t) < 1e-12) ? wc / M_PI : sin(wc * t) / (M_PI * t);
        h[n] *= ideal;
    }
    return FX_OK;
}

int fir_filter(const double *h, int P, const double *x, double *y, size_t N, int stride)
{
    /* y[n] = Σ_{k=0}^{P-1} h[k] x[n-k]，n < k 的項視為 0（initial rest） */
    for (size_t n = 0; n < N; n++) {
        double acc = 0.0;
        size_t kmax = (n < (size_t)(P - 1)) ? n : (size_t)(P - 1);
        for (size_t k = 0; k <= kmax; k++)
            acc += h[k] * x[(n - k) * (size_t)stride];
        y[n * (size_t)stride] = acc;
    }
    return FX_OK;
}

/* ====================================================================
 * FFT（radix-2）
 *
 * DFT 與 IDFT：
 *
 *   X[k] = Σ_{n=0}^{N-1} x[n] e^{-j2πkn/N}
 *   x[n] = (1/N) Σ_{k=0}^{N-1} X[k] e^{+j2πkn/N}
 *
 * Decimation-in-time：把 x[n] 分成偶數點 g[n] = x[2n] 與奇數點 h[n] = x[2n+1]，
 * 各做 N/2 點 DFT 得 G[k]、H[k]，令 W_N = e^{-j2π/N}：
 *
 *   X[k]       = G[k] + W_N^k H[k]
 *   X[k + N/2] = G[k] - W_N^k H[k]，  k = 0..N/2-1      （butterfly）
 *
 * 原地運算的做法：先做 bit-reversal 重排，再做 log2(N) 級 butterfly。
 * 運算量 (N/2) log2(N) 次複數乘法，直接計算 DFT 則是 N^2 次。
 * IFFT 可用同一個程式：把指數的正負號反過來（或先取共軛、FFT、再取共軛），最後除以 N。
 *
 * 參考文獻：
 *   [2] Oppenheim & Schafer, Sec. 9.2（Decimation-in-Time FFT Algorithms）。
 *   [7] J. W. Cooley and J. W. Tukey, "An algorithm for the machine calculation of
 *       complex Fourier series," Mathematics of Computation, vol. 19, no. 90,
 *       pp. 297–301, 1965.
 * ==================================================================== */

int fft(double *re, double *im, int N, int inverse)
{
    if (N < 1 || (N & (N - 1)) != 0) return FX_EARG;   /* N 必須是 2 的冪次 */

    /* 1. bit-reversal 重排：把索引的二進位表示前後顛倒 */
    for (int i = 1, j = 0; i < N; i++) {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            double t;
            t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }

    /* 2. log2(N) 級 butterfly：len 是這一級每個小 DFT 的長度 */
    double sign = inverse ? 1.0 : -1.0;
    for (int len = 2; len <= N; len <<= 1) {
        double ang = sign * 2.0 * M_PI / len;          /* W_len = e^{∓j2π/len} */
        double wr = cos(ang), wi = sin(ang);
        for (int i = 0; i < N; i += len) {
            double ur = 1.0, ui = 0.0;                  /* W_len^k，k 從 0 開始 */
            for (int k = 0; k < len / 2; k++) {
                int a = i + k, b = i + k + len / 2;
                double tr = re[b] * ur - im[b] * ui;    /* W^k · H[k] */
                double ti = re[b] * ui + im[b] * ur;
                re[b] = re[a] - tr;  im[b] = im[a] - ti;   /* X[k + len/2] = G[k] - W^k H[k] */
                re[a] = re[a] + tr;  im[a] = im[a] + ti;   /* X[k]         = G[k] + W^k H[k] */
                double nr = ur * wr - ui * wi;
                ui = ur * wi + ui * wr;
                ur = nr;
            }
        }
    }

    /* 3. IFFT 要除以 N */
    if (inverse)
        for (int i = 0; i < N; i++) { re[i] /= N; im[i] /= N; }
    return FX_OK;
}
