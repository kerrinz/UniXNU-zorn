# Iris firmware loading, queues and Gen2 initialization

This is the shared host/firmware queue implementation for the video decoder
port. It is **not connected to hardware or VideoToolbox yet**. The iOS 26
wallpaper and HEIC requirements remain unverified.

The queue ABI and ring-copy algorithm are adapted from Qualcomm's Linux Iris
implementation at [`4dce97c6c265544342e716e62fd24bbb232590c5`](https://github.com/torvalds/linux/tree/4dce97c6c265544342e716e62fd24bbb232590c5/drivers/media/platform/qcom/iris).
[SOURCES.json](SOURCES.json) binds the original files and their SHA-256 values;
`upstream/` retains those files unchanged. The queue, Gen2 protocol and iOS 26
barrier adapter are GPL-2.0-only; see [the retained license](upstream/GPL-2.0).
The firmware image adapter and metadata integration are BSD-2-Clause-Patent;
the native PAS orchestration is GPL-2.0-only.

`IrisHfiQueue.c` preserves the 456-byte table, three 56-byte queue headers,
1 MiB queues, word-index units, request fields and copy-before-index ordering.
The reference header's diagram says 800 KiB per queue, but its actual constants
evaluate to 1 MiB. `iris_core.h` permits 4 KiB core packets. The implementation
uses those actual constants, not the stale diagram.

Changes needed at the host boundary:

- Fixed-width 64-bit host cookie keeps the table layout independent of host
  pointer type. Linux calls this field `device_addr` but assigns `core`, not
  a DMA address. Queue addresses remain checked 32-bit IOVAs.
- Validate firmware indices, packet sizes, available data and output capacity
  before accessing shared memory. Reject overlapping output and queue storage.
- Keep one word free, so a full queue cannot publish equal read/write indices
  and appear empty. Invalid packets are retained rather than silently skipped.
- Add an acquire barrier after the index snapshot and a barrier before freeing
  consumed space. The iOS 26 adapter uses the same full ARM64 `dsb sy` operation
  as Linux `mb()`. It does not provide cache maintenance for noncoherent memory.

The owner must serialize host calls, provide already coherent mappings, and
raise the actual video interrupt after a successful command write. The code
does not allocate memory, power on the VPU, ring a doorbell or release DMA
resources. `IRIS_HFI_CORRUPT` requires the owner to stop using the queue and
retain its resources until hardware quiescence has been established.
Formatting is only valid before exposing fresh memory to firmware or after
proven quiescence. The firmware alignment is 4 KiB; the owner must separately
round allocations to the OS CPU page size (16 KiB for the current K80 profile).

Run `python3 scripts/check-iris-hfi-queue.py --out <new-output-directory>` from
the repository root. `--native-recipe <archived-C-object.command.json>` also
compiles the shared sources and memory adapter using the actual K80 arm64e kernel command, verifies the
16 KiB page ABI and performs a relocatable driver link. The host test compiles
the pinned upstream ring functions unchanged and compares valid traffic under
ASan/UBSan, then exercises full, wrapped, corrupt and undersized transfers.

`IrisHfiGen2.c` constructs the upstream system-init and firmware-version-query
packets. UBWC parameters are explicit board inputs; none are inferred from the
host test fixtures. The tests compile the original upstream packet constructors
and compare their complete output, including all seven UBWC properties. The
response parser validates the received byte length, nested packet sizes and
count before exposing any packet. INIT success requires the submitted packet
ID, system session and success flag; a system error anywhere in the message
takes precedence. The owner must retain pending state and its deadline.
These rules still need confirmation against actual firmware responses.

The K80's current `odm_a` provided `firmware/vpu33_4v.mbn` (2,339,528 bytes,
SHA-256 `46b7c0b75a46174ecf07ca073e224cf1fb75a0fda92b29b45a874f1f0b6c407e`).
The device and local-copy hashes match. The file was copied opaquely from a
temporary read-only EROFS mount; no firmware instruction analysis or execution
was performed. The current OS3.0.308.0 source is distinct from the older stock
FDT archive and does not by itself prove PAS authentication.
[Gen2 and firmware-source evidence](../../docs/evidence/k80-ios26-iris-gen2-bootstrap-2026-11-26.json)
retains the read-only extraction and cleanup receipts. The binary remains
local and is not in Git.

