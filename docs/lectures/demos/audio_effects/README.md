# 課堂示範：音樂音響效果器（Audio Effects）

用 C 寫成的命令列音響效果器：讀入 WAV，套用一個或多個效果，輸出 WAV。
這是教師的**課堂示範程式，不是作業，不計分，也不在期末上機考的範圍內**。
目的是讓大家看到本學期學的 LCCDE、FIR／IIR 濾波、取樣率轉換與 FFT，用在真正的音樂上是什麼樣子。

所有濾波、內插與 FFT 都是自己寫的，沒有用外部 DSP 函式庫。每個原始檔開頭的註解有
數學式、實作細節與參考文獻，可以對照程式碼閱讀。

目前只有命令列版本；圖形介面之後另行提供。

## 快速上手

以下指令都在本資料夾（有 `Makefile` 的那一層）執行。
Windows 請用 VSCode 的終端機（PowerShell），環境設定見 [vscode_c_starter.md](../../../tutorials/vscode_c_starter.md)、
Makefile 的觀念見 [makefile_intro.md](../../../tutorials/makefile_intro.md)。

### 1. 編譯

```
mingw32-make
```

macOS／Linux 把 `mingw32-make` 換成 `make`（以下相同）。成功後資料夾裡會多出 `fx.exe`（macOS／Linux 為 `fx`），
過程中不應該出現任何 warning。

### 2. 看有哪些效果器

```
.\fx --list
```

macOS／Linux 與 Git Bash 寫成 `./fx --list`（以下相同）。輸出的每一列是「效果器名稱＋參數說明」；
`< >` 是必填參數，`[ ]` 是可省略的參數，等號後面是省略時的預設值。
完整的參數說明見 [docs/interface.md](docs/interface.md)。

### 3. 準備一個測試音檔

需要 16-bit PCM 的 WAV 檔。兩種來源：

- 在你的 `hw1/` 資料夾用 HW1 的 `sine_wav_gen` 產生 3 秒、440 Hz 的弦波，再把 `tone.wav` 複製過來：

  ```
  .\sine_wav_gen 44100 440 3.0 tone.wav
  ```

- 用自己的音樂：以 Audacity 匯出成「WAV（Microsoft）16-bit PCM」，或用 ffmpeg 轉檔：

  ```
  ffmpeg -i song.mp3 -ar 44100 -ac 2 -c:a pcm_s16le song.wav
  ```

把 WAV 檔放到本資料夾（和 `fx.exe` 同一層）。弦波適合用來看頻譜，音樂才聽得出效果的味道。

### 4. 執行最簡單的效果器：tremolo（震音）

```
.\fx tone.wav out.wav tremolo 5 0.8
```

| 位置 | 內容 | 意義 |
|---|---|---|
| 第 1 個 | `tone.wav` | 輸入檔 |
| 第 2 個 | `out.wav` | 輸出檔（已存在會被覆蓋） |
| 第 3 個 | `tremolo` | 效果器名稱 |
| 之後 | `5 0.8` | 該效果器的參數：每秒擺動 5 次、深度 0.8（音量在 0.2 倍與 1 倍之間變化） |

畫面上會印出輸入與輸出的格式：

```
input : tone.wav  (44100 Hz, 2 ch, 132300 frames, 3.000 s)
output: out.wav  (44100 Hz, 2 ch, 132300 frames, 3.000 s)
```

用任何播放器打開 `out.wav`（PowerShell 可以打 `start out.wav`），應該聽到原本平穩的聲音變成每秒抖動 5 次。

### 5. 每個效果器試一次

把 `song.wav` 換成你的音檔：

| 指令 | 聽到什麼 | 用到的 DSP |
|---|---|---|
| `.\fx song.wav out.wav gain -6` | 音量減半 | 乘上常數 |
| `.\fx song.wav out.wav tremolo 5 0.8` | 音量每秒抖動 5 次 | 振幅調變 |
| `.\fx song.wav out.wav eq lowpass 1000` | 變悶，高音不見 | 二階 IIR（biquad） |
| `.\fx song.wav out.wav eq highpass 2000` | 變薄，低音不見 | 二階 IIR |
| `.\fx song.wav out.wav eq lowshelf 200 0.7071 9` | 低音加重 9 dB | shelving 濾波器 |
| `.\fx song.wav out.wav echo 0.3 0.5` | 每 0.3 秒一次回音，逐次減半 | 回授 comb（LCCDE） |
| `.\fx song.wav out.wav reverb 1.5` | 像在大房間裡 | 並聯 comb ＋串接 all-pass |
| `.\fx song.wav out.wav vibrato 5 2` | 音高每秒上下晃 5 次 | 時變延遲＋內插 |
| `.\fx song.wav out.wav flanger 0.3 4 0.6` | 噴射機掃過的聲音 | 時變 comb，notch 在頻譜上移動 |
| `.\fx song.wav out.wav chorus 0.8 4` | 變厚，像多人合奏 | 三個時變延遲相加 |
| `.\fx song.wav out.wav distortion 25` | 破音 | 非線性＋ 4 倍過取樣抗混疊 |
| `.\fx song.wav out.wav stretch 1.5` | 變慢成 1.5 倍長，音高不變 | phase vocoder（STFT） |
| `.\fx song.wav out.wav pitch 5` | 升高 5 個半音，長度不變 | phase vocoder ＋重新取樣 |
| `.\fx song.wav out.wav spectrogram s.csv` | 聲音不變，另存頻譜圖資料 | 短時 FFT |

