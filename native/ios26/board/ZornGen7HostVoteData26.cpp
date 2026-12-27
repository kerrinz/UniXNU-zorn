/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7HostVoteData26.h"
#include <IOKit/IOLib.h>
namespace ZornGen7HostVote26 {
namespace {
struct StockPowerAlternative {
    uint32_t suffix;
    const Gen791SelectedPowerRow *rows;
    size_t count;
};
struct StockVoteData {
    uint8_t digest[32];
    const StockPowerAlternative *alternatives;
    size_t count;
    CommandDbBandwidthRows ddr, cnoc;
    Gen791GmuPowerLevel gmu[2];
};
#include "ZornGen791StockVoteData.inc"

uint16_t readLe16(const uint8_t *p)
{
    return static_cast<uint16_t>(unsigned(p[0]) | (unsigned(p[1]) << 8));
}
uint32_t readLe32(const uint8_t *p)
{
    return uint32_t(readLe16(p)) | (uint32_t(readLe16(p + 2)) << 16);
}
bool overlaps(const void *a, size_t a_bytes, const void *b, size_t b_bytes)
{
    const auto lhs = reinterpret_cast<uintptr_t>(a), rhs = reinterpret_cast<uintptr_t>(b);
    return a_bytes && b_bytes && (lhs <= rhs ? rhs - lhs < a_bytes : lhs - rhs < b_bytes);
}

bool validRows(const CommandDbBandwidthRows &rows, uint32_t limit)
{
    if (!rows.levels_kbps || !rows.count || rows.count > limit ||
        rows.count > rows.bytes / sizeof(*rows.levels_kbps))
        return false;
    const auto at = reinterpret_cast<uintptr_t>(rows.levels_kbps);
    return at % alignof(uint32_t) == 0 &&
        at <= UINTPTR_MAX - (rows.count * sizeof(*rows.levels_kbps) - 1);
}
}

bool makeGen791CommandDbVoteConfig(const CommandDbBandwidthRows &ddr,
    const CommandDbBandwidthRows &cnoc, CnocSource cnoc_source, CommandDbVoteConfig &config)
{
    if (!validRows(ddr, 16))
        return false;
    switch (cnoc_source) {
    case CnocSource::ActualPresent:
        if (!validRows(cnoc, 2))
            return false;
        break;
    case CnocSource::ActualAbsent:
        if (cnoc.levels_kbps || cnoc.bytes || cnoc.count)
            return false;
        break;
    default:
        return false;
    }

    // From adreno_gpu_core_gen7_9_1 and kgsl_pwrctrl_get_acv_perfmode_lvl.
    constexpr uint32_t acv_threshold_kbps = 10687500;
    constexpr uint32_t acv_vote = 1u << 2;
    uint32_t acv_level = 0;
    while (acv_level + 1 < ddr.count && ddr.levels_kbps[acv_level] < acv_threshold_kbps)
        ++acv_level;

    config = {
        {{'g', 'f', 'x', '.', 'l', 'v', 'l'}},
        {{'c', 'x', '.', 'l', 'v', 'l'}},
        {{'m', 'x', '.', 'l', 'v', 'l'}},
        {ddr.levels_kbps, ddr.bytes, ddr.count, 3, acv_vote, acv_level,
            {{{{'S', 'H', '0'}}, 16, false}, {{{'M', 'C', '0'}}, 4, false},
             {{{'A', 'C', 'V'}}, 0, true}}},
        {},
        cnoc_source,
    };
    if (cnoc_source == CnocSource::ActualPresent)
        config.cnoc = {cnoc.levels_kbps, cnoc.bytes, cnoc.count, 1, 0, 0,
            {{{{'C', 'N', '0'}}, 4, false}}};
    return true;
}

bool Gen791BoardVoteData::prepare(const Gen791SelectedPowerRow *rows, size_t bytes, size_t count,
    const Gen791GmuPowerLevel (&gmu)[2], const CommandDbBandwidthRows &ddr,
    const CommandDbBandwidthRows &cnoc, CnocSource cnoc_source)
{
    const auto at = reinterpret_cast<uintptr_t>(rows);
    if (power_.source != TableDataSource::Unknown || !rows || !count ||
        count > bytes / sizeof(*rows) || at % alignof(Gen791SelectedPowerRow))
        return false;
    const size_t extent = count * sizeof(*rows);
    if (at > UINTPTR_MAX - (extent - 1) || overlaps(rows, extent, this, sizeof(*this)) ||
        overlaps(gmu, sizeof(gmu), this, sizeof(*this)) ||
        overlaps(ddr.levels_kbps, ddr.bytes, this, sizeof(*this)) ||
        overlaps(cnoc.levels_kbps, cnoc.bytes, this, sizeof(*this)))
        return false;

    constexpr uint32_t optional = Gen791CxLevel | Gen791AcdLevel | Gen791BusMin | Gen791BusMax;
    constexpr uint32_t row_capacity = sizeof(power_.pwrlevels) / sizeof(*power_.pwrlevels);
    uint32_t num_levels = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto &row = rows[i];
        if (!row.values.gpu_freq_hz || row.index >= row_capacity)
            continue;
        if (row.present & ~optional)
            return false;
        if (row.index >= num_levels)
            num_levels = row.index + 1;
    }
    // ARC prepends one zero row to the source levels.
    if (!num_levels || num_levels >= row_capacity ||
        !makeGen791CommandDbVoteConfig(ddr, cnoc, cnoc_source, config_))
        return false;

