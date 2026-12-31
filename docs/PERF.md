# 性能实测 · 拾景 M0/M1

采样时间：2026-12-31 02:52–03:06（Asia/Hong_Kong）；构建：Release x64，`out\Release\x64\app\Shijing.App.exe`。

## 环境与口径

| 项 | 值 |
| --- | --- |
| 操作系统 | Windows 11 家庭版 中文版 10.0.26300（Build 26300） |
| CPU / 内存 | 13th Gen Intel Core i5-13500H，16 逻辑处理器 / 15.7 GB |
| 显示与 GPU | 当前 GPU 报告为 `GameViewer Virtual Display Adapter`（另有 Intel Iris Xe 与 Honor Virtual Display Device）；桌面 1493×933，Windows 缩放 100% |
| 会话状态 | **桌面已锁屏、远程/虚拟显示**；没有解锁后的 DWM 60 Hz 可见合成验证 |
| 文件 | `tests/benchdata/bench_A.jpg`、`bench_B.jpg`：4000×3000 JPEG，各约 3.1 MB（`tools/make_benchdata.py` 可重建） |
| 目标画布 | 浏览器单图（侧栏展开时约 980×577 物理像素；无侧栏网格另计）；抽屉/顶栏等占用未单独拆分 |
| 代码 | Release x64；`CanvasRenderer` 的合成交换链 `BufferCount=2`、`FlipSequential`；`Present(1,0)`；WIC Fit 解码输出约 770×577（约 1.78 MiB） |
| 热缓存/冷缓存 | 所有进程在启动前未清系统文件缓存；每个 ColdOpen 使用独立 `--no-storage` 会话；WarmSwitch 在已启动窗口内进行 |
| 时间来源 | 进程内 `std::chrono::steady_clock`：`BeginSelection` 开始→`Present` 返回成功（“提交成功”）；另记 `wall_ms` 为自动化外部观测（启动命令或输入命令到状态稳定），包含 PowerShell 与 60 ms 自动化轮询延迟 |

**口径限制**：交接书第 10 节要求“用户可见”需系统呈现跟踪或外部录屏交叉核对；当前会话锁屏，无法做外部屏幕采样。因此本报告只给“应用内提交成功”和“自动化外部观测”两类耗时，**不把 `Present` 返回当作可见耗时**。数据不能直接等同于解锁桌面上的实测用户感知延迟。

命令：

```powershell
.\tools\bench.ps1 -Scenario WarmSwitch -Samples 100 -Configuration Release
.\tools\bench.ps1 -Scenario ColdOpen -Samples 30 -Configuration Release
.\tools\bench.ps1 -Scenario FastFlip -Samples 30 -Configuration Release
```

原始数据：`out\bench\WarmSwitch.csv`、`ColdOpen.csv`、`FastFlip.csv` 与对应 `*-summary.txt`、`*-run.log`。

## 结果总览

| 场景 | n | 应用内 P50 (ms) | 应用内 P95 (ms) | 外部观测 P50 (ms) | 外部观测 P95 (ms) | 错误数 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| WarmSwitch（全部缓存命中） | 100 | 46.0 | 62.0 | 190.7 | 232.4 | 0 |
| ColdOpen（每次新进程，--open bench_A） | 30 | 55.4 | 59.0 | 535.7 | 884.3 | 0 |
| FastFlip（每组 45 次约 16 Hz 输入，3 s 窗口） | 30 | 173.1 | 501.7 | 334.1 | 667.0 | 0（最终目标全对） |

说明：
- WarmSwitch 的 100/100 次均为缓存命中（`cache_hit=1`），最终目标全部正确。
- ColdOpen 应用内耗时是 `BeginSelection→Present 成功`；外部观测从 `Start-Process` 到自动化首次读到“目标帧已提交”，包含 WinUI 3 / Windows App Runtime 初始化、窗口创建、自动化通道建立与 60 ms 轮询粒度，**不是**外部录屏的首帧可见时间。
- FastFlip 的外部观测从最后一次输入命令发出到最终目标状态稳定，包含一次自动化命令确认与轮询延迟；应用内耗时为最后一次 `select` 触发的 `BeginSelection→Present 成功`。45 次输入由自动化 60 ms tick 驱动（约 16 Hz），每个输入交替目标 A/B，最终目标为 `bench_B.jpg`；30 组全部最终目标正确、无旧错误。

### 细化耗时（同一批样本）

| 场景 | D2D 绘制 P50/P95 (ms) | `Present(1,0)` 返回 P50/P95 (ms) | 最终帧 WIC 解码耗时 (ms) |
| --- | --- | --- | --- |
| WarmSwitch | 1.09 / 1.43 | 43.40 / 59.36 | 缓存复用帧；帧内原 `decodeMs` 约 53–74 |
| ColdOpen | 0.18 / 0.35 | 0.21 / 0.28 | 由应用内总耗时 55–59 ms 含首帧解码/上传/绘制 |
| FastFlip | 1.07 / 1.54 | 170.11 / 182.64（28 组正常样本）；2 个离群组的最终 `present_ms` 仅 0.74/0.91 ms，而应用内总耗时 501.7/507.9 ms | 采用已预读的 B 帧（`cache_hit=1`）；其 `decodeMs` 约 62.3 |