`IrisFirmwareImage.c` reuses the unchanged houji `QcomMdt` parser and placement
functions, pinned in [firmware sources](../firmware/SOURCES.json). Only public
ELF loading headers are interpreted; segment bytes remain opaque. The adapter
preflights the entire image, refuses overlapping load ranges, prepares the
header/hash metadata, zeroes the caller's reservation and copies the segments.
It neither maps physical memory nor authenticates firmware. The pinned K80
file fits exactly in the 8 MiB reservation and needs 5,564 metadata bytes.

[ZornIrisResources.h](board/ZornIrisResources.h) records the currently selected
Recovery FDT's `sm8650-vidc-v2` resources, including `0x9bb00000`/8 MiB reserved
memory, SPI 174 and nonsecure streams `0x1940`/`0x1947`. This is not a claim
that XNU has reserved those pages or that the Android vendor_boot FDT was matched.

[IrisFirmwareMetadata26.cpp](../ios26-video/IrisFirmwareMetadata26.cpp) uses the
already linked iOS26 `NativeAdrenoMemory` backend, with its exact declaration
and source hashes pinned in [SOURCES.json](../ios26-video/SOURCES.json). It
allocates independent contiguous CPU pages, assembles metadata, converts the
whole pages to write-combined and takes a device reference before returning the physical
address. It rejects a runtime CPU page ABI other than 16 KiB. The PAS owner
must retain the allocation until real completion; existing native release and
quarantine rules still apply. No GPU pool or legacy 4 KiB object is used.
The MiCode MDT loader requires noncacheable metadata because secure world may
protect those pages during INIT_IMAGE; cache cleaning alone is insufficient.

The check script also accepts `--firmware <pinned-mbn>` for opaque host-buffer
staging, `--native-memory-dir <prepared-iOS26-Adreno740-directory>` for metadata
fault injection against the exact class declaration, and `--native-cxx-recipe`
for the actual kernel C++ compile command. `--native-kernel-link <link.command.json>`
adds the new objects to a separate full kernel link, sharing the existing
identical MDT backend. It does not add a startup hook or create a boot package.
The host allocator fixture tests error propagation and lifetime ordering; it
does not qualify physical allocation or cache maintenance on the device.
[Current loading and link evidence](../../docs/evidence/k80-ios26-iris-firmware-loader-2026-11-26.json)

The optional `--native-window-components <exact-native-component-recipes>`
integration adds a separate Iris lease to `IOMemoryDescriptor`, `io_map` and
`ml_map_high_window`. It keeps the existing GPU ZAP code and rebuilds all three
affected kernel objects. The lease checks the live `gPhysBase`/`real_phys_size`
range; the stock FDT `no-map` property is not treated as XNU ownership proof.
Prior foreign mappings prevent acquisition, raw-map attempts are denied, and
only the private owner may map the exact reservation before it is sealed.

[IrisFirmwareWindow26](../ios26-video/IrisFirmwareWindow26.cpp) obtains the
physical descriptor and write-combined mapping, copies the opaque load image,
executes the write barrier, checks native unmap completion, then seals the
lease before authentication. It does not expose its mapping. A failed map
cannot be used for loading; a partial load/unmap/seal failure cannot be retried.
This is a retained, one-shot reservation owner, not a completed shutdown/reload
lifecycle. The board must still establish inactive hardware and power ownership
before calling it, and order PAS_INIT_IMAGE/MEM_SETUP before copying. The
current separate kernel contains these functions but has no startup caller.
[CPU window integration and exact build](../../docs/evidence/k80-ios26-iris-cpu-window-2026-11-26.json)