    for (size_t i = 0; i < count; ++i) {
        const auto &row = rows[i];
        if (!row.values.gpu_freq_hz || row.index >= row_capacity)
            continue;
        auto &level = power_.pwrlevels[row.index];
        const uint32_t acd = row.present & Gen791AcdLevel ? row.values.acd_level : level.acd_level;
        level = {
            row.values.gpu_freq_hz,
            row.present & Gen791CxLevel ? row.values.cx_level : UINT32_MAX,
            row.values.voltage_level,
            acd,
            row.values.bus_freq,
            row.present & Gen791BusMin ? row.values.bus_min : row.values.bus_freq,
            row.present & Gen791BusMax ? row.values.bus_max : row.values.bus_freq,
        };
    }
    // kgsl_bus_init normalizes all but the final source row.
    const uint32_t last_bus = config_.ddr.num_levels - 1;
    for (uint32_t i = 0; i + 1 < num_levels; ++i) {
        auto &level = power_.pwrlevels[i];
        if (level.bus_freq > last_bus) level.bus_freq = last_bus;
        if (level.bus_max > last_bus) level.bus_max = last_bus;
        if (level.bus_min > level.bus_max) level.bus_min = level.bus_max;
    }
    for (size_t i = 0; i < 2; ++i) {
        power_.gmu_freqs_hz[i] = gmu[i].frequency_hz;
        power_.gmu_voltage_levels[i] = gmu[i].voltage_level;
    }
    power_.num_pwrlevels = num_levels;
    power_.source = TableDataSource::ActualKnown;
    return true;
}

bool Gen791BoardVoteData::prepareFromStockFdt(const uint8_t (&digest)[32], uint32_t table_suffix)
{
    for (const auto &source : stock_vote_data) {
        if (__builtin_memcmp(source.digest, digest, sizeof(digest)) != 0)
            continue;
        for (size_t i = 0; i < source.count; ++i) {
            const auto &table = source.alternatives[i];
            if (table.suffix == table_suffix)
                return prepare(table.rows, table.count * sizeof(*table.rows), table.count,
                    source.gmu, source.ddr, source.cnoc, CnocSource::ActualPresent);
        }
        return false;
    }
    return false;
}

CommandDbVoteInputs::CommandDbVoteInputs(const uint8_t *snapshot, size_t bytes,
    uint32_t expected_version, ZornCommandDbFileEntry *scratch, size_t capacity,
    const CommandDbVoteConfig &config)
    :input_(snapshot,bytes,expected_version,scratch,capacity),resource_route_(false),config_(config)
{}
CommandDbVoteInputs::CommandDbVoteInputs(ZornGen7Rpmh::NativeCommandDbResourceReader &reader,
    const CommandDbVoteConfig &config):input_(reader),resource_route_(true),config_(config){}