FastFlip 的 30 组分布：28 组应用内耗时集中在 170–186 ms；2 组（样本 0、18）为 501.7/507.9 ms。这两组的最终 `draw_ms`/`present_ms` 很小，时间花在 `BeginSelection` 之后到最终绘制/提交之前（可能是 GPU 上传/`CreateBitmap` 阻塞或系统调度停顿；当前指标未单独记录纹理上传耗时）。错误数仍为 0、最终目标正确。

## 对照第 10 节目标

| 指标 | 目标 | 本次结果 | 判定 |
| --- | --- | --- | --- |
| 冷启动首图 | P95 ≤500 ms（外部发起文件激活→首帧方向正确可辨认） | 自动化外部观测 P95 884.3 ms；应用内首帧提交 P95 59.0 ms | **未达（按外部观测口径）；环境受限，待解锁桌面重测** |
| 清晰适屏 | P95 ≤1,000 ms（同起点到适屏采样足够） | 首帧 Fit 本身即适配采样（上表应用内 P95 59.0 ms）；未单列“清晰适屏”独立样本 | 未独立测量 |
| 已预读翻图 | P95 ≤50 ms（GPU/CPU 命中；按键→实际呈现） | 应用内 100% 缓存命中，P95 62.0 ms；D2D 绘制 P95 1.43 ms，`Present` 等待 P95 59.36 ms | **未达（差 12 ms）；瓶颈为锁屏/虚拟显示的 Present 等待** |
| 快速翻图停止 | P95 ≤200 ms（15 Hz×3 s 后最后一次输入到首帧，另报清晰帧/错图） | 应用内 P95 501.7 ms（中位 173.1 ms；28/30 在 170–186 ms；2 个上传/调度离群样本）；错图 0，错误 0 | **未达（中位达标；P95 被 2 个离群样本拉高）；需要解锁桌面复测并细分纹理上传** |
| 缩放平移 | 持续交互 60 FPS，报告帧率/帧间隔 P95/>33.3ms 帧数 | 未测量（锁屏桌面无真实屏幕采样；D2D 单帧绘制 P95 约 1.5 ms，不等于显示帧率） | 未验证 |
| 万张目录 | 打开到首屏真实缩略图可滚动可点开 P95 ≤1,000 ms | 未测量（仅 4 文件/26 文件功能检查；无 10k 目录夹具） | 未验证 |
| 空闲资源 | 静态 30 s 后观察 60 s，CPU≈0、私有工作集争取 ≤100 MiB | 未测量；ColdOpen 结束时进程私有内存约 160–200 MiB（含 WinUI/Runtime，WarmSwitch 样本见 CSV `private_mib_at_sample`） | 未验证；大图/运行时基线需单列 |

## 分析

1. **温暖切换的 CPU/GPU 绘制成本很低**：D2D 绘制 P95 1.43 ms，解码结果来自 CPU 缓存，说明 62 ms 的 P95 主要来自 `Present(1,0)` 在锁屏/虚拟显示合成环境中的等待（P95 59.36 ms），而不是解码或绘制。解锁的 60 Hz 可见桌面中该等待理论上应接近一个刷新间隔，但本次不能据此宣称达标。
2. **冷启动开销在进程/框架初始化**：应用内从发起选择到首帧 Fit 提交仅约 59 ms 级，而进程启动到自动化通道可观测 P95 884 ms，说明 WinUI 3 / Windows App Runtime 自包含启动、窗口创建和自动化通道建立是主要成本。需要进一步用启动 ETW/高精度时间戳把进程入口→窗口可见→首帧提交拆开；目前只有 `firstFrameAtMs`/外部 wall。
3. **快速翻图**：28/30 组在 170–186 ms 内提交最终目标，达到 200 ms 目标；2 组约 500 ms 的离群耗时未落在最终 `draw/present` 中，疑似纹理上传（`setFrame`/`CreateBitmap`）或系统调度停顿。下一轮应在 `setFrame`/上传前后打点，并将“自动轮询 60 ms + 16 Hz 输入驱动”的自动化开销与真实 15 Hz 系统输入区分。
4. **缓存命中率**：首次实现中预读键使用画布尚未测量时的默认目标尺寸（1800×1200），导致布局后切换全部未命中；修复为布局后已适屏帧呈现时按实际画布物理尺寸重新预读邻居，并在 `OnResizeDebounce` 刷新后补预读；修复后 WarmSwitch 100/100 命中。
5. **事件提交策略**：本次最终提交 `Present(1,0)`。尝试过 `Present(0,0)`：WarmSwitch 中位降到 4.2 ms，但双缓冲在锁屏/虚拟合成器下很快耗尽，P95 反而升至约 476 ms（周期性 Present 阻塞），因此保留 `Present(1,0)` 作为本环境更稳定的策略。真实桌面可评估异步 present/丢帧合并或增加缓冲。

## 未测量项与下一步

- 在解锁的物理桌面（1080p/4K、60 Hz、真实 GPU、无远程桌面）重测全部场景；用系统呈现跟踪或外部录屏补“用户可见耗时”。
- 补测清晰适屏首图单独分桶、10,000 张目录首屏 P95、缩放/平移 10 秒的帧率/帧间隔 P95/>33.3 ms 帧数、静态 30 s 后 60 s 的空闲 CPU/私有工作集。
- 为 `CanvasRenderer::setFrame`/纹理上传单独打点，定位 FastFlip 的两个离群样本。
- MSIX/首次安装/包注册/首次初始化时间单列。