[IrisFirmwareLoader26](../ios26-video/IrisFirmwareLoader26.cpp) now orders the
actual existing SCM backend: resolve the calling convention, check PAS support,
INIT_IMAGE, MEM_SETUP for relocatable images, copy/unmap/seal the reservation,
AUTH_AND_RESET, then configure the SM8650 video protection ranges. Those ranges
match the current K80 FDT pools; [SCM-SOURCES.json](../ios26-video/SCM-SOURCES.json)
pins the source, headers and recipes. The existing normal-call gate serializes
this sequence with participating GPU SCM users. It does not grant power,
clock, hardware inactivity or secure-world ownership.

`--native-pas`, together with the native-window options above, compiles this
path and adds it to the separate full kernel. Its host test executes the
production loader and SCM register/continuation code; only raw SMC, mappings,
allocation and locking are fixtures. Busy/error responses stop without retry;
only QCOM_INTERRUPTED continuation has a bounded entry count. That count cannot
bound a nonreturning SMC: a real caller still requires the independent watchdog.
Unknown execution retains resources, with no automatic shutdown/reset attempt.
Successful AUTH permits normal metadata retirement; it does not establish VPU
or queue DMA quiescence. Shutdown/reload ownership remains incomplete.
[PAS integration and exact build](../../docs/evidence/k80-ios26-iris-pas-2026-11-26.json)

[IrisGdsc.h](IrisGdsc.h) implements the direct-toggle, retain-registers,
CFG_GDSCR path selected by the K80 video domains. Unlike the GPU CX path,
MVS0C/MVS0 completion comes from control+4 bits16/15, not PWR_ON bit31.
[POWER-SOURCES.json](POWER-SOURCES.json) pins the unchanged MiCode source and
the current Recovery FDT's properties, parent supplies and interface clocks.
The host check compares complete register read/write/delay traces against the
original MiCode enable, disable and mode-switch function bodies; unsupported
branch backends abort in the fixture and never enter native builds.

[IrisGdsc26](../ios26-video/IrisGdsc26.cpp) supplies actual native MMIO and delay
operations. It requires the owner's held recursive gate, normal thread context
and exact uncached VIDEOCC mapping. It does not allocate an independent alias
or acquire the parent supply by itself. `initialize` clears HW trigger and SW
override as in the source while preserving the absent clock-wait setting.
Only MVS0 supports hardware-control mode. Normal disable remains available
after real firmware/DMA/child/clock quiescence, while its parent supply and
register interface remain held. A status timeout retains the prior logical
state, marks uncertainty and refuses further transitions; no failure reset or
power-off recovery is attempted. A blocked MMIO transaction still needs the
independent platform watchdog.

`--native-gdsc` extends the existing full native check. This builds the actual
register backend but does not connect a complete power owner or startup hook.
That GDSC-only step left the production GPU clock/GDSC implementation unchanged.
[GDSC implementation, source comparison and build](../../docs/evidence/k80-ios26-iris-gdsc-2026-11-26.json)

`--native-supplies` adds actual video consumers to the currently linked K80
board owner. VIDEOCC consumes MMCX main and MXC main; MVS0C consumes the MXC
MMCX voter, with its real MMCX→CX supply chain. They share the existing ARC
cores, aggregation, RSC transport and global VDD lock with GPU/display users.
Runtime clock floors use MiCode MIN_SVS; these do not authorize higher clock
rates without the corresponding rate votes. Native supply edges must match
the retained supplier devices before consumer membership is acquired.

The new methods permit one normal acquire/enable/disable/retire cycle. Normal
disable requires the caller to establish child/clock/DMA quiescence. Errors or
unknown outcomes retain references and stop forward; successful retirement
removes only these consumers. Request frames remain on the existing board
allocation ledger under its transport lifetime rules. The check resolves the
actual VFS source inputs and rebuilds every board-header user. Host tests use
the production owner methods with synthetic IOKit/ARC boundaries; they verify
wiring, release order and failure retention, not RPMh voltage or hardware.
[Supply integration and exact build](../../docs/evidence/k80-ios26-iris-supplies-2026-11-26.json)