效果器可以串接，由左到右依序套用：

```
.\fx song.wav out.wav eq lowpass 4000 echo 0.3 0.5 reverb 0.8
```

`stretch`、`pitch` 與 `distortion` 計算量較大，一首幾分鐘的歌大約需要十秒左右，其餘效果器在一兩秒內完成。

### 6. 看懂錯誤與警告訊息

| 訊息 | 原因 |
|---|---|
| `tone.wav: No such file or directory` | 找不到輸入檔：檔名打錯，或檔案不在目前的資料夾 |
| `effect 'tremolo' failed. usage: tremolo <rate_Hz> <depth>` | 參數個數或範圍不對（例如只打 `tremolo 5`） |
| `unknown effect: 'xxx' (use --list)` | 效果器名稱打錯 |
| `only 16-bit PCM is supported` | 輸入檔不是 16-bit PCM，照步驟 3 重新轉檔 |
| `WARNING: 175980 samples clipped ...` | 警告，不是錯誤：輸出超過 16-bit 能表示的範圍而被削波，聲音會破掉；在前面接一個 `gain -6` 之類的把音量降下來 |

發生錯誤時不會產生輸出檔（已存在的同名檔案不會被更動）；出現削波警告時輸出檔仍會寫出。

### 7. 執行自動測試

```
mingw32-make test
```

會看到 17 項測試全部 `[PASS]`，最後一行是 `17 passed, 0 failed, 0 not implemented (total 17)`。
開頭會先印出幾行 `... failed. usage: ...`，那是「不合法參數應該被拒絕」這項測試故意觸發的訊息，屬正常現象。

每個測試都是送進弦波或脈衝，把輸出和理論值比較，例如：
殘響的衰減時間是否等於指定的 T60、升八度後 1 kHz 是否變成 2 kHz、
過取樣是否把失真的混疊成分壓下去。理論值的來源寫在 [tests/test_fx.c](tests/test_fx.c) 各測試前的註解。

### 8. 清除編譯產物

```
mingw32-make clean
```

## 檔案導覽

建議的閱讀順序是由上到下。

| 檔案 | 內容 |
|---|---|
| [src/fx_gain.c](src/fx_gain.c) | 最短的效果器，先看它了解函式的寫法 |
| [src/fx_modulation.c](src/fx_modulation.c) | tremolo（最簡單）、vibrato、flanger、chorus |
| [src/dsp_util.c](src/dsp_util.c) | 共用元件：biquad、延遲線、視窗、FIR 設計與卷積、FFT |
| [src/fx_eq.c](src/fx_eq.c) | 等化器：低通／高通／帶通／shelving |
| [src/fx_echo.c](src/fx_echo.c) | 回音：y[n] = x[n] + g·y[n−D] |
| [src/fx_reverb.c](src/fx_reverb.c) | Schroeder 殘響 |
| [src/fx_distortion.c](src/fx_distortion.c) | 失真與過取樣 |
| [src/fx_spectrogram.c](src/fx_spectrogram.c) | 短時 FFT |
| [src/fx_pitch.c](src/fx_pitch.c) | phase vocoder：變速與變調（最複雜） |
| [src/main.c](src/main.c)、[src/fx_chain.c](src/fx_chain.c)、[src/fx_table.c](src/fx_table.c) | 命令列、效果器串接、效果器登記表 |
| [src/wav.c](src/wav.c) | 16-bit PCM WAV 讀寫 |
| [tests/test_fx.c](tests/test_fx.c) | 自動測試 |
| [docs/interface.md](docs/interface.md) | 每個效果器的參數、單位、範圍與輸出長度 |

## 程式架構

```
in.wav → wav_read → audio_t → 效果 1 → audio_t → 效果 2 → … → wav_write → out.wav
```

- 取樣值為 `double`，正規化到 [-1, 1)，立體聲交錯存放：第 n 個 frame、第 c 聲道是 `data[n * ch + c]`。
- 每個效果器是一個函式 `int fx_xxx(const audio_t *in, audio_t *out, int argc, char **argv)`，
  一次處理整段音訊，輸出長度可以和輸入不同（echo、reverb 會多出尾巴，stretch 會改變長度）。
- 串接時以「下一個效果器名稱」分界，所以參數字串不能和效果器名稱相同。
- 寫檔時超出 [-1, 1) 的取樣值會被削波，`fx` 會印出被削波的個數。

## 想自己加一個效果器

1. 在 `src/` 新增 `fx_xxx.c`，照 [src/fx_gain.c](src/fx_gain.c) 的流程寫。
2. 在 [include/fx.h](include/fx.h) 宣告，在 [src/fx_table.c](src/fx_table.c) 的表格加一列。
3. 在 [tests/test_fx.c](tests/test_fx.c) 加一個測試。

Makefile 會自動編譯 `src/` 下所有 `.c` 檔，不需要修改。

## 已知限制

- 只支援 16-bit PCM WAV。
- 一次把整個檔案讀進記憶體處理，不是即時（real-time）處理。
- phase vocoder 沒有做 phase locking：`stretch`／`pitch` 的輸出振幅比輸入略小，鼓聲等暫態會變模糊。
- `distortion` 的低通用直接卷積，沒有做多相分解，速度不快。
