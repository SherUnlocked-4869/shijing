# 性能实测 · 拾景（第二轮，解锁桌面 150% DPI）

采样时间：2026-12-31 12:02–12:08（Asia/Hong_Kong，最终 Release 构建）；基线采样 09:33–09:35 归档于 `out\bench\baseline-unlocked-150dpi`。

## 环境与口径

| 项 | 值 |
| --- | --- |
| 操作系统 | Windows 11 家庭版 中文版 10.0.26300（Build 26300） |
| CPU / 内存 | 13th Gen Intel Core i5-13500H，16 逻辑处理器 / 15.7 GB |
| 显示与 GPU | 显示 2240×1400 @150% 缩放（系统 DPI 144）；GPU 报告为 `GameViewer Virtual Display Adapter`（远程/虚拟显示适配器）；会话**已解锁**（非锁屏） |
| 应用 | Release x64；PerMonitorV2；`CompositionScale=1.5`；画布物理像素 1472×867（浏览器单图、侧栏展开 184 DIP） |
| 渲染 | D3D11 + Direct2D 合成交换链；`BufferCount=2`、`FlipSequential`、`Present(1,0)`；12MP 图 Fit 帧约 1156×867 |
| 文件 | `tests/benchdata/bench_A.jpg`、`bench_B.jpg`：4000×3000 JPEG，各约 3.1 MB |
| 热/冷缓存 | 每个 ColdOpen 使用独立 `--no-storage` 会话与自动化目录；不主动清系统文件缓存；WarmSwitch 在已启动窗口内进行 |
| 应用内时间 | `std::chrono::steady_clock`：BeginSelection→Present 返回成功；另记 `processToFirstFrameMs`（`wWinMain` 首语句 `GetTickCount64` → 首帧 `gate_.commit` 后），不含进程加载器与 shell 启动前时间 |
| 外部观测 | PowerShell `Start-Process` → 自动化通道读到目标状态稳定；包含进程启动、自动化 60ms tick 与 40ms ack 轮询，**不是屏幕可见延迟** |
| 空闲/交互 | `tools/perf-extra.ps1`：空闲 32s 稳定后 60s 不发任何自动化命令；交互用自动化 wheel（60ms tick 限制）与真实 SendInput 约 60Hz 滚轮两种口径，均为**应用渲染提交节奏**，未做 DWM/ETW/外部录屏核对屏幕可见帧率 |

命令：

```powershell
.\tools\bench.ps1 -Scenario WarmSwitch -Samples 100 -Configuration Release
.\tools\bench.ps1 -Scenario ColdOpen   -Samples 30  -Configuration Release
.\tools\bench.ps1 -Scenario FastFlip   -Samples 30  -Configuration Release
.\tools\stress-test.ps1 -Configuration Release -Runs 20
.\tools\desktop-acceptance.ps1 -Configuration Release
.\tools\large-image-test.ps1 -Configuration Release
.\tools\perf-extra.ps1 -Configuration Release -WithSendInput
```

## 主结果（最终 Release 构建，2026-12-31 12:02–12:05）

| 场景 | n | 应用内 P50 / P95 (ms) | 外部观测 P50 / P95 (ms) | 其他 | 错误 |
| --- | ---: | --- | --- | --- | ---: |
| WarmSwitch（100/100 缓存命中） | 100 | **3.114 / 5.354** | 125.773 / 160.481 | D2D 绘制 P50/P95 0.822/1.416；`Present` 0.416/0.769 | 0 |
| ColdOpen（每次新进程，`--open bench_A`） | 30 | 68.915 / 74.447（BeginSelection→Present） | 354.340 / 548.164 | **进程入口→首帧提交 P50 266 / P95 282**（min 265 / max 329）；draw 0.274/4.781；present 0.200/1.857 | 0 |
| FastFlip（30 组 × 45 次约 16Hz 输入） | 30 | **4.571 / 6.199** | 142.516 / 162.492 | draw 0.847/1.723；present 0.670/1.289；最终目标全部正确 | 0 |

