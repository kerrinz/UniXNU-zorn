"""Process-interruption checks on the two private store files used in a K80 rehearsal."""
import hashlib
import json
import multiprocessing
import os
import shutil
import subprocess

import retained_transition as transition

EXIT_CUT = 77
PAGE = transition.PAGE


def interrupt(direction, phase, prefix, area, metadata, target, forward, undo, journal, journal_sha):
    header = prefix.stat()
    write = transition.write_at

    def fail_at(fd, offset, data):
        is_header_file = os.path.samestat(os.fstat(fd), header)
        if not is_header_file:
            # Cut a page which the old filesystem can actually see.
            page = offset // PAGE
            length = PAGE // 2 if phase == 'payload' and undo[page // 8] & (1 << (page % 8)) else None
        elif offset == PAGE:
            length = len(data) // 2 if phase == 'bitmap' else None
        elif data == transition.PENDING:
            length = 4 if phase == 'invalidate' else None
        elif phase == 'header-mid-identity':
            length = 32
        elif phase == 'header-first-sector':
            length = 512
        else:
            length = None
        if length is not None:
            write(fd, offset, data[:length])
            os.fsync(fd)
            os._exit(EXIT_CUT)
        write(fd, offset, data)

    transition.write_at = fail_at
    if direction == 'forward':
        transition.publish(prefix, area, metadata, transition.pages(target, forward))
    else:
        transition.rollback(journal, journal_sha, prefix, area)


def run_worker(target, args, expected):
    proc = multiprocessing.get_context('spawn').Process(target=target, args=args)
    proc.start()
    proc.join(45)
    if proc.is_alive():
        proc.kill()
        proc.join()
        raise TimeoutError(f'{target.__name__} worker timed out')
    if proc.exitcode != expected:
        raise RuntimeError(f'{target.__name__} exit {proc.exitcode}, expected {expected}')


def refused(check, seed, prefix, area):
    run = subprocess.run([check, seed, prefix, area], text=True, capture_output=True)
    if run.returncode != 5 or 'RamBlock refused store header' not in run.stderr:
        raise ValueError('Expected seed admission to stop on the working header')


def recover_in_new_process(journal, receipt_hash, prefix, area):
    receipt = journal.with_name(journal.name + '.json').read_bytes()
    if hashlib.sha256(receipt).hexdigest() != receipt_hash:
        raise ValueError('The saved rollback receipt changed')
    transition.rollback(journal, json.loads(receipt)['sha256'], prefix, area)


def exercise(reopen, check, prefix, area, old_seed, new_seed, old_meta, new_meta,
             old_hash, new_hash, target, forward, undo, journal, journal_sha):
    old_count = sum(b.bit_count() for b in old_meta[PAGE:])
    new_count = sum(b.bit_count() for b in new_meta[PAGE:])
    receipt_hash = hashlib.sha256(journal.with_name(journal.name + '.json').read_bytes()).hexdigest()
    results = []
    for phase in ('invalidate', 'payload', 'bitmap', 'header-mid-identity', 'header-first-sector'):
        args = (prefix, area, new_meta, target, forward, undo, journal, journal_sha)
        run_worker(interrupt, ('forward', phase, *args), EXIT_CUT)
        refused(check, old_seed, prefix, area)
        if phase == 'header-first-sector':
            # All 64 bytes checked by NativeRamBlock can already be present.
            reopen(check, new_seed, prefix, area, new_hash, new_count)
            admitted = 'APFS'
        else:
            refused(check, new_seed, prefix, area)
            admitted = 'neither'
        if phase == 'payload':
            # Recovery itself is interrupted after overwriting part of an old visible page.
            run_worker(interrupt, ('rollback', 'payload', *args), EXIT_CUT)
            refused(check, old_seed, prefix, area)
            refused(check, new_seed, prefix, area)
        run_worker(recover_in_new_process, (journal, receipt_hash, prefix, area), 0)
        recovered = reopen(check, old_seed, prefix, area, old_hash, old_count)
        if prefix.read_bytes() != old_meta:
            raise ValueError('Recovered source metadata differs')
        results.append(dict(cut=phase, admitted_after_cut=admitted, repeated_rollback=phase == 'payload',
                            recovered_sha256=recovered))
    damaged = prefix.with_name('damaged-rollback.bin')
    with journal.open('rb') as src, damaged.open('x+b') as dest:
        shutil.copyfileobj(src, dest)
        dest.seek(-1, os.SEEK_END)
        byte = dest.read(1)[0]
        dest.seek(-1, os.SEEK_END)
        dest.write(bytes([byte ^ 1]))
    try:
        transition.rollback(damaged, journal_sha, prefix, area)
    except ValueError as error:
        if 'Wrong rollback journal' not in str(error):
            raise
    else:
        raise AssertionError('Accepted a journal whose digest differs')
    if prefix.read_bytes() != old_meta:
        raise ValueError('Invalid journal changed the header')
    reopen(check, old_seed, prefix, area, old_hash, old_count)
    return results
