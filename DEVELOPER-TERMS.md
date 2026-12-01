# Tikpal 开发者协议（草稿）

> **草稿，待律师定稿，现在不生效。** 这里只列要点，让受邀的开发者提前知道大概；措辞、期限、责任、适用法律都要律师定稿、Tikpal 确认以后才发正式版。
>
> - 正式版发布以前，你用开发包只受 [LICENSE](LICENSE) 约束；提交和上架只收 Tikpal 邀请的开发者（见 [AGENTS.md](AGENTS.md) 第 1 节）。
> - 正式版会写版本号和生效日期，改版时打标签，旧版留在历史里；立项单会加一项「我已读并同意开发者协议 vX」。
> - 这一版草稿照「只交程序」改过：你只交编好的程序，不交源码；第 1、2、6 条跟着改了，加了第 8 条「你的保证」、第 9 条「抽查」，后面的条号往后挪了两位。
> - 下面的任何一条都可能在定稿时改。

签约主体：**Spatial Therapy Inc**。

## 要点

1. **代码归谁，交什么。** 你写的应用代码归你。开发包归 Tikpal，照 [LICENSE](LICENSE)。交审时你只交编好的程序（镜像、带名字的编译产物、编译设置）、`app.json`、打包后的小程序和自测报告，**不交源码**；Tikpal 也不要你把代码放到 GitHub 或别的地方。你交来的这些，Tikpal 只用来审核、签名、分发、排错和第 9 条的抽查。
2. **你给 Tikpal 的授权。** 你授权 Tikpal 为审核和排错分析你交的程序（包括反汇编、在测试设备上运行），给你交的那一份签名、在应用市场分发、给用户自动更新，并为审核和排错保留副本；Tikpal 不为此付费。授权到什么时候、下架以后怎么办，由律师定。
3. **上架和下架。** 上不上架由 Tikpal 决定。发现安全问题、违反本协议、用户投诉或法律要求时，Tikpal 可以暂停或下架；已经装在用户设备上的，可以停止更新、从应用市场撤下。尽量提前通知你，紧急的先下架后通知。
4. **云能力。** AI 对话、语音识别、语音合成、存数据等由 Tikpal 提供，按用量扣**用户账户的点数**，跟 Tikpal 自己的应用一样；每个应用有限额，立项时定。开发者现在不付费、不分成；以后可能调整，会提前通知。
5. **收费。** 现在应用都免费（`app.json` 的 `pricing` 只有 `free`）。你不在应用里另外收费，也不引导用户到别处付费。以后开放付费另定。
6. **隐私。** 应用不收集用户的个人信息；确实要收集的，立项时说明、应用页写清、得到用户同意。应用的数据只交给 Tikpal；Tikpal 只把它交给提供服务所需的处理方（包括模型服务商），不用于别的用途。面向儿童的应用照 Tikpal 的儿童规则。审核时 Tikpal 会处理你的开发者账号资料、你交的东西和日志，正式版会写清楚怎么处理。审核时，Tikpal 会把你交的东西里能读的部分（`app.json`、商店素材、程序里的文字、打包后的小程序、机器检查程序的结果）交给它选用的 AI 模型服务商读，只为这次审核；Tikpal 只选不拿这些数据训练模型的服务。你不交源码，AI 也不读源码；第 9 条抽查时交来的源码，只用来做那次核对。具体是哪家、存多久，正式版写清楚。
7. **不许做的。** 恶意代码；绕过签名或审核；冒充别的应用或 Tikpal；碰别的应用的数据、分区和硬件资源；擦用户数据；违法、色情、暴力、侵权的内容；未经允许录音、录像；在单子或仓库里放别人的个人信息。
8. **你的保证。** 你保证：
   - 你交的程序，就是用 Tikpal 官方开发包（你在提交包里写的那一版）和它的官方编译设置，从你的源码编出来的，编完没有改过；
   - 程序里没有没声明的功能：它做的事跟 `app.json`、批了的能力、商店介绍说的一样，没有藏起来、到某个时间或条件才打开的功能；
   - 每个发出去过的版本，你都留好它的源码和当时用的开发包版本。留多久由律师定。
9. **抽查。** 出了问题（比如安全事件、用户投诉、法律要求）或者抽查时，Tikpal 可以要求你在限期内交出指定版本的源码。Tikpal 用你写的那一版开发包和官方编译设置重编，编出来的程序要跟你交的那一份一字不差。交来的源码只用来做这次核对，做完删掉。到期不交，或者对不上，Tikpal 可以下架你的应用、停用你的开发者账号。限期多长、多久抽一次、源码怎么交、做完多久删、要不要赔偿，由律师定。
10. **版本和更新。** 版本号只往上走；每一版都要重新审核；有安全问题时，Tikpal 可以要求你限期修复。
11. **不保证。** 开发包和服务按现状提供；云能力和限额可能调整，会提前通知。
12. **责任和终止。** 各自对自己的部分负责，你对应用的内容负责；任何一方都可以终止。终止以后已经上架的应用怎么处理，由律师定。
13. **适用法律。** 由律师按签约主体定。
14. **引用。** Tikpal 的隐私政策；网站的用户条款发布以后一并引用。

---

# Tikpal Developer Agreement (draft)