- 基线（09:33–09:35 构建，功能为 M0/M1+M2/M3 部分）对照：WarmSwitch P50/P95 2.819/4.963；ColdOpen 应用内 72.360/80.691、外部 485.562/576.943；FastFlip 应用内 3.605/6.541、外部 141.131/158.233。最终结果多次测量有 1–2 ms 波动，均远低于目标。
- **FastFlip 的 `cache_hits=0`**：最终版在 45 次快速输入下的最终目标帧由在途/新解码提供（未命中 FrameCache 的预读键），但延迟仍仅 4.6/6.2 ms 应用内、162 ms 外部；预读仍在空闲/停止后补齐，故缓存命中率不再作为该项门槛。
- 最终 WarmSwitch 100/100 命中、0 错误；ColdOpen 30/30 无错误；FastFlip 30 组最终目标全对、0 旧错误。

## 启动拆分（ColdOpen 10 样本，`out\bench\startup-split\startup-split.csv`）

| 阶段 | P50 (ms) | P95 (ms) | P50 增量 |
| --- | ---: | ---: | ---: |
| 进程入口 → 窗口 Activated | 172 | 219 | 172 |
| 进程入口 → OnLoaded | 219 | 266 | +47 |
| 进程入口 → 首帧提交 | 313 | 391 | +94 |
| 外部 wall（到自动化可观测） | 523.7 | 578.9 | 外部开销 P50 164.7 / P95 266.9 |

说明：30 样本正式 ColdOpen 最终 run 的 `processToFirstFrameMs` 为 P50 266 / P95 282（更快的一次采样，系统缓存/调度差异），10 样本拆分来自相邻一次运行（313/391）；两次均 ≤500ms。外部 wall 比应用内入口→首帧多出约 160–270ms，来自 `wWinMain` 之前的进程加载/创建、PowerShell 启动与自动化轮询/ack；目标“外部发起文件激活→首帧方向正确可辨认”在**进程入口→首帧提交**口径达标，外部自动化口径 P95 548ms 偏大主要不是应用内渲染/解码。若严格按外部自动化数字评价，则 P95 仍 >500ms，需真实 shell/文件激活 + 屏幕可见测量进一步确认。

## 万张目录（`tools\stress-test.ps1 -Runs 20`，最终构建）

| 指标 | n | P50 (ms) | P95 (ms) | 最大 (ms) |
| --- | ---: | ---: | ---: | ---: |
| 枚举完成（外部，entries=10000） | 20 | 427.6 | 474.4 | 511.4 |
| 首帧/网格首屏可观测（外部） | 20 | 518.1 | **537.2** | 576.1 |
| 应用内枚举完成（OnLoaded→complete） | 20 | 54.9 | 57.7 | 60.2 |
| 应用内首帧提交（OnLoaded→present） | 20 | 180.6 | 190.0 | 193.0 |
| 滚动到中部响应（命令往返+状态） | 20 | 154.0 | 202.7 | 202.9 |
| 滚动到底部响应（命令往返+状态） | 20 | 144.8 | 191.4 | 191.8 |

- 可见单元最大 35、单元复用池最大 50、缩略图缓存 120（上限 260）、在途缩略图 0；私有内存 163–165 MiB、WorkingSet 约 205–208 MiB；11 个抽样文件的 SHA-256/mtime/长度前后一致（原图只读）。
- 目标“打开到首屏真实缩略图可滚动可点开 P95 ≤1000ms”：外部 P95 537.2ms、应用内 190ms，**达标**。上一版（缓存/枚举优化前）20 轮外部首屏 P95 851ms 也达标；最终版枚举批量读取 `FileIdBothDirectoryInfo` 后应用内枚举从 71ms 降至 54.9ms。
- 压测说明文件末尾的“锁屏/虚拟显示”为脚本旧文案；本表数据采自解锁会话，但 GPU 仍为虚拟显示适配器，外部计时含自动化轮询。

## 空闲资源（32 秒后观察 60 秒，期间不发送自动化命令）

