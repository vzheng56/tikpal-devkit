# 设备公共 API

Tikpal Voice 上的应用用云能力（AI 对话、语音识别、语音合成、存数据和文件）都走设备公共 API，固件里用 `yaykit_cloud` 组件调（头文件 `devkit/firmware/components/yaykit_cloud/include/`）。地址固定是线上的，不用配。

## 权限：只给清单里写的

每个应用用自己的令牌（`yk_account_token()`，15 分钟，快过期组件自己换），令牌只许给这个应用开通的那些能力，别的一律被拒（`OPERATION_NOT_ALLOWED`）。要哪些能力，在开发者平台这个应用的「能力和权限」页申请，批了才开通；`app.json` 的 `capabilities` 只能比批的少。

## 先问 `/me`

```c
yk_cloud_me_t me;
const char *code = NULL;
if (yk_cloud_me(&me, &code) == ESP_OK && yk_cloud_has("asr")) {   // 开始时问一次；有这个能力才用
    int max_s = yk_cloud_limit("asr", "maxSeconds", 15);            // 读不到才用后面这个默认值
}
```

`/me` 回来这些：

- `capabilities`：你这个应用被授予的能力和限额（时长、字数、语言、格式、模板）。**按它调整，不写死。**
- `credits`：这台 Tikpal Voice 绑定的那个账号还剩多少点数（开发时扣的就是你绑的账号）。用完了接口返回 `CREDITS_EXHAUSTED`，界面要说人话：「点数用完了」，知道 `credits.resetAt` 就带上什么时候恢复（`yaykit_ui` 的 `yk_notice_no_credits()` 给「点数用完了，周四恢复」）。点数现在每周清一次，别写「今天」。
- `owner`：机主的昵称、语言、时区（不给邮箱这些资料）。界面语言跟着 `locale`。
- `settings`：用户在手机 App 里给你这个应用调的设置（`app.json` 里有 `settings` 的才有）。

## 能力一览

| 能力 | 组件里怎么调 | 说明 |
|---|---|---|
| `asr` 语音识别 | `yk_cloud_asr()` | 一段 WAV（16 kHz 单声道，`yk_audio_rec_*` 录）或 Ogg Opus，回文字；按下时先调 `yk_cloud_asr_warm()`，见下 |
| `tts` 语音合成 | `yk_cloud_tts()` | 回 Opus 包，直接交给 `yk_speak_opus()` 放 |
| `llm.fast` / `llm.smart` 对话 | `yk_cloud_chat()` | 用**模板名加变量**（提示词和模型在服务端，换了不用重刷固件）；简单试验也可以直接给消息 |
| 场景接口 | `yk_cloud_scene()` | 一个应用专用的一条（比如「拍照查字」），跟我们一起定 |
| `data` 小数据 | `yk_cloud_data_get/put/del/list()` | 按键存小块 JSON（进度、偏好），跟着账号走 |
| `files`、`transcribe` 文件 | `yk_cloud_file_*()` | 登记、分片直传、保存期限、转写（录音类应用） |
| `records` 记录 | `yk_app_record()` | 不用自己联网：先进 Tikpal Voice 上的发件箱，谁在线谁送 |
| 语音对话 | — | `voice.session` 目前只给 Tikpal 自己的应用；开发包的对话能力在设计中 |

## 规矩

- **调之前先 `yk_cloud_has()`**；限额从 `/me.capabilities` 读。
- **提示词、模型、音色不写进固件**：用模板名或场景接口。要新模板，提需求单。
- **只做加法**：接口和事件以后会加字段，解析时忽略不认识的字段和事件；不兼容的改动会走新版本路径，旧的至少保留 6 个月。
- **错误码原样给出**（`CREDITS_EXHAUSTED`、`NETWORK`、`OPERATION_NOT_ALLOWED`……），界面上换成人话，不显示错误码。
- **断网**：组件返回 `NETWORK`；`yk_notice_net()` 先显示「正在连」，久了提示「回 Tikpal 设置网络」。
- **一台 Tikpal Voice 同时只有一个语音请求**；对话、安装、配对不同时进行（内部 RAM 不够）。
- **识别快一点**（开发包 1.16 起）：用户按下开始说话时，调一次 `yk_cloud_asr_warm()`，趁用户还在说，先把令牌、连接和加密握手做掉（约 3 秒，看网络）。松手后的 `yk_cloud_asr()` 就在这条连接上传，串口打 `YK_HTTP up … conn=reused`。
  - **在哪里调**：它要等约 3 秒，在做识别的那个任务或另一个任务里调（作业伙伴是在查字任务里调的），不在侧键回调或界面线程里调。先开始录音，别等它返回。`yk_cloud_asr_warm()` 和 `yk_cloud_asr()` 可以在不同任务里调，但不能同时调。
  - **不用了一定调 `yk_cloud_asr_cool()`**：录得太短、没声音、用户不要这段了，都调它关掉，什么也不发。连接没有定时器，要等 `yk_cloud_asr_cool()`、下一次 `yk_cloud_asr()` 或下一次 `yk_cloud_asr_warm()` 才关，这期间一直占着约 7.2 KB 内部 RAM。30 秒只是能复用的时间：超过 30 秒、蓝牙开着、或者连接被对方关了，`yk_cloud_asr()` 就换一条新连接。`yk_cloud_asr_warm()` 还没返回时调 `yk_cloud_asr_cool()` 关不掉；等它返回以后，要是用户已经不要这段了，再调一次 `yk_cloud_asr_cool()`。
  - **开蓝牙之前先调 `yk_cloud_asr_cool()`**：蓝牙和留着的加密连接一起放不进内部 RAM。
  - 要 `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`（见[应用指南](app-guide.md)第 8 节），不然它只读一次 `/me`，不留连接。识别完连接照旧关掉。
