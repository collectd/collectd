# Container images

Each subdirectory builds a collectd image on a different base. All variants
build collectd from this repository in the `collectd/ci:debian13` image and
include `collectdctl`. They differ in their [plugins](#plugins).

| Variant      | Base image                      | Shell and package manager | Plugins  |
| ------------ | ------------------------------- | ------------------------- | -------- |
| `debian`     | `debian:trixie-slim`            | yes                       | all      |
| `distroless` | `gcr.io/distroless/cc-debian13` | no                        | selected |

## Published images

Releases are published as `collectd/collectd` on Docker Hub, for `amd64` and
`arm64`:

| Tag                             | Variant      | Built from          |
| ------------------------------- | ------------ | ------------------- |
| `<version>-debian`, `<version>` | `debian`     | release `<version>` |
| `<version>-distroless`          | `distroless` | release `<version>` |
| `debian`, `latest`              | `debian`     | latest release      |
| `distroless`                    | `distroless` | latest release      |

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

collectd logs to standard output, so `docker logs` shows its messages.

The images define a health check, which uses `collectdctl` to check that the
daemon answers on the `unixsock` socket. If you replace the configuration, keep
the `unixsock` block, or the container will be reported as unhealthy. To run the
health check manually, use the following command.

```bash
docker exec <container> collectdctl -s /run/collectd/collectd.sock \
  flush identifier=docker/unixsock/healthcheck timeout=2147483647
```

## Host monitoring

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

- `ProcDir` and `SysDir` are global options, used by most plugins that read
  `/proc` and `/sys`. Some plugins need more, see
  [Plugin notes](#plugin-notes).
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

## Plugins

The default configuration loads `cpu`, `df`, `disk`, `interface`, `memory`,
and `open_telemetry`, plus `logfile` and `unixsock` for logging and the health
check.

The `debian` image includes every plugin that `configure` can build in the
build image, except `gpu_nvidia`, which needs NVIDIA's proprietary library.

The `distroless` image includes only plugins that need no shared libraries
beyond those of the default configuration. Besides the loaded ones, these are
`buddyinfo`, `cgroups`, `contextswitch`, `cpufreq`, `cpusleep`, `entropy`,
`ethstat`, `infiniband`, `ipc`, `irq`, `mdevents`, `pcie_errors`, `processes`,
`protocols`, `swap`, `tail`, `users`, and `write_log`.

### Plugin notes

- **cgroups:** Finds cgroup file systems in the container's mount table.
  If the host's root file system is mounted inside the container, for example
  at `/host`, it finds and reports the host's cgroups from
  `/host/sys/fs/cgroup`. However, non-root users cannot read the cgroup mounts
  of other containers, resulting in "Permission denied" errors being logged.
  Without the host root mount, the container only sees its own cgroup, which
  has no child cgroups to report.
  To report the host's cgroups without mounting its root file system, you can
  run with `--cgroupns=host`. Combining a host root mount and `--cgroupns=host`
  makes the plugin read the host's cgroups twice, resulting in duplicate cgroup
  metrics ("Value too old" errors).
- **df:** `HostRoot` makes the plugin read the host's mount table and report
  the host's mount points, without the `/host` prefix. The `FSType` options
  skip all `overlay` and `nsfs` mounts, such as the root file systems and
  network namespaces of other containers: the images run as a non-root user,
  which cannot access them. Remove them if the host's own root file system is
  an `overlay`.
- **ethstat:** Reads driver statistics with an `ioctl`, which only sees the
  interfaces of collectd's own network namespace. Run with `--network=host` to
  see the host's interfaces.
- **interface:** With `ProcDir` set, reads the network namespace of the host's
  PID 1, so the container does not need host networking.
- **ipc:** Reports the System V IPC objects of collectd's IPC namespace. Run
  with `--ipc=host` to see the host's.
- **irq:** Docker hides the container's `/proc/interrupts`, so the plugin
  only works with `ProcDir` set to the host's `/proc`.
- **mdevents:** Reads `/var/log/syslog` or `/var/log/messages`. Mount the
  host's log file at the same path, for example with
  `-v /var/log/syslog:/var/log/syslog:ro`.
- **pcie_errors:** Error reporting registers are in the PCIe extended
  configuration space, which only processes with `CAP_SYS_ADMIN` can read. Run
  with `--user root --cap-add SYS_ADMIN`.
- **users:** Counts the logins in `/var/run/utmp`, which the images do not
  have. Mount the host's, for example with `-v /run/utmp:/var/run/utmp:ro`.