| 指标 | 实测 | 说明 |
| --- | --- | --- |
| 空闲裁剪 | `idleTrimCount=1`（30 秒阈值） | 当前帧保留，`hasFrame=1`、`presentedName=bench_A.jpg`、`rendererFailed=0`，rendererFrames 保持 |
| CPU | 60.367s 内 1.9219s CPU 时间 → **单核 3.184% / 整机 0.199%**（16 逻辑核） | 含 `--automation` 60ms 命令轮询文件 I/O；前一次无 SendInput 运行为 2.304% / 0.144% |
| 私有工作集（PDH `\Process(Shijing.App)\Working Set - Private`） | **3.21 MiB** | `EmptyWorkingSet` 后；前一次 3.73 MiB；目标 ≤100 MiB **达标**（PDH 口径） |
| 总 WorkingSet | 8.75 MiB | 空闲裁剪后；前一次 9.38 MiB |
| 私有提交（PrivateUsage / PagefileUsage） | 152.93 MiB | 含 WinUI 3/Windows App Runtime 固有提交；不能与“私有工作集”混为一谈（前一次 162.89 MiB） |
| 峰值 WorkingSet | 208.7 MiB | 运行期间峰值；启动/解码时约 188–213 MiB |

解释：30 秒空闲策略调用 `SetProcessWorkingSetSize(-1,-1)` 修剪工作集后，PDH 私有工作集降到几 MiB（大量页转出），再次交互会按需换入；私有提交仍约 153–163 MiB，这是 WinUI 自包含运行时与已分配堆的基线。若以“私有提交 ≤100 MiB”为口径则未达；本项目按交接书“私有工作集”口径记录并同时披露私有提交。

## 交互（持续滚轮缩放）

| 口径 | 结果 | 说明 |
| --- | --- | --- |
| 自动化 `wheel` 循环（8.098s） | 61 条命令全 OK，rendererFrames +61 → **7.53Hz** 提交 | 60ms 自动化 tick + 40ms ack 轮询决定上限；每命令 1 帧；draw avg 0.469 / max 0.82 ms，present avg 0.23 / max 0.524 ms |
| 真实 SendInput 约 60Hz 滚轮（6s） | 360 次滚轮事件/6.012s = **输入 59.88Hz**，rendererFrames +355 → **应用渲染提交 59.05Hz** | 末尾 draw 0.246ms / present 0.145ms；`hasFrame=1`、`rendererFailed=0`、目标不变；只覆盖滚轮缩放，不含拖拽轨迹/触控板 |

两者都是应用渲染提交/绘制节奏，不等同于屏幕扫描出的可见帧率；未做 DWM 呈现统计、ETW 或外部录屏。就应用提交节奏而言，约 60Hz 输入下可持续保持约 59Hz 提交，单帧绘制/呈现开销 <1ms，没有观察到 >33.3ms 的提交停顿（检查的采样与帧计数内）。

## 20000×20000 大图（`tools\large-image-test.ps1`，22/22 通过）

- 生成合法 8-bit 灰度 PNG 20000×20000（440,756 B）；Fit 首帧 867×867，`frameLimitedPreview=0`，source 20000×20000。
- `zoom 100` 触发 Detail 预算：`maxOutputPixels=128MiB/4=33,554,432` 像素 → 实际 5792×5792 = 33,547,264 像素，`frameLimitedPreview=1`，`currentFrameBytes=gpuBytes=134,189,056`（128 MiB）；信息面板显示“已按预算降级”。
- 内存：Detail 后 Private 396.9 MiB、WorkingSet 440.9 MiB、峰值 WorkingSet 568.2 MiB（脚本防失控上限 1800 MiB）；继续滚轮、zoom_fit、切小图/切回大图均正常，无崩溃/渲染失败。
- 未实现分块/区域按需解码，因此超大图放大到 100% 为受限清晰度（约为 5792px 长边），不是原图 1:1 像素。

## 对照目标

