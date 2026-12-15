# syntax=docker/dockerfile:1
#
# Debian collectd image: the collectd daemon and a small set of plugins on
# debian:trixie-slim. The shared libraries are installed as Debian packages, so
# the image has a shell and apt for debugging.
#
# Build from the repository root (the opentelemetry-proto submodule must be
# checked out) or from an unpacked release tarball:
#
#   docker build -f docker/debian/Dockerfile -t collectd:debian .
#
# Run with your own configuration:
#
#   docker run -v /path/to/collectd.conf:/etc/collectd.conf:ro collectd:debian
#
# To collect the host's metrics instead of the container's, see the comments in
# docker/collectd.conf.

ARG BUILD_IMAGE=collectd/ci:debian13
ARG BASE_IMAGE=debian:trixie-slim

FROM ${BUILD_IMAGE} AS build

WORKDIR /src
COPY --exclude=docker . .

# Release tarballs ship a generated configure script and no build.sh.
RUN if [ -x build.sh ]; then ./build.sh; fi \
 && ./configure \
      --prefix=/usr \
      --sysconfdir=/etc \
      --localstatedir=/var \
      --without-libstatgrab \
      --disable-all-plugins \
      --enable-cpu \
      --enable-df \
      --enable-disk \
      --enable-interface \
      --enable-memory \
      --enable-open_telemetry \
 && make -j"$(nproc)" \
 && make install-strip DESTDIR=/stage

RUN <<'EOF'
set -eu

mkdir -p /rootfs/usr/sbin /rootfs/usr/lib/collectd /rootfs/usr/share/collectd
cp /stage/usr/sbin/collectd /rootfs/usr/sbin/
cp /stage/usr/lib/collectd/*.so /rootfs/usr/lib/collectd/
cp /stage/usr/share/collectd/types.db /rootfs/usr/share/collectd/

binaries="/rootfs/usr/sbin/collectd $(echo /rootfs/usr/lib/collectd/*.so)"

if ldd $binaries | grep 'not found'; then
  echo 'Unresolved shared library dependencies.' >&2
  exit 1
fi

# List the Debian packages that provide the shared libraries, for installing
# them in the final stage. Paths are canonicalized (/lib -> /usr/lib), because
# that is how dpkg records them.
ldd $binaries | awk '$2 == "=>" && $3 ~ /^\// { print $3 }' | sort -u |
while read -r lib; do
  dpkg -S "$(readlink -f "$(dirname "$lib")")/$(basename "$lib")"
done | cut -d: -f1 | sort -u > /packages.txt
EOF

FROM ${BASE_IMAGE}

RUN --mount=type=bind,from=build,source=/packages.txt,target=/tmp/packages.txt \
    apt-get update \
 && apt-get install --yes --no-install-recommends $(cat /tmp/packages.txt) \
 && rm -rf /var/lib/apt/lists/* \
 && useradd --system --home-dir /var/lib/collectd --create-home collectd

COPY --from=build /rootfs/usr /usr

COPY docker/collectd.conf /etc/collectd.conf

USER collectd

ENTRYPOINT ["/usr/sbin/collectd", "-f"]
