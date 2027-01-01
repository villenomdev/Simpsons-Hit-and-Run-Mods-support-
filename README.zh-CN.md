[English](README.md) | [Português](README.pt-BR.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Deutsch](README.de.md) | [简体中文](README.zh-CN.md) | [العربية](README.ar.md)

# The Simpsons: Hit & Run — Android 模组支持 🍩

一款原生支持 PC 模组的 Android 版 *The Simpsons: Hit & Run* 移植版。

Springfield 已经开门营业：安装通用 APK，带上你自己的 PC 版游戏副本，把模组放入 `mods` 文件夹，然后在游戏中选择它。无需桌面启动器、无需注入 DLL，也无需在 `Android/data` 里翻找。

仅发布**通用 APK**。它同时包含 `arm64-v8a` 和 `armeabi-v7a` 库，因此同一个下载文件既适用于现代 64 位手机，也适用于较旧的 32 位设备。

## 此移植版的功能

PC 模组是为 Windows 制作的，在许多情况下还依赖 Lucas' Mod Launcher 提供的功能。本项目将该环境的重要部分直接实现在 Android 引擎中，而不是试图在手机上运行 Windows 代码。

主要功能包括：

- **模组文件夹和 `.lmlm` 压缩包** — 将任意一种放入 `mods` 文件夹即可。
- **CustomFiles 支持** — 散装文件覆盖、路径重定向、`AdditionalFiles`，以及在原始 `.rcf` 压缩包之上进行不区分大小写的文件查找。
- **Lua 支持** — `CustomFiles.lua`、模组设置、PathHandlers、生成的文件，以及受支持模组所使用的脚本。
- **CustomText** — 任务标题、任务简报、目标、弹出提示和失败信息都来自模组，而不会让原版文本泄漏到 Springfield 中。
- **自定义音频和对话** — 模组语音、车辆声音、音乐和 Ogg Vorbis 文件都从模组加载。
- **自定义商店和室内场景** — 模组商贩、商店对话、室内中心、退出提示，以及进入室内后恢复玩家控制。
- **3D 电话亭预览** — 模组车辆会以真正的 3D 侧面轮廓出现在展示台上，而不是空荡荡的黑色外壳。
- **自定义上限** — 模组可以提高受支持的上限，例如车辆池；长任务也不再受旧的 25 阶段上限限制。
- **任务脚本** — PC 模组使用的额外目标、条件、检查点、触发器和其他命令。
- **菜单支持** — 引擎会处理模组前端、静态菜单相机背景，以及 `NoMainMenuCameraAnimations`。
- **渲染修复** — 车漆上的环境反射，以及在黑暗场景中仍保持正确的材质颜色。Mayor Quimby 又变回黄色了，正如大自然本该如此。
- **Safe Frontend** — 如果模组菜单出现问题，游戏可以使用完整的原始菜单，同时保持模组的其余部分处于激活状态。
- **诊断 gamelog** — 详细的日志，用于追踪缺失的文件、未知的脚本命令、任务阶段、崩溃以及其他模组问题。

这仍然是一个实验性的移植版。它已在真实硬件上用真实模组进行了测试，但每个模组本身都是一场随时可能发生的小型交通事故。

## 开始之前

你需要：

1. 最新发布版中的通用 APK。
2. 你自己的 PC 版 *The Simpsons: Hit & Run* 副本。
3. 如果你想玩模组，还需要一个模组文件夹或 `.lmlm` 文件。

本仓库和 APK 中均不包含任何游戏资源。你必须提供你自己游戏副本中的文件。

## 安装

### 1. 安装 APK

从 **Releases** 下载通用 APK，并将其安装到你的 Android 设备上。

### 2. 首次启动游戏

打开游戏，并授予它请求的存储权限。

### 为什么你无需触碰 `Android/data`

在较新的 Android 版本中，`Android/data/` 下每个应用的私有文件夹都被锁定：文件管理器无法自由浏览或将文件复制到那里其他应用的文件夹中，这让安装游戏文件和模组变得很麻烦。此移植版完全避开了那个文件夹。