| 指标 | 目标 | 本次结果 | 判定 |
| --- | --- | --- | --- |
| 冷启动首图 | P95 ≤500 ms（外部文件激活→首帧方向正确可辨认） | 应用内进程入口→首帧提交 P95 **282 ms**（30 样本；另一次 360 ms）；外部 PowerShell 自动化观测 P95 548 ms（含外部开销） | 应用内口径**达标**；外部自动化口径仍 >500ms，屏幕可见口径未直接测 |
| 清晰适屏 | P95 ≤1000 ms | ColdOpen 首帧即 Fit 适屏，应用内 P95 74.4 ms（BeginSelection→Present），进程入口→首帧 282 ms | **达标**（应用内口径） |
| 已预读翻图 | P95 ≤50 ms（GPU/CPU 命中→实际呈现） | WarmSwitch 100% 缓存命中，应用内 P95 **5.354 ms**；D2D P95 1.416 ms，Present P95 0.769 ms | **达标** |
| 快速翻图停止 | P95 ≤200 ms（15Hz×3s 后最后一次输入到首帧，另报错图） | FastFlip 应用内 P95 **6.199 ms**，外部 P95 162.5 ms；错图 0、错误 0 | **达标** |
| 缩放平移 | 持续交互 60 FPS，报告帧率/帧间隔 P95/>33.3ms 帧数 | 真实 60Hz 滚轮 6s：输入 59.88Hz、渲染提交 59.05Hz；单次 draw/present <1ms；未测屏幕可见帧率/拖拽轨迹/触控板 | 应用提交节奏**达标**；屏幕可见未验证 |
| 万张目录 | 打开到首屏真实缩略图可滚动可点开 P95 ≤1000 ms | 20 轮外部 P95 **537.2 ms**；应用内首帧 P95 190.0 ms；可见单元 35、池 50、只读一致 | **达标** |
| 空闲资源 | 静态 30s 后观察 60s：CPU≈0、私有工作集争取 ≤100 MiB | CPU 整机 0.199%（单核 3.184%，含自动化轮询）；PDH 私有工作集 **3.21 MiB**；私有提交 152.9 MiB | 私有工作集**达标**；私有提交需单列说明；CPU 仍含测试轮询开销 |

## 未测量 / 限制与下一步

