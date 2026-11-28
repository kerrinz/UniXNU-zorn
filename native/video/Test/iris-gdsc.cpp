// SPDX-License-Identifier: GPL-2.0-only
// Original MiCode function bodies run against a host MMIO trace. The fixture
// does not implement regulator/clock ownership or claim physical behavior.
#include "../IrisGdsc.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <tuple>
#include <cerrno>
// Retained Linux source uses Linux errno values, not Darwin's ETIMEDOUT=60.
#undef ETIMEDOUT
#define ETIMEDOUT 110
using u32=uint32_t;
using Event=std::tuple<char,unsigned,uint32_t>;
struct Bus {
    uint32_t control=0, completion=0;
    unsigned readyAfter=0, reads=0;
    std::vector<Event> events;
    uint32_t read(unsigned offset) {
        assert(offset==0 || offset==4);
        uint32_t result=offset?(++reads>readyAfter?completion:0):control;
        events.emplace_back('r',offset,result); return result;
    }
    void write(unsigned offset,uint32_t value) {
        assert(!offset); control=value; events.emplace_back('w',offset,value);
    }
    void delay(unsigned us) { events.emplace_back('d',us,0); }
};
static Bus *current;
struct regmap { Bus *bus; };
struct device {};
struct mutex {};
struct gdsc;
struct regulator_dev;
struct regulator {regulator_dev *rdev;};
struct regulator_dev {gdsc *data; device dev; regulator *supply; struct mutex mutex; unsigned use_count;};
struct gdsc {
    struct {const char *name;} rdesc;
    regmap *regmap, *hw_ctrl, *domain_addr, **sw_resets, *acd_reset, *acd_misc_reset;
    struct {struct regmap **regmap;u32 vote_bit;} collapse_vote;
    void **clocks, **reset_clocks, **paths, *mbox;
    bool toggle_logic,retain_ff_enable,resets_asserted,root_en,force_root_en;
    bool no_status_check_on_disable,is_gdsc_enabled,is_gdsc_hw_ctrl_mode,is_root_clk_voted;
    bool reset_aon,skip_disable_before_enable,skip_disable,bypass_skip_disable,cfg_gdscr;
    int root_clk_idx,sw_reset_count,path_count,collapse_count,reset_count;
    u32 gds_timeout;
};
static int regmap_read(struct regmap *m,unsigned at,u32 *out) {*out=m->bus->read(at);return 0;}
static int regmap_write(struct regmap *m,unsigned at,u32 value) {m->bus->write(at,value);return 0;}
static int regmap_update_bits(struct regmap *m,unsigned at,u32 mask,u32 value) {
    u32 old=m->bus->read(at),next=(old&~mask)|(value&mask);
    if (old!=next) m->bus->write(at,next);
    return 0;
}
static gdsc *rdev_get_drvdata(regulator_dev *r) {return r->data;}
static void udelay(unsigned us) {current->delay(us);}
// These branches are absent from the pinned video DT. Trap if an extraction
// or test starts using one; none are successful stand-ins for kernel backends.
static int unavailable() {abort();}
#define clk_prepare_enable(...) unavailable()
#define clk_disable_unprepare(...) unavailable()
#define icc_set_bw(...) unavailable()
#define regmap_set_bits(...) unavailable()
#define regmap_clear_bits(...) unavailable()
#define reset_control_deassert(...) unavailable()
#define reset_control_assert(...) unavailable()
#define gdsc_qmp_enable(...) unavailable()
#define ww_mutex_trylock(...) unavailable()
#define ww_mutex_lock(...) unavailable()
#define ww_mutex_unlock(...) unavailable()
#define trace_gdsc_time(...) ((void)0)
#define dev_err(...) ((void)0)
#define dev_warn(...) ((void)0)
#define BIT(n) (1u<<(n))
#define REGULATOR_MODE_IDLE 1u
#define REGULATOR_MODE_NORMAL 2u
#define REGULATOR_MODE_FAST 4u
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-variable"
#include "gdsc-reference.inc"
#pragma clang diagnostic pop

struct Pair {
    Bus native,original;
    IrisGdsc::Domain<Bus> domain;
    struct regmap map;
    gdsc source{};
    regulator_dev rdev{};
    Pair(uint32_t control,bool hw=true):domain(native,hw),map{&original} {
        native.control=original.control=control;
        source.regmap=&map;source.toggle_logic=true;source.retain_ff_enable=true;
        source.cfg_gdscr=true;source.gds_timeout=1500;source.rdesc.name="host-only";rdev.data=&source;
    }
    void match() {
        assert(native.events==original.events);
        assert(domain.logicalEnabled()==source.is_gdsc_enabled);
        assert(domain.hardwareControl()==source.is_gdsc_hw_ctrl_mode);
        native.events.clear(); original.events.clear();
    }
    void initialize() {
        assert(!domain.initialize());current=&original;
        u32 value;regmap_read(&map,0,&value);
        regmap_write(&map,0,value&~(HW_CONTROL_MASK|SW_OVERRIDE_MASK));
        assert(!gdsc_init_is_enabled(&source));assert(!gdsc_init_hw_ctrl_mode(&source));match();
    }
    void ready(uint32_t bits,unsigned after=0) {
        native.completion=original.completion=bits;native.reads=original.reads=0;
        native.readyAfter=original.readyAfter=after;
    }
    int enable() {
        int result=domain.enable();current=&original;
        assert(result==gdsc_enable(&rdev));match();return result;
    }
    int mode(bool hw) {
        int result=domain.setHardwareControl(hw);current=&original;
        assert(result==gdsc_set_mode(&rdev,hw?REGULATOR_MODE_FAST:REGULATOR_MODE_NORMAL));match();return result;
    }
    int disable() {
        int result=domain.disableAfterQuiescence();current=&original;
        assert(result==gdsc_disable(&rdev));match();return result;
    }
};
int main() {
    for (unsigned i=0;i<64;++i) {
        Pair p((i*0x1021u)&0xffffu);p.initialize();
        p.ready(IrisGdsc::PowerUp,i);assert(!p.enable());
        assert(!p.mode(true));
        assert(p.domain.enable()==IrisGdsc::Busy);p.native.events.clear();
        p.ready(IrisGdsc::PowerUp,i);assert(!p.mode(false));
        p.ready(IrisGdsc::PowerDown,i);assert(!p.disable());
        p.ready(IrisGdsc::PowerUp);assert(!p.enable());
    }
    for (unsigned fault=0;fault<3;++fault) {
        Pair p(IrisGdsc::Collapse);p.initialize();
        p.ready(IrisGdsc::PowerUp);if(fault)assert(!p.enable());
        if(fault==2)assert(!p.mode(true));
        p.ready(1u<<31); // GPU PWR_ON must not satisfy the video CFG status.
        int status=fault==0?p.enable():fault==1?p.disable():p.mode(false);
        assert(status==IrisGdsc::TimedOut && p.domain.uncertain());
        assert(p.native.reads==1500);
        assert(p.domain.enable()==IrisGdsc::Invalid);
        assert(p.domain.disableAfterQuiescence()==IrisGdsc::Invalid);
        assert(p.domain.setHardwareControl(false)==IrisGdsc::Invalid);
        assert(p.native.events.empty());
    }
    Pair noHw(1,false);noHw.initialize();assert(noHw.domain.setHardwareControl(true)==IrisGdsc::Invalid);
    assert(noHw.native.events.empty());
    puts("passed: pinned MiCode GDSC trace comparison, CFG status, HW/SW transition, normal power cycle and timeout retention");
}