`--native-clocks` extends the existing native LUCID_OLE PLL backend with
distinct VIDEOCC PLL0/PLL1 source identities. Existing GPU/GCC enum values
are retained. The configuration sequence is shared in
[LucidOleConfigure.h](../clock/LucidOleConfigure.h); the K80 video values come
from the pinned MiCode `videocc-pineapple.c`, not another device's board data.
[CLOCK-SOURCES.json](../ios26-video/CLOCK-SOURCES.json) binds the actual native
sources and compile recipes. Candidate-only VFS projections leave those
archived inputs intact and rebuild every affected header consumer.

[IrisPllConfiguration26](../ios26-video/IrisPllConfiguration26.h) uses real
IOKit mapping/context/gate checks and ordered MMIO, exposes the source's
already-running return and admits at most one hardware attempt. It cannot
be copied or moved because its bus refers to its own instance. Its caller
must already own real power and interface clocks; the adapter does not
provide them. Old GPU, modified GPU and video identities produce identical
complete IO/delay/result traces under the host matrix. Invalid native mapping
or context produces no MMIO in the boundary test. These tests use synthetic
IOKit/VDD/MMIO and do not establish live PLL rates or voltage.

The PLL-only candidate's final affected object and full 16 KiB arm64e kernel
link pass with zero undefined symbols. That step did not extend CCF dispatch
or provide board registration, parent/rate votes or startup. No boot package
or hardware test was made for that step.
[PLL implementation, source preservation and regressions](../../docs/evidence/k80-ios26-iris-pll-2026-11-26.json)

`--native-video-ccf` now connects distinct video PLL identities to the existing
CCF round/recalc, registration admission, metadata/boot-state, parent-topology,
prepare/enable, normal disable/unprepare and set-rate dispatch. It retains
previous enum ordinals and requires the matching video name, atomic source,
controller and genuine VDD/rate hooks. It does not substitute GPU identities.
[CCF-SOURCES.json](../ios26-video/CCF-SOURCES.json) pins the actual native inputs.

The host check compiles the production round/recalc functions and compares
old GPU, modified GPU and video outputs/complete IO traces, including user
limits, protection, VCO limits, short mappings and unavailable runtime PM.
Registry/divider branches abort if reached in this isolated PLL test; this
is not a full registration, rate-change or power-lifecycle test. All affected
native objects and the complete 16 KiB arm64e kernel link pass. Real board
provider storage, MXC consumers, interface clocks and startup remain pending;
the candidate is not booted. Video PLLs use the MXC main rail without a parent
supply; the later RCG MMCX dependency must preserve its separate parent chain.
[CCF dispatch and precise validation scope](../../docs/evidence/k80-ios26-iris-ccf-2026-11-26.json)

The follow-up fixes a separate source-type whitelist in `ClockVddRateChange`:
the earlier CCF candidate still refused video PLLs before PRE/POST voltage
processing. A new host regression reproduces that refusal, then compares the
actual PRE/POST functions for old GPU, modified GPU and video types. It covers
raising/lowering, prepared/unprepared state, table limits, class errors and
unknown outcomes. The voltage-class boundary is fault-injected; it is not
proof of physical voltage or a complete clock-rate transaction.

[IrisPllRailOwner26.inc](../ios26-video/IrisPllRailOwner26.inc) adds a distinct
MXC-main consumer to the actual linked board owner, separate from the VIDEOCC
runtime floor. It rechecks the real supply edge and unsupplied MXC topology,
then uses the existing `NativeVddRail` and VDD class constructors. Their corner
values and level counts match the pinned K80 GPUCC/VIDEOCC source declarations.
No voltage, clock or RPMh request is issued by this CPU preparation. Normal
retirement is allowed only before publication with untouched votes and an
inactive consumer; it unlinks only this membership. Published, active or
uncertain state is retained. Storage stays on the board's existing allocation
ledger. The provider's future publication must take over that lifetime before
any clock callback. PLL clock objects, interface clocks and startup remain
unconnected; this is not VPU or HEIC acceptance.
[PRE/POST fix, MXC lifetime and exact native link](../../docs/evidence/k80-ios26-iris-pll-mxc-2026-11-26.json)


