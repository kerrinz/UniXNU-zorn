#!/usr/bin/env python3
"""Exercise the real 2-TE arm, bounded rearm and idle guards."""
from pathlib import Path
import subprocess
import sys

source, prior, output = (Path(arg).resolve() for arg in sys.argv[1:])
output.mkdir(parents=True, exist_ok=False)
fixture = output / 'epoch.cpp'
fixture.write_text(f'#include "{prior}"\n' + '''
enum class Scenario { BaselineAdvanced, EdgeBeforeStore, RepeatedEdge, LateError, DsiBusy, TwoScans };

struct EpochWire : FixedPhase {
    Scenario scenario;
    unsigned teReads = 0, frameReads = 0, ackAfterProgram = 0, interruptReads = 0;
    explicit EpochWire(Scenario scenario) : FixedPhase(sample(17, 4300)), scenario(scenario) {}

    bool readIntf(uint32_t reg, uint32_t &value) {
        if (reg == T::TearReadCounter) {
            ++teReads;
            unsigned epoch = 17;
            if (scenario == Scenario::EdgeBeforeStore || scenario == Scenario::RepeatedEdge) {
                if (teReads >= 2) ++epoch;
                if (scenario == Scenario::RepeatedEdge && teReads >= 5) ++epoch;
            }
            value = sample(epoch, 4300);
            return true;
        }
        if (!FixedPhase::readIntf(reg, value)) return false;
        if (reg == C::InterfaceFrames) {
            ++frameReads;
            if (scenario == Scenario::BaselineAdvanced && frameReads >= 2) ++value;
            if (scenario == Scenario::TwoScans && programmed && time - programmed >= doneAfterUs) ++value;
        }
        return true;
    }
    bool readDsi(uint32_t reg, uint32_t &value) {
        if (reg == T::DsiStatus && programmed && scenario == Scenario::DsiBusy) {
            value = time - programmed < 11000 ? T::DsiCmdMdpBusy : 0;
            return true;
        }
        if (!FixedPhase::readDsi(reg, value)) return false;
        if (reg == C::DsiInterrupt && ++interruptReads == 3 && scenario == Scenario::LateError)
            value |= C::DsiError;
        return true;
    }
    bool writeMdp(uint32_t reg, uint32_t value) {
        if (reg == C::Vig0Source && scenario == Scenario::EdgeBeforeStore)
            assert(teReads == 5 && frameReads == 4);
        return FixedPhase::writeMdp(reg, value);
    }
    bool writeDsi(uint32_t reg, uint32_t value) {
        if (programmed) {
            if (scenario == Scenario::DsiBusy) assert(time - programmed >= 11000);
            ++ackAfterProgram;
        }
        return FixedPhase::writeDsi(reg, value);
    }
};

int main() {
    assert(windowMain() == 0);
    const T::TearArmWindow window{3200, 1866};
    for (auto scenario : {Scenario::BaselineAdvanced, Scenario::EdgeBeforeStore, Scenario::RepeatedEdge,
                          Scenario::LateError, Scenario::DsiBusy, Scenario::TwoScans}) {
        EpochWire wire(scenario);
        Ownership buffers;
        uint32_t report[T::Words]{}, guard = 0;
        T::TransferFailure fault{};
        const auto now = wire.nowUs();
        ClockedWire::waiting = &wire;
        const bool shown = ZornScanoutLive348::present(wire, buffers, 1, 19, ZORN_SCANOUT_BACK,
            now - 200, now - 100, report, now + 200000, &guard, nullptr, T::Mode::Live,
            nullptr, nullptr, ClockedWire::delayCompletion, &fault, &window);
        if (scenario == Scenario::RepeatedEdge || scenario == Scenario::LateError) {
            assert(!shown && !wire.sourceWrites && !buffers.uncertain());
            assert(guard == (scenario == Scenario::RepeatedEdge ? T::ArmEpochChanged : T::ArmTearAdvanced));
            assert(wire.teReads == (scenario == Scenario::RepeatedEdge ? 5u : 2u));
        } else if (scenario == Scenario::TwoScans) {
            assert(!shown && wire.sourceWrites == 2 && buffers.uncertain());
            assert(fault == T::FrameDeltaMismatch && report[T::FrameDelta] == 2);
        } else {
            assert(shown && !guard && !fault && wire.sourceWrites == 2 && report[T::FrameDelta] == 1);
            assert(!buffers.uncertain() && wire.ackAfterProgram == 1);
            assert(report[T::InitialInterfaceFrame] == (scenario == Scenario::BaselineAdvanced ? 140u : 139u));
        }
    }
    std::puts("PASS pre-arm rebase, one clean-epoch retry, error refusal, dual idle and post-store retention");
}
''')
binary = output / 'check'
subprocess.run(['/usr/bin/clang++', '-std=c++17', '-O1', '-fsanitize=address,undefined',
                '-I', str(source), str(fixture), '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True)