> **A draft, to be finalised by a lawyer; not in effect.** It lists the main points so that invited developers know
> roughly what to expect. The wording, terms, liability and governing law are settled by a lawyer and confirmed by
> Tikpal before a final version is published.
>
> - Until then, your use of the kit is governed by the [LICENSE](LICENSE) alone, and only developers Tikpal has
>   invited can submit and publish apps (section 1 of [AGENTS.md](AGENTS.md)).
> - The final version will carry a version number and an effective date, and each new version is tagged, the old ones
>   staying in the history; the Proposal form will gain an "I have read and agree to the Developer Agreement vX" box.
> - This draft follows "the program only": you hand in the built program, not the source. Points 1, 2 and 6 change
>   with it; point 8, "What you promise", and point 9, "Spot checks", are new, and the points after them move down
>   by two.
> - Any point below may change when the agreement is finalised.

Contracting party: **Spatial Therapy Inc**.

## Main points

1. **Who owns the code, and what you hand in.** The code of your app is yours. The kit is Tikpal's, under the
   [LICENSE](LICENSE). For the review you hand in only the built program (the image, the build output with its names,
   the build settings), `app.json`, the built mini app and the self-test reports, **not the source**; nor does Tikpal
   ask you to put the code on GitHub or anywhere else. Tikpal uses what you hand in only to review, sign, distribute
   and troubleshoot the app, and for the spot checks in point 9.
2. **What you allow Tikpal.** You allow Tikpal to analyse the program you hand in for the review and for
   troubleshooting (taking it apart and running it on test devices among that), to sign the very copy you handed in,
   distribute it in the app store, update it on users' devices automatically and keep copies for review and
   troubleshooting, without payment for this. How long this lasts and what happens after an app is withdrawn is for
   the lawyer to settle.
3. **Publishing and withdrawal.** Tikpal decides whether an app is published. For a security problem, a breach of this
   agreement, user complaints or a legal requirement, Tikpal may suspend or withdraw it; for copies already on users'
   devices, it may stop updates and remove the app from the store. Tikpal tells you beforehand where it can, and
   afterwards in urgent cases.
4. **Cloud features.** AI conversation, speech recognition, speech synthesis, storage and the like are Tikpal's, and
   use the **points of the user's account**, as Tikpal's own apps do; each app has limits, set at its proposal.
   Developers do not pay and do not share revenue for now; this may change, with notice beforehand.
5. **Charging.** Apps are free for now (`pricing` in `app.json` takes only `free`). You do not charge in the app or
   send users elsewhere to pay. Paid apps, if they come, will be agreed separately.
6. **Privacy.** An app does not collect users' personal information; where it truly must, say so in the proposal and on
   the app's page, and ask the user's consent. An app's data goes only to Tikpal, which passes it only to the processors
   it needs to provide the service (model providers among them) and uses it for nothing else. Apps for children follow
   Tikpal's rules for children. For the review Tikpal handles your developer account's details, what you hand in and
   your logs; the final version will say how. For the review, Tikpal gives what in your submission can be read
   (`app.json`, the store listing, the text in the program, the built mini app, the results of the machine checks of
   the program) to an AI model provider of its choosing to read, for that review only; Tikpal chooses only services
   that do not train models on this data. You hand in no source, and the AI reads none; source handed in for a spot
   check under point 9 is used for that check alone. The final version will name the provider and say how long the
   data is kept.
7. **Not allowed.** Malicious code; getting around signing or review; posing as another app or as Tikpal; touching
   other apps' data, partitions or hardware; erasing users' data; illegal, pornographic, violent or infringing
   content; recording sound or pictures without permission; putting other people's personal information in issues or
   repositories.
8. **What you promise.** You promise that:
   - the program you hand in was built from your source with Tikpal's official kit (the version named in the
     package) and its official build settings, and was not changed after it was built;
   - the program does nothing that is not declared: it does what `app.json`, the approved capabilities and the store
     description say, with no hidden feature, and none that turns on at a certain time or under a certain condition;
   - for every version that went out, you keep its source and the kit version it was built with. How long is for the
     lawyer to settle.
9. **Spot checks.** When something goes wrong (a security incident, user complaints, a legal requirement, say), or
   for a spot check, Tikpal may ask you to hand in the source of a given version by a deadline. Tikpal rebuilds it with
   the kit version you named and the official build settings, and the program that comes out must be the same, byte
   for byte, as the one you handed in. Source handed in is used for that check alone and deleted when it is done. If
   it is not handed in by the deadline, or does not match, Tikpal may withdraw your apps and suspend your developer
   account. How long the deadline is, how often checks are made, how the source is handed in, how soon it is deleted
   and whether damages are owed are for the lawyer to settle.
10. **Versions and updates.** Version numbers only go up; every version is reviewed again; for a security problem
    Tikpal may ask for a fix by a deadline.
11. **No warranty.** The kit and the services are provided as they are; cloud features and limits may change, with
    notice beforehand.
12. **Liability and termination.** Each party answers for its own part, and you for your app's content; either party
    may end the agreement. What happens to published apps then is for the lawyer to settle.
13. **Governing law.** For the lawyer to settle, according to the contracting party.
14. **References.** Tikpal's privacy policy; the website's terms of use once they are published.
