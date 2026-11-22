#!/usr/bin/env python3
"""Exercise a latched DSI completion while the K80 controller is still busy."""
from pathlib import Path
import subprocess
import sys

source, retained, output = (Path(arg).resolve() for arg in sys.argv[1:])
output.mkdir(exist_ok=False)
file = output/'two-te-idle-confirmation.cpp'
file.write_text(f'#include "{retained / "window.cpp"}"\n' + '''
struct BusyAfterDone : FixedPhase {
    unsigned clearUs = 0;
    unsigned acks = 0;
    bool extraFrame = false;
    bool loseDone = false;

    BusyAfterDone(unsigned clear, bool extra, bool lost)
        : FixedPhase(sample(17, 4300)), clearUs(clear), extraFrame(extra), loseDone(lost) {
        doneAfterUs = 8001;
        period = T::LiveAutoConfig;
    }
    bool readIntf(uint32_t reg, uint32_t &value) {
        if (programmed && reg == C::AutoRefreshStatus) {
            const auto now = time - programmed;
            value = now >= doneAfterUs && now < clearUs - 2000;
            return true;
        }
        if (programmed && reg == C::InterfaceFrames && extraFrame && time - programmed >= 10000) {
            value = 141;
            return true;
        }
        return FixedPhase::readIntf(reg, value);
    }
    bool readDsi(uint32_t reg, uint32_t &value) {
        if (programmed && reg == T::DsiStatus) {
            value = time - programmed < clearUs ? T::DsiCmdMdpBusy : 0;
            return true;
        }
        if (!FixedPhase::readDsi(reg, value)) return false;
        if (programmed && reg == C::DsiInterrupt && loseDone && time - programmed >= 10000)
            value &= ~C::DsiDone;
        return true;
    }
    bool writeDsi(uint32_t reg, uint32_t value) {
        if (programmed) {
            assert(time - programmed >= clearUs);
            ++acks;
        }
        return FixedPhase::writeDsi(reg, value);
    }
};

int main() {
    assert(windowMain() == 0);
    const T::TearArmWindow window{3200, 1866};
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        BusyAfterDone wire(scenario == 1 ? 120000u : 13000u, scenario == 2, scenario == 3);
        Ownership buffers;
        uint32_t report[T::Words]{};
        T::TransferFailure fault{};
        const auto now = wire.nowUs();
        const bool shown = ZornScanoutLive348::present(wire, buffers, 1, 19, ZORN_SCANOUT_BACK,
            now - 200, now - 100, report, now + 200000, nullptr, nullptr, T::Mode::Live,
            nullptr, nullptr, nullptr, &fault, scenario == 4 ? nullptr : &window);
        assert(report[T::DsiUs] == 9001 && wire.sourceWrites == 2);
        if (scenario == 0) {
            assert(shown && fault == 0 && report[T::FrameDelta] == 1 && wire.acks == 1);
            assert(buffers.writableAddress() == ZORN_SCANOUT_FRONT);
            assert(buffers.shown().completed == wire.programmed + 13000);
        } else {
            assert(!shown && !wire.acks && report[T::Retain] && buffers.uncertain());
            assert(fault == (scenario == 2 ? T::FrameDeltaMismatch : T::AutoRefreshBusy));
            assert(report[T::Status] == (scenario == 1 ? T::Timeout : T::ObservationLost));
        }
    }
    std::puts("PASS qualified 2-TE waits for both idle signals; timeout, counter advance and lost Done retain ownership");
}
''')
binary = output/'check'
subprocess.run(('/usr/bin/clang++', '-std=c++17', '-O1', '-Wno-return-type', '-fsanitize=address,undefined',
                '-I', str(source), str(file), '-o', str(binary)), check=True)
subprocess.run((binary,), check=True)
