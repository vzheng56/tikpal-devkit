# 表盘时间数字包用的字体

这个目录里的 `clock-round.bin`、`clock-thin.bin` 是表盘大时间的数字图包（Yay 0.3，`face.set` 下发）。它们是我们自己用 `yaykit/firmware/tools/face_clock_pack.py` 画出来的位图：0–9 和冒号，96、110 两档字号，带透明。包里没有字体文件，也没有字形轮廓。

| 包 | 字体 | 字重 | 字体文件和来源 | 许可 |
|---|---|---|---|---|
| `clock-round.bin`（圆润） | Nunito | 800 | `design/tikpal/2026-11-01-brand-kit-v1/05-fonts/Nunito-Variable.ttf`，品牌包里的原字体：276,932 字节，sha256 `bb55a5ca…85207`。最早来自 `apps/android/app/src/main/res/font/nunito.ttf`，上游是 github.com/googlefonts/nunito | SIL Open Font License 1.1，全文在 `design/tikpal/2026-11-01-brand-kit-v1/05-fonts/OFL-Nunito.txt` |
| `clock-thin.bin`（细） | Outfit | 200 | `fonts/Outfit-Variable.ttf`，原字体，没改过。取自 google/fonts 仓库 `ofl/outfit/Outfit[wght].ttf`，提交 8b0a1d0f5983：110,884 字节，sha256 `fc7287273e66929776e2ba54f144fe699080bec29f61bf649d70d871468aeade`。上游是 github.com/Outfitio/Outfit-Fonts。用户 11-25 同意下载 | SIL Open Font License 1.1，全文在 `fonts/OFL-Outfit.txt` |

OFL 1.1 原文和常见问题：<https://openfontlicense.org>

关于许可：
- **随附许可**：两种字体的许可全文都跟原字体放在一起，见上表。
- **名称**：两种字体的许可都没有声明「保留字体名称」（Reserved Font Name）。图包是我们画出来的位图，不是修改过的字体，也不用字体的名字，就叫 `clock-round`、`clock-thin`。
- **重做**：命令写在 `face_clock_pack.py` 开头。用上面两份原字体重做，跟仓库里的包一个字节不差（11-25 在 MacBook Pro 上核过，Pillow 12.2）。

| 包 | 大小 | sha256 |
|---|---|---|
| `clock-round.bin` | 18,523 字节 | `d0a4839d5ef21e3054e9dc7ddced6fe7846661fb1f81bd8d7391ea4dcc42f82c` |
| `clock-thin.bin` | 18,005 字节 | `db633ac9ef27bcd198f24f552eb232365a3ac1838006fd5a98619a82dd851f83` |
