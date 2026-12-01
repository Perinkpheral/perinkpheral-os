# Documentation

Start with the [device guide](https://perinkpheral.dev/start) for assembly,
[USB flashing](https://perinkpheral.dev/flash) and
[Wi-Fi and application setup](https://perinkpheral.dev/setup).
The site's source lives in [perinkpheral-dev-portal](https://github.com/Perinkpheral/perinkpheral-dev-portal).

## Source references

| Topic | Maintained source |
|---|---|
| Rules, current phase and the map of sources (start here) | [CLAUDE.md](../CLAUDE.md) |
| Firmware behaviour | [specification.md](specification.md) |
| Build, flash and bench recipes | [AGENTS.md](../AGENTS.md) |
| Application development guide | [English HTML](guide/source/guide.html), [Russian translation](guide/source/guide.ru.txt) |
| Response format examples | [Runnable polls and simulator tests](examples/poll-formats/) |
| User manual | [English HTML](manual/source/manual.html), [Russian translation](manual/source/manual.ru.txt), [picture and PDF recipes](manual/README.md) |
| Perinkpheral OS ABI and compatibility | [host_api.h](../sdk/host_api.h), [frozen ABI notes](../sdk/abi/README.md) |
| Device HTTP API, including recovery | [OpenAPI](api/openapi.yaml) |
| Security model | [SECURITY.md](../SECURITY.md) |
| Test coverage and hardware results | [Manual acceptance](testing/acceptance.md), [stability testing](testing/stability.md), [load testing](testing/load.md), [20 November acceptance](testing/acceptance-2026-11-20.md), [host test plan 0.2.1](testing/test-plan-0.2.1.md) |
| Jersey study and Cyrillic review | [Closed replacement study and pending Cyrillic panel acceptance](testing/jersey.md) |
| Panel and board findings | [Hardware bench notes](../hardware/README.md) |
| Enclosure source and printable files | [Rev 1](../hardware/step/rev1/), [exporter](../tools/case/README.md) |
| Simulator behavior and limits | [Simulator](../tools/simulator/README.md) |
| Release history | [CHANGES.md](../CHANGES.md) |

## Generated and local material

The application guide and user manual PDFs are each built in English and Russian
from the sources above and attached to
[firmware releases](https://github.com/Perinkpheral/perinkpheral-os/releases/latest).
They are not committed. Fonts, icon tables, guide screenshots, reviewed manual
pictures and frozen ABI fixtures are deliberate tracked inputs or outputs;
see [the checking recipes](../AGENTS.md).
Do not remove them as build debris.

Build products belong under `build/` or a tool's ignored build directory.
Raw bench captures and flash backups stay local under `build/`; retained historical
working notes and completed experiment captures may live in `build/archive/`.
Flash backups can contain credentials and are not documentation to publish.
Original case renders live in ignored `hardware/render/`; the portal keeps the
optimized images it serves. Current findings belong in the references above,
not in a second roadmap or changelog at the repository root.

The [repository overview](../README.md#related-repositories) links the applications,
IDE plugin, Home Assistant integration and site.
