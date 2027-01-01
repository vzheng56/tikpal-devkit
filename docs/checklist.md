# 兼容检查清单

自测照它走，我们审核也照它看。「证据」那一列是自测时要留的东西；其中 `./kit check` 的输出、`shots/` 里的截图（最多 8 张）、`--heap` 带上的 `./kit info`，`./kit submit` 会打进提交包（[从想法到上架](from-idea-to-store.md)第 4 步）。

## 构建

| 项 | 证据 |
|---|---|
| 项目名 `yaykit_<slug，连字符换下划线>`，`app.json` 的 `slug` 和它对得上 | — |
| `app.json` 的 `version` 和 `CMakeLists.txt` 的 `PROJECT_VER` 一样；`minYay`、`apiLevel` 照开发包写 | — |
| `./kit build --release` 编得过（用开发包的官方编译设置，不改），镜像不超过 3.5 MB；`./kit check` 全过 | `./kit check` 的输出（`./kit submit` 打进包） |
| 所有改动都已提交进 git（不用推）；发出去的版本留好源码和开发包版本，抽查时要交 | 提交号（`./kit submit` 记进包里） |
| 主机测试通过（`./kit test`） | 输出的最后一行 |
| `devkit/` 没改过（`git -C devkit status` 是干净的） | — |

## 生命周期

