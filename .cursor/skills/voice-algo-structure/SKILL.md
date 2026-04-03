---
name: voice-algo-structure
description: Guides embedded frame-based streaming voice/audio algorithm layout in C (Config/State/Runtime, process.c, PCM harness main). Use when adding or refactoring zzztAudio *\_process.h/c, real-time-style offline PCM tests, int16 interleaved I/O, init/process/uninit APIs, or matching DRC/PS module patterns in this repo.
---

# 嵌入式流式语音算法代码规范（zzztAudio）

在为本仓库或其它嵌入式流式语音项目编写/改写算法时，按下列分层与契约实现。

## 1. 头文件（`*_process.h`）结构

参考 `include/zzztAudio_algorithm/zzztAudio_drc_process.h`，推荐顺序与要点：

1. **Include guard**：建议一致使用 `ZZZTAUDIO_<ALGO>_PROCESS_H`。
2. **标准头**：`stdbool.h`、`stddef.h`、`stdint.h` 等按实际需要；若可能被 C++ 调用，包一层 `extern "C" { ... }`（见 `zzztAudio_ps_process.h`）。
3. **算法枚举/常量**：与模式、固定帧长相关的 `typedef enum`、`#define` 放在配置结构之前。
4. **配置子结构**：按功能拆成小型 `struct`（如 gate/compressor），主配置 `XxxConfig` 聚合 `sample_rate`、`frame_ms`、`channel_count`、`bypass`、`frame_samples` 及算法参数。
5. **运行时隐藏**：`struct XxxRuntime;` 前向声明；实现细节仅在 `.c` 中定义 `struct XxxRuntime { ... }`。
6. **状态结构 `XxxState`**：包含 `XxxConfig config`、流缓冲指针（如 `int16_t *pcm_frame`、`float *work_frame`）、`struct XxxRuntime *runtime`。由 `init` 分配、`uninit` 释放。
7. **对外 API（命名建议）**  
   - `void xxx_config_reset(XxxConfig *config, int sample_rate, int frame_ms);` — 清零并填合理默认，最后推导 `frame_samples`。  
   - `int xxx_config_load_from_file(XxxConfig *config, const char *path);` — 与 `audio_param.txt` 等约定一致时返回 0。  
   - `int xxx_init(XxxState *state, const XxxConfig *config);` — 失败返回非 0；成功则状态可用。  
   - `size_t xxx_process(XxxState *state, size_t samples_read);` — 见下文契约。  
   - `void xxx_uninit(XxxState *state);` — 幂等、可重复调用安全（先判空）。

## 2. 实现文件（`*_process.c`）结构

参考 `src/DRC/zzztAudio_drc_process.c`：

1. **Include 顺序**：对应头、`zzztAudio_param_load.h`（若用统一参数加载）、再系统/库头。
2. **内部类型**：`typedef struct { ... } XxxChannelRuntime` 等与通道/阶段相关的静态结构；`struct XxxRuntime { ... }` 完整定义在此文件，不写入 `.h`。
3. **静态工具函数**：解析配置字符串、clamp、单位换算等一律 `static`，避免污染全局符号。
4. **`xxx_process` 契约**  
   - 输入：`samples_read` 为本帧实际读入的 **交错 int16 样点总数**（= 帧内样点数 × 通道数，或最后一帧不足时的实际个数）。  
   - 处理：**原地**写入 `state->pcm_frame`（读入与输出同一缓冲区）。  
   - `bypass` 或无效果时：直接返回 `samples_read`，不改写或无需改写缓冲区。  
   - 错误：`state`/runtime/缓冲非法时返回 `0`；正常完成时 **返回值必须等于 `samples_read`**，便于 harness 断言。

## 3. 流式离线验证 `main.c`（PCM 文件）

参考 `src/DRC/main.c`，整体流程：

1. 默认采样率、帧长、配置文件与输入输出 PCM 路径可用宏定义。
2. 解析 `--config` / `--input` / `--output` / `--bypass` / `--help`。
3. `xxx_config_reset` → `xxx_config_load_from_file` → 可选覆盖 `bypass` → `xxx_init`。
4. 以二进制读写打开输入/输出；失败时先 `uninit` 再返回。

**核心读写循环（必须与 DRC 行为一致）**：

```c
total_frame_samples = state.config.frame_samples * (size_t)state.config.channel_count;
while (1) {
	size_t samples_read = fread(state.pcm_frame, sizeof(int16_t), total_frame_samples, input_file);
	size_t samples_written;

	if (samples_read == 0) {
		break;
	}

	if (xxx_process(&state, samples_read) != samples_read) {
		fprintf(stderr, "Error: processing failed.\n");
		break;
	}

	samples_written = fwrite(state.pcm_frame, sizeof(int16_t), samples_read, output_file);
	if (samples_written != samples_read) {
		fprintf(stderr, "Error: failed to write PCM output.\n");
		break;
	}

	if (samples_read < total_frame_samples) {
		break;
	}
}
```

