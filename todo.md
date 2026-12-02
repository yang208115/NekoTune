# NekoTune 自研纯 C++ 音频引擎与 DSP 改造 TODO

> 借鉴 `/home/yang/project/ECHO` 音频引擎分层设计，并结合 NekoTune 自身架构优势整理：
> - NekoTune 后端本身已是独立 C++20 进程（与 QML 前端通过本地 Socket 隔离），**不照搬 ECHO 的独立音频守护进程 + JSON-RPC 拆分**，而是直接在后端内抽离**零 Qt 依赖的纯 C++20 音频引擎静态库（`nekotune_audio_engine`）**。
> - **不自研格式解码器**：默认保留精简版 FFmpeg（`libavformat / libavcodec / libavutil`）作为稳定解码基线，仅预留轻量解码抽象边界；重点自研**实时 DSP 机架（彻底移除 `libavfilter`）**与**回调驱动原生音频输出层（摆脱 `QAudioSink` + 5 ms 定时器）**，同时保留 `PcmRenderer` 混音前逐路 ReplayGain 与 SDK 3 扩展体系。
>
> 建议实施顺序：`1 → 2 → 3 → 4 / 5 / 6 → 7`（也可在 `1` 完成后先做 `3`，再推进 `2 / 4 / 5 / 6`）。

---

## 阶段一：独立纯 C++ 音频引擎底座与移除 `libavfilter`（P1）

- [ ] **1. 独立纯 C++20 音频引擎库（`nekotune_audio_engine`）与实时 DSP 机架底座**（`P1 · M–L`）
  - **现状**：
    - `backend/infrastructure/playback/pcm_dsp.*` 基于 FFmpeg `AVFilterGraph`（`abuffer → volume → 10×equalizer → alimiter → aformat → abuffersink`）实现固定单链，每次 `process()` 存在 `AVFrame` 分配/拷贝开销，调参需序列化为字符串走 `avfilter_process_command`，扩展模块与热调整顺序困难。
    - `backend/infrastructure/library/loudness_analysis.cpp` 同样仅为了 `ebur128` 滤镜而强依赖 `libavfilter`。
  - **方案**：
    - **零 Qt 依赖独立静态库**：在 `backend/` 下新建纯标准 C++20 静态库目标 `nekotune_audio_engine`（由 `nekotune_infrastructure` 链接），并在 `tests/dependency_boundaries.cmake` 增加边界检查，禁止音频引擎内部引入 Qt / SQL / Network / IPC 头文件，使核心算法与无锁链路可直接脱离 Qt 事件循环高速单测。
    - **纯 C++ 实时 `DspChain`**：用原地块处理（In-Place Block Processing）替换 `AVFilterGraph`；统一 `IDspModule` 接口（`prepare(sampleRate, maxBlockSize, channels)` / `reset()` / `processBlock(buffer, startSample, numSamples)` / `isActive()` / `hasClippingRisk()` / `latencyFrames()`），缓冲只在 `prepare` 阶段分配，音频热路径零堆分配、零字符串解析、零互斥锁等待。
    - **两段式机架拓扑**：前端为可重排效果区（EQ、卷积、压缩器、空间/声道模块等），采用 SeqLock（奇偶序列号原子计数）无锁读取最新排序；末尾固定后级栏为「Headroom 衰减 → Lookahead True-Peak 限幅 → 只读电平表」，防止用户调顺序导致削波保护失效。
    - **防撕裂参数发布**：整套 DSP 配置通过 SeqLock 或不可变快照一次性发布给渲染线程（避免多个独立 `std::atomic` 逐字段读写造成“半旧半新”参数组合）。
    - **真 Bypass 与尾音排空**：关闭后通过 15–20 ms Dry/Wet 交叉淡出并排空短暂尾音，随后完全跳过处理链直接输出干声；明确区分「关闭」与「Flat 预设」。
    - **保留既有优势与避坑**：保留 `PcmRenderer` 中**混音前逐路 ReplayGain** 的位置；后级限幅器必须保留 **3–5 ms Lookahead 环形延迟 + 4× 过采样 True-Peak 检测**（不要退化为无前瞻硬压），并将总固定延迟上报给 `PcmOutputClock`，确保 Gapless/Crossfade 边界精准。
    - **彻底移除 `libavfilter`**：将 `backend/infrastructure/library/loudness_analysis.cpp` 从 `libavfilter` 的 `ebur128` 滤镜迁移至纯 C++ EBU R128 实现或轻量 `libebur128`，随后从根目录 `CMakeLists.txt` 的 `FFMPEG` 依赖列表中移除 `libavfilter`。
  - **验收**：新增纯 C++ 引擎单测覆盖全部模块禁用时输出与干声逐样本一致、快速切换机架顺序无爆音/无撕裂；`nekotune_audio_pipeline_test`、`nekotune_replay_gain_test` 频响/响度/边界零回归；移除 `libavfilter` 后全量构建与 `tests/dependency_boundaries.cmake` 通过。

