# zzztAudio音频算法库

## 算法一览

| 模块 | 作用 |
|------|------|
| **DynEQ** | 动态EQ模块：结合了传统EQ与动态EQ的功能，包含高/低通 + 架式滤波 + 多段参量 EQ。 |
| **DRC** | 动态模块：包含压缩器、扩展器、噪声门、限幅器、增益补偿；检波可选 peak / RMS两种标准。 |
| **MultiDyn** | 多段动态模块：5频段的压缩器，每带独立压缩阈、ratio、输出增益。 |
| **NS（RNNoise）** | AI降噪模块：RNNoise降噪算法。 |
| **NS（WebRTC）** | 传统降噪模块：WebRTC 降噪算法，policy 控制强度。 |
| **NS（GTCRN）** | AI 降噪模块：GTCRN降噪算法，内部16ms处理，依赖ONNX。 |
| **AGC** | 传统音量自动增益模块：WebRTC AGC算法，模式、目标电平、压缩增益、可选数字限幅。 |
| **VAD** | AI静音检测模块：Silero vad算法，转onnx，对非语音段静音。 |
| **AEC** | 传统回声消除模块：WebRTC AEC 1代算法（需保证有参考帧）。 |
| **AEC3** | 传统回声消除模块：WebRTC AEC 3代算法（需保证有参考帧）。 |
| **AFC** | 传统啸叫抑制模块：谱域检测 + 多陷波。 |
| **DES** | 传统齿音抑制模块：去齿音算法（Nebula），在设定频段内按包络压增益。 |
| **TD** | 传统TONE音检测模块：单频或双频音检测（如拨号音），带确认/释放帧计数。 |
| **DRB** | 传统去混响模块：谱域去混响；流式实现有固定分析延迟（约 32 ms @16 k）。 |
| **RVB** | 传统混响模块：FFT卷积混响，IR 可为 f32 单声道 raw 或内置合成。 |
| **PS** | 传统变调模块：SoundTouch 变调，pitch_ctl为半音。 |
| **RS** | 传统重采样模块：重采样与声道数变换。 |
| **MS2PLC** | 传统丢包隐藏模块：Mediastreamer2 丢包隐藏（FFT 类 PLC），按帧标记是否丢包。 |
| **WebRTCPLC** | 传统丢包隐藏模块：WebRTC NetEQ 的 Expand + Merge，按帧标记是否丢包（非回声消除）。 |

## 参数  `audio_param.txt`

- **DynEQ**：节内键前缀为 `dyneq_*`（与示例文件一致）。各段 `enable`、频率、`q`、静态增益；动态段 `dyn_enable`、`dyn_ctl`（动态范围，dB）。架式等有 `oct` 等项，见文件。  
- **DRC**：`drc_detector`、`drc_stereo_link`；门/扩展/压缩/限幅各自的阈、dB knee、attack/release、ratio、range；`drc_makeup_gain_db`。  
- **MultiDyn**：`multidyn_crossover*` 分频；`multidyn_attack_ms` / `release_ms`；各 `bandN_threshold_db`、`ratio`、`gain_db`。  
- **NS**：`ns_enable`、`ns_bypass`。  
- **WebRTCNS**：`webrtc_ns_enable`、`webrtc_ns_bypass`、`webrtc_ns_policy`。  
- **GtcrnNs**：`gtcrn_ns_bypass`、`gtcrn_ns_model_path`（ONNX 路径；空则 demo 使用默认 `test/models/gtcrn_simple.onnx`）。采样率/声道/帧长由算法固定为 16 kHz、单声道、16 ms，与 `[Basic]` 中项无关。ONNX 动态库置于 `lib/`（与 VAD 相同）。构建：`cd src/NS/GTCRN && make`，生成 `gtcrn_ns_demo`（`--config` / `--input` / `--output` / `--bypass`）。  
- **AGC**：`agc_mode`、`agc_target_level_dbfs`、`agc_compression_gain_db`、`agc_limiter_enable` 等。  
- **VAD**：`vad_threshold`、`vad_*_ms` 窗长与最短语音/静音、`vad_mute_non_speech`、`vad_model_path`。  
- **AEC**：`aec_delay_ms`、`aec_skew`、`aec_bypass`。  
- **AEC3**：`aec3_delay_ms`（与 AEC 相同语义的 ref/mic 帧对齐）、`aec3_buffer_delay_ms`（传入 AEC3 内部 buffer delay）、`aec3_bypass`。构建与离线验证：`cd src/AEC3 && make`，可执行文件 `aec3_demo`（`--self-test`、`--mic` / `--ref` / `--output` 与 AEC 一致）。  
- **DES**：处理频带上下限、阈、最大衰减、`lookahead` 与包络 attack/release、立体声联动等。  
- **TD**：`td_mode`（单/双频）、两路频率、`td_threshold_dbfs`、`confirm` / `release` 帧数。  
- **DRB**：`drb_strength`、`drb_noise_smooth`。  
- **RVB**：`rvb_bypass`、`rvb_mix`；可选 `rvb_ir_path`（little-endian float32 单声道 IR；留空则用内置 IR）。采样率、声道与 `[Basic]` 一致；帧长固定 10 ms，不由参数表配置。参数在 `src/RVB/main.c` 中从 `audio_param.txt` 加载。  
- **PS**：`ps_pitch_ctl`（半音，通常负数压低）。  
- **RS**：源/目标采样率、声道数、`rs_bypass`。  
- **PLC / MS2PLC**：`plc_buffer_ms`；其余默认见 `ms2_plc_process.h` 宏（过渡延迟、最大补偿时长、能量衰减等）。构建：`cd src/PLC/MS2PLC && make`，生成 `plc_demo`。  
- **WebRTCPLC**：`webrtc_plc_bypass`。构建：`cd src/PLC/WEBRTCPLC && make`，生成 `webrtc_plc_demo`；默认输入/丢包标记与 MS2PLC 相同（`test/demo_music_loss.pcm`、`test/demo_music_loss.txt`），输出 `test/output_file/webrtc_plc_output.pcm`。