const ZornCommandDbFileEntry *CommandDbVoteInputs::find(const CommandDbResourceId &name) const
{
    for (size_t i = 0; i < entry_count_; ++i) {
        if (__builtin_memcmp(input_.snapshot.scratch[i].raw, name.bytes, sizeof(name.bytes)) == 0)
            return &input_.snapshot.scratch[i];
    }
    return nullptr;
}

bool CommandDbVoteInputs::decodeArc(const CommandDbResourceId &name, ArcValues &values) const
{
    const auto *entry = find(name);
    if (!entry || entry->aux_bytes < 2)
        return false;

    ArcValues result{TableDataSource::ActualKnown, 1, entry->aux_bytes,
        input_.snapshot.bytes + entry->aux_file_offset};
    const size_t levels = entry->aux_bytes / 2;
    // The stock reader keeps leading zeroes and stops at the first
    // nonzero-to-zero transition.
    while (result.count < levels &&
        (!result.levelAt(result.count - 1) || result.levelAt(result.count)))
        ++result.count;
    values = result;
    return true;
}

bool CommandDbVoteInputs::decodeBcms(const CommandDbBcmInputs &config,
    BcmFields *fields, size_t capacity, BcmLevelsView &view) const
{
    if (config.num_bcms > capacity)
        return false;
    for (uint32_t i = 0; i < config.num_bcms; ++i) {
        const auto &resource = config.resources[i];
        const auto *entry = find(resource.name);
        if (!entry || entry->aux_bytes < 7)
            return false;
        const auto *aux = input_.snapshot.bytes + entry->aux_file_offset;
        fields[i] = {readLe32(entry->raw + 16), resource.buswidth, readLe32(aux),
            readLe16(aux + 4), aux[6], resource.fixed};
    }
    view = {TableDataSource::ActualKnown, config.num_bcms, config.num_levels,
        fields, config.num_bcms * sizeof(*fields), config.levels_kbps,
        config.level_bytes, config.perfmode_vote, config.perfmode_level};
    return true;
}