| 项 | 证据 |
|---|---|
| `yk_app_start()` 是 NVS 之后的第一个调用；画好主界面以后 `yk_app_ready()`；有启动横幅 `YAYKIT_<SLUG>_READY` | 日志 |
| 双击侧键开应用环，点中间回到 Tikpal 主固件；`yk cmd app.exit` 也能回去 | 截图或日志 |
| 从主固件的应用环点你的应用能打开；从你的应用环换到别的应用再回来 | 日志 |
| 带启动参数打开能直接进对应页面（有 `launch.params` 的应用） | 日志 |
| 离开前写了结果（`yk_app_set_result_summary`），回到主固件时伙伴念的那句是人话 | 回到主固件时的截图 |
| 没用掉的按住（又没有自己的对话）出「回到主屏幕说？」（开发包 1.10 起，不写伙伴的名字）；用掉的不出 | — |
| 熄屏（开发包 1.17 起，[app-guide.md](app-guide.md#熄屏)）：放着不动到主固件的息屏时间会熄，黑着屏点屏没反应，短按侧键只点亮；主界面短按息屏用 `yk_app_screen_off()`；不直接调 `board_display_sleep()`、`board_display_wake()`、不把亮度设 0，自己管屏的设了 `own_screen` | 日志，`./kit check` 的输出 |
| `yk_app_keep_screen_on(true)`、`yk_app_keep_awake(true)` 只在真在做事时开着，做完、出错、离开都关掉（[审核规则 F-07](review-rules.md)）；黑着屏放声音、计时的开了 `yk_app_keep_awake` | 日志 |

## 规矩

| 项 | 证据 |
|---|---|
| 没有调用 `nvs_flash_erase()`；只写自己的 NVS 命名空间 `yk_<简称>`（简称 = slug 去掉连字符，最长 15 个字符） | — |
| 不轮询 GPIO0，不直接拉 GPIO43，不自己配网，不直接改启动分区 | — |
| 蓝牙不用时关着；配对、安装、对话不同时进行。用不配对的蓝牙口（1.11 起）的：`permissions.device` 写了 `bluetooth_unpaired`，`apiLevel` 是 6，`sdkconfig.defaults` 有 `CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE=5120`，有网时先取钥匙再开蓝牙，离开时 `yk_link_keep_end()` | — |
| 记录的 `kind`、命令名用自己的简称做前缀（`mytimer.session`） | — |
| 振动只经 `yaykit_haptic`（开发包 1.11 起）：不自己用 `gpio_*`、LEDC 碰 GPIO46，不调 `yk_haptic_set_settings()` 这些主固件专用的；用了振动，`permissions.device` 写了 `vibration` | `./kit check` 的输出 |
| 云能力调之前先 `yk_cloud_has()`；限额、提示词、模型不写死 | — |
| 没有密钥、令牌、账号、内部地址写在代码或日志里 | — |

## 界面

| 项 | 证据 |
|---|---|
| 颜色和字号用 `yk_round.h` 的主题；没有蓝色 | 截图 |
| 文字和能点的东西都在半径 200 的安全圆里；正文 22–24（三行放不下可以用 20），说明不小于 16 | 截图 |
| 第一次进来出提示箭头「双击：应用和回家」 | 截图 |
| 没网、没绑定、点数用完、低电量都有人话提示，不显示错误码 | 截图 |
| 中文、英文两套界面文字都放得下（日文、西班牙文账号现在显示英文） | 截图 |
| 画伙伴的（开发包 1.10 起）：在主固件里换一个伙伴再打开你的应用，`yk_yay` 跟着换；那个伙伴的图包不在时画 Pip，不报错 | 截图，日志里的 `YK_BUDDY` |

## 存储卡和共享文件夹（开发包 1.10 起，用到卡的才看；[app-guide.md](app-guide.md#存储卡和共享文件夹)）

| 项 | 证据 |
|---|---|
| 问话只在用户要用时弹（点了播放、选了一首），启动时、定时都不弹；回答过了不再弹 | 截图（问话那一张） |
| 点「不允许」以后，你的应用不报错、不再追着问；要用的地方说一句怎么去手机上打开 | 截图 |
| 短按侧键或 30 秒没点（「这次没给」）：下次要用时再问一次，不叫用户去手机 | — |
| 没插卡：照没有卡做，有一句人话，不卡住 | 截图 |
| 卡正在给电脑当 U 盘：提示「先在电脑上推出 U 盘」，推出以后再点能读 | 截图 |
| 在手机的「应用权限」里关了以后再打开你的应用：读不到，跟「不允许」一样；在手机上开回来，下次打开又能读 | 截图 |
| 读卡、写卡都不在屏幕或音频任务上，界面不卡；离开（双击）前文件都关了 | `./kit info --heap` 的输出 |
| 写自己目录的写了 `tf_card`；读共享文件夹的写了 `permissions.folders` 和用途，往外传的写了 `privacy` 的 `files` | `./kit check` 的输出 |

## 应用码（开发包 1.9 起每个应用都写 `voiceCode`，[voice-code.md](voice-code.md)）

| 项 | 证据 |
|---|---|
| 亮的码只用通用动作（0–2），或 `app.json` 的 `voiceCode.own` 里登记过的动作（8–15）；3–7 不亮（开发包 1.11 起 `./kit check` 对着代码查） | `./kit check` 的输出 |
| `voiceCode.number` 是建应用时给的正式编号，不是测试号（65280–65535） | `./kit check` 的输出 |
| 亮码时屏幕不熄（`yk_app_keep_screen_on`），收起后改回来；码停住以后用 Tikpal App 扫得到 | 截图 |
| 屏幕最上面那一条不做往下拉的手势（从顶边往下拉是系统的下拉） | — |
| 系统下拉绕不开：组件、链接表、`yk_app_start()`、`yk_app_ready()` 都在，没写 `.is_home`（[审核规则 F-05](review-rules.md)） | `./kit check` 的输出 |

## 商店素材（[从想法到上架](from-idea-to-store.md)第 1 步）

| 项 | 证据 |
|---|---|
| 图标（512×512 PNG）、至少一张截图（466×466 PNG，`./kit snap` 截的）、中文和英文的名字、一句话、介绍、使用要求都是你自己准备的，都填了：平台不代做，缺了交不了 | 开发者网站「商店素材」写「素材齐了」，或者 MCP 的 `get_store_listing` 回的 `missing` 是空的 |

## 内存和性能

| 项 | 证据 |
|---|---|
| 内部 RAM 从 ready 起的最低（`./kit info` 的 `heap.internalMinSinceReady`）不低于 40,000 字节；低于 60,000 字节在应用仓库的 README 里写明原因 | 用到最重的那一刻以后的 `./kit info` 输出（`./kit submit --heap` 带上） |
| 打开到界面出现不超过 2.5 秒；回到主固件不超过 3 秒 | 日志的时间 |
| 用了半小时以上没有重启、没有卡死 | — |
