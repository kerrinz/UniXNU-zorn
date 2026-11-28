"""Opt-in shared-volume argument control; no filesystem or identity emulation."""
from pathlib import Path
import hashlib
import json

HERE = Path(__file__).resolve().parent
ARGUMENT = '-apfs_shared_datavolume'
REQUIRED = ('rootdev=md0', 'zorn26_data_write=1', 'zorn_wdt=1',
            'zorn26_prearmed_recovery=1', 'zorn26_trial_seconds=300',
            'launchd_unsecure_cache=1')


def transform(arguments):
    tokens = arguments.split()
    if arguments != ' '.join(tokens):
        raise ValueError('Expected the canonical reviewed argument string')
    for token in REQUIRED:
        key = token.partition('=')[0]
        if [t for t in tokens if t.partition('=')[0] == key] != [token]:
            raise ValueError('Required native Data/watchdog argument differs: ' + key)
    if (any(t.partition('=')[0] == ARGUMENT or t.startswith('rd=') for t in tokens)
            or [t for t in tokens if t.partition('=')[0] == 'keepsyms'] != ['keepsyms=1']):
        raise ValueError('Expected symbol retention and no previous shared-volume policy')
    # The existing 980-byte menu plus this argument is 1004 bytes. Use the
    # existing diagnostic symbol-retention tradeoff, keeping every GPU, touch,
    # console and watchdog token. This does not change the linked kernel.
    tokens.remove('keepsyms=1')
    tokens.append(ARGUMENT)
    result = ' '.join(tokens)
    if len(result.encode('ascii')) > 1000:
        raise ValueError('Shared-volume control exceeds the official menu limit')
    return result


def pin(path):
    path = Path(path).resolve(strict=True)
    return dict(path=str(path), sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def record(before):
    return dict(argument=ARGUMENT, before=before, after=transform(before),
                omitted_argument='keepsyms=1', implementation=pin(Path(__file__)),
                origin=pin(HERE / 'shared-data-bootargs.json'),
                scope='Diagnostic only: upstream uses APFS; K80 HFSX applicability is unproven')


def validate(control, arguments):
    selected = [t for t in arguments.split() if t.partition('=')[0] == ARGUMENT]
    if control is None:
        if selected:
            raise ValueError('Unrecorded shared-volume argument')
        return
    if (control.get('argument') != ARGUMENT or control.get('omitted_argument') != 'keepsyms=1'
            or control.get('after') != arguments or transform(control['before']) != arguments):
        raise ValueError('Shared-volume argument control differs')
    for key, expected in [('implementation', Path(__file__)),
                          ('origin', HERE / 'shared-data-bootargs.json')]:
        if control[key] != pin(expected):
            raise ValueError('Shared-volume input changed: ' + key)
    origin = json.loads((HERE / 'shared-data-bootargs.json').read_text())
    if origin['argument'] != ARGUMENT or origin['upstream_filesystem'] != 'APFS':
        raise ValueError('Shared-volume source scope differs')