bool CommandDbVoteInputs::decodeResourceArc(const CommandDbResourceId &name,size_t index,ArcValues &out)
{
    using R=ZornGen7Rpmh::CommandDbReadStatus;
    if(index>=3 || owned_arc_aux_[index] || !input_.reader)return false;
    ZornGen7Rpmh::CommandDbResource actual;
    if(input_.reader->copyActualAuxPrefix(name.bytes,actual,nullptr,0,0)!=R::Available || actual.auxBytes<2)return false;
    auto *owned=static_cast<uint8_t *>(IOMallocZero(actual.auxBytes));
    if(!owned)return false;
    owned_arc_aux_[index]=owned; // Retain partial CPU storage before the actual copy.
    ZornGen7Rpmh::CommandDbResource copied;
    if(input_.reader->copyActualResource(name.bytes,copied,owned,actual.auxBytes)!=R::Available ||
       copied.auxBytes!=actual.auxBytes || copied.address!=actual.address)return false;
    ArcValues result{TableDataSource::ActualKnown,1,actual.auxBytes,owned};
    const size_t levels=actual.auxBytes/2;
    while(result.count<levels && (!result.levelAt(result.count-1) || result.levelAt(result.count)))++result.count;
    out=result;return true;
}
bool CommandDbVoteInputs::decodeResourceBcms(const CommandDbBcmInputs &config,
    BcmFields *fields,size_t capacity,BcmLevelsView &view)
{
    using R=ZornGen7Rpmh::CommandDbReadStatus;
    if(!input_.reader || config.num_bcms>capacity)return false;
    for(uint32_t i=0;i<config.num_bcms;++i){
        const auto &resource=config.resources[i];ZornGen7Rpmh::CommandDbResource actual;uint8_t aux[7]{};
        if(input_.reader->copyActualAuxPrefix(resource.name.bytes,actual,aux,sizeof(aux),sizeof(aux))!=R::Available || actual.auxBytes<sizeof(aux))return false;
        fields[i]={actual.address,resource.buswidth,readLe32(aux),readLe16(aux+4),aux[6],resource.fixed};
    }
    view={TableDataSource::ActualKnown,config.num_bcms,config.num_levels,fields,config.num_bcms*sizeof(*fields),
        config.levels_kbps,config.level_bytes,config.perfmode_vote,config.perfmode_level};return true;
}
bool CommandDbVoteInputs::prepareResources()
{
    if(!decodeResourceArc(config_.gx,0,gx_) || !decodeResourceArc(config_.cx,1,cx_) ||
       !decodeResourceArc(config_.mx,2,mx_) || !decodeResourceBcms(config_.ddr,ddr_fields_,8,ddr_))return false;
    return config_.cnoc_source==CnocSource::ActualAbsent ||
        (config_.cnoc_source==CnocSource::ActualPresent && decodeResourceBcms(config_.cnoc,cnoc_fields_,6,cnoc_));
}
bool CommandDbVoteInputs::prepare()
{
    if (attempted_)
        return ready_;
    attempted_ = true;
    if(resource_route_){ready_=prepareResources();return ready_;}
    if (input_.snapshot.capacity > ZCDF_MAX_ENTRIES || overlaps(input_.snapshot.bytes, input_.snapshot.byte_count, this, sizeof(*this)))
        return false;
    const size_t scratch_bytes = input_.snapshot.capacity * sizeof(*input_.snapshot.scratch);
    if (overlaps(input_.snapshot.scratch, scratch_bytes, this, sizeof(*this)) ||
        overlaps(input_.snapshot.scratch, scratch_bytes, config_.ddr.levels_kbps, config_.ddr.level_bytes) ||
        (config_.cnoc_source == CnocSource::ActualPresent &&
            overlaps(input_.snapshot.scratch, scratch_bytes, config_.cnoc.levels_kbps, config_.cnoc.level_bytes)))
        return false;

    ZornCommandDbFileSummary summary{};
    if (ZornCommandDbDecodeFile(input_.snapshot.bytes, input_.snapshot.byte_count, input_.snapshot.scratch, input_.snapshot.capacity, &summary) != ZCDF_OK ||
        readLe32(summary.header_raw) != input_.snapshot.expected)
        return false;
    entry_count_ = summary.entry_count;
    if (!decodeArc(config_.gx, gx_) || !decodeArc(config_.cx, cx_) || !decodeArc(config_.mx, mx_) ||
        !decodeBcms(config_.ddr, ddr_fields_, sizeof(ddr_fields_) / sizeof(*ddr_fields_), ddr_))
        return false;
    ready_ = config_.cnoc_source == CnocSource::ActualAbsent ||
        (config_.cnoc_source == CnocSource::ActualPresent &&
            decodeBcms(config_.cnoc, cnoc_fields_, sizeof(cnoc_fields_) / sizeof(*cnoc_fields_), cnoc_));
    return ready_;
}

