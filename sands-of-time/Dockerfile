# The computer the port is built on, the same for everybody: Ubuntu 26.04 as it
# was on 25 December 2026, with Clang 21. build-docker.sh uses it.
FROM ubuntu:26.04@sha256:a8417def3fc37c2d8cf513fe69ef871d415a45a27847779fae461c5047710edd
ENV LANG=C.UTF-8 DEBIAN_FRONTEND=noninteractive
# The archive of a certain day is only served over HTTPS: certificates first.
RUN apt-get update -q && apt-get install -yq --no-install-recommends ca-certificates \
 && printf 'APT::Snapshot "%s";\n' 20261225T000000Z >/etc/apt/apt.conf.d/50snapshot \
 && apt-get update -q && apt-get install -yq --no-install-recommends clang-21 lld llvm-21-dev \
        pkgconf e2fsprogs curl unzip xz-utils patch git rsync python3 python3-pip dpkg-dev gcc libc6-dev libclang-rt-21-dev
# gcc and the runtime of the sanitizers are for the tests (toolchain/test.sh).
# Packages for ARM64 are unpacked beside the sources, never installed: the lists stay.
ENV HOME=/tmp
WORKDIR /work
