#!/bin/bash
# 下载字库生成 / 版面渲染所需的 CJK 字体（均为 SIL OFL 1.1）。
#
# 固件已内置生成好的 gf_*.h，因此【烧录 / 编译无需本脚本】；
# 只有重新生成字库（python tools/gen_fonts2.py sketch）或
# 渲染效果图（python tools/render_ui.py）时才需要这些字体。
set -euo pipefail
cd "$(dirname "$0")"

dl() { # dl <url> <out>
  local url="$1" out="$2"
  if [ -f "$out" ]; then echo "skip (exists): $out"; return; fi
  echo "downloading $out ..."
  curl -fL --retry 5 --retry-delay 3 -o "$out" "$url"
}

# 霞鹜文楷（印章楷体）
dl "https://raw.githubusercontent.com/lxgw/LxgwWenKai/main/fonts/TTF/LXGWWenKai-Regular.ttf" \
   "LXGWWenKai-Regular.ttf"

# 马善政楷体（毛笔节气 / 诗句）
dl "https://raw.githubusercontent.com/google/fonts/main/ofl/mashanzheng/MaShanZheng-Regular.ttf" \
   "MaShanZheng-Regular.ttf"

echo "done."
echo "如需 Noto Serif SC / Noto Sans SC（正文 serif 与 render_ui 的 sans），"
echo "请从 https://github.com/notofonts/noto-cjk 下载，放到本目录；gen_fonts2.py 会自动优先使用。"
