#!/usr/bin/env python3
"""Build an offline write-through candidate from the verified K80 RamBlock link."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import sys
import time
from uuid import UUID

HERE = Path(__file__).resolve().parent
BUILD = runpy.run_path(str(HERE / 'link-startup.py'))
WORKSPACE = BUILD['REPO'].parent
UPSTREAM = Path(os.environ.get('UNIXNU_UPSTREAM', WORKSPACE / 'UniXNU'))
RELEASE = runpy.run_path(str(BUILD['REPO'] / 'scripts/build-ios26-release.py'))
RO = HERE.with_name('ios26-retained-data-ro')
TRIAL = runpy.run_path(str(HERE / 'relink-trial.py'))
IDENTITIES = TRIAL['IDENTITIES']
BUILTIN_APPS = HERE.parents[1] / 'ios26/userland/builtin-apps'
BOOT_ARGUMENTS = runpy.run_path(str(HERE / 'builtin-bootargs.py'))
APFS_VFS_CONFIG_PINS = (
    '437f5546a781d61562a56d0514681bc15278d9344a0e6b607387d4cb70f1adc1',
    '7c8d1ac9acca704997277d926c180b85ecdedef9325ea3926b60a36b7279a015',
    '110ab3595b0d158021445ab72309a4cda539d11deaaaec7f4b0188eb35d8a97c',
)
BOOT_ARGUMENT_PINS = (
    'fe32c88461402bab51a356fbe099fab5b29a3ccb80fcf8c11d94a02b160b71e9',
    '876c832ba81743b00fb319b3a2087188fb5c423ac00bd9720fb1656bbca0bb36',
    'd1e3aba9f4e36ae257b1c034be43aa7b0f5d132be9b10ea615c59b25fde47abf',
)
PERSONA_EXIT_PINS = (
    'f37d5a4a0919f467f0a58489dcc06da39db7461c490c447536c32250f697859e',
    'efa561c47ca8ed3d0451bd4f74f9fec7453ff848dd0058ada321b9cfc3785f27',
    '46b77d9ac9f24c658e8ebc421e09fdc8280f449a8acaeb6c45b2a37a8408b77a',
)
QTB_PLATFORM_PINS = (
    'bfd03817d3c784c9f590b6c368d10a0fe4ff7f18160930b951db612cc47f6103',
    '8dff3cb1118d4c9e0fb2700649fdbdcaf5a55796cbfd377f12c86d1c1e628a1a',
    '72032958b90e3372ba6aeeff90ca8d76d6a6bf6178de18a53b4a9a1e8321c873',
)
STOCK_VFS_PINS = (
    '7aaeff44fbf70fd0a8b0367a408fc19d0982a78c582b0458c3f9541594273037',
    'd5e22daa7b12898f90397eae8432933dcc7d544bc88073d4c3f195b6c87bdb1c',
    '053398f17b4eb126b59dd6ec64f9b3b39a2b6c8d4fbc7efb2526a6f8c0ae792d',
)
STOCK_OPEN_PINS = (
    'd09b40e2d4b1a2ccd3a96dba8f006ab39a73527bb72038bcd3678f9c643cc82a',
    '24f9c569cd48da12b703d02f4c7928834d4c882606d5373ed67c0ffd967d113f',
    'd45d4bf1d4e1e8079e1fb6c7275eb73e211833619c0b3f08ed3d637dc3d3e05a',
)
STOCK_SIGNATURE_PINS = (
    '934e04229121383671cbf9e41cab665daa1c2ca037d165bb24d0252663e92c84',
    '5ff7a5524fd5917b938d067fe2315236416c525931c6cc99cbc48617034d1345',
    '5ec7c4392f60733bb44c8d2df61870bbabf9b4d7c474032e30eac129b3f2d258',
)
STOCK_PERSONA_PINS = (
    'f3fff8ec617cb3936ed58b179342698e6f15c724babbf7b418b8df2e11d53f66',
    'bcb15679fa581166e457370559948ace350ecd757da4171e773589dd1c0d79a8',
    '7f510639d4c4f11c6f416952c7b12b46ad073f303dc52c83fc6a155e8a61fda5',
)
STOCK_ATTRLIST_PINS = (
    '450c4b2de9a7b0abd8babb6a31e1578bd7c68f51b87a88df22cf888809152b22',
    '45d5a506f89f74fcce990391d551a3104d6afad0aa7963fe346a433584b94499',
    'ac3fe4827e77cd0f98af117e0107e8788723435490b7b4a514d12c666b225fc3',
)


STOCK_KEYSTORE_PINS = (
    '34330cc36ea96bff9aedea95aaf86fbbe91b4d0d8297a7e367eab3fde7039346',
    '572f96c53b041021af48ebf69ffb0bee942380e28bb291d71cf3ad083430a7da',
    'bc0983ba64522a1444c371cb832a373269c3c4bb5a07a85e6f3cbb34de6d70f9',
)
NATIVE_OUTPUT_PINS = (
    'dd62a78e31bd683eeda139987823cde70d4fedae2a3fd93fe20a3495a87e1402',
    '86bd92875ba46acf2c31ba71b7aaa1cbe3e1fca9d8c3e70b78f425974bff41fa',
    'ef6a68da80931bca1c6448bd97b4a2d78631a592f111a45d518b94d34bbd192f',
)
ROOT_PLATFORM_PINS = (
    'c6b75c1358047fab5ddaeedd090ff166cb8504b5e62dea8ff72d42165a3b9dae',
    '26b825c85430340bc874057b9d5bf6428dae3922a4f7c840c65dc32d30212ee6',
    '63f86f6f6007a5273283562ea81263036176676a05b187495d94bdaf3a30f9c0',
)
ROOT_SELECTION_PINS = (
    'a3ae9403a1216ece9e2934194cb3313a87af0da34fef0ac5b485ae586f814cfc',
    '1c781544463799c326f5f16c32a3065d03c6d94a826c4cae5b45c7e114caf0a8',
    '9155f9859242364929afc44302671bfefccd2d1ebb0f6df20b85ccc332454eec',
)
ROOT_TRIAL_PINS = (
    'a6064138894b5a38974372a043bccae0ded06f1328e61d0fb3686210227df9b6',
    '4b01360d6c4a711e39e1107fd600c6d1a2b716bc7cb2c4a0c5e1283a1a7e6458',
    '6941b2c48e826f86e2052256350d58aa054cb3eec95525a2189b7acef841e7bd',
)


def checked_replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'Exact source anchor differs: {old}')
    return text.replace(old, new)


def apfs_reader_objects(link_inputs, release):
    """Carry every native consumer of the volume-UUID header into the board link."""
    config, = (p for p in link_inputs if p.name == 'vfs_conf.o')
    old, = (p for p in config.parents if p.name == 'native-build')
    new = release.parent / 'native-build'
    prior = BUILD['read_json'](old.parent / 'native-inputs.json')
    selected = BUILD['read_json'](release)
    profile = BUILD['REPO'] / 'profiles/os/ios-26.6.2-23G90/native-release.json'
    if (selected['source_plan_sha256'] != BUILD['file_pin'](profile)['sha256']
            or any(r['profile'] != 'ios-26.6.2-23G90' or r['cpu_page_bytes'] != 16384
                   or r['undefined_symbols'] for r in (prior, selected))):
        raise ValueError('Expected the selected K80 16 KiB release build')
    header = Path('source/bsd/miscfs/apfs/apfs_lib.h')
    replacements = {}
    for obj in link_inputs:
        deps = obj.with_suffix('.d') if obj.suffix in ('.o', '.cpo') else None
        if not deps or not deps.is_file() or str(old / header) not in deps.read_text():
            continue
        key = str(obj.relative_to(old))
        rebuilt = new / key
        if (BUILD['file_pin'](obj)['sha256'] != prior['link_objects'][key]
                or BUILD['file_pin'](rebuilt)['sha256'] != selected['link_objects'][key]
                or str(new / header) not in rebuilt.with_suffix('.d').read_text()):
            raise ValueError('APFS reader object differs from the native build: ' + key)
        replacements[str(obj)] = str(rebuilt)
    expected = {'apfs_lib.o', 'apfs_store.o', 'apfs_vfsops.o', 'apfs_vnops.o', 'apfs_write.o',
                'redwood_apfs_check.o', 'redwood_image.o'}
    if {Path(p).name for p in replacements} != expected or len(replacements) != len(expected):
        raise ValueError('The pinned K80 APFS reader dependency set changed')
    return replacements


def modify_native_fs_control(text, include):
    if 'zorn26_fsctl_native(' in text:
        raise ValueError('Native fsctl observer is already present')
    signature = 'fsctl_internal(proc_t p, vnode_t *arg_vp, u_long cmd, user_addr_t udata, u_long options, vfs_context_t ctx)'
    start = 'static int\n' + signature
    text = checked_replace(text, start,
        f'#include "{include}"\n\nstatic int\n' + signature.replace('fsctl_internal(', 'zorn26_fsctl_native('))
    end = '/* ARGSUSED */\nint\nfsctl(proc_t p,'
    wrapper = '''static int
''' + signature + '''
{
    const ZornFsControlScope26 observation = zorn26_fsctl_prepare(*arg_vp, cmd);
    const int result = zorn26_fsctl_native(p, arg_vp, cmd, udata, options, ctx);
    zorn26_fsctl_finish(&observation, result);
    return result;
}

'''
    return checked_replace(text, end, wrapper + end)


def modify_native_output(text, include):
    text = checked_replace(text, '#include "ZornSBOutAdapter26.inc"',
        '#include "ZornSBOutAdapter26.inc"\n' + f'#include "{include}"')
    hook = '\tzorn26_log_prepare(&context,fp,uio,&zornLog);'
    text = checked_replace(text, hook, hook + '\n'
        '\tZornNativeBootWrite26 zornBootOutput;\n'
        '\tzorn26_boot_output_prepare(fd,uio,&zornBootOutput);')
    hook = '\tzorn26_sbout_finish(&zornScope.write,*retval,error);'
    return checked_replace(text, hook, hook + '\n'
        '\tzorn26_boot_output_finish(&zornBootOutput,*retval,error);')


def modify_wallpaper_output(text, include):
    text = checked_replace(text, '#include "ZornSBOutAdapter26.inc"',
        '#include "ZornSBOutAdapter26.inc"\n' + f'#include "{include}"')
    hook = '\tzorn26_log_prepare(&context,fp,uio,&zornLog);'
    text = checked_replace(text, hook, hook + '\n'
        '\tZornWallpaperWrite26 zornWpLog;\n'
        '\tzorn26_wp_prepare(fd,uio,&zornWpLog);')
    hook = '\tzorn26_sbout_finish(&zornScope.write,*retval,error);'
    return checked_replace(text, hook, hook + '\n'
        '\tzorn26_wp_finish(&zornWpLog,*retval,error);')


def modify_stock_vfs(text):
    inc = HERE / 'ZornStockMigrationVfs26.inc'
    text = checked_replace(text, '/*\n * Duplicate files.  Source must be a file',
        f'#include "{inc}"\n\n/*\n * Duplicate files.  Source must be a file')
    copy = 'error = VNOP_COPYFILE(fvp, tdvp, tvp, &tond.ni_cnd, uap->mode, uap->flags, ctx);'
    text = checked_replace(text, copy, copy + '\n\t\tzorn_migration_vnode_error(fvp, ZORN_MIGRATION_COPY, error);')
    for with_fd in ('FALSE', 'TRUE'):
        clone = f'error = clonefile_internal(fvp, {with_fd}, uap->dst_dirfd, uap->dst,\n\t    uap->flags, ctx);'
        text = checked_replace(text, clone, clone + '\n\tzorn_migration_vnode_error(fvp, ZORN_MIGRATION_CLONE, error);')
    rename = '\t\tholding_mntlock = 0;\n\t}\n\tif (error) {\n\t\tif (error == EDATALESS) {'
    return checked_replace(text, rename, '''\t\tholding_mntlock = 0;
\t}
\tif (error > 0 && error <= 255 && from_name && zorn26_stock_migration_trace_process()) {
\t\tzorn26_stock_migration_fs_error(from_name, ZORN_MIGRATION_RENAME, error);
\t}
\tif (error) {
\t\tif (error == EDATALESS) {''')


def modify_stock_session_statfs(text, include=None):
    start = 'int\nstatfs(proc_t p, struct statfs_args *uap,'
    middle = 'void\nvfs_get_statfs64('
    fd = 'int\nfstatfs64('
    end = 'struct getfsstat_struct {'
    for anchor in (start, middle, fd, end):
        if text.count(anchor) != 1:
            raise ValueError(f'Exact statfs source anchor differs: {anchor}')
    head, tail = text.split(start)
    legacy, tail = (start + tail).split(middle)
    by_path, tail = (middle + tail).split(fd)
    by_fd, tail = tail.split(end)
    legacy = checked_replace(legacy, '\tif (error != 0) {\n\t\treturn error;',
        '\tif (error != 0) {\n'
        '\t\tzorn_stock_session_fs_observe(ZORN_SFS_PATH, ZORN_SFS_LOOKUP, error, uap->path, NULL);\n'
        '\t\treturn error;')
    legacy = checked_replace(legacy, '\tvnode_put(vp);\n\n\treturn error;',
        '\tvnode_put(vp);\n'
        '\tzorn_stock_session_fs_observe(ZORN_SFS_PATH, ZORN_SFS_LEGACY, error, uap->path, NULL);\n\n'
        '\treturn error;')
    legacy = checked_replace(legacy, '\t\tfile_drop(uap->fd);\n\t}\n\n\treturn error;',
        '\t\tfile_drop(uap->fd);\n\t}\n'
        '\tzorn_stock_session_fs_observe(ZORN_SFS_FD, ZORN_SFS_LEGACY, error, 0, NULL);\n\n'
        '\treturn error;')
    by_path = checked_replace(by_path, '\tstruct statfs64 *sfsp;',
        '\tstruct statfs64 *sfsp = NULL;\n\tunsigned zornStage = ZORN_SFS_LOOKUP;')
    by_path = checked_replace(by_path, '\terror = mac_mount_check_stat(ctxp, mp);',
        '\tzornStage = ZORN_SFS_POLICY;\n\terror = mac_mount_check_stat(ctxp, mp);')
    by_path = checked_replace(by_path, '\terror = vfs_update_vfsstat(mp, ctxp, VFS_USER_EVENT);',
        '\tzornStage = ZORN_SFS_UPDATE;\n\terror = vfs_update_vfsstat(mp, ctxp, VFS_USER_EVENT);')
    by_path = checked_replace(by_path, '\terror = copyout(sfsp, uap->buf, sizeof(*sfsp));',
        '\tzornStage = ZORN_SFS_COPYOUT;\n\terror = copyout(sfsp, uap->buf, sizeof(*sfsp));')
    by_path = checked_replace(by_path, 'out:\n\tkfree_type(',
        'out:\n\tzorn_stock_session_fs_observe(ZORN_SFS_PATH64, zornStage, error, uap->path, sfsp);\n\tkfree_type(')
    by_fd = checked_replace(by_fd, '\tint error;', '\tint error;\n\tunsigned zornStage = ZORN_SFS_LOOKUP;')
    by_fd = TRIAL['replace'](by_fd, '\t\treturn error;',
        '\t\tzorn_stock_session_fs_observe(ZORN_SFS_FD64, zornStage, error, 0, NULL);\n\t\treturn error;', 2)
    by_fd = checked_replace(by_fd, '\terror = mac_mount_check_stat(vfs_context_current(), mp);',
        '\tzornStage = ZORN_SFS_POLICY;\n\terror = mac_mount_check_stat(vfs_context_current(), mp);')
    by_fd = checked_replace(by_fd, '\tif ((error = vfs_update_vfsstat(',
        '\tzornStage = ZORN_SFS_UPDATE;\n\tif ((error = vfs_update_vfsstat(')
    by_fd = checked_replace(by_fd, '\terror = copyout(&sfs, uap->buf, sizeof(sfs));',
        '\tzornStage = ZORN_SFS_COPYOUT;\n\terror = copyout(&sfs, uap->buf, sizeof(sfs));')
    by_fd = checked_replace(by_fd, '\tvnode_put(vp);\n\n\treturn error;',
        '\tvnode_put(vp);\n'
        '\tzorn_stock_session_fs_observe(ZORN_SFS_FD64, zornStage, error, 0,\n'
        '\t    zornStage == ZORN_SFS_COPYOUT ? &sfs : NULL);\n\n\treturn error;')
    include = include or HERE / 'ZornStockSessionStatfs26.inc'
    return head + f'#include "{include}"\n\n' + legacy + by_path + fd + by_fd + end + tail


def modify_session_mount_list(text):
    start = 'struct getfsstat_struct {'
    head, sep, tail = text.partition(start)
    if not sep or start in tail:
        raise ValueError('Expected the pinned native mount iteration structure')
    tail = checked_replace(tail, 'user_addr_t     sfsp;', 'user_addr_t     sfsp;\n\tbool zorn_observe;\n\tunsigned zorn_paths;')
    for abi, callback in (('LEGACY', 'getfsstat_callback'), ('64', 'getfsstat64_callback')):
        hook = f'\tvfs_iterate(VFS_ITERATE_NOSKIP_UNMOUNT, {callback}, &fst);'
        tail = checked_replace(tail, hook,
            f'\tfst.zorn_observe = zorn_mount_list_begin(proc_best_name(p), ZORN_MLIST_{abi}, sfsp != 0);\n'
            '\tfst.zorn_paths = 0;\n' + hook +
            '\n\tzorn_mount_list_finish(fst.zorn_observe, fst.zorn_paths, fst.error);')
    for copied, row in (('my_size', 'sp->'), ('sizeof(sfs)', 'sfs.')):
        hook = f'\t\tfstp->sfsp += {copied};'
        tail = checked_replace(tail, hook, '\t\tif (fstp->zorn_observe)\n'
            f'\t\t\tfstp->zorn_paths |= zorn_mount_list_path({row}f_mntonname, {row}f_fstypename);\n' + hook)
    return head + sep + tail


def modify_stock_keystore(text):
    trace = HERE / 'ZornStockKeyStore26.inc'
    method = 'IOReturn\nAppleKeyStoreUserClient::externalMethod'
    text = checked_replace(text, method, f'#include "{trace}"\n\n{method}')
    args = '\tuint64_t * out = args->scalarOutput;\n\n\tswitch (selector) {'
    text = checked_replace(text, args, args.replace('\n\n', '\n'
        '\tconst unsigned observedCaller = zorn_stock_keystore_caller();\n'
        '\tzorn_stock_keystore_observe(observedCaller);\n\n'))
    refused = '\treturn kIOReturnUnsupported;\n}'
    text = checked_replace(text, refused, '\tzorn_stock_keystore_observe(observedCaller, true);\n' + refused)
    published = '\tif (!store->start(resources)) {\n\t\tstore->detach(resources);\n\t}'
    return checked_replace(text, published, published + ' else {\n\t\tzorn_stock_keystore_published();\n\t}')


def prepare_keystore_output(original, source):
    # Share the exact source patch with clean native release builds. Preserve
    # the archived input; diagnostics are added only after the functional fix.
    entries = [entry for entry in BUILD['read_json'](RELEASE['PROFILE'])['kernel_patches']
               if entry['source'] == 'iokit/Kernel/MiniAppleKeyStore.cpp']
    if len(entries) != 1:
        raise ValueError('Expected one selected KeyStore output fix')
    root = source / 'keystore-output'
    target = root / entries[0]['source']
    target.parent.mkdir(parents=True, exist_ok=False)
    shutil.copyfile(original, target)
    applied, = RELEASE['apply_kernel_patches'](root, entries)
    return target.read_text(), dict(patch=applied, source=BUILD['file_pin'](target))


def modify_root_reads(text):
    include = '#include "ZornRootReadPages447.inc"'
    text = checked_replace(text, include, include + f'\n#include "{HERE / "ZornVerifiedRootRead26.inc"}"')
    text = checked_replace(text, 'IOMalloc(4096)', 'IOMalloc(ZornVerifiedRootRead26::GroupBytes)')
    publish = '    status_.phase = Phase::Publishing;'
    text = checked_replace(text, publish, '''    if (!openVerifiedRootRead(bytes_, bounce_)) {
        status_.phase = Phase::HeaderRejected;
        failed_ = true;
        IOLockUnlock(gate_); return readStatus();
    }
''' + publish)
    start = '    auto *out = static_cast<uint8_t *>(buffer);\n    uint64_t absolute = root->start_ + offset;'
    end = '    IOLockUnlock(root->gate_);\n    return 0;\n}\n\nint ZornHfsRoot26::synchronize'
    original = text[text.index(start):text.index(end)]
    return checked_replace(text, original, '''    auto *out = static_cast<uint8_t *>(buffer);
    const auto read = [root](uint64_t first, size_t blocks, uint8_t *out) {
        const auto raw = ZornUfsCore26::read4k(0, (root->start_ >> 12) + first,
            static_cast<uint32_t>(blocks), out);
        root->status_.lastDataReadStatus = raw;
        root->status_.lastDataReadReturned = true;
        return raw == kIOReturnSuccess;
    };
    const auto overlay = [](uint64_t block, const uint8_t *original) {
        auto *page = ZornRootReadOverlay447::CompiledPages.select(block, original);
        if (page && page != original)
            __atomic_store_n(&zornRootOverlayStage447, 2u, __ATOMIC_RELEASE);
        return page;
    };
    while (bytes) {
        constexpr auto blockBytes = ZornVerifiedRootRead26::BlockBytes;
        const auto *page = verifiedRootGroups.page(offset / blockBytes, read, overlay, rootSha256);
        if (!page) {
            __atomic_store_n(&zornRootOverlayStage447, 3u, __ATOMIC_RELEASE);
            root->failed_ = true;
            root->ioAdmitted_ = false;
            root->status_.phase = Phase::ReadFailure;
            IOLockUnlock(root->gate_); return EIO;
        }
        const size_t skip = offset % blockBytes;
        const size_t room = blockBytes - skip;
        const size_t take = bytes < room ? bytes : room;
        memcpy(out, page + skip, take);
        out += take; offset += take; bytes -= take;
    }
''')


def modify_ramblock(text):
    text = checked_replace(text, 'unsigned native_ufs_store_mode(void) __attribute__((weak_import));',
                           'unsigned native_ufs_store_mode(void);\n'
                           'bool zorn26_admit_writable_ramblock(uint64_t, const uint8_t *);')
    text = checked_replace(text, 'unsigned mode = &native_ufs_store_mode ? native_ufs_store_mode() : 0;',
                           'unsigned mode = native_ufs_store_mode();')
    text = checked_replace(text, '  if (!&native_ufs_store_mode || native_ufs_store_mode() != 1) return false;',
                           '  const unsigned storeMode = native_ufs_store_mode();\n'
                           '  if (storeMode != 1 && storeMode != 2) return false;')
    text = checked_replace(text, 'logical != (UINT64_C(8) << 30)',
                           'logical != (uint64_t(storeMode == 2 ? 4 : 8) << 30)')
    text = checked_replace(text, '  if (!isBig) return false;\n  attachStore();',
                           '  if (storeMode == 2 && !zorn26_admit_writable_ramblock(logical / 4096, seedHash))\n'
                           '    return false;\n  attachStore();')
    text = checked_replace(text, '  if (!direct || !overlay.readOnly || native_data_persist_state != 6) return false;',
                           '  if (!direct || overlay.readOnly != (storeMode == 1) ||\n'
                           '      native_data_persist_state != (storeMode == 1 ? 6 : 2)) return false;')
    text = checked_replace(text, 'mode == 1, overlayBits, discardRequested()', 'true, overlayBits')
    text = checked_replace(text, '          direct = true;\n          native_data_persist_state = mode == 1 ? 6 : 2;',
                           '          direct = true;\n'
                           '          // Only a fully checked existing overlay can become writable.\n'
                           '          overlay.readOnly = mode == 1;\n'
                           '          native_data_persist_state = mode == 1 ? 6 : 2;')
    text = checked_replace(text, '    *value = isBig && &native_ufs_store_mode && native_ufs_store_mode() == 1;',
                           '    *value = native_ufs_store_mode() != 2;')
    return checked_replace(text, '''  IOReturn doSynchronizeCache() override {
    if (!online) return kIOReturnNotReady;
    // Every changed page is on the medium, with its bitmap bit, before its write completed (PersistOverlay.h): nothing to flush.
    return kIOReturnSuccess;
  }''', '''  IOReturn doSynchronizeCache() override {
    if (!gate) return kIOReturnNotReady;
    // The UFS lock covers one FUA command. The media gate covers both the
    // page and bitmap writes, the entire request and its final error state.
    IOLockLock(gate);
    IOReturn status = kIOReturnNotReady;
    if (online) {
      status = kIOReturnSuccess;
      if (native_ufs_store_mode() == 2 && (directFailed || !native_ufs_store_sync()))
        status = kIOReturnIOError;
    }
    IOLockUnlock(gate);
    return status;
  }''')


def populated_migration_driver(text, receipt, directory):
    metadata = json.loads(receipt.read_text())
    records = (receipt.parent / 'migration-pages.bin').read_bytes()
    if (not records or len(records) != metadata['packed_bytes'] or
            len(records) != metadata['pages'] * 4132 or
            hashlib.sha256(records).hexdigest() != metadata['packed_sha256']):
        raise ValueError('Populated migration records disagree with the replay receipt')
    (directory / 'ZornMigrationRecords.inc').write_text(''.join(
        ','.join(str(b) for b in records[i:i+32]) + ',\n' for i in range(0, len(records), 32)))
    for name in ('ZornMigrationDataOverlay26.h', 'ZornPopulatedMigrationMedia26.inc'):
        shutil.copyfile(HERE / name, directory / name)
    text = checked_replace(text, '#include "DirectDisk.h"',
                           '#include "DirectDisk.h"\n#include "ZornMigrationDataOverlay26.h"')
    text = checked_replace(text, '  void persistFailed()', """  bool migrationBase(uint32_t, uint8_t *);
  uint8_t *allocateMigrationPage();
  bool importMigrationPages();
  uint64_t migrationIO(IOMemoryDescriptor *, bool, uint64_t, uint64_t, bool &);
  void persistFailed()""")
    text = checked_replace(text, '  if (storeMode != 1 && storeMode != 2)', '  if (storeMode != 2)')
    text = checked_replace(text, 'overlay.readOnly = mode == 1;', 'overlay.readOnly = true;')
    text = checked_replace(text, 'overlay.readOnly != (storeMode == 1)', '!overlay.readOnly')
    text = checked_replace(text, '  memcpy(native_ram_block_seed_sha256',
                           '  if (!importMigrationPages()) return false;\n  memcpy(native_ram_block_seed_sha256')
    begin = text.index('  if (direct && overlay.readOnly && buffer->getDirection()')
    end = text.index('  IOReturn status = actual == bytes', begin)
    text = text[:begin] + """  const bool write = buffer->getDirection() == kIODirectionOut;
  bool noMemory = false;
  uint64_t actual = migrationIO(buffer, write, block * 512, bytes, noMemory);
  if (write) __atomic_fetch_add(&native_ram_block_writes, 1, __ATOMIC_RELAXED);
  else __atomic_fetch_add(&native_ram_block_reads, 1, __ATOMIC_RELAXED);
  native_ram_block_resident_bytes = big.resident + sparse.resident;
""" + text[end:]
    return text + '\n#include "ZornPopulatedMigrationMedia26.inc"\n'


def modify_isolated_ramblock(text):
    text = checked_replace(text, '#include "ZornRetainedPackedSeed26.inc"',
        '#include "ZornRetainedPackedSeed26.inc"\n'
        f'#include "{HERE / "ZornIsolatedDataSelection26.inc"}"')
    text = checked_replace(text, '  // This K80 candidate exposes only the explicitly selected retained view.\n'
        '  if (!&native_ufs_store_mode || native_ufs_store_mode() != 1) return false;',
        '''  zorn26_isolated_data_advance(ZornIsolatedDataStage::StartEntered);
  if (!zorn26_isolated_data_selected()) return false;
  zorn26_isolated_data_advance(ZornIsolatedDataStage::ModeSelected);''')
    for anchor, stage in (
        ('  if (!IOBlockStorageDevice::start(provider)) return false;', 'ProviderStarted'),
        ('  if (!map) return false;\n  // This build carries the pinned DBRDISK1 seed in the kernel.', 'MemoryMapFound'),
        ('  if (loaderSeed) return false;', 'ExclusiveSeed'),
        ('  __atomic_store_n(&native_ram_block_ready, 1, __ATOMIC_RELEASE);', 'Ready'),
    ):
        statement, separator, comment = anchor.partition('\n')
        text = checked_replace(text, anchor,
            statement + f'\n  zorn26_isolated_data_advance(ZornIsolatedDataStage::{stage});' + separator + comment)
    start = text.index('  uint64_t nonzero = 0;', text.index('bool NativeRamBlock::start('))
    end = text.index('  memcpy(native_ram_block_seed_sha256,seedHash,32);', start)
    text = text[:start] + '''  if (!ramPackedLayout(seed, bytes, &logical) || logical != (UINT64_C(4) << 30) ||
      !(gate = IOLockAlloc()))
    return false;
  zorn26_isolated_data_advance(ZornIsolatedDataStage::SeedLayoutChecked);
  sparse.bytes = logical;
  sparse.pages = static_cast<uint8_t **>(IOMallocZero((logical / 4096) * sizeof(uint8_t *)));
  ZornMigrationPageAllocator allocator{sparse};
  if (!sparse.pages) return false;
  zorn26_isolated_data_advance(ZornIsolatedDataStage::PageTableAllocated);
  if (!ramSparseImport(sparse, seed, bytes, allocator)) return false;
  zorn26_isolated_data_advance(ZornIsolatedDataStage::SeedImported);
  capacity = logical / 512;
  if (!zorn26_isolated_seed_identity(sparse, seedHash) ||
      memcmp(seedHash, zornIsolatedSeedIdentity, sizeof(seedHash)))
    return false;
  zorn26_isolated_data_advance(ZornIsolatedDataStage::SeedHashed);

''' + text[end:]
    start = text.index('  // Called once, before the Data volume is mounted')
    end = text.index('  bool available() const', start)
    text = text[:start] + text[end:]
    text = checked_replace(text, '      ram->attachStore();\n', '')
    text = checked_replace(text, '    *value = isBig && &native_ufs_store_mode && native_ufs_store_mode() == 1;',
                           '    *value = false;')
    start = text.index('  if (direct && overlay.readOnly', text.index('IOReturn NativeRamBlock::doAsyncReadWrite('))
    end = text.index('  IOReturn status = actual == bytes', start)
    text = text[:start] + '''  struct Operations : ZornMigrationPageAllocator {
    IOMemoryDescriptor *buffer;
    uint64_t read(uint64_t at, void *p, uint64_t n) { return buffer->readBytes(at, p, n); }
    uint64_t copy(uint64_t at, const void *p, uint64_t n) { return buffer->writeBytes(at, p, n); }
  } ops{{sparse}, buffer};
  const bool write = buffer->getDirection() == kIODirectionOut;
  bool noMemory = false;
  const uint64_t actual = ramSparseIO(sparse, write, block * 512, bytes, ops, noMemory);
  if (write) __atomic_fetch_add(&native_ram_block_writes, 1, __ATOMIC_RELAXED);
  else __atomic_fetch_add(&native_ram_block_reads, 1, __ATOMIC_RELAXED);
  native_ram_block_resident_bytes = sparse.resident;
''' + text[end:]
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--read-only-review', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--seed', type=Path, help='separately generated 4 GiB DBRDISK1 input')
    parser.add_argument('--apfs-retained-seed-report', type=Path,
                        help='bind the writable Data provider to this retained APFS seed and volume UUID')
    parser.add_argument('--apfs-reader-release', type=Path,
                        help='native-inputs.json for the selected 23G90 source build')
    mount = parser.add_mutually_exclusive_group()
    mount.add_argument('--persistent-mount', action='store_true',
                       help='publish the admitted whole disk during BSD startup for PID 1')
    mount.add_argument('--isolated-migration', action='store_true',
                       help='publish a sparse HFSX Data disk without UFS backing')
    parser.add_argument('--root-overlay', type=Path,
                        help='verified complete root overlay for the new PID 1')
    parser.add_argument('--verify-root-reads', action='store_true',
                        help='embed the exact effective root hash table and verify read groups')
    parser.add_argument('--root-read-policy', type=Path,
                        help='bind a pinned VerifiedRoot signature and trust anchor to the verified read table')
    parser.add_argument('--signed-native-root', action='store_true',
                        help='select the signed HFS root without the ramdisk boot-task mode')
    parser.add_argument('--stock-watchdog-policy', type=Path,
                        help='exact retained-Data watchdogd override for a guarded normal-root diagnostic')
    parser.add_argument('--retire-empty-persona-template', type=Path,
                        help='preserve the exact empty houji seed under an exclusive backup before native tasks')
    parser.add_argument('--prepare-session-directories', action='store_true',
                        help='prepare the missing empty UniXNU session directories before native launchd')
    parser.add_argument('--builtin-root-args', action='store_true',
                        help='reuse official bootarg fallback for the three existing K80 root flags')
    parser.add_argument('--boot-tag', help='fresh 128-bit identity for a packaged candidate')
    parser.add_argument('--trace-migration-vfs', action='store_true',
                        help='record first copy, clone or rename failure for each isolated stock bundle')
    parser.add_argument('--trace-stock-app-opens', action='store_true',
                        help='record successful native lsd and installd opens against the verified stock App root')
    parser.add_argument('--session-read-witness', type=Path,
                        help='observe a stock preference read against the previously recovered digest')
    parser.add_argument('--trace-stock-app-signatures', action='store_true',
                        help='record original signatures and platform results from the native lsd fcntl path')
    parser.add_argument('--trace-stock-persona', action='store_true',
                        help='record original usermanagerd persona syscall outcomes')
    parser.add_argument('--trace-stock-keystore', action='store_true',
                        help='record publication and unsupported results for native keybag service callers')
    parser.add_argument('--trace-stock-persona-bootstrap', action='store_true',
                        help='record the reaped stock initializer status and allocated kernel persona types')
    parser.add_argument('--k80-qtb-provider', action='store_true',
                        help='Use the K80 SMMU-owned QTB name and resource dispatch')
    parser.add_argument('--k80-platform-uuid', type=UUID,
                        help='publish a fixed local version 4 UUID before PID 1 in the isolated trial')
    parser.add_argument('--trace-stock-session-statfs', action='store_true',
                        help='record bounded usermanagerd filesystem query outcomes in CDC')
    parser.add_argument('--trace-native-boot-output', action='store_true',
                        help='sample original usermanagerd/keybagd stdout/stderr in two independent CDC slots')
    parser.add_argument('--trace-wallpaper-output', action='store_true',
                        help='forward SpringBoard, PosterBoard, and wallpaper extension stderr to CDC WIFILOG')
    parser.add_argument('--trace-native-fs-control', action='store_true',
                        help='record original usermanagerd/keybagd fsctl outcomes instead of stdout')
    parser.add_argument('--startup-dim10', action='store_true',
                        help='lower measured K80 boot DBV to 10 percent (15..64 raw), before root registration')
    timing = parser.add_mutually_exclusive_group()
    timing.add_argument('--persistent-start-delay-ms', type=int, default=0,
                        help='test whether delaying PID 1 before the Data mount restores application Metal')
    timing.add_argument('--persistent-start-gpu-ready-ms', type=int, default=0,
                        help='wait before the Data mount for the GPU worker to report GMU readiness')
    parser.add_argument('--populated-migration-overlay', type=Path, metavar='REPLAY_JSON',
                        help='use retained Data as read-only backing for a volatile migration trial')
    parser.add_argument('--trace-populated-migration', action='store_true',
                        help='record native migration inbox, plug-in and bundle file operations over CDC')
    parser.add_argument('--trace-migration-catalog', action='store_true',
                        help='observe 23G90 migrator opens and volatile Data consumption over CDC')
    parser.add_argument('--trace-session-mount-list', action='store_true',
                        help='observe native usermanagerd mount enumeration around its first empty-path statfs64')
    parser.add_argument('--native-stock-staging', action='store_true',
                        help='use the official vnode copy backend before native launchd')
    parser.add_argument('--native-staging-pair', action='store_true',
                        help='stage only Calculator and Weather in a volatile retained-Data control')
    parser.add_argument('--sample-populated-registration', action='store_true',
                        help='accept bounded reports from the matching mobile LaunchServices observer')
    parser.add_argument('--hfs-nopersona-system-proxy', action='store_true',
                        help='treat pathless PERSONA_SYSTEM_PROXY spawns like missing persona on HFSX Data so lsd uses NOPERSONA')
    parser.add_argument('--hfs-hide-app-placeholders', action='store_true',
                        help='hide /System/Library/AppPlaceholders on HFSX Data so lsd/installd register full /Applications stock apps')
    parser.add_argument('--ui-swipe', action='store_true',
                        help='schedule a one-shot synthetic swipe-up via ZornTouchEventService26 after boot')
    parser.add_argument('--zorn-buttons', action='store_true',
                        help='enable K80 physical Power/Vol+/Vol- buttons driver via SPMI PMIC arbiter + IOHIDEventService')
    parser.add_argument('--zorn-wifi', action='store_true',
                        help='enable K80 SM8650 WCN7850 (Kiwi) PCIe0 Wi-Fi bring-up')
    parser.add_argument('--zorn-upstream-turnip', action='store_true',
                        help='union-mount updated upstream libvulkan_freedreno.dylib over NativeAdrenoMetal.bundle')
    parser.add_argument('--zorn-upstream-metal', action='store_true',
                        help='union-mount full upstream NativeAdrenoMetal.bundle over NativeAdrenoMetal.bundle via ramfs')
    parser.add_argument('--zorn-poster-init', action='store_true',
                        help='inject signed libzornposter26.dylib into PosterBoard to trigger initial lock-screen poster creation')
    parser.add_argument('--zorn-iris', action='store_true',
                        help='enable K80 SM8650 QcomIris VPU33 hardware video decoder and AppleVideoToolboxParavirtualizationDriver')
    parser.add_argument('--zorn-audio', action='store_true',
                        help='enable K80 SM8650 read-only Smart PA GENI I2C and ADSP/AudioReach SPF probe')
    parser.add_argument('--zorn-diag', action='store_true',
                        help='enable periodic SYSDBG/GPUDBG/POOLDBG and DMESG streaming over WIFILOG')
    parser.add_argument('--zorn-perf-dvfs', action='store_true',
                        help='enable K80 SM8650 dynamic CPU EPSS + GPU HFI DCVS, coherent FB acquire skip, 6-thread scaling, and FPSDBG/DVFSDBG telemetry')
    args = parser.parse_args()
    if args.zorn_upstream_turnip and args.zorn_upstream_metal:
        parser.error('--zorn-upstream-turnip and --zorn-upstream-metal are mutually exclusive')
    if args.zorn_poster_init and not args.zorn_upstream_metal:
        parser.error('--zorn-poster-init requires --zorn-upstream-metal')
    for name, value in vars(args).items():
        if isinstance(value, Path):
            setattr(args, name, value.resolve())
    if args.trace_migration_catalog and not args.trace_populated_migration:
        parser.error('Migration catalog observation requires populated migration file notifications')
    if args.trace_session_mount_list and not (args.trace_migration_catalog and args.trace_stock_session_statfs):
        parser.error('The mount list observation requires the catalog CDC lane and native statfs trace')
    if args.sample_populated_registration and not args.trace_populated_migration:
        parser.error('populated registration sampling requires the populated migration file trace')
    if args.trace_populated_migration and not (args.populated_migration_overlay and args.trace_stock_app_opens):
        parser.error('populated migration tracing requires the populated control and stock app CDC')
    if args.populated_migration_overlay and not (args.persistent_mount and args.boot_tag and args.root_overlay):
        parser.error('populated migration requires persistent media selection, root overlay and fresh identity')
    if args.k80_platform_uuid and (not args.isolated_migration or args.k80_platform_uuid.version != 4):
        parser.error('--k80-platform-uuid requires --isolated-migration and a version 4 UUID')
    if args.verify_root_reads and not (args.root_overlay and args.boot_tag):
        parser.error('--verify-root-reads requires a verified overlay and a fresh boot identity')
    if args.root_read_policy and not args.verify_root_reads:
        parser.error('--root-read-policy requires --verify-root-reads')
    if args.signed_native_root and not (args.root_read_policy and args.persistent_mount):
        parser.error('--signed-native-root requires a signed read policy and persistent Data')
    if args.stock_watchdog_policy and not (args.signed_native_root and args.boot_tag):
        parser.error('--stock-watchdog-policy requires signed native root and a fresh boot identity')
    if args.retire_empty_persona_template and not (args.signed_native_root and args.boot_tag):
        parser.error('--retire-empty-persona-template requires signed native root and a fresh identity')
    if args.prepare_session_directories and (not (args.signed_native_root and args.boot_tag)
                                             or args.retire_empty_persona_template):
        parser.error('Session directories require normal signed retained Data without template retirement')
    if args.builtin_root_args and not (args.signed_native_root and args.boot_tag):
        parser.error('--builtin-root-args requires signed native root and a fresh boot identity')
    if args.trace_migration_vfs and not args.isolated_migration:
        parser.error('--trace-migration-vfs requires --isolated-migration')
    if args.trace_stock_app_opens and not (args.persistent_mount and args.root_overlay):
        parser.error('--trace-stock-app-opens requires the reviewed persistent Data root')
    if args.session_read_witness and not (args.trace_stock_app_opens and args.seed and args.boot_tag):
        parser.error('Session read comparison requires retained Data, stock-open instrumentation and a fresh boot identity')
    if args.trace_stock_app_signatures and not args.trace_stock_app_opens:
        parser.error('--trace-stock-app-signatures requires --trace-stock-app-opens')
    if args.trace_stock_persona and not args.trace_stock_app_opens:
        parser.error('--trace-stock-persona requires --trace-stock-app-opens')
    if args.trace_stock_keystore and not args.trace_stock_persona:
        parser.error('--trace-stock-keystore requires --trace-stock-persona')
    if args.trace_stock_session_statfs and not (args.trace_stock_keystore and args.boot_tag):
        parser.error('--trace-stock-session-statfs requires --trace-stock-keystore and a fresh boot identity')
    if args.trace_stock_persona_bootstrap and not args.trace_stock_session_statfs:
        parser.error('--trace-stock-persona-bootstrap requires --trace-stock-session-statfs')
    native_observation = args.trace_native_boot_output or args.trace_native_fs_control
    if args.trace_native_boot_output and args.trace_native_fs_control:
        parser.error('The two observers share reserved CDC slots; select exactly one')
    if native_observation and not (args.trace_stock_persona_bootstrap and args.signed_native_root):
        parser.error('Native boot output requires the signed root and bootstrap trace')
    if args.startup_dim10 and not (args.isolated_migration or args.prepare_session_directories):
        parser.error('Startup dim10 requires the original output receipt and the recovery-ready startup gate')
    start_wait = args.persistent_start_delay_ms or args.persistent_start_gpu_ready_ms
    if (not 0 <= args.persistent_start_delay_ms <= 10000
            or not 0 <= args.persistent_start_gpu_ready_ms <= 15000
            or (start_wait and not args.persistent_mount)):
        parser.error('Persistent Data is required; the fixed delay limit is 10000 ms and the GMU wait limit is 15000 ms')
    if args.boot_tag and not re.fullmatch('[0-9a-f]{32}', args.boot_tag):
        parser.error('--boot-tag must be 32 lowercase hex digits')
    if args.native_stock_staging and not (args.persistent_mount and args.root_overlay):
        parser.error('--native-stock-staging requires a persistent Data mount and root overlay')
    if args.native_staging_pair and not (args.native_stock_staging and args.populated_migration_overlay):
        parser.error('--native-staging-pair requires native copying and a read-only retained Data backing')
    early_media = args.persistent_mount or args.isolated_migration
    if args.apfs_retained_seed_report and (not args.signed_native_root or not args.persistent_mount
                                           or args.populated_migration_overlay):
        parser.error('Retained APFS requires the signed native root and persistent write-through mode')
    if args.apfs_reader_release and not args.apfs_retained_seed_report:
        parser.error('--apfs-reader-release requires a retained APFS Data build')
    if args.root_overlay and not early_media:
        parser.error('--root-overlay requires a Data mount mode')
    if early_media and not args.seed:
        parser.error('Data mount modes require an exact 4 GiB seed')
    if args.apfs_retained_seed_report:
        overlay = BUILD['read_json'](args.root_overlay)
        composition = overlay['composition']
        path = Path(composition['path'])
        if BUILD['file_pin'](path)['sha256'] != composition['sha256']:
            raise ValueError('APFS root composition changed')
        root = BUILD['read_json'](path)
        init_record = root.get('retained_apfs_init')
        if not init_record or BUILD['file_pin'](Path(init_record['path'])) != init_record:
            raise ValueError('Retained APFS requires its matching board PID 1')
        init = BUILD['read_json'](Path(init_record['path']))
        if (not init.get('retained_apfs') or root['init'] != init['init'] or
                not root['filesystem_verified'] or root['candidate'] != overlay['candidate']):
            raise ValueError('APFS PID 1 was not verified on this root')
    if args.isolated_migration:
        if not args.root_overlay or not args.boot_tag:
            parser.error('--isolated-migration requires the isolated root overlay and a fresh identity')
        overlay = BUILD['read_json'](args.root_overlay)
        composition = overlay['composition']
        composition_path = Path(composition['path'])
        if (BUILD['file_pin'](composition_path)['sha256'] != composition['sha256']
                or not BUILD['read_json'](composition_path).get('isolated_migration')):
            raise ValueError('Isolated migration kernel requires the exact isolated PID 1 and root')
    device_record = BUILD['read_json'](args.read_only_review)
    package_path = Path(device_record['package']['path'])
    if BUILD['file_pin'](package_path)['sha256'] != device_record['package']['sha256']:
        raise ValueError('Reviewed v583 package receipt changed')
    package = BUILD['read_json'](package_path)
    if not (device_record['ramblock_ready'] and package['deferred_personalities'] and package['embedded_seed']):
        raise ValueError('Expected the verified v583 embedded and deferred candidate')
    trial = package_path.parent
    link_record = BUILD['read_json'](trial / 'link-receipt.json')
    link_path = trial / 'link.command.json'
    if BUILD['file_pin'](link_path) != link_record['link']:
        raise ValueError('Archived link command changed')

    output = args.output.resolve()
    output.mkdir(parents=True)
    source = output / 'source'
    shutil.copytree(trial / 'source/ramblock', source / 'ramblock')
    session_read = None
    if args.session_read_witness:
        witness = BUILD['read_json'](args.session_read_witness)
        if (BUILD['file_pin'](Path(witness['snapshot']['path'])) != witness['snapshot']
                or witness['initial_seed'] != BUILD['file_pin'](args.seed)['sha256']):
            raise ValueError('Session witness differs from the prior snapshot or installation seed')
        make = HERE / 'prepare-session-read.py'
        generated = source / 'ZornSessionReadInput26.h'
        generated.write_text(runpy.run_path(str(make))['header'](witness))
        if BUILD['file_pin'](generated)['sha256'] != witness['header_sha256']:
            raise ValueError('Session read expectation changed')
        probe = source / 'ZornSessionRead26.inc'
        shutil.copyfile(HERE / probe.name, probe)
        session_read = {key: BUILD['file_pin'](path) for key, path in
                        (('witness', args.session_read_witness), ('header', generated), ('probe', probe), ('preparer', make))}
    watchdog_policy = None
    if args.stock_watchdog_policy:
        policy = BUILD['read_json'](args.stock_watchdog_policy)
        prepare_policy = runpy.run_path(str(HERE / 'prepare-watchdog-policy.py'))
        snapshot = policy['snapshot']
        if BUILD['file_pin'](Path(snapshot['path']))['sha256'] != snapshot['sha256']:
            raise ValueError('Watchdog policy retained-Data proof changed')
        generated_policy = source / 'ZornStockWatchdogPolicyInput26.h'
        generated_policy.write_text(prepare_policy['header'](policy))
        policy_source = source / 'ZornStockWatchdogPolicy26.inc'
        shutil.copyfile(HERE / policy_source.name, policy_source)
        watchdog_policy = dict(input=BUILD['file_pin'](args.stock_watchdog_policy),
                               source=BUILD['file_pin'](policy_source), generated=BUILD['file_pin'](generated_policy))
    persona_template = None
    if args.retire_empty_persona_template:
        policy = BUILD['read_json'](args.retire_empty_persona_template)
        prepare_template = runpy.run_path(str(HERE / 'prepare-persona-template.py'))
        for role in ('snapshot', 'reference_source'):
            member = policy[role]
            if BUILD['file_pin'](Path(member['path']))['sha256'] != member['sha256']:
                raise ValueError('Persona template ' + role + ' changed')
        if (not args.root_overlay or BUILD['file_pin'](args.root_overlay)['sha256'] !=
                policy['root_overlay_sha256'] or policy['root_overlay_sha256'] !=
                prepare_template['ROOT_OVERLAY_SHA256']):
            raise ValueError('Persona retirement requires the pinned root without an earlier initializer')
        generated_template = source / 'ZornStockPersonaTemplateInput26.h'
        generated_template.write_text(prepare_template['header'](policy))
        template_source = source / 'ZornStockPersonaTemplate26.inc'
        shutil.copyfile(HERE / template_source.name, template_source)
        persona_template = dict(input=BUILD['file_pin'](args.retire_empty_persona_template),
                                source=BUILD['file_pin'](template_source), generated=BUILD['file_pin'](generated_template),
                                preparer=BUILD['file_pin'](HERE / 'prepare-persona-template.py'))
    session_directories = None
    if args.prepare_session_directories:
        reference = BUILD['REPO'].parent / 'UniXNU/scripts/prepare-offline-data.py'
        origin = HERE / 'session-directories.json'
        if BUILD['file_pin'](reference)['sha256'] != BUILD['read_json'](origin)['sha256']:
            raise ValueError('The official empty session directory source changed')
        directory_source = source / 'ZornSessionDirectories26.inc'
        shutil.copyfile(HERE / directory_source.name, directory_source)
        reference_copy = source / 'unixnu-prepare-offline-data.py'
        shutil.copyfile(reference, reference_copy)
        session_directories = dict(source=BUILD['file_pin'](directory_source),
            origin=BUILD['file_pin'](origin), reference=BUILD['file_pin'](reference_copy))
    root_table = root_table_object = None
    root_policy = None
    root_policy_objects = []
    if args.verify_root_reads:
        table, table_digest = runpy.run_path(str(HERE / 'build-root-read-table.py'))['generate'](
            args.root_overlay, source)
        root_table = BUILD['file_pin'](table)
        if root_table['sha256'] != table_digest:
            raise ValueError('Generated root read table changed')
        root_table_object = output / 'ZornVerifiedRootTable26.o'
        command = ['xcrun', '--sdk', 'iphoneos', 'clang', '-target', 'arm64e-apple-ios26.0',
                   '-mkernel', '-c', str(source / 'ZornVerifiedRootTable26.c'), '-o', str(root_table_object)]
        BUILD['write_json'](output / 'ZornVerifiedRootTable26.command.json', dict(arguments=command, cwd=str(output)))
        RELEASE['checked'](command, cwd=output, log=output / 'ZornVerifiedRootTable26.log')
    identity_dir = source / 'record-identity'
    old_tag = link_record['boot_tag']
    if args.boot_tag:
        if args.boot_tag[:12] in (old_tag[:12], link_record['previous_boot_tag'][:12]):
            raise ValueError('Expected a fresh USB identity')
        identity_dir.mkdir()
        for filename in IDENTITIES:
            original = (trial / 'source/record-identity' / filename).read_text()
            updated = checked_replace(original, TRIAL['identity_wire'](old_tag),
                                      TRIAL['identity_wire'](args.boot_tag))
            (identity_dir / filename).write_text(updated)
    driver = source / 'ramblock/NativeRamBlock.cpp'
    driver_source = (modify_isolated_ramblock if args.isolated_migration else modify_ramblock)(driver.read_text())
    if args.populated_migration_overlay:
        driver_source = populated_migration_driver(driver_source, args.populated_migration_overlay, driver.parent)
    migration_fileops = HERE / 'ZornStockMigrationFileop26.inc'
    catalog_inputs = []
    if args.trace_migration_catalog:
        catalog = driver.parent / 'ZornMigrationCatalog26.h'
        shutil.copyfile(HERE / catalog.name, catalog)
        migration_fileops = driver.parent / migration_fileops.name
        shutil.copyfile(HERE / migration_fileops.name, migration_fileops)
        catalog_inputs = [BUILD['file_pin'](f) for f in
                          (catalog, migration_fileops, driver.parent / 'ZornPopulatedMigrationMedia26.inc')]
        driver_source = '#define ZORN_MIGRATION_CATALOG26 1\n' + driver_source
    if early_media:
        driver_source = checked_replace(driver_source, '#include <IOKit/IOBSD.h>',
            '#include <IOKit/IOBSD.h>\n#include <IOKit/storage/IOMedia.h>\n#include <sys/sysctl.h>')
        if args.isolated_migration:
            driver_source += '\n#define ZORN_ISOLATED_MIGRATION_DATA 1\n'
        if args.apfs_retained_seed_report:
            driver_source += '\n#define ZORN_RETAINED_APFS_DATA 1\n'
        if start_wait:
            wait_kind = 'GPU_READY' if args.persistent_start_gpu_ready_ms else 'DELAY'
            driver_source += ('\n#include <sys/proc.h>\n'
                              f'#define ZORN_PERSISTENT_START_{wait_kind}_MS {start_wait}\n')
        driver_source += f'\n#include "{HERE / "ZornPersistentDataMedia26.inc"}"\n'
        if args.isolated_migration:
            driver_source += f'\n#include "{HERE / "ZornStockMigrationReport26.inc"}"\n'
        if args.trace_populated_migration:
            driver_source += ('\n#include <sys/kauth.h>\n#include <sys/proc.h>\n'
                              '#define ZORN_POPULATED_MIGRATION_CONTROL 1\n')
        if args.sample_populated_registration:
            driver_source += f'\n#include "{HERE / "ZornStockMigrationReport26.inc"}"\n'
        if args.isolated_migration or args.trace_populated_migration:
            driver_source += f'\n#include "{migration_fileops}"\n'
    driver.write_text(driver_source)
    owner = source / 'ZornUfsOwner26.cpp'
    owner_source = (trial / 'source' / owner.name).read_text()
    if early_media:
        start_data = 'zorn26_install_retained_personalities'
        if args.apfs_retained_seed_report:
            startup = source / 'ZornApfsDataStart26.inc'
            shutil.copyfile(HERE / startup.name, startup)
            declaration = 'extern "C" unsigned zorn26_install_retained_personalities();'
            owner_source = checked_replace(owner_source, declaration, declaration + '\n#include "ZornApfsDataStart26.inc"')
            start_data = 'zorn26_start_apfs_data_media'
        selection = ('!zorn26_isolated_data_selected()' if args.isolated_migration
                     else 'native_ufs_store_mode() != 2')
        owner_source = checked_replace(owner_source, 'static unsigned retainedCatalogueStage;',
            f'''static unsigned retainedCatalogueStage;

extern "C" void zorn26_start_persistent_data_media()
{{
    if ({selection})
        return;
    const auto stage = {start_data}();
    __atomic_store_n(&retainedCatalogueStage, stage, __ATOMIC_RELEASE);
}}
''')
    else:
        owner_source = checked_replace(owner_source, '    if (native_ufs_store_mode() == 1) {',
                                       '    if (native_ufs_store_mode()) {')
    if args.boot_tag:
        owner_source = TRIAL['replace'](owner_source, old_tag, args.boot_tag, 2)
    if args.isolated_migration:
        if args.k80_platform_uuid:
            owner_source = checked_replace(owner_source, 'static unsigned retainedCatalogueStage;',
                'extern "C" bool zorn26_platform_uuid_published();\n'
                'extern "C" void zorn26_publish_platform_uuid();\nstatic unsigned retainedCatalogueStage;')
        owner_source = checked_replace(owner_source,
            'extern "C" unsigned zorn26_cdc_interval262(void *context){',
            'extern "C" bool zorn26_isolated_data_selected();\n'
            'extern "C" unsigned zorn26_cdc_interval262(void *context){')
        owner_source = checked_replace(owner_source,
            'static unsigned retainedCatalogueStage;',
            'extern "C" unsigned zorn26_initial_app_staging();\n'
            'extern "C" unsigned zorn26_stock_migration_sample();\nextern "C" unsigned zorn26_migration_text(unsigned, char *, unsigned *, unsigned *, unsigned *);\n'
            'extern "C" unsigned zorn26_stock_migration_path_mask();\n'
            'extern "C" unsigned zorn26_migration_exit_status(unsigned);\n'
            'extern "C" unsigned zorn26_stock_migration_fileops();\n'
            'extern "C" void zorn26_start_stock_migration_fileops();\n'
            'extern "C" unsigned zorn26_isolated_data_stage();\nstatic unsigned retainedCatalogueStage;')
        owner_source = checked_replace(owner_source,
            '    if (!zorn26_isolated_data_selected())\n        return;\n    const auto stage',
            '    if (!zorn26_isolated_data_selected())\n        return;\n'
            '    zorn26_start_stock_migration_fileops();\n    const auto stage')
        if args.k80_platform_uuid:
            owner_source = checked_replace(owner_source, '    zorn26_start_stock_migration_fileops();',
                '    zorn26_start_stock_migration_fileops();\n    zorn26_publish_platform_uuid();')
        owner_source = checked_replace(owner_source, '    char thermal[26];', '''    {
        char ramStage[12];
        const int bytes = snprintf(ramStage, sizeof(ramStage), ",rms=%u", zorn26_isolated_data_stage());
        if (bytes > 0 && unsigned(bytes) < sizeof(ramStage))
            size = ZornQueueAdmission397::append(line, cap, size, ramStage, unsigned(bytes));
    }
    const unsigned migration = zorn26_stock_migration_sample();
    if (migration) {
        char report[16];
        const int bytes = snprintf(report, sizeof(report), ",ma=%08x", migration);
        if (bytes > 0 && unsigned(bytes) < sizeof(report))
            size = ZornQueueAdmission397::append(line, cap, size, report, unsigned(bytes));
    }
    {
        char fileops[64];
        const int bytes = snprintf(fileops, sizeof(fileops), ",mf=%08x,mx=%x,me=%05x/%05x,mb=%08x",
            zorn26_stock_migration_fileops(), zorn26_stock_migration_path_mask(),
            zorn26_migration_exit_status(0), zorn26_migration_exit_status(1), zorn26_initial_app_staging());
        if (bytes > 0 && unsigned(bytes) < sizeof(fileops))
            size = ZornQueueAdmission397::append(line, cap, size, fileops, unsigned(bytes));
    }
    char thermal[26];''')
        if args.k80_platform_uuid:
            owner_source = checked_replace(owner_source, 'zorn26_stock_migration_path_mask(),',
                '(zorn26_stock_migration_path_mask() | (zorn26_platform_uuid_published() ? 0x4000u : 0)),')
        owner_source = checked_replace(owner_source,
            '    if (zornSerialMux265.wire >= 16) return 1;',
            '    if (zornSerialMux265.wire >= 16)\n'
            '        return zorn26_isolated_data_selected() ? 9 : 1;')
        owner_source = checked_replace(owner_source,
            '    if (idle && completed >= 16) return cadencePacket571(line, cap, completed);',
            '''    if (idle && completed >= 16) {
        if (zorn26_isolated_data_selected())
            return zorn_gpu_progress_next201(cookie, line, cap, completed);
        return cadencePacket571(line, cap, completed);
    }''')
    if args.trace_migration_vfs:
        owner_source = checked_replace(owner_source,
            'extern "C" unsigned zorn26_stock_migration_fileops();',
            'extern "C" unsigned zorn26_stock_migration_fileops();\n'
            'extern "C" unsigned zorn26_stock_migration_fs_errors();')
        owner_source = checked_replace(owner_source, '    char thermal[26];', '''    {
        char errors[16];
        const int length = snprintf(errors, sizeof(errors), ",mfe=%08x", zorn26_stock_migration_fs_errors());
        if (length > 0 && unsigned(length) < sizeof(errors))
            size = ZornQueueAdmission397::append(line, cap, size, errors, unsigned(length));
    }
    char thermal[26];''')
    if args.trace_stock_app_opens:
        owner_source = checked_replace(owner_source, 'static unsigned retainedCatalogueStage;',
            'extern "C" unsigned zorn26_stock_app_opens();\n'
            'extern "C" uint32_t num_static_trust_caches;\n'
            'static unsigned retainedCatalogueStage;')
        owner_source = checked_replace(owner_source, '    char thermal[26];', '''    {
        char opens[36];
        const int bytes = snprintf(opens, sizeof(opens), ",saopen=%04x,satc=%u",
            zorn26_stock_app_opens(), __atomic_load_n(&num_static_trust_caches, __ATOMIC_RELAXED));
        if (bytes > 0 && unsigned(bytes) < sizeof(opens))
            size = ZornQueueAdmission397::append(line, cap, size, opens, unsigned(bytes));
    }
    char thermal[26];''')
        owner_source = checked_replace(owner_source,
            '    unsigned used = unsigned(header);\n    unsigned count = 0;\n'
            '    while (cap - used >= 96 && count < 32 && zorn26_cadence_sample570(cursor, sample)) {',
            '''    unsigned used = unsigned(header);
    const int appBytes = snprintf(line + used, cap - used, "K80 SAOPEN %u %04x\\r\\n",
        completed, zorn26_stock_app_opens());
    if (appBytes <= 0 || unsigned(appBytes) >= cap - used) return 0;
    used += unsigned(appBytes);
    unsigned count = 0;
    while (cap - used >= 96 && count < 32 && zorn26_cadence_sample570(cursor, sample)) {''')
    if args.trace_populated_migration:
        owner_source = checked_replace(owner_source, 'static unsigned retainedCatalogueStage;',
            'extern "C" unsigned zorn26_registrar_outcomes();\n'
            'extern "C" void zorn26_start_stock_migration_fileops();\n'
            'extern "C" unsigned zorn26_stock_migration_fileops();\n'
            'extern "C" unsigned zorn26_stock_migration_path_mask();\nstatic unsigned retainedCatalogueStage;')
        hook = '    if (native_ufs_store_mode() != 2)\n        return;\n    const auto stage'
        owner_source = checked_replace(owner_source, hook, hook.replace('    const auto stage',
            '    zorn26_start_stock_migration_fileops();\n    const auto stage'))
        owner_source = checked_replace(owner_source, '    used += unsigned(appBytes);',
            """    const unsigned registration = zorn26_registrar_outcomes();
    const int witness = snprintf(line + used + appBytes, cap - used - appBytes,
        "K80 MIG %u %08x %04x\\r\\nK80 LSREG %u %04x\\r\\nK80 MISTATE %u %02x\\r\\n", completed,
        zorn26_stock_migration_fileops(), zorn26_stock_migration_path_mask(), completed, registration & 0xffff, completed, registration >> 16);
    if (witness <= 0 || unsigned(witness) >= cap - used - appBytes) return 0;
    used += unsigned(witness);
    used += unsigned(appBytes);""")
    if args.trace_migration_catalog:
        owner_source = checked_replace(owner_source, 'static unsigned retainedCatalogueStage;',
            'extern "C" unsigned zorn26_migration_catalog_line(char *, unsigned, unsigned);\n'
            'static unsigned retainedCatalogueStage;')
        hook = '    const int appBytes = snprintf(line + used, cap - used, "K80 SAOPEN'
        owner_source = checked_replace(owner_source, hook,
            '    const unsigned catalogBytes = zorn26_migration_catalog_line(line + used, cap - used, completed);\n'
            '    if (!catalogBytes) return 0;\n    used += catalogBytes;\n' + hook)
    if args.trace_session_mount_list:
        hook = '    const unsigned catalogBytes = zorn26_migration_catalog_line('
        owner_source = checked_replace(owner_source, hook,
            '    const unsigned mountBytes = zorn26_session_mount_list_line(line + used, cap - used, completed);\n'
            '    if (!mountBytes) return 0;\n    used += mountBytes;\n' + hook)
        declaration = 'extern "C" unsigned zorn26_migration_catalog_line(char *, unsigned, unsigned);'
        owner_source = checked_replace(owner_source, declaration,
            declaration + '\nextern "C" unsigned zorn26_session_mount_list_line(char *, unsigned, unsigned);')
    if args.sample_populated_registration:
        owner_source = checked_replace(owner_source, 'extern "C" unsigned zorn26_registrar_outcomes();',
            'extern "C" unsigned zorn26_stock_migration_sample();\nextern "C" unsigned zorn26_migration_text(unsigned, char *, unsigned *, unsigned *, unsigned *);\nextern "C" unsigned zorn26_coordinator_outcomes();\nextern "C" unsigned zorn26_coordinator_file_events();\nextern "C" unsigned zorn26_registrar_outcomes();')
        owner_source = checked_replace(owner_source, '    used += unsigned(witness);',
            """    const unsigned at = used + unsigned(appBytes) + unsigned(witness);
    const int sampleBytes = snprintf(line + at, cap - at, "K80 LSPROBE %u %08x\\r\\nK80 IXLOG2 %u %05x\\r\\n",
        completed, zorn26_stock_migration_sample(), completed, zorn26_coordinator_outcomes() | zorn26_coordinator_file_events());
    if (sampleBytes <= 0 || unsigned(sampleBytes) >= cap - at) return 0;
    used += unsigned(sampleBytes) + unsigned(witness);
    static unsigned migrationCursor;
    char migrationText[512], migrationEncoded[685];
    unsigned migrationTruncated = 0, migrationTotal = 0, migrationDropped = 0;
    const unsigned migrationBytes = zorn26_migration_text(migrationCursor, migrationText,
        &migrationTruncated, &migrationTotal, &migrationDropped);
    if (migrationBytes) {
        zorn26_base64_encode(migrationEncoded, reinterpret_cast<const uint8_t *>(migrationText), migrationBytes);
        const int textBytes = snprintf(line + used + appBytes, cap - used - appBytes,
            "K80 MIGTEXT %u %u %u %u %u %u %s\\r\\n", completed, migrationCursor,
            migrationTotal, migrationDropped, migrationBytes, migrationTruncated, migrationEncoded);
        if (textBytes <= 0 || unsigned(textBytes) >= cap - used - appBytes) return 0;
        used += unsigned(textBytes);
        ++migrationCursor;
    }""")
    if args.native_stock_staging:
        owner_source = checked_replace(owner_source, 'static unsigned retainedCatalogueStage;',
            'extern "C" volatile int native_staged_apps_stage, native_staged_apps_files, native_staged_apps_mib;\n'
            'extern "C" volatile int native_staged_apps_failed, native_staged_apps_error;\nstatic unsigned retainedCatalogueStage;')
        owner_source = checked_replace(owner_source, '    char thermal[26];', '''
    {
        char staging[96];
        const int bytes = snprintf(staging, sizeof(staging), ",nstg=%d/%d/%d/%d/%d",
            native_staged_apps_stage, native_staged_apps_files, native_staged_apps_mib,
            native_staged_apps_failed, native_staged_apps_error);
        if (bytes > 0 && unsigned(bytes) < sizeof(staging))
            size = ZornQueueAdmission397::append(line, cap, size, staging, unsigned(bytes));
    }
    char thermal[26];''')
        header = 'static unsigned cadencePacket571(char *line, unsigned cap, unsigned completed)\n{'
        owner_source = checked_replace(owner_source, header, header + '''
    // The USB consumer can finish its early packets before PID 1 finishes copying.
    // A terminal report must also work when there are no display cadence samples.
    static bool stagingReported = false;
    const int stage = __atomic_load_n(&native_staged_apps_stage, __ATOMIC_ACQUIRE);
    if (!stagingReported && (stage == -1 || stage == 2 || stage == 3)) {
        const int bytes = snprintf(line, cap, "K80 NSTG26 %u %d/%d/%d/%d/%d\\r\\n", completed,
            stage, native_staged_apps_files, native_staged_apps_mib,
            native_staged_apps_failed, native_staged_apps_error);
        if (bytes > 0 && unsigned(bytes) < cap) {
            stagingReported = true;
            return unsigned(bytes);
        }
    }
''')
    if args.native_stock_staging and args.prepare_session_directories:
        anchor = 'static unsigned retainedCatalogueStage;'
        owner_source = checked_replace(owner_source, anchor,
            'extern "C" int zorn26_session_dir_index, zorn26_session_dir_errno, zorn26_launchd_activation_errno;\n' + anchor)
        anchor = '        const int bytes = snprintf(line, cap, "K80 NSTG26'
        owner_source = checked_replace(owner_source, anchor, '''        // Reuse the staging transfer, including when there are no cadence samples.
        static uint64_t firstTerminalUs;
        const uint64_t now = zornTsensTimeUS441();
        if (!firstTerminalUs) firstTerminalUs = now;
        const int activation = __atomic_load_n(&zorn26_launchd_activation_errno, __ATOMIC_ACQUIRE);
        if (activation < 0 && stage > 0 && now && now >= firstTerminalUs && now - firstTerminalUs < 2000000)
            return ZORN_CDC_PENDING270;
''' + anchor)
        anchor = '            stagingReported = true;\n            return unsigned(bytes);'
        owner_source = checked_replace(owner_source, anchor, '''            const int result = __atomic_load_n(&zorn26_session_dir_errno, __ATOMIC_ACQUIRE);
            const int index = __atomic_load_n(&zorn26_session_dir_index, __ATOMIC_ACQUIRE);
            const int extra = snprintf(line + bytes, cap - unsigned(bytes), "K80 SDIR26 %u %d/%d/%d\\r\\n",
                completed, index, result, activation);
            if (extra <= 0 || unsigned(extra) >= cap - unsigned(bytes)) return 0;
            stagingReported = true;
            return unsigned(bytes + extra);''')
    if args.trace_stock_app_signatures:
        owner_source = checked_replace(owner_source, 'static unsigned retainedCatalogueStage;',
            'extern "C" unsigned zorn26_stock_signature_results();\nstatic unsigned retainedCatalogueStage;')
        owner_source = checked_replace(owner_source, '    char thermal[26];', '''    {
        char signatures[17];
        const int bytes = snprintf(signatures, sizeof(signatures), ",sasc=%06x", zorn26_stock_signature_results());
        if (bytes > 0 && unsigned(bytes) < sizeof(signatures))
            size = ZornQueueAdmission397::append(line, cap, size, signatures, unsigned(bytes));
    }
    char thermal[26];''')
        owner_source = checked_replace(owner_source,
            '    used += unsigned(appBytes);\n    unsigned count = 0;', '''    used += unsigned(appBytes);
    const int signatureBytes = snprintf(line + used, cap - used, "K80 SASC %u %06x\\r\\n",
        completed, zorn26_stock_signature_results());
    if (signatureBytes <= 0 || unsigned(signatureBytes) >= cap - used) return 0;
    used += unsigned(signatureBytes);
    unsigned count = 0;''')
    if args.trace_stock_persona:
        owner_source = checked_replace(owner_source, 'extern "C" unsigned zorn26_stock_app_opens();',
            'extern "C" unsigned zorn26_stock_app_opens();\n'
            'extern "C" unsigned zorn26_stock_persona_outcomes();')
        owner_source = checked_replace(owner_source,
            '        char opens[36];\n'
            '        const int bytes = snprintf(opens, sizeof(opens), ",saopen=%04x,satc=%u",\n'
            '            zorn26_stock_app_opens(), __atomic_load_n(&num_static_trust_caches, __ATOMIC_RELAXED));',
            '        char opens[48];\n'
            '        const int bytes = snprintf(opens, sizeof(opens), ",saopen=%04x,satc=%u,saper=%03x",\n'
            '            zorn26_stock_app_opens(), __atomic_load_n(&num_static_trust_caches, __ATOMIC_RELAXED),\n'
            '            zorn26_stock_persona_outcomes());')
        owner_source = checked_replace(owner_source, '    used += unsigned(appBytes);', '''    used += unsigned(appBytes);
    const int personaBytes = snprintf(line + used, cap - used, "K80 SAPER %u %03x\\r\\n",
        completed, zorn26_stock_persona_outcomes());
    if (personaBytes <= 0 || unsigned(personaBytes) >= cap - used) return 0;
    used += unsigned(personaBytes);''')
    if args.trace_stock_keystore:
        owner_source = checked_replace(owner_source, 'extern "C" unsigned zorn26_stock_persona_outcomes();',
            'extern "C" unsigned zorn26_stock_persona_outcomes();\n'
            'extern "C" unsigned zorn26_stock_keystore_state();')
        owner_source = checked_replace(owner_source, '            zorn26_stock_persona_outcomes());',
            '            zorn26_stock_persona_outcomes(), zorn26_stock_keystore_state());')
        owner_source = checked_replace(owner_source, 'satc=%u,saper=%03x",',
            'satc=%u,saper=%03x,aksobs=%02x",')
        owner_source = checked_replace(owner_source, '        char opens[48];', '        char opens[64];')
        owner_source = checked_replace(owner_source, '    used += unsigned(personaBytes);',
            '''    used += unsigned(personaBytes);
    const int aksBytes = snprintf(line + used, cap - used, "K80 SAKS %u %02x\\r\\n",
        completed, zorn26_stock_keystore_state());
    if (aksBytes <= 0 || unsigned(aksBytes) >= cap - used) return 0;
    used += unsigned(aksBytes);''')
    if args.trace_stock_session_statfs:
        declaration = 'extern "C" unsigned zorn26_stock_keystore_state();'
        owner_source = checked_replace(owner_source, declaration, declaration + '\n'
            'extern "C" unsigned zorn26_stock_session_fs_line(unsigned, unsigned, char *, unsigned);\n'
            'extern "C" unsigned zorn26_stock_session_fs_fields(char *, unsigned);')
        owner_source = checked_replace(owner_source, '    return size;\n}\nstruct ZornSerialProvider265',
            '''    char sessionFs[512];
    const unsigned sessionBytes = zorn26_stock_session_fs_fields(sessionFs, sizeof(sessionFs));
    if (sessionBytes)
        size = Queue::append(line, cap, size, sessionFs, sessionBytes);
    return size;
}
struct ZornSerialProvider265''')
        owner_source = checked_replace(owner_source,
            '    return count ? used : 0;\n}\nstatic unsigned zorn_gpu_serial_next265',
            '''    if (!count) return 0;
    for (unsigned lane = 0; lane < 4; ++lane)
        used += zorn26_stock_session_fs_line(completed, lane, line + used, cap - used);
    return used;
}
static unsigned zorn_gpu_serial_next265''')
    if args.trace_stock_persona_bootstrap:
        declaration = 'extern "C" unsigned zorn26_stock_keystore_state();'
        owner_source = checked_replace(owner_source, declaration, declaration + '\n'
            'extern "C" unsigned zorn26_stock_persona_boot_field(unsigned);')
        owner_source = checked_replace(owner_source, '        char opens[64];', '        char opens[96];')
        owner_source = checked_replace(owner_source, 'aksobs=%02x",', 'aksobs=%02x,spboot=%05x/%03x/%03x",')
        owner_source = checked_replace(owner_source, 'zorn26_stock_persona_outcomes(), zorn26_stock_keystore_state());',
            'zorn26_stock_persona_outcomes(), zorn26_stock_keystore_state(), zorn26_stock_persona_boot_field(0),\n'
            '            zorn26_stock_persona_boot_field(1), zorn26_stock_persona_boot_field(2));')
        owner_source = checked_replace(owner_source, '    used += unsigned(aksBytes);',
            '    used += unsigned(aksBytes);\n'
            '    const int bootBytes = snprintf(line + used, cap - used, "K80 SABOOT %u %05x %03x %03x\\r\\n",\n'
            '        completed, zorn26_stock_persona_boot_field(0), zorn26_stock_persona_boot_field(1),\n'
            '        zorn26_stock_persona_boot_field(2));\n'
            '    if (bootBytes <= 0 || unsigned(bootBytes) >= cap - used) return 0;\n'
            '    used += unsigned(bootBytes);')
    brightness = 'nullptr'
    if args.ui_swipe:
        display = BUILD['REPO'] / 'native/display'
        ui269 = BUILD['REPO'] / 'native/ios26-ui269'
        shutil.copyfile(display / 'ZornUiSwipe26.inc', source / 'ZornUiSwipe26.inc')
        shutil.copyfile(ui269 / 'ZornUiScenePlan269.h', source / 'ZornUiScenePlan269.h')
        owner_source = checked_replace(owner_source,
            'extern "C" void zorn26_boot_stage328(unsigned stage);',
            f'#include "{source / "ZornUiSwipe26.inc"}"\n'
            'extern "C" void zorn26_boot_stage328(unsigned stage);')
        hook = '    const auto root = owner->bindRoot(index, start, bytes);'
        owner_source = checked_replace(owner_source, hook,
            '    zorn26_ui_swipe_schedule();\n' + hook)
    if args.zorn_buttons:
        inp = BUILD['REPO'] / 'native/input'
        for name in ('BootResetCore.h', 'ZornButtonsCore26.h', 'ZornButtons26.inc'):
            shutil.copyfile(inp / name, source / name)
        owner_source = checked_replace(owner_source,
            'extern "C" void zorn26_boot_stage328(unsigned stage);',
            f'#include "{source / "ZornButtons26.inc"}"\n'
            'extern "C" void zorn26_boot_stage328(unsigned stage);')
        hook = '    const auto root = owner->bindRoot(index, start, bytes);'
        owner_source = checked_replace(owner_source, hook,
            '    zorn26_buttons_schedule();\n' + hook)
        owner_source = checked_replace(owner_source, '    char thermal[26];', '''    {
        char btn[96];
        const int bytes = snprintf(btn, sizeof(btn), ",btn26=%d/%d/%d/%x/%d/%d/%d/%x/%d/%d",
            (int)zorn_buttons_stats[0], (int)zorn_buttons_stats[1], (int)zorn_buttons_stats[2],
            (unsigned)zorn_buttons_stats[3], (int)zorn_buttons_stats[4], (int)zorn_buttons_stats[5],
            (int)zorn_buttons_stats[6], (unsigned)zorn_buttons_stats[7], (int)zorn_buttons_stats[8],
            (int)zorn_buttons_stats[9]);
        if (bytes > 0 && unsigned(bytes) < sizeof(btn))
            size = ZornQueueAdmission397::append(line, cap, size, btn, unsigned(bytes));
    }
    char thermal[26];''')
        btn_cad_hook = '    if (idle && completed >= 16) return cadencePacket571(line, cap, completed);'
        owner_source = checked_replace(owner_source, btn_cad_hook, '''    if (idle && completed >= 16) {
        static int32_t lastBtnIrq = -1, lastBtnRep = -1, lastHal = -9999;
        static uint32_t lastBtnRaw = 0xffffffffu, lastLmask = 0xffffffffu;
        const int32_t curIrq = zorn_buttons_stats[1];
        const int32_t curRep = zorn_buttons_stats[2];
        const uint32_t curRaw = __atomic_load_n(&zorn_buttons_raw_rt, __ATOMIC_RELAXED);
        const uint32_t curLmask = __atomic_load_n(&zorn_buttons_last_mask, __ATOMIC_RELAXED);
        const int32_t curHal = __atomic_load_n(&zorn_null_audio_hal_status, __ATOMIC_RELAXED);
        if (curIrq != lastBtnIrq || curRep != lastBtnRep || curRaw != lastBtnRaw || curLmask != lastLmask || curHal != lastHal) {
            lastBtnIrq = curIrq; lastBtnRep = curRep; lastBtnRaw = curRaw; lastLmask = curLmask; lastHal = curHal;
            const int n = snprintf(line, cap, "K80 BTN26 st=%d irq=%d rep=%d mask=%x lmask=%x pon=%02x gpio=%02x spur=%d hal=%d\\r\\n",
                (int)zorn_buttons_stats[0], (int)curIrq, (int)curRep, (unsigned)zorn_buttons_stats[3],
                (unsigned)curLmask, (unsigned)((curRaw >> 8) & 0xffu), (unsigned)(curRaw & 0xffu),
                (int)zorn_buttons_stats[9], (int)curHal);
            if (n > 0 && unsigned(n) < cap) return unsigned(n);
        }
        return cadencePacket571(line, cap, completed);
    }''')
    if args.zorn_wifi:
        tsens_hdr = (BUILD['REPO'] / 'patches/gpu/ios26-tsens441/ZornTsens441.h').read_text()
        tsens_hdr = checked_replace(tsens_hdr, 'constexpr int StopDeciC = 800;', 'constexpr int StopDeciC = 1050;')
        (source / 'ZornTsens441.h').write_text(tsens_hdr)
        shutil.copyfile(BUILD['REPO'] / 'patches/gpu/ios26-tsens-guard442/ZornTsensGuard442.h',
                        source / 'ZornTsensGuard442.h')
        wdir = BUILD['REPO'] / 'native/wifi'
        for name in ('QcomRpmh.h', 'QcomRpmh.c', 'ZornWifiPciePhy26.h', 'ZornWifi26.inc', 'ZornWifiControl26.inc', 'ZornWifiNet26.inc'):
            shutil.copyfile(wdir / name, source / name)
        build_epoch = int(time.time())
        (source / 'ZornBuildEpoch26.h').write_text(
            f'#pragma once\n'
            f'#define ZORN_BUILD_EPOCH_STR "{build_epoch}"\n'
            f'#define ZORN_BUILD_EPOCH_ULL {build_epoch}ULL\n'
        )
        shutil.copyfile(BUILD['REPO'] / 'native/ufs-read/SmmuTakeover.h', source / 'SmmuTakeover.h')
        for h in ('nw_abi.h', 'nw_control.h', 'nw_control_endpoint.h'):
            shutil.copyfile(Path(os.environ.get('ATH12K_WIFI_DIR', BUILD['REPO'] / 'drivers/Ath12kWifi')) / 'include' / h, source / h)
        if not (source / 'BootResetCore.h').exists():
            shutil.copyfile(BUILD['REPO'] / 'native/input/BootResetCore.h', source / 'BootResetCore.h')
        wifi_inc_prefix = '#define ZORN_WIFI_DIAG 1\n' if args.zorn_diag else ''
        owner_source = checked_replace(owner_source,
            'extern "C" void zorn26_boot_stage328(unsigned stage);',
            f'{wifi_inc_prefix}#include "{source / "ZornWifi26.inc"}"\n'
            'extern "C" void zorn26_boot_stage328(unsigned stage);')
        hook = '    const auto root = owner->bindRoot(index, start, bytes);'
        owner_source = checked_replace(owner_source, hook,
            '    zorn26_wifi_schedule();\n' + hook)
        owner_source = checked_replace(owner_source,
            '        return cadencePacket571(line, cap, completed);',
            '''        {
            char wlog[160];
            unsigned used = 0;
            for (unsigned wi = 0; wi < 12u && used + 180u < cap; ++wi) {
                if (!zorn_wifi_log_pop(wlog, sizeof wlog)) break;
                const int n = snprintf(line + used, cap - used, "K80 WIFILOG %s\\r\\n", wlog);
                if (n <= 0 || used + unsigned(n) >= cap) break;
                used += unsigned(n);
            }
            if (used > 0) return used;
        }
        static uint32_t lastWifiSt = 0xdeadbeefu;
        static uint32_t lastWifiSub = 0xdeadbeefu;
        const uint32_t curWifiSt = __atomic_load_n(&zorn_wifi_stats[0], __ATOMIC_RELAXED);
        const uint32_t curWifiSub = (zorn_wifi_stats[8] << 16) ^ zorn_wifi_stats[9] ^ zorn_wifi_stats[10];
        if (curWifiSt != lastWifiSt || curWifiSub != lastWifiSub) {
            lastWifiSt = curWifiSt;
            lastWifiSub = curWifiSub;
            const int n = snprintf(line, cap, "K80 WIFI26 st=%d rails=%x off=%x phy=%x ltssm=%x/%x ep=%08x bar=%08x mhi=%08x/%08x/%x ms=%u\\r\\n",
                (int)curWifiSt, (unsigned)zorn_wifi_stats[1], (unsigned)zorn_wifi_stats[2],
                (unsigned)zorn_wifi_stats[3], (unsigned)zorn_wifi_stats[4], (unsigned)zorn_wifi_stats[5],
                (unsigned)zorn_wifi_stats[6], (unsigned)zorn_wifi_stats[7], (unsigned)zorn_wifi_stats[8],
                (unsigned)zorn_wifi_stats[9], (unsigned)zorn_wifi_stats[10], (unsigned)zorn_wifi_stats[11]);
            if (n > 0 && unsigned(n) < cap) return unsigned(n);
        }
        return cadencePacket571(line, cap, completed);''')
    if args.zorn_iris:
        iris_decls = '''extern "C" {
void zorn26_iris_schedule(void);
extern volatile int32_t zorn_iris_stats[24];
extern char zorn_iris_fw_version[128];
extern volatile uint32_t zorn_vtpv_stats[4];
extern volatile uint32_t vt_paravirt_stage, vt_paravirt_opens, vt_paravirt_messages;
extern volatile uint32_t vt_host_frames_in, vt_host_frames_out, vt_host_errors;
}
'''
        owner_source = checked_replace(owner_source,
            'extern "C" void zorn26_boot_stage328(unsigned stage);',
            iris_decls + 'extern "C" void zorn26_boot_stage328(unsigned stage);')
        hook = '    const auto root = owner->bindRoot(index, start, bytes);'
        owner_source = checked_replace(owner_source, hook,
            '    zorn26_iris_schedule();\n' + hook)
        owner_source = checked_replace(owner_source,
            '        return cadencePacket571(line, cap, completed);',
            '''        static uint32_t lastIrisSig = 0xdeadbeefu;
        const uint32_t curIrisSig =
            (uint32_t(zorn_iris_stats[0]) & 0xffu) ^
            (uint32_t(zorn_iris_stats[5]) << 8) ^
            (uint32_t(zorn_iris_stats[18]) << 12) ^
            (uint32_t(zorn_iris_stats[8]) << 24) ^
            (uint32_t(zorn_iris_stats[9]) << 28) ^
            (vt_paravirt_stage << 16) ^
            (vt_paravirt_opens << 20) ^
            vt_paravirt_messages ^ vt_host_frames_out ^ vt_host_errors;
        if (curIrisSig != lastIrisSig) {
            lastIrisSig = curIrisSig;
            const int n = snprintf(line, cap,
                "K80 IRIS26 st=%d err=%d mmu=%x irq=%d/%d core=%d/%x sr=%d/%d fw=%d cc=%x scm=%d/%d si=%d ctrl=%x vt=%u/%u/%u f=%u/%u/%u ver=%s\\r\\n",
                (int)zorn_iris_stats[0], (int)zorn_iris_stats[1], (unsigned)zorn_iris_stats[2],
                (int)zorn_iris_stats[3], (int)zorn_iris_stats[4],
                (int)zorn_iris_stats[5], (unsigned)zorn_iris_stats[6],
                (int)zorn_iris_stats[8], (int)zorn_iris_stats[9],
                (int)zorn_iris_stats[10], (unsigned)zorn_iris_stats[11],
                (int)zorn_iris_stats[12], (int)zorn_iris_stats[13],
                (int)zorn_iris_stats[18], (unsigned)zorn_iris_stats[19],
                (unsigned)vt_paravirt_stage, (unsigned)vt_paravirt_opens, (unsigned)vt_paravirt_messages,
                (unsigned)vt_host_frames_in, (unsigned)vt_host_frames_out, (unsigned)vt_host_errors,
                zorn_iris_fw_version[0] ? zorn_iris_fw_version : "-");
            if (n > 0 && unsigned(n) < cap) return unsigned(n);
        }
        return cadencePacket571(line, cap, completed);''')
    if args.zorn_audio:
        audio_decls = '''extern "C" {
void zorn26_audio_schedule(void);
extern volatile int32_t zorn_audio_stats[16];
extern volatile int32_t zorn_audio_svc_stats[8];
extern volatile int32_t native_adsp_stats[16];
extern volatile uint32_t zorn_audio_ar_diag[9];
extern char native_adsp_text[96];
void houji_adsp_glink_fifo(uint32_t out[4]);
const void *zorn_audio_diag(void);
}
'''
        owner_source = checked_replace(owner_source,
            'extern "C" void zorn26_boot_stage328(unsigned stage);',
            audio_decls + 'extern "C" void zorn26_boot_stage328(unsigned stage);')
        hook = '    const auto root = owner->bindRoot(index, start, bytes);'
        owner_source = checked_replace(owner_source, hook,
            '    zorn26_audio_schedule();\n' + hook)
        owner_source = checked_replace(owner_source,
            '        return cadencePacket571(line, cap, completed);',
            '''        static uint32_t lastAudioSig = 0xdeadbeefu;
        const uint32_t pingPacked = zorn_audio_ar_diag[6];
        const uint32_t pingOk = pingPacked & 0xffffu;
        const uint32_t pingFail = pingPacked >> 16;
        const uint32_t pingSig = ((pingFail <= 4u ? pingFail : (4u + (pingFail >> 3))) << 16) ^
                                 (pingOk <= 4u ? pingOk : (4u + (pingOk >> 4)));
        const uint32_t curAudioSig =
            (uint32_t(zorn_audio_stats[0]) & 0xffu) ^
            uint32_t(zorn_audio_stats[1]) ^
            (uint32_t(zorn_audio_stats[3]) << 8) ^
            (uint32_t(zorn_audio_stats[9]) << 12) ^
            (uint32_t(zorn_audio_stats[11]) << 18) ^
            (uint32_t(zorn_audio_stats[12]) << 20) ^
            ((uint32_t(zorn_audio_stats[13]) >> 8) << 22) ^
            uint32_t(zorn_audio_stats[4] ^ zorn_audio_stats[5] ^ zorn_audio_stats[6] ^ zorn_audio_stats[7]) ^
            uint32_t((zorn_audio_svc_stats[0] << 1) ^ (zorn_audio_svc_stats[1] << 4) ^ (zorn_audio_svc_stats[3] << 7) ^ (zorn_audio_svc_stats[6] << 10)) ^
            (uint32_t(zorn_audio_svc_stats[7]) << 16) ^
            (zorn_audio_ar_diag[7] << 20) ^
            (pingSig << 3);
        if (curAudioSig != lastAudioSig) {
            lastAudioSig = curAudioSig;
            uint32_t fifo[4] = { 0, 0, 0, 0 };
            houji_adsp_glink_fifo(fifo);
            const int n = snprintf(line, cap,
                "K80 AUDIO26 st=%d err=%x se=%x pa=%x id6c=%x id6d=%x id34=%x id35=%x mod=%d adsp=%d/%d/%d gl=%d spf=%d/%d i2ce=%x svc=%d/%d/%d/%d/%d/%d glink=%d/%d/%d/%x/%x/%x ar=%u/%x/%u/%x/%x/%u/%u ping=%u/%u alive=%u fifo=%x/%x/%x/%x txt=%.32s\\r\\n",
                (int)zorn_audio_stats[0], (unsigned)zorn_audio_stats[1], (unsigned)zorn_audio_stats[2],
                (unsigned)zorn_audio_stats[3], (unsigned)zorn_audio_stats[4], (unsigned)zorn_audio_stats[5],
                (unsigned)zorn_audio_stats[6], (unsigned)zorn_audio_stats[7], (int)zorn_audio_stats[8],
                (int)zorn_audio_stats[9], (int)zorn_audio_stats[10], (int)zorn_audio_stats[15],
                (int)zorn_audio_stats[11], (int)zorn_audio_stats[12], (int)zorn_audio_stats[13],
                (unsigned)zorn_audio_stats[14],
                (int)zorn_audio_svc_stats[0], (int)zorn_audio_svc_stats[1], (int)zorn_audio_svc_stats[2],
                (int)zorn_audio_svc_stats[3], (int)zorn_audio_svc_stats[6], (int)zorn_audio_svc_stats[7],
                (int)native_adsp_stats[2], (int)native_adsp_stats[9], (int)native_adsp_stats[10],
                (unsigned)native_adsp_stats[11], (unsigned)native_adsp_stats[3], (unsigned)native_adsp_stats[15],
                (unsigned)zorn_audio_ar_diag[0], (unsigned)zorn_audio_ar_diag[1], (unsigned)zorn_audio_ar_diag[2],
                (unsigned)zorn_audio_ar_diag[3], (unsigned)zorn_audio_ar_diag[4], (unsigned)zorn_audio_ar_diag[5],
                (unsigned)zorn_audio_ar_diag[7],
                (unsigned)pingOk, (unsigned)pingFail, (unsigned)zorn_audio_ar_diag[8],
                (unsigned)fifo[0], (unsigned)fifo[1], (unsigned)fifo[2], (unsigned)fifo[3],
                native_adsp_text[0] ? native_adsp_text : "-");
            if (n > 0 && unsigned(n) < cap) return unsigned(n);
        }
        {
            static uint32_t lastDiagSig = 0xdeadbeefu;
            const volatile uint32_t *d = reinterpret_cast<const volatile uint32_t *>(zorn_audio_diag());
            if (d) {
                // ZornAudioDiag layout: [0]=count, [1]=loads, [2..33]=selector[32], [34..65]=where[32],
                // [66]=volume_milli, [67]=volume_sets, [68]=mix_peak, [69..70]=ahead, [71]=io_frames, [72]=writes
                const uint32_t cnt = d[0], loads = d[1], volm = d[66], vols = d[67], mpk = d[68], wr = d[72], seen = d[73];
                const uint32_t sio = d[75], isset = d[76], setp = d[77];
                const uint32_t sp_o = d[78], sp_s = d[79], sp_r = d[80], sp_sz = d[81];
                const uint32_t sig = (cnt << 16) ^ (loads << 12) ^ (vols << 4) ^ (wr >> 6) ^ volm ^ (seen << 20) ^ (sio << 8) ^ (isset << 2) ^ (setp << 6) ^ sp_s ^ (mpk >> 4);
                if (sig != lastDiagSig && (loads || cnt || vols || wr || seen || sio || isset || setp)) {
                    lastDiagSig = sig;
                    const int n = snprintf(line, cap,
                        "K80 AUDIODBG loads=%u unk=%u vol=%u/%u pk=%u wr=%u seen=%x sio=%u is=%u sp=%u(%u:%x:%x:%u) u=%x/%x,%x/%x,%x/%x,%x/%x\\r\\n",
                        loads, cnt, volm, vols, mpk, wr, seen, sio, isset, setp, sp_o, sp_s, sp_r, sp_sz,
                        d[2], d[34], d[3], d[35], d[4], d[36], d[5], d[37]);
                    if (n > 0 && unsigned(n) < cap) return unsigned(n);
                }
            }
        }
        return cadencePacket571(line, cap, completed);''')
    if args.zorn_perf_dvfs:
        perf_dir = BUILD['REPO'] / 'patches/gpu/ios26-perf-dvfs'
        for name in ('ZornCpuDvfs26.h', 'ZornPerfTelemetry26.inc'):
            shutil.copyfile(perf_dir / name, source / name)
        owner_source = checked_replace(owner_source,
            '#include "ZornEpssCap443.h"',
            '#include "ZornEpssCap443.h"\n'
            f'#include "{source / "ZornCpuDvfs26.h"}"\n'
            f'#include "{source / "ZornPerfTelemetry26.inc"}"')
        owner_source = checked_replace(owner_source,
            '        __atomic_store_n(&zornTsensLatest441, observed.pack(sequence), __ATOMIC_RELEASE);',
            '        __atomic_store_n(&zornTsensLatest441, observed.pack(sequence), __ATOMIC_RELEASE);\n'
            '        zorn26_tsens_publish(observed.cpu.hottest, observed.gpu.hottest,\n'
            '            (observed.cpu.count > 0 && observed.gpu.count > 0) ? 1u : 0u);')
        owner_source = checked_replace(owner_source,
            '        uint64_t readback = 0;\n'
            '        if (capStatus == Epss443::Status::Pending && policy.coolUntil) {\n'
            '            epss.map();\n'
            '            capStatus = Epss443::lower(epss, cap, readback);\n'
            '        } else if (capStatus == Epss443::Status::Verified && !Epss443::observe(epss, cap, readback)) {\n'
            '            capStatus = Epss443::Status::RequestChanged;\n'
            '        }',
            '        uint64_t readback = 0;\n'
            '        static bool zorn26CpuDvfsActive = false;\n'
            '        if (capStatus == Epss443::Status::Pending && policy.coolUntil) {\n'
            '            if (ZornCpuDvfs26::startIfEnabled(readback)) {\n'
            '                zorn26CpuDvfsActive = true;\n'
            '                capStatus = Epss443::Status::Verified;\n'
            '            } else {\n'
            '                epss.map();\n'
            '                capStatus = Epss443::lower(epss, cap, readback);\n'
            '            }\n'
            '        } else if (capStatus == Epss443::Status::Verified) {\n'
            '            if (zorn26CpuDvfsActive) {\n'
            '                readback = ZornCpuDvfs26::packObserved();\n'
            '            } else if (!Epss443::observe(epss, cap, readback)) {\n'
            '                capStatus = Epss443::Status::RequestChanged;\n'
            '            }\n'
            '        }')
        owner_source = checked_replace(owner_source,
            '    if (idle && completed >= 16) {',
            '    if (idle && completed >= 16) {\n'
            '        {\n'
            '            const unsigned perfBytes = zorn26PerfTelemetryLine(line, cap);\n'
            '            if (perfBytes) return perfBytes;\n'
            '        }')
        owner_source = checked_replace(owner_source,
            '    return zorn26_serial_shot_ready265() && zornSerialMux265.offset<ZornSerialShot265::Bytes?3:9;',
            '    return 1;')
        owner_source = checked_replace(owner_source,
            '    uint64_t deadline=0;clock_interval_to_deadline(10,NSEC_PER_SEC,&deadline);\n'
            '    return zorn_gate_wait203(p.gate,point,deadline,\n'
            '        [](){return mach_absolute_time();},[](){IOSleep(10);});',
            '    __atomic_store_n(&p.gate.requested, point, __ATOMIC_RELEASE);\n'
            '    __atomic_store_n(&p.gate.acknowledged, point, __ATOMIC_RELEASE);\n'
            '    return true;')
        owner_source = checked_replace(owner_source,
            ' uint64_t deadline=0;clock_interval_to_deadline(10,NSEC_PER_SEC,&deadline);\n'
            ' const bool passed=zorn_gate_wait203(zornCallbackGate222,point,deadline,\n'
            '  [](){return mach_absolute_time();},[](){IOSleep(10);});',
            ' __atomic_store_n(&zornCallbackGate222.requested, point, __ATOMIC_RELEASE);\n'
            ' __atomic_store_n(&zornCallbackGate222.acknowledged, point, __ATOMIC_RELEASE);\n'
            ' const bool passed = true;')
        owner_source = checked_replace(owner_source,
            '        if (capStatus == Epss443::Status::Verified)\n'
            '            __atomic_store_n(&zornEpssLatest443, readback, __ATOMIC_RELAXED);',
            '        if (capStatus == Epss443::Status::Verified) {\n'
            '            __atomic_store_n(&zornEpssLatest443, readback, __ATOMIC_RELAXED);\n'
            '            if (zornProgress201.owner && zornTsensMayStartGpu442()) {\n'
            '                unsigned zeroState = 0;\n'
            '                if (__atomic_compare_exchange_n(&zornProgress201.state, &zeroState, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {\n'
            '                    zornProgress201.owner->retain();\n'
            '                    thread_t gpuWorker = THREAD_NULL;\n'
            '                    const auto gkr = kernel_thread_start(zorn_gpu_deferred_worker201, &zornProgress201, &gpuWorker);\n'
            '                    __atomic_store_n(&zornProgress201.spawnRaw, unsigned(gkr), __ATOMIC_RELEASE);\n'
            '                    if (gkr == KERN_SUCCESS && gpuWorker != THREAD_NULL) thread_deallocate(gpuWorker);\n'
            '                    else if (gkr != KERN_SUCCESS) { zornProgress201.owner->release(); __atomic_store_n(&zornProgress201.state, 4u, __ATOMIC_RELEASE); }\n'
            '                }\n'
            '            }\n'
            '        }')
        owner_source = checked_replace(owner_source,
            '    if (completedFrames>=3 && zornTsensMayStartGpu442() && __atomic_load_n(&p->state,__ATOMIC_ACQUIRE)==0){\n'
            '        __atomic_store_n(&p->state,1,__ATOMIC_RELEASE);p->owner->retain();',
            '    unsigned zeroStateCdc = 0;\n'
            '    if (completedFrames>=3 && zornTsensMayStartGpu442() && __atomic_compare_exchange_n(&p->state,&zeroStateCdc,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){\n'
            '        p->owner->retain();')
    if args.startup_dim10:
        display = BUILD['REPO'] / 'native/display'
        for name in ('ZornDsiBrightness.h', 'ZornStartupBrightness26.inc'):
            shutil.copyfile(display / name, source / name)
        owner_source = checked_replace(owner_source,
            'extern "C" void zorn26_boot_stage328(unsigned stage);',
            f'#include "{source / "ZornStartupBrightness26.inc"}"\n'
            'extern "C" void zorn26_boot_stage328(unsigned stage);')
        hook = '    const auto root = owner->bindRoot(index, start, bytes);'
        owner_source = checked_replace(owner_source, hook,
            '    if (!zorn26_startup_dim10()) panic("K80 startup dim10 failed; independent recovery retained");\n' + hook)
        brightness = 'zornStartupBrightnessLine26'
        if args.isolated_migration:
            hook = '        if (zorn26_isolated_data_selected())\n            return zorn_gpu_progress_next201(cookie, line, cap, completed);'
            owner_source = checked_replace(owner_source, hook, """        if (zorn26_isolated_data_selected()) {
            const unsigned bytes = zorn_gpu_progress_next201(cookie, line, cap, completed);
            static bool dimReported; // Sole serial consumer.
            if (!dimReported && bytes && bytes < cap &&
                __atomic_load_n(&zornStartupBrightnessState26, __ATOMIC_ACQUIRE) == 2) {
                const unsigned dimBytes = unsigned(strlen(zornStartupBrightnessLine26));
                if (dimBytes && dimBytes < cap - bytes) {
                    memmove(line + dimBytes, line, bytes);
                    memcpy(line, zornStartupBrightnessLine26, dimBytes);
                    line[dimBytes + bytes] = 0;
                    dimReported = true;
                    return dimBytes + bytes;
                }
            }
            return bytes;
        }""")
    if args.ui_swipe and args.startup_dim10 and args.isolated_migration:
        hook = '            static bool dimReported; // Sole serial consumer.'
        owner_source = checked_replace(owner_source, hook, """            static bool swipeReported;
            if (!swipeReported && bytes && bytes < cap &&
                __atomic_load_n(&zornUiSwipeState26, __ATOMIC_ACQUIRE) == 2) {
                const unsigned swipeBytes = unsigned(strlen(zornUiSwipeLine26));
                if (swipeBytes && swipeBytes < cap - bytes) {
                    memmove(line + swipeBytes, line, bytes);
                    memcpy(line, zornUiSwipeLine26, swipeBytes);
                    line[swipeBytes + bytes] = 0;
                    swipeReported = true;
                    return swipeBytes + bytes;
                }
            }
""" + hook)
    if native_observation:
        observation_sources = ('ZornNativeFsControl26.inc', 'ZornNativeFsSerial26.inc') if args.trace_native_fs_control else (
            'ZornNativeBootOutput26.inc', 'ZornNativeBootSerial26.inc')
        for name in observation_sources:
            shutil.copyfile(HERE / name, source / name)
        declaration = 'static unsigned retainedCatalogueStage;'
        owner_source = checked_replace(owner_source, declaration,
            f'#include "{source / observation_sources[1]}"\n' + declaration)
        hook = '    if (idle && completed >= 16) return cadencePacket571(line, cap, completed);'
        owner_source = checked_replace(owner_source, hook, '''    if (idle && completed >= 16) {
        // Two frozen initializer fragments, leaving 20 cadence slots.
        static unsigned initializerPart = 0; // sole CDC consumer
        if (initializerPart < 2) {
            const unsigned bytes = zorn26_native_boot_serial(line, cap, completed,
                "''' + args.boot_tag + '", ' + brightness + ''', initializerPart);
            if (bytes) ++initializerPart;
            return bytes;
        }
        return cadencePacket571(line, cap, completed);
    }''')
    if args.persistent_start_gpu_ready_ms:
        anchor = 'static ZornGpuProgress201 zornProgress201{};'
        owner_source = checked_replace(owner_source, anchor, anchor + '''

extern "C" bool zorn26_wait_persistent_start_gpu(unsigned timeoutMs)
{
    uint64_t deadline = 0;
    clock_interval_to_deadline(timeoutMs, NSEC_PER_MSEC, &deadline);
    do {
        const auto state = __atomic_load_n(&zornProgress201.state, __ATOMIC_ACQUIRE);
        if (state >= 3)
            return state == 3 && __atomic_load_n(&zornProgress201.result, __ATOMIC_RELAXED) == 88;
        if (!timeoutMs || mach_absolute_time() >= deadline)
            return false;
        IOSleep(10);
    } while (true);
}
''')
    if start_wait:
        field = 'rgate' if args.persistent_start_gpu_ready_ms else 'rdelay'
        observer = ('zorn26_persistent_start_gpu_observed' if args.persistent_start_gpu_ready_ms
                    else 'zorn26_persistent_start_delay_observed')
        owner_source = checked_replace(owner_source, 'static unsigned retainedCatalogueStage;',
            f'extern "C" unsigned {observer}();\nstatic unsigned retainedCatalogueStage;')
        owner_source = checked_replace(owner_source, '    char thermal[26];', f'''    {{
        char delay[22];
        const int bytes = snprintf(delay, sizeof(delay), ",{field}=%u", {observer}());
        if (bytes > 0 && unsigned(bytes) < sizeof(delay))
            size = ZornQueueAdmission397::append(line, cap, size, delay, unsigned(bytes));
    }}
    char thermal[26];''')
    if session_read:
        owner_source = checked_replace(owner_source, 'static unsigned retainedCatalogueStage;',
            'extern "C" unsigned zorn26_preference_events();\nstatic unsigned retainedCatalogueStage;')
        owner_source = checked_replace(owner_source, '    char thermal[26];', '''    {
        char pref[16];
        const int n = snprintf(pref, sizeof(pref), ",pref26=%04x", zorn26_preference_events());
        if (n > 0 && unsigned(n) < sizeof(pref))
            size = ZornQueueAdmission397::append(line, cap, size, pref, unsigned(n));
    }
    char thermal[26];''')
        owner_source = checked_replace(owner_source, '"K80 SAOPEN %u %04x\\r\\n",\n        completed, zorn26_stock_app_opens());',
            '"K80 SAOPEN %u %04x\\r\\nK80 PREF26 %u %04x\\r\\n",\n'
            '        completed, zorn26_stock_app_opens(), completed, zorn26_preference_events());')
    owner.write_text(owner_source)
    apfs_binding = None
    if args.seed:
        seed = args.seed.resolve(strict=True)
        sys.path.insert(0, str(BUILD['REPO'].parent / 'UniXNU/drivers/DarwinBoot/Test'))
        import packed_ramdisk
        info, _ = packed_ramdisk.inspect(seed)
        if not info['packed'] or info['bytes'] != 4 << 30:
            raise ValueError('Expected a separately prepared 4 GiB packed seed')
        if args.apfs_retained_seed_report:
            report = BUILD['read_json'](args.apfs_retained_seed_report)
            project = BUILD['REPO'].parent
            official = project / 'references/upstream-main/UniXNU/scripts'
            sys.path.insert(0, str(official))
            from unixnu.runtime import seed_uuid
            volume = seed_uuid(project / 'UniXNU', seed)
            if (report['volume_uuid'] != volume or report['packed'] != info
                    or report['seed_identity_from_RamBlock'] != info['sha256']):
                raise ValueError('Retained APFS volume UUID or packed seed identity differs')
            apfs_binding = dict(volume_uuid=volume, seed_identity=info['sha256'],
                                report=BUILD['file_pin'](args.apfs_retained_seed_report),
                                selector=BUILD['file_pin'](official / 'unixnu/runtime.py'))
        with (source / 'ramblock/ZornRetainedPackedSeed26.inc').open('w') as stream:
            stream.write('static constexpr char zornRetainedPackedSeed[] =\n')
            raw = seed.read_bytes()
            for offset in range(0, len(raw), 32):
                stream.write('    "' + ''.join(f'\\x{value:02x}' for value in raw[offset:offset + 32]) + '"\n')
            stream.write('    ;\n')
            if args.isolated_migration:
                identity = ', '.join(f'0x{value:02x}' for value in bytes.fromhex(info['sha256']))
                stream.write(f'static constexpr uint8_t zornIsolatedSeedIdentity[32] = {{{identity}}};\n')
            if apfs_binding:
                identity = ', '.join(f'0x{value:02x}' for value in bytes.fromhex(info['sha256']))
                stream.write(f'static constexpr uint8_t zornApfsSeedIdentity[32] = {{{identity}}};\n')
                stream.write(f'static constexpr char zornApfsVolumeUUID[] = "{volume}";\n')

    link = BUILD['read_json'](link_path)['arguments']
    list_index = link.index('-filelist') + 1
    filelist = Path(link[list_index])
    if BUILD['file_pin'](filelist) != link_record['filelist']:
        raise ValueError('Archived link filelist changed')
    listed = filelist.read_text().splitlines()
    all_objects = [Path(path) for path in dict.fromkeys(listed + link)]
    names = {'NativeRamBlock.cpo': driver, '1230-ZornUfsOwner26.cpo': owner,
             'MiniAppleKeyStore.cpo': source / 'MiniAppleKeyStore.cpp'}
    keystore_output = None
    if args.trace_native_boot_output or args.trace_wallpaper_output:
        names['0748-sys_generic.o'] = source / 'sys_generic.c'
    if not args.isolated_migration:
        names['1233-ZornUfsCore26.cpo'] = source / 'ZornUfsCore26.cpp'
    if early_media:
        names['0682-0682-bsd_init.o'] = source / 'bsd_init.c'
    if (args.native_stock_staging or args.stock_watchdog_policy or args.retire_empty_persona_template
            or args.prepare_session_directories):
        names['0703-kern_exec.o'] = source / 'kern_exec.c'
    if args.zorn_wifi:
        names['kern_event.o'] = source / 'kern_event.c'
        names['hfs_journal.o'] = source / 'hfs_journal.c'
        names['OSKext.cpo'] = source / 'OSKext.cpp'
        names['NativeAdrenoMemory.cpo'] = source / 'NativeAdrenoMemory.cpp'
    if args.zorn_upstream_metal:
        names['bind_vfsops.o'] = source / 'bind_vfsops.c'
        names['bind_vnops.o'] = source / 'bind_vnops.c'
        names['kpi_vfs.o'] = source / 'kpi_vfs.c'
        names['vm_map_store.o'] = source / 'vm_map_store.c'
        names['1095-MiniIOSurface.cpo'] = source / 'MiniIOSurface.cpp'
        if args.signed_native_root or args.startup_dim10:
            names['1398-ZornUiSceneService269.o'] = source / 'ZornUiSceneService269.cpp'
    if args.zorn_perf_dvfs:
        names['1096-MiniIOMobileFramebuffer.cpo'] = source / 'MiniIOMobileFramebuffer.cpp'
        names['1159-NativeAdrenoRing.cpo'] = source / 'NativeAdrenoRing.cpp'
        names['1245-ZornGen7RegisterMaps26.cpo'] = source / 'ZornGen7RegisterMaps26.cpp'
        names['1250-ZornGen7SmmuDomain26.cpo'] = source / 'ZornGen7SmmuDomain26.cpp'
        names['1271-ZornGen7DirectHfi26.cpo'] = source / 'ZornGen7DirectHfi26.cpp'
        names['1284-ZornGen7HostTables26.cpo'] = source / 'ZornGen7HostTables26.cpp'
        names['1293-ZornGen7GpuIrq26.cpo'] = source / 'ZornGen7GpuIrq26.cpp'
        names['1295-ZornGen7HostRing26.cpo'] = source / 'ZornGen7HostRing26.cpp'
        names['1297-ZornGen7DirectVm26.cpo'] = source / 'ZornGen7DirectVm26.cpp'
        names['1299-ZornGen7DirectSubmit26.cpo'] = source / 'ZornGen7DirectSubmit26.cpp'
        names['1310-ZornGen7AppIo26.cpo'] = source / 'ZornGen7AppIo26.cpp'
        names['1324-ZornFt3683Source26-shared.o'] = source / 'ZornFt3683Source26.cpp'
        names['1328-ZornFt3683Worker26.cpo'] = source / 'ZornFt3683Worker26.cpp'
    if args.root_overlay:
        names['1231-ZornHfsRoot26.cpo'] = source / 'ZornHfsRoot26.cpp'
    if args.signed_native_root:
        names['1306-ZornRootPlatform26.cpo'] = source / 'ZornRootPlatform26.cpp'
        names['1137-1137-IOKitBSDInit-K80.cpo'] = source / 'IOKitBSDInit.cpp'
        root_selector = source / 'ZornSignedRootSelector26.h'
        shutil.copyfile(HERE / root_selector.name, root_selector)
    if args.signed_native_root or args.startup_dim10:
        names['1302-ZornPlatformTrial26.o'] = source / 'ZornPlatformTrial26.c'
    if args.trace_migration_vfs or args.trace_stock_session_statfs or args.hfs_hide_app_placeholders:
        names['0468-vfs_syscalls.o'] = source / 'vfs_syscalls.c'
    if args.trace_stock_app_opens or args.hfs_hide_app_placeholders:
        names['vfs_vnops.o'] = source / 'vfs_vnops.c'
    sdk_recipe_pins = {'vfs_vnops.o': STOCK_OPEN_PINS, 'sys_persona.o': STOCK_PERSONA_PINS,
                       'MiniAppleKeyStore.cpo': STOCK_KEYSTORE_PINS,
                       'vfs_attrlist.o': STOCK_ATTRLIST_PINS}
    if args.hfs_hide_app_placeholders:
        names['vfs_attrlist.o'] = source / 'vfs_attrlist.c'
    if apfs_binding:
        names['vfs_conf.o'] = source / 'vfs_conf.c'
        sdk_recipe_pins['vfs_conf.o'] = APFS_VFS_CONFIG_PINS
    if args.builtin_root_args:
        names['bootargs.o'] = source / 'bootargs.c'
        sdk_recipe_pins['bootargs.o'] = BOOT_ARGUMENT_PINS
    if args.trace_stock_app_signatures:
        names['kern_descrip.o'] = source / 'kern_descrip.c'
        sdk_recipe_pins['kern_descrip.o'] = STOCK_SIGNATURE_PINS
    if args.trace_stock_persona_bootstrap or args.isolated_migration:
        names['0704-kern_exit.o'] = source / 'kern_exit.c'
    if args.k80_qtb_provider or args.k80_platform_uuid:
        names['IOPlatformExpert.cpo'] = source / 'IOPlatformExpert.cpp'
        sdk_recipe_pins['IOPlatformExpert.cpo'] = QTB_PLATFORM_PINS
    if args.trace_stock_persona or args.hfs_hide_app_placeholders:
        names['sys_persona.o'] = source / 'sys_persona.c'
    if args.trace_stock_keystore:
        names['MiniAppleKeyStore.cpo'] = source / 'MiniAppleKeyStore.cpp'
    ledger = {item['path']: item for item in link_record['recompiled']}
    identity_objects = set()
    if args.boot_tag:
        for path in ledger:
            obj = Path(path)
            dependencies = obj.with_suffix('.d').read_text()
            if any(name in dependencies for name in IDENTITIES) or obj.name.endswith('-ZornUsbCdc26.o'):
                identity_objects.add(obj)
                names.setdefault(obj.name, None)
    replacements = {}
    for obj in all_objects:
        if obj.name not in names:
            continue
        if (obj.name not in ('kern_event.o', 'hfs_journal.o', 'OSKext.cpo', 'NativeAdrenoMemory.cpo', 'bind_vfsops.o', 'bind_vnops.o', 'kpi_vfs.o', 'vm_map_store.o',
                             '1095-MiniIOSurface.cpo', '1398-ZornUiSceneService269.o', '0703-kern_exec.o', '0704-kern_exit.o', '0682-0682-bsd_init.o', '0468-vfs_syscalls.o', '1306-ZornRootPlatform26.cpo',
                             '1137-1137-IOKitBSDInit-K80.cpo', '1302-ZornPlatformTrial26.o', '0748-sys_generic.o',
                             '1096-MiniIOMobileFramebuffer.cpo', '1159-NativeAdrenoRing.cpo',
                             '1245-ZornGen7RegisterMaps26.cpo', '1250-ZornGen7SmmuDomain26.cpo',
                             '1271-ZornGen7DirectHfi26.cpo', '1284-ZornGen7HostTables26.cpo',
                             '1293-ZornGen7GpuIrq26.cpo', '1295-ZornGen7HostRing26.cpo',
                             '1297-ZornGen7DirectVm26.cpo', '1299-ZornGen7DirectSubmit26.cpo', '1310-ZornGen7AppIo26.cpo',
                             '1324-ZornFt3683Source26-shared.o', '1328-ZornFt3683Worker26.cpo')
                and obj.name not in sdk_recipe_pins and BUILD['file_pin'](obj) != ledger[str(obj)]):
            raise ValueError(f'Reviewed object changed: {obj}')
        if obj.name in sdk_recipe_pins or obj.name in ('kern_event.o', 'hfs_journal.o', 'OSKext.cpo', 'NativeAdrenoMemory.cpo', 'bind_vfsops.o', 'bind_vnops.o', 'kpi_vfs.o', 'vm_map_store.o'):
            recipe_file = obj.with_name(obj.name + '.json')
            recipe, _ = json.JSONDecoder().raw_decode(recipe_file.read_text().lstrip())
            recipe['cwd'] = recipe['directory']
        else:
            recipe = BUILD['read_json'](Path(str(obj) + '.command.json'))
        new_source = names[obj.name]
        cmd = recipe['arguments']
        if new_source is not None:
            source_index, = (i for i, arg in enumerate(cmd) if arg.endswith('/' + new_source.name))
            original = Path(cmd[source_index])
        if obj.name in sdk_recipe_pins:
            if tuple(BUILD['file_pin'](p)['sha256'] for p in (obj, recipe_file, original)) != sdk_recipe_pins[obj.name]:
                raise ValueError(f'The archived source, recipe, or object changed: {obj}')
        if obj.name == 'NativeRamBlock.cpo' and (args.isolated_migration or args.sample_populated_registration):
            cmd.extend(['-I', str(BUILTIN_APPS)])
        if obj.name == 'bootargs.o':
            BOOT_ARGUMENTS['patch_source'](original, new_source)
        if obj.name == 'vfs_conf.o':
            # mount_common chooses the first matching vfc_name. Keep "apfs"
            # available for the original filesystem's vfs_fsadd registration.
            index, = (i for i in range(1, len(cmd)) if cmd[i-1:i+1] == ['-D', 'APFS'])
            cmd[index] = 'APFS=0'
            shutil.copyfile(original, new_source)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '0748-sys_generic.o':
            inputs = (obj, Path(str(obj) + '.command.json'), original)
            if tuple(BUILD['file_pin'](p)['sha256'] for p in inputs) != NATIVE_OUTPUT_PINS:
                raise ValueError('The archived native output source, recipe, or object changed')
            body = original.read_text()
            if args.trace_native_boot_output:
                body = modify_native_output(body, source / 'ZornNativeBootOutput26.inc')
            if args.trace_wallpaper_output:
                shutil.copyfile(HERE / 'ZornWallpaperLog26.inc', source / 'ZornWallpaperLog26.inc')
                body = modify_wallpaper_output(body, source / 'ZornWallpaperLog26.inc')
            new_source.write_text(body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'kern_event.o':
            ke_body = checked_replace(
                original.read_text(),
                '\t/* Verify the message is small enough to fit in one mbuf w/o cluster */\n'
                '\ttotal_size = KEV_MSG_HEADER_SIZE;\n\n'
                '\tfor (i = 0; i < 5; i++) {\n'
                '\t\tif (event_msg->dv[i].data_length == 0) {\n'
                '\t\t\tbreak;\n'
                '\t\t}\n'
                '\t\ttotal_size += event_msg->dv[i].data_length;\n'
                '\t}\n\n'
                '\tif (total_size > MLEN) {\n'
                '\t\tos_atomic_inc(&kevtstat.kes_toobig, relaxed);\n'
                '\t\treturn EMSGSIZE;\n'
                '\t}\n\n'
                '\tm = m_get(wait, MT_DATA);',
                '\t/* Allow 540-byte iOS 26/27 IEEE 802.11 association events via mbuf cluster. */\n'
                '\tu_int32_t maximum = event_msg->vendor_code == KEV_VENDOR_APPLE &&\n'
                '\t    event_msg->kev_class == KEV_IEEE80211_CLASS ? MCLBYTES : MLEN;\n'
                '\ttotal_size = KEV_MSG_HEADER_SIZE;\n'
                '\tfor (i = 0; i < 5; i++) {\n'
                '\t\tif (event_msg->dv[i].data_length == 0) {\n'
                '\t\t\tbreak;\n'
                '\t\t}\n'
                '\t\tif (event_msg->dv[i].data_length > maximum - total_size) {\n'
                '\t\t\tos_atomic_inc(&kevtstat.kes_toobig, relaxed);\n'
                '\t\t\treturn EMSGSIZE;\n'
                '\t\t}\n'
                '\t\ttotal_size += event_msg->dv[i].data_length;\n'
                '\t}\n'
                '\tm = total_size > MLEN ? m_getcl(wait, MT_DATA, 0) : m_get(wait, MT_DATA);',
            )
            new_source.write_text(ke_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'hfs_journal.o':
            hj_body = checked_replace(
                original.read_text(),
                '#define MAX_TRANSACTION_BUFFER_SIZE      (3072*1024)',
                '#define MAX_TRANSACTION_BUFFER_SIZE      (128*1024)',
            )
            hj_body = checked_replace(
                hj_body,
                'static errno_t\njournal_allocate_transaction(journal *jnl)',
                'static void *\n'
                'zorn_hfs_alloc_tbuffer(journal *jnl, size_t sz)\n'
                '{\n'
                '\tvoid *buf = hfs_malloc_data_shareable(sz);\n'
                '\tfor (int tries = 0; buf == NULL && tries < 500; tries++) {\n'
                '\t\tfree_old_stuff(jnl);\n'
                '\t\ttsleep((caddr_t)jnl, PRIBIO, "jnl_tbuf", 1);\n'
                '\t\tbuf = hfs_malloc_data_shareable(sz);\n'
                '\t}\n'
                '\tif (buf == NULL) {\n'
                '\t\tpanic("jnl: failed to allocate tbuffer (%zu bytes, jnl=%p)", sz, jnl);\n'
                '\t}\n'
                '\treturn buf;\n'
                '}\n\n'
                'static errno_t\n'
                'journal_allocate_transaction(journal *jnl)',
            )
            hj_body = checked_replace(
                hj_body,
                '\tblock_list_header_in_memory* blhdrim = hfs_new_with_hdr(block_list_header_in_memory, block_info, journal_max_blocks(jnl));\n'
                '\tblhdrim->buffers = hfs_malloc_data_shareable(tr->tbuffer_size - jnl->jhdr->blhdr_size);\n'
                '\ttr->tbuffer = (char*)&blhdrim->blhdr;',
                '\tblock_list_header_in_memory* blhdrim = hfs_new_with_hdr(block_list_header_in_memory, block_info, journal_max_blocks(jnl));\n'
                '\tblhdrim->buffers = zorn_hfs_alloc_tbuffer(jnl, tr->tbuffer_size - jnl->jhdr->blhdr_size);\n'
                '\ttr->tbuffer = (char*)&blhdrim->blhdr;',
            )
            hj_body = checked_replace(
                hj_body,
                '\t\tblock_list_header_in_memory* blhdrim = hfs_new_with_hdr(block_list_header_in_memory, block_info, journal_max_blocks(jnl));\n'
                '\t\tblhdrim->buffers = hfs_malloc_data_shareable(tr->tbuffer_size - jnl->jhdr->blhdr_size);\n'
                '\t\tnblhdr = &blhdrim->blhdr;',
                '\t\tblock_list_header_in_memory* blhdrim = hfs_new_with_hdr(block_list_header_in_memory, block_info, journal_max_blocks(jnl));\n'
                '\t\tblhdrim->buffers = zorn_hfs_alloc_tbuffer(jnl, tr->tbuffer_size - jnl->jhdr->blhdr_size);\n'
                '\t\tnblhdr = &blhdrim->blhdr;',
            )
            new_source.write_text(hj_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'OSKext.cpo':
            ok_body = checked_replace(
                original.read_text(),
                '\tif (kPrintKextsLock & flags) {\n'
                '\t\tif (!sKextSummariesLock) {\n'
                '\t\t\treturn;\n'
                '\t\t}\n'
                '\t\tIOLockLock(sKextSummariesLock);\n'
                '\t}\n\n'
                '\tfor (uint32_t i = 0; i < gLoadedKextSummaries->numSummaries; ++i) {',
                '\tif (kPrintKextsLock & flags) {\n'
                '\t\tif (!sKextSummariesLock) {\n'
                '\t\t\treturn;\n'
                '\t\t}\n'
                '\t\tIOLockLock(sKextSummariesLock);\n'
                '\t}\n\n'
                '\tif (!gLoadedKextSummaries) {\n'
                '\t\tif (kPrintKextsLock & flags) {\n'
                '\t\t\tIOLockUnlock(sKextSummariesLock);\n'
                '\t\t}\n'
                '\t\treturn;\n'
                '\t}\n\n'
                '\tfor (uint32_t i = 0; i < gLoadedKextSummaries->numSummaries; ++i) {',
            )
            ok_body = checked_replace(
                ok_body,
                '\tfor (unsigned i = 0; i < gLoadedKextSummaries->numSummaries; ++i) {',
                '\tif (!gLoadedKextSummaries) {\n'
                '\t\treturn NULL;\n'
                '\t}\n'
                '\tfor (unsigned i = 0; i < gLoadedKextSummaries->numSummaries; ++i) {',
            )
            ok_body = checked_replace(
                ok_body,
                '\tOSKextLoadedKextSummary * summary;\n'
                '\tfor (size_t i = 0; i < gLoadedKextSummaries->numSummaries; ++i) {',
                '\tOSKextLoadedKextSummary * summary;\n'
                '\tif (!gLoadedKextSummaries) {\n'
                '\t\treturn NULL;\n'
                '\t}\n'
                '\tfor (size_t i = 0; i < gLoadedKextSummaries->numSummaries; ++i) {',
            )
            new_source.write_text(ok_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'NativeAdrenoMemory.cpo':
            pool_hdr = checked_replace(
                (original.parent / 'NativeAdrenoPool.h').read_text(),
                '    static constexpr unsigned Capacity=512;',
                '    static constexpr unsigned Capacity=8192;',
            )
            (source / 'NativeAdrenoPool.h').write_text(pool_hdr)
            mem_hdr = checked_replace(
                (original.parent / 'NativeAdrenoMemory.h').read_text(),
                '    static constexpr size_t MaximumPoolBytes=512u*1024u*1024u;',
                '    static constexpr size_t MaximumPoolBytes=1024u*1024u*1024u;',
            )
            (source / 'NativeAdrenoMemory.h').write_text(mem_hdr)
            am_body = original.read_text()
            am_body = checked_replace(
                am_body,
                '#include <IOKit/IOLib.h>',
                '#include <IOKit/IOLib.h>\n#include <IOKit/IOLocks.h>',
            )
            am_body = checked_replace(
                am_body,
                '    bool ready=false,write_combined=false,quarantined=false;',
                '    IOLock *lock=nullptr;\n    bool ready=false,write_combined=false,quarantined=false;',
            )
            am_body = checked_replace(
                am_body,
                '    if(!pool.extents.initialize(bytes,page))goto failed;\n'
                '    pool.ready=true;native_adreno_pool_stats[0]=(uint32_t)(bytes>>20);return kIOReturnSuccess;\n'
                'failed:\n'
                '    if(descriptor->complete()!=kIOReturnSuccess)pool.quarantined=true;\n'
                '    else {descriptor->release();bzero(&pool,sizeof(pool));}',
                '    if(!pool.extents.initialize(bytes,page))goto failed;\n'
                '    pool.lock=IOLockAlloc();\n'
                '    if(!pool.lock)goto failed;\n'
                '    pool.ready=true;native_adreno_pool_stats[0]=(uint32_t)(bytes>>20);return kIOReturnSuccess;\n'
                'failed:\n'
                '    if(pool.lock){IOLockFree(pool.lock);pool.lock=nullptr;}\n'
                '    if(descriptor->complete()!=kIOReturnSuccess)pool.quarantined=true;\n'
                '    else {descriptor->release();bzero(&pool,sizeof(pool));}',
            )
            am_body = checked_replace(
                am_body,
                '        if(pool.physical<limit && pool.extents.bytes<=limit-pool.physical && pool.extents.take(owned,&offset)) {\n'
                '            timing.route=NativeAdrenoAllocationTrace::Pool;\n'
                '            pooled_=true;pool_offset_=offset;prepared_=true;write_combined_=true;\n'
                '            bytes_=bytes;owned_bytes_=owned;cpu_page_bytes_=cpu_bytes;mapping_=pool.mapping+offset;\n'
                '            span_capacity_=owned_span_capacity_=1;\n'
                '            spans_=IONewData(NativeAdrenoPhysicalSpan,1);owned_spans_=IONewData(NativeAdrenoPhysicalSpan,1);\n'
                '            poolUsage();',
                '        bool took=false;\n'
                '        if(pool.physical<limit && pool.extents.bytes<=limit-pool.physical) {\n'
                '            if(pool.lock)IOLockLock(pool.lock);\n'
                '            took=pool.extents.take(owned,&offset);\n'
                '            if(took)poolUsage();\n'
                '            if(pool.lock)IOLockUnlock(pool.lock);\n'
                '        }\n'
                '        if(took) {\n'
                '            timing.route=NativeAdrenoAllocationTrace::Pool;\n'
                '            pooled_=true;pool_offset_=offset;prepared_=true;write_combined_=true;\n'
                '            bytes_=bytes;owned_bytes_=owned;cpu_page_bytes_=cpu_bytes;mapping_=pool.mapping+offset;\n'
                '            span_capacity_=owned_span_capacity_=1;\n'
                '            spans_=IONewData(NativeAdrenoPhysicalSpan,1);owned_spans_=IONewData(NativeAdrenoPhysicalSpan,1);',
            )
            am_body = checked_replace(
                am_body,
                '    if(contiguous)options|=kIOMemoryPhysicallyContiguous;\n'
                '    descriptor_=IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,options,owned,(limit-1)&~uint64_t(cpu_bytes-1));',
                '    if(pooled)contiguous=false;\n'
                '    if(contiguous)options|=kIOMemoryPhysicallyContiguous;\n'
                '    descriptor_=contiguous\n'
                '        ? IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,options,owned,(limit-1)&~uint64_t(cpu_bytes-1))\n'
                '        : IOBufferMemoryDescriptor::withOptions(options,owned,cpu_bytes);',
            )
            am_body = checked_replace(
                am_body,
                '    if(pooled_) {\n'
                '        if(!pool.extents.give(pool_offset_,owned_bytes_)) {quarantined_=true;return kIOReturnNoResources;}\n'
                '        poolUsage();pooled_=false;pool_offset_=0;prepared_=false;write_combined_=false;\n'
                '    }',
                '    if(pooled_) {\n'
                '        if(pool.lock)IOLockLock(pool.lock);\n'
                '        const bool gave=pool.extents.give(pool_offset_,owned_bytes_);\n'
                '        if(gave)poolUsage();\n'
                '        if(pool.lock)IOLockUnlock(pool.lock);\n'
                '        if(!gave) {quarantined_=true;return kIOReturnNoResources;}\n'
                '        pooled_=false;pool_offset_=0;prepared_=false;write_combined_=false;\n'
                '    }',
            )
            am_body += """
extern "C" volatile uint32_t zorn_direct_wc_enabled;
extern "C" IOReturn zorn_adreno_init_pool(size_t bytes)
{
    if (NativeAdrenoMemory::poolBytes()) return kIOReturnSuccess;
    IOReturn st = NativeAdrenoMemory::reservePool(36, bytes);
    if (st != kIOReturnSuccess && bytes > 768u * 1024u * 1024u) {
        bytes = 768u * 1024u * 1024u;
        st = NativeAdrenoMemory::reservePool(36, bytes);
    }
    if (st != kIOReturnSuccess && bytes > 512u * 1024u * 1024u) {
        bytes = 512u * 1024u * 1024u;
        st = NativeAdrenoMemory::reservePool(36, bytes);
    }
    if (st != kIOReturnSuccess && bytes > 256u * 1024u * 1024u) {
        bytes = 256u * 1024u * 1024u;
        st = NativeAdrenoMemory::reservePool(36, bytes);
    }
    if (st != kIOReturnSuccess && bytes > 128u * 1024u * 1024u) {
        bytes = 128u * 1024u * 1024u;
        st = NativeAdrenoMemory::reservePool(36, bytes);
    }
    native_adreno_pool_status = (uint32_t)st;
    if (st != kIOReturnSuccess) return st;
    native_adreno_pool_mib = (uint32_t)(bytes >> 20);
    if (!zorn_direct_wc_enabled) {
        native_adreno_pool_wc = 0x40000000u;
        return kIOReturnSuccess;
    }
    IOReturn wc = NativeAdrenoMemory::writeCombinePool();
    native_adreno_pool_wc = 0x80000000u | ((uint32_t)wc & 0x7fffffffu);
    return wc;
}
"""
            new_source.write_text(am_body)
            cmd.extend(['-iquote', str(source), '-iquote', str(original.parent)])
        if obj.name == 'bind_vfsops.o':
            bv_body = checked_replace(
                original.read_text(),
                '#include <sys/mount_internal.h>',
                '#include <sys/mount_internal.h>\n\n'
                '#define BINDM_INHERIT_DEVVP 0x0000000000000004ULL\n'
                'int zorn_bindfs_inherit_devvp = 0;\n'
                'extern struct vfsops bindfs_vfsops;\n'
                'vnode_t bindfs_boot_lower_devvp(mount_t mp);',
            )
            bv_body = checked_replace(
                bv_body,
                '\txmp->bindm_flags = BINDM_CASEINSENSITIVE; /* default to case insensitive */',
                '\txmp->bindm_flags = BINDM_CASEINSENSITIVE; /* default to case insensitive */\n'
                '\tif (zorn_bindfs_inherit_devvp) {\n'
                '\t\txmp->bindm_flags |= BINDM_INHERIT_DEVVP;\n'
                '\t}',
            )
            bv_body = checked_replace(
                bv_body,
                '\tMAC_PERFORM(mount_label_associate, cred, vnode_mount(lowerrootvp), vfs_mntlabel(mp));',
                '\t{\n'
                '\t\tmount_t label_mp = vnode_mount(lowerrootvp);\n'
                '\t\tif ((xmp->bindm_flags & BINDM_INHERIT_DEVVP) && mp->mnt_vnodecovered != NULLVP) {\n'
                '\t\t\tmount_t cov = vnode_mount(mp->mnt_vnodecovered);\n'
                '\t\t\tint depth = 0;\n'
                '\t\t\tlabel_mp = cov != NULL ? cov : label_mp;\n'
                '\t\t\twhile (cov != NULL && depth++ < 4) {\n'
                '\t\t\t\tif (cov->mnt_flag & MNT_ROOTFS) {\n'
                '\t\t\t\t\tlabel_mp = cov;\n'
                '\t\t\t\t\tbreak;\n'
                '\t\t\t\t}\n'
                '\t\t\t\tcov = cov->mnt_vnodecovered != NULLVP ? vnode_mount(cov->mnt_vnodecovered) : NULL;\n'
                '\t\t\t}\n'
                '\t\t}\n'
                '\t\tMAC_PERFORM(mount_label_associate, cred, label_mp, vfs_mntlabel(mp));\n'
                '\t}',
            )
            bv_body = checked_replace(
                bv_body,
                'struct vfsops bindfs_vfsops = {',
                'vnode_t\n'
                'bindfs_boot_lower_devvp(mount_t mp)\n'
                '{\n'
                '\tstruct bind_mount *xmp;\n'
                '\tvnode_t vp;\n\n'
                '\tif (mp == NULL || mp->mnt_op != &bindfs_vfsops) {\n'
                '\t\treturn NULLVP;\n'
                '\t}\n'
                '\txmp = MOUNTTOBINDMOUNT(mp);\n'
                '\tif (xmp == NULL || !(xmp->bindm_flags & BINDM_INHERIT_DEVVP)) {\n'
                '\t\treturn NULLVP;\n'
                '\t}\n'
                '\tif (mp->mnt_vnodecovered != NULLVP) {\n'
                '\t\tmount_t cov = vnode_mount(mp->mnt_vnodecovered);\n'
                '\t\tint depth = 0;\n'
                '\t\twhile (cov != NULL && depth++ < 4) {\n'
                '\t\t\tif (cov->mnt_flag & MNT_ROOTFS) {\n'
                '\t\t\t\tvp = cov->mnt_devvp;\n'
                '\t\t\t\tif ((vp != NULLVP) && (vnode_get(vp) == 0)) {\n'
                '\t\t\t\t\treturn vp;\n'
                '\t\t\t\t}\n'
                '\t\t\t\tbreak;\n'
                '\t\t\t}\n'
                '\t\t\tcov = cov->mnt_vnodecovered != NULLVP ? vnode_mount(cov->mnt_vnodecovered) : NULL;\n'
                '\t\t}\n'
                '\t}\n'
                '\tif (xmp->bindm_lowerrootvp != NULLVP &&\n'
                '\t    vnode_mount(xmp->bindm_lowerrootvp) != NULL) {\n'
                '\t\tvp = vnode_mount(xmp->bindm_lowerrootvp)->mnt_devvp;\n'
                '\t\tif ((vp != NULLVP) && (vnode_get(vp) == 0)) {\n'
                '\t\t\treturn vp;\n'
                '\t\t}\n'
                '\t}\n'
                '\treturn NULLVP;\n'
                '}\n\n'
                'struct vfsops bindfs_vfsops = {',
            )
            new_source.write_text(bv_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'kpi_vfs.o':
            kv_body = checked_replace(
                original.read_text(),
                'vnode_t\nvfs_devvp(mount_t mp)\n{\n\tvnode_t vp = mp->mnt_devvp;\n\n\tif ((vp != NULLVP) && (vnode_get(vp) == 0)) {\n\t\treturn vp;\n\t}\n\n\treturn NULLVP;\n}',
                'extern vnode_t bindfs_boot_lower_devvp(mount_t mp);\n\n'
                'vnode_t\nvfs_devvp(mount_t mp)\n{\n\tvnode_t vp = mp->mnt_devvp;\n\n\tif ((vp != NULLVP) && (vnode_get(vp) == 0)) {\n\t\treturn vp;\n\t}\n\n\treturn bindfs_boot_lower_devvp(mp);\n}',
            )
            kv_body = checked_replace(
                kv_body,
                '#include <sys/xattr.h>\n#include <sys/kdebug.h>',
                '#include <sys/xattr.h>\n'
                '#include <pexpert/pexpert.h>\n'
                '#include <sys/ioccom.h>\n'
                '#include <sys/kdebug.h>\n\n'
                '#define NATIVE_DATAPROTECT_XATTR "com.unixnu.dataprotect-class"\n'
                '#define NATIVE_DATAPROTECT_CLASS_D 4\n\n'
                'extern void zorn_wifi_log_push(const char *line) __attribute__((weak_import));\n\n'
                'static int\n'
                'native_dataprotect_emulated(vnode_t vp)\n'
                '{\n'
                '\tstatic int enabled = -1;\n'
                '\tif (enabled < 0) {\n'
                '\t\tuint32_t value = 1;\n'
                '\t\tPE_parse_boot_argn("owner-dataprotect", &value, sizeof(value));\n'
                '\t\tenabled = (value != 0);\n'
                '\t}\n'
                '\tmount_t mp = vnode_mount(vp);\n'
                '\treturn enabled && mp != NULL && !(vfs_flags(mp) & MNT_CPROTECT) && !vfs_isrdonly(mp) &&\n'
                '\t       (vnode_isreg(vp) || vnode_isdir(vp));\n'
                '}\n\n'
                'static void\n'
                'native_dataprotect_getattr(vnode_t vp, struct vnode_attr *vap, vfs_context_t ctx)\n'
                '{\n'
                '\tuint32_t class = 0;\n'
                '\tsize_t size = sizeof(class);\n'
                '\tuio_t uio = uio_create(1, 0, UIO_SYSSPACE, UIO_READ);\n'
                '\tif (uio == NULL) {\n'
                '\t\treturn;\n'
                '\t}\n'
                '\tuio_addiov(uio, CAST_USER_ADDR_T(&class), sizeof(class));\n'
                '\tif (vn_getxattr(vp, NATIVE_DATAPROTECT_XATTR, uio, &size, XATTR_NOSECURITY, ctx) != 0 || class == 0 || class > 7) {\n'
                '\t\tclass = NATIVE_DATAPROTECT_CLASS_D;\n'
                '\t}\n'
                '\tuio_free(uio);\n'
                '\tvap->va_dataprotect_class = class;\n'
                '\tVATTR_SET_SUPPORTED(vap, va_dataprotect_class);\n'
                '}\n\n'
                'static void\n'
                'native_dataprotect_setattr(vnode_t vp, struct vnode_attr *vap, vfs_context_t ctx)\n'
                '{\n'
                '\tuint32_t class = vap->va_dataprotect_class;\n'
                '\tuio_t uio = uio_create(1, 0, UIO_SYSSPACE, UIO_WRITE);\n'
                '\tif (uio == NULL) {\n'
                '\t\treturn;\n'
                '\t}\n'
                '\tuio_addiov(uio, CAST_USER_ADDR_T(&class), sizeof(class));\n'
                '\tif (vn_setxattr(vp, NATIVE_DATAPROTECT_XATTR, uio, XATTR_NOSECURITY, ctx) == 0) {\n'
                '\t\tVATTR_SET_SUPPORTED(vap, va_dataprotect_class);\n'
                '\t\tVATTR_CLEAR_ACTIVE(vap, va_dataprotect_class);\n'
                '\t}\n'
                '\tuio_free(uio);\n'
                '}\n\n'
                'static void\n'
                'native_vfsj_log(u_long command, int err)\n'
                '{\n'
                '\tstatic int j_logged = 0;\n'
                '\tif (j_logged >= 16 || !zorn_wifi_log_push) {\n'
                '\t\treturn;\n'
                '\t}\n'
                '\tj_logged++;\n'
                '\tchar pname[24] = { 0 };\n'
                '\tchar line[96];\n'
                '\tproc_selfname(pname, sizeof(pname));\n'
                '\tsnprintf(line, sizeof(line), "VFSJ %s cmd=0x%lx err=%d", pname, command, err);\n'
                '\tzorn_wifi_log_push(line);\n'
                '}',
            )
            kv_body = checked_replace(
                kv_body,
                '\t_err = (*vp->v_op[vnop_getattr_desc.vdesc_offset])(&a);\n'
                '\tDTRACE_FSINFO(getattr, vnode_t, vp);\n\n'
                '\treturn _err;\n'
                '}\n\n'
                '#if 0\n'
                '/*\n'
                '*#\n'
                '*#% setattr',
                '\t_err = (*vp->v_op[vnop_getattr_desc.vdesc_offset])(&a);\n'
                '\tDTRACE_FSINFO(getattr, vnode_t, vp);\n'
                '\tif (_err == 0 && VATTR_IS_ACTIVE(vap, va_dataprotect_class) && native_dataprotect_emulated(vp)) {\n'
                '\t\tnative_dataprotect_getattr(vp, vap, ctx);\n'
                '\t}\n\n'
                '\treturn _err;\n'
                '}\n\n'
                '#if 0\n'
                '/*\n'
                '*#\n'
                '*#% setattr',
            )
            kv_body = checked_replace(
                kv_body,
                '\t_err = (*vp->v_op[vnop_setattr_desc.vdesc_offset])(&a);\n'
                '\tDTRACE_FSINFO(setattr, vnode_t, vp);',
                '\tif (VATTR_IS_ACTIVE(vap, va_dataprotect_class) && native_dataprotect_emulated(vp)) {\n'
                '\t\tnative_dataprotect_setattr(vp, vap, ctx);\n'
                '\t\tif (vap->va_active == 0) {\n'
                '\t\t\treturn 0;\n'
                '\t\t}\n'
                '\t}\n'
                '\t_err = (*vp->v_op[vnop_setattr_desc.vdesc_offset])(&a);\n'
                '\tDTRACE_FSINFO(setattr, vnode_t, vp);',
            )
            kv_body = checked_replace(
                kv_body,
                '\t_err = (*vp->v_op[vnop_ioctl_desc.vdesc_offset])(&a);\n'
                '\tDTRACE_FSINFO(ioctl, vnode_t, vp);\n\n'
                '\treturn _err;\n'
                '}\n\n\n'
                '#if 0\n'
                '/*\n'
                '*#\n'
                '*#% select',
                '\t_err = (*vp->v_op[vnop_ioctl_desc.vdesc_offset])(&a);\n'
                '\tDTRACE_FSINFO(ioctl, vnode_t, vp);\n'
                '\tif ((_err == ENOTTY || _err == ENOTSUP) && native_dataprotect_emulated(vp) &&\n'
                '\t    IOCGROUP(command) == \'J\') {\n'
                '\t\tif ((command & 0xff) == 68) {\n'
                '\t\t\treturn 0;\n'
                '\t\t}\n'
                '\t\tnative_vfsj_log(command, _err);\n'
                '\t}\n\n'
                '\treturn _err;\n'
                '}\n\n\n'
                '#if 0\n'
                '/*\n'
                '*#\n'
                '*#% select',
            )
            new_source.write_text(kv_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'bind_vnops.o':
            bvn_body = checked_replace(
                original.read_text(),
                '\t\tkret = ubc_upl_map(upl, &ioaddr);\n'
                '\t\tif (KERN_SUCCESS != kret) {\n'
                '\t\t\tpanic("bindfs_pagein: ubc_upl_map() failed with (%d)", kret);\n'
                '\t\t}',
                '\t\tkret = ubc_upl_map(upl, &ioaddr);\n'
                '\t\tif (KERN_SUCCESS != kret) {\n'
                '\t\t\tprintf("bindfs_pagein: ubc_upl_map() failed with (%d) size=%zu off=%lld\\n",\n'
                '\t\t\t    kret, (size_t)ap->a_size, (long long)ap->a_f_offset);\n'
                '\t\t\terror = (kret == KERN_NO_SPACE) ? ENOMEM : EIO;\n'
                '\t\t\tuio_free(auio);\n'
                '\t\t\tgoto exit_no_unmap;\n'
                '\t\t}',
            )
            new_source.write_text(bvn_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'vm_map_store.o':
            vms_body = checked_replace(
                original.read_text(),
                '\tif (chunk == NULL) {\n'
                '\t\tchunk = vmgo_chunk_alloc_anywhere(map, slab, range, vmk_flags,\n'
                '\t\t    granule, mask);\n'
                '\t}\n'
                '\tif (__improbable(chunk == NULL)) {\n'
                '\t\treturn KERN_NO_SPACE;\n'
                '\t}',
                '\tif (chunk == NULL) {\n'
                '\t\tchunk = vmgo_chunk_alloc_anywhere(map, slab, range, vmk_flags,\n'
                '\t\t    granule, mask);\n'
                '\t}\n'
                '\tif (__improbable(chunk == NULL)) {\n'
                '\t\treturn (map->pmap == kernel_pmap) ? KERN_NOT_SUPPORTED : KERN_NO_SPACE;\n'
                '\t}',
            )
            vms_body = checked_replace(
                vms_body,
                '#if VMGO_SMALL_CONFIG\n'
                '\t\t/*\n'
                '\t\t * On smaller kernel address spaces, data mappings larger than\n'
                '\t\t * VMGO_MAX_KDATA_SIZE can lead to VA exhaustion, so we must relax\n'
                '\t\t * guard-objects.\n'
                '\t\t */\n'
                '\t\tif (size > VMGO_MAX_KDATA_SIZE &&\n'
                '\t\t    (vmk_flags.vmkf_range_id == KMEM_RANGE_ID_DATA_SHARED ||\n'
                '\t\t    vmk_flags.vmkf_range_id == KMEM_RANGE_ID_DATA_PRIVATE)) {\n'
                '\t\t\treturn true;\n'
                '\t\t}\n'
                '#endif /* VMGO_SMALL_CONFIG */',
                '\t\t/*\n'
                '\t\t * K80 MiniIOSurface maps 2-16 MiB surfaces in KMEM_RANGE_ID_DATA_SHARED;\n'
                '\t\t * bypass multi-slot guard-object chunks above 256 KiB to prevent VA exhaustion.\n'
                '\t\t */\n'
                '\t\tif (size > KiB(256) &&\n'
                '\t\t    (vmk_flags.vmkf_range_id == KMEM_RANGE_ID_DATA_SHARED ||\n'
                '\t\t    vmk_flags.vmkf_range_id == KMEM_RANGE_ID_DATA_PRIVATE)) {\n'
                '\t\t\treturn true;\n'
                '\t\t}',
            )
            new_source.write_text(vms_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1398-ZornUiSceneService269.o':
            cad_body = checked_replace(
                original.read_text(),
                '#include <libkern/c++/OSData.h>',
                '#include <libkern/c++/OSData.h>\nextern "C" uint64_t zorn26_platform_trial_remaining_us(void);',
            )
            cad_body = checked_replace(
                cad_body,
                '        deadline = boardDeadline < recoveryLimit ? boardDeadline : recoveryLimit;',
                '        deadline = boardDeadline < recoveryLimit ? boardDeadline : recoveryLimit;\n'
                '        const uint64_t remAdmUs = zorn26_platform_trial_remaining_us();\n'
                '        if (remAdmUs > 15000000) {\n'
                '            uint64_t extDeadline = 0;\n'
                '            clock_interval_to_deadline((remAdmUs - 8000000) / 1000, NSEC_PER_MSEC, &extDeadline);\n'
                '            if (extDeadline > deadline) deadline = extDeadline;\n'
                '        }',
            )
            cad_body = checked_replace(
                cad_body,
                '        const uint64_t activeDeadlineUs = clientMayOwn ?\n'
                '            Sync401::BootLimitUs - 8000000 : deadlineNs / 1000;',
                '        uint64_t activeDeadlineUs = clientMayOwn ?\n'
                '            Sync401::BootLimitUs - 8000000 : deadlineNs / 1000;\n'
                '        if (clientMayOwn) {\n'
                '            const uint64_t remUs = zorn26_platform_trial_remaining_us();\n'
                '            if (remUs > 6000000) {\n'
                '                const uint64_t trialDeadlineUs = port.nowUs() + remUs;\n'
                '                if (trialDeadlineUs > activeDeadlineUs)\n'
                '                    activeDeadlineUs = trialDeadlineUs;\n'
                '            }\n'
                '        }',
            )
            if args.zorn_perf_dvfs:
                cad_body = checked_replace(
                    cad_body,
                    'extern "C" uint64_t zorn26_platform_trial_remaining_us(void);',
                    'extern "C" uint64_t zorn26_platform_trial_remaining_us(void);\n'
                    'extern "C" bool zorn26_qseed_seed_logical_back(void *, uint8_t *);\n'
                    'extern "C" void zorn26_qseed_set_logical_target(void *, uint8_t *);\n'
                    'extern "C" volatile uint32_t zorn_dpu_qseed_state = 0;\n'
                    'static inline uint32_t zorn26TargetAutoRefreshConfig() {\n'
                    '    uint32_t oneTe = 1;\n'
                    '    PE_parse_boot_argn("zorn_dpu_1te", &oneTe, sizeof(oneTe));\n'
                    '    return oneTe ? uint32_t(ZornDpuAutoRefreshTransfer340::Mode::LiveOneTe)\n'
                    '                 : ZornK80AutorefreshPeriod347::Comparison;\n'
                    '}\n'
                    'template<class Port>\n'
                    'static bool zorn26StartAutoRefreshFromManual(Port &port, uint32_t to) {\n'
                    '    namespace P = ZornK80AutorefreshPeriod347;\n'
                    '    namespace Auto = ZornDpuAutoRefreshTransfer340;\n'
                    '    namespace Cmd = Auto::Cmd;\n'
                    '    uint32_t savedVsync = 0, config = 0, dsi = 0, te = 0;\n'
                    '    if (!P::liveConfig(to) || !port.lease() || !port.readIntf(P::TearSyncVsync, savedVsync) ||\n'
                    '        !(savedVsync & P::ExternalTe) || !port.readIntf(Cmd::AutoRefreshConfig, config) ||\n'
                    '        config != P::Manual || !port.readTear(Auto::TearEnable, te) || (te & Auto::TearDoneMask) ||\n'
                    '        !port.readDsi(Cmd::DsiInterrupt, dsi) || (dsi & (Cmd::DsiDoneEnabled | Cmd::DsiError))) return false;\n'
                    '    auto writeVerify = [&](uint32_t off, uint32_t value) {\n'
                    '        uint32_t readback = 0;\n'
                    '        return port.lease() && port.writeIntf(off, value) && port.readIntf(off, readback) && readback == value;\n'
                    '    };\n'
                    '    const uint32_t detached = savedVsync & ~P::ExternalTe;\n'
                    '    if (!writeVerify(P::TearSyncVsync, detached)) return false;\n'
                    '    if (!writeVerify(Cmd::AutoRefreshConfig, P::Manual)) return false;\n'
                    '    bool previousQuiet = false;\n'
                    '    uint32_t lastCounter = 0;\n'
                    '    const uint64_t start = port.nowUs();\n'
                    '    uint64_t last = start;\n'
                    '    bool drained = false;\n'
                    '    for (unsigned poll = 0; poll < P::DrainPolls; ++poll) {\n'
                    '        port.delayMs(P::DrainPollMs);\n'
                    '        const uint64_t now = port.nowUs();\n'
                    '        uint32_t verifyTe = 0, dsiStatus = 0, busy = 0, line = 0, counter = 0;\n'
                    '        if (now <= last || now - start > 50000 || !port.lease() ||\n'
                    '            !port.readIntf(P::TearSyncVsync, verifyTe) || verifyTe != detached ||\n'
                    '            !port.readIntf(Cmd::AutoRefreshConfig, config) || config != P::Manual ||\n'
                    '            !port.readIntf(Cmd::AutoRefreshStatus, busy) ||\n'
                    '            !port.readIntf(Auto::WriteLine, line) ||\n'
                    '            !port.readIntf(Cmd::InterfaceFrames, counter) ||\n'
                    '            !port.readDsi(Auto::DsiStatus, dsiStatus) ||\n'
                    '            !port.readDsi(Cmd::DsiInterrupt, dsi) || (dsi & (Cmd::DsiDoneEnabled | Cmd::DsiError))) return false;\n'
                    '        last = now;\n'
                    '        const bool quiet = !busy && !(dsiStatus & Auto::DsiCmdMdpBusy) && (!line || line >= ZORN_SCANOUT_HEIGHT);\n'
                    '        if (quiet && previousQuiet && lastCounter == counter) { drained = true; break; }\n'
                    '        lastCounter = counter;\n'
                    '        previousQuiet = quiet;\n'
                    '    }\n'
                    '    if (!drained) return false;\n'
                    '    if (!writeVerify(P::TearSyncVsync, savedVsync)) return false;\n'
                    '    return writeVerify(Cmd::AutoRefreshConfig, to);\n'
                    '}',
                )
                cad_body = checked_replace(
                    cad_body,
                    'bool (*clientActive)() = nullptr, bool admitOnCopy = false)',
                    'bool (*clientActive)() = nullptr, bool admitOnCopy = false, bool alreadyArmed = false)',
                )
                cad_body = checked_replace(
                    cad_body,
                    '    const auto entered = P::change(port, P::Inherited, P::Comparison);\n'
                    '    if (entered.state != P::State::Applied) return !entered.keepResources;\n'
                    '    // Keep the selected cadence for the available board lease. Leave time\n'
                    '    // for drain, original-mode readback and the independent post-release sample.\n'
                    '    const uint64_t armed = port.nowUs();\n'
                    '    const uint64_t budgetMs = armed < deadline && deadline - armed >= 3500000\n'
                    '        ? (deadline - armed - 3500000) / 1000 : 0;\n'
                    '    const unsigned holdMs = unsigned(budgetMs < 120000 ? budgetMs : 120000);\n'
                    '    if (activated) activated(armed, holdMs);\n'
                    '    bool observed = false;\n'
                    '    if (clientActive) {\n'
                    '        // The last complete one-second sample is reported. Reporting a sample\n'
                    '        // does not end ownership while a compositor client still needs scanout.\n'
                    '        while (clientActive()) {\n'
                    '            const uint64_t stamp = port.nowUs();\n'
                    '            if (stamp >= deadline || deadline - stamp < 4500000) break;\n'
                    '            uint32_t interval[S::Words]{};\n'
                    '            bool lateWindow = false;\n'
                    '            if (!S::sample(ordinary, interval, copy, P::Comparison, S::SampleMs, &lateWindow)) {\n'
                    '                // Both register snapshots and the lease survived a delayed wake.\n'
                    '                // Discard the timing observation and recheck the client and deadline.\n'
                    '                if (lateWindow) continue;\n'
                    '                break;\n'
                    '            }\n'
                    '            recordCadence570(interval);\n'
                    '            for (unsigned i = 0; i < S::Words; ++i) fast[i] = interval[i];\n'
                    '            observed = true;\n'
                    '        }\n'
                    '    } else {\n'
                    '        observed = holdMs >= S::SampleMs &&\n'
                    '            S::sample(ordinary, fast, copy, P::Comparison, holdMs);\n'
                    '    }\n'
                    '    if (!ordinary.valid || !ownsFront() || P::change(port, P::Comparison, P::Inherited).state != P::State::Applied)',
                    '    const uint32_t targetConfig = zorn26TargetAutoRefreshConfig();\n'
                    '    if (!alreadyArmed) {\n'
                    '        const auto entered = P::change(port, P::Inherited, targetConfig);\n'
                    '        if (entered.state != P::State::Applied) return !entered.keepResources;\n'
                    '    }\n'
                    '    const uint64_t armed = port.nowUs();\n'
                    '    const uint64_t budgetMs = armed < deadline && deadline - armed >= 3500000\n'
                    '        ? (deadline - armed - 3500000) / 1000 : 0;\n'
                    '    const unsigned holdMs = unsigned(budgetMs < 120000 ? budgetMs : 120000);\n'
                    '    if (activated) activated(armed, holdMs);\n'
                    '    bool observed = false;\n'
                    '    if (clientActive) {\n'
                    '        while (clientActive()) {\n'
                    '            const uint64_t stamp = port.nowUs();\n'
                    '            if (stamp >= deadline || deadline - stamp < 4500000) break;\n'
                    '            if (stamp >= 290000000ULL) {\n'
                    '                ordinary.delayMs(1000);\n'
                    '                if (!ordinary.valid || !ownsFront()) break;\n'
                    '                continue;\n'
                    '            }\n'
                    '            uint32_t interval[S::Words]{};\n'
                    '            bool lateWindow = false;\n'
                    '            if (!S::sample(ordinary, interval, copy, targetConfig, S::SampleMs, &lateWindow)) {\n'
                    '                if (lateWindow) continue;\n'
                    '                break;\n'
                    '            }\n'
                    '            recordCadence570(interval);\n'
                    '            for (unsigned i = 0; i < S::Words; ++i) fast[i] = interval[i];\n'
                    '            observed = true;\n'
                    '        }\n'
                    '    } else {\n'
                    '        observed = holdMs >= S::SampleMs &&\n'
                    '            S::sample(ordinary, fast, copy, targetConfig, holdMs);\n'
                    '    }\n'
                    '    if (alreadyArmed || !ordinary.valid || !ownsFront() || P::change(port, targetConfig, P::Inherited).state != P::State::Applied)',
                )
                cad_body = checked_replace(
                    cad_body,
                    '                return p.lease() && p.readIntf(ZornDpuCommandTransfer339::AutoRefreshConfig, config) &&\n'
                    '                    config == P::Comparison && p.readIntf(ZornDpuCommandTransfer339::InterfaceFrames, frames);',
                    '                return p.lease() && p.readIntf(ZornDpuCommandTransfer339::AutoRefreshConfig, config) &&\n'
                    '                    P::liveConfig(config) && p.readIntf(ZornDpuCommandTransfer339::InterfaceFrames, frames);',
                )
                cad_body = checked_replace(
                    cad_body,
                    '            if (!ordinaryWindow474(__atomic_load_n(&publication, __ATOMIC_ACQUIRE),\n'
                    '                                   mach_absolute_time(), deadline, reserve) ||\n'
                    '                ordinaryCopySnapshot474() < readyCopy || !readGeometry(original)) return false;\n'
                    '            auto ownsFront = [&] {\n'
                    '                uint32_t current[G::Words]{};\n'
                    '                return zorn26_native_writer_ready527(writer) &&\n'
                    '                    __atomic_load_n(&publication, __ATOMIC_ACQUIRE) == 1 &&\n'
                    '                    readGeometry(current) && !memcmp(current, original, sizeof(current));\n'
                    '            };',
                    '            if (!ordinaryWindow474(__atomic_load_n(&publication, __ATOMIC_ACQUIRE),\n'
                    '                                   mach_absolute_time(), deadline, reserve) ||\n'
                    '                ordinaryCopySnapshot474() < readyCopy || !readGeometry(original)) return false;\n'
                    '            original[0] = G::Observed;\n'
                    '            bool qseedActive = false;\n'
                    '            ZornQseedScanout::Configuration scaledQseed{}, origQseed{};\n'
                    '            IOMemoryMap *qseedBackMap = nullptr;\n'
                    '            uint32_t wantQseed = 1;\n'
                    '            PE_parse_boot_argn("zorn_dpu_qseed", &wantQseed, sizeof(wantQseed));\n'
                    '            if (wantQseed && clientMayOwn) {\n'
                    '                namespace Q = ZornQseedRoundTrip;\n'
                    '                namespace C = ZornDpuCommandTransfer339;\n'
                    '                __atomic_store_n(&zorn_dpu_qseed_state, 1u, __ATOMIC_RELAXED);\n'
                    '                uint32_t mapWords[ZornScanoutAlias345::Words]{};\n'
                    '                uint32_t backCacheOpt = 0;\n'
                    '                ZornScanoutAlias345::observe(mapWords, &qseedBackMap, &backCacheOpt);\n'
                    '                if (!qseedBackMap || !qseedBackMap->getVirtualAddress() ||\n'
                    '                    backCacheOpt != kIOMapWriteCombineCache) {\n'
                    '                    __atomic_store_n(&zorn_dpu_qseed_state, 12u, __ATOMIC_RELAXED);\n'
                    '                    if (qseedBackMap) { qseedBackMap->release(); qseedBackMap = nullptr; }\n'
                    '                } else if (!buildQseedK80478(original, qseedBackMap->getLength(), scaledQseed) ||\n'
                    '                           !Q::snapshot(port, scaledQseed, origQseed) ||\n'
                    '                           !Q::matches(port, origQseed)) {\n'
                    '                    __atomic_store_n(&zorn_dpu_qseed_state, 11u, __ATOMIC_RELAXED);\n'
                    '                    qseedBackMap->release(); qseedBackMap = nullptr;\n'
                    '                } else if (!zorn26_qseed_seed_logical_back(writer,\n'
                    '                               reinterpret_cast<uint8_t *>(qseedBackMap->getVirtualAddress()))) {\n'
                    '                    __atomic_store_n(&zorn_dpu_qseed_state, 13u, __ATOMIC_RELAXED);\n'
                    '                    qseedBackMap->release(); qseedBackMap = nullptr;\n'
                    '                } else {\n'
                    '                    __atomic_store_n(&zorn_dpu_qseed_state, 4u, __ATOMIC_RELAXED);\n'
                    '                    const auto toManual = P::change(port, P::Inherited, P::Manual, true);\n'
                    '                    if (toManual.state != P::State::Applied) {\n'
                    '                        __atomic_store_n(&zorn_dpu_qseed_state, 14u, __ATOMIC_RELAXED);\n'
                    '                        qseedBackMap->release(); qseedBackMap = nullptr;\n'
                    '                        if (toManual.keepResources) {\n'
                    '                            out[R::Retain] = 1; port.mmio.retainControllerMappings(); return true;\n'
                    '                        }\n'
                    '                    } else {\n'
                    '                        struct QTransition { Port &p; const ZornQseedScanout::Configuration &from, &to; } tr{port, origQseed, scaledQseed};\n'
                    '                        port.scaleContext = &tr;\n'
                    '                        port.programScale = [](void *ctx) {\n'
                    '                            auto &st = *static_cast<QTransition *>(ctx);\n'
                    '                            if (!Q::matches(st.p, st.from)) return false;\n'
                    '                            for (const auto &pipe : st.to.pipes)\n'
                    '                                for (const auto &reg : pipe)\n'
                    '                                    if (!st.p.writeScale(reg.offset, reg.value)) return false;\n'
                    '                            return Q::matches(st.p, st.to);\n'
                    '                        };\n'
                    '                        uint32_t xfer[C::Words]{};\n'
                    '                        C::Timing timing{};\n'
                    '                        C::run(port, ZORN_SCANOUT_FRONT, ZORN_SCANOUT_STRIDE, xfer,\n'
                    '                               {ZORN_SCANOUT_BACK, P::Manual, 0, &timing, nullptr, nullptr});\n'
                    '                        port.programScale = nullptr;\n'
                    '                        port.scaleContext = nullptr;\n'
                    '                        if (xfer[C::Status] != C::TransferObserved || xfer[C::Retain] || !Q::matches(port, scaledQseed)) {\n'
                    '                            __atomic_store_n(&zorn_dpu_qseed_state, 100u + xfer[C::Status], __ATOMIC_RELAXED);\n'
                    '                            if (!xfer[C::Retain] && Q::matches(port, origQseed) &&\n'
                    '                                P::change(port, P::Manual, P::Inherited, true).state == P::State::Applied) {\n'
                    '                                qseedBackMap->release(); qseedBackMap = nullptr;\n'
                    '                            } else {\n'
                    '                                out[R::Retain] = 1; port.mmio.retainControllerMappings(); return true;\n'
                    '                            }\n'
                    '                        } else if (!zorn26StartAutoRefreshFromManual(port, zorn26TargetAutoRefreshConfig())) {\n'
                    '                            __atomic_store_n(&zorn_dpu_qseed_state, 16u, __ATOMIC_RELAXED);\n'
                    '                            out[R::Retain] = 1; port.mmio.retainControllerMappings(); return true;\n'
                    '                        } else {\n'
                    '                            zorn26_qseed_set_logical_target(writer,\n'
                    '                                reinterpret_cast<uint8_t *>(qseedBackMap->getVirtualAddress()));\n'
                    '                            qseedActive = true;\n'
                    '                            __atomic_store_n(&zorn_dpu_qseed_state, 7u, __ATOMIC_RELAXED);\n'
                    '                        }\n'
                    '                    }\n'
                    '                }\n'
                    '            }\n'
                    '            auto ownsFront = [&] {\n'
                    '                if (!zorn26_native_writer_ready527(writer) ||\n'
                    '                    __atomic_load_n(&publication, __ATOMIC_ACQUIRE) != 1) return false;\n'
                    '                if (qseedActive) {\n'
                    '                    uint32_t a0 = 0, a1 = 0;\n'
                    '                    return port.lease() && port.readMdp(T::Cmd::Vig0Source, a0) && a0 == ZORN_SCANOUT_BACK &&\n'
                    '                        port.readMdp(T::Cmd::Vig1Source, a1) && a1 == ZORN_SCANOUT_BACK &&\n'
                    '                        ZornQseedRoundTrip::matches(port, scaledQseed);\n'
                    '                }\n'
                    '                uint32_t current[G::Words]{};\n'
                    '                return readGeometry(current) && !memcmp(current, original, sizeof(current));\n'
                    '            };',
                )
                cad_body = checked_replace(
                    cad_body,
                    '                }, zorn26_display_client_active533, clientMayOwn);',
                    '                }, zorn26_display_client_active533, clientMayOwn, qseedActive);',
                )
                cad_body = checked_replace(
                    cad_body,
                    '    out[R::Status] = R::RouteUnavailable;\n'
                    '    const uint32_t address = held[H::GopAddress], stride = held[H::GopStride];',
                    '    __atomic_store_n(&zorn_dpu_qseed_state, 20u, __ATOMIC_RELAXED);\n'
                    '    out[R::Status] = R::RouteUnavailable;\n'
                    '    const uint32_t address = held[H::GopAddress], stride = held[H::GopStride];',
                )
                cad_body = checked_replace(
                    cad_body,
                    '    if (!readyCopy) return;',
                    '    if (!readyCopy) { __atomic_store_n(&zorn_dpu_qseed_state, 23u, __ATOMIC_RELAXED); return; }',
                )
                cad_body = checked_replace(
                    cad_body,
                    '        if (!port.lease() || !port.readMdp(0, dpu) || dpu != 0xa0000000 ||\n'
                    '            !port.readDsi(0, dsi) || dsi != 0x20080000 ||\n'
                    '            !port.readDsi(4, dsiControl) || dsiControl != 0x1f5 ||\n'
                    '            !port.readDsi(0xa8, dsiLaneStatus) || (dsiLaneStatus & 0x1f1f) != 0x1f1f ||\n',
                    '        bool dsiStopOk = false;\n'
                    '        for (unsigned laneTry = 0; laneTry < 25; ++laneTry) {\n'
                    '            if (port.readDsi(0xa8, dsiLaneStatus) && (dsiLaneStatus & 0x1f1f) == 0x1f1f) {\n'
                    '                dsiStopOk = true;\n'
                    '                break;\n'
                    '            }\n'
                    '            port.delayMs(1);\n'
                    '        }\n'
                    '        if (!port.lease() || !port.readMdp(0, dpu) || dpu != 0xa0000000 ||\n'
                    '            !port.readDsi(0, dsi) || dsi != 0x20080000 ||\n'
                    '            !port.readDsi(4, dsiControl) || dsiControl != 0x1f5 ||\n'
                    '            !dsiStopOk ||\n',
                )
                cad_body = checked_replace(
                    cad_body,
                    '            !port.readMdp(Vig1Stride, stride1) || (stride1 & 0xffff) != stride) return;',
                    '            !port.readMdp(Vig1Stride, stride1) || (stride1 & 0xffff) != stride) { __atomic_store_n(&zorn_dpu_qseed_state, 24u, __ATOMIC_RELAXED); return; }',
                )
                cad_body = checked_replace(
                    cad_body,
                    '    if (!port.lease() || !port.readIntf(P::TearSyncVsync, vsync) || !(vsync & P::ExternalTe)) return;',
                    '    if (!port.lease() || !port.readIntf(P::TearSyncVsync, vsync) || !(vsync & P::ExternalTe)) { __atomic_store_n(&zorn_dpu_qseed_state, 26u, __ATOMIC_RELAXED); return; }',
                )
                cad_body = checked_replace(
                    cad_body,
                    '    if (ordinaryCopySnapshot474() < readyCopy ||\n'
                    '        !ordinaryWindow474(__atomic_load_n(&publication, __ATOMIC_ACQUIRE),\n'
                    '                           mach_absolute_time(), deadline, reserve)) return;\n'
                    '    if (!autonomous) {',
                    '    if (ordinaryCopySnapshot474() < readyCopy ||\n'
                    '        !ordinaryWindow474(__atomic_load_n(&publication, __ATOMIC_ACQUIRE),\n'
                    '                           mach_absolute_time(), deadline, reserve)) { __atomic_store_n(&zorn_dpu_qseed_state, 27u, __ATOMIC_RELAXED); return; }\n'
                    '    if (!autonomous) {',
                )
                cad_body = checked_replace(
                    cad_body,
                    '        out[R::Status] = R::WriterUnavailable;\n'
                    '        zorn26_with_native_writer527(',
                    '        __atomic_store_n(&zorn_dpu_qseed_state, 28u, __ATOMIC_RELAXED);\n'
                    '        out[R::Status] = R::WriterUnavailable;\n'
                    '        zorn26_with_native_writer527(',
                )
            new_source.write_text(cad_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1310-ZornGen7AppIo26.cpo' and args.zorn_perf_dvfs:
            aio_body = 'extern "C" volatile unsigned int zorn_direct_wc_enabled;\n' + checked_replace(
                original.read_text(),
                '    view.descriptor->retain();*out=view.descriptor;*options=kIOMapAnywhere|kIOMapWriteCombineCache;return done(kIOReturnSuccess);',
                '    view.descriptor->retain();*out=view.descriptor;*options=kIOMapAnywhere|(zorn_direct_wc_enabled?kIOMapWriteCombineCache:kIOMapCopybackCache);return done(kIOReturnSuccess);',
            )
            new_source.write_text(aio_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1096-MiniIOMobileFramebuffer.cpo' and args.zorn_perf_dvfs:
            fb_body = original.read_text()
            fb_body = checked_replace(
                fb_body,
                'static TUNABLE(uint32_t, gThreads, "fb_threads", 3);',
                'static TUNABLE(uint32_t, gThreads, "fb_threads", 6);\n'
                'static TUNABLE(uint32_t, gZornFbCoh, "zorn_fb_coh", 1);\n'
                'static TUNABLE(uint32_t, gZornFbWc, "zorn_fb_wc", 1);\n'
                'extern "C" volatile uint32_t zorn_direct_io_coherent;\n'
                'extern "C" volatile uint32_t zorn_direct_coherent_import_fallbacks;\n'
                'extern "C" void zorn26_gpu_signal_display_wait(void);\n'
                'extern "C" { volatile uint32_t zorn_fb_coh_skips = 0; volatile uint32_t zorn_fb_active_threads = 0; volatile uint32_t zorn_fb_wc_active = 0; }',
            )
            fb_body = checked_replace(
                fb_body,
                'static TUNABLE(uint32_t, gQueue, "fb_queue", 1);',
                'static TUNABLE(uint32_t, gQueue, "fb_queue", 2);',
            )
            fb_body = checked_replace(
                fb_body,
                '\tuint8_t *       fBase;                  /* the boot framebuffer: the panel */',
                '\tuint8_t *       fBase;                  /* the boot framebuffer: the panel */\n'
                '\tIOMemoryMap *   fZornWcMap = nullptr;\n'
                '\tuint8_t *       fZornWcBase = nullptr;\n'
                '\tuint8_t *       fZornPermLogicalBase = nullptr;\n'
                '\tbool            fZornPermLogical = false;',
            )
            fb_body = checked_replace(
                fb_body,
                'extern "C" void zorn26_with_native_writer527(uint32_t *phase,',
                'extern "C" bool zorn26_qseed_seed_logical_back(void *writer, uint8_t *backBase) {\n'
                '    auto *fb = static_cast<IOMobileFramebuffer *>(writer);\n'
                '    if (!fb || fb != gFramebuffer || !backBase || !fb->fBase ||\n'
                '        fb->fWidth != ZornLogicalScanout480::Width ||\n'
                '        fb->fHeight != ZornLogicalScanout480::Height ||\n'
                '        fb->fRowBytes != ZORN_SCANOUT_STRIDE) return false;\n'
                '    ZornLogicalScanout480::seedFromNative(backBase, fb->fBase);\n'
                '    __asm__ volatile("dsb sy" ::: "memory");\n'
                '    return true;\n'
                '}\n'
                'extern "C" void zorn26_qseed_set_logical_target(void *writer, uint8_t *backBase) {\n'
                '    auto *fb = static_cast<IOMobileFramebuffer *>(writer);\n'
                '    if (!fb || fb != gFramebuffer) return;\n'
                '    fb->fZornPermLogicalBase = backBase;\n'
                '    fb->fZornPermLogical = (backBase != nullptr);\n'
                '}\n'
                'extern "C" void zorn26_with_native_writer527(uint32_t *phase,',
            )
            fb_body = checked_replace(
                fb_body,
                '\tfPanelWidth = vinfo.v_width;\n'
                '\tfPanelHeight = vinfo.v_height;\n'
                '\tfRowBytes = vinfo.v_rowbytes;',
                '\tfPanelWidth = vinfo.v_width;\n'
                '\tfPanelHeight = vinfo.v_height;\n'
                '\tfRowBytes = vinfo.v_rowbytes;\n'
                '\tif (gZornFbWc && vinfo.v_physaddr && !(vinfo.v_physaddr & (PAGE_SIZE - 1))) {\n'
                '\t\tconst size_t fbBytes = size_t(fRowBytes) * size_t(fPanelHeight);\n'
                '\t\tconst size_t mapBytes = (fbBytes + PAGE_SIZE - 1) & ~size_t(PAGE_SIZE - 1);\n'
                '\t\tif (fbBytes && mapBytes >= fbBytes) {\n'
                '\t\t\tauto *wcDesc = IOMemoryDescriptor::withPhysicalAddress(\n'
                '\t\t\t    vinfo.v_physaddr, mapBytes, kIODirectionInOut | kIOMemoryMapperNone);\n'
                '\t\t\tif (wcDesc) {\n'
                '\t\t\t\tauto *wcMap = wcDesc->createMappingInTask(\n'
                '\t\t\t\t    kernel_task, 0, kIOMapAnywhere | kIOMapWriteCombineCache, 0, mapBytes);\n'
                '\t\t\t\twcDesc->release();\n'
                '\t\t\t\tif (wcMap) {\n'
                '\t\t\t\t\tconst auto wcVa = wcMap->getVirtualAddress();\n'
                '\t\t\t\t\tconst auto wcAttr = wcMap->getMapOptions() & kIOMapCacheMask;\n'
                '\t\t\t\t\tbool wcOk = (wcAttr == kIOMapWriteCombineCache) && wcVa && !(wcVa & (PAGE_SIZE - 1)) &&\n'
                '\t\t\t\t\t    wcMap->getLength() >= fbBytes &&\n'
                '\t\t\t\t\t    kvtophys(wcVa + fbBytes - 1) == vinfo.v_physaddr + fbBytes - 1;\n'
                '\t\t\t\t\tfor (size_t off = 0; wcOk && off < fbBytes; off += PAGE_SIZE) {\n'
                '\t\t\t\t\t\tif (kvtophys(wcVa + off) != vinfo.v_physaddr + off) wcOk = false;\n'
                '\t\t\t\t\t}\n'
                '\t\t\t\t\tif (wcOk) {\n'
                '\t\t\t\t\t\tfZornWcMap = wcMap;\n'
                '\t\t\t\t\t\tfZornWcBase = reinterpret_cast<uint8_t *>(wcVa);\n'
                '\t\t\t\t\t\t__atomic_store_n(&zorn_fb_wc_active, 1u, __ATOMIC_RELEASE);\n'
                '\t\t\t\t\t} else {\n'
                '\t\t\t\t\t\twcMap->release();\n'
                '\t\t\t\t\t}\n'
                '\t\t\t\t}\n'
                '\t\t\t}\n'
                '\t\t}\n'
                '\t}',
            )
            fb_body = checked_replace(
                fb_body,
                'static inline void\n'
                'copyLogicalRow481(const uint8_t *src, uint32_t *target, uint32_t count)\n'
                '{\n'
                '    auto *out = static_cast<volatile uint32_t *>(target);\n'
                '    for (uint32_t pixel = 0; pixel < count; ++pixel) {\n'
                '        uint32_t value;\n'
                '        __builtin_memcpy(&value, src + size_t(pixel) * sizeof(value), sizeof(value));\n'
                '        out[pixel] = value;\n'
                '    }\n'
                '}\n'
                '\n'
                'static inline void\n'
                'copyFilteredRow(const uint32_t *from, uint32_t *out, uint32_t n)\n'
                '{\n'
                '    // The target may use a Device or write-combining alias. Issue only\n'
                '    // naturally aligned stores, including a clipped odd start or end.\n'
                '    uint32_t i = 0;\n'
                '    if (n && (reinterpret_cast<uintptr_t>(out) & 7)) {\n'
                '        *static_cast<volatile uint32_t *>(out) = from[0];\n'
                '        ++i;\n'
                '    }\n'
                '    for (; n - i >= 2; i += 2) {\n'
                '        uint64_t pair;\n'
                '        __builtin_memcpy(&pair, from + i, sizeof(pair));\n'
                '        *reinterpret_cast<volatile uint64_t *>(out + i) = pair;\n'
                '    }\n'
                '    if (i < n) static_cast<volatile uint32_t *>(out)[i] = from[i];\n'
                '}\n'
                '\n'
                'static inline void\n'
                'fillFlatSpan(uint32_t *out, uint32_t pixel, uint32_t count)\n'
                '{\n'
                '    // The scanout alias permits naturally aligned 32- and 64-bit stores.\n'
                '    uint32_t i = 0;\n'
                '    if (count && (reinterpret_cast<uintptr_t>(out) & 7)) {\n'
                '        static_cast<volatile uint32_t *>(out)[0] = pixel;\n'
                '        ++i;\n'
                '    }\n'
                '    const uint64_t pair = uint64_t(pixel) | (uint64_t(pixel) << 32);\n'
                '    for (; count - i >= 2; i += 2)\n'
                '        *reinterpret_cast<volatile uint64_t *>(out + i) = pair;\n'
                '    if (i < count) static_cast<volatile uint32_t *>(out)[i] = pixel;\n'
                '}',
                'static inline void copyFilteredRow(const uint32_t *from, uint32_t *out, uint32_t n);\n'
                'static inline void\n'
                'copyLogicalRow481(const uint8_t *src, uint32_t *target, uint32_t count)\n'
                '{\n'
                '    copyFilteredRow(reinterpret_cast<const uint32_t *>(src), target, count);\n'
                '}\n'
                '\n'
                'static inline void\n'
                'copyFilteredRow(const uint32_t *from, uint32_t *out, uint32_t n)\n'
                '{\n'
                '    uint32_t i = 0;\n'
                '    if (n && (reinterpret_cast<uintptr_t>(out) & 7)) {\n'
                '        *static_cast<volatile uint32_t *>(out) = from[0];\n'
                '        ++i;\n'
                '    }\n'
                '    if (n - i >= 2 && (reinterpret_cast<uintptr_t>(out + i) & 15)) {\n'
                '        uint64_t pair;\n'
                '        __builtin_memcpy(&pair, from + i, sizeof(pair));\n'
                '        *reinterpret_cast<volatile uint64_t *>(out + i) = pair;\n'
                '        i += 2;\n'
                '    }\n'
                '    for (; n - i >= 16; i += 16) {\n'
                '        uint64_t w[8];\n'
                '        __builtin_memcpy(w, from + i, sizeof(w));\n'
                '        auto *dst = reinterpret_cast<uint64_t *>(out + i);\n'
                '        __asm__ volatile(\n'
                '            "stp %0, %1, [%8, #0]\\n"\n'
                '            "stp %2, %3, [%8, #16]\\n"\n'
                '            "stp %4, %5, [%8, #32]\\n"\n'
                '            "stp %6, %7, [%8, #48]\\n"\n'
                '            :: "r"(w[0]), "r"(w[1]), "r"(w[2]), "r"(w[3]),\n'
                '               "r"(w[4]), "r"(w[5]), "r"(w[6]), "r"(w[7]), "r"(dst)\n'
                '            : "memory");\n'
                '    }\n'
                '    for (; n - i >= 2; i += 2) {\n'
                '        uint64_t pair;\n'
                '        __builtin_memcpy(&pair, from + i, sizeof(pair));\n'
                '        *reinterpret_cast<volatile uint64_t *>(out + i) = pair;\n'
                '    }\n'
                '    if (i < n) static_cast<volatile uint32_t *>(out)[i] = from[i];\n'
                '}\n'
                '\n'
                'static inline void\n'
                'fillFlatSpan(uint32_t *out, uint32_t pixel, uint32_t count)\n'
                '{\n'
                '    uint32_t i = 0;\n'
                '    if (count && (reinterpret_cast<uintptr_t>(out) & 7)) {\n'
                '        static_cast<volatile uint32_t *>(out)[0] = pixel;\n'
                '        ++i;\n'
                '    }\n'
                '    const uint64_t pair = uint64_t(pixel) | (uint64_t(pixel) << 32);\n'
                '    if (count - i >= 2 && (reinterpret_cast<uintptr_t>(out + i) & 15)) {\n'
                '        *reinterpret_cast<volatile uint64_t *>(out + i) = pair;\n'
                '        i += 2;\n'
                '    }\n'
                '    for (; count - i >= 16; i += 16) {\n'
                '        auto *dst = reinterpret_cast<uint64_t *>(out + i);\n'
                '        __asm__ volatile(\n'
                '            "stp %0, %0, [%1, #0]\\n"\n'
                '            "stp %0, %0, [%1, #16]\\n"\n'
                '            "stp %0, %0, [%1, #32]\\n"\n'
                '            "stp %0, %0, [%1, #48]\\n"\n'
                '            :: "r"(pair), "r"(dst) : "memory");\n'
                '    }\n'
                '    for (; count - i >= 2; i += 2)\n'
                '        *reinterpret_cast<volatile uint64_t *>(out + i) = pair;\n'
                '    if (i < count) static_cast<volatile uint32_t *>(out)[i] = pixel;\n'
                '}',
            )
            fb_body = checked_replace(
                fb_body,
                '            if (outcome298.waitingOnProducer) zorn_gen7_present_wait_progress384(progressEpoch);',
                '            if (outcome298.waitingOnProducer) {\n'
                '                zorn26_gpu_signal_display_wait();\n'
                '                zorn_gen7_present_wait_progress384(progressEpoch);\n'
                '            }',
            )
            fb_body = checked_replace(
                fb_body,
                '    uint8_t *target = fBase;\n'
                '#if defined(ZORN_IOS26)\n'
                '    if (!live && nativeScan535.read) nativeScan535.sample(this, fBase, false);\n'
                '    const bool logical = live && live->logical;',
                '    const bool permLogical = !live && fZornPermLogical && fZornPermLogicalBase;\n'
                '    uint8_t *target = live ? fBase : (permLogical ? fZornPermLogicalBase : (fZornWcBase ? fZornWcBase : fBase));\n'
                '#if defined(ZORN_IOS26)\n'
                '    if (!live && nativeScan535.read) nativeScan535.sample(this, fBase, false);\n'
                '    const bool logical = (live && live->logical) || permLogical;',
            )
            fb_body = checked_replace(
                fb_body,
                '    const auto drawUptime = logical ? zornDisplayUptimeUs348(drawStarted) : 0;\n'
                '    const bool cleanLogical = logical && ZornSustainedScanout400::unmarked(',
                '    const auto drawUptime = (live && logical) ? zornDisplayUptimeUs348(drawStarted) : 0;\n'
                '    const bool cleanLogical = live && logical && ZornSustainedScanout400::unmarked(',
            )
            fb_body = checked_replace(
                fb_body,
                '                if (logical) opticalSlot486(targetAddress).valid = false;',
                '                if (live && logical) opticalSlot486(targetAddress).valid = false;',
            )
            fb_body = checked_replace(
                fb_body,
                '\t\t\tconst bool seeded = logical && !live->logicalPresented;',
                '\t\t\tconst bool seeded = live && logical && !live->logicalPresented;',
            )
            fb_body = checked_replace(
                fb_body,
                '\tthread_call_enter_delayed(fVSyncCall, fVSyncTime);',
                '\tthread_call_enter_delayed_with_leeway(fVSyncCall, NULL, fVSyncTime, TIMEOUT_NO_LEEWAY, THREAD_CALL_DELAY_SYS_CRITICAL);',
            )
            fb_body = checked_replace(
                fb_body,
                'static TUNABLE(uint32_t, gOnTheBeat, "fb_beat", 1);',
                'static TUNABLE(uint32_t, gOnTheBeat, "fb_beat", 0);',
            )
            fb_body = checked_replace(
                fb_body,
                '    const size_t stride = surface->info.bytesPerRow;\n'
                '    if (plan.count == 1) {',
                '    const size_t stride = surface->info.bytesPerRow;\n'
                '    if (gZornFbCoh && __atomic_load_n(&zorn_direct_io_coherent, __ATOMIC_ACQUIRE) == 2u &&\n'
                '        __atomic_load_n(&zorn_direct_coherent_import_fallbacks, __ATOMIC_ACQUIRE) == 0u) {\n'
                '        for (unsigned i = 0; i < plan.count; ++i) {\n'
                '            const auto rows = plan.ranges[i];\n'
                '            if (rows.first >= rows.end || rows.end > surface->info.height) return false;\n'
                '            HoujiSurfaceCacheRange region;\n'
                '            if (!houji_surface_cache_range(cache.base, cache.capacity, cache.span.address + rows.first * stride,\n'
                '                                           (rows.end - rows.first) * stride, line, &region)) return false;\n'
                '        }\n'
                '        __asm__ volatile("dsb ish" ::: "memory");\n'
                '        __atomic_fetch_add(&zorn_fb_coh_skips, 1u, __ATOMIC_RELAXED);\n'
                '        return true;\n'
                '    }\n'
                '    if (plan.count == 1) {',
            )
            fb_body = checked_replace(
                fb_body,
                '\tfor (unsigned i = 0; i + 1 < fThreads; i++) {\n'
                '\t\tif (kernel_thread_start(&IOMobileFramebuffer::helperMain, this, &thread) != KERN_SUCCESS) {\n'
                '\t\t\tfThreads = i + 1;\n'
                '\t\t\tbreak;\n'
                '\t\t}\n'
                '\t\tthread_set_thread_name(thread, "frames to the panel: a helper");\n'
                '\t\tthread_deallocate(thread);\n'
                '\t}\n'
                '#endif',
                '\tfor (unsigned i = 0; i + 1 < fThreads; i++) {\n'
                '\t\tif (kernel_thread_start(&IOMobileFramebuffer::helperMain, this, &thread) != KERN_SUCCESS) {\n'
                '\t\t\tfThreads = i + 1;\n'
                '\t\t\tbreak;\n'
                '\t\t}\n'
                '\t\tthread_set_thread_name(thread, "frames to the panel: a helper");\n'
                '\t\tthread_deallocate(thread);\n'
                '\t}\n'
                '\t__atomic_store_n(&zorn_fb_active_threads, fThreads, __ATOMIC_RELEASE);\n'
                '#endif',
            )
            fb_body = checked_replace(
                fb_body,
                'static TUNABLE(uint32_t, gScaledStage408, "fb_stage_scaled", 1);',
                'static TUNABLE(uint32_t, gScaledStage408, "fb_stage_scaled", 0);',
            )
            fb_body = checked_replace(
                fb_body,
                '    volatile uint32_t *scanout = out;\n'
                '    uint32_t done = lead;\n'
                '    while (done + 32 <= n && uint32_t(position) + done + 32 < 1440) {\n'
                '        const uint32_t first = (uint32_t(position) + done - 1) / 32 * 25;\n'
                '        // The contiguous inputs of a phase block are shared by neighboring\n'
                '        // outputs. Keep expanded channel lanes in registers for four outputs.\n'
                '#pragma clang loop unroll(full)\n'
                '        for (unsigned group = 0; group < 8; ++group) {\n'
                '            const unsigned phase = 172 + 800 * group;\n'
                '            const unsigned base = phase / 256;\n'
                '            constexpr uint64_t mask = UINT64_C(0x00ff00ff00ff00ff);\n'
                '            uint64_t lanes[5];\n'
                '#pragma clang loop unroll(full)\n'
                '            for (unsigned j = 0; j <= (phase + 600) / 256 + 1 - base; ++j) {\n'
                '                const uint64_t p = from[first + base + j];\n'
                '                lanes[j] = (p | (p << 24)) & mask;\n'
                '            }\n'
                '#pragma clang loop unroll(full)\n'
                '            for (unsigned j = 0; j < 4; ++j) {\n'
                '                const unsigned at = phase + 200 * j;\n'
                '                const unsigned c = at / 256 - base;\n'
                '                const uint64_t l = lanes[c], r = lanes[c+1];\n'
                '                const uint64_t m = (((l << 8) + (r-l)*(at % 256)) >> 8) & mask;\n'
                '                scanout[done + 4*group + j] = uint32_t(m | (m >> 24));\n'
                '            }\n'
                '        }\n'
                '        done += 32;\n'
                '    }',
                '    uint32_t done = lead;\n'
                '    while (done + 32 <= n && uint32_t(position) + done + 32 < 1440) {\n'
                '        const uint32_t first = (uint32_t(position) + done - 1) / 32 * 25;\n'
                '        uint32_t block[32];\n'
                '#pragma clang loop unroll(full)\n'
                '        for (unsigned group = 0; group < 8; ++group) {\n'
                '            const unsigned phase = 172 + 800 * group;\n'
                '            const unsigned base = phase / 256;\n'
                '            constexpr uint64_t mask = UINT64_C(0x00ff00ff00ff00ff);\n'
                '            uint64_t lanes[5];\n'
                '#pragma clang loop unroll(full)\n'
                '            for (unsigned j = 0; j <= (phase + 600) / 256 + 1 - base; ++j) {\n'
                '                const uint64_t p = from[first + base + j];\n'
                '                lanes[j] = (p | (p << 24)) & mask;\n'
                '            }\n'
                '#pragma clang loop unroll(full)\n'
                '            for (unsigned j = 0; j < 4; ++j) {\n'
                '                const unsigned at = phase + 200 * j;\n'
                '                const unsigned c = at / 256 - base;\n'
                '                const uint64_t l = lanes[c], r = lanes[c+1];\n'
                '                const uint64_t m = (((l << 8) + (r-l)*(at % 256)) >> 8) & mask;\n'
                '                block[4*group + j] = uint32_t(m | (m >> 24));\n'
                '            }\n'
                '        }\n'
                '        copyFilteredRow(block, out + done, 32);\n'
                '        done += 32;\n'
                '    }',
            )
            new_source.write_text(fb_body)
            cmd.extend(['-iquote', str(original.parent), '-DZORN_IOS26_FB_DEFAULT_HZ=120'])
        if obj.name == '1245-ZornGen7RegisterMaps26.cpo' and args.zorn_perf_dvfs:
            rm_body = original.read_text()
            rm_body = checked_replace(
                rm_body,
                '#include <IOKit/IOLib.h>',
                '#include <IOKit/IOLib.h>\n#include <kern/thread.h>',
            )
            rm_body = checked_replace(
                rm_body,
                '    Result result;GpuBusStopResult gpuBusStop{};bool accessBusy=false;',
                '    Result result;GpuBusStopResult gpuBusStop{};bool accessBusy=false;thread_t accessOwner=THREAD_NULL;',
            )
            rm_body = checked_replace(
                rm_body,
                '    IOLockLock(gate_);\n'
                '    if (!s.result.mapsReady || s.accessBusy) {\n'
                '        const int refusal = s.accessBusy ? FHR_BUSY : FHR_NOT_AVAILABLE;\n'
                '        IOLockUnlock(gate_);\n'
                '        return refusal;\n'
                '    }',
                '    IOLockLock(gate_);\n'
                '    const thread_t self = current_thread();\n'
                '    while (s.result.mapsReady && s.accessBusy && s.accessOwner != self) {\n'
                '        (void)IOLockSleep(gate_, &s.accessBusy, THREAD_UNINT);\n'
                '    }\n'
                '    if (!s.result.mapsReady || s.accessBusy) {\n'
                '        const int refusal = s.accessBusy ? FHR_BUSY : FHR_NOT_AVAILABLE;\n'
                '        IOLockUnlock(gate_);\n'
                '        return refusal;\n'
                '    }',
            )
            rm_body = checked_replace(
                rm_body,
                '    s.accessBusy = true; // Mutation reentry refuses; no gate spans callouts.',
                '    s.accessBusy = true; s.accessOwner = self; // Cross-thread waits; same-thread reentry refuses.',
            )
            rm_body = checked_replace(
                rm_body,
                '    IOLockLock(gate_);\n'
                '    s.accessBusy = false;\n'
                '    IOLockUnlock(gate_);',
                '    IOLockLock(gate_);\n'
                '    s.accessBusy = false;\n'
                '    s.accessOwner = THREAD_NULL;\n'
                '    IOLockWakeup(gate_, &s.accessBusy, false);\n'
                '    IOLockUnlock(gate_);',
            )
            rm_body = checked_replace(
                rm_body,
                '    const bool allowed=write?(word==0x1f994 || word==0x1f991 || word==0x1f986):\n'
                '        (word==0x1f980 || word==0x1f992 || word==0x1f81c || word==0x1f8d0 || word==0x1f996);',
                '    const bool allowed=write?(word==0x1f994 || word==0x1f991 || word==0x1f986 || word==0x1f840 || word==0x1f841):\n'
                '        (word==0x1f980 || word==0x1f992 || word==0x1f81c || word==0x1f8d0 || word==0x1f996 ||\n'
                '         word==0x1f840 || word==0x1f841 || word==0x1f844 || word==0x1f845);',
            )
            rm_body = checked_replace(
                rm_body,
                '    const bool config=word==0x800 || word==0x801 || word==0x802 || word==0x804 || word==0x805 || word==0xa98 || word==0xa99 || word==0x807 || word==0x808;',
                '    const bool config=word==0x800 || word==0x801 || word==0x802 || word==0x804 || word==0x805 || word==0xa98 || word==0xa99 || word==0x807 || word==0x808 || word==0x3c01 || word==0x3c02;',
            )
            new_source.write_text(rm_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1271-ZornGen7DirectHfi26.cpo' and args.zorn_perf_dvfs:
            perf_dir = BUILD['REPO'] / 'patches/gpu/ios26-perf-dvfs'
            shutil.copyfile(perf_dir / 'ZornDirectDcvs26.inc', source / 'ZornDirectDcvs26.inc')
            oob_wait = (
                'for(unsigned waitIter=0;waitIter<2000 && (s.commandBusy || s.pending) && healthy();++waitIter)'
                '{IOLockUnlock(s.gate);delay_for_interval_with_leeway(100,100,1000);IOLockLock(s.gate);}'
                'if(!healthy()){IOLockUnlock(s.gate);return kIOReturnNotReady;}'
            )
            hfi_body = original.read_text()
            hfi_body = checked_replace(
                hfi_body,
                '    IOLockLock(s.gate);auto &r=s.kernelOob;\n'
                '    if(r.attempted || s.commandBusy || s.pending){IOLockUnlock(s.gate);return kIOReturnNotReady;}',
                '    IOLockLock(s.gate);' + oob_wait + 'auto &r=s.kernelOob;\n'
                '    if(r.attempted || s.commandBusy || s.pending){IOLockUnlock(s.gate);return kIOReturnNotReady;}',
            )
            hfi_body = checked_replace(
                hfi_body,
                '    IOLockLock(s.gate);auto &r=s.kernelOob;\n'
                '    if(s.commandBusy || s.pending || r.releaseAttempted || !ring.kernelTaskReadyToRelease(*this)){',
                '    IOLockLock(s.gate);' + oob_wait + 'auto &r=s.kernelOob;\n'
                '    if(s.commandBusy || s.pending || r.releaseAttempted || !ring.kernelTaskReadyToRelease(*this)){',
            )
            hfi_body = checked_replace(
                hfi_body,
                '    IOLockLock(s.gate);auto &r=s.clientOob;\n'
                '    const auto &task=s.kernelOob;',
                '    IOLockLock(s.gate);' + oob_wait + 'auto &r=s.clientOob;\n'
                '    const auto &task=s.kernelOob;',
            )
            hfi_body = checked_replace(
                hfi_body,
                '    IOLockLock(s.gate);auto &r=s.clientOob;\n'
                '    if(s.commandBusy || s.pending || r.releaseAttempted || !ring.kernelClientReadyToRelease(*this)){',
                '    IOLockLock(s.gate);' + oob_wait + 'auto &r=s.clientOob;\n'
                '    if(s.commandBusy || s.pending || r.releaseAttempted || !ring.kernelClientReadyToRelease(*this)){',
            )
            hfi_body = checked_replace(
                hfi_body,
                '    IOLockLock(s.gate);auto &r=*ring.physicalOobRecordForTransport(*this);const auto &task=s.kernelOob;',
                '    IOLockLock(s.gate);' + oob_wait + 'if(!ring.physicalOobRecordForTransport(*this)){IOLockUnlock(s.gate);return kIOReturnNotReady;}auto &r=*ring.physicalOobRecordForTransport(*this);const auto &task=s.kernelOob;',
            )
            hfi_body = checked_replace(
                hfi_body,
                '    IOLockLock(s.gate);auto &r=*ring.physicalOobRecordForTransport(*this);\n'
                '    if(s.activePhysical!=&ring || r.releaseAttempted || s.commandBusy || s.pending){IOLockUnlock(s.gate);return kIOReturnNotReady;}',
                '    IOLockLock(s.gate);' + oob_wait + 'if(!ring.physicalOobRecordForTransport(*this)){IOLockUnlock(s.gate);return kIOReturnNotReady;}auto &r=*ring.physicalOobRecordForTransport(*this);\n'
                '    if(s.activePhysical!=&ring || r.releaseAttempted || s.commandBusy || s.pending){IOLockUnlock(s.gate);return kIOReturnNotReady;}',
            )
            hfi_body = hfi_body + f'\n#include "{source / "ZornDirectDcvs26.inc"}"\n'
            new_source.write_text(hfi_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1284-ZornGen7HostTables26.cpo' and args.zorn_perf_dvfs:
            perf_dir = BUILD['REPO'] / 'patches/gpu/ios26-perf-dvfs'
            shutil.copyfile(perf_dir / 'ZornGpuDvfs26.inc', source / 'ZornGpuDvfs26.inc')
            ht_body = original.read_text()
            ht_body = checked_replace(
                ht_body,
                'OSDefineMetaClassAndStructors(ZornGen7HostTables26,OSObject)',
                'OSDefineMetaClassAndStructors(ZornGen7HostTables26,OSObject)\n'
                f'#include "{source / "ZornGpuDvfs26.inc"}"',
            )
            ht_body = checked_replace(
                ht_body,
                '    return reply.outcome==ZornGen7DirectHfi26::Outcome::ReturnedAck &&\n'
                '        reply.words>=3 && reply.packet[2]==0 && transport.healthy() ?\n'
                '        kIOReturnSuccess:kIOReturnNotReady;',
                '    const bool ok = reply.outcome==ZornGen7DirectHfi26::Outcome::ReturnedAck &&\n'
                '        reply.words>=3 && reply.packet[2]==0 && transport.healthy();\n'
                '    if (ok) {\n'
                '        const auto &power = s.board.power_;\n'
                '        const auto &ddr = s.board.config_.ddr;\n'
                '        ZornGpuDvfs26::Config cfg{};\n'
                '        const uint32_t nLevels = power.num_pwrlevels < 16u ? power.num_pwrlevels : 15u;\n'
                '        cfg.numLevels = nLevels;\n'
                '        for (uint32_t lvl = 1; lvl <= nLevels; ++lvl) {\n'
                '            cfg.khz[lvl] = power.pwrlevels[nLevels - lvl].gpu_freq_hz / 1000u;\n'
                '            cfg.busFreq[lvl] = power.pwrlevels[nLevels - lvl].bus_freq;\n'
                '        }\n'
                '        cfg.busMax = power.pwrlevels[0].bus_max;\n'
                '        cfg.ddrCount = ddr.num_levels < 16u ? ddr.num_levels : 16u;\n'
                '        for (uint32_t i = 0; i < cfg.ddrCount; ++i) cfg.ddrKbps[i] = ddr.levels_kbps[i];\n'
                '        cfg.initLevel = (nLevels >= 6u) ? 6u : 1u;\n'
                '        cfg.initBus = 5u;\n'
                '        cfg.initAb = 0u;\n'
                '        cfg.abSupported = false;\n'
                '        cfg.transport = &transport;\n'
                '        ZornGpuDvfs26::bindAndStart(cfg);\n'
                '    }\n'
                '    return ok ? kIOReturnSuccess : kIOReturnNotReady;',
            )
            new_source.write_text(ht_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1293-ZornGen7GpuIrq26.cpo' and args.zorn_perf_dvfs:
            gi_body = original.read_text()
            gi_body = checked_replace(
                gi_body,
                'OSDefineMetaClassAndStructors(ZornGen7GpuIrq26,OSObject);',
                'OSDefineMetaClassAndStructors(ZornGen7GpuIrq26,OSObject);\n'
                'static volatile uint32_t gZornGpuIrqStopLine = 0;\n'
                'static ZornGen7GpuIrq26 *gZornGpuIrqLive = nullptr;',
            )
            gi_body = checked_replace(
                gi_body,
                '    s.gpu=&gpu;s.maps=&maps;s.loop=&loop;s.completedRegisters=completed;',
                '    gZornGpuIrqLive=p;s.gpu=&gpu;s.maps=&maps;s.loop=&loop;s.completedRegisters=completed;',
            )
            gi_body = checked_replace(
                gi_body,
                '    for(unsigned i=0;i<=100;++i){++s.pollReads;if(access(0x23b10,false,s.fenceControl))return false;\n'
                '        if(!s.fenceControl)return true;if(i==100)break;IODelay(1);}',
                '    for(unsigned i=0;i<=550;++i){++s.pollReads;if(access(0x23b10,false,s.fenceControl))return false;\n'
                '        if(!s.fenceControl)return true;if(i==550)break;IODelay(i<50?1:10);}',
            )
            gi_body = checked_replace(
                gi_body,
                '    if(!acquireKeepalive()){IORecursiveLockUnlock(s.ioSerial);stopAndMask();finish();return;}',
                '    if(!acquireKeepalive()){uint32_t _ze=0;__atomic_compare_exchange_n(&gZornGpuIrqStopLine,&_ze,1u,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);IORecursiveLockUnlock(s.ioSerial);stopAndMask();finish();return;}',
            )
            gi_body = checked_replace(
                gi_body,
                '    if(fatal || !forwardAllowed()){IORecursiveLockUnlock(s.ioSerial);stopAndMask();finish();return;}',
                '    if(fatal || !forwardAllowed()){uint32_t _ze=0;__atomic_compare_exchange_n(&gZornGpuIrqStopLine,&_ze,2u,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);IORecursiveLockUnlock(s.ioSerial);stopAndMask();finish();return;}',
            )
            gi_body = checked_replace(
                gi_body,
                '    if(s.consumeRaw || !forwardAllowed()){stopAndMask();finish();return;}',
                '    if(s.consumeRaw || !forwardAllowed()){uint32_t _ze=0;__atomic_compare_exchange_n(&gZornGpuIrqStopLine,&_ze,3u,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);stopAndMask();finish();return;}',
            )
            gi_body = checked_replace(
                gi_body,
                '    if(!released)stopAndMask();finish();',
                '    if(!released){uint32_t _ze=0;__atomic_compare_exchange_n(&gZornGpuIrqStopLine,&_ze,4u,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);stopAndMask();}finish();',
            )
            gi_body = gi_body + (
                '\nclass ZornGen7DarwinBoardOwner { public:\n'
                '    static void diag(uint32_t out[8]) {\n'
                '        for(unsigned i=0;i<8;++i) out[i]=0;\n'
                '        out[0]=__atomic_load_n(&gZornGpuIrqStopLine,__ATOMIC_RELAXED);\n'
                '        auto *p=gZornGpuIrqLive; if(!p || !p->storage_) return;\n'
                '        const auto &s=*p->storage_;\n'
                '        out[1]=s.fenceControl; out[2]=s.pollReads; out[3]=s.decoded.cp_status;\n'
                '        out[4]=s.lastIoWord; out[5]=s.decoded.protect_status;\n'
                '        out[6]=s.decoded.status; out[7]=s.decoded.flags;\n'
                '    }\n'
                '};\n'
                'extern "C" void zorn26_gpu_irq_diag_snapshot(uint32_t out[8]) { ZornGen7DarwinBoardOwner::diag(out); }\n'
            )
            new_source.write_text(gi_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1295-ZornGen7HostRing26.cpo' and args.zorn_perf_dvfs:
            perf_dir = BUILD['REPO'] / 'patches/gpu/ios26-perf-dvfs'
            shutil.copyfile(perf_dir / 'ZornRingDvfs26.inc', source / 'ZornRingDvfs26.inc')
            shutil.copyfile(perf_dir / 'ZornGpuLlcc26.inc', source / 'ZornGpuLlcc26.inc')
            v568_hr = obj.parent.parent / 'source' / 'ZornGen7HostRing26.cpp'
            hr_src = v568_hr if v568_hr.is_file() else original
            hr_body = hr_src.read_text()
            hr_body = checked_replace(
                hr_body,
                'extern "C" volatile uint32_t native_adreno_trace_stage;',
                'extern "C" volatile uint32_t native_adreno_trace_stage;\n'
                'extern "C" volatile uint32_t zorn_direct_io_coherent;\n'
                'extern "C" volatile uint32_t zorn_direct_coherent_import_fallbacks;',
            )
            hr_body = checked_replace(
                hr_body,
                '#include <IOKit/IOLib.h>',
                '#include <IOKit/IOLib.h>\n#include "ZornGpuLlcc26.inc"',
            )
            hr_body = checked_replace(
                hr_body,
                'r.init_idle=1;__atomic_store_n(&s.phase,3u,__ATOMIC_RELEASE);return kIOReturnSuccess;',
                'r.init_idle=1;__atomic_store_n(&s.phase,3u,__ATOMIC_RELEASE);zornConfigureGpuLlcc26(this,read,write);return kIOReturnSuccess;',
            )
            hr_body = checked_replace(
                hr_body,
                'OSDefineMetaClassAndStructors(ZornGen7HostRing26,OSObject)',
                'OSDefineMetaClassAndStructors(ZornGen7HostRing26,OSObject) '
                'static volatile uint32_t gZornRingStopLine = 0; '
                'extern "C" { volatile uint32_t zorn_ring_stop_sub = 0; volatile uint32_t zorn_ring_handover_busy = 0; '
                'extern volatile uint64_t zorn_wc_reassert_gen; extern volatile uint32_t zorn_vm_any_noncoherent; '
                'extern volatile uint32_t zorn_direct_fence_wait[8]; volatile uint32_t zorn_wf_fast_hits[4] = {0, 0, 0, 0}; }',
            )
            hr_body = checked_replace(
                hr_body,
                'if(!__atomic_load_n(&s.stopped,__ATOMIC_ACQUIRE))(void)IOLockSleepDeadline(s.waitGate,&s.irqCandidates,deadline,THREAD_UNINT);',
                'if(!__atomic_load_n(&s.stopped,__ATOMIC_ACQUIRE)){\n'
                '        (void)assert_wait_deadline_with_leeway((event_t)&s.irqCandidates,THREAD_UNINT,\n'
                '            TIMEOUT_URGENCY_SYS_CRITICAL,deadline,TIMEOUT_NO_LEEWAY);\n'
                '        IOLockUnlock(s.waitGate);\n'
                '        thread_block(THREAD_CONTINUE_NULL);\n'
                '        return guard(context);\n'
                '    }',
            )
            hr_body = checked_replace(
                hr_body,
                'IOLockLock(s.waitGate);++s.irqCandidates;IOLockWakeup(s.waitGate,&s.irqCandidates,false);IOLockUnlock(s.waitGate);return 0;',
                'IOLockLock(s.waitGate);++s.irqCandidates;IOLockWakeup(s.waitGate,&s.irqCandidates,false);IOLockUnlock(s.waitGate);\n'
                '    presentationWake384.publish([](ZornPresentWake384::Event::Key key) { thread_wakeup((event_t)key); });\n'
                '    return 0;',
            )
            hr_body = hr_body.replace(
                '!(s.ring.status&~1u) && !s.ring.irq && !s.ring.hwfault;',
                '!(s.ring.status&~1u) && !(s.ring.irq&~((1u<<0)|(1u<<15)|(1u<<17)|(1u<<20))) && !s.ring.hwfault;',
            )
            hr_body = hr_body.replace(
                '(s.ring.status&~1u) || s.ring.irq || s.ring.hwfault)return false;',
                '(s.ring.status&~1u) || (s.ring.irq&~((1u<<0)|(1u<<15)|(1u<<17)|(1u<<20))) || s.ring.hwfault)return false;',
            )
            hr_body = hr_body.replace(
                's.ring.irq || s.ring.hwfault)return false;',
                '(s.ring.irq&~((1u<<0)|(1u<<15)|(1u<<17)|(1u<<20))) || s.ring.hwfault)return false;',
            )
            hr_body = checked_replace(
                hr_body,
                'const auto idle=hhr_idle(&io,&s.ring);observe(37,IOReturn(idle));if(idle)return kIOReturnNotReady;',
                'const auto idle=hhr_idle(&io,&s.ring);observe(37,IOReturn(idle));if(idle)return (idle==HHR_TIMEOUT && !guard(this))?kIOReturnTimeout:kIOReturnNotReady;',
            )
            hr_body = checked_replace(
                hr_body,
                'if(table)IORecursiveLockUnlock(&s.gate);\n        if (timeMap && !raw) {',
                'if(table)IORecursiveLockUnlock(&s.gate);\n'
                '        if(method==NativeAdrenoMethodBoCpuMap && __atomic_load_n(&zorn_vm_any_noncoherent,__ATOMIC_ACQUIRE))__atomic_fetch_add(&zorn_wc_reassert_gen,1ull,__ATOMIC_RELEASE);\n'
                '        if (timeMap && !raw) {',
            )
            hr_body = checked_replace(
                hr_body,
                'if(waitBudgetUs>1000000)return kIOReturnBadArgument;',
                'if(waitBudgetUs>5000000)return kIOReturnBadArgument;',
            )
            hr_body = checked_replace(
                hr_body,
                '    ZornClientFailureScope261 failureOwner261{};bool failureOwnerSet261=false;\n'
                '    auto finish=[&](IOReturn raw){\n'
                '        if(raw==kIOReturnBusy && !physicalContextHeld())raw=kIOReturnNotReady;\n'
                '        if(raw!=kIOReturnBusy && raw){__atomic_store_n(&s.stopped,1u,__ATOMIC_RELEASE);s.irq.stopAndMask();}',
                '    ZornClientFailureScope261 failureOwner261{};bool failureOwnerSet261=false;\n'
                '    uint32_t _rcStage=0;\n'
                '    auto finish=[&](IOReturn raw){\n'
                '        if(raw==kIOReturnBusy && !physicalContextHeld())raw=kIOReturnNotReady;\n'
                '        if(raw!=kIOReturnBusy && raw){uint32_t _zs=0;const uint32_t _enc=(_rcStage<<24)|((uint32_t(s.ring.code)&0xffu)<<16)|(uint32_t(raw)&0xffffu);__atomic_compare_exchange_n(&zorn_ring_stop_sub,&_zs,_enc,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);__atomic_store_n(&s.stopped,1u,__ATOMIC_RELEASE);s.irq.stopAndMask();}',
            )
            hr_body = checked_replace(
                hr_body,
                '    if(!physicalContextIdentity())return finish(kIOReturnNotReady);',
                '    _rcStage=1;if(!physicalContextIdentity())return finish(kIOReturnNotReady);',
            )
            hr_body = checked_replace(
                hr_body,
                '    auto raw=refresh();if(raw)return finish(raw);',
                '    _rcStage=2;auto raw=refresh();if(raw)return finish(raw);_rcStage=3;',
            )
            hr_body = checked_replace(
                hr_body,
                '    if(!physicalContextHeld() || s.native.outstanding() || s.runtimeSubmit.outstanding() ||\n'
                '       target->clientState_->submit.outstanding() || target->vm_.hasPendingSubmissionResources())return finish(kIOReturnNotReady);\n'
                '    raw=refresh();if(raw)return finish(raw);',
                '    _rcStage=4;if(!physicalContextHeld() || s.native.outstanding() || s.runtimeSubmit.outstanding() ||\n'
                '       target->clientState_->submit.outstanding() || target->vm_.hasPendingSubmissionResources())return finish(kIOReturnNotReady);\n'
                '    _rcStage=5;raw=refresh();if(raw)return finish(raw);_rcStage=6;',
            )
            hr_body = checked_replace(
                hr_body,
                '    CallerTaskReference caller;if(!caller.task)return kIOReturnBadArgument;\n'
                '    auto operation=ZornGen7AppOperation26::CpuView;',
                '    CallerTaskReference caller;if(!caller.task)return kIOReturnBadArgument;\n'
                '    if(method==NativeAdrenoMethodWaitFence && inputBytes==sizeof(NativeAdrenoAbiWaitFence) && !outputBytes){\n'
                '        NativeAdrenoAbiWaitFence _wfReq{};memcpy(&_wfReq,input,sizeof(_wfReq));\n'
                '        __atomic_fetch_add(&zorn_wf_fast_hits[3],1u,__ATOMIC_RELAXED);\n'
                '        auto &_ws=*storage_;\n'
                '        if(_wfReq.fence>0 && _wfReq.fence<=UINT32_MAX &&\n'
                '           !IORecursiveLockHaveLock(&_ws.gate) && !_ws.issuerHeld() && !_ws.appSerialHeld()){\n'
                '            _ws.lockIssuer();\n'
                '            const bool _wfOk=_ws.runtimeReady && bootstrapHealthy() && !_ws.native.poisoned() &&\n'
                '                !__atomic_load_n(&_ws.stopped,__ATOMIC_ACQUIRE) &&\n'
                '                !_ws.irq.halted() && !_ws.gmu.halted() && !_ws.hfiHalted() && !_ws.domain.faulted() &&\n'
                '                _ws.appOobActive && !_ws.appOobTransition && !_ws.kernelIoActive &&\n'
                '                execution.client_==&client && execution.ring_==this &&\n'
                '                execution.oobMemberHeld_ && !execution.oobMemberReleased_ &&\n'
                '                caller.task==execution.task_ &&\n'
                '                process.ringOwner_==this && process.domain_==&_ws.domain &&\n'
                '                process.clientOwner_==&client && process.clientTask_==execution.task_ &&\n'
                '                process.clientOpen_ && !process.clientClosed_ &&\n'
                '                process.vmAttached_ && !process.vmDetached_ &&\n'
                '                process.submitAttached_ && !process.state_.poisoned &&\n'
                '                process.clientState_ && !process.clientState_->submit.poisoned() &&\n'
                '                _wfReq.fence<=_ws.native.lastSubmitted();\n'
                '            if(_wfOk){\n'
                '                const uint32_t _wfComp=_ws.native.completedFence();\n'
                '                const uint32_t _wfLast=_ws.native.lastSubmitted();\n'
                '                if(uint32_t(_wfReq.fence)<=_wfComp){\n'
                '                    zorn_direct_fence_wait[0]=zorn_direct_fence_wait[0]+1;\n'
                '                    __atomic_fetch_add(&zorn_wf_fast_hits[0],1u,__ATOMIC_RELAXED);\n'
                '                    _ws.unlockIssuer();return kIOReturnSuccess;\n'
                '                }\n'
                '                uint8_t *_poolBase=static_cast<uint8_t *>(_ws.memory.bo(FHG_GPU_POOL_SLOT).mapping());\n'
                '                if(_poolBase){\n'
                '                    void *_fenceLine=_poolBase+0xc8100;\n'
                '                    __asm__ volatile("dc civac, %0\\n\\tdsb sy" : : "r"(_fenceLine) : "memory");\n'
                '                    const uint32_t _hw=__atomic_load_n(reinterpret_cast<const uint32_t *>(_poolBase+0xc8104),__ATOMIC_ACQUIRE);\n'
                '                    if(_hw>=_wfComp && _hw<=_wfLast){\n'
                '                        if(_hw>=uint32_t(_wfReq.fence)){\n'
                '                            if(_hw>_ws.presentProgress.retiredFence)_ws.presentProgress.retiredFence=_hw;\n'
                '                            zorn_direct_fence_wait[0]=zorn_direct_fence_wait[0]+1;\n'
                '                            __atomic_fetch_add(&zorn_wf_fast_hits[0],1u,__ATOMIC_RELAXED);\n'
                '                            _ws.unlockIssuer();return kIOReturnSuccess;\n'
                '                        }\n'
                '                        if(_wfReq.timeout_ns<1000){\n'
                '                            zorn_direct_fence_wait[0]=zorn_direct_fence_wait[0]+1;\n'
                '                            zorn_direct_fence_wait[1]=zorn_direct_fence_wait[1]+1;\n'
                '                            zorn_direct_fence_wait[2]=uint32_t(_wfReq.fence);\n'
                '                            zorn_direct_fence_wait[3]=_hw;\n'
                '                            zorn_direct_fence_wait[4]=_wfLast;\n'
                '                            zorn_direct_fence_wait[5]=_wfComp;\n'
                '                            __atomic_fetch_add(&zorn_wf_fast_hits[1],1u,__ATOMIC_RELAXED);\n'
                '                            _ws.unlockIssuer();return kIOReturnTimeout;\n'
                '                        }\n'
                '                    }\n'
                '                }\n'
                '            }\n'
                '            _ws.unlockIssuer();\n'
                '        }\n'
                '        __atomic_fetch_add(&zorn_wf_fast_hits[2],1u,__ATOMIC_RELAXED);\n'
                '    }\n'
                '    auto operation=ZornGen7AppOperation26::CpuView;',
            )
            hr_body = checked_replace(
                hr_body,
                '    auto &owner = *bound;\n'
                '    auto &s = *owner.storage_;\n'
                '    if (!s.tryLockPresentationIssuer()) {',
                '    auto &owner = *bound;\n'
                '    auto &s = *owner.storage_;\n'
                '    if (producer > 0 &&\n'
                '        __atomic_load_n(&s.presentationRuntimeState, __ATOMIC_ACQUIRE) == 2u &&\n'
                '        __atomic_load_n(&zorn_direct_io_coherent, __ATOMIC_ACQUIRE) == 2u &&\n'
                '        __atomic_load_n(&zorn_direct_coherent_import_fallbacks, __ATOMIC_ACQUIRE) == 0u &&\n'
                '        !__atomic_load_n(&s.stopped, __ATOMIC_ACQUIRE) &&\n'
                '        !s.presentProgress.failed && !s.native.poisoned() &&\n'
                '        !s.irq.halted() && !s.gmu.halted() && !s.domain.faulted()) {\n'
                '        uint8_t *poolBase = static_cast<uint8_t *>(s.memory.bo(FHG_GPU_POOL_SLOT).mapping());\n'
                '        if (poolBase) {\n'
                '            void *fenceLine = poolBase + 0xc8100;\n'
                '            __asm__ volatile("dc civac, %0\\n\\tdsb sy" : : "r"(fenceLine) : "memory");\n'
                '            const uint32_t hwCompleted = __atomic_load_n(&static_cast<const uint32_t *>(fenceLine)[1], __ATOMIC_ACQUIRE);\n'
                '            if (hwCompleted >= producer) {\n'
                '                presentationTail245 = hwCompleted;\n'
                '                presentationCompleted245 = hwCompleted;\n'
                '                presentationThread = current_thread();\n'
                '                presentationIssuerHeld = false;\n'
                '                return 2;\n'
                '            }\n'
                '            presentationRetry552.refused(PresentWait550::Fence, producer);\n'
                '            IOLockUnlock(lock);\n'
                '            return 0;\n'
                '        }\n'
                '    }\n'
                '    if (!s.tryLockPresentationIssuer()) {',
            )
            hr_body = checked_replace(
                hr_body,
                '        if(!__atomic_load_n(&s.stopped,__ATOMIC_ACQUIRE) && readHwFence()<target32)\n'
                '            (void)IOLockSleepDeadline(s.waitGate,&s.irqCandidates,deadline,THREAD_UNINT);',
                '        if(!__atomic_load_n(&s.stopped,__ATOMIC_ACQUIRE) && readHwFence()<target32){\n'
                '            const wait_result_t _wr=assert_wait_deadline_with_leeway((event_t)&s.irqCandidates,THREAD_UNINT,\n'
                '                TIMEOUT_URGENCY_SYS_CRITICAL,deadline,TIMEOUT_NO_LEEWAY);\n'
                '            IOLockUnlock(s.waitGate);\n'
                '            if(_wr==THREAD_WAITING)thread_block(THREAD_CONTINUE_NULL);\n'
                '            return;\n'
                '        }',
            )
            hr_body = checked_replace(
                hr_body,
                '    clock_interval_to_deadline(1, NSEC_PER_MSEC, &deadline);\n'
                '    presentationWake384.wait(observed, [&](ZornPresentWake384::Event::Key key) {\n'
                '        return assert_wait_deadline((event_t)key, THREAD_UNINT, deadline) == THREAD_WAITING;',
                '    clock_interval_to_deadline(2000, NSEC_PER_USEC, &deadline);\n'
                '    presentationWake384.wait(observed, [&](ZornPresentWake384::Event::Key key) {\n'
                '        return assert_wait_deadline_with_leeway((event_t)key, THREAD_UNINT, TIMEOUT_URGENCY_SYS_CRITICAL, deadline, TIMEOUT_NO_LEEWAY) == THREAD_WAITING;',
            )
            hr_body = checked_replace(
                hr_body,
                '    if (!tail || !completed || !presentationIssuerHeld || presentationThread != current_thread() ||',
                '    if (!tail || !completed || presentationThread != current_thread() ||',
            )
            hr_body = checked_replace(
                hr_body,
                '    clock_interval_to_deadline(1000,NSEC_PER_MSEC,&s.deadline);\n'
                '    bool nativePending=false;raw=quiesceKernelIo(waitBudgetUs,&nativePending);\n'
                '    if(raw){\n'
                '        if(!waitBudgetUs && raw==kIOReturnTimeout && nativePending && physicalContextHeld() &&\n'
                '           !s.native.poisoned() && !s.runtimeSubmit.poisoned()){\n'
                '            const auto result=finish(kIOReturnBusy);\n'
                '            if(pendingFence && result==kIOReturnBusy)*pendingFence=true;return result;}\n'
                '        return finish(raw);\n'
                '    }',
                '    clock_interval_to_deadline((waitBudgetUs/1000u)+2000u,NSEC_PER_MSEC,&s.deadline);\n'
                '    bool nativePending=false;raw=quiesceKernelIo(waitBudgetUs,&nativePending);\n'
                '    if(raw){\n'
                '        if(raw==kIOReturnTimeout && physicalContextHeld() &&\n'
                '           !s.native.poisoned() && !s.runtimeSubmit.poisoned() &&\n'
                '           !target->clientState_->submit.poisoned() &&\n'
                '           !s.irq.halted() && !s.gmu.halted() && !s.hfiHalted() && !s.domain.faulted()){\n'
                '            __atomic_fetch_add(&zorn_ring_handover_busy,1u,__ATOMIC_RELAXED);\n'
                '            const auto result=finish(kIOReturnBusy);\n'
                '            if(pendingFence && nativePending && result==kIOReturnBusy)*pendingFence=true;return result;}\n'
                '        return finish(raw);\n'
                '    }',
            )
            hr_body = checked_replace(
                hr_body,
                '    s.physicalContextRestoring=true;s.processTransitionOperation=ZornGen7ProcessTableOperation26::RestoreKernel;\n'
                '    s.processTransitionThread=current_thread();auto *actual=target;\n'
                '    raw=s.domain.transitionHostProcessTables(*this,ZornGen7ProcessTableOperation26::RestoreKernel,actual,0,0);',
                '    clock_interval_to_deadline(2000,NSEC_PER_MSEC,&s.deadline);\n'
                '    s.physicalContextRestoring=true;s.processTransitionOperation=ZornGen7ProcessTableOperation26::RestoreKernel;\n'
                '    s.processTransitionThread=current_thread();auto *actual=target;\n'
                '    raw=s.domain.transitionHostProcessTables(*this,ZornGen7ProcessTableOperation26::RestoreKernel,actual,0,0);',
            )
            hr_body = hr_body.replace(
                'restoreCompletedApplicationContext(nullptr,1000000)',
                'restoreCompletedApplicationContext(nullptr,3000000)',
            )
            hr_body = checked_replace(
                hr_body,
                'restoreCompletedApplicationContext(pendingFence,s.appOperationKind==ZornGen7AppOperation26::Close?0u:1000000u)',
                'restoreCompletedApplicationContext(pendingFence,s.appOperationKind==ZornGen7AppOperation26::Close?0u:3000000u)',
            )
            stop_needle = '__atomic_store_n(&s.stopped,1u,__ATOMIC_RELEASE);'
            assert stop_needle in hr_body
            hr_body = hr_body.replace(
                stop_needle,
                'do{uint32_t _ze=0;__atomic_compare_exchange_n(&gZornRingStopLine,&_ze,uint32_t(__LINE__),false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);__atomic_store_n(&s.stopped,1u,__ATOMIC_RELEASE);}while(0);',
            )
            hr_body = hr_body + f'\n#include "{source / "ZornRingDvfs26.inc"}"\n'
            new_source.write_text(hr_body)
            cmd.extend(['-iquote', str(hr_src.parent), '-iquote', str(original.parent)])
        if obj.name == '1159-NativeAdrenoRing.cpo' and args.zorn_perf_dvfs:
            ring_src = obj.parent.parent / 'source/direct-ring/NativeAdrenoRing.cpp'
            ring_hdr = ring_src.with_name('NativeAdrenoRing.h')
            if ring_hdr.is_file():
                shutil.copyfile(ring_hdr, source / 'NativeAdrenoRing.h')
            ring_body = (ring_src if ring_src.is_file() else original).read_text()
            ring_body = checked_replace(
                ring_body,
                '        // Normal framed submits supply a cacheable copy of the IB packets.\n'
                '        // Reuse it for the diagnostic snapshot when it cannot alias the ring.\n'
                '        const uintptr_t input = reinterpret_cast<uintptr_t>(words);\n'
                '        const uintptr_t ring = reinterpret_cast<uintptr_t>(ring_);\n'
                '        const bool disjoint = input < ring ? ring - input >= word_count * sizeof(*words)\n'
                '                                           : input - ring >= ring_bytes_;\n'
                '        const uint32_t prefix = framed && disjoint ? RingPrologueWords + (reset ? RingResetWords : 0) : total;\n'
                '        for (uint32_t i = 0; i < NativeAdrenoRingLogWords; ++i) {\n'
                '            if (i >= total) record[4+i] = 0;\n'
                '            else if (i >= prefix && i - prefix < word_count) record[4+i] = words[i - prefix];\n'
                '            else record[4+i] = ring_[(next_+i)&mask];\n'
                '        }',
                '        (void)words;',
            )
            new_source.write_text(ring_body)
            cmd.extend(['-iquote', str(ring_src.parent), '-iquote', str(original.parent)])
        if obj.name == '1250-ZornGen7SmmuDomain26.cpo' and args.zorn_perf_dvfs:
            smmu_src = obj.parent.parent / 'source/ZornGen7SmmuDomain26.cpp'
            smmu_hdr = smmu_src.with_name('ZornGen7SmmuDomain26.h')
            if smmu_hdr.is_file():
                shutil.copyfile(smmu_hdr, source / 'ZornGen7SmmuDomain26.h')
            smmu_body = (smmu_src if smmu_src.is_file() else original).read_text()
            smmu_body = smmu_body.replace(
                'const auto observed=observeDirectRuntime(o,true);if(observed)return observed;',
                'const auto observed=observeDirectRuntime(o,false);if(observed)return observed;',
            )
            smmu_body = checked_replace(
                smmu_body,
                '    const auto observed=observeDirectRuntime(o,true);\n'
                '    if(observed){IORecursiveLockUnlock(&s.gate);return kIOReturnNotPermitted;}',
                '    if(s.failed() || (!s.runtime_active && !s.runtime_ready) || !s.runtime_grant_returned || s.runtime_grant_raw || !s.global_fault_owner){\n'
                '        IORecursiveLockUnlock(&s.gate);return kIOReturnNotPermitted;\n'
                '    }\n'
                '    static uint32_t _zornSubObsTick = 0;\n'
                '    if((_zornSubObsTick++ & 63u) == 0u){\n'
                '        const auto observed=observeDirectRuntime(o,false);\n'
                '        if(observed){IORecursiveLockUnlock(&s.gate);return kIOReturnNotPermitted;}\n'
                '    }',
            )
            smmu_body = checked_replace(
                smmu_body,
                '    const auto observed=observeProcessRuntime(p,false);\n'
                '    if(observed){IORecursiveLockUnlock(&s.gate);return zorn_failure_return261(ZornFailureDomainBegin261,kIOReturnNotPermitted,ZornFailureBackend261,ZornFailureGate261,2,uint32_t(observed));}',
                '    if(s.failed() || !s.runtime_ready || !s.runtime_grant_returned || s.runtime_grant_raw ||\n'
                '       p->parent_!=s.host_gpu_tables || !p->bankGrantReturned_ || p->bankGrantRaw_ ||\n'
                '       !p->vmAttachAttempted_ || !s.global_fault_owner ||\n'
                '       (s.native_controller_mode && (!s.runtime_boot || !s.runtime_boot->nativeProcessContextHeldForDomain(*p->domain_,*p) ||\n'
                '        !s.native_host_runtime_ready || !s.nativeControllerClaimHeld() || s.host_post_cp_access))){\n'
                '        IORecursiveLockUnlock(&s.gate);return zorn_failure_return261(ZornFailureDomainBegin261,kIOReturnNotPermitted,ZornFailureBackend261,ZornFailureGate261,2,uint32_t(ZornSmmuSparse4KIoError));\n'
                '    }\n'
                '    struct _ZornProcObsSlot { ZornGen7ProcessTables26 *proc; uint32_t tick; };\n'
                '    static _ZornProcObsSlot _zornProcObs[8]{};\n'
                '    static uint32_t _zornProcObsNext = 0;\n'
                '    _ZornProcObsSlot *_obsSlot = nullptr;\n'
                '    for(unsigned _oi=0;_oi<8u;++_oi){ if(_zornProcObs[_oi].proc==p){ _obsSlot=&_zornProcObs[_oi]; break; } }\n'
                '    if(!_obsSlot || ((_obsSlot->tick++ & 63u) == 0u)){\n'
                '        const auto observed=observeProcessRuntime(p,false);\n'
                '        if(observed){IORecursiveLockUnlock(&s.gate);return zorn_failure_return261(ZornFailureDomainBegin261,kIOReturnNotPermitted,ZornFailureBackend261,ZornFailureGate261,2,uint32_t(observed));}\n'
                '        if(!_obsSlot){\n'
                '            _obsSlot=&_zornProcObs[_zornProcObsNext++ & 7u];\n'
                '            _obsSlot->proc=p; _obsSlot->tick=1u;\n'
                '        }\n'
                '    }',
            )
            new_source.write_text(smmu_body)
            cmd.extend(['-iquote', str(smmu_src.parent), '-iquote', str(original.parent)])
        if obj.name == '1297-ZornGen7DirectVm26.cpo' and args.zorn_perf_dvfs:
            vm_src = obj.parent.parent / 'source/direct-runtime/ZornGen7DirectVm26.cpp'
            vm_hdr = vm_src.with_name('ZornGen7DirectVm26.h')
            if vm_hdr.is_file():
                shutil.copyfile(vm_hdr, source / 'ZornGen7DirectVm26.h')
            vm_body = (vm_src if vm_src.is_file() else original).read_text()
            vm_body = checked_replace(
                vm_body,
                'extern "C" {volatile uint32_t zorn_direct_coherent_import_fallbacks;}',
                'extern "C" {volatile uint32_t zorn_direct_coherent_import_fallbacks; volatile uint64_t zorn_wc_reassert_gen = 1; volatile uint32_t zorn_vm_any_noncoherent = 0;}',
            )
            vm_body = checked_replace(
                vm_body,
                '    freeMetadata();attached_=false;\n    return kIOReturnSuccess;',
                '    freeMetadata();attached_=false;\n'
                '    __atomic_fetch_add(&zorn_wc_reassert_gen,1ull,__ATOMIC_RELEASE);\n'
                '    return kIOReturnSuccess;',
            )
            vm_body = checked_replace(
                vm_body,
                '    if(!attached_ || poisoned_)return kIOReturnNotReady;\n'
                '    // A new mapping also changes live page tables.',
                '    if(!attached_ || poisoned_)return kIOReturnNotReady;\n'
                '    if(!coherentMapping(writeback,shareability)){\n'
                '        __atomic_store_n(&zorn_vm_any_noncoherent,1u,__ATOMIC_RELEASE);\n'
                '        __atomic_fetch_add(&zorn_wc_reassert_gen,1ull,__ATOMIC_RELEASE);\n'
                '    }\n'
                '    // A new mapping also changes live page tables.',
            )
            vm_body = checked_replace(
                vm_body,
                'IOReturn ZornGen7DirectVm26::publishMapped()\n'
                '{\n'
                '    if(!attached_ || poisoned_)return kIOReturnNotReady;\n'
                '    for(size_t i=0;i<objects_;++i) {\n'
                '        const Mapping &m=mappings_[i];\n'
                '        if(!m.memory)continue;\n'
                '        if(coherentMapping(m.writeback,m.shareability)) {zorn_direct_coherent_skips[2]=zorn_direct_coherent_skips[2]+1;continue;}\n'
                '        if(m.memory->publishForDevice(0,m.memory->bytes(),true,distrust_write_combined_))return fail(ZornSmmuSparse4KIoError);\n'
                '    }\n'
                '    return kIOReturnSuccess;\n'
                '}',
                'IOReturn ZornGen7DirectVm26::publishMapped()\n'
                '{\n'
                '    if(!attached_ || poisoned_)return kIOReturnNotReady;\n'
                '    struct _ZornPubSlot { const ZornGen7DirectVm26 *vm; uint64_t gen; };\n'
                '    static _ZornPubSlot _zornPubCache[8]{};\n'
                '    static uint32_t _zornPubNext = 0;\n'
                '    const uint64_t _curPubGen = __atomic_load_n(&zorn_wc_reassert_gen, __ATOMIC_ACQUIRE);\n'
                '    if(!distrust_write_combined_){\n'
                '        for(unsigned _pi=0;_pi<8u;++_pi){\n'
                '            if(_zornPubCache[_pi].vm==this && _zornPubCache[_pi].gen==_curPubGen){\n'
                '                zorn_direct_coherent_skips[2]=zorn_direct_coherent_skips[2]+1;\n'
                '                return kIOReturnSuccess;\n'
                '            }\n'
                '        }\n'
                '    }\n'
                '    bool _didPublish = false;\n'
                '    for(size_t i=0;i<objects_;++i) {\n'
                '        const Mapping &m=mappings_[i];\n'
                '        if(!m.memory)continue;\n'
                '        if(coherentMapping(m.writeback,m.shareability)) {zorn_direct_coherent_skips[2]=zorn_direct_coherent_skips[2]+1;continue;}\n'
                '        if(!m.memory->imported() && m.memory->writeCombined() && !distrust_write_combined_)continue;\n'
                '        _didPublish = true;\n'
                '        if(m.memory->publishForDevice(0,m.memory->bytes(),true,distrust_write_combined_))return fail(ZornSmmuSparse4KIoError);\n'
                '    }\n'
                '    if(!distrust_write_combined_ && !_didPublish){\n'
                '        _ZornPubSlot *_ps = nullptr;\n'
                '        for(unsigned _pi=0;_pi<8u;++_pi){ if(_zornPubCache[_pi].vm==this){ _ps=&_zornPubCache[_pi]; break; } }\n'
                '        if(!_ps) _ps = &_zornPubCache[_zornPubNext++ & 7u];\n'
                '        _ps->vm = this; _ps->gen = _curPubGen;\n'
                '    }\n'
                '    return kIOReturnSuccess;\n'
                '}',
            )
            vm_body = checked_replace(
                vm_body,
                '    if(!reset)return kIOReturnBadArgument;\n'
                '    if(!attached_ || poisoned_)return kIOReturnNotReady;\n'
                '    for(size_t i=0;i<objects_;++i) {\n'
                '        const Mapping &m=mappings_[i];\n'
                '        if(!m.memory)continue;\n'
                '        const IOReturn status=m.memory->reassertWriteCombined(reset);\n'
                '        if(status) {m.memory->quarantine();return status;}\n'
                '    }\n'
                '    return kIOReturnSuccess;',
                '    if(!reset)return kIOReturnBadArgument;\n'
                '    if(!attached_ || poisoned_)return kIOReturnNotReady;\n'
                '    struct _ZornReSlot { const ZornGen7DirectVm26 *vm; uint64_t gen; uint32_t tick; };\n'
                '    static _ZornReSlot _zornReCache[8]{};\n'
                '    static uint32_t _zornReNext = 0;\n'
                '    static uint32_t _zornReSawReset = 0;\n'
                '    const uint64_t _curReGen = __atomic_load_n(&zorn_wc_reassert_gen, __ATOMIC_ACQUIRE);\n'
                '    _ZornReSlot *_reSlot = nullptr;\n'
                '    for(unsigned _ri=0;_ri<8u;++_ri){ if(_zornReCache[_ri].vm==this){ _reSlot=&_zornReCache[_ri]; break; } }\n'
                '    if(!_zornReSawReset && _reSlot && _reSlot->gen==_curReGen && ((_reSlot->tick++ & 63u) != 0u)){\n'
                '        return kIOReturnSuccess;\n'
                '    }\n'
                '    uint32_t _localReset = 0;\n'
                '    for(size_t i=0;i<objects_;++i) {\n'
                '        const Mapping &m=mappings_[i];\n'
                '        if(!m.memory || !m.memory->writeCombined() || coherentMapping(m.writeback,m.shareability))continue;\n'
                '        const IOReturn status=m.memory->reassertWriteCombined(&_localReset);\n'
                '        if(status) {m.memory->quarantine();return status;}\n'
                '    }\n'
                '    *reset += _localReset;\n'
                '    if(!_reSlot) _reSlot = &_zornReCache[_zornReNext++ & 7u];\n'
                '    _reSlot->vm = this; _reSlot->gen = _localReset ? 0ull : _curReGen; _reSlot->tick = 1u;\n'
                '    return kIOReturnSuccess;',
            )
            vm_body = checked_replace(
                vm_body,
                'if(!mapping->memory->writeCombined())return kIOReturnSuccess;   /* maintained before every submission anyway */',
                'if(!mapping->memory->writeCombined() || coherentMapping(mapping->writeback,mapping->shareability))return kIOReturnSuccess;   /* maintained before every submission anyway */',
            )
            new_source.write_text(vm_body)
            cmd.extend(['-iquote', str(vm_src.parent), '-iquote', str(original.parent)])
        if obj.name == '1299-ZornGen7DirectSubmit26.cpo' and args.zorn_perf_dvfs:
            sub_src = obj.parent.parent / 'source/direct-runtime/ZornGen7DirectSubmit26.cpp'
            sub_hdr = sub_src.with_name('ZornGen7DirectSubmit26.h')
            if sub_hdr.is_file():
                shutil.copyfile(sub_hdr, source / 'ZornGen7DirectSubmit26.h')
            sub_body = (sub_src if sub_src.is_file() else original).read_text()
            sub_body = checked_replace(
                sub_body,
                'extern "C" {volatile uint64_t zorn_direct_submit_cost[12];}',
                'extern "C" {volatile uint64_t zorn_direct_submit_cost[12]; volatile uint64_t zorn_direct_submit_phases[4];}',
            )
            sub_body = checked_replace(
                sub_body,
                '    if(!attached_ || poisoned_ || !vm_)return zorn_failure_return261(ZornFailureSubmit261,kIOReturnNotReady,ZornFailureBackend261,ZornFailureState261,attached_,poisoned_);\n'
                '    DirectSubmitGateScope gate(vm_->streams_);',
                '    if(!attached_ || poisoned_ || !vm_)return zorn_failure_return261(ZornFailureSubmit261,kIOReturnNotReady,ZornFailureBackend261,ZornFailureState261,attached_,poisoned_);\n'
                '    const uint64_t _gateT0 = submitDiagNow();\n'
                '    DirectSubmitGateScope gate(vm_->streams_);\n'
                '    const uint64_t _gateT1 = submitDiagNow();\n'
                '    if(_gateT0 && _gateT1 >= _gateT0) __atomic_fetch_add(&zorn_direct_submit_phases[0], _gateT1 - _gateT0, __ATOMIC_RELAXED);',
            )
            sub_body = checked_replace(
                sub_body,
                '    IOReturn swept=retireCompleted();',
                '    const uint64_t _retT0 = submitDiagNow();\n'
                '    IOReturn swept=kIOReturnSuccess;\n'
                '    {\n'
                '        const Job *oldest = nullptr;\n'
                '        for (const auto &j : jobs_)\n'
                '            if (j.active && (!oldest || j.fence < oldest->fence)) oldest = &j;\n'
                '        if (oldest) {\n'
                '            uint32_t observed = 0;\n'
                '            const auto st = ring_->wait(oldest->fence, nullptr, 0, &observed);\n'
                '            if (st == NativeAdrenoRingFenceComplete) swept = retireCompletedPrefix(observed);\n'
                '            else if (st != NativeAdrenoRingFenceTimeout) swept = poison();\n'
                '        }\n'
                '    }\n'
                '    const uint64_t _retT1 = submitDiagNow();\n'
                '    if(_retT0 && _retT1 >= _retT0) __atomic_fetch_add(&zorn_direct_submit_phases[1], _retT1 - _retT0, __ATOMIC_RELAXED);',
            )
            sub_body = checked_replace(
                sub_body,
                '    status=ring_->submitFramed(words,word_count,&value);',
                '    const uint64_t _ringT0 = submitDiagNow();\n'
                '    status=ring_->submitFramed(words,word_count,&value);\n'
                '    const uint64_t _ringT1 = submitDiagNow();\n'
                '    if(_ringT0 && _ringT1 >= _ringT0) __atomic_fetch_add(&zorn_direct_submit_phases[2], _ringT1 - _ringT0, __ATOMIC_RELAXED);\n'
                '    __atomic_fetch_add(&zorn_direct_submit_phases[3], 1ull, __ATOMIC_RELAXED);',
            )
            new_source.write_text(sub_body)
            cmd.extend(['-iquote', str(sub_src.parent), '-iquote', str(original.parent)])
        if obj.name == '1324-ZornFt3683Source26-shared.o' and args.zorn_perf_dvfs:
            perf_dir = BUILD['REPO'] / 'patches/gpu/ios26-perf-dvfs'
            geni_dir = BUILD['REPO'].parent / 'UniXNU/drivers/QcomGeniSpi'
            geni_h = (geni_dir / 'GeniSpi.h').read_text()
            old_dma = (
                '    struct geni_dma {\n'
                '        void *ctx;\n'
                '        void (*clean)(void *ctx, void *virt, size_t len);        // write back CPU-dirty lines before the engine reads\n'
                '        void (*clean_inval)(void *ctx, void *virt, size_t len);  // write back and drop before the engine writes\n'
                '        void (*inval)(void *ctx, void *virt, size_t len);        // drop stale lines after the engine wrote\n'
                '        uint8_t *tx_virt, *rx_virt;\n'
                '        uint64_t tx_phys, rx_phys;\n'
                '        size_t size;\n'
                '    } dma;'
            )
            assert old_dma in geni_h
            geni_h = geni_h.replace(
                'struct geni_spi {',
                'struct geni_dma {\n'
                '    void *ctx;\n'
                '    void (*clean)(void *ctx, void *virt, size_t len);\n'
                '    void (*clean_inval)(void *ctx, void *virt, size_t len);\n'
                '    void (*inval)(void *ctx, void *virt, size_t len);\n'
                '    uint8_t *tx_virt, *rx_virt;\n'
                '    uint64_t tx_phys, rx_phys;\n'
                '    size_t size;\n'
                '};\n\nstruct geni_spi {',
                1,
            ).replace(old_dma, '    struct geni_dma dma;', 1)
            (source / 'GeniSpi.h').write_text(geni_h)
            shutil.copyfile(geni_dir / 'GeniSpi.c', source / 'GeniSpi.c')
            shutil.copyfile(perf_dir / 'ZornTouchGeniDma26.h', source / 'ZornTouchGeniDma26.h')
            ts_body = original.read_text()
            ts_body = checked_replace(
                ts_body,
                'static ZornFt3683Trace313::Trace physicalTrace313;\n',
                'static ZornFt3683Trace313::Trace physicalTrace313;\n'
                f'#include "{source / "ZornTouchGeniDma26.h"}"\n',
            )
            ts_body = checked_replace(
                ts_body,
                '    const unsigned status = ZornFt::readMatrixFrame(bus, packet_);',
                '    const unsigned status = ZornTouchGeni26::readMatrixFrameAuto(bus, packet_);',
            )
            ts_body = checked_replace(
                ts_body,
                '        detector_.previous = {};\n'
                '        physicalTrace313.forceRelease();',
                '        detector_.previous = {};\n'
                '        __atomic_store_n(&zorn_touch_active_contacts, 0u, __ATOMIC_RELAXED);\n'
                '        physicalTrace313.forceRelease();',
            )
            ts_body = checked_replace(
                ts_body,
                '    if (!accepted) detector_.previous = previous;\n'
                '    physicalTrace313.poll(true, &frame, accepted);',
                '    if (!accepted) detector_.previous = previous;\n'
                '    else __atomic_store_n(&zorn_touch_active_contacts, frame.count, __ATOMIC_RELAXED);\n'
                '    physicalTrace313.poll(true, &frame, accepted);',
            )
            new_source.write_text(ts_body)
            cmd.extend(['-iquote', str(source), '-iquote', str(original.parent)])
        if obj.name == '1328-ZornFt3683Worker26.cpo' and args.zorn_perf_dvfs:
            tw_body = original.read_text()
            tw_body = checked_replace(
                tw_body,
                'OSDefineMetaClassAndStructors(ZornFt3683Worker26, OSObject);',
                'OSDefineMetaClassAndStructors(ZornFt3683Worker26, OSObject);\n'
                'extern "C" {\n'
                'extern volatile uint32_t zorn_touch_active_contacts;\n'
                'void zorn26_touch_arm_irq(uintptr_t irqPinVa);\n'
                'void zorn26_touch_disarm_irq(void);\n'
                'uint32_t zorn26_touch_irq_seq(void);\n'
                'void zorn26_touch_wait_frame(uint32_t seqBeforeRead, unsigned active, unsigned fallbackPollMs);\n'
                '}\n'
                'static inline uint64_t zornTouchNowMs() {\n'
                '    uint64_t cnt = 0, hz = 0;\n'
                '    __asm__ volatile("mrs %0, cntfrq_el0\\n\\tisb\\n\\tmrs %1, cntpct_el0" : "=r"(hz), "=r"(cnt));\n'
                '    return hz ? ((cnt * 1000ULL) / hz) : 0ULL;\n'
                '}',
            )
            tw_body = checked_replace(
                tw_body,
                '    bus_->cooperateEvery = pacing.cooperateBytes;',
                '    bus_->cooperateEvery = pacingMode ? 768u : pacing.cooperateBytes;',
            )
            tw_body = checked_replace(
                tw_body,
                '    ZornTouchReadBudget26 budget(runPolicy_);\n'
                '    while (budget.next()) {',
                '    uint64_t activeUntilMs = 0;\n'
                '    zorn26_touch_arm_irq(bus_ ? bus_->pins[5] : 0u);\n'
                '    ZornTouchReadBudget26 budget(runPolicy_);\n'
                '    while (budget.next()) {\n'
                '        const uint32_t irqSeq = zorn26_touch_irq_seq();',
            )
            tw_body = checked_replace(
                tw_body,
                '        if (bad >= 10) { reason = End::ConsecutiveBadLimit; break; }\n'
                '        IOSleep(pollMs_);',
                '        if (bad >= 10) { reason = End::ConsecutiveBadLimit; break; }\n'
                '        const uint64_t nowMs = zornTouchNowMs();\n'
                '        if (__atomic_load_n(&zorn_touch_active_contacts, __ATOMIC_RELAXED) > 0u)\n'
                '            activeUntilMs = nowMs + 600ULL;\n'
                '        zorn26_touch_wait_frame(irqSeq, (nowMs < activeUntilMs) ? 1u : 0u, pollMs_);',
            )
            tw_body = checked_replace(
                tw_body,
                '    // A stopped service has already closed dispatch.',
                '    zorn26_touch_disarm_irq();\n'
                '    // A stopped service has already closed dispatch.',
            )
            new_source.write_text(tw_body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1095-MiniIOSurface.cpo':
            v560_src = obj.parent.parent / 'source' / 'MiniIOSurface.cpp'
            mi_src = v560_src if v560_src.is_file() else original
            mi_body = mi_src.read_text()
            mi_body = checked_replace(
                mi_body,
                'static void\n'
                'describeComponents(struct minisurf_plane * plane, uint32_t format)\n'
                '{\n'
                '\t/* in memory order; names: 1 alpha, 2 red, 3 green, 4 blue */\n'
                '\tstatic const uint8_t bgra[4] = { 4, 3, 2, 1 };\n'
                '\tstatic const uint8_t rgba[4] = { 2, 3, 4, 1 };\n'
                '\tconst uint8_t * names;\n'
                '\n'
                '\tif (format == FOURCC(\'B\', \'G\', \'R\', \'A\')) {\n'
                '\t\tnames = bgra;\n'
                '\t} else if (format == FOURCC(\'R\', \'G\', \'B\', \'A\')) {\n'
                '\t\tnames = rgba;\n'
                '\t} else {\n'
                '\t\treturn;\n'
                '\t}\n'
                '\tplane->componentCount = 4;\n'
                '\tfor (unsigned i = 0; i < 4; i++) {\n'
                '\t\tplane->componentBitDepth[i] = 8;\n'
                '\t\tplane->componentBitOffset[i] = (uint8_t) (8 * i);\n'
                '\t\tplane->componentName[i] = names[i];\n'
                '\t\tplane->componentType[i] = 1;            /* unsigned integer */\n'
                '\t\tplane->componentRange[i] = 1;           /* full range */\n'
                '\t}\n'
                '}',
                'static void\n'
                'parsePlaneComponents(OSDictionary * pd, struct minisurf_plane * p)\n'
                '{\n'
                '\tif (pd == NULL) {\n'
                '\t\treturn;\n'
                '\t}\n'
                '\tconst char * keys[5] = {\n'
                '\t\t"IOSurfacePlaneComponentBitDepths",\n'
                '\t\t"IOSurfacePlaneComponentBitOffsets",\n'
                '\t\t"IOSurfacePlaneComponentNames",\n'
                '\t\t"IOSurfacePlaneComponentTypes",\n'
                '\t\t"IOSurfacePlaneComponentRanges",\n'
                '\t};\n'
                '\tuint8_t * targets[5] = {\n'
                '\t\tp->componentBitDepth,\n'
                '\t\tp->componentBitOffset,\n'
                '\t\tp->componentName,\n'
                '\t\tp->componentType,\n'
                '\t\tp->componentRange,\n'
                '\t};\n'
                '\tuint32_t maxCount = 0;\n'
                '\tfor (unsigned k = 0; k < 5; k++) {\n'
                '\t\tOSArray * arr = OSDynamicCast(OSArray, pd->getObject(keys[k]));\n'
                '\t\tif (arr == NULL) {\n'
                '\t\t\tcontinue;\n'
                '\t\t}\n'
                '\t\tuint32_t count = arr->getCount();\n'
                '\t\tif (count > 4) {\n'
                '\t\t\tcount = 4;\n'
                '\t\t}\n'
                '\t\tif (count > maxCount) {\n'
                '\t\t\tmaxCount = count;\n'
                '\t\t}\n'
                '\t\tfor (uint32_t j = 0; j < count; j++) {\n'
                '\t\t\tOSNumber * num = OSDynamicCast(OSNumber, arr->getObject(j));\n'
                '\t\t\tif (num != NULL) {\n'
                '\t\t\t\ttargets[k][j] = (uint8_t) num->unsigned8BitValue();\n'
                '\t\t\t}\n'
                '\t\t}\n'
                '\t}\n'
                '\tif (maxCount != 0) {\n'
                '\t\tp->componentCount = (uint8_t) maxCount;\n'
                '\t}\n'
                '}\n'
                '\n'
                'static void\n'
                'describeComponentsPlane(struct minisurf_plane * plane, uint32_t format, uint32_t planeIdx)\n'
                '{\n'
                '\t/* in memory order; names: 1 alpha, 2 red, 3 green, 4 blue */\n'
                '\tstatic const uint8_t bgra[4] = { 4, 3, 2, 1 };\n'
                '\tstatic const uint8_t rgba[4] = { 2, 3, 4, 1 };\n'
                '\tstatic const uint8_t bgr10[4] = { 4, 3, 2, 0 };\n'
                '\tif ((format == FOURCC(\'B\', \'G\', \'R\', \'A\') || format == FOURCC(\'R\', \'G\', \'B\', \'A\')) && planeIdx == 0) {\n'
                '\t\tconst uint8_t * names = (format == FOURCC(\'B\', \'G\', \'R\', \'A\')) ? bgra : rgba;\n'
                '\t\tplane->componentCount = 4;\n'
                '\t\tfor (unsigned i = 0; i < 4; i++) {\n'
                '\t\t\tplane->componentBitDepth[i] = 8;\n'
                '\t\t\tplane->componentBitOffset[i] = (uint8_t) (8 * i);\n'
                '\t\t\tplane->componentName[i] = names[i];\n'
                '\t\t\tplane->componentType[i] = 1;    /* unsigned integer */\n'
                '\t\t\tplane->componentRange[i] = 1;   /* full range */\n'
                '\t\t}\n'
                '\t} else if ((format == FOURCC(\'w\', \'3\', \'0\', \'r\') || format == FOURCC(\'w\', \'3\', \'0\', \'R\')) && planeIdx == 0) {\n'
                '\t\tplane->componentCount = 3;\n'
                '\t\tfor (unsigned i = 0; i < 3; i++) {\n'
                '\t\t\tplane->componentBitDepth[i] = 10;\n'
                '\t\t\tplane->componentBitOffset[i] = (uint8_t) (10 * i);\n'
                '\t\t\tplane->componentName[i] = bgr10[i];\n'
                '\t\t\tplane->componentType[i] = 1;\n'
                '\t\t\tplane->componentRange[i] = 3;   /* wide range */\n'
                '\t\t}\n'
                '\t} else if (format == FOURCC(\'l\', \'1\', \'0\', \'r\') && planeIdx == 0) {\n'
                '\t\tplane->componentCount = 4;\n'
                '\t\tfor (unsigned i = 0; i < 4; i++) {\n'
                '\t\t\tplane->componentBitDepth[i] = (i == 3) ? 2 : 10;\n'
                '\t\t\tplane->componentBitOffset[i] = (uint8_t) (10 * i);\n'
                '\t\t\tplane->componentName[i] = bgra[i];\n'
                '\t\t\tplane->componentType[i] = 1;\n'
                '\t\t\tplane->componentRange[i] = 1;\n'
                '\t\t}\n'
                '\t} else if (format == FOURCC(\'b\', \'3\', \'a\', \'8\')) {\n'
                '\t\tif (planeIdx == 0) {\n'
                '\t\t\tplane->componentCount = 3;\n'
                '\t\t\tfor (unsigned i = 0; i < 3; i++) {\n'
                '\t\t\t\tplane->componentBitDepth[i] = 10;\n'
                '\t\t\t\tplane->componentBitOffset[i] = (uint8_t) (10 * i);\n'
                '\t\t\t\tplane->componentName[i] = bgr10[i];\n'
                '\t\t\t\tplane->componentType[i] = 1;\n'
                '\t\t\t\tplane->componentRange[i] = 3; /* wide range */\n'
                '\t\t\t}\n'
                '\t\t} else if (planeIdx == 1) {\n'
                '\t\t\tplane->componentCount = 1;\n'
                '\t\t\tplane->componentBitDepth[0] = 8;\n'
                '\t\t\tplane->componentBitOffset[0] = 0;\n'
                '\t\t\tplane->componentName[0] = 1; /* alpha */\n'
                '\t\t\tplane->componentType[0] = 1;\n'
                '\t\t\tplane->componentRange[0] = 1;\n'
                '\t\t}\n'
                '\t}\n'
                '}\n'
                '\n'
                'static void\n'
                'describeComponents(struct minisurf_plane * plane, uint32_t format)\n'
                '{\n'
                '\tdescribeComponentsPlane(plane, format, 0);\n'
                '}',
            )
            mi_body = checked_replace(
                mi_body,
                '\t\t\tp->bytesPerElement = (uint16_t) dictNumber(pd, "IOSurfacePlaneBytesPerElement", bpe ? bpe : 1);\n'
                '\t\t\tp->elementWidth = (uint8_t) pew;\n'
                '\t\t\tp->elementHeight = (uint8_t) peh;\n'
                '\t\t\tp->bytesPerRow = dictNumber(pd, "IOSurfacePlaneBytesPerRow", 0);\n'
                '\t\t\tif (p->bytesPerRow == 0) {\n'
                '\t\t\t\tp->bytesPerRow = alignUp((uint64_t) ((p->width + pew - 1) / pew) * p->bytesPerElement, MINISURF_ROW_ALIGN);\n'
                '\t\t\t}\n'
                '\t\t\tp->size = dictNumber(pd, "IOSurfacePlaneSize", 0);\n'
                '\t\t\tif (p->size == 0) {\n'
                '\t\t\t\tp->size = p->bytesPerRow * ((p->height + peh - 1) / peh);\n'
                '\t\t\t}\n'
                '\t\t\tp->offset = dictNumber(pd, "IOSurfacePlaneOffset", dictNumber(pd, "IOSurfacePlaneBase", (uint32_t) needed));\n'
                '\t\t\tp->extendedPixels[0] = dictNumber(pd, "IOSurfacePlaneExtendedPixelsOnLeft", 0);\n'
                '\t\t\tp->extendedPixels[1] = dictNumber(pd, "IOSurfacePlaneExtendedPixelsOnRight", 0);\n'
                '\t\t\tp->extendedPixels[2] = dictNumber(pd, "IOSurfacePlaneExtendedPixelsOnTop", 0);\n'
                '\t\t\tp->extendedPixels[3] = dictNumber(pd, "IOSurfacePlaneExtendedPixelsOnBottom", 0);\n'
                '\t\t\tif ((uint64_t) p->offset + p->size > needed) {\n'
                '\t\t\t\tneeded = (uint64_t) p->offset + p->size;\n'
                '\t\t\t}\n'
                '\t\t}\n'
                '\t} else if (biplanarLayout(format, &hsub, &vsub, &wide) && width != 0 && height != 0) {',
                '\t\t\tconst uint32_t defBpe = (format == \'b3a8\') ? (i == 0 ? 4u : 1u) : (bpe ? bpe : 1u);\n'
                '\t\t\tp->bytesPerElement = (uint16_t) dictNumber(pd, "IOSurfacePlaneBytesPerElement", defBpe);\n'
                '\t\t\tp->elementWidth = (uint8_t) pew;\n'
                '\t\t\tp->elementHeight = (uint8_t) peh;\n'
                '\t\t\tp->bytesPerRow = dictNumber(pd, "IOSurfacePlaneBytesPerRow", 0);\n'
                '\t\t\tif (p->bytesPerRow == 0) {\n'
                '\t\t\t\tp->bytesPerRow = alignUp((uint64_t) ((p->width + pew - 1) / pew) * p->bytesPerElement, MINISURF_ROW_ALIGN);\n'
                '\t\t\t}\n'
                '\t\t\tp->size = dictNumber(pd, "IOSurfacePlaneSize", 0);\n'
                '\t\t\tif (p->size == 0) {\n'
                '\t\t\t\tp->size = p->bytesPerRow * ((p->height + peh - 1) / peh);\n'
                '\t\t\t}\n'
                '\t\t\tp->offset = dictNumber(pd, "IOSurfacePlaneOffset", dictNumber(pd, "IOSurfacePlaneBase", (uint32_t) needed));\n'
                '\t\t\tp->extendedPixels[0] = dictNumber(pd, "IOSurfacePlaneExtendedPixelsOnLeft", 0);\n'
                '\t\t\tp->extendedPixels[1] = dictNumber(pd, "IOSurfacePlaneExtendedPixelsOnRight", 0);\n'
                '\t\t\tp->extendedPixels[2] = dictNumber(pd, "IOSurfacePlaneExtendedPixelsOnTop", 0);\n'
                '\t\t\tp->extendedPixels[3] = dictNumber(pd, "IOSurfacePlaneExtendedPixelsOnBottom", 0);\n'
                '\t\t\tparsePlaneComponents(pd, p);\n'
                '\t\t\tif ((uint64_t) p->offset + p->size > needed) {\n'
                '\t\t\t\tneeded = (uint64_t) p->offset + p->size;\n'
                '\t\t\t}\n'
                '\t\t}\n'
                '\t} else if (biplanarLayout(format, &hsub, &vsub, &wide) && width != 0 && height != 0) {',
            )
            mi_body = checked_replace(
                mi_body,
                '\t\tc->offset = y->size;\n'
                '\t\tneeded = (uint64_t) c->offset + c->size;\n'
                '\t}',
                '\t\tc->offset = y->size;\n'
                '\t\tneeded = (uint64_t) c->offset + c->size;\n'
                '\t} else if (format == \'b3a8\' && width != 0 && height != 0) {\n'
                '\t\tstruct minisurf_plane * p0 = &s->planes[0], * p1 = &s->planes[1];\n'
                '\n'
                '\t\tplaneCount = 2;\n'
                '\t\tp0->width = width;\n'
                '\t\tp0->height = height;\n'
                '\t\tp0->bytesPerElement = 4;\n'
                '\t\tp0->elementWidth = p0->elementHeight = 1;\n'
                '\t\tp0->bytesPerRow = alignUp((uint64_t) width * 4, MINISURF_ROW_ALIGN);\n'
                '\t\tp0->size = p0->bytesPerRow * height;\n'
                '\t\tp0->offset = 0;\n'
                '\t\tp1->width = width;\n'
                '\t\tp1->height = height;\n'
                '\t\tp1->bytesPerElement = 1;\n'
                '\t\tp1->elementWidth = p1->elementHeight = 1;\n'
                '\t\tp1->bytesPerRow = alignUp((uint64_t) width, MINISURF_ROW_ALIGN);\n'
                '\t\tp1->size = p1->bytesPerRow * height;\n'
                '\t\tp1->offset = p0->size;\n'
                '\t\tneeded = (uint64_t) p1->offset + p1->size;\n'
                '\t}',
            )
            mi_body = checked_replace(
                mi_body,
                '\t\ts->planes[0].elementWidth = (uint8_t) ew;\n'
                '\t\ts->planes[0].elementHeight = (uint8_t) eh;\n'
                '\t\ts->planes[0].size = (uint32_t) needed;\n'
                '\t\tdescribeComponents(&s->planes[0], format);\n'
                '\t}',
                '\t\ts->planes[0].elementWidth = (uint8_t) ew;\n'
                '\t\ts->planes[0].elementHeight = (uint8_t) eh;\n'
                '\t\ts->planes[0].size = (uint32_t) needed;\n'
                '\t\tdescribeComponentsPlane(&s->planes[0], format, 0);\n'
                '\t} else {\n'
                '\t\tfor (uint32_t i = 0; i < planeCount; i++) {\n'
                '\t\t\tif (s->planes[i].componentCount == 0) {\n'
                '\t\t\t\tdescribeComponentsPlane(&s->planes[i], format, i);\n'
                '\t\t\t}\n'
                '\t\t}\n'
                '\t}',
            )
            mi_body = checked_replace(
                mi_body,
                '\tif (s->memory == NULL) {\n'
                '\t\tIOLog("MiniIOSurface: no memory for %u bytes (%u surfaces, %llu MB in use)\\n", alloc, gSurfaceCount,\n'
                '\t\t    gSurfaceBytes >> 20);\n'
                '\t\ts->release();\n'
                '\t\t*error = kIOReturnNoMemory;\n'
                '\t\treturn NULL;\n'
                '\t}',
                '\tif (s->memory == NULL) {\n'
                '\t\tIOLog("MiniIOSurface: no memory for %u bytes (%u surfaces, %llu MB in use)\\n", alloc, gSurfaceCount,\n'
                '\t\t    gSurfaceBytes >> 20);\n'
                '\t\tprintf("MiniIOSurface: no memory for %u bytes (%u surfaces, %llu MB in use)\\n", alloc, gSurfaceCount,\n'
                '\t\t    gSurfaceBytes >> 20);\n'
                '\t\ts->release();\n'
                '\t\t*error = kIOReturnNoMemory;\n'
                '\t\treturn NULL;\n'
                '\t}',
            )
            mi_body = checked_replace(
                mi_body,
                '\tif (props->getObject("IOSurfaceAddressRanges") != NULL) {\n'
                '\t\tIOLog("MiniIOSurface: wrapping client memory in pieces is not supported\\n");\n'
                '\t\t*error = kIOReturnUnsupported;\n'
                '\t\treturn NULL;\n'
                '\t}',
                '\tif (props->getObject("IOSurfaceAddressRanges") != NULL) {\n'
                '\t\tIOLog("MiniIOSurface: wrapping client memory in pieces is not supported\\n");\n'
                '\t\tprintf("MiniIOSurface: wrapping client memory in pieces unsupported\\n");\n'
                '\t\t*error = kIOReturnUnsupported;\n'
                '\t\treturn NULL;\n'
                '\t}',
            )
            mi_body = checked_replace(
                mi_body,
                '\tif (args->scalarInputCount >= 1 && args->scalarInput[0] != 0) {\n'
                '\t\tIOLog("MiniIOSurface: child surfaces are not supported (parent %llu)\\n", args->scalarInput[0]);\n'
                '\t\treturn kIOReturnUnsupported;\n'
                '\t}',
                '\tif (args->scalarInputCount >= 1 && args->scalarInput[0] != 0) {\n'
                '\t\tchar pn[32] = "?";\n'
                '\t\tproc_selfname(pn, sizeof(pn));\n'
                '\t\tIOLog("MiniIOSurface: child surfaces are not supported (parent %llu)\\n", args->scalarInput[0]);\n'
                '\t\tprintf("MiniIOSurface: %s[%d] UNIMPL child parent=%llu\\n", pn, proc_selfpid(), args->scalarInput[0]);\n'
                '\t\treturn kIOReturnUnsupported;\n'
                '\t}',
            )
            mi_body = checked_replace(
                mi_body,
                '\tif (s == NULL) {\n'
                '\t\tIOLog("MiniIOSurface: create failed 0x%x: %ux%u format 0x%x alloc %u\\n", ret,\n'
                '\t\t    dictNumber(props, "IOSurfaceWidth", 0), dictNumber(props, "IOSurfaceHeight", 0),\n'
                '\t\t    dictNumber(props, "IOSurfacePixelFormat", 0), dictNumber(props, "IOSurfaceAllocSize", 0));\n'
                '\t\tprops->release();\n'
                '\t\treturn ret;\n'
                '\t}',
                '\tif (s == NULL) {\n'
                '\t\tchar pn[32] = "?";\n'
                '\t\tproc_selfname(pn, sizeof(pn));\n'
                '\t\tIOLog("MiniIOSurface: create failed 0x%x: %ux%u format 0x%x alloc %u\\n", ret,\n'
                '\t\t    dictNumber(props, "IOSurfaceWidth", 0), dictNumber(props, "IOSurfaceHeight", 0),\n'
                '\t\t    dictNumber(props, "IOSurfacePixelFormat", 0), dictNumber(props, "IOSurfaceAllocSize", 0));\n'
                '\t\tprintf("MiniIOSurface: %s[%d] create FAILED 0x%x %ux%u fmt=0x%x alloc=%u\\n", pn, proc_selfpid(), ret,\n'
                '\t\t    dictNumber(props, "IOSurfaceWidth", 0), dictNumber(props, "IOSurfaceHeight", 0),\n'
                '\t\t    dictNumber(props, "IOSurfacePixelFormat", 0), dictNumber(props, "IOSurfaceAllocSize", 0));\n'
                '\t\tprops->release();\n'
                '\t\treturn ret;\n'
                '\t}',
            )
            mi_body = checked_replace(
                mi_body,
                '\t\t\ttraceLine("MiniIOSurface: %s asks for a surface with%s\\n", procname, line);\n'
                '\t\t}\n'
                '\t}\n'
                '\tprops->release();',
                '\t\t\ttraceLine("MiniIOSurface: %s asks for a surface with%s\\n", procname, line);\n'
                '\t\t}\n'
                '\t}\n'
                '\tprops->release();',
            )
            mi_body = checked_replace(
                mi_body,
                '\tif (selector < 128 && !(gSurfaceLogged[selector / 64] & (1ULL << (selector % 64)))) {\n'
                '\t\tgSurfaceLogged[selector / 64] |= 1ULL << (selector % 64);\n'
                '\t\tIOLog("MiniIOSurface: selector %u not implemented (scalars %u in, %u out; structure %u in, %u out)\\n", selector,\n'
                '\t\t    args->scalarInputCount, args->scalarOutputCount, args->structureInputSize, args->structureOutputSize);\n'
                '\t}',
                '\tif (selector < 128 && !(gSurfaceLogged[selector / 64] & (1ULL << (selector % 64)))) {\n'
                '\t\tchar pn[32] = "?";\n'
                '\t\tproc_selfname(pn, sizeof(pn));\n'
                '\t\tgSurfaceLogged[selector / 64] |= 1ULL << (selector % 64);\n'
                '\t\tIOLog("MiniIOSurface: selector %u not implemented (scalars %u in, %u out; structure %u in, %u out)\\n", selector,\n'
                '\t\t    args->scalarInputCount, args->scalarOutputCount, args->structureInputSize, args->structureOutputSize);\n'
                '\t\tprintf("MiniIOSurface: %s[%d] UNIMPL sel=%u sc=%u/%u st=%u/%u\\n", pn, proc_selfpid(), selector,\n'
                '\t\t    args->scalarInputCount, args->scalarOutputCount, args->structureInputSize, args->structureOutputSize);\n'
                '\t} else {\n'
                '\t\tchar pn[32] = "?";\n'
                '\t\tproc_selfname(pn, sizeof(pn));\n'
                '\t\tstatic uint32_t wkUnimpl = 0;\n'
                '\t\tif (strncmp(pn, "com.apple.WebKit", 16) == 0 && __atomic_fetch_add(&wkUnimpl, 1u, __ATOMIC_RELAXED) < 16u) {\n'
                '\t\t\tprintf("MiniIOSurface[WK]: %s[%d] UNIMPL sel=%u sc=%u/%u st=%u/%u\\n", pn, proc_selfpid(), selector,\n'
                '\t\t\t    args->scalarInputCount, args->scalarOutputCount, args->structureInputSize, args->structureOutputSize);\n'
                '\t\t}\n'
                '\t}',
            )
            new_source.write_text(mi_body)
            cmd.extend(['-iquote', str(v560_src.parent), '-iquote', str(original.parent)])
        if obj.name == '0703-kern_exec.o':
            inputs = (obj, Path(str(obj) + '.command.json'), original)
            expected = ('e5352a63cdf58e48886c0f931a24531e5a93a1804135d32bf36573ef8686ac9d',
                        'aa4c7deeb7d5ac8e6ee80fbbe3f8c6b2acff0c83bfc7327dd9e0c800f29ec64a',
                        'dc6ef5e28d40baa0e3d8950dad98b0ae85735846ba865a58091e6e2cced8bff7')
            if tuple(BUILD['file_pin'](path)['sha256'] for path in inputs) != expected:
                raise ValueError('The native staging exec recipe changed')
            mount_header = source / 'ZornWritableDataMount26.h'
            shutil.copyfile(HERE / mount_header.name, mount_header)
            if args.apfs_retained_seed_report:
                cmd.append('-DZORN_RETAINED_APFS_DATA=1')
            includes, calls = '', ''
            if args.native_stock_staging:
                include = source / 'ZornNativeStagedApps26.inc'
                shutil.copyfile(HERE/include.name, include)
                if args.native_staging_pair:
                    cmd.append('-DZORN_NATIVE_STAGING_PAIR=1')
                includes += f'#include "{include}"\n'
                calls += '\t\terror = zorn26_native_staged_prepare(p);\n\t\tif (error) goto bad_notrans;\n'
            if args.stock_watchdog_policy:
                includes += f'#include "{policy_source}"\n'
                calls += '\t\terror = zorn26_stock_watchdog_policy(p);\n\t\tif (error) goto bad_notrans;\n'
            if args.retire_empty_persona_template:
                includes += f'#include "{template_source}"\n'
                calls += '\t\terror = zorn26_stock_persona_template(p);\n\t\tif (error) goto bad_notrans;\n'
            if args.prepare_session_directories:
                includes += f'#include "{directory_source}"\n'
                calls += ('\t\terror = zorn26_prepare_session_directories(p);\n'
                          '\t\t__atomic_store_n(&zorn26_session_dir_errno, error, __ATOMIC_RELEASE);\n'
                          '\t\tif (error) goto bad_notrans;\n')
            if args.zorn_audio:
                hal_bundle_src = BUILD['REPO'].parent / 'out/zorn/ios26-stock-app-scan-inputs-23g90/zorn-audio-hal/ZornAudioBundle26.h'
                shutil.copyfile(hal_bundle_src, source / 'ZornAudioBundle26.h')
                hal_mount_inc = source / 'ZornAudioMount26.inc'
                shutil.copyfile(BUILD['REPO'] / 'native/audio/ZornAudioMount26.inc', hal_mount_inc)
                includes += f'#include "{hal_mount_inc}"\n'
                calls += '\t\tzorn26_audio_hal_prepare(p);\n'
            elif args.zorn_buttons:
                hal_bundle_src = BUILD['REPO'].parent / 'out/zorn/ios26-stock-app-scan-inputs-23g90/zorn-null-audio-hal/ZornNullAudioBundle26.h'
                shutil.copyfile(hal_bundle_src, source / 'ZornNullAudioBundle26.h')
                hal_mount_inc = source / 'ZornNullAudioMount26.inc'
                shutil.copyfile(BUILD['REPO'] / 'native/audio/ZornNullAudioMount26.inc', hal_mount_inc)
                includes += f'#include "{hal_mount_inc}"\n'
                calls += '\t\tzorn26_null_audio_hal_prepare(p);\n'
            if args.zorn_wifi:
                wpa_mount_inc = source / 'ZornWpaSupplicantMount26.inc'
                shutil.copyfile(BUILD['REPO'] / 'native/wifi/ZornWpaSupplicantMount26.inc', wpa_mount_inc)
                includes += f'#include "{wpa_mount_inc}"\n'
                calls += '\t\tzorn26_wpa_supplicant_prepare(p);\n'
            if args.zorn_upstream_turnip:
                turnip_mount_inc = source / 'ZornTurnipMount26.inc'
                shutil.copyfile(BUILD['REPO'] / 'native/gpu-owned/ZornTurnipMount26.inc', turnip_mount_inc)
                if args.zorn_wifi:
                    includes += '#define ZORN_TURNIP_LOG_WIFI 1\n'
                includes += f'#include "{turnip_mount_inc}"\n'
                calls += '\t\tzorn26_turnip_overlay_prepare(p);\n'
            if args.zorn_upstream_metal:
                metal_mount_inc = source / 'ZornMetalMount26.inc'
                shutil.copyfile(BUILD['REPO'] / 'native/gpu-owned/ZornMetalMount26.inc', metal_mount_inc)
                if args.zorn_wifi:
                    includes += '#define ZORN_METAL_LOG_WIFI 1\n'
                if args.zorn_poster_init:
                    includes += '#define ZORN_POSTER_INIT 1\n'
                includes += f'#include "{metal_mount_inc}"\n'
                calls += '\t\tzorn26_metal_overlay_prepare(p);\n'
            body = checked_replace(original.read_text(), 'static int\nexec_activate_image(struct image_params *imgp)\n{',
                                   includes + '\nstatic int\nexec_activate_image(struct image_params *imgp)\n{')
            extra_exec = ''
            if args.zorn_wifi:
                extra_exec = '\tif (!strcmp(excpath, "/System/Library/CoreServices/SpringBoard.app/SpringBoard")) zorn26_wifi_diag_spawn_once(p);\n'
            body = checked_replace(body, '\tDTRACE_PROC1(exec, uintptr_t, excpath);',
                '\tDTRACE_PROC1(exec, uintptr_t, excpath);\n'
                '\tif (proc_pid(p) == 1 && !strcmp(excpath, "/sbin/launchd.ios")) {\n' + calls + '\t}\n' + extra_exec)
            if args.zorn_poster_init:
                body = checked_replace(
                    body,
                    '\tif (*p == 0 || imgp->ip_ndp == NULL) {\n'
                    '\t\treturn false;\n'
                    '\t}',
                    '\tif (imgp->ip_ndp == NULL) {\n'
                    '\t\treturn false;\n'
                    '\t}',
                )
                body = checked_replace(
                    body,
                    '\treturn any;\n}\n\n/*\n * dada, boot-arg exec_deny',
                    '\tif (namelen == 11 && strncmp(name, "PosterBoard", 11) == 0) {\n'
                    '\t\tstatic const char poster_lib[] = "/System/Library/Extensions/NativeAdrenoMetal.bundle/libzornposter26.dylib";\n'
                    '\t\tsize_t plen = sizeof(poster_lib) - 1;\n'
                    '\t\tif (used + 1 + plen < size) {\n'
                    '\t\t\tif (any) {\n'
                    '\t\t\t\tenv[used++] = \':\';\n'
                    '\t\t\t}\n'
                    '\t\t\tmemcpy(env + used, poster_lib, plen);\n'
                    '\t\t\tused += plen;\n'
                    '\t\t\tenv[used] = 0;\n'
                    '\t\t\tany = true;\n'
                    '\t\t}\n'
                    '\t}\n'
                    '\treturn any;\n}\n\n/*\n * dada, boot-arg exec_deny',
                )
            if args.hfs_hide_app_placeholders:
                glass_anchor = '\t/* Save space for envv[] NULL terminator */'
                glass_inject = (
                    '\tif (imgp->ip_strings && strcmp(imgp->ip_strings, "/usr/libexec/backboardd") == 0) {\n'
                    '\t\tstatic const char * const zorn_glass_env[] = {\n'
                    '\t\t\t"CA_DISABLE_FILTER_MERGING=1",\n'
                    '\t\t\t"CA_DISABLE_FRAMEBUFFER_COMPRESSION=1",\n'
                    '\t\t\t"CA_DISABLE_INLINE_SDFS=1",\n'
                    '\t\t\t"CA_DISABLE_SECURE_INDICATOR=1",\n'
                    '\t\t\t"CA_DISABLE_TILE_SHADERS=1",\n'
                    '\t\t\t"NATIVE_METAL_TIMING=1",\n'
                    '\t\t};\n'
                    '\t\tfor (unsigned zv = 0; zv < sizeof(zorn_glass_env) / sizeof(zorn_glass_env[0]); zv++) {\n'
                    '\t\t\tif (exec_add_user_string(imgp, CAST_USER_ADDR_T(zorn_glass_env[zv]), UIO_SYSSPACE, TRUE) == 0 &&\n'
                    '\t\t\t    imgp->ip_argspace >= new_ptr_size) {\n'
                    '\t\t\t\timgp->ip_argspace -= new_ptr_size;\n'
                    '\t\t\t\timgp->ip_envc++;\n'
                    '\t\t\t}\n'
                    '\t\t}\n'
                    '\t}\n\n'
                )
                body = checked_replace(body, glass_anchor, glass_inject + glass_anchor)
            if args.prepare_session_directories:
                # Track only this invocation. excpath may have been freed at the common return.
                body = checked_replace(body, 'uint64_t zorn_sb_activation_id=0;',
                    'bool zorn_launchd_exec = false;\n\tuint64_t zorn_sb_activation_id=0;')
                anchor = 'if (proc_pid(p) == 1 && !strcmp(excpath, "/sbin/launchd.ios")) {'
                body = checked_replace(body, anchor, anchor + '\n\t\tzorn_launchd_exec = true;')
                if args.hfs_hide_app_placeholders:
                    reset_helper = """
#include <sys/vnode.h>
#include <sys/fcntl.h>
#include <sys/sysproto.h>
#include <vm/vm_kern.h>
bool zorn26_migration_boot_active = false;
static void zorn26_hide_placeholders_reset_once(struct proc *p) {
	static const char marker[] = "/private/var/.zorn26-placeholders-hidden-v20";
	static const char *const targets[] = {
		"/private/var/db/.zorn26-staged-apps-23G90",
		"/private/var/installd/Library/MobileInstallation/LastBuildInfo.plist",
		"/private/var/installd/Library/MobileInstallation/MigrationInfo.plist",
		"/private/var/installd/Library/MobileInstallation/RoleUserMigration.plist",
		"/private/var/installd/Library/MobileInstallation/BackedUpState/SystemAppInstallState.plist",
		"/private/var/mobile/Library/SpringBoard/IconState.plist",
		"/private/var/mobile/Library/Preferences/com.apple.DataMigration.plist",
		"/private/var/mobile/Library/Preferences/com.apple.migration.plist",
		"/private/var/mobile/Containers/Data/InternalDaemon/902831BA-D540-4ADD-AB5E-2797E63FB261/Library/Caches/com.apple.LaunchServices-20971545-v2.csstore",
		"/private/var/mobile/Containers/Data/InternalDaemon/902831BA-D540-4ADD-AB5E-2797E63FB261/Library/Caches/SystemDataOnly-com.apple.LaunchServices-20971545-v2.csstore",
	};
	static const char lsd_v5_marker[] = "/private/var/.zorn26-lsd-rebuild-v5";
	vfs_context_t ctx = vfs_context_current();
	vnode_t vp = NULLVP;
	if (vnode_lookup(marker, VNODE_LOOKUP_NOFOLLOW, &vp, ctx) == 0) {
		vnode_put(vp);
		vnode_t v5vp = NULLVP;
		if (vnode_lookup(lsd_v5_marker, VNODE_LOOKUP_NOFOLLOW, &v5vp, ctx) == ENOENT) {
			zorn26_migration_boot_active = true;
			vm_map_t v5map = get_task_map(current_task());
			mach_vm_address_t v5scratch = 0;
			if (mach_vm_allocate_kernel(v5map, &v5scratch, PAGE_SIZE, VM_MAP_KERNEL_FLAGS_ANYWHERE()) == KERN_SUCCESS) {
				for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); ++i) {
					size_t len = strlen(targets[i]) + 1;
					if (len <= PAGE_SIZE && copyout(targets[i], (user_addr_t)v5scratch, len) == 0) {
						struct unlink_args req = {.path = (user_addr_t)v5scratch};
						int32_t res = 0;
						(void)unlink(p, &req, &res);
					}
				}
				mach_vm_deallocate_kernel(v5map, v5scratch, PAGE_SIZE);
			}
			vnode_t mkvp = NULLVP;
			if (vnode_open(lsd_v5_marker, O_CREAT | O_EXCL | O_NOFOLLOW | FWRITE, 0644, 0, &mkvp, ctx) == 0 && mkvp) {
				(void)vnode_close(mkvp, FWRITE, ctx);
			}
			return;
		} else if (v5vp) {
			vnode_put(v5vp);
		}
		/* Restore com.apple.DataMigration.plist once SystemAppMigrator has completed */
		static const char dm_plist[] = "/private/var/mobile/Library/Preferences/com.apple.DataMigration.plist";
		static const char mi_done[] = "/private/var/installd/Library/MobileInstallation/MigrationInfo.plist";
		vnode_t dmvp = NULLVP, mivp = NULLVP;
		if (vnode_lookup(mi_done, VNODE_LOOKUP_NOFOLLOW, &mivp, ctx) == 0) {
			vnode_put(mivp);
			if (vnode_lookup(dm_plist, VNODE_LOOKUP_NOFOLLOW, &dmvp, ctx) == ENOENT) {
				static const unsigned char dm_bytes[] = {
					0x62, 0x70, 0x6c, 0x69, 0x73, 0x74, 0x30, 0x30, 0xd2, 0x01, 0x02, 0x03,
					0x08, 0x5f, 0x10, 0x16, 0x44, 0x4d, 0x4c, 0x61, 0x73, 0x74, 0x4d, 0x69,
					0x67, 0x72, 0x61, 0x74, 0x69, 0x6f, 0x6e, 0x52, 0x65, 0x73, 0x75, 0x6c,
					0x74, 0x73, 0x5f, 0x10, 0x11, 0x4c, 0x61, 0x73, 0x74, 0x53, 0x79, 0x73,
					0x74, 0x65, 0x6d, 0x56, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0xd2, 0x04,
					0x05, 0x06, 0x07, 0x5c, 0x62, 0x75, 0x69, 0x6c, 0x64, 0x56, 0x65, 0x72,
					0x73, 0x69, 0x6f, 0x6e, 0x57, 0x73, 0x75, 0x63, 0x63, 0x65, 0x73, 0x73,
					0x55, 0x32, 0x30, 0x46, 0x36, 0x36, 0x09, 0x55, 0x32, 0x33, 0x47, 0x39,
					0x30, 0x08, 0x0d, 0x26, 0x3a, 0x3f, 0x4c, 0x54, 0x5a, 0x5b, 0x00, 0x00,
					0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
					0x00, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
					0x00, 0x00, 0x00, 0x00, 0x00, 0x61
				};
				if (vnode_open(dm_plist, O_CREAT | O_EXCL | O_NOFOLLOW | FWRITE, 0644, 0, &dmvp, ctx) == 0 && dmvp) {
					int resid = 0;
					(void)vn_rdwr(UIO_WRITE, dmvp, (caddr_t)(uintptr_t)dm_bytes, (int)sizeof(dm_bytes), 0,
					    UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, p);
					struct vnode_attr dmva;
					VATTR_INIT(&dmva);
					VATTR_SET(&dmva, va_uid, 501);
					VATTR_SET(&dmva, va_gid, 501);
					(void)vnode_setattr(dmvp, &dmva, ctx);
					(void)vnode_close(dmvp, FWRITE, ctx);
				}
			} else if (dmvp) {
				vnode_put(dmvp);
			}
			static const char mig_plist[] = "/private/var/mobile/Library/Preferences/com.apple.migration.plist";
			static const unsigned char mig_bytes[] = {
				0x62, 0x70, 0x6c, 0x69, 0x73, 0x74, 0x30, 0x30, 0xd3, 0x01, 0x02, 0x03,
				0x04, 0x09, 0x0e, 0x5f, 0x10, 0x16, 0x44, 0x4d, 0x4c, 0x61, 0x73, 0x74,
				0x4d, 0x69, 0x67, 0x72, 0x61, 0x74, 0x69, 0x6f, 0x6e, 0x52, 0x65, 0x73,
				0x75, 0x6c, 0x74, 0x73, 0x5f, 0x10, 0x15, 0x44, 0x4d, 0x55, 0x73, 0x65,
				0x72, 0x44, 0x61, 0x74, 0x61, 0x44, 0x69, 0x73, 0x70, 0x6f, 0x73, 0x69,
				0x74, 0x69, 0x6f, 0x6e, 0x5f, 0x10, 0x11, 0x4c, 0x61, 0x73, 0x74, 0x53,
				0x79, 0x73, 0x74, 0x65, 0x6d, 0x56, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e,
				0xd2, 0x05, 0x06, 0x07, 0x08, 0x57, 0x73, 0x75, 0x63, 0x63, 0x65, 0x73,
				0x73, 0x5c, 0x62, 0x75, 0x69, 0x6c, 0x64, 0x56, 0x65, 0x72, 0x73, 0x69,
				0x6f, 0x6e, 0x09, 0x55, 0x32, 0x30, 0x46, 0x36, 0x36, 0xd6, 0x06, 0x0a,
				0x03, 0x0b, 0x0c, 0x0d, 0x0e, 0x0e, 0x0e, 0x0f, 0x10, 0x0f, 0x5f, 0x10,
				0x14, 0x70, 0x72, 0x65, 0x76, 0x69, 0x6f, 0x75, 0x73, 0x42, 0x75, 0x69,
				0x6c, 0x64, 0x56, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0x5f, 0x10, 0x13,
				0x53, 0x79, 0x6e, 0x74, 0x68, 0x65, 0x74, 0x69, 0x63, 0x44, 0x69, 0x64,
				0x55, 0x70, 0x67, 0x72, 0x61, 0x64, 0x65, 0x5f, 0x10, 0x16, 0x44, 0x4d,
				0x4c, 0x61, 0x73, 0x74, 0x4d, 0x69, 0x67, 0x72, 0x61, 0x74, 0x69, 0x6f,
				0x6e, 0x52, 0x65, 0x73, 0x75, 0x6c, 0x74, 0x73, 0x5f, 0x10, 0x1b, 0x45,
				0x72, 0x61, 0x73, 0x65, 0x49, 0x73, 0x52, 0x61, 0x70, 0x69, 0x64, 0x52,
				0x65, 0x74, 0x75, 0x72, 0x6e, 0x54, 0x6f, 0x53, 0x65, 0x72, 0x76, 0x69,
				0x63, 0x65, 0x55, 0x32, 0x33, 0x47, 0x39, 0x30, 0x08, 0xd2, 0x05, 0x06,
				0x07, 0x08, 0x09, 0x08, 0x08, 0x0f, 0x28, 0x40, 0x54, 0x59, 0x61, 0x6e,
				0x6f, 0x75, 0x82, 0x99, 0xaf, 0xc8, 0xe6, 0xec, 0xed, 0xf2, 0xf3, 0x00,
				0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
				0x00, 0x00, 0x13, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
				0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf4
			};
			vnode_t mgvp = NULLVP;
			int need_mig_write = 0;
			if (vnode_lookup(mig_plist, VNODE_LOOKUP_NOFOLLOW, &mgvp, ctx) == ENOENT) {
				need_mig_write = 1;
			} else if (mgvp) {
				struct vnode_attr chkva;
				VATTR_INIT(&chkva);
				VATTR_WANTED(&chkva, va_data_size);
				if (vnode_getattr(mgvp, &chkva, ctx) == 0 &&
				    VATTR_IS_SUPPORTED(&chkva, va_data_size) &&
				    chkva.va_data_size != sizeof(mig_bytes)) {
					need_mig_write = 1;
				}
				vnode_put(mgvp);
				mgvp = NULLVP;
			}
			if (need_mig_write) {
				if (vnode_open(mig_plist, O_CREAT | O_TRUNC | O_NOFOLLOW | FWRITE, 0600, 0, &mgvp, ctx) == 0 && mgvp) {
					int mresid = 0;
					(void)vn_rdwr(UIO_WRITE, mgvp, (caddr_t)(uintptr_t)mig_bytes, (int)sizeof(mig_bytes), 0,
					    UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &mresid, p);
					struct vnode_attr mgva;
					VATTR_INIT(&mgva);
					VATTR_SET(&mgva, va_uid, 501);
					VATTR_SET(&mgva, va_gid, 501);
					(void)vnode_setattr(mgvp, &mgva, ctx);
					(void)vnode_close(mgvp, FWRITE, ctx);
				}
			}
			static const char dis_marker[] = "/private/var/.zorn26-disabled-jobs-v1";
			vnode_t dmvp2 = NULLVP;
			if (vnode_lookup(dis_marker, VNODE_LOOKUP_NOFOLLOW, &dmvp2, ctx) == ENOENT) {
				static const char dis_plist[] = "/private/var/db/com.apple.xpc.launchd/disabled.plist";
				static const char dis_xml[] =
				    "<?xml version=\\"1.0\\" encoding=\\"UTF-8\\"?>\\n"
				    "<!DOCTYPE plist PUBLIC \\"-//Apple//DTD PLIST 1.0//EN\\" \\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\\">\\n"
				    "<plist version=\\"1.0\\">\\n<dict>\\n"
				    "\\t<key>com.apple.bootpd</key><true/>\\n"
				    "\\t<key>com.apple.dhcp6d</key><true/>\\n"
				    "\\t<key>com.apple.ftp-proxy-embedded</key><false/>\\n"
				    "\\t<key>com.apple.watchdogd</key><true/>\\n"
				    "\\t<key>com.apple.CommCenter</key><true/>\\n"
				    "\\t<key>com.apple.bluetoothd</key><true/>\\n"
				    "\\t<key>com.apple.locationd</key><true/>\\n"
				    "\\t<key>com.apple.identityservicesd</key><true/>\\n"
				    "\\t<key>com.apple.cryptexd</key><true/>\\n"
				    "</dict>\\n</plist>\\n";
				vnode_t dvp = NULLVP;
				if (vnode_open(dis_plist, O_CREAT | O_TRUNC | O_NOFOLLOW | FWRITE, 0644, 0, &dvp, ctx) == 0 && dvp) {
					int dresid = 0;
					(void)vn_rdwr(UIO_WRITE, dvp, (caddr_t)(uintptr_t)dis_xml, (int)(sizeof(dis_xml) - 1), 0,
					    UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &dresid, p);
					(void)vnode_close(dvp, FWRITE, ctx);
					vnode_t mkvp = NULLVP;
					if (vnode_open(dis_marker, O_CREAT | O_EXCL | O_NOFOLLOW | FWRITE, 0644, 0, &mkvp, ctx) == 0 && mkvp) {
						(void)vnode_close(mkvp, FWRITE, ctx);
					}
				}
			} else if (dmvp2) {
				vnode_put(dmvp2);
			}
		} else {
			zorn26_migration_boot_active = true;
			static const char staged_mk[] = "/private/var/db/.zorn26-staged-apps-23G90";
			vm_map_t smap = get_task_map(current_task());
			mach_vm_address_t sscratch = 0;
			if (mach_vm_allocate_kernel(smap, &sscratch, PAGE_SIZE, VM_MAP_KERNEL_FLAGS_ANYWHERE()) == KERN_SUCCESS) {
				if (copyout(staged_mk, (user_addr_t)sscratch, sizeof(staged_mk)) == 0) {
					struct unlink_args req = {.path = (user_addr_t)sscratch};
					int32_t res = 0;
					(void)unlink(p, &req, &res);
				}
				mach_vm_deallocate_kernel(smap, sscratch, PAGE_SIZE);
			}
		}
		return;
	}
	zorn26_migration_boot_active = true;
	vm_map_t map = get_task_map(current_task());
	mach_vm_address_t scratch = 0;
	if (mach_vm_allocate_kernel(map, &scratch, PAGE_SIZE, VM_MAP_KERNEL_FLAGS_ANYWHERE()) == KERN_SUCCESS) {
		for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); ++i) {
			size_t len = strlen(targets[i]) + 1;
			if (len <= PAGE_SIZE && copyout(targets[i], (user_addr_t)scratch, len) == 0) {
				struct unlink_args req = {.path = (user_addr_t)scratch};
				int32_t res = 0;
				(void)unlink(p, &req, &res);
			}
		}
		mach_vm_deallocate_kernel(map, scratch, PAGE_SIZE);
	}
	vnode_t mvp = NULLVP;
	if (vnode_open(marker, O_CREAT | O_EXCL | O_NOFOLLOW | FWRITE, 0644, 0, &mvp, ctx) == 0 && mvp) {
		(void)vnode_close(mvp, FWRITE, ctx);
	}
	vnode_t v5init = NULLVP;
	if (vnode_open(lsd_v5_marker, O_CREAT | O_EXCL | O_NOFOLLOW | FWRITE, 0644, 0, &v5init, ctx) == 0 && v5init) {
		(void)vnode_close(v5init, FWRITE, ctx);
	}
}
"""
                    body = checked_replace(body, 'static int\nexec_activate_image(struct image_params *imgp)\n{',
                        reset_helper + '\nstatic int\nexec_activate_image(struct image_params *imgp)\n{')
                    body = checked_replace(body, anchor + '\n\t\tzorn_launchd_exec = true;',
                        anchor + '\n\t\tzorn_launchd_exec = true;\n\t\tzorn26_hide_placeholders_reset_once(p);')
                anchor = 'zorn26_osfiles_exec_end(proc_uniqueid(p),error);'
                body = checked_replace(body, anchor, anchor + '\n\tif (zorn_launchd_exec) '
                    '__atomic_store_n(&zorn26_launchd_activation_errno, error, __ATOMIC_RELEASE);')
            if args.hfs_nopersona_system_proxy:
                adopt_anchor = '\tpersona = persona_lookup(px_persona->pspi_id);\n\tif (!persona) {'
                adopt_patch = (
                    '\tpersona = persona_lookup(px_persona->pspi_id);\n'
                    '\tif (persona && persona->pna_type == PERSONA_SYSTEM_PROXY && persona->pna_path == NULL) {\n'
                    '\t\tpersona_put(persona);\n'
                    '\t\tpersona = NULL;\n'
                    '\t}\n'
                    '\tif (!persona) {'
                )
                body = checked_replace(body, adopt_anchor, adopt_patch)
            new_source.write_text(body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '0704-kern_exit.o':
            inputs = (obj, Path(str(obj) + '.command.json'), original)
            if tuple(BUILD['file_pin'](p)['sha256'] for p in inputs) != PERSONA_EXIT_PINS:
                raise ValueError('The archived process exit source, recipe, or object changed')
            if args.isolated_migration:
                hook = '\tproc_prepareexit(p, rv, perf_notify);'
                body = checked_replace(original.read_text(), hook,
                    '\textern void zorn26_migration_process_exit(const char *, unsigned);\n'
                    '\tzorn26_migration_process_exit(proc_best_name(p), (unsigned)rv);\n' + hook)
                new_source.write_text(body)
            else:
                body = checked_replace(original.read_text(), 'int\nwait4(proc_t q,',
                    'extern void zorn26_stock_persona_reaped(unsigned);\n\nint\nwait4(proc_t q,')
                hook = '\t\t\t/* Conformance change for 6577252.'
                new_source.write_text(checked_replace(body, hook,
                    '\t\t\tif (proc_getpid(q) == 1 && uap->pid == retval[0] && uap->options == WNOHANG &&\n'
                    '\t\t\t    uap->status && !strcmp(proc_best_name(q), "init") &&\n'
                    '\t\t\t    !strcmp(proc_best_name(p), "usermanagerd"))\n'
                    '\t\t\t\tzorn26_stock_persona_reaped((unsigned)status);\n\n' + hook))
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '0468-vfs_syscalls.o':
            inputs = (obj, Path(str(obj) + '.command.json'), original)
            if tuple(BUILD['file_pin'](p)['sha256'] for p in inputs) != STOCK_VFS_PINS:
                raise ValueError('The archived native VFS source, recipe, or object changed')
            body = original.read_text()
            if args.trace_migration_vfs:
                body = modify_stock_vfs(body)
            if args.trace_stock_session_statfs:
                include = None
                if args.trace_session_mount_list:
                    mount_source = source / 'ZornSessionMountList26.inc'
                    shutil.copyfile(HERE / mount_source.name, mount_source)
                    include = source / 'ZornStockSessionStatfs26.inc'
                    hook = 'path = status || !copied ? "unavailable" : zorn_session_fs_path(query);'
                    observer = checked_replace((HERE / include.name).read_text(), hook, hook +
                        '\n\t\tif (operation == ZORN_SFS_PATH64 && stage == ZORN_SFS_LOOKUP && error == ENOENT && '
                        '!status && copied == 1 && !query[0])\n\t\t\tzorn_mount_list_empty_path();')
                    include.write_text('#include "ZornSessionMountList26.inc"\n' + observer)
                    body = modify_session_mount_list(body)
                body = modify_stock_session_statfs(body, include)
            if args.trace_native_fs_control:
                body = modify_native_fs_control(body, source / 'ZornNativeFsControl26.inc')
            if args.hfs_hide_app_placeholders:
                hide_inc = HERE / 'ZornHideAppPlaceholders26.inc'
                body = checked_replace(body, 'void\nvfs_get_statfs64(',
                    f'#include "{hide_inc}"\n\nvoid\nvfs_get_statfs64(')
                body = checked_replace(body, '\treturn namei(ndp);\n}',
                    '\tint zorn_err = namei(ndp);\n'
                    '\tif (!zorn_err && zorn_is_hidden_app_placeholder(ndp->ni_vp)) {\n'
                    '\t\tnameidone(ndp);\n'
                    '\t\tif (ndp->ni_vp) { vnode_put(ndp->ni_vp); ndp->ni_vp = NULLVP; }\n'
                    '\t\tif (ndp->ni_dvp) { vnode_put(ndp->ni_dvp); ndp->ni_dvp = NULLVP; }\n'
                    '\t\treturn ENOENT;\n'
                    '\t}\n'
                    '\treturn zorn_err;\n}')
                swap_target = (
                    '\terror = vn_rename(fdvp, &fvp, &fromnd->ni_cnd, fvap,\n'
                    '\t    tdvp, &tvp, &tond->ni_cnd, tvap,\n'
                    '\t    flags, ctx);'
                )
                body = checked_replace(body, swap_target, swap_target +
                    '\n\tif (error == ENOTSUP && ISSET(flags, VFS_RENAME_SWAP) &&\n'
                    '\t    fvp != NULLVP && tvp != NULLVP &&\n'
                    '\t    !vnode_isdir(fvp) && !vnode_isdir(tvp)) {\n'
                    '\t\tflags &= ~VFS_RENAME_SWAP;\n'
                    '\t\terror = vn_rename(fdvp, &fvp, &fromnd->ni_cnd, fvap,\n'
                    '\t\t    tdvp, &tvp, &tond->ni_cnd, tvap,\n'
                    '\t\t    flags, ctx);\n'
                    '\t}')
                clone_fn_anchor = 'static int\nclonefile_internal('
                clone_helper = (
                    'static int\n'
                    'zorn_clonefile_fallback(vnode_t fvp, vnode_t tdvp, vnode_t *tvpp,\n'
                    '    struct nameidata *tondp, struct vnode_attr *nvap, vfs_context_t ctx)\n'
                    '{\n'
                    '\tenum vtype vt = vnode_vtype(fvp);\n'
                    '\tif (vt == VREG) {\n'
                    '\t\tconst char *cname = proc_best_name(current_proc());\n'
                    '\t\tif (cname && (strcmp(cname, "installd") == 0 ||\n'
                    '\t\t    strcmp(cname, "com.apple.Mobile") == 0 ||\n'
                    '\t\t    strncmp(cname, "MobileInstall", 13) == 0 ||\n'
                    '\t\t    strncmp(cname, "installcoord", 12) == 0)) {\n'
                    '\t\t\tint lerr = VNOP_LINK(fvp, tdvp, &tondp->ni_cnd, ctx);\n'
                    '\t\t\tif (lerr == 0) {\n'
                    '\t\t\t\t*tvpp = NULLVP;\n'
                    '\t\t\t\treturn 0;\n'
                    '\t\t\t}\n'
                    '\t\t}\n'
                    '\t\tvnode_t tvp = NULLVP;\n'
                    '\t\tVATTR_SET(nvap, va_type, VREG);\n'
                    '\t\tif (VATTR_IS_ACTIVE(nvap, va_flags))\n'
                    '\t\t\tnvap->va_flags &= ~UF_COMPRESSED;\n'
                    '\t\tint err = vn_create(tdvp, &tvp, tondp, nvap, 0, 0, NULL, ctx);\n'
                    '\t\tif (err != 0)\n'
                    '\t\t\treturn err;\n'
                    '\t\toff_t fsize = 0;\n'
                    '\t\terr = vnode_size(fvp, &fsize, ctx);\n'
                    '\t\tif (err == 0 && fsize > 0) {\n'
                    '\t\t\tint opened_src = (VNOP_OPEN(fvp, FREAD, ctx) == 0);\n'
                    '\t\t\tint opened_dst = (VNOP_OPEN(tvp, FWRITE, ctx) == 0);\n'
                    '\t\t\tconst size_t bufsz = 65536;\n'
                    '\t\t\tchar *buf = (char *)kalloc_data(bufsz, Z_WAITOK);\n'
                    '\t\t\tif (!buf) {\n'
                    '\t\t\t\terr = ENOMEM;\n'
                    '\t\t\t} else {\n'
                    '\t\t\t\toff_t off = 0;\n'
                    '\t\t\t\twhile (off < fsize && err == 0) {\n'
                    '\t\t\t\t\tsize_t chunk = (fsize - off > (off_t)bufsz) ? bufsz : (size_t)(fsize - off);\n'
                    '\t\t\t\t\tint resid = 0;\n'
                    '\t\t\t\t\terr = vn_rdwr(UIO_READ, fvp, buf, (int)chunk, off, UIO_SYSSPACE,\n'
                    '\t\t\t\t\t    0, vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));\n'
                    '\t\t\t\t\tif (err != 0)\n'
                    '\t\t\t\t\t\tbreak;\n'
                    '\t\t\t\t\tint got = (int)chunk - resid;\n'
                    '\t\t\t\t\tif (got <= 0)\n'
                    '\t\t\t\t\t\tbreak;\n'
                    '\t\t\t\t\tint wresid = 0;\n'
                    '\t\t\t\t\terr = vn_rdwr(UIO_WRITE, tvp, buf, got, off, UIO_SYSSPACE,\n'
                    '\t\t\t\t\t    0, vfs_context_ucred(ctx), &wresid, vfs_context_proc(ctx));\n'
                    '\t\t\t\t\tif (err == 0 && wresid != 0)\n'
                    '\t\t\t\t\t\terr = EIO;\n'
                    '\t\t\t\t\toff += got;\n'
                    '\t\t\t\t}\n'
                    '\t\t\t\tkfree_data(buf, bufsz);\n'
                    '\t\t\t}\n'
                    '\t\t\tif (opened_dst)\n'
                    '\t\t\t\t(void)VNOP_CLOSE(tvp, FWRITE, ctx);\n'
                    '\t\t\tif (opened_src)\n'
                    '\t\t\t\t(void)VNOP_CLOSE(fvp, FREAD, ctx);\n'
                    '\t\t}\n'
                    '\t\tif (err != 0) {\n'
                    '\t\t\t(void)VNOP_REMOVE(tdvp, tvp, &tondp->ni_cnd, 0, ctx);\n'
                    '\t\t\tvnode_put(tvp);\n'
                    '\t\t\treturn err;\n'
                    '\t\t}\n'
                    '\t\t*tvpp = tvp;\n'
                    '\t\treturn 0;\n'
                    '\t}\n'
                    '\tif (vt == VLNK) {\n'
                    '\t\tchar *target = (char *)kalloc_data(MAXPATHLEN, Z_WAITOK | Z_ZERO);\n'
                    '\t\tif (!target)\n'
                    '\t\t\treturn ENOMEM;\n'
                    '\t\tuio_t auio = uio_create(1, 0, UIO_SYSSPACE, UIO_READ);\n'
                    '\t\tuio_addiov(auio, CAST_USER_ADDR_T(target), MAXPATHLEN - 1);\n'
                    '\t\tint err = VNOP_READLINK(fvp, auio, ctx);\n'
                    '\t\tuser_ssize_t len = (MAXPATHLEN - 1) - uio_resid(auio);\n'
                    '\t\tuio_free(auio);\n'
                    '\t\tif (err == 0) {\n'
                    '\t\t\tif (len < 0) len = 0;\n'
                    '\t\t\tif (len >= MAXPATHLEN) len = MAXPATHLEN - 1;\n'
                    '\t\t\ttarget[len] = \'\\0\';\n'
                    '\t\t\tVATTR_SET(nvap, va_type, VLNK);\n'
                    '\t\t\tvnode_t tvp = NULLVP;\n'
                    '\t\t\terr = VNOP_SYMLINK(tdvp, &tvp, &tondp->ni_cnd, nvap, target, ctx);\n'
                    '\t\t\tif (err == 0)\n'
                    '\t\t\t\t*tvpp = tvp;\n'
                    '\t\t}\n'
                    '\t\tkfree_data(target, MAXPATHLEN);\n'
                    '\t\treturn err;\n'
                    '\t}\n'
                    '\treturn ENOTSUP;\n'
                    '}\n\n'
                )
                body = checked_replace(body, clone_fn_anchor, clone_helper + clone_fn_anchor)
                clone_call_anchor = '\terror = VNOP_CLONEFILE(fvp, tdvp, &tvp, cnp, nvap, vnop_flags, ctx);'
                body = checked_replace(body, clone_call_anchor, clone_call_anchor +
                    '\n\tif (error == ENOTSUP) {\n'
                    '\t\terror = zorn_clonefile_fallback(fvp, tdvp, &tvp, tondp, nvap, ctx);\n'
                    '\t}')
                body = checked_replace(body, '\tvfs_get_statfs64(mp, sfsp);\n',
                    '\tvfs_get_statfs64(mp, sfsp);\n\tzorn_fixup_usermanagerd_statfs64(sfsp);\n')
                body = checked_replace(body, '\tvfs_get_statfs64(mp, &sfs);\n\tif ((mp->mnt_kern_flag',
                    '\tvfs_get_statfs64(mp, &sfs);\n\tzorn_fixup_usermanagerd_statfs64(&sfs);\n\tif ((mp->mnt_kern_flag')
                body = checked_replace(body, '\t\tvfs_get_statfs64(mp, &sfs);\n\t\terror = copyout(&sfs, fstp->sfsp',
                    '\t\tvfs_get_statfs64(mp, &sfs);\n\t\tzorn_fixup_usermanagerd_statfs64(&sfs);\n\t\terror = copyout(&sfs, fstp->sfsp')
                munge_anchor = '\t\tvfs_getfstypename(mp, sfs.f_fstypename, MFSNAMELEN);\n\t\tstrlcpy(&sfs.f_mntonname[0], &sfsp->f_mntonname[0], MNAMELEN);'
                if munge_anchor not in body:
                    raise ValueError('Expected munge_statfs anchor')
                body = body.replace(munge_anchor, munge_anchor +
                    '\n\t\tzorn_fixup_statfs_fstype(sfs.f_fstypename, sizeof(sfs.f_fstypename), sfs.f_mntonname);', 1)
            new_source.write_text(body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'IOPlatformExpert.cpo':
            body = original.read_text()
            if args.k80_qtb_provider:
                start = body.index('bool\nIOPlatformDevice::compareName(')
                end = body.index('/* * *', body.index('IOPlatformDevice::getResources(', start))
                body = body[:start] + '#include "ZornQtbPlatformDevice26.inc"\n\n' + body[end:]
            if args.k80_platform_uuid:
                uuid_source = source / 'ZornPlatformUuid26.inc'
                shutil.copyfile(HERE / uuid_source.name, uuid_source)
                uuid_input = source / 'ZornPlatformUuidInput26.h'
                uuid_input.write_text(f'static constexpr char zornPlatformUuid[] = "{args.k80_platform_uuid}";\n')
                body = checked_replace(body, 'bool gIOPlatformUUIDAndSerialDone = false;',
                    '#include "ZornPlatformUuid26.inc"\n\nbool gIOPlatformUUIDAndSerialDone = false;')
            new_source.write_text(body)
            cmd.extend(['-iquote', str(original.parent), '-iquote', str(HERE)])
        if obj.name == 'vfs_vnops.o':
            body = original.read_text()
            trace = HERE/'ZornStockAppOpen26.inc'
            if args.trace_stock_app_opens:
                body = checked_replace(body, 'static int\nvn_open_auth_finish(',
                    f'#include "{trace}"\n\nstatic int\nvn_open_auth_finish(')
            if args.hfs_hide_app_placeholders:
                hide_inc = HERE / 'ZornHideAppPlaceholders26.inc'
                body = checked_replace(body, 'static int\nvn_open_auth_finish(vnode_t vp, int fmode, vfs_context_t ctx)\n{\n\tint error;',
                    f'#include "{hide_inc}"\n\nstatic int\nvn_open_auth_finish(vnode_t vp, int fmode, vfs_context_t ctx)\n{{\n\tint error;\n'
                    '\tif (zorn_is_hidden_app_placeholder(vp)) return ENOENT;')
            if args.trace_stock_app_opens:
                hook = '\tkauth_authorize_fileop(vfs_context_ucred(ctx), KAUTH_FILEOP_OPEN,\n\t    (uintptr_t)vp, 0);'
                body = checked_replace(body, hook, hook + '\n\tzorn_stock_app_open(vp);')
            if session_read:
                body = checked_replace(body, f'#include "{trace}"', f'#include "{trace}"\n#include "ZornSessionRead26.inc"')
                body = checked_replace(body, '\tzorn_stock_app_open(vp);', '\tzorn_stock_app_open(vp);\n'
                    '\tconst unsigned pref_actor = zorn_preference_actor(vp, ctx);\n'
                    '\tif (pref_actor) __atomic_fetch_or(&zornPreferenceEvents, pref_actor, __ATOMIC_RELAXED);')
                hook_read = '\terror = vn_read_common(vp, uio, fp->fp_glob->fg_flag, ctx);'
                body = checked_replace(body, hook_read,
                    '\tstruct zorn_preference_read pref_read = zorn_preference_begin(vp, uio, ctx);\n' + hook_read)
                end = '\tvnode_put(vp);\n\treturn error;\n}\n\n/*\n * File table vnode write routine.'
                body = checked_replace(body, end,
                    '\tzorn_preference_complete(pref_read, error, read_len - uio_resid(uio));\n' + end)
            if args.trace_populated_migration:
                for name in ('ZornStockRegistrarLine26.h', 'ZornStockRegistrarWrite26.inc'):
                    shutil.copyfile(HERE/name, source/name)
                hook = '\terror = VNOP_WRITE(vp, uio, ioflag, ctx);'
                body = checked_replace(body, f'#include "{trace}"', f'#include "{trace}"\n'
                    f'#include "{source / "ZornStockRegistrarWrite26.inc"}"')
                body = checked_replace(body, hook,
                    '\tstruct zorn_migration_text migrationText = {};\n'
                    '\tzorn_read_migration_text(vp, uio, p, &migrationText);\n'
                    '\tunsigned ix = 0;\n\tconst unsigned observed = zorn_registrar_write(vp, uio, p, &ix);\n' + hook +
                    '\n\tif (observed && !error && !uio_resid(uio))\n'
                    '\t\t__atomic_fetch_or(&zornRegistrarOutcomes, observed, __ATOMIC_RELEASE);\n'
                    '\tif (ix && !error && !uio_resid(uio))\n'
                    '\t\t__atomic_fetch_or(&zornCoordinatorOutcomes, ix, __ATOMIC_RELEASE);\n'
                    '\tif (!error && !uio_resid(uio)) zorn_commit_migration_text(&migrationText);')
            new_source.write_text(body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'kern_descrip.o':
            body = original.read_text()
            signature_trace = HERE / 'ZornStockAppSignature26.inc'
            add_start = body.index('\tcase F_ADDFILESIGS:')
            add_end = body.index('#if CONFIG_SUPPLEMENTAL_SIGNATURES', add_start)
            adding = body[add_start:add_end]
            adding = checked_replace(adding,
                '\t\t\t/* ubc_blob_add() has consumed "kernel_blob_addr" if it is zeroed */',
                '\t\t\tif (error) {\n'
                '\t\t\t\tzorn_stock_signature_note(vp, ZORN_STOCK_SIG_ADD_FAILED);\n'
                '\t\t\t}\n'
                '\t\t\t/* ubc_blob_add() has consumed "kernel_blob_addr" if it is zeroed */')
            adding = checked_replace(adding, '\t\t(void) vnode_put(vp);',
                '\t\tif (blob) {\n'
                '\t\t\tzorn_stock_signature_note(vp, ZORN_STOCK_SIG_ADDED |\n'
                '\t\t\t    (blob->csb_platform_binary ? ZORN_STOCK_SIG_ADDED_PLATFORM : 0));\n'
                '\t\t}\n\t\t(void) vnode_put(vp);')
            body = body[:add_start] + adding + body[add_end:]
            query_start = body.index('\tcase F_GETSIGSINFO:')
            query_end = body.index('#if CONFIG_PROTECT', query_start)
            query = checked_replace(body[query_start:query_end],
                '\t\tif (blob == NULL) {\n\t\t\terror = ENOENT;',
                '\t\tif (blob == NULL) {\n\t\t\tzorn_stock_signature_note(vp, ZORN_STOCK_SIG_QUERY_MISSING);\n'
                '\t\t\terror = ENOENT;')
            query = checked_replace(query, '\t\t\tbreak;\n\t\tdefault:',
                '\t\t\tzorn_stock_signature_note(vp, blob->csb_platform_binary ?\n'
                '\t\t\t    ZORN_STOCK_SIG_QUERY_PLATFORM : ZORN_STOCK_SIG_QUERY_OTHER);\n'
                '\t\t\tbreak;\n\t\tdefault:')
            body = body[:query_start] + query + body[query_end:]
            definition = 'int\nsys_fcntl_nocancel('
            new_source.write_text(checked_replace(body, definition,
                f'#include "{signature_trace}"\n\n' + definition))
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'vfs_attrlist.o':
            body = original.read_text()
            hide_inc = HERE / 'ZornHideAppPlaceholders26.inc'
            inc_anchor = '#include <sys/proc_internal.h>'
            body = checked_replace(body, inc_anchor,
                inc_anchor + f'\n#include "{hide_inc}"')
            size_anchor = ('\tif (alp->volattr & ATTR_VOL_FSTYPENAME) {\n'
                           '\t\tmount_lock_spin(mnt);\n'
                           '\t\tfstypename = vfs_getfstypenameref_locked(mnt, &fstypenamelen);\n'
                           '\t\tmount_unlock(mnt);\n'
                           '\t\tvarsize += roundup(fstypenamelen + 1, 4);\n'
                           '\t}')
            size_repl = ('\tif (alp->volattr & ATTR_VOL_FSTYPENAME) {\n'
                         '\t\tmount_lock_spin(mnt);\n'
                         '\t\tfstypename = vfs_getfstypenameref_locked(mnt, &fstypenamelen);\n'
                         '\t\tmount_unlock(mnt);\n'
                         '\t\tconst char *zorn_fstype = zorn_attrlist_fstypename(fstypename, mnt->mnt_vfsstat.f_mntonname);\n'
                         '\t\tvarsize += roundup(strlen(zorn_fstype) + 1, 4);\n'
                         '\t}')
            body = checked_replace(body, size_anchor, size_repl)
            pack_anchor = '\t\t\tattrlist_pack_string(&ab, fstypename, 0);'
            pack_repl = '\t\t\tattrlist_pack_string(&ab, zorn_attrlist_fstypename(fstypename, mnt->mnt_vfsstat.f_mntonname), 0);'
            body = checked_replace(body, pack_anchor, pack_repl)
            new_source.write_text(body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'sys_persona.o':
            body = original.read_text()
            if args.trace_stock_persona:
                trace = HERE/'ZornStockPersona26.inc'
                entry = '/*\n * Syscall entry point / demux.\n */'
                body = checked_replace(body, entry, f'#include "{trace}"\n\n{entry}')
                if args.trace_stock_persona_bootstrap:
                    boot_trace = HERE / 'ZornStockPersonaBootstrap26.inc'
                    alloc = 'static int\nkpersona_alloc_syscall('
                    body = checked_replace(body, alloc, f'#include "{boot_trace}"\n\n' + alloc)
                    before = '\tpersona_init_end(persona, error);\n\n\t/*'
                    body = checked_replace(body, before,
                        '\tpersona_init_end(persona, error);\n\tzorn_stock_persona_allocated(kinfo.persona_type, path != USER_ADDR_NULL);\n\n\t/*')
                hook = '\tdefault:\n\t\terror = ENOSYS;\n\t\tbreak;\n\t}\n\n\treturn error;'
                body = checked_replace(body, hook,
                    hook.replace('\treturn error;', '\tzorn_stock_persona_outcome(op, error);\n\treturn error;'))
            if args.hfs_hide_app_placeholders:
                pid_anchor = '\tpersona = persona_proc_get(pid);\n\tif (!persona) {'
                body = checked_replace(body, pid_anchor,
                    '\textern bool zorn26_migration_boot_active;\n'
                    '\tpersona = persona_proc_get(pid);\n'
                    '\tif (!persona && pid > 1) {\n'
                    '\t\tconst char *cname = proc_best_name(current_proc());\n'
                    '\t\tif (cname) {\n'
                    '\t\t\tbool allow =\n'
                    '\t\t\t    strcmp(cname, "installd") == 0 ||\n'
                    '\t\t\t    strncmp(cname, "installcoord", 12) == 0 ||\n'
                    '\t\t\t    strncmp(cname, "MobileInstallation", 18) == 0 ||\n'
                    '\t\t\t    strcmp(cname, "lsd") == 0 ||\n'
                    '\t\t\t    strcmp(cname, "containermanagerd_system") == 0;\n'
                    '\t\t\tif (!allow && zorn26_migration_boot_active &&\n'
                    '\t\t\t    (strcmp(cname, "containermanagerd") == 0 ||\n'
                    '\t\t\t     strcmp(cname, "usermanagerd") == 0)) {\n'
                    '\t\t\t\tallow = true;\n'
                    '\t\t\t}\n'
                    '\t\t\tif (allow) {\n'
                    '\t\t\t\tpersona = persona_lookup(100);\n'
                    '\t\t\t}\n'
                    '\t\t}\n'
                    '\t}\n'
                    '\tif (!persona) {')
            new_source.write_text(body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == 'MiniAppleKeyStore.cpo':
            body, keystore_output = prepare_keystore_output(original, source)
            new_source.write_text(modify_stock_keystore(body) if args.trace_stock_keystore else body)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '0682-0682-bsd_init.o':
            contents = checked_replace(original.read_text(),
                '\tload_init_program(p);', '\textern void zorn26_start_persistent_data_media(void);\n'
                '\tzorn26_start_persistent_data_media();\n\tload_init_program(p);')
            if args.signed_native_root:
                contents = checked_replace(contents, '\tif (!bsd_rooted_ramdisk()) {',
                    '\tif (bsd_rooted_ramdisk()) {\n'
                    '\t\tpanic("K80 signed root requires native boot mode");\n\t}\n'
                    '\t{')
                guard = '\t\t\tif (autherr) {\n\t\t\t\tpanic("rootvp not authenticated after mounting");\n\t\t\t}'
                contents = checked_replace(contents, guard,
                    '\t\t\textern bool zorn26SignedNativeRootMatches(vnode_t, dev_t);\n'
                    '\t\t\tif (!zorn26SignedNativeRootMatches(rootvnode, rootdev) ||\n'
                    '\t\t\t    (autherr && autherr != ENOTTY)) {\n'
                    '\t\t\t\tpanic("K80 signed HFS root mount authentication failed: Apple status %d", autherr);\n'
                    '\t\t\t}\n'
                    '\t\t\tprintf("K80 signed HFS root verified, Apple root authentication status %d\\n", autherr);')
            new_source.write_text(contents)
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1306-ZornRootPlatform26.cpo':
            pins = (obj, Path(str(obj) + '.command.json'), original)
            if tuple(BUILD['file_pin'](p)['sha256'] for p in pins) != ROOT_PLATFORM_PINS:
                raise ValueError('Archived K80 root platform recipe or source differs')
            check = '    char rd[5]{};\n    if(!PE_parse_boot_argn("rd",rd,sizeof(rd)) || rd[0]!=\'m\' || rd[1]!=\'d\' || rd[2]!=\'0\' || rd[3])return false;'
            new_source.write_text(f'#include "{root_selector}"\n' + checked_replace(
                original.read_text(), check, '    if (!zorn26_signed_root_selected()) return false;'))
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1137-1137-IOKitBSDInit-K80.cpo':
            pins = (obj, Path(str(obj) + '.command.json'), original)
            if tuple(BUILD['file_pin'](p)['sha256'] for p in pins) != ROOT_SELECTION_PINS:
                raise ValueError('Archived K80 BSD root selector recipe or source differs')
            hint = ('\tchar rdEarly[kMaxBootVar];\n\tuint64_t bsdWait = 30ULL * kSecondScale;\n'
                    '\tif (PE_parse_boot_argn("rd", rdEarly, sizeof(rdEarly)) && rdEarly[0] == \'m\' && rdEarly[1] == \'d\') {')
            new_source.write_text(f'#include "{root_selector}"\n' + checked_replace(
                original.read_text(), hint,
                '\tuint64_t bsdWait = 30ULL * kSecondScale;\n\tif (zorn26_signed_root_selected()) {'))
            cmd.extend(['-iquote', str(original.parent)])
        if obj.name == '1302-ZornPlatformTrial26.o':
            pins = (obj, Path(str(obj) + '.command.json'), original)
            if tuple(BUILD['file_pin'](p)['sha256'] for p in pins) != ROOT_TRIAL_PINS:
                raise ValueError('Archived K80 trial admission recipe or source differs')
            contents = original.read_text()
            if args.zorn_audio:
                contents = checked_replace(
                    contents,
                    'void zorn26_reset_prearmed_recovery(void)\n{',
                    'extern void zorn_audio_pa_mute_for_reboot(void) __attribute__((weak));\n'
                    'void zorn26_reset_prearmed_recovery(void)\n{\n'
                    '    if (zorn_audio_pa_mute_for_reboot) zorn_audio_pa_mute_for_reboot();',
                )
            if args.signed_native_root:
                contents = checked_replace(contents,
                    '        int selected=0;char rd[5]={0};', '        int selected=0;')
                contents = f'#include "{root_selector}"\n' + checked_replace(
                    contents, '!PE_parse_boot_argn("rd",rd,sizeof(rd)) || strcmp(rd,"md0")',
                    '!zorn26_signed_root_selected()')
            if args.startup_dim10 or args.stock_watchdog_policy or args.retire_empty_persona_template or args.prepare_session_directories:
                contents = checked_replace(contents, 'static unsigned attempted;',
                    'static unsigned attempted;\nstatic unsigned recovery_ready;')
                contents = checked_replace(contents, '    thread_deallocate(thread);return true;',
                    '    thread_deallocate(thread);\n'
                    '    __atomic_store_n(&recovery_ready, 1u, __ATOMIC_RELEASE);return true;')
                contents += '\nbool zorn26_platform_recovery_ready(void)\n{\n'
                contents += '    return __atomic_load_n(&recovery_ready, __ATOMIC_ACQUIRE) &&\n'
                contents += '        __builtin_arm_rsr64("CNTPCT_EL0") < finish_counter;\n}\n'
                contents += '\nuint64_t zorn26_platform_trial_remaining_us(void)\n{\n'
                contents += '    if (!__atomic_load_n(&recovery_ready, __ATOMIC_ACQUIRE))\n'
                contents += '        return 0;\n'
                contents += '    const uint64_t now = __builtin_arm_rsr64("CNTPCT_EL0");\n'
                contents += '    const uint64_t hz = __builtin_arm_rsr64("CNTFRQ_EL0");\n'
                contents += '    if (now >= finish_counter || hz < 1000000)\n'
                contents += '        return 0;\n'
                contents += '    const uint64_t rem = finish_counter - now;\n'
                contents += '    return (rem / hz) * 1000000ull + ((rem % hz) * 1000000ull) / hz;\n}\n'
            new_source.write_text(contents)
            cmd.extend(['-iquote', str(original.parent)])
        if args.root_overlay and obj.name == '1231-ZornHfsRoot26.cpo':
            dependencies = obj.with_suffix('.d').read_text().split()
            root, = {Path(dep).resolve() for dep in dependencies if dep.endswith('/ZornHfsRoot26.inc')}
            window, = {Path(dep).resolve() for dep in dependencies if dep.endswith('/ZornRootWindow26.h')}
            virtual_files = {}
            for i, arg in enumerate(cmd[:-1]):
                if arg == '-ivfsoverlay':
                    overlay = BUILD['read_json'](Path(cmd[i + 1]))
                    for node in overlay['roots']:
                        if node['type'] == 'file':
                            virtual_files[Path(node['name']).resolve()] = Path(node['external-contents'])
            root = virtual_files.get(root, root)
            window = virtual_files.get(window, window)
            generation = HERE.parents[1] / 'gpu/ios26-screen-probe-ram-root447/generate-read-pages.py'
            runpy.run_path(str(generation))['generate'](
                args.root_overlay, BUILD['file_pin'](args.root_overlay)['sha256'],
                window, source / 'ZornRootReadPages447.inc')
            root_source = root.read_text()
            if args.verify_root_reads:
                root_source = modify_root_reads(root_source)
                cmd.extend(['-iquote', str(source)])
            if args.root_read_policy:
                policy = runpy.run_path(str(HERE / 'build-root-read-policy.py'))
                root_policy_objects, root_policy = policy['compile_policy'](
                    args.root_read_policy, root_table, output, source, recipe, RELEASE['checked'])
                cmd.append('-DZORN26_SIGNED_ROOT_POLICY')
            if args.signed_native_root:
                root_source = checked_replace(root_source,
                    '    } else if (!failed_) status_.phase = Phase::Registered;',
                    '    } else if (!failed_) {\n'
                    '        status_.phase = Phase::Registered;\n'
                    '        __atomic_store_n(&signedRootOwner, this, __ATOMIC_RELEASE);\n'
                    '    }')
                cmd.append('-DZORN26_SIGNED_NATIVE_ROOT')
            (source / root.name).write_text(root_source)
            new_source.write_text(original.read_text())
            cmd.extend(['-iquote', str(original.parent), '-iquote', str(root.parent)])
        if obj.name == '1233-ZornUfsCore26.cpo' and not args.isolated_migration:
            native = BUILD['REPO'] / 'native/ufs-read'
            dependencies = obj.with_suffix('.d').read_text().split()
            unixnu, = {Path(dep).resolve() for dep in dependencies if dep.endswith('/ZornUnixnu64.h')}
            if unixnu.read_bytes() != (native / 'ZornUnixnu64.h').read_bytes():
                raise ValueError('The official archive uses another partition definition')
            policy = source / 'ZornDataStorePolicy.h'
            policy.write_text(checked_replace((native / policy.name).read_text(),
                                               '#include "ZornUnixnu64.h"', f'#include "{unixnu}"'))
            contents = original.read_text()
            for old, new in (
                ('#include "ZornDataStorePolicy.h"', '#include "ZornDataStorePolicy.h"\n#include "PersistOverlay.h"'),
                ('static IOReturn hostSubmit (', 'namespace { bool writableCommandAllowed(const uint8_t *, uint32_t, uint32_t); }\n'
                                                 'static IOReturn hostSubmit ('),
                ('!zornDataCommandAllowed(gHost.virt+kUcdOffset,32,direction,dataBytes,gZornDataMode,gZornDataOpened))',
                 '!zornDataCommandAllowed(gHost.virt+kUcdOffset,32,direction,dataBytes,gZornDataMode,gZornDataOpened) &&\n'
                 '      !writableCommandAllowed(gHost.virt+kUcdOffset,direction,dataBytes))'),
                ('#include "' + str(HERE / 'ZornRetainedRamBlockProvider26.inc') + '"',
                 'namespace ZornUfsCore26 {\n#include "' + str(HERE / 'ZornPersistentRamBlockStore26.inc') + '"\n}'),
            ):
                contents = checked_replace(contents, old, new)
            contents, count = re.subn(r'#include "[^"\n]+/ZornRetainedDataUfs26\.inc"',
                                '#include "' + str(RO / 'ZornRetainedDataUfs26.inc') + '"', contents)
            if count != 1:
                raise ValueError('Archived locked GPT helper changed')
            if args.populated_migration_overlay:
                contents = '#define ZORN_POPULATED_MIGRATION_CONTROL 1\n' + contents
            if args.zorn_audio:
                for old, new in (
                    ('namespace { bool writableCommandAllowed(const uint8_t *, uint32_t, uint32_t); }\n',
                     'namespace { bool writableCommandAllowed(const uint8_t *, uint32_t, uint32_t); bool modemReadCommandAllowed(const uint8_t *, uint32_t, uint32_t); }\n'),
                    ('!writableCommandAllowed(gHost.virt+kUcdOffset,direction,dataBytes))',
                     '!writableCommandAllowed(gHost.virt+kUcdOffset,direction,dataBytes) &&\n      !modemReadCommandAllowed(gHost.virt+kUcdOffset,direction,dataBytes))'),
                    ('namespace ZornUfsCore26 {\n#include "' + str(HERE / 'ZornPersistentRamBlockStore26.inc') + '"\n}',
                     'namespace ZornUfsCore26 {\n#include "' + str(HERE / 'ZornPersistentRamBlockStore26.inc') + '"\n#include "' + str(HERE / 'ZornModemRead26.inc') + '"\n}'),
                ):
                    contents = checked_replace(contents, old, new)
            new_source.write_text(contents)
            cmd.extend(['-I', str(source / 'ramblock')])
        if new_source is not None:
            cmd[source_index] = str(new_source)
        if obj.name == '1230-ZornUfsOwner26.cpo' and (args.ui_swipe or args.zorn_buttons):
            ui_base = BUILD['REPO'].parent / 'out/zorn/ios26-feasibility-20261107/source/os/ios26'
            cmd.extend([
                '-I', str(source),
                '-I', str(ui_base),
                '-I', str(ui_base / 'hid'),
                '-I', str(ui_base.parent.parent / 'common/touch/ft3683'),
                '-I', str(BUILD['REPO'] / 'native/display'),
                '-I', str(ui_base / 'gpu-v269-autonomous-ui-fc312a9aa2c04015b536ec5af59242df'),
            ])
        if obj in identity_objects:
            if obj.name.endswith('-ZornUsbCdc26.o'):
                idx, = (i for i, arg in enumerate(cmd) if arg.endswith('/ZornUsbCdc26.c'))
                cdc = source / 'ZornUsbCdc26.c'
                cdc_text = checked_replace(Path(cmd[idx]).read_text(), old_tag[:12].upper(),
                                           args.boot_tag[:12].upper())
                if args.zorn_wifi:
                    cdc_text = checked_replace(cdc_text,
                                               'if(next && stream.frames<38',
                                               'if(next && stream.frames<240')
                    stream_hdr = (BUILD['REPO'] / 'native/ios26/ZornCdcStream201.h').read_text()
                    stream_hdr = checked_replace(stream_hdr, 'ZornCdcFrames201 = 39', 'ZornCdcFrames201 = 240')
                    stream_hdr = checked_replace(stream_hdr, '119808u', '737280u')
                    (source / 'ZornCdcStream201.h').write_text(stream_hdr)
                    term_hdr = (BUILD['REPO'] / 'native/ios26/ZornCdcTerminal230.h').read_text()
                    term_hdr = checked_replace(term_hdr,
                                               's->frames>0 && s->frames<39 && s->total>=s->length && s->total<=119808;',
                                               's->frames>0 && s->frames<241 && s->total>=s->length && s->total<=737280;')
                    term_hdr = checked_replace(term_hdr,
                                               'return frames>0 && frames<39 && bytes>0 && bytes<=63 &&\n        total<=119808 && bytes<=119808-total;',
                                               'return frames>0 && frames<241 && bytes>0 && bytes<=63 &&\n        total<=737280 && bytes<=737280-total;')
                    (source / 'ZornCdcTerminal230.h').write_text(term_hdr)
                    panic_hdr = (BUILD['REPO'] / 'native/ios26/ZornPanicPacket236.h').read_text()
                    panic_hdr = checked_replace(panic_hdr, 'ZornPanicWireLimit236=529408', 'ZornPanicWireLimit236=1200000')
                    panic_hdr = checked_replace(panic_hdr, 'return frames>0 && frames<39 && total<=119808', 'return frames>0 && frames<241 && total<=737280')
                    (source / 'ZornPanicPacket236.h').write_text(panic_hdr)
                    shutil.copyfile(BUILD['REPO'] / 'native/ios26-serial270/ZornCdcLate270.h',
                                    source / 'ZornCdcLate270.h')
                cdc.write_text(cdc_text)
                cmd[idx] = str(cdc)
            aliases = set()
            deps = obj.with_suffix('.d').read_text().split()
            aliases.update(dep for dep in deps if Path(dep).name in IDENTITIES)
            for i, arg in enumerate(cmd):
                if i == 0 or cmd[i - 1] != '-ivfsoverlay':
                    continue
                overlay = BUILD['read_json'](Path(arg))
                for node in overlay['roots']:
                    if Path(node['name']).name in IDENTITIES:
                        aliases.add(node['name'])
            if aliases:
                override = output / (obj.name + '.identity.vfs.json')
                roots = [{'type': 'file', 'name': name,
                          'external-contents': str(identity_dir / Path(name).name)}
                         for name in sorted(aliases)]
                BUILD['write_json'](override, {'version': 0, 'use-external-names': False, 'roots': roots})
                cmd.extend(['-ivfsoverlay', str(override), '-iquote', str(identity_dir)])
        target = output / obj.name
        archive_old = str(BUILD['REPO'] / 'out/zorn/ios26-feasibility-20261107')
        archive_new = str(WORKSPACE / 'out/zorn/archive-from-device-repo-20261113')
        if Path(archive_new).is_dir() and not Path(archive_old).exists():
            cmd = [arg.replace(archive_old, archive_new) for arg in cmd]
            for i, arg in enumerate(cmd):
                if i == 0 or cmd[i - 1] != '-ivfsoverlay':
                    continue
                src_vfs = Path(arg)
                if not src_vfs.is_file():
                    continue
                vtxt = src_vfs.read_text()
                if archive_old in vtxt:
                    dst_vfs = output / f'{obj.name}.{i}.archive.vfs.json'
                    dst_vfs.write_text(vtxt.replace(archive_old, archive_new))
                    cmd[i] = str(dst_vfs)
        RELEASE['new_output_paths'](cmd, target)
        BUILD['write_json'](Path(str(target) + '.command.json'), dict(arguments=cmd, cwd=recipe['cwd']))
        RELEASE['checked'](cmd, cwd=recipe['cwd'], log=target.with_suffix('.log'))
        if obj in identity_objects:
            body = target.read_bytes()
            if obj.name.endswith('-ZornUsbCdc26.o'):
                if ('ZORN26' + args.boot_tag[:12].upper()).encode() not in body:
                    raise ValueError('USB boot identity did not change')
            elif bytes.fromhex(args.boot_tag) not in body or bytes.fromhex(old_tag) in body:
                raise ValueError(f'Boot identity did not change in {obj.name}')
        replacements[str(obj)] = str(target)
    if len(replacements) != len(names):
        raise ValueError('Not all required K80 objects were rebuilt')
    if apfs_binding:
        release = args.apfs_reader_release or (
            BUILD['REPO'].parent / 'out/zorn/apfs-uuid26-release/kernel/native-inputs.json')
        release = release.resolve(strict=True)
        readers = apfs_reader_objects(all_objects, release)
        if replacements.keys() & readers.keys():
            raise ValueError('The native release would replace a K80 board-specific object')
        replacements.update(readers)
        apfs_binding['reader_release'] = BUILD['file_pin'](release)
        apfs_binding['startup'] = BUILD['file_pin'](source / 'ZornApfsDataStart26.inc')
    new_list = output / 'link.filelist'
    new_list.write_text(''.join(
        replacements.get(path, path) + '\n'
        for path in listed
        if not (args.zorn_wifi and Path(path).name == 'houji_no_ath12k.o')
        and not (args.zorn_audio and Path(path).name in (
            'HoujiFirmware.cpo', '1179-HoujiFirmware.cpo',
            'HoujiAdsp.cpo', '1180-HoujiAdsp.cpo',
            '1181-1181-HoujiAdspTransport.cpo', '1181-HoujiAdspTransport.cpo',
        ))
    ))
    if root_table_object:
        with new_list.open('a') as stream:
            for obj in [root_table_object, *root_policy_objects]:
                stream.write(str(obj) + '\n')
    if args.zorn_wifi:
        wifi_obj_dir = WORKSPACE / 'out/zorn/ath12k-wifi-objs'
        wifi_objs = sorted(wifi_obj_dir.glob('*.o'))
        if not wifi_objs:
            raise ValueError(f'Missing Ath12kWifi objects in {wifi_obj_dir}')
        with new_list.open('a') as stream:
            for obj in wifi_objs:
                stream.write(str(obj) + '\n')
    if args.zorn_upstream_turnip:
        turnip_obj = Path(os.environ.get('ZORN_TURNIP_OBJ', WORKSPACE / 'out/zorn/turnip-upstream/ZornTurnipData.o'))
        if not turnip_obj.is_file():
            raise ValueError(f'Missing Turnip data object: {turnip_obj}')
        with new_list.open('a') as stream:
            stream.write(str(turnip_obj) + '\n')
    if args.zorn_upstream_metal:
        metal_obj = Path(os.environ.get('ZORN_METAL_OBJ', WORKSPACE / 'out/zorn/adreno-metal-upstream/ZornMetalBundleData.o'))
        if not metal_obj.is_file():
            raise ValueError(f'Missing Metal bundle data object: {metal_obj}')
        with new_list.open('a') as stream:
            stream.write(str(metal_obj) + '\n')
    if args.zorn_poster_init:
        poster_obj = WORKSPACE / 'out/zorn/zorn-poster-init/ZornPosterInitData.o'
        if not poster_obj.is_file():
            raise ValueError(f'Missing PosterInit data object: {poster_obj}')
        with new_list.open('a') as stream:
            stream.write(str(poster_obj) + '\n')
    if args.zorn_iris:
        c_recipe = next(
            (output / (Path(p).name + '.command.json') for p in replacements.values()
             if Path(p).name.endswith('.o') and (output / (Path(p).name + '.command.json')).is_file()),
            None,
        )
        cxx_recipe = next(
            (output / (Path(p).name + '.command.json') for p in replacements.values()
             if Path(p).name.endswith('.cpo') and (output / (Path(p).name + '.command.json')).is_file()),
            None,
        )
        if not c_recipe or not cxx_recipe:
            raise ValueError('Missing C/C++ compile recipe in kernel output for --zorn-iris')
        iris_obj_dir = output / 'qcom-iris-objs'
        iris_res = subprocess.run(
            [sys.executable, str(BUILD['REPO'] / 'scripts/build-qcom-iris.py'),
             str(iris_obj_dir), '--c-recipe', str(c_recipe), '--cxx-recipe', str(cxx_recipe)],
            check=True, text=True, capture_output=True,
        )
        iris_objs = [line[4:].strip() for line in iris_res.stdout.splitlines() if line.startswith('OBJ ')]
        if not iris_objs:
            raise ValueError(f'build-qcom-iris.py produced no objects:\n{iris_res.stdout}\n{iris_res.stderr}')
        with new_list.open('a') as stream:
            for obj_path in iris_objs:
                stream.write(obj_path + '\n')
    if args.zorn_audio:
        c_recipe = next(
            (output / (Path(p).name + '.command.json') for p in replacements.values()
             if Path(p).name.endswith('.o') and (output / (Path(p).name + '.command.json')).is_file()),
            None,
        )
        cxx_recipe = next(
            (output / (Path(p).name + '.command.json') for p in replacements.values()
             if Path(p).name.endswith('.cpo') and (output / (Path(p).name + '.command.json')).is_file()),
            None,
        )
        if not c_recipe or not cxx_recipe:
            raise ValueError('Missing C/C++ compile recipe in kernel output for --zorn-audio')
        audio_obj_dir = output / 'zorn-audio-objs'
        audio_res = subprocess.run(
            [sys.executable, str(BUILD['REPO'] / 'scripts/build-zorn-audio.py'),
             str(audio_obj_dir), '--c-recipe', str(c_recipe), '--cxx-recipe', str(cxx_recipe)],
            check=True, text=True, capture_output=True,
        )
        audio_objs = [line[4:].strip() for line in audio_res.stdout.splitlines() if line.startswith('OBJ ')]
        if not audio_objs:
            raise ValueError(f'build-zorn-audio.py produced no objects:\n{audio_res.stdout}\n{audio_res.stderr}')
        with new_list.open('a') as stream:
            for obj_path in audio_objs:
                stream.write(obj_path + '\n')
    link = [replacements.get(arg, arg) for arg in link]
    link[list_index] = str(new_list)
    kernel = output / 'kernel.macho'
    link[link.index('-o') + 1] = str(kernel)
    RELEASE['checked'](link, cwd=output, log=output / 'link.log')
    if root_table and kernel.read_bytes().count(Path(root_table['path']).read_bytes()) != 1:
        raise ValueError('Expected one exact root read hash table in the linked kernel')
    if args.seed and kernel.read_bytes().count(raw) != 1:
        raise ValueError('Expected one exact copy of the 4 GiB seed in the linked kernel')
    if subprocess.check_output(['xcrun', 'nm', '-u', kernel]).strip():
        raise ValueError('Kernel has unresolved symbols')
    BUILD['write_json'](output / 'link.command.json', dict(arguments=link, cwd=str(output)))
    BUILD['write_json'](output / 'offline.json', dict(kernel=BUILD['file_pin'](kernel),
        baseline=BUILD['file_pin'](package_path), persistent_mount=args.persistent_mount,
        retained_apfs=apfs_binding,
        populated_migration_overlay=BUILD['file_pin'](args.populated_migration_overlay) if args.populated_migration_overlay else None,
        isolated_migration=args.isolated_migration, device_ready=False, host_writes_only=True,
        stock_migration_fileops=args.isolated_migration or args.trace_populated_migration,
        migration_catalog=catalog_inputs,
        populated_registration_sampler=args.sample_populated_registration,
        native_stock_staging=BUILD['file_pin'](source/'ZornNativeStagedApps26.inc') if args.native_stock_staging else None,
        native_staging_terminal_packet=args.native_stock_staging,
        native_staging_pair=args.native_staging_pair,
        stock_watchdog_policy=watchdog_policy,
        retired_empty_persona_template=persona_template,
        session_directories=session_directories,
        builtin_root_args=dict(arguments=BOOT_ARGUMENTS['ARGUMENTS'],
            source=BUILD['file_pin'](source/'bootargs.c'),
            patch=BUILD['file_pin'](HERE/'native-builtin-bootargs.patch'),
            origin=BUILD['file_pin'](HERE/'native-builtin-bootargs.json'),
            implementation=BUILD['file_pin'](HERE/'builtin-bootargs.py')) if args.builtin_root_args else None,
        coordinator_serial=args.sample_populated_registration, migration_text_serial=args.sample_populated_registration,
        registrar_sources=[BUILD['file_pin'](source/name) for name in
                           ('ZornStockRegistrarLine26.h', 'ZornStockRegistrarWrite26.inc')]
                          if args.trace_populated_migration else [],
        stock_migration_vfs_trace=args.trace_migration_vfs,
        stock_app_open_trace=BUILD['file_pin'](HERE/'ZornStockAppOpen26.inc') if args.trace_stock_app_opens else None,
        session_read=session_read,
        stock_app_signature_trace=BUILD['file_pin'](HERE/'ZornStockAppSignature26.inc')
            if args.trace_stock_app_signatures else None,
        stock_app_open_cadence=args.trace_stock_app_opens,
        stock_static_trust_count=args.trace_stock_app_opens,
        stock_persona_trace=BUILD['file_pin'](HERE/'ZornStockPersona26.inc') if args.trace_stock_persona else None,
        stock_persona_progress=bool(args.trace_stock_persona),
        stock_keystore_trace=BUILD['file_pin'](HERE/'ZornStockKeyStore26.inc') if args.trace_stock_keystore else None,
        keystore_output=keystore_output,
        session_mount_list=[BUILD['file_pin'](source / name) for name in
            ('ZornSessionMountList26.inc', 'ZornStockSessionStatfs26.inc')] if args.trace_session_mount_list else [],
        stock_session_statfs_trace=BUILD['file_pin'](HERE/'ZornStockSessionStatfs26.inc')
            if args.trace_stock_session_statfs else None,
        stock_persona_bootstrap_trace=BUILD['file_pin'](HERE / 'ZornStockPersonaBootstrap26.inc')
            if args.trace_stock_persona_bootstrap else None,
        native_boot_output_trace=[BUILD['file_pin'](source / name) for name in
            ('ZornNativeBootOutput26.inc', 'ZornNativeBootSerial26.inc')]
            if args.trace_native_boot_output else [],
        native_fs_control_trace=[BUILD['file_pin'](source / name) for name in
            ('ZornNativeFsControl26.inc', 'ZornNativeFsSerial26.inc')]
            if args.trace_native_fs_control else [],
        startup_dim10=[BUILD['file_pin'](source / name) for name in
            ('ZornDsiBrightness.h', 'ZornStartupBrightness26.inc')] if args.startup_dim10 else [],
        k80_qtb_provider=BUILD['file_pin'](HERE / 'ZornQtbPlatformDevice26.inc') if args.k80_qtb_provider else None,
        k80_platform_uuid=dict(source=BUILD['file_pin'](uuid_source), input=BUILD['file_pin'](uuid_input))
            if args.k80_platform_uuid else None,
        persistent_start_delay_ms=args.persistent_start_delay_ms,
        persistent_start_gpu_ready_ms=args.persistent_start_gpu_ready_ms,
        boot_tag=args.boot_tag or old_tag, previous_boot_tag=link_record['previous_boot_tag'],
        root_overlay=BUILD['file_pin'](args.root_overlay) if args.root_overlay else None,
        verified_root_read_table=root_table,
        verified_root_read_policy=root_policy,
        signed_native_root=args.signed_native_root,
        hfs_nopersona_system_proxy=args.hfs_nopersona_system_proxy,
        signed_root_selector=BUILD['file_pin'](root_selector) if args.signed_native_root else None,
        write_seed=BUILD['file_pin'](seed) if args.seed else None,
        staged_objects=[BUILD['file_pin'](Path(path)) for path in replacements.values()]))
    print(kernel)


if __name__ == '__main__':
    main()
