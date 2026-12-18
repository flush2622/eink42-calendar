# 字体（均为自由字体，SIL OFL 1.1）

本目录字体仅在**重新生成字库**（`python tools/gen_fonts2.py sketch`）或**渲染版面效果图**（`render_ui.py`）时需要；固件已内置生成好的 `gf_*.h`，烧录/编译无需字体。

## 已随仓库提供

| 文件 | 字体 | 用途 | 来源 |
|---|---|---|---|
| Barlow-Bold.ttf / Barlow-SemiBold.ttf | Barlow | 版面效果图拉丁字 | [Google Fonts](https://fonts.google.com/specimen/Barlow) |
| BebasNeue-Regular.ttf | Bebas Neue | 版面效果图标题 | [Google Fonts](https://fonts.google.com/specimen/Bebas+Neue) |

## 按需下载（体积较大，未随仓库提供）

运行 `bash fonts/download.sh` 一键下载：

| 文件 | 字体 | 用途 | 来源 |
|---|---|---|---|
| LXGWWenKai-Regular.ttf | 霞鹜文楷 | 印章楷体（农历月名） | [lxgw/LxgwWenKai](https://github.com/lxgw/LxgwWenKai) |
| MaShanZheng-Regular.ttf | 马善政楷体 | 毛笔节气、诗句 | [Google Fonts](https://fonts.google.com/specimen/Ma+Shan+Zheng) |

另有 **Noto Serif SC**（正文/艺术数字 `serif`）与 **Noto Sans SC**（`render_ui.py` 的 `sans`）：Windows 已内置于 `C:/Windows/Fonts/Noto*SC-VF.ttf`；也可从 [notofonts/noto-cjk](https://github.com/notofonts/noto-cjk) 下载放到本目录，`gen_fonts2.py` 会自动优先使用。

## 许可

以上字体均为 [SIL Open Font License 1.1](https://openfontlicense.org/)。可自由使用、修改、再分发（保留版权声明，不得单独出售字体本身）。