- [ ] **2. 参数化混合 EQ 与 Equalizer APO / AutoEQ 预设互通**（`P1 · M`）
  - **现状**：当前仅支持固定 10 段 1-octave Peaking 滤镜（31 Hz–16 kHz、固定 Q=1），不支持调节频点、Q 值、滤波器类型或导入外部调音曲线。
  - **方案**：
    - 在 `nekotune_audio_engine` 内基于 RBJ Audio EQ Cookbook 公式实现 6 种 Biquad 滤波器：`Peaking`、`LowShelf`、`HighShelf`、`LowPass`、`HighPass`、`Notch`；支持中心频率（20 Hz–20 kHz，受输出奈奎斯特上限约束）、Q 值、增益（±12 dB）及单段独立开关。
    - **高精度与低开销实现**：滤波器内部状态与运算采用 **`double` 精度 Transposed Direct Form II（TDF-II）**，避免高采样率（96/192 kHz）下低频段精度不足；参数过渡期增益保持逐样本线性平滑，Biquad 系数按每 32–64 样本子块重算一次（稳态零重算），避免逐样本调用三角函数。
    - **Equalizer APO 预设导入导出**：支持解析与生成 `Preamp:` 及 `Filter: ON <PK|LS|HS|LP|HP|NO> Fc ... Hz Gain ... dB Q ...` 文本格式（可直接导入社区 AutoEQ 耳机校正曲线），统计导入/跳过/不支持指令并提示警告，不覆盖已有同名预设。
    - **UI 分层与编辑体验**：保留基础面板并新增专业视图（幅频响应曲线、可拖拽频点节点、精确数值输入、A/B 对比、撤销/重做）；拖动节点时前端节流下发、释放时提交精确终值。
  - **验收**：覆盖稳态零重算系数、快速扫频/调增益无 NaN/Inf、高采样率低频稳定性、APO 格式往返解析与旧 10 段配置无缝迁移单测，以及 QML 交互测试。

---

## 阶段二：原生回调式音频输出引擎与解码边界抽象（P1）

