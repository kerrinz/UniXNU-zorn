/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "ZornGen7CommandDbResourceReader.h"
extern "C" {
#include "ZornCommandDbFile.h"
}
class ZornGen7HostTables26;
// Actual existing K80 CPU-only vote/CommandDB algorithms,isolated from the
// legacy abstract HFI backend and NativeAdrenoMemory class. No transport,
// provider/native instance or synthesized table runs during the build.
namespace ZornGen7HostVote26 {
struct GxOpp { uint32_t vote,cx_vote,freq; };
struct CxOpp { uint32_t vote,freq; };
/* Actual already produced gen7_dcvs_table values. freq is already in source
 * table units;no Hz conversion,OPP/corner/rate/default generation occurs here.
 * Native caller owns the actual stable values,not a modeled GPU/table fixture.
 */
struct DcvsVotes {
    uint32_t gpu_level_num,gmu_level_num;
    GxOpp gx_votes[32];
    CxOpp cx_votes[4];
};
/* Actual borrowed source rpmh_bw_votes values/arrays in Darwin lifetime,not
 * pointers from a Linux/pre-EBS epoch. addrs are real source CommandDB/RPMh
 * command values for the message,not CPU/GPU mapping/IOVA/lease authority.
 * No BCM names,widths,perfmode defaults or address/vote values are generated.
 */
struct BwVotesView {
    uint32_t wait_bitmask,num_cmds;
    const uint32_t *addrs;
    uint32_t num_levels;
    const uint32_t *const *cmds;
};
enum class CnocSource : uint32_t { Unknown, ActualAbsent, ActualPresent };
enum class TableDataSource : uint32_t { Unknown, ActualKnown };
/* Actual already decoded ARC count/values and their real retained CPU extent.
 * ActualKnown is required even for0count;unknown/missing data is NOT an empty
 * rail or a successful CommandDB read. This tag is no authenticity/owner/lease.
 */
struct ArcValues {
    TableDataSource source;
    uint32_t count;
    size_t bytes;
    const void *values;
    uint16_t levelAt(uint32_t index) const
    {
        const auto *entry = static_cast<const uint8_t *>(values) + size_t(index) * 2;
        return static_cast<uint16_t>(unsigned(entry[0]) | (unsigned(entry[1]) << 8));
    }
};
struct PowerLevelValues {
    uint32_t gpu_freq_hz,cx_level,voltage_level;
    uint32_t acd_level;
    uint32_t bus_freq,bus_min,bus_max;
};
/* Actual admitted source pwrctrl/GMU table values,not selected K80 defaults.
 * Source pwrlevels[0].cx_level is consumed even when num_pwrlevels is0;the
 * actual full source table including slot0 must therefore exist. Source/DT
 * admission is caller-required and not established by32entry representation.
 * ARC, ACD and AXI borrow the same immutable pwrlevels. The actual board
 * producer resolves optional ACD values and normalizes bus indices against
 * the retained DDR table before supplying these rows.
 */
struct SourcePowerLevels {
    TableDataSource source;
    uint32_t num_pwrlevels;
    PowerLevelValues pwrlevels[32];
    uint32_t gmu_freqs_hz[2],gmu_voltage_levels[2];
};
enum class ArcPreparation : uint32_t {
    InputUnavailable, CxPrimaryUnavailable, GpuCountUnavailable,
    GxCxLevelUnavailable, GxPrimaryUnavailable, SourceVotesPrepared
};
struct BcmFields {
    uint32_t command_address,buswidth,unit;
    uint16_t width;
    uint8_t vcd;
    bool fixed;
};
struct BcmLevelsView {
    TableDataSource source;
    uint32_t num_bcms,num_levels;
    const BcmFields *bcms;
    size_t bcm_bytes;
    const uint32_t *levels_kbps;
    size_t level_bytes;
    uint32_t perfmode_vote,perfmode_level;
};
enum class BandwidthAssessment : uint32_t {
    InputUnavailable,ArcNotPrepared,ActualCountsUnavailable,
    ActualArraysUnavailable,ActualDivisorsUnavailable,SourceBandwidthPrepared,
    CommandDbInputsUnavailable
};
struct BandwidthPreparation {
    BandwidthAssessment assessment;
    ArcPreparation arc;
};
struct CommandDbResourceId { uint8_t bytes[8]; };
struct CommandDbBcmResource {
    CommandDbResourceId name;
    uint32_t buswidth;
    bool fixed;
};
struct CommandDbBcmInputs {
    const uint32_t *levels_kbps;
    size_t level_bytes;
    uint32_t num_levels, num_bcms, perfmode_vote, perfmode_level;
    CommandDbBcmResource resources[8];
};
struct CommandDbVoteConfig {
    CommandDbResourceId gx, cx, mx;
    CommandDbBcmInputs ddr, cnoc;
    CnocSource cnoc_source;
};

struct CommandDbBandwidthRows {
    const uint32_t *levels_kbps;
    size_t bytes;
    uint32_t count;
};

/* The host selects and retains the actual board rows. This binds only
 * the stock Gen7.9.1 resource layout and its ACV row selection. */
bool makeGen791CommandDbVoteConfig(const CommandDbBandwidthRows &ddr,
    const CommandDbBandwidthRows &cnoc, CnocSource, CommandDbVoteConfig &);

enum Gen791PowerProperty : uint32_t {
    Gen791CxLevel = 1u << 0, Gen791AcdLevel = 1u << 1,
    Gen791BusMin = 1u << 2, Gen791BusMax = 1u << 3,
};

struct Gen791SelectedPowerRow {
    uint32_t index;
    PowerLevelValues values;
    uint32_t present;
};

struct Gen791GmuPowerLevel {
    uint32_t frequency_hz, voltage_level;
};

/* The host decodes required properties and resolves DDR-specific overrides
 * for its selected node before calling prepare. A clear bit records an
 * observed absent optional property. Rows follow source child order. */
class Gen791BoardVoteData final {
public:
    Gen791BoardVoteData() = default;
    Gen791BoardVoteData(const Gen791BoardVoteData &) = delete;
    Gen791BoardVoteData &operator=(const Gen791BoardVoteData &) = delete;
    bool prepare(const Gen791SelectedPowerRow *, size_t bytes, size_t count,
        const Gen791GmuPowerLevel (&)[2], const CommandDbBandwidthRows &ddr,
        const CommandDbBandwidthRows &cnoc, CnocSource);
    // The host independently supplies the exact archived FDT digest and the
    // suffix of its selected qcom,gpu-pwrlevels-N node.
    bool prepareFromStockFdt(const uint8_t (&digest)[32], uint32_t table_suffix);
private:
    friend class Gen791CommandDbTables;
    friend class ::ZornGen7HostTables26;
    SourcePowerLevels power_{};
    CommandDbVoteConfig config_{};
};

/* The actual host independently establishes capture identity and expected
 * version. It retains the immutable CPU snapshot and board rows through
 * bootstrap and HFI. Scratch is disjoint from those inputs and the live
 * backend/table objects. The decoder reads file offsets only.
 */
class CommandDbVoteInputs final {
public:
    CommandDbVoteInputs(const uint8_t *actual_snapshot, size_t snapshot_bytes,
        uint32_t independently_expected_version, ZornCommandDbFileEntry *scratch,
        size_t capacity, const CommandDbVoteConfig &);
    CommandDbVoteInputs(ZornGen7Rpmh::NativeCommandDbResourceReader &,const CommandDbVoteConfig &);
    CommandDbVoteInputs(const CommandDbVoteInputs &) = delete;
    CommandDbVoteInputs &operator=(const CommandDbVoteInputs &) = delete;
private:
    friend class BcmBandwidthTables;
    struct Snapshot {const uint8_t *bytes;size_t byte_count;uint32_t expected;
        ZornCommandDbFileEntry *scratch;size_t capacity;};
    union Input {
        Snapshot snapshot;ZornGen7Rpmh::NativeCommandDbResourceReader *reader;
        Input(const uint8_t *p,size_t n,uint32_t v,ZornCommandDbFileEntry *s,size_t c):snapshot{p,n,v,s,c}{}
        explicit Input(ZornGen7Rpmh::NativeCommandDbResourceReader &r):reader(&r){}
    };
    const Input input_;const bool resource_route_;
    // Real immutable copies persist with this same host-table owner through HFI.
    uint8_t *owned_arc_aux_[3]{};
    bool prepareResources();
    bool decodeResourceArc(const CommandDbResourceId &,size_t,ArcValues &);
    bool decodeResourceBcms(const CommandDbBcmInputs &,BcmFields *,size_t,BcmLevelsView &);
    const CommandDbVoteConfig config_;
    ArcValues gx_{}, cx_{}, mx_{};
    BcmFields ddr_fields_[8]{}, cnoc_fields_[6]{};
    BcmLevelsView ddr_{}, cnoc_{};
    size_t entry_count_ = 0;
    bool attempted_ = false, ready_ = false;

