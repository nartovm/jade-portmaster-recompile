#!/bin/bash
# The sources the build starts from, each pinned and checked: rePOP by its
# commit, the archives by their SHA-256.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p local/deps
cd local/deps
# rePOP (MIT), the port this one grew from. Its repository also holds the
# game's own code in translation, a picture of the game's logo and letters
# drawn from a typeface whose terms nobody has checked. The build needs none
# of that, and the paths below leave it out: git asks the server for the contents
# of these files only, and checks each against the commit.
rev=7c2a995c83e07facf582c77fc954bc3968fdd9e5
if [[ ! -e upstream/.source-$rev ]]; then
    mkdir -p upstream
    (
        cd upstream
        git init -q .
        git config core.autocrlf false
        git config remote.origin.url https://github.com/FulGerNet/rePOP.git
        git config remote.origin.promisor true
        git config remote.origin.partialclonefilter blob:none
        git sparse-checkout set --no-cone /LICENSE /docs/LICENSING.md '/port/game/*.c' '/port/game/*.h' \
            '!/port/game/resot_hd_logo_*' '!/port/game/resot_hd_font_*' /port/android/ '!/port/android/app/' \
            /port/windows/src/ /port/render/ /port/third_party/sdl-gpu-query/ \
            /port/third_party/xboxrecomp/ '!/port/third_party/xboxrecomp/tools/conformance/' \
            /source/xbox-retail/ '!/source/xbox-retail/gen/' /tools/
        git fetch -q --depth 1 --filter=blob:none origin "$rev"
        git -c advice.detachedHead=false checkout -q FETCH_HEAD
        [[ $(git rev-parse HEAD) == "$rev" ]]
        [[ ! -e source/xbox-retail/gen ]]
    )
    touch "upstream/.source-$rev"
fi
fetch_archive() {
    local file=$1 sha=$2 url=$3 dir=$4 strip=$5
    if [[ ! -s $file ]]; then
        curl -fsSL --retry 3 "$url" -o "$file.part"
        echo "$sha  $file.part" | sha256sum -c -
        mv "$file.part" "$file"
    fi
    echo "$sha  $file" | sha256sum -c -
    if [[ ! -e $dir/.source-$sha ]]; then
        mkdir -p "$dir"
        tar -xzf "$file" --strip-components="$strip" -C "$dir"
        touch "$dir/.source-$sha"
    fi
}
fetch_archive dxc.tgz 96faadc7f5c282d2ffda49804beb4c3ee38127bc252b723234e3c5cdf7aa39a1 \
    https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.9.2609/linux_dxc_2026_09_28.x86_x64.tar.gz dxc 0
while read -r name rev sha; do
    fetch_archive "$name.tar.gz" "$sha" "https://codeload.github.com/KhronosGroup/$name/tar.gz/$rev" \
        "upstream/build/deps/${name,,}" 1
done <<'PACKAGES'
glslang a57276bf558f5cf94d3a9854ebdf5a2236849a5a 02f4321a3ed01b9a9a9874f76e2d8ad078825818fcc9aae12dbf2c01674fb8af
SPIRV-Tools 7f2d9ee926f98fc77a3ed1e1e0f113b8c9c49458 0a92e4be5c0a60203048fcbfaa95061b1838038e62ccd57d7a6f17539d6d6daa
SPIRV-Headers 01e0577914a75a2569c846778c2f93aa8e6feddd 494bd30dc13ba798af70edd989f8df82c90757c8ce9433598480f5e00e04c454
PACKAGES
# The translator reads x86 with it.
if [[ ! -d py/capstone-5.0.6.dist-info ]]; then
    if command -v uv >/dev/null; then uv pip install --target py capstone==5.0.6
    else python3 -m pip install --quiet --target py capstone==5.0.6; fi
fi
