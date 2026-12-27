#!/usr/bin/env python3
"""Build ABI-v1 K80 libvulkan_freedreno.dylib with selected upstream UniXNU Mesa fixes."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

from zorn_mesa_compiler import IR3_PATCH_COMMIT, IR3_PATCHES, MESA_COMPILER_LIBS

REPO = Path(os.environ.get('UNIXNU_WORKSPACE', Path(__file__).resolve().parents[2]))
UPSTREAM = Path(os.environ.get('UNIXNU_UPSTREAM', REPO / 'UniXNU'))
SOURCE_BASE = REPO / 'out/zorn/ios26-feasibility-20261107/source/graphics/turnip-serialized-cost290-71e1465877624de2aaac70d24739bf6f'
OUT = REPO / 'out/zorn/turnip-upstream'
TOOL_ROOT = REPO / 'out/zorn/ios26-feasibility-20261107/toolchains'


def checked_replace(text, old, new):
    count = text.count(old)
    if count != 1:
        raise ValueError(f'Expected 1 occurrence, found {count} for:\n{old[:200]}')
    return text.replace(old, new, 1)


def sha256_file(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def adapt_bo_cache_trim(tu_knl_path):
    """Apply K80 ABI-v1 adaptation of upstream turnip-darwin-bo-cache-trim.patch."""
    body = tu_knl_path.read_text()

    body = checked_replace(
        body,
        '   uint32_t pressure_seen;\n'
        '   struct darwin_bo_cache_stats cache_stats;\n'
        '};\n'
        'static struct darwin_retire_state *darwin_stats_state;   /* for tu_darwin_bo_cache_stats */',
        '   uint32_t pressure_seen;\n'
        '   struct tu_device *owner_dev;\n'
        '   bool trim_timer_armed;\n'
        '   struct darwin_bo_cache_stats cache_stats;\n'
        '};\n'
        'static pthread_mutex_t darwin_stats_lock = PTHREAD_MUTEX_INITIALIZER;\n'
        'static struct darwin_retire_state *darwin_stats_state;   /* protected by darwin_stats_lock */\n\n'
        'static uint64_t\n'
        'darwin_env_mb_to_bytes_default(const char *name, uint64_t default_mb)\n'
        '{\n'
        '   const char *v = getenv(name);\n'
        '   if (!v || !*v)\n'
        '      return default_mb << 20;\n'
        '   char *end = NULL;\n'
        '   unsigned long long mb = strtoull(v, &end, 10);\n'
        '   if (end == v)\n'
        '      return default_mb << 20;\n'
        '   if (mb == 0 || mb > (UINT64_MAX >> 20))\n'
        '      return 0;\n'
        '   return (uint64_t)mb << 20;\n'
        '}\n\n'
        'static uint64_t\n'
        'darwin_bo_cache_max_bo_bytes(void)\n'
        '{\n'
        '   static const uint64_t limit = darwin_env_mb_to_bytes_default("TU_DARWIN_BO_CACHE_MAX_BO_MB", 0);\n'
        '   return limit;\n'
        '}\n\n'
        'static uint64_t\n'
        'darwin_bo_cache_max_bytes(void)\n'
        '{\n'
        '   static const uint64_t limit = darwin_env_mb_to_bytes_default("TU_DARWIN_BO_CACHE_MAX_MB", 0);\n'
        '   return limit;\n'
        '}\n\n'
        'static bool\n'
        'darwin_bo_cache_idle_trim_enabled(void)\n'
        '{\n'
        '   static const bool enabled = debug_get_bool_option("TU_DARWIN_BO_CACHE_IDLE_TRIM", false);\n'
        '   return enabled;\n'
        '}',
    )

    body = checked_replace(
        body,
        'extern "C" __attribute__((visibility("default"))) void\n'
        'tu_darwin_bo_cache_stats(uint64_t out[8])\n'
        '{\n'
        '   struct darwin_retire_state *retire = darwin_stats_state;\n'
        '   memset(out, 0, 8 * sizeof(uint64_t));\n'
        '   if (!retire)\n'
        '      return;\n'
        '   pthread_mutex_lock(&retire->lock);\n'
        '   out[0] = retire->cache_stats.lookups;\n'
        '   out[1] = retire->cache_stats.hits;\n'
        '   out[2] = retire->cache_stats.inserts;\n'
        '   out[3] = retire->cache_stats.evictions;\n'
        '   out[4] = retire->cache_stats.flushes;\n'
        '   out[5] = retire->cache_bytes;\n'
        '   out[6] = retire->cache_stats.bytes_peak;\n'
        '   out[7] = darwin_va_holes();\n'
        '   pthread_mutex_unlock(&retire->lock);\n'
        '}',
        'extern "C" __attribute__((visibility("default"))) void\n'
        'tu_darwin_bo_cache_stats(uint64_t out[8])\n'
        '{\n'
        '   memset(out, 0, 8 * sizeof(uint64_t));\n'
        '   pthread_mutex_lock(&darwin_stats_lock);\n'
        '   struct darwin_retire_state *retire = darwin_stats_state;\n'
        '   if (!retire) {\n'
        '      pthread_mutex_unlock(&darwin_stats_lock);\n'
        '      return;\n'
        '   }\n'
        '   pthread_mutex_lock(&retire->lock);\n'
        '   out[0] = retire->cache_stats.lookups;\n'
        '   out[1] = retire->cache_stats.hits;\n'
        '   out[2] = retire->cache_stats.inserts;\n'
        '   out[3] = retire->cache_stats.evictions;\n'
        '   out[4] = retire->cache_stats.flushes;\n'
        '   out[5] = retire->cache_bytes;\n'
        '   out[6] = retire->cache_stats.bytes_peak;\n'
        '   out[7] = darwin_va_holes();\n'
        '   pthread_mutex_unlock(&retire->lock);\n'
        '   pthread_mutex_unlock(&darwin_stats_lock);\n'
        '}',
    )

    body = checked_replace(
        body,
        '/* Called under retire->lock with a BO whose fence completed. True: the cache took it whole. */\n'
        'static bool\n'
        'darwin_cache_put(struct tu_device *dev, struct darwin_retire_state *retire, const struct darwin_retired_bo *bo)\n'
        '{\n'
        '   if (retire->cache_count == retire->cache_capacity) {',
        'static void darwin_arm_idle_trim_locked(struct darwin_retire_state *retire);\n\n'
        '/* Called under retire->lock with a BO whose fence completed. True: the cache took it whole. */\n'
        'static bool\n'
        'darwin_cache_put(struct tu_device *dev, struct darwin_retire_state *retire, const struct darwin_retired_bo *bo)\n'
        '{\n'
        '   const uint64_t max_cache_bytes = darwin_bo_cache_max_bytes();\n'
        '   if (max_cache_bytes && bo->size > max_cache_bytes)\n'
        '      return false;\n'
        '   if (retire->cache_count == retire->cache_capacity) {',
    )

    body = checked_replace(
        body,
        '   if (retire->cache_bytes > retire->cache_stats.bytes_peak)\n'
        '      retire->cache_stats.bytes_peak = retire->cache_bytes;\n'
        '   ++retire->cache_stats.inserts;\n'
        '   return true;\n'
        '}',
        '   if (retire->cache_bytes > retire->cache_stats.bytes_peak)\n'
        '      retire->cache_stats.bytes_peak = retire->cache_bytes;\n'
        '   ++retire->cache_stats.inserts;\n'
        '   if (max_cache_bytes) {\n'
        '      uint64_t min_stamp = 0;\n'
        '      while (retire->cache_bytes > max_cache_bytes && retire->cache_count > 0) {\n'
        '         int oldest = -1;\n'
        '         for (unsigned i = 0; i < retire->cache_count; ++i) {\n'
        '            if (retire->cache[i].stamp <= min_stamp)\n'
        '               continue;\n'
        '            if (oldest < 0 || retire->cache[i].stamp < retire->cache[oldest].stamp)\n'
        '               oldest = (int)i;\n'
        '         }\n'
        '         if (oldest < 0)\n'
        '            break;\n'
        '         const uint64_t stamp = retire->cache[oldest].stamp;\n'
        '         VkResult ev = darwin_cache_evict(dev, retire, (unsigned)oldest);\n'
        '         if (ev == VK_NOT_READY) {\n'
        '            min_stamp = stamp;\n'
        '            continue;\n'
        '         }\n'
        '         if (ev != VK_SUCCESS)\n'
        '            break;\n'
        '      }\n'
        '   }\n'
        '   if (darwin_bo_cache_idle_trim_enabled() && retire->cache_count > 0)\n'
        '      darwin_arm_idle_trim_locked(retire);\n'
        '   return true;\n'
        '}',
    )

    body = checked_replace(
        body,
        '   pthread_mutex_unlock(&retire->lock);\n'
        '   return result;\n'
        '}\n\n'
        'static VkResult\n'
        'darwin_map_failure(',
        '   pthread_mutex_unlock(&retire->lock);\n'
        '   return result;\n'
        '}\n\n'
        'static void\n'
        'darwin_idle_trim_cb(void *ctx)\n'
        '{\n'
        '   struct darwin_retire_state *expected = (struct darwin_retire_state *)ctx;\n'
        '   pthread_mutex_lock(&darwin_stats_lock);\n'
        '   if (darwin_stats_state != expected || !expected || !expected->owner_dev) {\n'
        '      pthread_mutex_unlock(&darwin_stats_lock);\n'
        '      return;\n'
        '   }\n'
        '   pthread_mutex_lock(&expected->lock);\n'
        '   expected->trim_timer_armed = false;\n'
        '   if (expected->failure == VK_SUCCESS) {\n'
        '      darwin_reap_locked(expected->owner_dev, expected);\n'
        '      darwin_cache_trim(expected->owner_dev, expected);\n'
        '   }\n'
        '   if (expected->failure == VK_SUCCESS && (expected->cache_count > 0 || expected->count > 0))\n'
        '      darwin_arm_idle_trim_locked(expected);\n'
        '   pthread_mutex_unlock(&expected->lock);\n'
        '   pthread_mutex_unlock(&darwin_stats_lock);\n'
        '}\n\n'
        'static void\n'
        'darwin_arm_idle_trim_locked(struct darwin_retire_state *retire)\n'
        '{\n'
        '   if (retire->trim_timer_armed)\n'
        '      return;\n'
        '   retire->trim_timer_armed = true;\n'
        '   dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 2LL * NSEC_PER_SEC),\n'
        '                    dispatch_get_global_queue(QOS_CLASS_UTILITY, 0),\n'
        '                    retire, darwin_idle_trim_cb);\n'
        '}\n\n'
        'extern "C" __attribute__((visibility("default"))) uint64_t tu_darwin_bo_cache_trim(uint64_t max_age_s);\n'
        'extern "C" __attribute__((visibility("default"))) uint64_t\n'
        'tu_darwin_bo_cache_trim(uint64_t max_age_s)\n'
        '{\n'
        '   pthread_mutex_lock(&darwin_stats_lock);\n'
        '   struct darwin_retire_state *retire = darwin_stats_state;\n'
        '   if (!retire || !retire->owner_dev) {\n'
        '      pthread_mutex_unlock(&darwin_stats_lock);\n'
        '      return 0;\n'
        '   }\n'
        '   pthread_mutex_lock(&retire->lock);\n'
        '   struct tu_device *dev = retire->owner_dev;\n'
        '   uint64_t evicted = 0;\n'
        '   if (retire->failure == VK_SUCCESS) {\n'
        '      darwin_reap_locked(dev, retire);\n'
        '      const uint64_t before = retire->cache_bytes;\n'
        '      if (max_age_s == 0) {\n'
        '         darwin_cache_flush(dev, retire);\n'
        '      } else {\n'
        '         const uint64_t now = (uint64_t)(os_time_get_nano() / 1000000000);\n'
        '         for (unsigned i = retire->cache_count; i-- > 0;) {\n'
        '            if (now >= retire->cache[i].freed_s && now - retire->cache[i].freed_s >= max_age_s)\n'
        '               darwin_cache_evict(dev, retire, i);\n'
        '         }\n'
        '      }\n'
        '      evicted = before > retire->cache_bytes ? before - retire->cache_bytes : 0;\n'
        '   }\n'
        '   pthread_mutex_unlock(&retire->lock);\n'
        '   pthread_mutex_unlock(&darwin_stats_lock);\n'
        '   return evicted;\n'
        '}\n\n'
        'static VkResult\n'
        'darwin_map_failure(',
    )

    body = checked_replace(
        body,
        '   const bool cacheable = cache_enabled && !(flags & TU_BO_ALLOC_REPLAYABLE) && !lazy_vma;',
        '   const uint64_t max_bo_bytes = darwin_bo_cache_max_bo_bytes();\n'
        '   const bool cacheable = cache_enabled && !(flags & TU_BO_ALLOC_REPLAYABLE) && !lazy_vma &&\n'
        '                          (!max_bo_bytes || size <= max_bo_bytes);',
    )

    body = checked_replace(
        body,
        '      ++retire->count;\n'
        '      ++retire->enqueued;\n'
        '      darwin_reap_locked(dev, retire);',
        '      ++retire->count;\n'
        '      ++retire->enqueued;\n'
        '      if (darwin_reap_locked(dev, retire) == VK_SUCCESS && darwin_bo_cache_idle_trim_enabled()) {\n'
        '         darwin_cache_trim(dev, retire);\n'
        '         if (retire->cache_count > 0 || retire->count > 0)\n'
        '            darwin_arm_idle_trim_locked(retire);\n'
        '      }',
    )

    body = checked_replace(
        body,
        '   dev->darwin_retire = retire;\n'
        '   darwin_stats_state = retire;',
        '   retire->owner_dev = dev;\n'
        '   dev->darwin_retire = retire;\n'
        '   pthread_mutex_lock(&darwin_stats_lock);\n'
        '   darwin_stats_state = retire;\n'
        '   pthread_mutex_unlock(&darwin_stats_lock);',
    )

    body = checked_replace(
        body,
        '   /* Closing the connection makes the kernel drain the GPU and free every object this client created. */\n'
        '   dw_close_connection();\n'
        '   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;\n'
        '   if (retire) {',
        '   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;\n'
        '   if (retire) {\n'
        '      pthread_mutex_lock(&darwin_stats_lock);\n'
        '      if (darwin_stats_state == retire)\n'
        '         darwin_stats_state = NULL;\n'
        '      pthread_mutex_unlock(&darwin_stats_lock);\n'
        '   }\n'
        '   /* Closing the connection makes the kernel drain the GPU and free every object this client created. */\n'
        '   dw_close_connection();\n'
        '   if (retire) {',
    )

    body = checked_replace(
        body,
        '      if (retire->cache_stats.lookups)\n'
        '         darwin_cache_log(retire);\n'
        '      darwin_stats_state = NULL;',
        '      if (retire->cache_stats.lookups)\n'
        '         darwin_cache_log(retire);',
    )

    tu_knl_path.write_text(body)


def _find_tool_bin(name: str, extra_dirs: list[Path]) -> Path | None:
    for d in extra_dirs:
        cand = d / name
        if cand.is_file() and os.access(cand, os.X_OK):
            return cand
    found = shutil.which(name)
    return Path(found) if found else None


def _prepare_upstream_mesa(src: Path) -> Path:
    """Fetch pinned upstream Mesa 85fda3b36405 and apply UniXNU/patches/mesa/* cleanly."""
    pins_path = UPSTREAM / 'scripts/data/adreno-compiler-inputs.json'
    if not pins_path.is_file():
        raise FileNotFoundError(f'Missing UniXNU Mesa pin file: {pins_path}')
    pins = json.loads(pins_path.read_text())
    commit = pins['mesa']['commit']
    cached = UPSTREAM / '.cache/mesa-work'
    if (cached / '.git').exists():
        head = subprocess.check_output(['git', '-C', str(cached), 'rev-parse', 'HEAD'], text=True).strip()
        if head == commit:
            print(f'Reusing cached upstream Mesa checkout from {cached}...')
            shutil.copytree(cached, src, symlinks=True)
            subprocess.run(['chmod', '-R', 'u+w', str(src)], check=True)
            # If cached checkout is clean, apply patches; if already patched, keep as-is.
            status = subprocess.check_output(['git', '-C', str(src), 'status', '--porcelain'], text=True).strip()
            if not status:
                for rel in pins['patches']:
                    subprocess.run(['git', '-C', str(src), 'apply', str(UPSTREAM / rel)], check=True)
            return UPSTREAM / 'drivers/Adreno740'
    src.mkdir(parents=True, exist_ok=True)
    subprocess.run(['git', 'init', '-q', str(src)], check=True)
    urls = [u for u in (pins['mesa'].get('mirror'), pins['mesa'].get('repository')) if u]
    last_err = None
    for url in urls:
        try:
            print(f'Fetching upstream Mesa {commit[:12]} from {url}...')
            subprocess.run(['git', '-C', str(src), 'fetch', '--depth=1', url, commit], check=True)
            last_err = None
            break
        except subprocess.CalledProcessError as err:
            last_err = err
    if last_err is not None:
        raise last_err
    subprocess.run(['git', '-C', str(src), 'checkout', '--detach', 'FETCH_HEAD'], check=True)
    for rel in pins['patches']:
        patch_file = UPSTREAM / rel
        if patch_file.is_file():
            subprocess.run(['git', '-C', str(src), 'apply', str(patch_file)], check=True)
    return UPSTREAM / 'drivers/Adreno740'


def main(out, *, mainline_ir3, mesa_src=None):
    if mainline_ir3:
        out.mkdir(parents=True, exist_ok=False)
    elif out.exists():
        subprocess.run(['chmod', '-R', 'u+w', str(out)], check=False)
        for _ in range(3):
            shutil.rmtree(out, ignore_errors=True)
            if not out.exists():
                break
            subprocess.run(['rm', '-rf', str(out)], check=False)
    if (out / 'src').exists():
        raise RuntimeError(f'Failed to clean stale Turnip source dir: {out / "src"}')
    out.mkdir(parents=True, exist_ok=True)
    src = out / 'src'
    build = out / 'build'

    use_upstream_clean = bool(mainline_ir3 and (mesa_src is not None or not SOURCE_BASE.is_dir()))
    abi_dir = '../../../k80-abi280'
    if mesa_src is not None:
        print(f'Copying Mesa source from {mesa_src}...')
        shutil.copytree(mesa_src, src, symlinks=True)
        subprocess.run(['chmod', '-R', 'u+w', str(src)], check=True)
        abi_dir = str((UPSTREAM / 'drivers/Adreno740').resolve())
    elif use_upstream_clean:
        abi_dir = str(_prepare_upstream_mesa(src).resolve())
    else:
        print(f'Copying Turnip base source from {SOURCE_BASE}...')
        shutil.copytree(SOURCE_BASE, src, symlinks=True)
        subprocess.run(['chmod', '-R', 'u+w', str(src)], check=True)

        for patch_name in (
            'mesa-darwin-os-misc-sysctl.patch',
            'turnip-opt-b1-dynamic-feedback-rp-reset.patch',
            'turnip-opt-c-explicit-linear-exact-height.patch',
        ):
            patch_path = UPSTREAM / 'patches/mesa' / patch_name
            print(f'Applying {patch_name}...')
            subprocess.run(
                ['patch', '-d', str(src), '-p1', '--batch', '--forward'],
                input=patch_path.read_bytes(),
                check=True,
            )

        if mainline_ir3:
            for name in IR3_PATCHES:
                patch_file = UPSTREAM / 'patches/mesa' / name
                patch_bytes = (
                    patch_file.read_bytes()
                    if patch_file.is_file()
                    else subprocess.check_output(['git', '-C', UPSTREAM, 'show', f'{IR3_PATCH_COMMIT}:patches/mesa/{name}'])
                )
                subprocess.run(
                    ['git', 'apply', '--whitespace=error', '-'],
                    input=patch_bytes, cwd=src, check=True,
                )

        tu_cmd_path = src / 'src/freedreno/vulkan/tu_cmd_buffer.cc'
        tu_cmd_path.write_text(
            checked_replace(
                tu_cmd_path.read_text(),
                '      cmd->state.rp.gmem_disable_reason = "no_linear_height4_pad attachment";\n'
                '      return select(3, true);',
                '      cmd->state.rp.gmem_disable_reason = "no_linear_height4_pad attachment";\n'
                '      return true;',
            )
        )

        print('Applying K80 ABI-v1 adaptation of turnip-darwin-bo-cache-trim.patch...')
        adapt_bo_cache_trim(src / 'src/freedreno/vulkan/tu_knl_darwin.cc')

        assert 'HW_MEMSIZE' in (src / 'src/freedreno/vulkan/tu_knl_darwin.cc').read_text(), \
            'HW_MEMSIZE missing from tu_knl_darwin.cc after patch'
        assert 'MESA_VK_DYNAMIC_ATTACHMENT_FEEDBACK_LOOP_ENABLE' in (src / 'src/freedreno/vulkan/tu_cmd_buffer.cc').read_text(), \
            'dynamic feedback loop patch missing from tu_cmd_buffer.cc after patch'

    target = 'arm64e-apple-ios26.0'
    xc = lambda *a: subprocess.check_output(['xcrun', '--sdk', 'iphoneos', *a], text=True).strip()
    sdk = xc('--show-sdk-path')
    bins = {n: xc('--find', n) for n in ('clang', 'clang++', 'ar', 'strip')}
    flags = ['-target', target, '-isysroot', sdk, '-fstack-protector-strong']
    cross = (
        '[binaries]\n'
        + '\n'.join(
            f'{k} = {v!r}'
            for k, v in {
                'c': bins['clang'],
                'cpp': bins['clang++'],
                'objc': bins['clang'],
                'ar': bins['ar'],
                'strip': bins['strip'],
                'pkg-config': '/usr/bin/false',
            }.items()
        )
        + "\n[host_machine]\nsystem = 'darwin'\ncpu_family = 'aarch64'\ncpu = 'arm64e'\nendian = 'little'\n"
        + '[properties]\nneeds_exe_wrapper = true\n[built-in options]\n'
        + '\n'.join(
            f'{k} = {flags!r}'
            for k in ('c_args', 'cpp_args', 'objc_args', 'c_link_args', 'cpp_link_args', 'objc_link_args')
        )
        + '\n'
    )
    (out / 'ios.cross').write_text(cross)

    macsdk = subprocess.check_output(['xcrun', '--sdk', 'macosx', '--show-sdk-path'], text=True).strip()
    mac_flags = ['-target', 'arm64-apple-macos26.0', '-isysroot', macsdk]
    native = (
        f"[binaries]\nc = {bins['clang']!r}\ncpp = {bins['clang++']!r}\n"
        + '[built-in options]\n'
        + '\n'.join(f'{k} = {mac_flags!r}' for k in ('c_args', 'cpp_args', 'c_link_args', 'cpp_link_args'))
        + '\n'
    )
    (out / 'host.native').write_text(native)

    build_id = sha256_file(src / 'src/freedreno/vulkan/tu_knl_darwin.cc')
    options = [
        '-Dgallium-drivers=',
        '-Dvulkan-drivers=freedreno',
        '-Dfreedreno-kmds=darwin',
        f'-Dtu-darwin-abi-dir={abi_dir}',
        '-Dplatforms=macos',
        '-Dglx=disabled',
        '-Degl=disabled',
        '-Dgbm=disabled',
        '-Dopengl=false',
        '-Dgles1=disabled',
        '-Dgles2=disabled',
        '-Dllvm=disabled',
        '-Dshared-glapi=disabled',
        '-Dxmlconfig=disabled',
        '-Dshader-cache=enabled',
        '-Dtools=',
        '-Dbuild-tests=false',
        '-Dvideo-codecs=',
        '-Dvulkan-layers=',
        '-Dlibunwind=disabled',
        '-Dlmsensors=disabled',
        '-Dvalgrind=disabled',
        '-Dexpat=disabled',
        '-Dzstd=disabled',
        '-Dbuildtype=release',
        '-Db_ndebug=true',
    ]
    if not use_upstream_clean:
        options.extend([
            f'-Dtu-build-id={build_id[:40]}',
            f'-Dtu-builtin-source-id={build_id}',
            '-Dtu-builtin-pack-header=',
        ])

    env = dict(
        os.environ,
        CC=bins['clang'],
        CXX=bins['clang++'],
        OBJC=bins['clang'],
        CFLAGS='',
        CXXFLAGS='',
        OBJCFLAGS='',
        CPPFLAGS='',
        LDFLAGS='',
        PYTHONNOUSERSITE='1',
        PYTHONDONTWRITEBYTECODE='1',
        IPHONEOS_DEPLOYMENT_TARGET='26.0',
    )
    extra_tool_dirs = [
        UPSTREAM / '.cache/mesa-venv/bin',
        UPSTREAM / '.cache/mesa-tools/bin',
        Path('/opt/homebrew/opt/bison/bin'),
        Path('/usr/local/opt/bison/bin'),
        Path('/opt/homebrew/bin'),
        Path('/usr/local/bin'),
        TOOL_ROOT / 'mesa-host-tools/bin',
        TOOL_ROOT / 'gnu-bison-3.8.2/bin',
        TOOL_ROOT / 'glslang-15.3.0/bin',
    ]
    existing_dirs = [str(d) for d in extra_tool_dirs if d.is_dir()]
    env['PATH'] = ':'.join([*existing_dirs, env.get('PATH', '')])
    for k in ('DYLD_LIBRARY_PATH', 'SDKROOT', 'MACOSX_DEPLOYMENT_TARGET', 'IR3_SHADER_DEBUG', 'TU_DEBUG'):
        env.pop(k, None)

    meson_path = _find_tool_bin('meson', extra_tool_dirs)
    if meson_path is None:
        raise FileNotFoundError('meson is required to build Mesa IR3 compiler libs (brew install meson ninja mako pyyaml)')
    meson_bin = str(meson_path)
    subprocess.run(
        [
            meson_bin,
            'setup',
            str(build),
            str(src),
            '--cross-file',
            str(out / 'ios.cross'),
            '--native-file',
            str(out / 'host.native'),
            '--wrap-mode=nodownload',
            *options,
        ],
        env=env,
        check=True,
    )
    if mainline_ir3:
        subprocess.run(['ninja', '-C', str(build), '-j6', *MESA_COMPILER_LIBS], env=env, check=True)
        return

    subprocess.run(
        ['ninja', '-C', str(build), '-j6', 'src/freedreno/vulkan/libvulkan_freedreno.dylib'],
        env=env,
        check=True,
    )

    dylib = out / 'libvulkan_freedreno.dylib'
    shutil.copy2(build / 'src/freedreno/vulkan/libvulkan_freedreno.dylib', dylib)
    subprocess.run(['install_name_tool', '-id', '/usr/lib/libvulkan_freedreno.dylib', str(dylib)], check=True)
    subprocess.run(
        ['codesign', '--force', '--sign', '-', '--timestamp=none', '--pagesize', '4096', str(dylib)],
        check=True,
    )
    subprocess.run(['codesign', '--verify', '--strict', str(dylib)], check=True)

    cs = subprocess.check_output(['codesign', '-dvvv', str(dylib)], stderr=subprocess.STDout, text=True)
    cdhash_match = re.search(r'^CDHash=([0-9a-f]{40})$', cs, re.M)
    if not cdhash_match:
        raise ValueError(f'Missing CDHash in codesign output:\n{cs}')
    cdhash = cdhash_match.group(1)

    hdr = subprocess.check_output(
        ['/opt/homebrew/opt/llvm/bin/llvm-readobj', '--file-headers', '--macho-version-min', str(dylib)],
        text=True,
    )
    if 'CPU_SUBTYPE_ARM64E' not in hdr or 'Platform: ios' not in hdr or 'Version: 26.0' not in hdr:
        raise ValueError(f'Unexpected Mach-O headers:\n{hdr}')

    dylib_sha = sha256_file(dylib)
    (out / 'trust.json').write_text(
        json.dumps(
            {
                'dylib': str(dylib),
                'sha256': dylib_sha,
                'cdhash': cdhash,
                'bytes': dylib.stat().st_size,
                'upstream_commit': '137740473de6ce9026484f69eb3c5d1703cf77ee',
            },
            indent=2,
        )
        + '\n'
    )

    asm = out / 'ZornTurnipData.S'
    asm.write_text(
        '.section __DATA,__const\n'
        '.p2align 4\n'
        '.globl _zorn_turnip_dylib_start\n'
        '.globl _zorn_turnip_dylib_end\n'
        '.globl _zorn_turnip_dylib_sha256\n'
        '_zorn_turnip_dylib_start:\n'
        f'    .incbin "{dylib}"\n'
        '_zorn_turnip_dylib_end:\n'
        '_zorn_turnip_dylib_sha256:\n'
        f'    .ascii "{dylib_sha}\\0"\n'
    )
    obj = out / 'ZornTurnipData.o'
    subprocess.run(
        ['xcrun', 'clang', '-target', target, '-c', '-x', 'assembler-with-cpp', str(asm), '-o', str(obj)],
        check=True,
    )
    print(f'SUCCESS: dylib={dylib} ({dylib.stat().st_size} B) sha256={dylib_sha} cdhash={cdhash}')
    print(f'OBJECT: {obj} ({obj.stat().st_size} B)')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mainline-ir3-out', type=Path, help='new output for compiler archives with the mainline ir3 patches')
    parser.add_argument('--mesa-src', type=Path, default=None, help='optional pre-fetched upstream Mesa checkout dir')
    args = parser.parse_args()
    main(
        args.mainline_ir3_out.resolve() if args.mainline_ir3_out else OUT,
        mainline_ir3=args.mainline_ir3_out is not None,
        mesa_src=args.mesa_src.resolve() if args.mesa_src else None,
    )
