# syntax=docker/dockerfile:1
#
# Distroless collectd image: the collectd daemon, a small set of plugins, and
# only the shared libraries those need that the distroless base image lacks.
# There is no shell and no package manager.
#
# Build from the repository root (the opentelemetry-proto submodule must be
# checked out) or from an unpacked release tarball:
#
#   docker build -f docker/distroless/Dockerfile -t collectd:distroless .
#
# Run with your own configuration:
#
#   docker run -v /path/to/collectd.conf:/etc/collectd.conf:ro collectd:distroless
#
# To collect the host's metrics instead of the container's, see the comments in
# docker/collectd.conf.

ARG BUILD_IMAGE=collectd/ci:debian13
ARG BASE_IMAGE=gcr.io/distroless/cc-debian13

FROM ${BASE_IMAGE} AS base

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

# Used to skip the libraries the base image already provides.
COPY --from=base / /base

RUN <<'EOF'
set -eu

mkdir -p /rootfs/usr/sbin /rootfs/usr/lib/collectd /rootfs/usr/share/collectd \
  /rootfs/var/lib/collectd
cp /stage/usr/sbin/collectd /rootfs/usr/sbin/
cp /stage/usr/lib/collectd/*.so /rootfs/usr/lib/collectd/
cp /stage/usr/share/collectd/types.db /rootfs/usr/share/collectd/

binaries="/rootfs/usr/sbin/collectd $(echo /rootfs/usr/lib/collectd/*.so)"

if ldd $binaries | grep 'not found'; then
  echo 'Unresolved shared library dependencies.' >&2
  exit 1
fi

# Copy each dependency under its soname, into the directory it was found in
# (with symbolic links such as /lib -> usr/lib resolved).
ldd $binaries | awk '$2 == "=>" && $3 ~ /^\// { print $3 }' | sort -u |
while read -r lib; do
  path="$(readlink -f "$(dirname "$lib")")/$(basename "$lib")"
  if [ -e "/base${path}" ]; then
    continue
  fi
  mkdir -p "/rootfs$(dirname "$path")"
  cp -L "$lib" "/rootfs${path}"
done
EOF

FROM ${BASE_IMAGE}

COPY --from=build /rootfs/usr /usr
COPY --from=build --chown=nonroot:nonroot /rootfs/var/lib/collectd /var/lib/collectd

COPY docker/collectd.conf /etc/collectd.conf

USER nonroot

ENTRYPOINT ["/usr/sbin/collectd", "-f"]
