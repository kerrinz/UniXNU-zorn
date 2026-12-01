#!/usr/bin/env python3
"""Compile the Ath12kWifi module to arm64e iOS 26 kernel objects for K80 (zorn).

Usage: build-ath12k-wifi.py <module dir> <output dir>
Prints one line "OBJ <path>" per object.
"""
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

TRIPLE = 'arm64e-apple-ios26.0'

KEEP_SYMS = {
    '_nw_wifi_start',
    '_nw_wifi_step',
    '_nw_wifi_stop',
    '_nw_wifi_stats',
    '_nw_wifi_set_events',
    '_nw_wifi_set_platform',
    '_nw_wifi_scan',
    '_nw_wifi_scan_frequencies',
    '_nw_wifi_bss_count',
    '_nw_wifi_bss_get',
    '_nw_wifi_connect',
    '_nw_wifi_disconnect',
    '_nw_wifi_power',
    '_nw_wifi_tx',
    '_nw_wifi_tx_packet',
    '_nw_wifi_status_get',
    '_nw_wifi_where',
    '_nw_wifi_tx_reasons',
    '_nw_wifi_link_state',
    '_nw_wifi_irq_mode',
    '_nw_wifi_irq_pending',
    '_nw_wifi_poll',
    '_nw_wifi_wait_ms',
    '_nw_wifi_buffer_stats_get',
    '_nw_wifi_buffer_pool_configure',
    '_nw_wifi_buffer_pool_trim',
    '_nw_wifi_control_transport_set',
    '_nw_wifi_control_attach',
    '_nw_wifi_control_detach',
    '_nw_wifi_control_receive',
    '_nw_wifi_control_writable',
    '_nw_wifi_control_stats_get',
}


def main() -> None:
    module = Path(sys.argv[1]).resolve()
    out = Path(sys.argv[2]).resolve()
    out.mkdir(parents=True, exist_ok=True)

    if not (module / 'out/ath12k-src').is_dir() or not (module / 'out/mhi-src').is_dir():
        subprocess.run(['bash', str(module / 'tools/fetch-sources.sh')], check=True, stdout=subprocess.DEVNULL)
        subprocess.run(['bash', str(module / 'tools/prepare.sh')], check=True, stdout=subprocess.DEVNULL)

    clang = subprocess.run(['xcrun', '-f', 'clang'], check=True, capture_output=True, text=True).stdout.strip()
    resource = subprocess.run([clang, '-print-resource-dir'], check=True, capture_output=True, text=True).stdout.strip() + '/include'
    flags = [
        '-target', TRIPLE,
        '-mkernel', '-O2', '-g0', '-ffreestanding', '-fno-builtin', '-fno-common',
        '-fno-strict-aliasing', '-fwrapv', '-fno-stack-protector',
        '-Wno-incompatible-pointer-types', '-Wno-error',
        '-fno-delete-null-pointer-checks', '-mgeneral-regs-only',
        '-momit-leaf-frame-pointer', '-mno-implicit-sme', '-std=gnu11', '-w',
        '-DCONFIG_ATH12K_DEBUG',
        '-DCONFIG_CFG80211=1',
        '-DCONFIG_MAC80211=1',
        '-DCONFIG_MAC80211_STA_HASH_MAX_SIZE=0',
        '-DCONFIG_MAC80211_RC_DEFAULT=""',
        '-nostdinc',
        '-isystem', str(module / 'shim/libc'),
        '-isystem', resource,
        '-include', 'lx_pci.h',
        '-I', str(module / 'shim/include'),
        '-I', str(module / 'include'),
        '-I', str(module / 'out/pinned'),
        '-I', str(module / 'out'),
        '-I', str(module / 'src'),
    ]
    trees = {
        'ath12k': ['-I', str(module / 'out/ath12k-src'), '-I', str(module / 'out/ath12k-src/wifi7')],
        'mhi': ['-I', str(module / 'out/mhi-src')],
        'mac80211': ['-I', str(module / 'out/mac80211')],
        'cfg80211': ['-I', str(module / 'out/cfg80211')],
        'crypto': ['-I', str(module / 'shim/crypto'), '-I', str(module / 'out/crypto')],
        'generated': ['-I', str(module / 'out/cfg80211')],
        'qmi': [],
    }

    jobs = []
    for line in (module / 'tools/sources.txt').read_text().splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        tree, _, name = line.partition(':') if ':' in line else ('', '', line)
        if tree == 'ath12k':
            src = module / 'out/ath12k-src' / name
        elif tree == 'mhi':
            src = module / 'out/mhi-src' / name
        elif tree in ('mac80211', 'cfg80211', 'crypto'):
            src = module / 'out' / tree / name
        elif tree == 'generated':
            src = module / 'out' / name
        elif tree == 'qmi':
            src = module / 'deps/linux/drivers/soc/qcom' / name
        else:
            src = module / name
        prefix = 'w7_' if '/wifi7/' in str(src) else (tree + '_' if tree else '')
        obj = out / (prefix + src.stem + '.o')
        extra = list(trees.get(tree, []))
        if tree == 'crypto' and name == 'aes-siv.c':
            extra += ['-Daes_siv_encrypt=nw_aes_siv_encrypt', '-Daes_siv_decrypt=nw_aes_siv_decrypt']
        if not tree and name.startswith('src/'):
            if name.startswith('src/nw_cfg80211_'):
                extra += trees['cfg80211']
            elif name in ('src/nw_crypto_mac80211.c', 'src/nw_fils.c'):
                extra += trees['crypto'] + trees['mac80211']
            else:
                extra += trees['ath12k']
        jobs.append((src, obj, extra))

    def build(job):
        src, obj, extra = job
        r = subprocess.run([clang, '-c', *extra, *flags, str(src), '-o', str(obj)], capture_output=True, text=True)
        if r.returncode:
            sys.stderr.write(r.stderr)
            raise SystemExit(f'compile failed: {src}')
        return obj

    with ThreadPoolExecutor(8) as pool:
        list(pool.map(build, jobs))

    objs = [o for _, o, _ in jobs]
    llvm = Path(subprocess.run(['brew', '--prefix', 'llvm'], check=True, capture_output=True, text=True).stdout.strip()) / 'bin'
    names = set()
    for o in objs:
        r = subprocess.run([str(llvm / 'llvm-nm'), '-g', '--defined-only', str(o)], check=True, capture_output=True, text=True)
        for line in r.stdout.splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[2] not in KEEP_SYMS:
                names.add(parts[2])
    mapping = out / 'rename.txt'
    mapping.write_text(''.join(f'{n} _nwk{n}\n' for n in sorted(names)))
    for o in objs:
        subprocess.run([str(llvm / 'llvm-objcopy'), f'--redefine-syms={mapping}', str(o)], check=True)
    for o in objs:
        print(f'OBJ {o}')


if __name__ == '__main__':
    main()