bool ArcDcvsTables::actualArc(const ArcValues &actual) const
{
    if (actual.source!=TableDataSource::ActualKnown || actual.count>actual.bytes/2u) return false;
    if (!actual.count) return true;
    const uintptr_t at=reinterpret_cast<uintptr_t>(actual.values);
    return at && at<=UINTPTR_MAX-(size_t(actual.count)*2u-1u);
}
bool ArcDcvsTables::dependencies(uint32_t *votes,const ArcValues &primary,
    const ArcValues &secondary,const uint16_t *requested,uint32_t count)
{
    for (uint32_t i=0;i<count;++i) {
        uint32_t k=0;
        for (;k<primary.count;++k) if (primary.levelAt(k)>=requested[i]) break;
        if (k==primary.count) return false;
        const uint16_t cur=primary.levelAt(k);
        uint32_t j=0;
        for (;j<secondary.count;++j)
            if (secondary.levelAt(j)>=cur || j+1u==secondary.count) break;
        if (j==secondary.count) j=0;
        votes[i]=(uint32_t(cur)<<16)|((j&0xffu)<<8)|(k&0xffu);
    }
    return true;
}
bool ArcDcvsTables::cxIndex(uint32_t level,uint32_t &index)
{
    if (level==UINT32_MAX) {index=level;return true;}
    for (uint32_t i=0;i<cx_.count;++i)
        if (cx_.levelAt(i)>=level) {index=i;return true;}
    return false;
}
ArcPreparation ArcDcvsTables::prepare()
{
    if (prepare_attempted_) return preparation_;prepare_attempted_=true;
    if (levels_.source!=TableDataSource::ActualKnown ||
        !actualArc(gx_) || !actualArc(cx_) || !actualArc(mx_)) return preparation_;
    uint16_t cx_levels[3]={0,static_cast<uint16_t>(levels_.gmu_voltage_levels[0]),
        static_cast<uint16_t>(levels_.gmu_voltage_levels[1])};
    uint32_t cx_votes[4]{};
    table_.gmu_level_num=3;
    table_.cx_votes[0].freq=0;
    table_.cx_votes[1].freq=levels_.gmu_freqs_hz[0]/1000u;
    table_.cx_votes[2].freq=levels_.gmu_freqs_hz[1]/1000u;
    if (!dependencies(cx_votes,cx_,mx_,cx_levels,3)) {
        preparation_=ArcPreparation::CxPrimaryUnavailable;return preparation_;
    }
    for (uint32_t i=0;i<3;++i) table_.cx_votes[i].vote=cx_votes[i];
    // Actual admitted source pwrctrl array is32;guard before count+1 and loops.
    // Original check is in GX setup AFTER completed CX setup,as kept here.
    if (levels_.num_pwrlevels>31u) {
        preparation_=ArcPreparation::GpuCountUnavailable;return preparation_;
    }
    table_.gpu_level_num=levels_.num_pwrlevels+1u;
    uint16_t gx_levels[32]{};
    uint32_t gx_votes[32]{};
    table_.gx_votes[0].freq=0;table_.gx_votes[0].cx_vote=0;
    if (levels_.pwrlevels[0].cx_level==UINT32_MAX) table_.gx_votes[0].cx_vote=UINT32_MAX;
    for (uint32_t index=0;index<levels_.num_pwrlevels;++index) {
        const auto &source=levels_.pwrlevels[levels_.num_pwrlevels-1u-index];
        const uint32_t out=index+1u;
        gx_levels[out]=static_cast<uint16_t>(source.voltage_level);
        table_.gx_votes[out].freq=source.gpu_freq_hz/1000u;
        if (!cxIndex(source.cx_level,table_.gx_votes[out].cx_vote)) {
            preparation_=ArcPreparation::GxCxLevelUnavailable;return preparation_;
        }
    }
    if (!dependencies(gx_votes,gx_,mx_,gx_levels,table_.gpu_level_num)) {
        preparation_=ArcPreparation::GxPrimaryUnavailable;return preparation_;
    }
    for (uint32_t i=0;i<table_.gpu_level_num;++i) table_.gx_votes[i].vote=gx_votes[i];
    preparation_=ArcPreparation::SourceVotesPrepared;return preparation_;
}
BcmBandwidthTables::BcmBandwidthTables(const SourcePowerLevels &p,CommandDbVoteInputs &in)
    :ddr_(in.ddr_),cnoc_(in.config_.cnoc_source==CnocSource::ActualPresent?&in.cnoc_:nullptr),
    cnoc_source_(in.config_.cnoc_source),commanddb_inputs_(&in),arc_(in.gx_,in.cx_,in.mx_,p){}