The native resource follow-up corrects `IrisSupplyOwner26.inc`: native `reg`
properties are little-endian 64-bit address/length pairs, not big-endian FDT
cells. A real native-format fixture reproduced the earlier refusal. The
fixed parser retains full-width checks and refuses raw FDT, truncation and
wrong resources before allocation or IO.

[iris_native_adt.py](../../scripts/iris_native_adt.py) reuses the fixed official
ADT producer with [exact inputs](../ios26-video/ADT-SOURCES.json), adds the
four VIDEOCC/MVS0C/MVS0/VIDC resource nodes to a separate ADT and translates their
references to the existing native clocks and ARC suppliers. The VIDC interrupt
targets the existing GIC on the arm-io bus. Its native phandle and Darwin
alias have the same value. Removing the four video nodes and those two
properties reproduces the original ADT byte for byte. The board checks the
resolved controller and level-high SPI 174 before acquiring any resources.
The XNU resolver replay and full link ran offline. Live delivery is pending.
[Interrupt binding and native build](../../docs/evidence/k80-ios26-iris33-vidc-irq-binding-23g90.json)


[IrisVideoResources26](../ios26-video/IrisVideoResources26.h) now implements
source-owned native VIDEOCC/GDSC resource acquisition, reusing the actual K80
clock-resource and XNU APIs pinned in
[RESOURCE-SOURCES.json](../ios26-video/RESOURCE-SOURCES.json). It checks the
complete generated ADT properties, promotes only fresh unmatched base nubs,
opens them with a private claimant, and maps the VIDC and VIDEOCC apertures
separately. Both power domains use the VIDEOCC mapping. Mapping is not proof of power or permission to execute MMIO.

[IrisResourcesOwner26.inc](../ios26-video/IrisResourcesOwner26.inc) connects
this owner to the existing board: prepare resources, borrow the actual services
and both maps, then prepare the real Iris ARC and PLL MXC consumers. It does not enable
voltage, clocks or a decoder. Before borrowing, normal retirement uses the actual
unmap result and closes this claimant; failures/borrowed state remain retained.
Pure CPU allocation failures before DT mutation release their storage. Promoted
native nodes stay in the tree because the real XNU initializer transfers links.
Host fault injection compiles the production resource and bridge methods against
explicit synthetic IOKit/ARC boundaries. Native compilation and full link pass;
startup, live ownership, PLL/interface clocks and hardware acceptance remain open.
[Implementation and validation limits](../../docs/evidence/k80-ios26-iris-resources-2026-11-26.json)

[IrisPllClock26](../ios26-video/IrisPllClock26.h) now constructs actual native
PLL hardware/init/provider fields, borrowing the separate video MXC class.
The two clocks keep independent mutable state and use the K80 source FMAX/VCO
tables. Firmware parent lookup retains `bi_tcxo`; no fixed XO rate or fake live
rate getter replaces native CCF state. The existing native root must supply
its genuine rate/count/parent projections when registration is connected.

[IrisPllClocksOwner26.inc](../ios26-video/IrisPllClocksOwner26.inc) connects
those objects to the owned VIDEOCC map and retained native clock graph. It
checks the actual ADT clock cells against RPMh/GCC identities and the existing
sleep specifier, then binds the real GCC `iface` index 187. It reuses the native
controller constructor and sync method pointer without invoking CCF or MMIO.
Objects and borrowed fields use the pinned board lifetime; partial allocation
prevents re-entry. This does not implement powered unregister or shutdown.
Production constructor/owner tests with actual declarations and explicit
synthetic IOKit boundaries pass under ASan/UBSan. All affected native objects
and the full 16 KiB arm64e kernel link pass. No startup or boot package is added.
[Exact inputs and qualification limits](../../docs/evidence/k80-ios26-iris-pll-objects-2026-11-26.json)

