// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "QcomQrtr.h"

// Wire format: linux-msm/rmtfs qmi_rmtfs.qmi. The transport owns the
// session, RAM snapshots and shared window. No storage write API.
namespace ZornMpss {
struct Rmtfs {
    static constexpr uint32_t windowBytes = 4u << 20; // pineapple.dtsi
    static constexpr uint32_t sector = 512;
    static constexpr unsigned fileCount = 4;
    struct File {
        uint8_t *snapshot;
        uint32_t size;
        bool opened;
        uint8_t error;
    };
    File files[fileCount];
    // MPSS may legitimately be node zero. Only a completed QRTR
    // HELLO may replace the unbound broadcast sentinel.
    uint32_t node = QCOM_QRTR_NODE_BROADCAST;
    uint32_t physical;
    void *context;
    bool (*publish)(void *, uint32_t offset, const uint8_t *source, uint32_t length);

    // Optional, read-only view of the modem DMA window. Destination is
    // always a private snapshot. No callback can write to storage.
    const volatile uint32_t *shadowSource;
    unsigned shadowWrites;
    enum Failure : unsigned {
        None, Format, UnknownFile, NoSnapshot, Caller, Allocation, Write,
        Vector, FileRange, WindowRange, Copy, BadId
    };
    Failure failure;
    unsigned lastFile;
    bool fail(Failure f) { failure = f; return false; }
    static uint32_t le32(const uint8_t *v) {
        return v[0] | uint32_t(v[1])<<8 | uint32_t(v[2])<<16 | uint32_t(v[3])<<24;
    }
    static int identify(const uint8_t *value, uint32_t n) {
        constexpr const char *paths[] = {"/boot/modem_fs1","/boot/modem_fs2",
                                         "/boot/modem_fsc","/boot/modem_fsg"};
        if (!value || !n) return -1;
        if (!value[n-1]) --n;
        for (unsigned i = 0; i < fileCount; ++i) {
            unsigned j = 0;
            while (j < n && paths[i][j] && paths[i][j] == value[j]) ++j;
            if (j == n && !paths[i][j]) return int(i);
        }
        return -1;
    }

    // Validate every vector before publishing any bytes. The protocol
    // carries absolute 32-bit physical addresses, never kernel pointers.
    bool transfer(const File &f, const uint8_t *v, uint32_t bytes, bool write) {
        if (!bytes || !v[0] || bytes != 1u + 12u*v[0]) return fail(Vector);
        uint32_t total = 0;
        for (unsigned i = 0; i < v[0]; ++i) {
            const auto *e = v+1+12*i;
            const auto first = le32(e), pa = le32(e+4), count = le32(e+8);
            if (!count || first > f.size/sector || count > f.size/sector-first) return fail(FileRange);
            if ((write && (pa&3)) || pa < physical || pa-physical >= windowBytes ||
                count > (windowBytes-(pa-physical))/sector ||
                count > windowBytes/sector-total) return fail(WindowRange);
            total += count;
        }
        for (unsigned i = 0; i < v[0]; ++i) {
            const auto *e = v+1+12*i;
            const unsigned off = le32(e+4)-physical, length = le32(e+8)*sector;
            auto *local = f.snapshot + le32(e)*sector;
            if (!write) {
                if (!publish(context,off,local,length)) return fail(Copy);
            } else {
                // Naturally aligned accesses only, including on Device RAM.
                for (unsigned j=0; j<length; j+=4) {
                    const uint32_t value = shadowSource[(off+j)/4];
                    __builtin_memcpy(local+j,&value,4);
                }
            }
        }
        return true;
    }

    // Return the response length. Reject traffic outside the bound edge.
    unsigned request(uint32_t peer, uint32_t port, const uint8_t *data, uint32_t n,
                     uint8_t *out, unsigned capacity) {
        if (node == QCOM_QRTR_NODE_BROADCAST || peer != node ||
            !port || port == QCOM_QRTR_PORT_CTRL || !data || !out || capacity < 25 ||
            !physical || (physical & 4095) || physical > UINT32_MAX-windowBytes+1 ||
            !publish) return 0;
        QcomQmiMessage m = {};
        if (qcom_qmi_parse(data,n,&m) || m.type != QCOM_QMI_REQUEST ||
            m.length + QCOM_QMI_HEADER != n || m.message < 1 || m.message > 5) return 0;
        failure = None;
        lastFile = fileCount;
        auto reply = [&](unsigned error, unsigned width = 0, uint64_t value = 0) {
            if (error && failure == None) failure = Format;
            out[0] = QCOM_QMI_RESPONSE;
            for (unsigned i = 1; i < 5; ++i) out[i] = data[i];
            out[5] = uint8_t(7 + (width ? 3+width : 0));
            out[6] = 0;
            out[7] = 2; out[8] = 4; out[9] = 0;
            out[10] = error != 0; out[11] = 0; out[12] = uint8_t(error); out[13] = 0;
            if (width) {
                out[14] = 0x10; out[15] = uint8_t(width); out[16] = 0;
                for (unsigned i = 0; i < width; ++i) out[17+i] = uint8_t(value >> (8*i));
            }
            return 7u + out[5];
        };
        const uint8_t *field[5] = {};
        uint32_t size[5] = {};
        for (unsigned at = 0; at < m.length;) {
            if (m.length-at < 3) return reply(2);
            const auto *tlv = m.tlvs+at;
            const unsigned type = tlv[0], length = tlv[1] | unsigned(tlv[2]) << 8;
            at += 3;
            if (!type || type > 4 || field[type] || length > m.length-at) return reply(2);
            field[type] = tlv+3;
            size[type] = length;
            at += length;
        }
        if (m.message == 1) {
            int i = identify(field[1],size[1]);
            if (i < 0) { failure = UnknownFile; return reply(1); }
            lastFile = unsigned(i);
            File &f = files[i];
            if (!f.snapshot || !f.size || (f.size % sector)) { failure = NoSnapshot; return reply(1); }
            f.opened = true;
            return reply(0,4,i);
        }
        if (size[1] != 4) return reply(2);
        // linux-msm/rmtfs: ALLOC_BUFF belongs to the modem session.
        // caller_id is present on the wire but is not a file descriptor.
        // Return only the already assigned window, never a new mapping.
        if (m.message == 4) {
            if (size[2] != 4) return reply(2);
            const auto bytes = le32(field[2]);
            if (!bytes || bytes > windowBytes) {
                failure = Allocation;
                return reply(1);
            }
            return reply(0,8,physical);
        }
        const auto id = le32(field[1]);
        // linux-msm/rmtfs storage_get() keys I/O by node and caller ID.
        // MPSS can send IOVEC from a worker other than the opening port.
        // Ports can disappear between any two RPCs. Only an explicit
        // CLOSE or a session reset releases a node's open handle.
        if (id >= fileCount) { failure = BadId; return reply(1); }
        lastFile = id;
        if (!files[id].opened) {
            failure = Caller;
            return reply(1);
        }
        File &f = files[id];
        switch (m.message) {
        case 2:
            f.opened = false;
            f.error = 0;
            return reply(0);
        case 3:
            if (size[2] != 1 || !size[3] || size[4] != 1) return reply(2);
            if (*field[2] && (*field[2]!=1 || !shadowSource)) {
                failure = Write;
                f.error = 1;
            } else {
                const bool write = *field[2] == 1;
                if (write) __atomic_thread_fence(__ATOMIC_SEQ_CST);
                f.error = !transfer(f,field[3],size[3],write);
                if (write && !f.error) ++shadowWrites;
            }
            return reply(f.error);
        default:
            return reply(0,1,f.error);
        }
    }
};
}
