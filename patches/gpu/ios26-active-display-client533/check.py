"""Exercise display-client lifetime and the actual cadence loop on the v526 port."""
from pathlib import Path
import subprocess
import sys

source, work = [Path(arg).resolve() for arg in sys.argv[1:]]
prior = Path(__file__).resolve().parent.with_name('ios26-ordinary-cadence-owner526')
subprocess.run([sys.executable, '-B', str(prior/'check.py'), str(source), str(work)], check=True)
fixture = (work/'native-cadence-pair.cpp').read_text().split('bool observe(')[0]
fb = (source/'MiniIOMobileFramebuffer.cpp').read_text()
active = fb[fb.index('static uint32_t zornActiveDisplayClients;'):fb.index('static uint32_t zornBackboardOpens')]
withdraw = fb[fb.index('    void withdrawDisplayClient()'):fb.index('\n#endif', fb.index('    void withdrawDisplayClient()'))]
start = fb[fb.index('        if (!fClosed && !fDisplayClientCounted)'):fb.index('        IOLockUnlock(fLock);', fb.index('        if (!fClosed && !fDisplayClientCounted)'))]
assert 'withdrawDisplayClient();' in fb.split('::clientClose(void)\n{')[1].split('return kIOReturnSuccess;')[0]
assert 'withdrawDisplayClient();' in fb.split('::free(void)\n{')[-1].split('thread_call_cancel_wait')[0]
test = work/'active-client.cpp'
test.write_text(fixture + active + '''
struct Client {
    bool fClosed = false, fDisplayClientCounted = false;
''' + withdraw + '''
    void start() {
''' + start + '''
    }
};
int main() {
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        Port port;
        Client first, second;
        if (scenario) { first.start(); first.start(); second.start(); }
        uint32_t out[12]{};
        auto wait = [&](unsigned ms) {
            port.delayMs(ms);
            if (scenario == 2 && port.time >= 185000000) first.withdrawDisplayClient();
            if (scenario == 2 && port.time >= 188000000) second.withdrawDisplayClient();
        };
        if (scenario == 4) port.failRestore = true;
        const bool clean = compareOrdinaryCadence524(port, 270000000, wait, []{return 1u;},
            [&]{return scenario != 3 || port.time < 186000000;}, out, true, nullptr,
            zorn26_display_client_active533);
        if (scenario == 0) assert(clean && !port.writes);
        if (scenario == 1) assert(clean && out[4] > 245000000 && out[5] < 270000000 && out[6] == 60);
        if (scenario == 2) assert(clean && out[5] >= 188000000 && out[5] < 189100000);
        if (scenario == 3 || scenario == 4) assert(!clean && !out[4]);
        if (clean) assert(port.config == P::Inherited);
        first.withdrawDisplayClient(); second.withdrawDisplayClient(); second.withdrawDisplayClient();
        assert(!zorn26_display_client_active533());
    }
}
''')
binary = work/'active-client'
subprocess.run(['clang++','-std=c++17','-O1','-fsanitize=address,undefined','-I',str(source),
                str(test),'-o',str(binary)],check=True)
subprocess.run([str(binary)],check=True)
