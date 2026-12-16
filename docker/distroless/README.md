# collectd: distroless

A small collectd image based on `gcr.io/distroless/cc-debian13`. It contains
the collectd daemon, a selection of plugins, and only the shared libraries
those need that the base image lacks. There is no shell and no package manager.

Use this variant in production, where image size and attack surface matter. To
debug, use the [`debian`](../debian/) variant or `docker debug`.

- **Runs as:** `nonroot` (uid 65532)
- **Configuration:** `/etc/collectd.conf`; the default is
  [`../collectd.conf`](../collectd.conf)

```bash
docker build -f docker/distroless/Dockerfile -t collectd:distroless .
docker run -v /path/to/collectd.conf:/etc/collectd.conf:ro collectd:distroless
```

Plugins and host monitoring are described in [`../README.md`](../README.md).