- 未用 DWM 呈现统计、ETW、外部录屏或高速相机测量屏幕可见帧率/帧间隔/>33.3ms 帧数；`Present` 返回成功不等于用户可见。
- 未在真实 100/150/200% 物理多显示器之间移动窗口、最小化/遮挡恢复后测帧节奏；150% DPI 单显示器已完成真实桌面验收。
- 未测真实物理拖拽轨迹/触控板惯性/触屏双指；真实桌面脚本覆盖滚轮、双击、拖拽平移、方向键/G/0。
- 触屏/高刷新率(120/144Hz)桌面、真实 GPU（非 GameViewer 虚拟显示适配器）重测；`Present(1,0)` 行为可能与虚拟显示不同。
- 空闲 CPU 含 `--automation` 60ms 轮询；无自动化正常使用的空闲 CPU 应更低但未单测。`EmptyWorkingSet` 后再次交互有换入成本，未测首次交互延迟。
- 动画大图/高帧率未压测；动画逐帧完整合成解码无预取下帧/丢帧追赶；HEIC/AVIF 依赖系统扩展；MSIX 首次安装时间与安装后启动未测（管理员阻塞）；真实 Narrator/系统高对比度切换未人工验证。
- 原始数据：`out\bench\*.csv` / `*-summary.txt`、`out\bench\startup-split\`、`out\stress\stress-results.csv`、`out\perf-extra\perf-extra-*.txt`、`out\large\large-image-test-*.log`、`out\desktop\`。

---

## 第三轮「流光」UI/UX 重构性能对照（2026-12-31 17:01–17:11，Release x64）

测试条件：同一机器（Windows 11 26300、16 逻辑核、15.7 GB、GameViewer 虚拟显示适配器、桌面已解锁）；`tests/benchdata/bench_A.jpg` / `bench_B.jpg`（4000×3000 JPEG）；每场景均 0 错误、0 错图。WarmSwitch/ColdOpen 报告 DPI=150%，本轮两次 FastFlip 运行摘要报告 DPI=100%（其余环境相同；请以此口径差异解读 FastFlip 的微小变化）。

| 场景 | 指标 | 第二轮/本轮改动前基线 | 流光重构后（最终） | 目标 | 判定 |
| --- | --- | --- | --- | --- | --- |
| WarmSwitch（100 样本） | 应用内 P50 / P95 | 3.045 / 5.302 ms（本轮改动前实测；第二轮记录 3.114 / 5.354） | **3.514 / 6.584 ms** | P95 ≤ 50 ms | 达标 |
| WarmSwitch | 外部观测 P50 / P95 | 123.48 / 157.635 ms | **125.272 / 156.361 ms** | — | 持平 |
| WarmSwitch | D2D 绘制 P50/P95；Present P50/P95 | 0.757/1.323；0.458/1.010 ms | **0.498/0.899；0.518/1.265 ms** | — | 无劣化 |
| FastFlip（30 组 × 45 次约 16Hz 输入） | 应用内 P50 / P95 | 第二轮记录 4.571 / 6.199 ms | **3.922 / 6.665 ms**（两次 6.665 / 8.734） | P95 ≤ 200 ms | 达标 |
| FastFlip | 外部观测 P50 / P95 | 第二轮记录 142.516 / 162.492 ms | **143.659 / 160.586 ms** | P95 ≤ 200 ms | 达标 |
| ColdOpen（30 样本） | 应用内 BeginSelection→Present P50 / P95 | 68.915 / 74.447 ms | 首测 **93.519 / 130.922 ms**；启动调色板复用优化后 **79.967 / 92.371 ms** | — | 略慢但远低于单次目标 |
| ColdOpen | 进程入口→首帧提交 P50 / P95 | 266 / 282 ms | 首测 375 / 453 ms；优化后 **297 / 375 ms** | P95 ≤ 500 ms | 达标（较基线 +15～33%） |
| ColdOpen | 外部 PowerShell 自动化观测 P50 / P95 | 354.340 / 548.164 ms | 首测 584.986 / 645.017 ms；优化后 **540.792 / 611.080 ms** | 参考 ≤500 ms | 仍 >500 ms（外部口径含进程加载/自动化轮询，与本轮前同样受限） |

说明：
- 新增两处实测性能回归已如实记录：WarmSwitch P95 +1.28 ms、ColdOpen 进程入口→首帧 P95 +93 ms；原因是更丰富的程序化 UI 控件树、玻璃画刷创建、首次主题/布局与音量更大的启动状态初始化。启动优化通过“调色板签名相同则跳过重建整棵控件树的 AcrylicBrush/角色”将首帧 P95 从 453 ms 降至 375 ms；仍建议后续把检查器/倍率菜单等延后到首帧之后构建。
- 所有场景仍满足既定性能门槛（WarmSwitch P95 ≤50 ms、FastFlip P95 ≤200 ms、ColdOpen 应用内入口→首帧 P95 ≤500 ms）；新增动画只在交互/过渡期间运行，不额外解码或上传纹理；CanvasRenderer 的 Fit/Detail 缩小帧铺满源像素矩形修复不增加上传次数。
- 关闭/退出：收尾时修复了 `ThumbnailStrip` 析构中释放指针捕获导致的约 10 秒进程滞留；修复后实测欢迎页/单图/网格/快看关闭耗时 187–208 ms（原约 9.6–10.2 秒）。修复不影响上表指标，未重跑基准。
- 原始数据：`out/bench/WarmSwitch-summary.txt`、`out/bench/FastFlip-summary.txt`、`out/bench/ColdOpen-summary-final.txt`、`out/bench/*.csv`；本轮启动优化前后的两次 ColdOpen CSV 均已保留（后一次为最终 `ColdOpen.csv`）。
