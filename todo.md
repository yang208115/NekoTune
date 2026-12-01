# NekoTune DSP 改造 TODO

> 借鉴 `/home/yang/project/ECHO` 音频引擎设计并结合 NekoTune 现有架构（`PcmRenderer` 混音前逐路 ReplayGain、FFmpeg 解码、SDK 3 扩展体系）整理的 DSP 改造清单。
>
> 建议实施顺序：`1 → 2 → 3 / 4 / 5 → 6`。

---

## 阶段一：核心底座与参数化 EQ（P1）

- [ ] **1. 纯 C++ 实时 DSP 引擎底座与可重排机架**（`P1 · M–L`）
  - **现状**：`backend/infrastructure/playback/pcm_dsp.*` 基于 FFmpeg `AVFilterGraph`（`abuffer → volume → 10×equalizer → alimiter → aformat → abuffersink`）实现固定单链，每次 `process()` 存在 `AVFrame` 分配/拷贝开销，调参需序列化为字符串走 `avfilter_process_command`，扩展模块与热调整顺序困难。
  - **方案**：
    - 用纯 C++ 原地块处理（In-Place Block Processing）`DspChain` 替换 `AVFilterGraph`；统一 `IDspModule` 接口（`prepare(sampleRate, maxBlockSize, channels)` / `reset()` / `processBlock(buffer, startSample, numSamples)` / `isActive()` / `hasClippingRisk()`），缓冲只在 `prepare` 阶段分配，音频热路径零堆分配、零字符串解析、零互斥锁等待。
    - **两段式机架拓扑**：前端为可重排效果区（EQ、卷积、压缩器、空间/声道模块等），采用 SeqLock（奇偶序列号原子计数）无锁读取最新排序；末尾固定后级栏为「Headroom 衰减 → Lookahead True-Peak 限幅 → 只读电平表」，防止用户调顺序导致削波保护失效。
    - **防撕裂参数发布**：整套 DSP 配置通过 SeqLock 或不可变快照一次性发布给渲染线程（避免多个独立 `std::atomic` 逐字段读写造成“半旧半新”参数组合）。
    - **真 Bypass 与尾音排空**：关闭后通过 15–20 ms Dry/Wet 交叉淡出并排空短暂尾音，随后完全跳过处理链直接输出干声；明确区分「关闭」与「Flat 预设」。
    - **保留既有优势与避坑**：保留 `PcmRenderer` 中**混音前逐路 ReplayGain** 的位置；后级限幅器必须保留 **3–5 ms Lookahead 环形延迟 + 4× 过采样 True-Peak 检测**（不要退化为无前瞻硬压），并将固定延迟上报给 `PcmOutputClock`，确保 Gapless/Crossfade 边界精准。
  - **验收**：全部模块禁用时输出与干声逐样本一致；快速切换机架顺序无爆音、无撕裂；`nekotune_audio_pipeline_test` 与 `nekotune_replay_gain_test` 频响、响度及边界零回归。

- [ ] **2. 参数化混合 EQ 与 Equalizer APO / AutoEQ 预设互通**（`P1 · M`）
  - **现状**：当前仅支持固定 10 段 1-octave Peaking 滤镜（31 Hz–16 kHz、固定 Q=1），不支持调节频点、Q 值、滤波器类型或导入外部调音曲线。
  - **方案**：
    - 基于 RBJ Audio EQ Cookbook 公式实现 6 种 Biquad 滤波器：`Peaking`、`LowShelf`、`HighShelf`、`LowPass`、`HighPass`、`Notch`；支持中心频率（20 Hz–20 kHz，受输出奈奎斯特上限约束）、Q 值、增益（±12 dB）及单段独立开关。
    - **高精度与低开销实现**：滤波器内部状态与运算采用 **`double` 精度 Transposed Direct Form II（TDF-II）**，避免高采样率（96/192 kHz）下低频段精度不足；参数过渡期增益保持逐样本线性平滑，Biquad 系数按每 32–64 样本子块重算一次（稳态零重算），避免逐样本调用三角函数。
    - **Equalizer APO 预设导入导出**：支持解析与生成 `Preamp:` 及 `Filter: ON <PK|LS|HS|LP|HP|NO> Fc ... Hz Gain ... dB Q ...` 文本格式（可直接导入社区 AutoEQ 耳机校正曲线），统计导入/跳过/不支持指令并提示警告，不覆盖已有同名预设。
    - **UI 分层与编辑体验**：保留基础面板并新增专业视图（幅频响应曲线、可拖拽频点节点、精确数值输入、A/B 对比、撤销/重做）；拖动节点时前端节流下发、释放时提交精确终值。
  - **验收**：覆盖稳态零重算系数、快速扫频/调增益无 NaN/Inf、高采样率低频稳定性、APO 格式往返解析与旧 10 段配置无缝迁移单测，以及 QML 交互测试。

