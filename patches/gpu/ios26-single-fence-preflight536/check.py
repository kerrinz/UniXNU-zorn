"""Exercise the production selection/locking code with a host-side fake ring."""
import pathlib
import subprocess
import sys

_, _, source, output = sys.argv
source, output = pathlib.Path(source), pathlib.Path(output)
output.mkdir(parents=True, exist_ok=True)
cpp = (source / 'ZornGen7HostRing26.cpp').read_text()
start = cpp.index('enum class ApplicationFenceSelection')
end = cpp.index('\n}\n\nuint64_t ZornGen7HostRing26::awaitApplicationFenceIrq299', start)
body = cpp[start:end]
cache = r'__asm__ volatile("dc civac, %0\n\tdsb sy" : : "r"(fenceLine) : "memory");'
assert body.count(cache) == 1
body = body.replace(cache, 'assert(!s.held);')
fixture = pathlib.Path(__file__).with_name('fixture.cpp').read_text()
test = output / 'fence.cpp'
test.write_text(fixture.replace('// PRODUCTION_WAIT', body))
binary = output / 'fence'
subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-I', source, test, '-o', binary], check=True)
subprocess.run([binary], check=True)
