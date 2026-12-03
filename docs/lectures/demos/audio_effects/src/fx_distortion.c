/* fx_distortion.c — 失真（Distortion / Overdrive）
 *
 *   distortion <drive_dB> [oversample=4]
 *   例：distortion 20        distortion 20 1（不做過取樣，用來對照混疊）
 *
 * 無記憶非線性映射 y = f(g · x)，g = 10^(drive_dB/20)：
 *
 *   硬削波（hard clip）   f(u) = max(-1, min(1, u))
 *   軟削波（overdrive）   f(u) = tanh(u)
 *   三次軟削波            f(u) = u - u^3/3（|u| ≤ 1），±2/3（|u| > 1）
 *
 * 為什麼需要過取樣：
 *   非線性會產生諧波。輸入 cos(ω0 n) 經奇對稱的 f(·) 後出現 3ω0、5ω0、7ω0…；
 *   超過 π 的諧波會混疊回 [0, π]，變成與音高無關的雜音。
 *   例：fs = 44.1 kHz、f0 = 5 kHz，第 5 諧波 25 kHz 會折回 44.1 - 25 = 19.1 kHz，
 *   第 7 諧波 35 kHz 折回 9.1 kHz。
 *
 * 過取樣架構（O&S Fig. 4.29 的 L = M 特例）：
 *
 *   x[n] → ↑L → 低通（增益 L，截止 π/L）→ f(g·) → 低通（截止 π/L）→ ↓L → y[n]
 *
 *   升到 L·fs 後，L·fs/2 以下的諧波不會混疊；降取樣前的低通把 fs/2 以上的諧波濾掉。
 *   低通可用視窗法 FIR（dsp_util.c 的 fir_design_lowpass()），並補償其延遲。
 *   多相（polyphase）實作可以避免對補進去的零做乘法。
 *
 * 課堂示範：比較 oversample = 1 與 4 時，5 kHz 弦波輸入的輸出頻譜（看 9.1 kHz 的混疊成分）。
 *
 * 實作細節：非線性用 tanh；低通長度 P = 16L + 1（Hamming 視窗），兩次低通的延遲都補回，
 * 所以輸出與輸入等長且對齊；輸出乘 0.9 留餘裕。這裡用直接卷積，沒有做多相分解。
 *
 * 參考文獻：
 *   [2]  Oppenheim & Schafer, Discrete-Time Signal Processing, 3rd ed.,
 *        Sec. 4.6（Changing the Sampling Rate Using Discrete-Time Processing）、Sec. 4.7（Multirate）。
 *   [3]  U. Zölzer (ed.), DAFX: Digital Audio Effects, 2nd ed., Wiley, 2011,
 *        Ch. 4（Nonlinear Processing）。
 *   [11] D. T. Yeh, J. S. Abel, and J. O. Smith, "Simplified, physically-informed models of
 *        distortion and overdrive guitar effects pedals," Proc. Int. Conf. Digital Audio
 *        Effects (DAFx-07), Bordeaux, France, 2007.
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "fx.h"
#include "dsp_util.h"

int fx_distortion(const audio_t *in, audio_t *out, int argc, char **argv)
{
    double drive_db, os;
    if (argc < 1 || argc > 2) return FX_EARG;
    if (fx_arg_double(argc, argv, 0, 0.0, &drive_db) != FX_OK) return FX_EARG;
    if (fx_arg_double(argc, argv, 1, 4.0, &os)       != FX_OK) return FX_EARG;
    int L = (int)os;
    if (L < 1 || L > 16 || (double)L != os) {
        fprintf(stderr, "distortion: oversample must be an integer in 1..16\n");
        return FX_EARG;
    }

    int    ch = in->ch;
    size_t N  = in->frames;
    double g  = pow(10.0, drive_db / 20.0);
    const double level = 0.9;   /* 輸出留一點餘裕：低通後的波形可能比 tanh 的 ±1 略大 */

    if (audio_alloc(out, in->fs, ch, N) != FX_OK) return FX_ENOMEM;

    /* L = 1：不過取樣，直接套用非線性（用來對照混疊） */
    if (L == 1) {
        for (size_t i = 0; i < N * (size_t)ch; i++)
            out->data[i] = level * tanh(g * in->data[i]);
        return FX_OK;
    }

    /* 低通：視窗法 FIR，截止 π/L，長度 P = 16L + 1（奇數，延遲 (P-1)/2 = 8L 為整數） */
    int     P    = 16 * L + 1;
    int     half = (P - 1) / 2;
    size_t  NL   = N * (size_t)L;
    size_t  len  = NL + (size_t)half;          /* 後面補 half 個零，才能把延遲補回來 */
    double *h = malloc((size_t)P * sizeof(double));
    double *u = calloc(len, sizeof(double));
    double *v = calloc(len, sizeof(double));
    if (!h || !u || !v || fir_design_lowpass(h, P, M_PI / L, WIN_HAMMING) != FX_OK) {
        free(h); free(u); free(v); audio_free(out);
        return FX_ENOMEM;
    }

    for (int c = 0; c < ch; c++) {
        /* 1. ↑L：每兩點之間補 L-1 個零；乘上 L 補償補零造成的振幅下降 */
        for (size_t i = 0; i < len; i++) u[i] = 0.0;
        for (size_t n = 0; n < N; n++) u[n * (size_t)L] = L * in->data[n * ch + c];

        /* 2. 低通（內插）。fir_filter 的輸出延遲 half 點 */
        fir_filter(h, P, u, v, len, 1);

        /* 3. 非線性：在高取樣率下進行，諧波有空間可以放。
         *    v[i + half] 對應原本的時間 i；處理後放回 u，後段補零 */
        for (size_t i = 0; i < NL; i++) u[i] = tanh(g * v[i + (size_t)half]);
        for (size_t i = NL; i < len; i++) u[i] = 0.0;

        /* 4. 低通（抗混疊）：把 fs/2 以上的諧波濾掉 */
        fir_filter(h, P, u, v, len, 1);

        /* 5. ↓L：每 L 點取一點，同時補回延遲 */
        for (size_t n = 0; n < N; n++)
            out->data[n * ch + c] = level * v[n * (size_t)L + (size_t)half];
    }

    free(h); free(u); free(v);
    return FX_OK;
}