---

## 阶段二：效果扩展、可观测性与卷积（P2）

- [ ] **3. 内置动态、空间与声道 DSP 模块**（`P2 · M`）
  - **内容**：在 `IDspModule` 机架底座之上内置轻量、零外部依赖的纯 C++ 模块，支持按需开关并参与热排序：
    - **立体声联动压缩器**：支持阈值、压缩比、Attack/Release、Soft Knee、Makeup 增益与并联混合度（`mix`），适用于夜间模式与响度收敛，实时上报峰值 `gainReductionDb`。
    - **耳机交叉馈送（Crossfeed）**：对 M/S 分解后的 Side 信号施加一阶低通衰减再混合回左右声道，缓解耳机“头中效应”。
    - **立体声声场（StereoField）**：基于 M/S 编解码提供声场宽度（Width）及中置（Mid）/ 侧边（Side）独立增益。
    - **2×2 声道矩阵（ChannelMatrix）**：支持单声道合并、左右声道互换、单侧静音与相位反转等常用路由变换。
  - **约束**：统一接入基座的 10–20 ms 开关 Crossfade 与参数平滑器，防止启停瞬间产生 click/pop；由后级统一余量与限幅器兜底防削波。
  - **验收**：各模块数值单测（压缩增益曲线、M/S 正交性、矩阵路由正确性）、开关/调参无阶跃突变及 QML 开关与参数持久化测试。

- [ ] **4. DSP 信号路径透明化与实时电平／削波遥测**（`P2 · S–M`）
  - **方案**：
    - **链末只读电平表**：在固定后级末尾增加无副作用的 Peak / RMS 电平统计模块，支持按需订阅（界面隐藏时停止计算与事件推送）。
    - **模块级状态与风险汇总**：各 DSP 模块统一上报 `active`、`clippingRisk` 与核心介入指标（限幅器是否介入及其 `gainReductionDb`、压缩器 GR），通过状态快照与受控频率（如 20–30 Hz）轻量事件同步前端。
    - **信号路径概览**：在播放栏或 DSP 面板清晰展示「解码规格 → 逐路 ReplayGain → 混音/重采样 → 活跃 DSP 机架顺序 → Headroom/限幅器 → 音频输出（含是否未经 DSP 修改的透明直通标记）」。
  - **约束**：只读观测与电平表不得反向标记“信号已被 DSP 修改”。
  - **验收**：直通、启用、限幅触发三种状态下信号路径与遥测状态一致；关闭界面后无多余 IPC 广播。

- [ ] **5. 脉冲响应（IR）分区 FFT 卷积（耳机／房间校正）**（`P2 · L`）
  - **方案**：
    - **零新增外部依赖的分区 FFT 卷积**：直接复用项目已链接的 FFmpeg `libavutil/tx.h`（`av_tx_init`）实现频域分区卷积（Overlap-Save / Overlap-Add），避免长冲激响应下时域直卷导致的 CPU 过载。
    - **后台异步准备与原子切换**：在非音频线程读取 WAV、校验有限性、必要时重采样至当前设备采样率并归一化/应用 Trim（如 `-24` 至 `+6 dB`），生成不可变 `std::shared_ptr<const PreparedImpulse>` 后通过原子切换 + `resetEpoch` 交给音频线程，不阻塞播放。
    - **声道兼容**：支持 Mono、Stereo 与独立双声道（True Stereo / Mono-to-Stereo）IR，设置合理的 tap 上限并上报处理延迟。
  - **验收**：单位脉冲精确复原与频响一致性测试、切换 IR 无锁不卡顿、损坏文件/超限时长 fail-closed 边界测试。

---

## 阶段三：扩展生态开放（P3）

- [ ] **6. 扩展 SDK：自定义 DSP 节点注册**（`P3 · L`）
  - **目标**：在 `1` 的 `IDspModule` 接口稳定后，允许已信任的原生扩展向 NekoTune SDK 3 注册自定义实时 DSP 节点，并参与用户机架排序与开关控制。
  - **方案**：
    - SDK 3 新增 `IDspProvider` / `IDspNode` 头文件接口（纯 POD/span 浮点块处理、参数描述符与不可变快照更新），经 `HostGateway` 权限边界与独立能力注册表接入。
    - 在 `CallGuard` 与超时/异常保护机制下隔离扩展节点故障：节点输出非有限值或持续超时时自动旁路并记录诊断错误，不影响后续限幅器与主播放流程。
  - **验收**：示例原生 DSP 扩展加载、参数调节、热禁用旁路、NaN/超时自动隔离及安全模式恢复测试。