The K80 Recovery tree assigns GCC clock 187 to VIDEOCC `iface` and 188 to
VIDC `gcc_video_axi0_clk`. MiCode leaves GCC slot 187 empty and sets bit 0
of the AHB register at `0x32004` during probe. The native provider records
that specific empty slot and publishes the AXI0 branch at 188. Board
preparation checks the provider identity and AHB readback. Runtime power
transitions manage the MMCX/MXC floors independently of AXI0.

The board probe binds the VIDC AXI reset through GCC and the XO, MVS0C and
MVS0 resets through VIDEOCC. The reset operations share the clock enable
lock for masked register updates. Host tests exercise assertion, deassertion,
the one-microsecond pulse, preservation of neighbouring bits and invalid
mappings. The 23G90 kernel linked with these operations. Their VPU startup
caller, silicon behaviour and HEIC output remain unverified.
[Recovery bindings, source pins and native link](../../docs/evidence/k80-ios26-iris-video-gcc-reset-23g90.json)


[IrisClockProbeOwner26.inc](../ios26-video/IrisClockProbeOwner26.inc) now connects
the actual interface/power acquisition to PLL0/PLL1 configuration and native
CCF parent registration. It validates the exact K80 `pineapple-videocc-v2`
compatible property before IO, preserves configuration returns 0 and 1, and
performs the source AHB/XO/sleep keep-clock writes before registration. The
existing native factory supplies real parent/core/lifecycle state. The same
prepare gate protects configuration and registration; raw failures retain the
interface lease and stop the sequence.

This method completes only the two parent clocks. It leaves interface power
held for child-clock registration and does not publish an incomplete provider
as a successful full probe. The source v2 RCG tables, child clock objects,
provider publication and normal end-of-probe runtime release still need to be
connected. Production sequence fault injection, actual MMIO adapter tests and
verbatim source keep-clock operation comparisons pass; all affected native
objects and the full 16 KiB arm64e link pass. There is no top-level startup
caller or hardware result. Shared CCF registration failures can stop that root,
so a live candidate needs bounded observation and GPU/Metal regression.
[Exact sources, implementation and validation](../../docs/evidence/k80-ios26-iris-clock-parents-2026-11-26.json)

The [VIDEOCC RCG projection](../../scripts/iris_rcg_sources.py) reuses the
actual native RCG2 backend for AHB, MVS0, MVS1, sleep and XO. Parameters are
pinned in [RCG-SOURCES.json](../ios26-video/RCG-SOURCES.json), including the
pineapple-v2 frequency-table fixups. Safe configuration and hardware control
are per-source properties. Sleep/XO use neither safe parking nor permanent
force-enable; their real source enable/disable no-op and direct set-rate path
remain distinct from AHB/MVS operation. Non-safe recalc reads HID directly and
never uses the GPU's 19.2 MHz software fallback or frequency cache.

New identities enter the existing native CCF dispatch and source registration
checks, while old enum values and GPU behavior are preserved. The
[host comparison](../../scripts/iris_rcg_validation.py) runs actual native
operations, compares full old/new GPU traces, compiles the original MiCode
recalc functions and checks metadata against source declarations. The separate
NULL-table callback check also covers video AHB/XO. The affected native objects
and full 16 KiB arm64e link pass. These are synthetic/source and compilation
results; physical clocks, full CCF parent propagation and VPU startup remain
unqualified. This backend step did not yet construct board RCG objects or
their voltage classes; their follow-ups are described below.
[Exact build, tests and limits](../../docs/evidence/k80-ios26-iris-rcg-2026-11-26.json)

The [supplied VDD companion](../clock/NativeOwnedVddSupply.cpp) now reuses the
existing native supplied ARC voltage, enable and normal recursive disable
operations. K80 VIDEOCC MMCX has a real CX parent, while the existing PLL MXC
rail is unsupplied; the parent chain is never flattened. Each runtime request
has fresh persistent actor storage. Enable frames reconstruct only the verified
immutable dependency identities, and normal disable consumes the corresponding
successful reference. Raw errors and unavailable results stop further requests.
The existing unsupplied VDD path remains unchanged behind a NULL companion.

