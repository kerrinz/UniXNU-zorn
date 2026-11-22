#!/usr/bin/env python3
"""Exercise the actual host archive space reservation without opening ADB."""
import errno
import os
from pathlib import Path
import runpy
import sys
import tempfile
from unittest.mock import patch

scripts=Path(__file__).resolve().parent
sys.path.insert(0,str(scripts))
run=runpy.run_path(str(scripts/'zorn_ios26_logdirs_boot_trial.py'))['run']
state=run.__globals__
calls=[]
def fake_reserved(bundle, claim, reserve, *, record_result=None):
    calls.append(claim)
    assert os.fstat(reserve.fileno()).st_blocks*512 >= state['RECOVERY_ARCHIVE_RESERVE_BYTES']
    reserve.close()
    return 'recovered'
with tempfile.TemporaryDirectory() as directory:
    claim=Path(directory)/'unconsumed.claim.json'
    with patch.dict(state, {'run_reserved':fake_reserved}):
        assert run({},claim)=='recovered'
        with patch.object(state['tempfile'],'TemporaryFile', side_effect=OSError(errno.ENOSPC,'test failure')):
            try:
                run({},claim)
            except OSError as error:
                assert error.errno==errno.ENOSPC
            else:
                raise AssertionError('no-space admission passed')
        with patch.object(state['os'],'fsync', side_effect=OSError(errno.ENOSPC,'write failure')):
            try:
                run({},claim)
            except OSError as error:
                assert error.errno==errno.ENOSPC
            else:
                raise AssertionError('no-space flush passed')
    assert calls==[claim] and not claim.exists() and not tuple(Path(directory).iterdir())
print('PASS physical host archive reservation, ENOSPC before runner entry, and automatic cleanup')
