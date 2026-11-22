"""Exercise the production cadence loop with a delayed display worker."""
from pathlib import Path
import subprocess
import sys

source, work = (Path(arg).resolve() for arg in sys.argv[1:])
gpu = Path(__file__).resolve().parent.parent
subprocess.run([sys.executable, '-B', gpu/'ios26-active-display-client533/check.py',
                source, work], check=True)
fixture = (work/'native-cadence-pair.cpp').read_text().split('bool observe(')[0]
test = work/'cadence-worker-wake.cpp'
test.write_text(fixture + r"""
int main() {
    for (unsigned scenario = 0; scenario < 4; ++scenario) {
        Port port;
        unsigned windows = 0;
        uint32_t out[12]{};
        auto wait = [&](unsigned ms) {
            port.delayMs(ms);
            if (port.config == P::Comparison && ms == 1000) {
                ++windows;
                if (windows == 1 || scenario == 1) port.time += 600000;
                if (windows == 2 && scenario == 2) port.failFastSample = true;
            }
        };
        const bool clean = compareOrdinaryCadence524(port, 200000000, wait,
            []{return 1u;}, [&]{return scenario != 3 || windows < 2;},
            out, true, nullptr, +[]{return true;});
        if (scenario == 3) {
            assert(!clean && windows == 2 && !out[4]);
            continue;
        }
        assert(clean && port.config == P::Inherited && port.time < 200000000);
        if (scenario == 0) assert(windows > 2 && out[5] >= 195500000 && out[6] == 60);
        if (scenario == 1) assert(windows > 2 && !out[4]);
        if (scenario == 2) assert(windows == 2 && !out[4]);
    }
}
""")
binary = work/'cadence-worker-wake'
subprocess.run(['clang++', '-std=c++17', '-O1', '-fsanitize=address,undefined',
                '-I', source, test, '-o', binary], check=True)
subprocess.run([binary], check=True)
