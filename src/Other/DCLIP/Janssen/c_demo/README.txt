Janssen declipping — C demo (流式输入 / batch OLA)
=================================================

与 MATLAB 路径一致：janssen_2.m 的 OLA + inpaintFrame_janssenInterpolation_2.m
的 LPC/Cholesky；窗函数链与 LTFAT gabwin('hann')→peak normalize→gabdual→fftshift
一致（由 gen_windows.py 生成）。

默认参数（16 kHz 单声道场景）
------------------------------
全部在 janssen_declip.c 顶部 #define，无需 .meta：

  JANSSEN_CFG_SAMPLE_RATE_HZ  16000   /* 仅日志；算法按采样点工作 */
  JANSSEN_CFG_CLIP_THETA      0.22    /* 可靠样本: |x|/32768 < theta */
  JANSSEN_CFG_LPC_ORDER       512
  JANSSEN_CFG_N_ITER          3

改削波门限：改宏或命令行  --theta 0.18

构建与运行
----------
  cd Methods/Janssen/c_demo
  make all
  make demo    # 可选：生成 ../../demo_clip.pcm（及 .meta 仅给人看）
  ./janssen_declip -w janssen_windows.bin ../../your_16k_mono.pcm out.pcm

流式说明
--------
- 程序按块读取 PCM（默认 64KB int16），再一次性做批处理 OLA。
- 嵌入式实时：环形缓冲 + 每 hop=a 采样触发一帧，见 janssen_2.m 索引公式。

数据格式
--------
- 输入/输出：小端 int16 单声道；内部 /32768.0。

验证（Python 参考与 C 同默认 theta/p/n_it）
------------------------------------------
  python3 janssen_ref.py --pcm ../../demo_clip.pcm -o /tmp/py.pcm

注意
----
- 重度削波时单帧缺失样本多，纯 C Cholesky 极慢（像“卡住”）；运行时会打印帧进度。
  可略提高 --theta 减轻削波比例，或链 LAPACK / 减小 p。
- 不需要进度可加 --quiet。