[MMCX board preparation](../ios26-video/IrisMmcxRailOwner26.inc) creates a
separate actual consumer and source VDD class after checking the real supply
property and core identity. It performs no hardware operation. An unused,
unborrowed class can retire its own consumer normally; published or uncertain
state cannot. Actual backend/board code passes host fault and lifetime checks
through [the integrated test](../../scripts/check-iris-mmcx-rail.py), with
explicit synthetic lower ARC boundaries. All shared-header users and the full
16 KiB arm64e kernel link pass. IRQ-visible actor reclamation and final owner
shutdown remain open; normal reference disable does not establish that memory
can already be freed. The RCG follow-up below borrows this class; a startup
caller remains pending.
[Exact source, build and limitations](../../docs/evidence/k80-ios26-iris-mmcx-2026-11-26.json)

The [RCG objects](../ios26-video/IrisRcgClock26.cpp) now hold five distinct native
source identities and frequency caches. They bind MVS0/MVS1 to the actual MMCX
and MXC classes, sleep to MMCX, and AHB/XO to the source NULL tables. Sparse
pineapple-v2 voltage maxima and actual hardware/firmware parents are preserved.

The [board owner](../ios26-video/IrisRcgClocksOwner26.inc) also closes a missing
parent registration: the prior sleep firmware node was only a reference. It
checks the native ADT fixed-clock identity and VIDEOCC phandle, reads its actual
frequency/accuracy, and reuses the existing fixed-clock implementation. With
the real interface lease held and both PLLs registered, it registers sleep,
publishes that Simple provider, then registers each RCG. Error or unavailable
returns retain state and stop subsequent work. The interface lease stays held
for the remaining controller probe; no partial VIDEOCC provider is published.

The [object and owner checks](../../scripts/iris_rcg_objects_validation.py)
compare source voltage tables, use actual extracted native declarations and
inject failures at explicit IOKit/allocation/CCF boundaries. They do not execute
the complete native CCF factory or prove physical clocks. All affected native
objects and the full 16 KiB arm64e link pass; this candidate has not booted.
[Exact build and remaining work](../../docs/evidence/k80-ios26-iris-rcg-objects-2026-11-26.json)

The [read-only divider projection](../../scripts/iris_divider_sources.py)
extends the actual HUB backend with four VIDEOCC source identities. Register
locations and parent relationships come from the fixed MiCode commit in
[DIVIDER-SOURCES.json](../ios26-video/DIVIDER-SOURCES.json). Source shift0,
width4, NULL table and parent-rate propagation are preserved. No divider
register write or synthetic prepare/enable operation is introduced.

[Board objects and registration](../ios26-video/IrisDividerClocksOwner26.inc)
retain the actual MVS0/MVS1 RCG hardware, mapping and live PM metadata. They
register only with the interface lease held and the real parents ready;
error/unavailable results retain state and stop later registration. The
source-derived NULL lifecycle callbacks remain distinct from branch clocks.

The [backend comparison](../../scripts/iris_divider_validation.py) runs the
actual native read, round and recalc methods against original MiCode divider
functions with an explicit fixed-parent fixture. Old/new GPU HUB traces match.
[Object/owner tests](../../scripts/iris_divider_objects_validation.py) cover
identity, allocation and registration faults through synthetic IOKit/CCF
boundaries. All affected native objects and the full 16 KiB arm64e link pass.
The build also verifies and maps newly introduced native-header aliases that
old dependency files do not list, avoiding mixed class layouts. No full native
CCF factory or hardware acceptance is implied.
[Exact build and risks](../../docs/evidence/k80-ios26-iris-dividers-2026-11-26.json)

The Pineapple VIDC v2 controller sequence uses an exclusive XO reference
around MVS0C GDSC enable and disable. The board asserts AXI and MVS0C reset,
holds both for at least 1 ms and releases AXI first. The controller retains its
parent on unknown state and supports powered rollback before the first clock.
The native XO owner returns busy on contention.
[Controller source and tests](../../docs/evidence/k80-ios26-iris33-controller-23g90.json)

