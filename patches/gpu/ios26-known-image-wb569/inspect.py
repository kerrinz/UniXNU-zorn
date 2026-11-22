"""Decode the write-back test from this boot's real serial progress rows."""
import re


def inspect(raw, tag):
    if not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('Invalid boot tag')
    prefix = f'K80 GPU PROGRESS {tag} seq='.encode()
    values = set()
    for row in raw.split(b'\r\n'):
        if not row.startswith(prefix) or b',wb569=' not in row:
            continue
        match = re.search(rb',wb569=([0-9a-f]{14})(?=,|$)', row)
        if not match or row.count(b',wb569=') != 1 or b',kt=' not in row:
            raise ValueError('Unpaired or malformed cache observation')
        values.add(int(match[1], 16))
    if len(values) != 1:
        raise ValueError('Missing or conflicting cache observation')
    packed = values.pop()
    dirty = packed & 0x7f
    counters = [(packed >> start) & 0x7ff for start in (7, 18, 29, 40)]
    armed = bool(packed & (1 << 51))
    observed = bool(packed & (1 << 52))
    if packed >> 53 or dirty > 64 or max(counters) > 1024 or (observed and not armed):
        raise ValueError('Invalid cache observation')
    if (dirty and not armed) or (any(counters) and not observed):
        raise ValueError('Incomplete cache observation with results')
    copy_dram, copy_cached, render_dram, render_cached = counters
    return dict(armed=armed, observed_after_real_fence=observed, dirty_source_lines=dirty,
                copy_dram_matches=copy_dram, copy_cached_matches=copy_cached,
                render_dram_matches=render_dram, render_cached_matches=render_cached,
                dirty_cpu_to_gpu_proven=observed and dirty >= 48 and copy_dram == 1024,
                gpu_copy_to_cpu_cache_observed=observed and copy_dram == copy_cached == 1024,
                gpu_render_to_cpu_cache_observed=observed and render_dram == render_cached == 1024)