- [ ] **3. 回调驱动原生音频输出与无锁 RingBuffer（替换 `QAudioSink` + 5 ms 定时器）**（`P1 · L`）
  - **现状**：`backend/infrastructure/playback/ffmpeg_playback_backend.cpp` 依赖 `QAudioSink` 与 5 ms `QTimer` 主动轮询推流，受限于 Qt Multimedia 封装，难以压低抖动、无法支持独占输出或硬件采样率跟随（Bit-Perfect），且实时播放路径与 `Qt6::Multimedia` 耦合。
  - **方案**：
    - **回调拉取式数据面**：在 `nekotune_audio_engine` 中建立「解码/混音生产线程 → 无锁 SPSC RingBuffer → 设备音频回调线程（Pull 模式执行 `DspChain` 并输出）」数据流；外层继续实现 `IPlaybackBackend` 并通过 `PlaybackBackendSupervisor` 接入（保留 `QtPlaybackBackend` 作为降级兜底）。
    - **跨平台原生输出底座**：引入单头文件 **`miniaudio`** 作为统一跨平台输出层（Linux 优先 PipeWire / PulseAudio / ALSA，Windows 支持 WASAPI Shared / Exclusive，macOS 支持 CoreAudio）；抽象 `IAudioOutputDevice` 接口，后续可按需接入直连 WASAPI Exclusive / ASIO / ALSA 硬件直通，同时兼容现有 `audio_output_devices.*` 与 Linux `pulse_audio_ports.*` 端口选择逻辑。
    - **严格实时回调红线**：音频回调线程严禁堆分配、互斥锁阻塞、文件/日志 I/O 及任何 Qt 对象操作；`seek` / 切歌使用 `generation` 代次隔离并清空 RingBuffer、重置有状态 DSP，杜绝旧音频残留。
    - **精准时钟与 `inputEnded` / `drained` 分离**：以音频回调真实消费帧数扣除 `DspChain` 固定延迟与输出缓冲延迟驱动 `PcmOutputClock`；严格分离解码器 EOF（`inputEnded`）与输出 RingBuffer 彻底排空（`drained`），只有 `drained` 后才触发曲目自然结束，避免尾部截断与进度跳变。
    - **直通旁路重采样与解码器解耦**：源采样率与设备采样率一致且无需混音/变速时允许跳过 `libswresample` 直通输出，为后续 Bit-Perfect / 硬件采样率跟随铺路；在 `PcmDecoder` 之上抽离轻量 `IAudioDecoder` 边界（默认仍封装精简 `libavformat / libavcodec / libavutil`，不自研解码器，同时为未来可选轻量解码器留出扩展点）。
  - **验收**：覆盖无锁 RingBuffer 边界与 `inputEnded/drained` 状态机单测；`nekotune_audio_output_test`、`nekotune_audio_pipeline_test`、`nekotune_audio_pipeline_network_test` 全量通过；实机验证 Linux（PipeWire/Pulse）与 Windows（WASAPI）长时播放、高频 seek、Gapless/Crossfade 及设备热插拔无爆音、无截断。

---

## 阶段三：效果扩展、可观测性与卷积（P2）

- [ ] **4. 内置动态、空间与声道 DSP 模块**（`P2 · M`）
  - **内容**：在 `nekotune_audio_engine` 的 `IDspModule` 机架底座之上内置轻量、零外部依赖的纯 C++ 模块，支持按需开关并参与热排序：
    - **立体声联动压缩器**：支持阈值、压缩比、Attack/Release、Soft Knee、Makeup 增益与并联混合度（`mix`），适用于夜间模式与响度收敛，实时上报峰值 `gainReductionDb`。
    - **耳机交叉馈送（Crossfeed）**：对 M/S 分解后的 Side 信号施加一阶低通衰减再混合回左右声道，缓解耳机“头中效应”。
    - **立体声声场（StereoField）**：基于 M/S 编解码提供声场宽度（Width）及中置（Mid）/ 侧边（Side）独立增益。
    - **2×2 声道矩阵（ChannelMatrix）**：支持单声道合并、左右声道互换、单侧静音与相位反转等常用路由变换。
  - **约束**：统一接入基座的 10–20 ms 开关 Crossfade 与参数平滑器，防止启停瞬间产生 click/pop；由后级统一余量与限幅器兜底防削波。
  - **验收**：各模块数值单测（压缩增益曲线、M/S 正交性、矩阵路由正确性）、开关/调参无阶跃突变及 QML 开关与参数持久化测试。

