# 上手：从零到第一次写进 Tikpal Voice

大约半小时，大半是等 ESP-IDF 下载。

## 要准备的

- 一台 Mac（Apple 芯片或 Intel 都行），装了 Xcode 命令行工具（没装的话 `./kit setup` 会弹窗让你装）。
- 一台测试用的 Tikpal Voice，装着 Tikpal 主固件（正式版就行），连着 Wi-Fi。
- 一个 Tikpal 账号：自己注册，在 Tikpal App 里扫码绑你测试用的 Tikpal Voice，再把账号**私下**告诉我们（不要写在公开的单子里）。我们把它加进内部测试名单，给你开发用的点数。
- 一根能传数据的 USB-C 线。

## 1. 装环境（只做一次）

```bash
git clone https://github.com/vzheng56/tikpal-devkit.git
cd tikpal-devkit
./kit setup
```

`setup` 把 ESP-IDF 5.5.5 装到 `~/esp/esp-idf-v5.5.5`，钉在开发包要的那个提交上，再装 ESP32-S3 的编译工具。已经有同一个提交的 ESP-IDF（`$IDF_PATH` 或 `~/esp/esp-idf`），就直接用它。在国内下载慢，用 `./kit setup --cn`：ESP-IDF 走 Gitee，编译工具走乐鑫的国内镜像。

## 2. 起一个应用

```bash
./kit new my-timer             # 在当前目录下建 my-timer/；--dir <目录> 放别处
cd my-timer
```

`my-timer/` 是一个新的 git 仓库，里面是模板（一个计数器：点屏幕加一，按住侧键清零），已经改好了名字：

| 文件 | 是什么 |
|---|---|
| `app.json` | 应用清单：名字、版本、怎么打开、要哪些能力（[规范](app-json.md)） |
| `main/main.c` | 程序：启动顺序、界面、侧键、命令、退出前写结果 |
| `main/counter.c` | 应用的逻辑，纯 C，不依赖 ESP-IDF |
| `test/run.sh` | 主机测试：在电脑上测 `counter.c` |
| `devkit/` | 开发包（git 子模块），钉在建应用时的版本，只读 |
| `kit` | 这个应用的 `kit` 命令 |
| `CLAUDE.md`、`.claude/skills/tikpal-app/` | 给 Claude Code 看的规矩和做法 |

源码留在你这里：交审只交编好的程序，不交源码，也不用推到 GitHub。要不要另外放到哪里备份、公开还是私有，你自己定。改了就提交进 git：交审时 `./kit check` 要没有没提交的改动；每个发出去的版本，源码和开发包版本都留好，抽查时要交（[从想法到上架](from-idea-to-store.md)第 2 节）。

放到别处的仓库，别人（或换一台电脑）`git clone` 下来以后，第一次跑 `./kit` 会自己把 `devkit/` 拉下来。

## 3. 编译

```bash
./kit build
```

第一次要几分钟（还要从乐鑫的组件库下载 LVGL 这些依赖），之后只编改了的。编完会跑主机测试，并检查镜像不超过 3.5 MB。

## 4. 写进 Tikpal Voice

用 USB 线把 Tikpal Voice 接到 Mac 上（开着就行，不用按任何键）：

```bash
./kit install --slot 2
```

它先让 Tikpal Voice 进恢复器，把镜像写进位置 2，然后直接打开。位置 1 是 Tikpal 主固件，碰不到；也不擦别的。位置 2 原来有应用的会被换掉（以后可以从主固件的「我的应用」再装回来）。

打开以后：

- **点**屏幕加一，**按住**侧键清零；
- **短按**侧键息屏，再短按侧键亮屏，这一下只点亮、不交给你的代码；屏黑着时点屏没反应，跟 Tikpal 主固件一样（侧键的意思每个应用都一样，见[设计规范](round-screen-design.md)第 6 节）；放着不动，到 Tikpal 主固件设的息屏时间也会自己熄（开发包 1.17 起，[app-guide.md](app-guide.md#熄屏)）；
- **双击**侧键开应用环，点中间回主固件；
- 回到主固件以后，双击开应用环也能看到它，点它再打开。

## 5. 看它在干什么

```bash
./kit logs 60       # 60 秒的日志（MY_TIMER_TAP、YAY_APP …）
./kit snap          # 截图存成 snap.png
./kit heap          # 内存；底线读 ./kit info 的 heap.internalMinSinceReady：不低于 40,000 字节
./kit info          # Tikpal Voice 上现在跑的是什么、三个位置各装着什么
```

## 6. 接下来

- 读[应用开发指南](app-guide.md)：组件怎么用、侧键归谁、怎么回到主固件、怎么给伙伴留结果。
- 读[Tikpal Voice 应用设计规范](round-screen-design.md)：颜色、字号、安全圆、提示怎么写。
- 把 `counter.c` 换成你的逻辑，把界面换成你的。
- 要联网的：只用开发包的云能力（`yk_cloud_*`）的，在 `app.json` 的 `capabilities` 里写要哪些就行；应用自己连 Wi-Fi 上网或进局域网的（自己起 Wi-Fi、连自己的服务器或家里的设备），在 `permissions.device` 写 `network`，到开发者平台「能力和权限」申请，批了才能交（[app.json](app-json.md)）。镜像里有网络，却既没要云能力、也没写 `network`，交不上。写了 `network`、又用了麦克风、TF 卡或共享文件夹的，审核看得更仔细。
- 做完先 `./kit build --release` 再 `./kit check`，全过了照[从想法到上架](from-idea-to-store.md)在开发者平台提交。

## 出问题了

| 现象 | 怎么办 |
|---|---|
| `没找到 ESP-IDF` | 在开发包目录跑 `./kit setup` |
| `install` 说找不到 Tikpal Voice | 换一根能传数据的线；`ls /dev/cu.usbmodem*` 要能看到它 |
| `install` 卡住、Tikpal Voice 黑屏 | 拔线再插；它重启以后照常回到主固件。不要按住侧键插线（那会进下载模式） |
| 编译说依赖锁变了 | `dependencies.lock` 跟着开发包走，别手改；换开发包版本以后重编一次再提交 |
| 镜像超过 3.5 MB | 少放图和字；图放 PSRAM 解码，别整张编进程序 |
