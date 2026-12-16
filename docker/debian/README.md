# collectd: debian

A collectd image based on `debian:trixie-slim`, with every plugin that
`configure` can build in the build image. The shared libraries collectd needs
are installed as Debian packages, so they receive Debian's security updates
when the image is rebuilt. The image has a shell and `apt`.

Use this variant when you need plugins that the
[`distroless`](../distroless/) variant does not include, when you want to
inspect a running container, or to install additional tools. For a smaller
image, use the `distroless` variant.

- **Runs as:** `collectd` (system user)
- **Configuration:** `/etc/collectd.conf`; the default is
  [`../collectd.conf`](../collectd.conf)

```bash
docker build -f docker/debian/Dockerfile -t collectd:debian .
docker run -v /path/to/collectd.conf:/etc/collectd.conf:ro collectd:debian
```

Plugins and host monitoring are described in [`../README.md`](../README.md).
