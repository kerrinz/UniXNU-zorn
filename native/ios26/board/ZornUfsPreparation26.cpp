// SPDX-License-Identifier: BSD-2-Clause-Patent
// Mechanically extracted retained K80 initializer, source-reference only.
// This preserves its existing mapping/queue/SMMU/power/TUR behavior. It is not
// installed, not called by the readonly binder, and grants no ownership.
#include "ZornUfsPreparation26.h"
#include <kern/clock.h>
#include <kern/task.h>
#include "GccUfs.h"
#include "GiuliaSmmuTakeover.h"
#include "TransferPoll.h"
#include "ZornDataStorePolicy.h"
namespace ZornUfsCore26 {
#include "RootTransportLayout.h"
static uint32_t read32(uintptr_t base, unsigned offset)
{
	return *reinterpret_cast<volatile uint32_t *>(base + offset);
}

static void write32(uintptr_t base, unsigned offset, uint32_t value)
{
	*reinterpret_cast<volatile uint32_t *>(base + offset) = value;
}

static uintptr_t mapPhys(uint64_t phys, uint64_t length, OSSharedPtr<IOMemoryMap> &keep)
{
	OSSharedPtr<IODeviceMemory> memory = IODeviceMemory::withRange(phys, length);
	if (!memory) {
		return 0;
	}
	keep = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
	return keep ? static_cast<uintptr_t>(keep->getVirtualAddress()) : 0;
}

static const char *smmuBypassStream(uint16_t stream, OSSharedPtr<IOMemoryMap> &keep, uint32_t *report,
    uint64_t dma, uint64_t bytes, uintptr_t host)
{
	if ((read32(host, 0x60) & 1) || read32(host, 0x58) || read32(host, 0x78)) {
		return "USMM";
	}
	uintptr_t smmu = mapPhys(0x15000000ULL, 0xd0000, keep);
	if (!smmu) {
		return "USMM";
	}
	GiuliaSmmuPlan selection = planGiuliaSmmu(stream, dma, bytes, [smmu](unsigned offset) {
		return read32(smmu, offset);
	});
	const UfsSmmuPlan &plan = selection.target;
	gRootDiagnostic.smmuId1 = read32(smmu, 0x24);
	gRootDiagnostic.smmuId2 = read32(smmu, 0x28);
	gRootDiagnostic.smmuSlot = plan.slot;
	if (plan.error) {
		gRootDiagnostic.smr = plan.smr;
		gRootDiagnostic.s2cr = plan.s2cr;
		return "USMM";
	}
	unsigned bank = plan.bank, index = plan.slot;
	uintptr_t cb = smmu + (plan.pages + bank) * 4096;
	const char *failure = configureGiuliaSmmu(selection, stream, true,
	    [smmu](unsigned offset) {
		return read32(smmu, offset);
	},
	    [smmu](unsigned offset, uint32_t value) {
		write32(smmu, offset, value);
		__asm__ volatile("dsb sy" ::: "memory");
	});
	gRootDiagnostic.smr = read32(smmu, 0x800 + 4 * index);
	gRootDiagnostic.s2cr = read32(smmu, 0xc00 + 4 * index);
	gRootDiagnostic.cbar = read32(smmu, 0x1000 + 4 * bank);
	gRootDiagnostic.sctlr = read32(cb, 0x0);
	gRootDiagnostic.cba2r = read32(smmu, 0x1800 + 4 * bank);
	if (failure) {
		return "USMM";
	}
	report[0] = index | (bank << 16);
	report[1] = gRootDiagnostic.cbar;
	report[2] = gRootDiagnostic.sctlr;
	return nullptr;
}

static IOReturn recordTransport(IOReturn result, uint32_t ocs)
{
	gRootDiagnostic.result = static_cast<uint32_t>(result);
	gRootDiagnostic.ocs = ocs;
	if (result != kIOReturnSuccess && gHost.hc) {
		gRootDiagnostic.hcs = read32(gHost.hc, 0x30);
		gRootDiagnostic.hce = read32(gHost.hc, 0x34);
		gRootDiagnostic.doorbell = read32(gHost.hc, 0x58);
		gRootDiagnostic.interrupt = read32(gHost.hc, 0x20);
		gRootDiagnostic.runStop = read32(gHost.hc, 0x60);
	}
	return result;
}

static void cacheCivac(const void *start, size_t length)
{
	uintptr_t address = reinterpret_cast<uintptr_t>(start) & ~uintptr_t(63);
	uintptr_t end = reinterpret_cast<uintptr_t>(start) + length;
	for (; address < end; address += 64) {
		__asm__ volatile("dc civac, %0" :: "r"(address) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

static void cacheInvalidate(const void *start, size_t length)
{
	__asm__ volatile("dsb sy" ::: "memory");
	uintptr_t address = reinterpret_cast<uintptr_t>(start);
	for (uintptr_t end = address + length; address < end; address += 64) {
		__asm__ volatile("dc ivac, %0" :: "r"(address) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

static void hostWrite(unsigned offset, uint32_t value)
{
	__asm__ volatile("dsb sy" ::: "memory");
	write32(gHost.hc, offset, value);
	__asm__ volatile("dsb sy" ::: "memory");
}
#include "RootQueue.h"
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Shared production command path. Included inside the root transport namespace.
// The host harness replaces only MMIO, DMA synchronization, clock and lock primitives.
#include "HoujiReadPolicy.h"
#include "HoujiLogPolicy.h"

struct HardwareTransferPort {
  uint64_t deadline;
  uint32_t doorbell () { return read32 (gHost.hc, 0x58); }
  uint32_t interrupt () { return read32 (gHost.hc, 0x20); }
  uint32_t completedOcs () {
    cacheInvalidate (gHost.virt, 64);
    return *reinterpret_cast<volatile uint32_t *> (gHost.virt + 8) & 0xff;
  }
  bool expired () { return mach_absolute_time () >= deadline; }
  void delay () { IODelay (2); }
};

static void putBe32 (uint8_t *at, uint32_t value)
{
  at[0] = static_cast<uint8_t> (value >> 24);
  at[1] = static_cast<uint8_t> (value >> 16);
  at[2] = static_cast<uint8_t> (value >> 8);
  at[3] = static_cast<uint8_t> (value);
}

static uint32_t loadBe32 (const uint8_t *at)
{
  return (uint32_t (at[0]) << 24) | (uint32_t (at[1]) << 16) | (uint32_t (at[2]) << 8) | at[3];
}

// Issue the UPIU already placed at gHost.virt + kUcdOffset through request slot 0. `direction` is
// the UTRD data direction (0 none, 1 from host, 2 to host). Direction 1 is reachable only through hostWrite4k, which
// confines it to the persistent store window. Returns the overall command status
// (0 = completed) in *ocs. Timeout/fatal status quarantines the allocation.
static IOReturn hostSubmit (uint32_t direction, uint32_t dataBytes, uint32_t timeoutUs, uint32_t *ocs)
{
  *ocs = 15;
  if (!houjiUfsReadCommandAllowed(gHost.virt+kUcdOffset,32,direction,dataBytes) &&
      !houjiUfsLogCommandAllowed(gHost.virt+kUcdOffset,32,direction,dataBytes,gLogEnabled,gLogArmed) &&
      !zornDataCommandAllowed(gHost.virt+kUcdOffset,32,direction,dataBytes,gZornDataMode,gZornDataOpened))
    return kIOReturnNotPermitted;
  if (!timeoutUs || dataBytes > kDataMax || (dataBytes & 3) ||
      (dataBytes ? (direction != 1 && direction != 2) : direction != 0)) return kIOReturnBadArgument;
  if (gHost.poisoned) return kIOReturnNotReady;
  if (read32 (gHost.hc, 0x58) != 0) {
    gHost.poisoned = true;
    gHost.ready = false;
    return recordTransport (kIOReturnBusy, *ocs);
  }
  if (read32 (gHost.hc, 0x20) & kUfsFatalStatus) {
    gHost.poisoned = true;
    gHost.ready = false;
    return recordTransport (kIOReturnIOError, *ocs);
  }
  gRootDiagnostic.command++;
  gRootDiagnostic.type = gHost.virt[kUcdOffset];
  gRootDiagnostic.lun = gHost.virt[kUcdOffset + 2];
  gRootDiagnostic.opcode = gHost.virt[kUcdOffset + (gRootDiagnostic.type == 1 ? 16 : 12)];
  gRootDiagnostic.scsi = 0xffff;
  gRootDiagnostic.response = 0;
  gRootDiagnostic.protocol = 0;
  gRootDiagnostic.residual = 0;
  gRootDiagnostic.sense = 0;
  uint8_t *utrd = gHost.virt;
  uint64_t ucdPhys = gHost.phys + kUcdOffset;
  uint32_t *words = reinterpret_cast<uint32_t *> (utrd);
  for (unsigned index = 0; index < 8; index++) {
    words[index] = 0;
  }
  words[0] = 0x10000000U | (direction << 25);
  words[2] = 0x0fU;
  words[4] = static_cast<uint32_t> (ucdPhys);
  words[5] = static_cast<uint32_t> (ucdPhys >> 32);
  words[6] = (512U >> 2) | ((kRspOffset >> 2) << 16);
  words[7] = (dataBytes ? 1U : 0U) | ((kPrdtOffset >> 2) << 16);
  if (dataBytes) {
    uint64_t dataPhys = gHost.phys + kDataOffset;
    uint32_t *prd = reinterpret_cast<uint32_t *> (gHost.virt + kUcdOffset + kPrdtOffset);
    prd[0] = static_cast<uint32_t> (dataPhys);
    prd[1] = static_cast<uint32_t> (dataPhys >> 32);
    prd[2] = 0;
    prd[3] = dataBytes - 1;
  }
  cacheCivac (gHost.virt, kDataOffset + dataBytes);
  hostWrite (0x20, 1);  // Acknowledge completion only; preserve error evidence.
  HardwareTransferPort port;
  clock_interval_to_deadline (timeoutUs, kMicrosecondScale, &port.deadline);
  hostWrite (0x58, 1);
  UfsTransferPoll state;
  UfsTransferEnd end = pollUfsTransfer (port, state);
  gRootDiagnostic.polls = state.polls;
  gRootDiagnostic.dbSeen = state.doorbellSeen;
  gRootDiagnostic.isSeen = state.interruptSeen;
  *ocs = state.ocs;
  if (end != UfsTransferEnd::Completed) {
    // No cancel/reset/retry: the controller may still own the buffer, even
    // with DB=0. Keep it allocated and prohibit all subsequent CPU writes.
    gHost.poisoned = true;
    gHost.ready = false;
    return recordTransport (end == UfsTransferEnd::Timeout ? kIOReturnTimeout : kIOReturnIOError, *ocs);
  }
  cacheInvalidate (gHost.virt, kDataOffset + dataBytes);
  gRootDiagnostic.response = loadBe32 (gHost.virt + kUcdOffset + kRspOffset);
  return recordTransport (*ocs == 0 ? kIOReturnSuccess : kIOReturnIOError, *ocs);
}

static bool hostClearUcd (void)
{
  if (gHost.poisoned) return false;
  // Check before touching the command/response area, not just before ringing.
  if (read32 (gHost.hc, 0x58) != 0) {
    gHost.poisoned = true;
    gHost.ready = false;
    recordTransport (kIOReturnBusy, 15);
    return false;
  }
  if (read32 (gHost.hc, 0x20) & kUfsFatalStatus) {
    gHost.poisoned = true;
    gHost.ready = false;
    recordTransport (kIOReturnIOError, 15);
    return false;
  }
  uint32_t *words = reinterpret_cast<uint32_t *> (gHost.virt + kUcdOffset);
  for (unsigned index = 0; index < (kPrdtOffset + 16) / 4; index++) {
    words[index] = 0;
  }
  return true;
}

static IOReturn hostProtocolError (uint32_t reason)
{
  gRootDiagnostic.protocol = reason;
  gHost.ready = false;
  gHost.poisoned = true;
  return recordTransport (kIOReturnIOError, gRootDiagnostic.ocs);
}

// Validate a completed response before interpreting zero-filled status bytes.
// Protocol codes: 1 type, 2 task tag, 3 LUN, 4 length/EHS, 5 query echo,
// 6 short/overrun transfer, 7 nonzero NOP result.
static IOReturn hostResponseHeader (uint8_t type, uint8_t lun, uint8_t tag)
{
  const uint8_t *rsp = gHost.virt + kUcdOffset + kRspOffset;
  if (rsp[0] != type) return hostProtocolError (1);
  if (rsp[3] != tag) return hostProtocolError (2);
  if (rsp[2] != lun) return hostProtocolError (3);
  unsigned length = (unsigned (rsp[10]) << 8) | rsp[11];
  if (rsp[8] || length > 512 - 32) return hostProtocolError (4);
  return kIOReturnSuccess;
}

static IOReturn hostNop (void)
{
  if (!hostClearUcd ()) return kIOReturnNotReady;
  gHost.virt[kUcdOffset + 3] = 1;
  uint32_t ocs = 15;
  IOReturn result = hostSubmit (0, 0, 200000, &ocs);
  if (result != kIOReturnSuccess) return result;
  result = hostResponseHeader (0x20, 0, 1);
  if (result != kIOReturnSuccess) return result;
  const uint8_t *rsp = gHost.virt + kUcdOffset + kRspOffset;
  if (rsp[10] || rsp[11]) return hostProtocolError (4);
  if (rsp[6] || rsp[7]) return hostProtocolError (7);
  return kIOReturnSuccess;
}

// Run a SCSI command. direction 0: no data, 1: host -> device from the DMA data area (already filled by the caller), 2: device
// -> host into the DMA data area. Callers other than hostWrite4k never pass direction 1.
static IOReturn hostScsiDir (uint8_t lun, const uint8_t *cdb, unsigned cdbLength, unsigned direction, uint32_t dataBytes,
                             uint32_t timeoutUs, uint32_t *scsiStatus)
{
  *scsiStatus = 0xffff;
  if (!cdb || !cdbLength || cdbLength > 16 || dataBytes > kDataMax || direction > 2 ||
      (dataBytes & 3) || (dataBytes ? !direction : direction)) return kIOReturnBadArgument;
  if (!hostClearUcd ()) return kIOReturnNotReady;
  uint8_t *ucd = gHost.virt + kUcdOffset;
  ucd[0] = 0x01;                      // COMMAND UPIU
  ucd[1] = direction == 2 ? 0x40 : direction == 1 ? 0x20 : 0x00;   // R: data in, W: data out
  ucd[2] = lun;
  putBe32 (ucd + 12, dataBytes);
  for (unsigned index = 0; index < cdbLength; index++) {
    ucd[16 + index] = cdb[index];
  }
  uint32_t ocs = 0xf;
  IOReturn status = hostSubmit (direction ? direction : 0U, dataBytes, timeoutUs, &ocs);
  if (status != kIOReturnSuccess) return status;
  status = hostResponseHeader (0x21, lun, 0);
  if (status != kIOReturnSuccess) return status;
  const uint8_t *rsp = ucd + kRspOffset;
  *scsiStatus = (uint32_t (rsp[6]) << 8) | rsp[7];
  gRootDiagnostic.scsi = *scsiStatus;
  gRootDiagnostic.residual = loadBe32 (rsp + 12);
  unsigned length = (unsigned (rsp[10]) << 8) | rsp[11];
  if (length) {
    unsigned senseLength = (unsigned (rsp[32]) << 8) | rsp[33];
    if (length < 2 || senseLength > length - 2) return hostProtocolError (4);
    const uint8_t *sense = rsp + 34;
    if (senseLength >= 14 && ((sense[0] & 0x7f) == 0x70 || (sense[0] & 0x7f) == 0x71))
      gRootDiagnostic.sense = (uint32_t (sense[2] & 15) << 16) | (uint32_t (sense[12]) << 8) | sense[13];
    else if (senseLength >= 4 && ((sense[0] & 0x7f) == 0x72 || (sense[0] & 0x7f) == 0x73))
      gRootDiagnostic.sense = (uint32_t (sense[1] & 15) << 16) | (uint32_t (sense[2]) << 8) | sense[3];
  }
  if (!*scsiStatus && ((rsp[1] & 0x60) || gRootDiagnostic.residual)) return hostProtocolError (6);
  IOReturn result = *scsiStatus == 0 ? kIOReturnSuccess : kIOReturnNotReady;
  gRootDiagnostic.result = static_cast<uint32_t> (result);
  return result;
}

// The original read-only entry point: data, when present, always flows device -> host.
static IOReturn hostScsi (uint8_t lun, const uint8_t *cdb, unsigned cdbLength, bool toHost, uint32_t dataBytes,
                          uint32_t timeoutUs, uint32_t *scsiStatus)
{
  if (dataBytes && !toHost) { *scsiStatus = 0xffff; return kIOReturnBadArgument; }
  return hostScsiDir (lun, cdb, cdbLength, dataBytes ? 2U : 0U, dataBytes, timeoutUs, scsiStatus);
}

// Query read request (opcode 0x03 READ ATTRIBUTE / 0x05 READ FLAG). Returns the value field.
static IOReturn hostQueryRead (uint8_t opcode, uint8_t idn, uint32_t *value)
{
  if (!value || (opcode != 3 && opcode != 5)) return kIOReturnBadArgument;
  if (!hostClearUcd ()) return kIOReturnNotReady;
  uint8_t *ucd = gHost.virt + kUcdOffset;
  ucd[0] = 0x16;                      // QUERY REQUEST
  ucd[3] = 1;
  ucd[5] = 0x01;                      // standard read request (header dword 1, byte 1)
  ucd[12] = opcode;
  ucd[13] = idn;
  uint32_t ocs = 0xf;
  IOReturn status = hostSubmit (0, 0, 200000, &ocs);
  if (status != kIOReturnSuccess) {
    return status;
  }
  status = hostResponseHeader (0x36, 0, 1);
  if (status != kIOReturnSuccess) return status;
  const uint8_t *rsp = ucd + kRspOffset;
  if (rsp[10] || rsp[11]) return hostProtocolError (4);
  if (rsp[12] != opcode || rsp[13] != idn || rsp[14] || rsp[15]) return hostProtocolError (5);
  if (rsp[6] != 0) {
    gRootDiagnostic.result = static_cast<uint32_t> (kIOReturnError);
    return kIOReturnError;
  }
  *value = loadBe32 (rsp + 20);
  return kIOReturnSuccess;
}

// Read `blocks` (<= kDataMax / 4096) 4096-byte blocks of LUN `lun` starting at `lba` into dst.
static IOReturn hostRead4k (uint8_t lun, uint64_t lba, uint32_t blocks, void *dst)
{
  if (!gHost.ready || !dst || !blocks || blocks > kDataMax / 4096 || lba > 0xffffffffULL - (blocks - 1)) {
    return kIOReturnBadArgument;
  }
  IOLockLock (gHost.lock);
  gRootDiagnostic.lba = lba;
  uint8_t cdb[10] = { 0x28, 0, uint8_t (lba >> 24), uint8_t (lba >> 16), uint8_t (lba >> 8), uint8_t (lba),
                      0, uint8_t (blocks >> 8), uint8_t (blocks), 0 };
  uint32_t scsi = 0;
  IOReturn status = hostScsi (lun, cdb, 10, true, blocks * 4096U, 1000000, &scsi);
  if (status == kIOReturnSuccess) {
    memcpy (dst, gHost.virt + kDataOffset, blocks * 4096U);
  }
  IOLockUnlock (gHost.lock);
  return status;
}


bool hostBringUp(const char **why, OSObject &traceOwner, Trace trace, PreparationObservation &observation)
{
	observation = {};
	if (!why || !trace) return false;
	trace(traceOwner, "UMAP");
	gHost.hc = mapPhys(UFS_HC_BASE, UFS_HC_SIZE, gHost.hcMap);
	if (!gHost.hc) {
		*why = "UMAP";
		return false;
	}
	gRootDiagnostic.cap = read32(gHost.hc, 0x00);
	gRootDiagnostic.version = read32(gHost.hc, 0x08);
	gRootDiagnostic.hcs = read32(gHost.hc, 0x30);
	gRootDiagnostic.hce = read32(gHost.hc, 0x34);

	trace(traceOwner, "UDMA");
	gHost.dma = IOBufferMemoryDescriptor::inTaskWithOptions(
	    kernel_task, static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous) |
	    static_cast<IOOptionBits>(kIOMemoryMapperNone),
	    kDmaBytes, 4096);
	gHost.lock = IOLockAlloc();
	if (!gHost.dma || !gHost.lock) {
		*why = "UDMA";
		return false;
	}
	gHost.virt = static_cast<uint8_t *>(gHost.dma->getBytesNoCopy());
	IOByteCount contiguous = 0;
	gHost.phys = gHost.dma->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
	gRootDiagnostic.dma = gHost.phys;
	gRootDiagnostic.contiguous = contiguous;
	if (!gHost.virt || !gHost.phys || (gHost.phys & 4095) || contiguous < kDmaBytes ||
	    (!(read32(gHost.hc, 0) & 0x01000000) && gHost.phys + kDmaBytes > 0x100000000ULL)) {
		*why = "UDMA";
		return false;
	}
	bzero(gHost.virt, kDmaBytes);
	cacheCivac(gHost.virt, kDmaBytes);

	trace(traceOwner, "UQUE");
	if (!hostStopQueue(why)) {
		// Every false path in the retained RootQueue.h records this raw result.
		observation.record(static_cast<IOReturn>(gRootDiagnostic.result));
		*why = "UQUE";
		return false;
	}
	uint32_t report[3] = { 0, 0, 0 };
	trace(traceOwner, "USMM");
	const char *smmu = smmuBypassStream(0x60, gHost.smmuMap, report, gHost.phys, kDmaBytes, gHost.hc);
	if (smmu) {
		*why = smmu;
		return false;
	}
	gHost.smmu = gHost.smmuMap->getVirtualAddress();
	uint32_t idr1 = read32(gHost.smmu, 0x24);
	gHost.cb = gHost.smmu + ((1U << (((idr1 >> 28) & 7) + 1)) + (report[0] >> 16)) * 4096;
	if (!hostStartQueue(why)) {
		// Every false path in the retained RootQueue.h records this raw result.
		observation.record(static_cast<IOReturn>(gRootDiagnostic.result));
		*why = "UQUE";
		return false;
	}

	trace(traceOwner, "UNOP");
	const IOReturn nopResult = hostNop();
	observation.record(nopResult);
	if (nopResult != kIOReturnSuccess) {
		*why = "UNOP";
		return false;
	}
	uint32_t power = 0;
	trace(traceOwner, "UPWR");
	const IOReturn powerResult = hostQueryRead(0x03, 0x02, &power);
	observation.record(powerResult);
	if (powerResult != kIOReturnSuccess) {
		*why = "UPWR";
		return false;
	}
	gRootDiagnostic.power = power;
	if ((power & 0xff) != 0x11) {
		trace(traceOwner, "UWAK");
		uint8_t ssu[6] = { 0x1b, 0, 0, 0, 0x10, 0 };
		uint32_t scsi = 0;
		const IOReturn wakeResult = hostScsi(0xd0, ssu, 6, false, 0, 500000, &scsi);
		observation.record(wakeResult);
		if (wakeResult != kIOReturnSuccess) {
			*why = "UWAK";
			return false;
		}
		IODelay(50000);
	}
	trace(traceOwner, "ULUN");
	for (unsigned attempt = 0; attempt < 20; attempt++) {
		uint8_t tur[6] = { 0, 0, 0, 0, 0, 0 };
		uint32_t scsi = 0;
		const IOReturn turResult = hostScsi(0, tur, 6, false, 0, 200000, &scsi);
		observation.record(turResult);
		if (turResult == kIOReturnSuccess) {
			gHost.ready = true;
			return true;
		}
		if (gHost.poisoned) {
			break;
		}
		IODelay(10000);
	}
	*why = "ULUN";
	return false;
}
}