取而代之的是，它会请求**所有文件访问权限**（`MANAGE_EXTERNAL_STORAGE`）。授予该权限后，游戏会在共享内部存储中一个正常、可见的文件夹 `Internal storage/Simpsons Hit and Run/` 中读写，任何文件管理器都可以打开它。游戏文件、模组、配置、存档和 `gamelog.txt` 都存放在那里，因此你可以像处理手机上的任何其他文件夹一样复制、替换和备份它们。无需 root、无需电脑，也无需翻找受限的 `Android/data` 文件夹。

如果你拒绝该权限，游戏将无法访问该文件夹，因此请在复制游戏文件之前授予它。

游戏会创建以下结构：

```text
/storage/emulated/0/Simpsons Hit and Run/
├── files/                    <- original PC game files
├── mods/                     <- mod folders and .lmlm files
└── Simpsons_configuration/
    └── Simpsons_configuration.txt
```

在大多数文件管理器中，`/storage/emulated/0/` 就简单地显示为 **Internal storage**，因此请查找：

```text
Internal storage/Simpsons Hit and Run/
```

### 3. 复制原始游戏文件

将你 PC 版副本中的资源复制到：

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

这包括 `.rcf` 压缩包以及 `movies/` 等文件夹，例如：

```text
files/
├── art.rcf
├── dialog.rcf
├── missions.rcf
├── music.rcf
├── scripts.rcf
├── sound.rcf
└── movies/
```

确切的文件集可能因版本和语言而异。请按你 PC 安装中原样复制游戏数据。

### 4. 添加模组

将模组文件夹或 `.lmlm` 文件放入：

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

示例：

```text
mods/
├── Cops in Springfield/
│   ├── Meta.ini
│   └── CustomFiles/
└── Some Law Enforcement Mod.lmlm
```

不要把模组埋在额外的文件夹里。对于已解压的模组，它的 `Meta.ini` 和 `CustomFiles` 应直接位于该模组自己的文件夹内。

### 5. 在游戏中选择模组

1. 启动游戏。
2. 打开 **Options → Mods**。
3. 选择你想玩的模组。
4. 关闭并重新打开游戏。

重启很重要。模组会在游戏加载时替换菜单、脚本、任务、声音和其他数据，因此所选模组需要一次全新的启动才能完整加载。

把模组放入 `mods` 文件夹本身并不会激活它。当你想再次玩原版游戏时，在 **Options → Mods** 中选择 **None / Vanilla** 并重启。Vanilla 真的就是原版：不会从模组文件夹中取用任何文件。

## Safe Frontend

有些模组会替换整个主菜单。如果模组菜单损坏、空白，或在你能进入选项之前就崩溃，请启用 Safe Frontend。

打开：

```text
/storage/emulated/0/Simpsons Hit and Run/Simpsons_configuration/Simpsons_configuration.txt
```

设置：

```ini
safe_frontend=true
```

然后重启游戏。

启用 Safe Frontend 后，原始菜单会作为一个连贯的整体被使用，同时所选模组的游戏玩法保持激活。由于完整的菜单资源树被绕过，通过这些资源提供的菜单和 HUD 调整也会被绕过。

将其改回 `false` 并重启，即可再次使用模组自己的菜单。

## 故障排查

### 游戏找不到原始文件

检查 `.rcf` 文件是否直接位于：

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

它们不应位于另一个嵌套的 `files` 文件夹内。

### 模组未出现在 Options → Mods 中

检查模组文件夹或 `.lmlm` 文件是否直接位于：

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

对于已解压的模组，打开它的文件夹并确认 `Meta.ini` 就在那里。如果你看到里面还有一个同名的模组文件夹，那么该模组很可能被多解压了一层。

### 已选择模组，但没有任何变化

完全关闭游戏并重新打开它。选择模组不会重新加载已经在内存中的菜单、脚本和任务。

### 菜单损坏或游戏立即关闭

按上述说明启用 `safe_frontend=true` 并重启。如果游戏随后能进入原始菜单，那么问题就出在模组的前端资源上，或出在尚未实现的前端支持上。

### 任务行为异常或游戏崩溃

启用 gamelog，重现问题，并检查：

```text
/storage/emulated/0/Simpsons Hit and Run/gamelog.txt
```

gamelog 可以从游戏内选项中启用，也可以通过在 `Simpsons_configuration.txt` 中设置以下内容来启用：

```ini
enable_gamelog=true
```

