"""Check late admission and native scan publication before grant cleanup."""
from pathlib import Path
import subprocess
import sys

src, work = (Path(arg).resolve() for arg in sys.argv[1:])
gpu = Path(__file__).resolve().parent.parent
for parent in ('ios26-cadence-sample-window539', 'ios26-native-rgb-scan535'):
    subprocess.run([sys.executable, '-B', gpu/parent/'check.py', src, work], check=True)

def exercise(name, fixture, main):
    test = work/(name+'.cpp')
    test.write_text((work/fixture).read_text().split('int main()')[0]+main)
    binary = work/name
    subprocess.run(['clang++', '-std=c++17', '-fsanitize=address,undefined',
                    '-I', src, test, '-o', binary], check=True)
    subprocess.run([binary], check=True, timeout=10)

exercise('late-admission','native-cadence-pair.cpp',r"""
int main() {
    for (unsigned scenario=0; scenario<4; ++scenario) {
        Port p;
        unsigned inherited=0;
        uint32_t row[12]{};
        auto wait=[&](unsigned ms) {
            p.delayMs(ms);
            if (ms==1000 && p.config==P::Inherited && (++inherited==1 || scenario==1))
                p.time += 600000;
        };
        bool ok=compareOrdinaryCadence524(p,200000000,wait,[]{return 1u;},
            [&]{return scenario!=2 || !inherited;},row,true,nullptr,
            scenario==3 ? +[]{return false;} : +[]{return true;});
        assert(ok && p.config==P::Inherited && p.time<200000000);
        if (!scenario) assert(row[0]>=181600000 && row[1]-row[0]==1000000 && row[6]==60);
        else assert(!row[4] && !p.writes);
    }
}
""")
exercise('early-rgb','native-scan.cpp',r"""
int main() {
    uint32_t counter=1, first[10]{}, last[10]{};
    std::vector<uint32_t> pixels(1440*3200);
    auto *rgb=reinterpret_cast<const uint8_t*>(pixels.data());
    auto read=[](void *c,uint32_t &v){v=*static_cast<uint32_t*>(c); return true;};
    zorn26_begin_native_scan535(&counter,read,0);
    now=20000000; nativeScan535.sample(nullptr,rgb,true);
    assert(!zorn26_snapshot_native_scan535(first));
    counter+=2; nativeScan535.sample(nullptr,rgb,false);
    now=25000000; nativeScan535.sample(nullptr,rgb,true);
    assert(zorn26_snapshot_native_scan535(first) && first[2]==1 && first[4]==1);
    assert(!nativeScan535.read && !nativeScan535.cookie);
    zorn26_end_native_scan535();
    assert(zorn26_snapshot_native_scan535(last) && !memcmp(first,last,sizeof(first)));
}
""")
