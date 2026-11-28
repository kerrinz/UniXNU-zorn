# Original initializer output and K80 startup dimming

The optional `--trace-native-boot-output` candidate records the original
`usermanagerd` and `keybagd` writes to stdout/stderr. It does not redirect output,
change either program, replace an AppleKeyStore operation, or modify a syscall
result. It covers neither unified logging nor a process that never writes to
these descriptors. An empty sample is not proof that a service did not run.

The observer saves at most 16 iovecs during the held-file write and samples the
last 1024 consumed bytes of each write after the original write returns.
It retains a 512-byte usermanagerd tail and a 3072-byte keybagd tail; the larger
keybagd window prevents the observed boot-argument output from evicting its
early initialization messages. The per-write stack buffer stays bounded at 1 KiB. User memory
can change between the write and the sample. Copy failures discard the entire
sample; eviction, write errors, unsupported layouts and nonblocking lock losses
have separate counters. No file, vnode or task pointer survives a syscall.

Two independent CDC slots are emitted after the existing GPU callback gates,
before the cadence sampler waits for samples. Both use the existing 3072-byte
transport capacity. The sole consumer freezes each actor once, without retaining
a task/file/vnode pointer or placing the full log on the kernel stack. Per-actor
snapshots are not claimed to be simultaneous across actors.

`NBOOT26B` binds the boot identity and fragment index; `NOUT26` repeats the frozen
counters, `NDATA26B` carries an explicit byte offset and base64, and `NEND26B`
checks each fragment's length and FNV-1a checksum. This detects accidental
corruption, not forgery. The decoder requires both consecutive fragments,
identical counters, exact ranges and total lengths. It still accepts historical
single-packet `NBOOT26` archives. Truncation or eviction remains a failed complete
sample even when transport itself is complete.

Twenty remaining cadence slots cover 300 samples: one first sample, eighteen
full batches of sixteen, and eleven final samples. The packet regression reserves
both initializer slots and verifies the full cadence sequence. The limits remain
30 normal frames and 38 total transfers. Use `decode-native-boot-output.py` on the
archived raw CDC stream.

`--startup-dim10` additionally reuses the existing K80 O11 DSI v2.8 transport in
[ZornDsiBrightness.h](../../../native/display/ZornDsiBrightness.h), with the
iOS26 lifetime adapter in
[ZornStartupBrightness26.inc](../../../native/display/ZornStartupBrightness26.inc).
It runs once before root registration and the PID1-triggered GPU/display worker,
requires the live independent Recovery deadline, and aborts startup on failure.
It retains an uncertain mapping until Recovery. Completed transfers release
their mappings normally. No panel reset, clock change, external memory DMA or
new userland patch is introduced.

The dark-room target is 10% of the **measured boot DBV**, bounded to raw 15–64;
it never brightens a lower/off panel. For example, 307 becomes 30. DBV is not a
calibrated percentage of optical brightness or a working iOS slider. The legacy
default remains its original fixed limit of 64. Existing K80 source provenance
and hardware evidence are in the
[brightness record](../../../docs/progress-2026-10-28-brightness.md).

The native build must rebuild `sys_generic.c` and the UFS owner with the selected
16 KiB arm64e recipes, then fully link and package the candidate. Link, package,
and ready manifests bind the included sources. Host checks exercise the actual
C observer and C++ encoder under sanitizers, including partial writes, malformed
iovecs, copy errors, contention, snapshot freezing, the observed 2794-byte initializer size, maximum
fragment sizes and damaged transmission;
the existing brightness checks also exercise the explicit dim10 policy.
Neither host checks nor compilation establish real panel behavior or restored
system Apps.

The first two-fragment hardware run (`b255eba5`) received 120 bytes from
usermanagerd and 2794 from keybagd without reported eviction, copy errors or
contention loss. Some sampled bytes are not printable text: complete transport
and zero observer loss do not establish a byte-exact audit of the native writes.
The readable messages report a missing system keybag and a failed keybag update;
they do not establish why the personal session is absent. This run returned to
TWRP at 335.15 seconds and confirmed DBV 307 → 30, but emitted no cadence samples
and did not reach a visible desktop. It is a diagnostic result, not UI acceptance.