The controller requests bandwidth on the three K80 VIDC paths before enabling
MVS0C. The requests share the GPU and display ICC domain. The MM1 binding uses
the existing CommandDB reader and RPMh transport. Host tests cover withdrawal
with active GPU and display clients and a failed send on each path.
On-device bandwidth and HEIC decoding remain unverified. [Exact build and tests](../../docs/evidence/k80-ios26-iris33-icc-23g90.json)

The Iris33 controller takes separate references on GCC VIDEO_AXI0 and VIDEOCC
MVS0C after releasing the reset lines. Each acquisition reads the branch gate
through the registered core. Before hardware-domain startup, a clean unwind
drops MVS0C and AXI0 in reverse order before switching off the controller and
withdrawing bandwidth. An incomplete clock operation retains the controller
domain and bandwidth.
[Controller clock ownership and validation](../../docs/evidence/k80-ios26-iris33-controller-clocks-23g90.json)

The hardware power entry can acquire the controller in the same startup
transition or continue from an already powered controller. It holds the XO
reset lease during the MVS0 domain transition, waits for the VIDEOCC power
acknowledgement, then enables and reads back the MVS0 branch (index 2).
Before firmware starts, the board can release that gate and collapse the
domain. A confirmed clock failure unwinds the references acquired by that
call. An unknown result keeps the parent domain and bandwidth live.
[MVS0 power and native link validation](../../docs/evidence/k80-ios26-iris33-hardware-power-23g90.json)

VIDC requests its cold-start source rate on VIDEOCC index 3 through the
native CCF setter. The descending Pineapple-v2 table and source multiplier
give a request of 1,599,999,999 Hz. The selected MVS0 table entry is
1,600,000,000 Hz. The board records the returned status and CCF rate. Its
transition state now excludes another power operation while the startup
lock is released for shared regulator calls. A partial rate change holds the
clock and both domains for diagnosis.
[Startup rate and lock regression](../../docs/evidence/k80-ios26-iris33-startup-rate-23g90.json)

After the MVS0 rate request, the board writes the 12 Pineapple v2 presets
under the XO lease, preserving bits outside each mask. Three direct NoC
writes follow, including the write-one-to-clear register. The host fixture
compares the access order and barriers against the pinned vendor source.
[VIDC apertures and register setup](../../docs/evidence/k80-ios26-iris33-vidc-registers-23g90.json)

After releasing the XO lease, the board registers level-high SPI 174 through
the K80 GIC and unmasks the A2H and watchdog bits at the wrapper. The GIC
line stays masked until a receiver starts a bounded wait. The primary masks
it again and signals the XNU semaphore. The waiting thread reads wrapper
status and acknowledges the source, leaving time to process HFI messages
before the next wait. Timeout and watchdog paths keep the resources held.
The candidate has passed host regression and native full link. Firmware
message delivery still needs a live queue and a hardware run.
[IRQ registration, dispatch and retirement](../../docs/evidence/k80-ios26-iris33-irq-dispatch-23g90.json)

The stock wallpaper contains both HEVC Main color tiles and grayscale Rext
tiles; one successful NV12 tile would not establish complete HEIC rendering.


### K80 pre-firmware board probe

The 23G90 candidate schedules one Iris worker after successful Metal client
publication when the native ADT enables the SM8650 VIDC v2 device. The retained
DT root and its owner come from board startup. The worker registers the video
clocks, enables the separate MVS0C parent supply and runs the controller and
hardware sequence through IRQ installation. On normal completion it retires
the unused IRQ and releases both power domains and the supply votes. The
first failure ends the sequence and identifies the failing operation in the
kernel log. Firmware start, HFI traffic and decoded output remain pending.
[Native build and startup tests](../../docs/evidence/k80-ios26-iris33-board-probe-23g90.json)

The K80 USB serial stream reports the probe with a `K80 IRIS26` prefix,
the 32-digit boot tag, the wire slot and the most recent stage. A `pending`
row identifies the stage entered at the time of sampling. A `returned` row
adds the eight-digit hexadecimal IOReturn and the signed source error.
The corresponding tagged terminal row is required to report completion.
