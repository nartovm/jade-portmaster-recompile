#!/bin/bash
# The port over the network, into the console's folder of ports:
#   install.sh ADDRESS [/storage/roms/ports]
# The first time everything goes, 2.4 GB; later only what is new. Saves and
# settings, in sandsoftime/conf, are not touched.
set -euo pipefail
cd "$(dirname "$0")/.."
host=${1:?name the console, by its address or host name}
ports=${2:-/storage/roms/ports}
. toolchain/ssh.sh
[[ -d dist/ports/sandsoftime ]] || { echo "Nothing is built yet: ./build.sh" >&2; exit 1; }
[[ $ports =~ ^/[A-Za-z0-9._/-]+$ ]] || { echo "Not a folder: $ports" >&2; exit 1; }
"${ssh_cmd[@]}" "$remote" "test -d $ports || { echo 'No folder $ports there'; exit 1; }
    ! pidof sands.aarch64 >/dev/null || { echo 'The game is running: leave it first'; exit 1; }" >&2
# rsync takes the remote shell apart at spaces.
printf -v RSYNC_RSH '"%s" ' "${ssh_cmd[@]}"
export RSYNC_RSH
new=$(mktemp); trap 'rm -f "$new"' EXIT
# FAT keeps times to two seconds. The names of what went over are checked below.
rsync -rt --modify-window=2 --partial-dir=.partial --out-format='%i %n' dist/ports/ "$remote:$ports/" |
    sed -n 's/^<f[^ ]* //p' >"$new"
if [[ -s $new ]]; then
    (cd dist/ports && tr '\n' '\0' <"$new" | xargs -0 sha256sum) |
        "${ssh_cmd[@]}" "$remote" "cd $ports && sha256sum --quiet -c - && sync"
fi
echo "$(wc -l <"$new") files went over and are the same there.
In the Ports menu: Prince of Persia The Sands of Time"
