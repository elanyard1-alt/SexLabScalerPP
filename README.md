# SexLab Scaler PP (v1.2.0)

Zero-ESP, zero-PEX, zero-save-bloat pure SKSE plugin for **SexLab Framework P+** that handles **tag-based X:1 height scaling** cleanly alongside **OStim Anchor Align**.

## Features

- **4-file pure SKSE package**: `SexLabScalerPP.dll`, `config.json`, `lang/en.json`, `lang/zh_CN.json` (no `.esp`, `.pex`, meshes, or textures).
- **Tag-based scaling only**: Normal animations are left completely untouched so `OStim Anchor Align` can preserve natural height differences with IK.
- **Drift-free restore**: Reads and restores raw `refScale` directly (never multiplied by race height), avoiding snowball drift across scenes.
- **Rule-based proportional scaling engine**: Supports exact word-boundary tag matching, configurable target-role selectors, and relative X:1 scale ratios (values below `1.0x` apply proportional scaling relative to the counterpart; values above `1.0x` apply unilateral enlargement to the selected role without reducing other participants). All rules are fully customizable live via F1.
- **Live F1 menu (no hotkeys)**: Adjust rules, tags, target modes, and ratios immediately during scenes via SKSE Menu Framework.
- **Open localization**: Drop any UTF-8 JSON language file into `Data/SKSE/Plugins/SexLabScalerPP/lang/` and reload live (see [TRANSLATING.md](TRANSLATING.md)).
- **Unified cross-save config**: Stored in `Data/SKSE/Plugins/SexLabScalerPP/config.json`.

## Requirements

- Skyrim SE / AE (`1.6.1170` tested)
- SKSE64
- Address Library for SKSE Plugins
- SexLab Framework P+ (`2.19.0` tested)
- SKSE Menu Framework (`3.x`)

> **Tip for OStim Anchor Align users:** Mirror the comma-separated scene tags defined in your active scaling rules under `[SexLab]` in `OStimAnchorAlign.ini` (e.g. `sSkipHeightTags = tag1,tag2`) so both plugins divide responsibilities cleanly.

## Building from Source

Self-contained CMake project using `FetchContent` (MSVC 2022/2026 + CMake 3.24+ + Ninja):

```bat
cmake --preset release
cmake --build build\release --parallel
```

## AI-Assisted Development Notice

This clean-room rewrite was developed with AI coding assistance and verified in-game on Skyrim AE `1.6.1170` with SexLab P+ `2.19.0`. Contains zero code or assets from legacy SL Scaler / SL Tools mods.

## License

MIT License — see [LICENSE](LICENSE).

---

# 实验室缩放 P+ 重制版（SexLab Scaler PP v1.2.0）

零 ESP、零 PEX、零贴图网格、零存档污染的纯 SKSE 插件，专为 **SexLab Framework P+** 与 **OStim Anchor Align** 共存设计，专注于**按标签体型差缩放**。

- **极简 4 文件包**：仅 `SexLabScalerPP.dll`、`config.json`、`lang/en.json`、`lang/zh_CN.json`。
- **只碰命中规则的标签动画**：普通动画完全不干预，交给 `OStim Anchor Align` 处理 IK 对齐；切回或结束自动精准还原原 `refScale`（零滚雪球）。
- **基于规则的相对比例缩放引擎**：支持精确词边界标签匹配、可配置目标角色选择器与相对 X:1 比例参数（小于 `1.0x` 按对手身高比例缩放目标；大于 `1.0x` 仅单向放大目标角色而不缩小其他参与者），全部规则均可在 F1 中实时增删改。
- **无热键即时生效**：通过 `SKSE Menu Framework`（F1）实时调整；幽灵化功能已拆分为独立插件 **SexLab Ghost PP**。
- **开放本地化**：见 [TRANSLATING.md](TRANSLATING.md)。
- **开源协议**：MIT（详见 [LICENSE](LICENSE)），净室重写，不含旧版代码或资产。
