# DRB — 去混响（谱减法）

## 布局

- 头文件：`include/zzztAudio_algorithm/zzztAudio_drb_process.h`
- 实现：`src/DRB/zzztAudio_drb_process.c`
- 参数加载：`drb_config_load_from_file`（`[Basic]` + `[DRB]`，与 DES/AFC 相同机制）
- 演示：`src/DRB/main.c`（**10 ms** 帧流式 I/O，对齐 `src/DES/main.c`）

## 配置（`audio_param.txt`）

- **`[Basic]`**：`SampleRate`、`Channel`（demo 要求 **16000** 与 **1**，与当前 STFT 内核一致）。
- **`[DRB]`**：`drb_bypass`、`drb_strength`（0..1）、`drb_noise_smooth`（噪声谱平滑系数，约 0.7..0.995）。

命令行 `--bypass`、`--strength` 可覆盖配置文件中的 bypass / strength。

## 算法与延迟

- 内部仍为 **512 点 STFT 窗 + 256 hop**；流式与 `dereverb_spectral_process` 在 `end_input` + `drain` 后与整段处理**数值等价**（总输出样点数 = 总输入样点数）。
- 非 bypass 时约 **32 ms @ 16 kHz** 后才有首批输出。

## 构建

```bash
cd src/DRB && make
```

（链接 `../zzztAudio_param_load.c`。）

## 用法

```bash
./drb_demo --config ../../audio_param.txt --input ../../test/demo_vocal_reverb.pcm --output ../../test/output_file/drb_output.pcm
./drb_demo --strength 0.35
./drb_demo --bypass
```

输入/输出：**PCM16LE** 裸数据，与 `[Basic]` 中采样率、通道一致（当前仅支持 16 kHz 单声道）。
