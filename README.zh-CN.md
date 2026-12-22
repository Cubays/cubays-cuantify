# Cuantify

[English](README.md) | 简体中文 | [繁體中文](README.zh-TW.md) | [日本語](README.ja.md)

> 译自英文版 5ef5b33，以英文版为准。

带演示的介绍页（英文）：<https://cubays.github.io/cubays-cuantify/>

在长度量化中加入 Cuantify 选项：新画的 MIDI 音符沿用最后碰过的音符（或多音符组）的长度、力度或整组形状。

## 功能

在长度量化下拉菜单里选 **Quantize Link (Cuantify)**（中文界面为 `量化链接 (Cuantify)`），在 Key Editor 里选中或调整一个音符的长度，再用 Draw 工具点击空白处：新音符会带有相同的长度和力度。先选中两个或更多音符，一次点击就会按相对时间和音高盖印整组，并记为一步撤销。悬停时，一个半透明虚影会显示点击将插入的内容。

- **长度量化菜单**：在 Key Editor、In-Place Editor 和 List Editor 共用的全局长度量化下拉菜单中，于 `1/128 .` 之后加入 `Quantize Link (Cuantify)`（中文界面为 `量化链接 (Cuantify)`），带原生勾选标记并支持鼠标滚轮切换。Drum Editor 单独的 *Insert Length* 菜单不受影响。收起的工具栏框在两种语言下都只显示 `Cuantify`。
- **单音符复制**：在 Key、In-Place 或 List Editor 中，选中、插入、调整长度（右边缘、左边缘、Trim、Info Line 或 List Editor），或修改力度（Info Line、Ctrl+Shift 拖动、Velocity Lane 或 List Editor）的音符，其长度和力度会被存为模板（包括线性时基和多 Part MIDI 编辑器）。用 Draw、Select+Alt、Paint、Line/Curve 或 Chord 工具插入时（`doubleClickFollows` 开启时双击也算），会沿用该长度（力度由 `velocitySource` 决定）。撤销/重做、MIDI 菜单功能、Drum Editor 编辑、Chord 工具插入、Note Expression，以及既不改长度也不改力度的编辑（静音、移调、音高、通道、移动）都不会替换模板。
- **整组盖印**：`groupTemplate` 开启且选中 `2..256` 个音符时，选区成为以最早音符为锚点（并列时取最低音高）的组模板。选中超过 256 个音符时保留现有模板不变，避免误按 `Ctrl+A` 卡住界面。用 Draw 或 Select+Alt 点击时（`doubleClickFollows` 开启时双击也算），整组在一步原生撤销内盖印；落在 MIDI 音高 `0..127` 之外的音符会被丢弃，所有盖印的音符最终保持选中，组模板在 Velocity Lane 等同步视图间保留。Paint、Line/Curve 和 Chord 工具使用组的锚点长度和力度。
- **拖动阈值与整组拖动调长**：水平抖动不超过 `dragThresholdPx`（默认 4 px）时保持模板长度。拖过阈值则在 Quantize Link 网格上覆盖长度；对整组盖印，所有盖印的音符保持各自起点，并以相同增量改变长度（最小 `1/128` = 15 tick）。Alt 改音高和垂直改力度的拖动会保持组内的相对音程和力度。
- **对原版安全的保存**：Cuantify 从不写入工程或默认设置（保存为 **Quantize Link**，所以未装 mod 的 Cubase 能正常打开你的工程）。Cubase 自身使用长度的功能（*MIDI > Functions > Fixed Lengths*、*Quantize Lengths*、Step Input、List Editor 插入、Project Browser、Score）、*Set Insert Length ...* 快捷键以及 CC / Note Expression 曲线工具，始终得到原版 Quantize Link 的行为。
- **尚未碰过任何音符时**，以及在点击插入之外（拖动长度、曲线、快捷键、保存），Cuantify 的行为等同 Quantize Link，菜单名由此而来。

## 安装

要求：**Cubase Pro 16.0.10**（构建 `16.0.10.208`；正版授权，Cuantify 与 Steinberg 无关联）和 Cubays 1.2.0 或更高版本。

