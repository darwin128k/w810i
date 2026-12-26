#!/usr/bin/env bash
# Собирает эмулятор: берёт qemu-db2010, накладывает qemu/db2010-w810.patch и кладёт
# программу qemu-ea031 в рабочую папку. Запускать в Linux или WSL.
#   W810_WORK      рабочая папка (по умолчанию /root/w810/work)
#   W810_QEMU_SRC  куда скачать исходники (по умолчанию рядом с рабочей: ../qemu-w810i)
#   JOBS           число потоков сборки
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
work=${W810_WORK:-/root/w810/work}
src=${W810_QEMU_SRC:-$(dirname "$work")/qemu-w810i}
patch=$root/qemu/db2010-w810.patch
url=https://github.com/danylokos/qemu-db2010.git
base=60db24c5ce984972a8d57a17ba61edafd08e09a2

for tool in git ninja python3 pkg-config flex bison cc; do
    command -v "$tool" >/dev/null || { echo "нет программы $tool, список пакетов — в README.md"; exit 1; }
done
pkg-config --exists opencore-amrnb || { echo "нет пакета libopencore-amrnb-dev, список пакетов — в README.md"; exit 1; }
if [ ! -d "$src/.git" ]; then
    git init -q "$src"
    git -C "$src" remote add origin "$url"
fi
cd "$src"
# Каждая сборка начинается с чистой основы. Свои правки в этой папке не потеряются молча.
sum=$(sha256sum "$patch" | cut -d' ' -f1)
if [ "$(cat .git/w810i-patch 2>/dev/null)" != "$sum" ]; then
    if git rev-parse -q --verify HEAD >/dev/null; then
        [ -z "$(git status --porcelain --untracked-files=no)" ] || [ -f .git/w810i-patch ] ||
            { echo "в $src есть чужие правки, укажите другую папку в W810_QEMU_SRC"; exit 1; }
        git -c user.name=w810i -c user.email=w810i@localhost stash push -q -u -m "до обновления заплатки"
    fi
    git cat-file -e "$base^{commit}" 2>/dev/null || git fetch -q --depth 1 origin "$base"
    git checkout -q --detach "$base"
    git apply --whitespace=nowarn "$patch"
    echo "$sum" > .git/w810i-patch
fi
mkdir -p build "$work"
cd build
[ -f build.ninja ] || ../configure --target-list=arm-softmmu --without-default-devices --enable-tcg \
    --disable-plugins --disable-rust --disable-docs --disable-tools --disable-guest-agent --disable-werror \
    --disable-slirp --disable-curses --disable-gtk --disable-sdl --disable-opengl --disable-vnc \
    --disable-capstone --disable-virglrenderer --disable-linux-aio --disable-libnfs --disable-libiscsi
ninja -j "${JOBS:-$(nproc)}" qemu-system-arm
if [ -f "$work/qemu-ea031" ] && ! cmp -s qemu-system-arm "$work/qemu-ea031"; then
    mv "$work/qemu-ea031" "$work/qemu-ea031.old"
fi
cp qemu-system-arm "$work/qemu-ea031"
[ -f "$work/radio.txt" ] || cp "$root/profiles/radio.txt" "$work/" # станции FM-радио, список можно править
echo "готово: $work/qemu-ea031"
