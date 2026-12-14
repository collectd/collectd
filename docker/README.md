# Container images

Each subdirectory builds a collectd image on a different base. All variants
build collectd from this repository in the `collectd/ci:debian13` image and
include the same plugins: `cpu`, `df`, `disk`, `interface`, `memory`, and
`open_telemetry`.

| Variant      | Base image                      | Shell and package manager |
| ------------ | ------------------------------- | ------------------------- |
| `debian`     | `debian:trixie-slim`            | yes                       |
| `distroless` | `gcr.io/distroless/cc-debian13` | no                        |

## Building

Build from the repository root, with the `opentelemetry-proto` submodule
checked out. BuildKit (`docker buildx`) is required.

```bash
docker build -f docker/debian/Dockerfile -t collectd:debian .
docker build -f docker/distroless/Dockerfile -t collectd:distroless .
```

The `BUILD_IMAGE` build argument selects a different build image.

## Running

The default configuration exports metrics with OTLP to `localhost:4317`. Mount
your own configuration at `/etc/collectd.conf`:

```bash
docker run -v /path/to/collectd.conf:/etc/collectd.conf:ro collectd:debian
```

To collect the host's metrics instead of the container's, mount the host's
`/proc` and `/sys` and point the global `ProcDir` and `SysDir` options at them:

```bash
docker run -v /proc:/host/proc:ro -v /sys:/host/sys:ro \
  -v /path/to/collectd.conf:/etc/collectd.conf:ro collectd:debian
```

```
ProcDir "/host/proc"
SysDir "/host/sys"
```
