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

The default configuration exports metrics with OTLP to `localhost:4317`. Inside
the container, `localhost` is the container itself, so point the `Exporter` at
your collector. Mount your own configuration at `/etc/collectd.conf`:

```bash
docker run -v /path/to/collectd.conf:/etc/collectd.conf:ro collectd:debian
```

To collect the host's metrics instead of the container's, mount the host's root
file system, for example at `/host`:

```bash
docker run -v /:/host:ro \
  -v /path/to/collectd.conf:/etc/collectd.conf:ro collectd:debian
```

Then point collectd at the mount:

```
ProcDir "/host/proc"
SysDir "/host/sys"

<Plugin df>
  HostRoot "/host"
  FSType "nsfs"
  FSType "overlay"
  IgnoreSelected true
</Plugin>
```

- `ProcDir` and `SysDir` are global options, used by the `cpu`, `disk`,
  `interface`, and `memory` plugins. With `ProcDir` set, the `interface` plugin
  reads the network namespace of the host's PID 1, so the container does not
  need host networking.
- `HostRoot` makes the `df` plugin read the host's mount table and report the
  host's mount points, without the `/host` prefix. The `FSType` options skip
  all `overlay` and `nsfs` mounts, such as the root file systems and network
  namespaces of other containers: the images run as a non-root user, which
  cannot access them. Remove them if the host's own root file system is an
  `overlay`.
- By default, file systems that the host mounts after the container started,
  such as a USB drive, also appear in the container and `df` will report them.
  If the host's `/` is a private mount, new mounts do not show up, and you need
  to restart the container for `df` to pick them up. You can verify this
  setting using `findmnt -o TARGET,PROPAGATION /`.
- To see later mounts without a restart, use `:rslave` on the bind. This
  requires the host's `/` to be a shared or slave mount. Check it with
  `findmnt -o TARGET,PROPAGATION /`. On a private `/`, `rslave` can prevent
  the container from starting.
- Read-only bind mounts (such as `-v /:/host:ro`) behave differently depending
  on your environment and when file systems are mounted:
  - **Linux kernel 5.12+, Docker 25+, and Docker API 1.44+:** The `ro` option
    is applied recursively, making file systems mounted below `/` (such as
    `/home` and `/var`) read-only as well.
  - **Older versions:** The `ro` option applies to `/` only. Nested mounts
    remain writable inside the container.
  - **Mounts added after container startup:** On all versions, file systems
    mounted by the host after the container starts are writable inside the
    container.

  In all cases where a mount remains writable, standard UID-based access
  control still applies.