- [ ] **5. 音频信号路径透明化与实时电平／削波遥测**（`P2 · S–M`）
  - **方案**：
    - **链末只读电平表**：在固定后级末尾增加无副作用的 Peak / RMS 电平统计模块，支持按需订阅（界面隐藏时停止计算与事件推送）。
    - **模块级状态与风险汇总**：各 DSP 模块统一上报 `active`、`clippingRisk` 与核心介入指标（限幅器是否介入及其 `gainReductionDb`、压缩器 GR），通过状态快照与受控频率（如 20–30 Hz）轻量事件同步前端。
    - **端到端信号路径概览**：在播放栏或音频状态面板清晰展示「解码规格（格式/源采样率）→ 逐路 ReplayGain → 重采样/直通状态 → 活跃 DSP 机架顺序 → Headroom/限幅器 → 原生输出设备/模式/实际采样率（含 Bit-Perfect 候选与失效原因说明）」。
  - **约束**：只读观测与电平表不得反向标记“信号已被 DSP 修改”；`Flat` 预设开启时仍如实标记 `dspActive = true`，不得伪装成透明直通。
  - **验收**：直通、启用 DSP、限幅触发与采样率不匹配场景下信号路径与遥测状态一致；关闭界面后无多余 IPC 广播。

- [ ] **6. 脉冲响应（IR）分区 FFT 卷积（耳机／房间校正）**（`P2 · L`）
  - **方案**：
    - **零新增外部依赖的分区 FFT 卷积**：优先复用项目已链接的 `libavutil/tx.h`（`av_tx_init`）或轻量内置 FFT 在 `nekotune_audio_engine` 内实现频域分区卷积（Overlap-Save / Overlap-Add），避免长冲激响应下时域直卷导致的 CPU 过载。
    - **后台异步准备与原子切换**：在非音频线程读取 WAV、校验有限性、必要时重采样至当前设备采样率并归一化/应用 Trim（如 `-24` 至 `+6 dB`），生成不可变 `std::shared_ptr<const PreparedImpulse>` 后通过原子切换 + `resetEpoch` 交给音频线程，不阻塞播放。
    - **声道兼容**：支持 Mono、Stereo 与独立双声道（True Stereo / Mono-to-Stereo）IR，设置合理的 tap 上限并上报处理延迟。
  - **验收**：单位脉冲精确复原与频响一致性测试、切换 IR 无锁不卡顿、损坏文件/超限时长 fail-closed 边界测试。

---

## 阶段四：扩展生态开放（P3）

- [ ] **7. 扩展 SDK：自定义 DSP 节点注册**（`P3 · L`）
  - **目标**：在 `1` 的 `IDspModule` 接口稳定后，允许已信任的原生扩展向 NekoTune SDK 3 注册自定义实时 DSP 节点，并参与用户机架排序与开关控制。
  - **方案**：
    - SDK 3 新增 `IDspProvider` / `IDspNode` 头文件接口（纯 POD/span 浮点块处理、参数描述符与不可变快照更新），经 `HostGateway` 权限边界与独立能力注册表接入。
    - 在 `CallGuard` 与超时/异常保护机制下隔离扩展节点故障：节点输出非有限值或持续超时时自动旁路并记录诊断错误，不影响后续限幅器与主播放流程。
  - **验收**：示例原生 DSP 扩展加载、参数调节、热禁用旁路、NaN/超时自动隔离及安全模式恢复测试。

---

# NekoTune 动态音乐壁纸增强 TODO（方案 A）

> 复用 NekoTune 现有跨平台壁纸底座（`frontend/qt-qml/src/wallpaper/wallpaper_wayland.cpp`、`wallpaper_windows.cpp`、`wallpaper_manager.*`、`WallpaperContext`），在主项目内新增纯 CPU 友好离线封面模糊与内置「飞舞歌词」壁纸风格，无需重复建设 MPRIS/SMTC 与独立设置页。
>
> 建议实施顺序：`1 → 2 → 3`。

---

## 阶段一：纯 CPU 离线模糊与飞舞歌词引擎（P1）

