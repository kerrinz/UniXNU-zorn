#!/usr/bin/env python3
"""Check that inherited TE calibration gates the subsequent mode change."""
from pathlib import Path
import subprocess
import sys

source, prior_fixture, output = (Path(arg).resolve() for arg in sys.argv[1:])
output.mkdir(exist_ok=False)
scene = (source/'ZornUiSceneService269.cpp').read_text()
state_start = scene.index('struct TwoTeLive510 {')
state_end = scene.index('bool ordinaryWindow474(', state_start)
read_only = scene.index('measuredArm = D::measureTearArmWindow(port, deadlineUs);')
assert scene.index('calibrationMode == P::Inherited)') < read_only
handoff = scene.index('context.twoTe.arm = measuredArm;')
assert read_only < handoff < scene.index('P::change(p, P::Inherited, liveConfig, true)', handoff)
assert scene.count('D::measureTearArmWindow(port, deadlineUs)') == 1
assert 'measureTearArmWindow' not in scene[state_start:state_end]
fixture = output/'inherited-te-window.cpp'
prelude = prior_fixture.read_text().split('struct TwoTeLive510 {', 1)[0]
fixture.write_text(prelude + scene[state_start:state_end] + '''
int main() {
    Ownership buffers;
    assert(buffers.stage(1, 99, ZORN_SCANOUT_BACK, 100, 101));
    assert(buffers.program(1, 102));
    assert(buffers.complete(1, ZORN_SCANOUT_BACK, ZORN_SCANOUT_BACK, 1, true, 103));

    Port noWindow;
    TwoTeLive510 uncalibrated;
    assert(uncalibrated.start(noWindow, buffers, 181000000));
    assert(!uncalibrated.active && noWindow.writes == 0);

    Port inherited;
    inherited.config = P::Inherited;
    const auto calibration = A::measureTearArmWindow(inherited, 181000000);
    assert(calibration.initialLine == 1000 && calibration.safeLines && inherited.writes == 0);

    Port stale;
    TwoTeLive510 differentInitialLine;
    differentInitialLine.arm = {calibration.initialLine + 1, calibration.safeLines};
    assert(differentInitialLine.start(stale, buffers, 181000000));
    assert(!differentInitialLine.active && !differentInitialLine.arm.safeLines && stale.writes == 0);

    Port matched;
    matched.emitTearEdges = false; // The switch uses the checked inherited calibration.
    TwoTeLive510 knownWindow;
    knownWindow.arm = calibration;
    assert(knownWindow.start(matched, buffers, 181000000));
    assert(knownWindow.active && matched.config == P::Comparison && knownWindow.arm.safeLines);
    assert(knownWindow.stop(matched, buffers));
    assert(!knownWindow.active && matched.config == P::Manual);

    std::puts("PASS inherited TE calibration, changed readback, no-write fallback and restore");
}
''')
binary = output/'inherited-te-window'
subprocess.run(('/usr/bin/clang++', '-std=c++17', '-O1', '-fsanitize=address,undefined',
                '-I', str(source), str(fixture), '-o', str(binary)), check=True)
subprocess.run((binary,), check=True)
