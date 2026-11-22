"""Exercise first-frame admission with the production owner and register transition."""
from pathlib import Path
import subprocess
import sys

source, work = (Path(arg).resolve() for arg in sys.argv[1:])
parent = Path(__file__).resolve().parent.parent/'ios26-native-window-publish542'
subprocess.run([sys.executable, '-B', parent/'check.py', source, work], check=True)
fixture = (work/'native-cadence-pair.cpp').read_text().split('int main()')[0]
test = work/'first-frame.cpp'
test.write_text(fixture + r"""
int main() {
    for (unsigned scenario = 0; scenario != 6; ++scenario) {
        Port p;
        p.refuse = scenario == 2;
        p.failRestore = scenario == 3;
        p.failFastSample = scenario == 4;
        uint32_t row[12]{};
        auto wait = [&](unsigned ms) {
            assert(p.config == P::Comparison);
            p.delayMs(ms);
        };
        bool released = compareOrdinaryCadence524(p,200000000,wait,[]{return 4u;},
            [&]{return scenario != 1;},row,true,nullptr,
            scenario == 5 ? +[]{return false;} : +[]{return true;},true);
        assert(released == (scenario != 3));
        if (!scenario) {
            assert(row[0] == 0 && row[1] == 180000000 && row[2] == 180004000);
            assert(row[4] >= row[2] && row[6] == 60 && row[7] == 60);
        } else {
            assert(!row[4]);
            if (scenario == 1 || scenario == 2 || scenario == 5) assert(!p.writes);
        }
        if (released) assert(p.config == P::Inherited);
    }
}
""")
binary = work/'first-frame'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',source,test,'-o',binary],check=True)
subprocess.run([binary],check=True,timeout=10)