含义简述：

- 每轮按「整帧」请求读取；**最后一帧可不足**，仍调用 `process` 处理实际 `samples_read` 个样点。
- 用 `process` 返回值与 `samples_read` 严格相等检测算法失败。
- 写回长度与读入长度一致，保证文件样点数对齐。
- `samples_read < total_frame_samples` 时结束循环（已处理尾帧）。

## 4. 数据与帧约定

- **格式**：原始 PCM，`int16_t`，**交错**（channel0, channel1, … 重复）。
- **帧长**：`frame_samples = sample_rate * frame_ms / 1000`（由配置归一化函数统一计算并校验非 0）。
- **浮点中间域**：若内部用 float/double，与 int16 边界转换集中在一处（如 DRC 中 ±1.0 与 `float_to_int16`），避免散落截断。

## 5. 算法块长大于 I/O 量子（累积缓冲）

**思路**：对外仍按配置里的 **I/O 量子**（例如 10 ms，`total_frame_samples`）`fread`；算法内部若必须按 **更大块**（例如 16ms、20ms、32ms、40 ms等）处理，则在 `main.c`（或 `State` 内）维护 **累积缓冲区**：每读满一小段就 `memcpy` 到缓冲，仅当已攒够 `block_samples` 时再调用一次 `xxx_process_block`（或等价 API），写出与本次处理相同样点数的输出。

**常见错误**：第一次只读到 10 ms，却用 `if (samples_read < block_samples) break;` —— 会立刻退出，永远凑不满大块。必须用 **`filled` 累计已攒样点数**，在 `filled >= block_samples` 时再处理。

**嵌入式注意**：大块缓冲避免用过大 VLA；优先 `malloc`/`init` 分配，或 `static`/模块内固定上限数组，并做越界检查。

**尾块**：流结束时若 `filled < block_samples`，须在产品上明确策略：**补零凑满再处理**、**丢弃残余**、或 **提供处理变长尾块的 API**；三种择一并在注释中写清。

**参考骨架（演示 10 ms 读、40 ms 处理；`block_samples` 应为 `total_frame_samples` 的整数倍）**：

```c
const size_t quantum_samples =
    state.config.frame_samples * (size_t)state.config.channel_count; /* 如 10 ms */
const size_t block_samples = quantum_samples * 4U; /* 如 40 ms，按算法改倍数 */
int16_t *block_in = /* malloc(block_samples) 或 State 内缓冲 */;
int16_t *block_out = /* 同上 */;
size_t filled = 0;

while (1) {
	size_t n = fread(state.pcm_frame, sizeof(int16_t), quantum_samples, input_file);

	if (n == 0) {
		break;
	}

	memcpy(block_in + filled, state.pcm_frame, n * sizeof(int16_t));
	filled += n;

	while (filled >= block_samples) {
		if (xxx_process_block(&state, block_in, block_out, block_samples) != block_samples) {
			fprintf(stderr, "Error: processing failed.\n");
			goto cleanup;
		}
		if (fwrite(block_out, sizeof(int16_t), block_samples, output_file) != block_samples) {
			fprintf(stderr, "Error: failed to write PCM output.\n");
			goto cleanup;
		}
		filled -= block_samples;
		if (filled > 0) {
			memmove(block_in, block_in + block_samples, filled * sizeof(int16_t));
		}
	}

	if (n < quantum_samples) {
		break; /* 尾帧不足一个 I/O 量子 */
	}
}
/* 若 filled != 0：按「尾块策略」处理，勿静默丢样点 */
```

**与第 3 节的关系**：第 3 节是「量子 = 算法块长」时的最简循环；本节是「量子 < 算法块长」时的 **适配层**。算法仍建议在 `*_process.c` 内封装块处理，`main` 只负责读、攒、调、写。

## 6. 自检清单

- [ ] `.h` 仅暴露 Config、State、Runtime 不透明指针与最小 API。  
- [ ] `frame_samples`、通道数在 `config_reset`/`normalize` 中一致推导。  
- [ ] `init` 失败路径不泄漏已分配内存。  
- [ ] `process(0)` 安全且与文档一致。  
- [ ] `main.c` 中 `fread`/`xxx_process`/`fwrite` 长度一致，并处理尾帧与 I/O 错误。  
- [ ] 若使用累积缓冲：`block_samples` 为 `quantum_samples` 的整数倍，并明确 EOF 时残余 `filled` 的处理方式。


新增算法时，在同等目录结构下复制上述模式并替换前缀与算法字段即可保持仓库内一致性。