1. 打开 Cubase **Settings > Mods**（或下区的 **Mods** 标签），点击 **Install .zip**，选择 Cuantify 的 zip。
2. 或者把 `cuantify` 文件夹解压到 `%APPDATA%\Cubays\mods\cuantify\`。
3. 重启 Cubase：Cuantify 使用内联钩子（`"hotReload": false`），启用、停用或更新都需要重启。

在其他 Cubase 构建上，或某项必需检查未通过时，mod 保持未激活，不安装任何钩子。

## 用法

**悬停虚影。** 选中 Cuantify，并用 **Draw** 工具（或按住 **Alt** 的 **Object Selection** 工具，即 Cubase 的插入手势）移到 Key Editor 或 In-Place Editor 的空白音符区时，点击将插入内容的半透明副本（一个音符或整组）会在吸附后的起点和悬停的音高处跟随鼠标，使用 Cubase 自己的音符颜色（所有 Event Color 模式）。每个副本都带有 Cubase 会写在该音符上的音名（`C4`），位置和字体相同，大小规则也相同：真实音符太小而不显示音名时，虚影也不显示。会落在 MIDI 音高 `0..127` 之外或被折叠行隐藏的音符不显示。虚影在鼠标按下、指针离开编辑器或位于音符上、切换其他工具，以及 `ghost` 关闭时消失。切换到其他长度量化值时，虚影显示在该处点击会插入的那一个普通音符；`ghostOtherValues` 关闭时则消失。用 Select 工具时按下或松开 Alt，无需移动鼠标即可显示或隐藏虚影。Line 和 Paint 工具不显示虚影。

**和弦试听。** 点击盖印整组时，与锚点同时起始的每个音符会与它一起发声并一起停止（Cubase 自己的按住和弦试听，即 Ctrl+点击音符所用的那种）。它遵循 **Acoustic Feedback** 开关。Alt 改音高拖动和垂直改力度拖动会以修正后的音高/力度重新触发这些音符。

**音高锁定。** 在 Cubase 的 **Settings > Key Commands**（中文界面为 `设置 > 快捷键`）的 **Cubays** 分类中，为快捷键命令 **Cuantify - Toggle pitch lock**（中文界面为 `开关音高锁定`）绑定一个键。它没有默认键；同一个键每按一次就开启或关闭锁定。开启需要 Cuantify 是长度量化值（取指针下 Key Editor 的值，否则取全局值）且已有模板；否则锁定保持关闭，指针处会用一行短提示说明原因，显示三秒（指针在 Key Editor 或 In-Place Editor 上时；日志中始终记有原因）。开启期间，每次点击插入（Draw 工具、Select 工具 + Alt、`doubleClickFollows` 开启时的双击）都会把新音符放在你最后碰过的音符的音高上，而不是指针下的音高，且无需按住任何键（对整组而言：其锚点，即最早的音符；多个同时起始时取最低音高，与盖印规则相同）。对这些音符的仅音高编辑（移动、移调）以及每次点击插入（包括 Chord 工具，取插入锚点的最终音高）都会更新该音高；整组保持相对音高；时间仍跟随指针。悬停虚影位于锁定的那一行，旁边带一个小挂锁，日志中每次切换记一行（`pitch lock on (pitch N)` / `pitch lock off`）。手势其余部分保持原版：水平拖动设置长度（遵循拖动阈值），垂直拖动改变力度，Shift 保持 Cubase 自己的含义；只有 Alt 不能把拖动变成音高拖动，所以没有操作会让音高偏离锁定。模板没有锚点音高时锁定会自动关闭，且不会跨 Cubase 重启保存。

## 设置

Settings > Mods > Cuantify（存放于 `%APPDATA%\Cubays\settings\cuantify.json`）。修改约在四分之一秒内生效，无需重启。

| 设置 | 键 | 默认 | 作用 |
|---|---|---|---|
| 力度来源 | `velocitySource` | `latest` | 新音符的力度来源。`latest`：最近一次操作优先（给音符设置力度或选中音符，模板优先；改动工具栏 Insert Velocity 框，则该框优先）。`template`：始终用模板的力度。`toolbar`：始终用工具栏 Insert Velocity 框。旧的 `copyVelocity=false` 读作 `toolbar`。绝不改动该框本身。 |
| 悬停预览虚影 | `ghost` | 开 | 悬停虚影（见上文）。 |
| 多选记为模板 | `groupTemplate` | 开 | 选中两个或更多音符时，将其记为可盖印的组模板。 |
| 其它长度量化也显示虚影 | `ghostOtherValues` | 开 | 长度量化为任何其他值（Quantize Link、1/16、三连音、附点 ...）时也显示悬停虚影：一个音符，使用 Cubase 自己对该值在该位置的插入长度、工具栏 Insert Velocity 和 Cubase 的音符颜色；没有模板、整组或音高锁定。`ghost` 仍是总开关。 |
| 双击插入音符也跟随 Cuantify | `doubleClickFollows` | 关 | 关闭时，双击插入（Select 工具点在空白处，不按 Alt）完全是原版行为（Quantize Link 长度、工具栏力度、单个音符、无音高锁定、无和弦试听），新音符与任何插入的音符一样成为模板。开启时像 Draw 点击一样跟随 Cuantify。Draw 工具和 Select + Alt 始终跟随。 |
| 绘制拖拽阈值（像素） | `dragThresholdPx` | `4` | Draw/Chord 拖动覆盖模板长度之前的水平像素死区（`0`..`16`）；`0` 表示关闭死区。 |

mod 还在同一个文件里保存一个 `selected` 条目（不是用户设置）：它记住长度量化是否选了 Cuantify，并在启动和切换工程时恢复。

## 限制

- 仅支持 Cubase Pro 16.0.10（`16.0.10.208`）。
- 启用、停用或更新 mod 需要重启 Cubase。
- 不覆盖 Drum Editor（*Insert Length*）。
- 组模板上限为 256 个音符；更大的选区保持当前模板不变。
- Cubays 核心不支持快捷键命令时，无法切换音高锁定。

## 更新日志

见 [CHANGELOG.zh-CN.md](CHANGELOG.zh-CN.md)。
