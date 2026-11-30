# forkop-relay

`kmod-forkop-relay` builds `forkop_relay.ko` and loads it at boot. It moves
Phobos encoding, decoding, STUN/RTP framing and keepalives into the kernel.
WireGuard remains a separate `kmod-wireguard` device.

Based on [awgm-relay at fbb2e2f](https://github.com/miuirussia/awg-manager/tree/fbb2e2f48abcb8b4c6a2387afb4cac27ce7678b6/kmod/awgm-relay),
under GPL-2.0; the original authorship and license are preserved. The codec is
the upstream independent implementation, without vendored GPL-3 Phobos code.
This port targets OpenWrt's Linux 6.12 and also builds on Linux 6.18.
Legacy version 0 replies are accepted, matching the Go codec.

The port adds modern kernel APIs, namespace-aware sockets, an outer routing
mark and source port, full-size UDP buffers, and a tagged loopback bridge for
sing-box outbounds. Explicit `obfuscate-bytes=0` is preserved for MEDIA.

## sing-box

With the updated `sing-box-forkop`, set `"kernel": true` on a `phobos` endpoint.
The module is selected automatically; the log reports
`using forkop-relay kernel Phobos obfuscation`. The internal WireGuard socket
stays in a private namespace, requiring `CAP_SYS_ADMIN` as well as
`CAP_NET_ADMIN`.

Direct IPv4 peers use kernel UDP sockets. With `detour`, interface binding or
another custom outbound requirement, a Go UDP bridge forwards the encoded
packets through that outbound. The module still handles all Phobos transforms.
The bridge supports domain names resolved by the outbound, UDP session recovery
and network changes. IPv6 peers use this bridge as well.

NONE, STUN and MEDIA are supported. AUTO, custom MEDIA PT/SSRC/clock, or an
obfuscation limit above 65535 use the existing Go Phobos relay. A missing module
or exhausted module slots also falls back to that relay. There are 16 global
slots and a bounded receive queue of 1024 packets per slot. Direct peers sharing
a nonzero outer listen port use the Go relay when there is more than one target.

The firmware pins the `1.14.4-r25` release APK by URL and SHA-256. That
release includes the matching transport changes. An older sing-box APK does
not acquire them by rebuilding the kernel module.

To test local sing-box changes before publishing another release, build an APK
from the sibling repository, then replace the sing-box download descriptor in
`apk/` with that local APK:

```sh
cd ../sing-box-forkop
./build.sh --arch aarch64_cortex-a53 --format apk --version 1.14.4-r25 \
  --output ../GL-MT3600BE/artifacts/forkop-relay
```

Local package changes require `./build.sh reset-sources` before a firmware build
when the OpenWrt tree was already prepared.

## Control interface

Root controls the module through `/proc/forkop_relay/{add,del,list,version}`.
`list` contains counters and endpoints, never the key. Each write is one command.

```text
add: 127.0.0.1:PORT IPv4:PORT transform=phobos key=HEX masking=none|stun|media max-dummy=4 obfuscate-bytes=16 local-netns=FD source-port=0 fwmark=0 bridge=0
del: 127.0.0.1:PORT
```

The first port identifies the relay within the control caller's network
namespace. `local-netns` is an optional open namespace FD belonging to the
writing process; it places the inner socket in WireGuard's private namespace.
The target and outer socket belong to the caller's current namespace.
Both namespaces require `CAP_NET_ADMIN`. `source-port=0` selects an ephemeral
outer port; `fwmark` accepts decimal marks through 2147483647.

`bridge=1` requires a loopback target. Module-to-bridge datagrams have an 8-byte
header: ASCII `FKR1`, one kind byte, then three zero bytes. Kinds 1–4 identify
the original WireGuard packet; 0 identifies a STUN control packet; 128 with an
empty payload acknowledges receipt of a decoded WireGuard packet. The bridge
strips these headers before sending through the outbound. Bridge-to-module
datagrams contain the unmodified encoded server payload. The source port is
pinned so unrelated local sockets cannot inject bridge metadata.

Normal close and failed startup delete owned relays. After a process is killed
without cleanup, remove its stale entries with `del` in the same outer namespace
before restarting it, or unload the module when no relays are in use.

## Checks

```sh
make -C packages/forkop-relay/tests
make -C packages/forkop-relay/tests codec_cli
PHOBOS_REFERENCE="$PWD/packages/forkop-relay/tests/codec_cli" \
  go -C ../sing-box-forkop test ./transport/phobos -run TestReferenceCodec -count=1
```

The Go kernel tunnel tests can require this module instead of accepting fallback:
set both `SING_BOX_TEST_KERNEL_WIREGUARD=1` and `SING_BOX_TEST_FORKOP_RELAY=1`,
then run `TestKernelWireGuardTunnel` with the repository's WireGuard/gVisor build
tags inside an isolated Linux network namespace with the required capabilities.
