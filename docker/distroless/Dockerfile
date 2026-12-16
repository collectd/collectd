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
      --without-libgcrypt \
      --without-libstatgrab \
      --disable-all-plugins \
      --enable-buddyinfo \
      --enable-cgroups \
      --enable-contextswitch \
      --enable-cpu \
      --enable-cpufreq \
      --enable-cpusleep \
      --enable-df \
      --enable-disk \
      --enable-entropy \
      --enable-ethstat \
      --enable-infiniband \
      --enable-interface \
      --enable-ipc \
      --enable-irq \
      --enable-logfile \
      --enable-mdevents \
      --enable-memory \
      --enable-open_telemetry \
      --enable-pcie_errors \
      --enable-processes \
      --enable-protocols \
      --enable-swap \
      --enable-tail \
      --enable-unixsock \
      --enable-users \
      --enable-write_log \
 && make -j"$(nproc)" \
 && make install-strip DESTDIR=/stage

# Used to skip the libraries the base image already provides.
COPY --from=base / /base

RUN <<'EOF'
set -eu

mkdir -p /rootfs/usr/bin /rootfs/usr/sbin /rootfs/usr/lib/collectd \
  /rootfs/usr/share/collectd /rootfs/var/lib/collectd /rootfs/run/collectd
cp /stage/usr/sbin/collectd /rootfs/usr/sbin/
cp /stage/usr/bin/collectdctl /rootfs/usr/bin/
cp -L /stage/usr/lib/libcollectdclient.so.1 /rootfs/usr/lib/
cp /stage/usr/lib/collectd/*.so /rootfs/usr/lib/collectd/
cp /stage/usr/share/collectd/types.db /rootfs/usr/share/collectd/

binaries="/rootfs/usr/sbin/collectd /rootfs/usr/bin/collectdctl
  $(echo /rootfs/usr/lib/collectd/*.so)"
# collectdctl links against libcollectdclient, which is not installed here.
export LD_LIBRARY_PATH=/rootfs/usr/lib

if ldd $binaries | grep 'not found'; then
  echo 'Unresolved shared library dependencies.' >&2
  exit 1
fi

# Copy each dependency under its soname, into the directory it was found in
# (with symbolic links such as /lib -> usr/lib resolved).
ldd $binaries |
awk '$2 == "=>" && $3 ~ /^\// && $3 !~ /^\/rootfs\// { print $3 }' | sort -u |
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
COPY --from=build --chown=nonroot:nonroot /rootfs/run/collectd /run/collectd

COPY docker/collectd.conf /etc/collectd.conf

USER nonroot

# Requires the "unixsock" plugin block of docker/collectd.conf. Flushing the
# unixsock plugin, which has nothing to flush, checks that the daemon answers
# without side effects. "listval" cannot parse collectd 6 metric names.
HEALTHCHECK --interval=30s --timeout=5s \
  --start-period=30s --start-interval=2s \
  CMD ["/usr/bin/collectdctl", "-s", "/run/collectd/collectd.sock", \
       "flush", "plugin=unixsock"]

ENTRYPOINT ["/usr/sbin/collectd", "-f"]
