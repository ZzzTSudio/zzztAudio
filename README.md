# zzztAudio音频算法库

## 算法一览

| 模块 | 作用 |
|------|------|
| **DynEQ** | 高/低通与架式滤波 + 多段参量 EQ；部分频段可开动态增益范围。 |
| **DRC** | 单带动态：门、扩展、压缩、限幅、makeup；检波可选 peak / RMS。 |
| **MultiDyn** | 4 个分频点切成 5 带，每带独立压缩阈、ratio、输出增益。 |
| **NS（RNNoise）** | RNNoise 宽带降噪；配置文件里键名是 `ns_*`。 |
| **NS（WebRTC）** | WebRTC 噪声抑制，`policy` 控制强度。 |
| **AGC** | WebRTC 自动增益：模式、目标电平、压缩增益、可选数字限幅。 |
| **VAD** | Silero ONNX 判语音；可对非语音段静音。 |
| **AEC** | WebRTC 回声消除；先送远端参考再处理近端（8 k / 16 k，10 ms）。 |
| **AFC** | 啸叫抑制：谱域检测 + 多陷波。 |
| **DES** | 去齿音（Nebula），在设定频段内按包络压增益。 |
| **TD** | 单频或双频音检测（如拨号音），带确认/释放帧计数。 |
| **DRB** | 谱域去混响；流式实现有固定分析延迟（约 32 ms @16 k）。 |
| **RVB** | 分区 FFT 卷积混响（流式）；帧长固定 10 ms，IR 可为 f32 单声道 raw 或内置合成。 |
| **PS** | SoundTouch 变调，`pitch_ctl` 为半音。 |
| **RS** | 重采样与声道数变换。 |
| **MS2PLC** | 丢包隐藏（FFT 类 PLC），按帧标记是否丢包。 |

## 参数（`audio_param.txt`）

分节与模块对应：`[Basic]` 采样率、声道；`[DynEQ]`、`[DRC]`、`[MultiDyn]`、`[NS]`、`[WebRTCNS]`、`[AGC]`、`[VAD]`、`[AEC]`、`[DES]`、`[AFC]`、`[TD]`、`[DRB]`、`[RVB]`、`[PS]`、`[RS]`、`[PLC]`。

- **DynEQ**：节内键前缀为 `dyneq_*`（与示例文件一致）。各段 `enable`、频率、`q`、静态增益；动态段 `dyn_enable`、`dyn_ctl`（动态范围，dB）。架式等有 `oct` 等项，见文件。  
- **DRC**：`drc_detector`、`drc_stereo_link`；门/扩展/压缩/限幅各自的阈、dB knee、attack/release、ratio、range；`drc_makeup_gain_db`。  
- **MultiDyn**：`multidyn_crossover*` 分频；`multidyn_attack_ms` / `release_ms`；各 `bandN_threshold_db`、`ratio`、`gain_db`。  
- **NS**：`ns_enable`、`ns_bypass`。  
- **WebRTCNS**：`webrtc_ns_enable`、`webrtc_ns_bypass`、`webrtc_ns_policy`。  
- **AGC**：`agc_mode`、`agc_target_level_dbfs`、`agc_compression_gain_db`、`agc_limiter_enable` 等。  
- **VAD**：`vad_threshold`、`vad_*_ms` 窗长与最短语音/静音、`vad_mute_non_speech`、`vad_model_path`。  
- **AEC**：`aec_delay_ms`、`aec_skew`、`aec_bypass`。  
- **DES**：处理频带上下限、阈、最大衰减、`lookahead` 与包络 attack/release、立体声联动等。  
- **TD**：`td_mode`（单/双频）、两路频率、`td_threshold_dbfs`、`confirm` / `release` 帧数。  
- **DRB**：`drb_strength`、`drb_noise_smooth`。  
- **RVB**：`rvb_bypass`、`rvb_mix`；可选 `rvb_ir_path`（little-endian float32 单声道 IR；留空则用内置 IR）。采样率、声道与 `[Basic]` 一致；帧长固定 10 ms，不由参数表配置。参数在 `src/RVB/main.c` 中从 `audio_param.txt` 加载。  
- **PS**：`ps_pitch_ctl`（半音，通常负数压低）。  
- **RS**：源/目标采样率、声道数、`rs_bypass`。  
- **PLC**：`plc_buffer_ms`；其余默认见 `ms2_plc_process.h` 宏（过渡延迟、最大补偿时长、能量衰减等）。

键名与取值以仓库内 `audio_param.txt` 为准；各模块在 `*_config_load_from_file`（或等价 demo 内加载逻辑）中只解析自己关心的键。

## API 形态

完整函数表与结构体字段以各头文件为准：`zzztAudio_drc_process.h`、`zzztAudio_DEQ_process.h`、`zzztAudio_Multidrc_process.h`、`rnnoise_ns_process.h`、`webrtc_ns_process.h`、`webrtc_agc_process.h`、`silero_VAD_process.h`、`zzztAudio_aec_process.h`、`zzztAudio_afc_process.h`、`zzztAudio_des_process.h`、`zzztAudio_td_process.h`、`zzztAudio_drb_process.h`、`zzztAudio_reverb_process.h`、`zzztAudio_ps_process.h`、`zzztAudio_resample_process.h`、`ms2_plc_process.h`。