    bool prepare();
    const ZornCommandDbFileEntry *find(const CommandDbResourceId &) const;
    bool decodeArc(const CommandDbResourceId &, ArcValues &) const;
    bool decodeBcms(const CommandDbBcmInputs &, BcmFields *, size_t capacity, BcmLevelsView &) const;
};


class ArcDcvsTables final {
    friend class BcmBandwidthTables;friend class ::ZornGen7HostTables26;
public:
    ArcDcvsTables(const ArcValues &gx,const ArcValues &cx,const ArcValues &mx,const SourcePowerLevels &p)
        :gx_(gx),cx_(cx),mx_(mx),levels_(p){}
    ArcPreparation prepare();
private:
    const ArcValues &gx_,&cx_,&mx_;const SourcePowerLevels &levels_;
    DcvsVotes table_{};bool prepare_attempted_=false;ArcPreparation preparation_=ArcPreparation::InputUnavailable;
    bool actualArc(const ArcValues &) const;
    bool dependencies(uint32_t *,const ArcValues &,const ArcValues &,const uint16_t *,uint32_t);
    bool cxIndex(uint32_t,uint32_t &);
};
class BcmBandwidthTables final {
    friend class ::ZornGen7HostTables26;
public:
    BcmBandwidthTables(const SourcePowerLevels &,CommandDbVoteInputs &);
    BandwidthPreparation prepare();
private:
    const BcmLevelsView &ddr_;const BcmLevelsView *const cnoc_;const CnocSource cnoc_source_;
    CommandDbVoteInputs *commanddb_inputs_=nullptr;
    uint32_t ddr_addrs_[8]{},cnoc_addrs_[6]{},ddr_words_[16*8]{},cnoc_words_[2*6]{};
    const uint32_t *ddr_rows_[16]{},*cnoc_rows_[2]{};BwVotesView ddr_view_{},cnoc_view_{};
    ArcDcvsTables arc_;bool attempted_=false;BandwidthPreparation preparation_{};
    bool span(const void *,size_t,size_t,size_t,size_t) const;
    BandwidthAssessment preflight(const BcmLevelsView &,uint32_t,uint32_t);
    uint32_t command(const BcmFields &,bool,uint32_t,uint32_t,uint32_t,bool);
    void build(const BcmLevelsView &,BwVotesView &,uint32_t *,uint32_t *,const uint32_t **,size_t);
};
}