bool BcmBandwidthTables::span(const void *p,size_t bytes,size_t count,
    size_t unit,size_t alignment) const
{
    if (!count) return true;
    if (!p || count>bytes/unit) return false;
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    return !(at&(alignment-1u)) && at<=UINTPTR_MAX-(count*unit-1u);
}
BandwidthAssessment BcmBandwidthTables::preflight(const BcmLevelsView &in,
    uint32_t max_levels,uint32_t max_cmds)
{
    if (in.source!=TableDataSource::ActualKnown) return BandwidthAssessment::InputUnavailable;
    if (in.num_bcms>max_cmds || in.num_levels>max_levels)
        return BandwidthAssessment::ActualCountsUnavailable;
    if (!span(in.bcms,in.bcm_bytes,in.num_bcms,sizeof(BcmFields),alignof(BcmFields)) ||
        !span(in.levels_kbps,in.level_bytes,in.num_levels,4,4))
        return BandwidthAssessment::ActualArraysUnavailable;
    if (in.num_levels)
        for (uint32_t j=0;j<in.num_bcms;++j)
            if (!in.bcms[j].fixed && (!in.bcms[j].buswidth || !in.bcms[j].unit))
                return BandwidthAssessment::ActualDivisorsUnavailable;
    return BandwidthAssessment::SourceBandwidthPrepared;
}
uint32_t BcmBandwidthTables::command(const BcmFields &b,bool commit,
    uint32_t ab,uint32_t ib,uint32_t perf_vote,bool perf)
{
    const uint32_t commit_bit=uint32_t(commit)<<30;
    if (b.fixed) {
        if (!ab && !ib) return commit_bit;
        return commit_bit|(1u<<29)|((perf?perf_vote:0u)&0x3fffu);
    }
    const uint64_t avg=(uint64_t(ab)*b.width)/b.buswidth;
    const uint64_t peak=(uint64_t(ib)*b.width)/b.buswidth;
    uint64_t x=(avg*1000u)/b.unit,y=(peak*1000u)/b.unit;
    if (ab && !x) x=1;
    if (ib && !y) y=1;
    if (x>0x3fffu) x=0x3fffu;
    if (y>0x3fffu) y=0x3fffu;
    const bool valid=x || y;
    return commit_bit|(uint32_t(valid)<<29)|(uint32_t(x)<<14)|uint32_t(y);
}
void BcmBandwidthTables::build(const BcmLevelsView &in,BwVotesView &out,
    uint32_t *addrs,uint32_t *words,const uint32_t **rows,size_t stride)
{
    out.num_cmds=in.num_bcms;out.num_levels=in.num_levels;
    out.addrs=addrs;out.cmds=rows;
    for (uint32_t j=0;j<in.num_bcms;++j) {
        addrs[j]=in.bcms[j].command_address;
        if (j+1u==in.num_bcms || in.bcms[j].vcd!=in.bcms[j+1u].vcd)
            out.wait_bitmask|=1u<<j;
    }
    for (uint32_t i=0;i<in.num_levels;++i) {
        rows[i]=words+size_t(i)*stride;
        const uint32_t bw=in.levels_kbps[i];
        const bool perf=i>=in.perfmode_level;
        for (uint32_t j=0;j<in.num_bcms;++j) {
            const bool commit=j+1u==in.num_bcms || in.bcms[j].vcd!=in.bcms[j+1u].vcd;
            words[size_t(i)*stride+j]=command(in.bcms[j],commit,bw,bw,in.perfmode_vote,perf);
        }
    }
}
BandwidthPreparation BcmBandwidthTables::prepare()
{
    if (attempted_) return preparation_;attempted_=true;
    if (commanddb_inputs_ && !commanddb_inputs_->prepare()) {
        preparation_.assessment=BandwidthAssessment::CommandDbInputsUnavailable;
        return preparation_;
    }
    preparation_.arc=arc_.prepare();
    if (preparation_.arc!=ArcPreparation::SourceVotesPrepared) {
        preparation_.assessment=BandwidthAssessment::ArcNotPrepared;return preparation_;
    }
    auto check=preflight(ddr_,16,8);
    if (check!=BandwidthAssessment::SourceBandwidthPrepared) {
        preparation_.assessment=check;return preparation_;
    }
    build(ddr_,ddr_view_,ddr_addrs_,ddr_words_,ddr_rows_,8);
    if (cnoc_source_==CnocSource::ActualAbsent) {
        if (cnoc_) return preparation_;
    } else if (cnoc_source_==CnocSource::ActualPresent) {
        if (!cnoc_) return preparation_;
        check=preflight(*cnoc_,2,6);
        if (check!=BandwidthAssessment::SourceBandwidthPrepared) {
            preparation_.assessment=check;return preparation_;
        }
    } else return preparation_;
    if (cnoc_source_==CnocSource::ActualPresent)
        build(*cnoc_,cnoc_view_,cnoc_addrs_,cnoc_words_,cnoc_rows_,6);
    preparation_.assessment=BandwidthAssessment::SourceBandwidthPrepared;return preparation_;
}

static_assert(sizeof(GxOpp)==12 && sizeof(CxOpp)==8 && sizeof(DcvsVotes)==424,"Unchanged CPU source table widths");
static_assert(sizeof(uint16_t)==2 && sizeof(uint32_t)==4 && sizeof(uint64_t)==8,"Actual source widths");
}