- [ ] **1. 纯 CPU 离线封面模糊 Provider（`WallpaperBlurProvider`）**（`P1 · S–M`）
  - **现状**：`frontend/qt-qml/qml/wallpaper/Wallpaper.qml` 使用 `MultiEffect`，在纯 CPU（`GraphicsInfo.api === GraphicsInfo.Software`）下无法启用模糊。
  - **方案**：
    - 在 `frontend/qt-qml/src/wallpaper/` 新增 `wallpaper_blur_provider.h/.cpp`（`QQuickImageProvider`，提供 `image://wallpaper-blur/...`）。
    - 切歌时在后台工作线程将 `cover_url` 缩放到 ≤ 360px 宽做一次 3-pass Box/StackBlur 并缓存（同时提取主色调），通过歌曲标识 / revision 隔离迟到结果，做到逐帧 0 模糊开销。
    - 更新 `Wallpaper.qml`，在开启 `preferences.blur` 时优先消费离线模糊图，纯 CPU 与 GPU 后端一致生效。
  - **验收**：覆盖离线模糊尺寸上限、revision 防迟到、空/无效封面回退单测；`QT_QUICK_BACKEND=software` 下开启封面背景与模糊正常渲染且无逐帧重算。

- [ ] **2. 内置「飞舞歌词」壁纸风格（`flying`）与 0 FPS 休眠引擎**（`P1 · M`）
  - **现状**：内置仅有 `classic`、`vinyl`、`lyrics` 及 `theme` 扩展槽，缺少纯 CPU 友好的动态飞舞歌词与氛围微粒场景。
  - **方案**：
    - 新增轻量 C++ 状态控制器 `frontend/qt-qml/src/wallpaper/flying_lyrics_controller.h/.cpp` 与 `frontend/qt-qml/qml/wallpaper/FlyingLyricsWallpaper.qml`，直接消费 `WallpaperContext` 的 `song`、`lyrics`（LRC/KRC，支持同时间戳双语行合并）、`position`、`playbackRate`、`playing`、`updating` 与 `preferences`。
    - **飞舞歌词物理状态机**：活跃句从屏幕四周随机方向缓动飞入中心安全区，带轻微悬浮晃动、缩放与双层偏移文字阴影；切句后历史歌词转为游离态，带随机初速度与微弱旋转向四周漂移淡出，同屏总数限制 ≤ 12 条。
    - **氛围微粒与曲目卡片**：预生成轻量径向渐变贴图驱动 12~16 枚低开销氛围微粒，配清晰小封面与曲目信息卡；全场景 100% 兼容 `Software` 渲染后端（零 `MultiEffect` / 零 `ShaderEffect`）。
    - **帧率锁与 0 FPS 休眠**：单一 C++ 定时器按 `preferences.updateHz`（默认 30 Hz）推进物理、微粒与切歌过渡；`Paused` / `Stopped` 且游离歌词全部淡出、过渡结束后自动停表进入 0 FPS 休眠；尊重 `preferences.intensity` 与 `Theme.reducedMotion`。
  - **验收**：飞舞歌词状态机单测（切句流转、游离上限 ≤ 12、切歌清空、双语合并、暂停后停表 0 FPS 休眠）；`QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software` 下 QML 回归与 `qmllint` 检查通过。

---

## 阶段二：设置、画廊接入与验收（P1）

- [ ] **3. 接入壁纸设置、画廊、国际化与验收**（`P1 · S`）
  - **方案**：
    - `frontend/qt-qml/src/wallpaper/wallpaper_manager.cpp` 的 `style` 白名单新增 `"flying"`；同步 `frontend/qt-qml/CMakeLists.txt`、`resources.qrc`、`Wallpaper.qml`、`WallpaperSettings.qml`、`WallpaperGallery.qml`。
    - 同步更新 `i18n/zh.json` 与 `i18n/en.json`，保持中英键集合一致与纯文本展示。
    - Wayland 端默认保留现有 `LayerBottom` 透明叠加行为（必要时再评估是否提供 `LayerBackground` 选项）。
  - **验收**：设置页与画廊可切换并持久化 `flying` 风格；`cmake -DSOURCE_DIR="$PWD" -P tests/dependency_boundaries.cmake`、完整 CTest、`git diff --check` 通过；实机 Wayland（`niri`）视觉与 CPU 占用验收。