它会记录当前配置、任务阶段、缺失的文件、未知的脚本命令、Lua 错误和崩溃信息。报告问题时，请附上同一会话的 gamelog、模组名称和版本，以及问题确切发生位置的简短描述。问题发生那一刻的截图或视频，比 Springfield 警局记录中戏剧化的复述更有帮助。

## 限制

并非所有 Lucas' Mod Launcher 功能都已实现。

特别是：

- Windows DLL 和 x86 内存钩子无法在 Android 上运行。它们的行为必须在引擎中重新实现。
- 一些涉及自定义角色、交通、触发器动作、动画、奖励任务、道路行为、统计数据以及其他内部上限的 hack 尚不完整或尚未实现。
- 一个模组可能成功加载，但之后当某个任务使用了此移植版尚不支持的功能时仍会失败。
- 模组并不会仅仅因为在 PC 上能运行就保证能在这里运行。随着更多真实模组被测试、缺失的引擎功能以通用方式而非逐个模组打补丁的方式实现，兼容性会不断提高。

如果模组失败，gamelog 是最佳的出发点。它通常会显示问题是缺失的文件、未知的命令、不受支持的目标或条件，还是引擎崩溃。

## 已成功测试的模组

当前发布版已在设备上用以下模组进行了测试：

- **Cops in Springfield** — 任务、自定义文本和语音、商店、电话亭预览、室内场景、重试路径和游戏玩法。
- **Some Law Enforcement** — 自定义菜单、New Game 加载、任务、对话和游戏玩法。
- **Hell Inspector's Mod of Stupidity** — 一个完整的任务模组，已在设备上玩到最终任务，包括乘客、自定义区域和重试路径。它还可以与它的原声音乐模组一起作为第二个启用的模组运行。
- **皮肤模组（总体而言）** — 角色皮肤模组可以正常加载并在游戏中出现。

其他模组也可能可以运行，尤其是当它们使用相同的标准功能时，但它们并非全部都经过了测试。

## 加密模组：为什么这个移植版无法运行它们

有些 PC 模组是以**加密**形式发布的。它们的作者使用了 Donut Team 的 Lucas' Mod Launcher 提供的保护功能（称为 `EncryptionSupport`）：模组的文件被打乱，就像一个上了锁的盒子，只有 PC 上的官方启动器拥有钥匙和在游戏运行时打开这个盒子的机制。

这个 Android 移植版没有那把钥匙，也不会试图破解或绕过加密。这种保护存在是因为作者选择了它，尊重它也是尊重作者劳动的一部分。没有钥匙，移植版根本无法读取模组的任务、脚本或文件——盒子里没有任何它可以打开的东西。

因此，当你选择一个加密模组时，移植版会检测到加密，显示一条简短的警告，并将该模组槽位恢复为原版（Vanilla），而不是崩溃或在每次启动时重复警告。如果你还使用了另一个模组槽位，它会继续正常工作。

一个真实的例子：**Operation Think of the Children** 就是一个加密模组，它正是这样被拒绝的。

你能做什么？

- 使用未加密发布的模组——大多数模组都是如此。
- 如果你喜欢的模组是加密的，可以请作者为其他平台发布一个未加密的版本。只有作者才能决定这件事。

## 致谢

- Nintendo Switch 和 PS Vita 的原始主机移植版：[ZenoArrows/The-Simpsons-Hit-and-Run](https://github.com/ZenoArrows/The-Simpsons-Hit-and-Run)
- Android 移植基础：[Carlox33/The-Simpsons-Hit-and-Run-Android](https://github.com/Carlox33/The-Simpsons-Hit-and-Run-Android)
- Android 原生模组支持、引擎修复、存储处理和持续开发：本仓库。

也感谢那些模组作者，他们的作品暴露了缺失的部分。Springfield 中每一个损坏的任务都会教会引擎一些新东西。

## 参与贡献

欢迎测试、错误报告和代码贡献。

一份有用的错误报告应包括：

- 设备型号和 Android 版本
- APK 版本
- 模组名称和版本
- 是否启用了 Safe Frontend
- 问题发生时你正在做什么
- 同一会话的 `gamelog.txt`
- 截图或视频（如有可能）

除非你有权分享，否则请不要上传原始游戏资源或受版权保护的模组文件。
