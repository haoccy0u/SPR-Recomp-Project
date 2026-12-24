# SPR Recomp · GPU 优化版

这是基于 SPR Recomp v0.3.1 的《斯普拉遁 涂击队》Windows x64 非官方优化版。渲染器合并了重复的 Vulkan 缓冲区写入，主要针对地下三层首领战掉帧的问题。联机版也包含这项优化。

**[下载单机优化版 · Windows x64 ZIP](https://github.com/haoccy0u/SPR-Recomp-Project/releases/download/gpu-batch-0.3.1-1/SPR-Setup-0.3.1-GPU-Batch-1-Windows-x64.zip)** · [优化版源码](https://github.com/haoccy0u/SPR-Recomp-Project/tree/perf/batch-deferred-uniform-writes) · [发布说明](https://github.com/haoccy0u/SPR-Recomp-Project/releases/tag/gpu-batch-0.3.1-1) · [SHA-256 校验文件](https://github.com/haoccy0u/SPR-Recomp-Project/releases/download/gpu-batch-0.3.1-1/SPR-Setup-0.3.1-GPU-Batch-1-Windows-x64.zip.sha256)

**[中文联机指南](https://github.com/haoccy0u/SPR-Recomp-Project/blob/feature/raiders-lan/docs/lan.zh-CN.md)** · [联机版源码](https://github.com/haoccy0u/SPR-Recomp-Project/tree/feature/raiders-lan) · [中文项目说明](https://github.com/haoccy0u/SPR-Recomp-Project/blob/feature/raiders-lan/README.zh-CN.md) · [English](#english)

> **单机版安装包不含联机功能。** 想和好友组队，请使用上面的联机版源码。默认分支 `raiders` 保留上游基础代码，在本页选择 **Code → Download ZIP** 只会下载基础版源码。

## 单机版安装

请准备 Windows 10 或 11、支持 Vulkan 1.3 的显卡及自己的游戏数据。测试版本为游戏 `1.1.0`（更新 `65536`）。

1. 完整解压 **GPU Batch 1** 安装包，运行 `SPR-Setup\SPR-Setup.exe`，确认版本为 `0.3.1+750f3f3`。
2. 选择自己的 `.nup` 文件或已提取的 ExeFS 和完整 RomFS，指定一个新的空目录。安装器会在本机编译游戏并准备着色器。已有存档的玩家请先备份 `profile` 目录。
3. 安装完成后，在目标目录运行 `spr-recomp.exe`。GPU 合批默认开启，无需额外配置。

安装包自带编译工具，不含游戏数据、密钥、存档或编译好的游戏程序。请勿分发安装生成的游戏目录。

## 和好友联机

[联机分支](https://github.com/haoccy0u/SPR-Recomp-Project/tree/feature/raiders-lan)支持 **2–4 人**。从该分支按[构建说明](https://github.com/haoccy0u/SPR-Recomp-Project/blob/feature/raiders-lan/docs/building.md)编译后，用 `.\spr-recomp.exe --lan` 启动。如果已经安装联机预览版，直接双击游戏目录中的 `SPR-LAN.cmd`。

- **异地联机**时，大家先在 UU 里进入同一个云联机房间。游戏内无需填写 UU 房间号。
- **房主**按 **F1** 或 **Esc**，点 **联机 → 复制邀请**，把邀请私发给好友。再到船上通讯机选择「本地联机」，按 **Y** 招募、**A** 确认。
- **队员**从聊天里复制整条邀请，点 **联机 → 粘贴邀请**。检测到房主后，在通讯机选择「本地联机」，按 **X** 刷新、**A** 加入。

目前已在同一台电脑上用两个独立实例验证组队和换房主。四人收发通过了程序测试，异地多机实战仍待验证。遇到问题可查看[按键对照](https://github.com/haoccy0u/SPR-Recomp-Project/blob/feature/raiders-lan/docs/lan.zh-CN.md#按键对照)和[常见问题](https://github.com/haoccy0u/SPR-Recomp-Project/blob/feature/raiders-lan/docs/lan.zh-CN.md#常见问题)。

## GPU 优化原理与实测

在 [Chowda Buried Ruins 地下三层首领战](https://github.com/Elie-0066/SPR-Recomp-Project/issues/12)的一次采样中，每帧平均有约 **12,800 次**延迟执行的 uniform 缓冲区写入。许多写入在绘制前反复覆盖同一段数据，原来的渲染器会为每次写入分别记录复制命令。

优化版在原定的复制时机合并相邻或重叠的写入范围。重叠部分以最后一次写入为准，未写入的字节保持原样。每批只需一条 `vkCmdCopyBuffer` 命令，绘制顺序和 GPU 队列提交时机保持不变。

**实机采样**　RTX 5070 Ti 在上述战斗中开启合批，840 帧平均 **59.96 FPS**。该次采样全程开启合批，无法据此估算帧率提升幅度。不同设备和场景的表现会有差异。

**Vulkan 合成测试**　下表为从提交到栅栏发出完成信号的耗时中位数，单位为毫秒。箭头左侧为关闭合批，右侧为开启合批。该指标只反映测试任务的耗时。

| 写入模式 | RTX 5070 Ti | AMD Radeon 核显 |
| --- | ---: | ---: |
| 13,000 次写入，重复覆盖 8 段范围 | 10.81 → 0.42 | 2.67 → 0.48 |
| 600 次写入，前后两半各有 300 个互不重叠的范围 | 0.81 → 0.79 | 0.22 → 0.23 |

重复覆盖较多时收益最明显，分散写入时差异很小。AMD 核显只测了上述合成任务。想在自己的电脑上对比，可在启动前设置环境变量 `TOTK_UB_BATCH=0` 恢复原始复制路径，移除该变量即可恢复默认设置。

[测试方法与数据](https://github.com/haoccy0u/SPR-Recomp-Project/blob/perf/batch-deferred-uniform-writes/README.md#what-we-measured) · [仅含渲染改动和测试的分支](https://github.com/haoccy0u/SPR-Recomp-Project/tree/pr/batch-deferred-uniform-writes) · [上游 PR #81](https://github.com/Elie-0066/SPR-Recomp-Project/pull/81)

## English

**[GPU Batch 1 for Windows x64](https://github.com/haoccy0u/SPR-Recomp-Project/releases/tag/gpu-batch-0.3.1-1)** is the single-player preview. It batches repeated Vulkan uniform buffer writes. Run `SPR-Setup.exe` with your own game data. [Performance notes and benchmarks](https://github.com/haoccy0u/SPR-Recomp-Project/tree/perf/batch-deferred-uniform-writes)

For **local or UU cloud LAN play**, build the [multiplayer branch](https://github.com/haoccy0u/SPR-Recomp-Project/tree/feature/raiders-lan) and launch `spr-recomp.exe --lan`. The default `raiders` branch carries the upstream base code. [Windows LAN guide](https://github.com/haoccy0u/SPR-Recomp-Project/blob/feature/raiders-lan/docs/lan.md)

## 上游项目与许可

[SPR Recomp](https://github.com/Elie-0066/SPR-Recomp-Project) · 作者 [Elie-0066](https://github.com/Elie-0066)

项目整体采用 [GPL-3.0-or-later](LICENSE)，源自 TotK Recomp 的相关文件保留 [MIT 许可](LICENSE-MIT)。其他组件见[第三方许可与致谢](THIRD_PARTY_NOTICES.md)。游戏及商标归各自权利人所有。本项目与任天堂无隶属关系，也未获其官方认可。
