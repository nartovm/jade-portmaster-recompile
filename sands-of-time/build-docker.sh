#!/bin/bash
# build.sh inside a container, for any Linux with Docker or Podman:
#   ./build-docker.sh DISC.iso|DISC.zip [ArchR-R36S....img.gz]
# The compiler, the headers and the tools come from Ubuntu's archive as it was
# on one certain day (Dockerfile), so everybody builds with the same ones and
# gets the same program. The result is in dist/, and it belongs to you, not to root.
set -euo pipefail
cd "$(dirname "$0")"
die() { printf '%s\n' "$*" >&2; exit 1; }
[[ $(uname -m) == x86_64 ]] || die "This needs a computer with an x86-64 processor: the shader compiler is only made for it."
if command -v docker >/dev/null; then engine=(docker); user=(--user "$(id -u):$(id -g)")
elif command -v podman >/dev/null; then engine=(podman); user=(--userns=keep-id)
else die "Neither Docker nor Podman is here. On Ubuntu 26.04 you do not need them: use build.sh."
fi
"${engine[@]}" info >/dev/null 2>&1 || die "${engine[0]} does not answer. Is its service running, and may you use it (group docker)?"

# The folder above is needed too: the licences are there.
here=${PWD##*/}
run=(run --rm "${user[@]}" --security-opt label=disable -v "${PWD%/*}:/work" -w "/work/$here" -e "JOBS=${JOBS:-}")
inside=()
for file in "$@"; do
    [[ -f $file ]] || die "No such file: $file"
    path=$(realpath "$file")
    run+=(-v "$path:/given/${path##*/}:ro")
    inside+=("/given/${path##*/}")
done
[[ ${#inside[@]} -gt 0 || -s local/xbox-retail/default.xbe ]] || die "Name your disc image, an .iso or a .zip with one"

"${engine[@]}" build -t sands-of-time-build - <Dockerfile
"${engine[@]}" "${run[@]}" sands-of-time-build ./build.sh "${inside[@]}"
