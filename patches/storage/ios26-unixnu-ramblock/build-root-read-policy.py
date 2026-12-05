"""Link the pinned VerifiedRoot reader and the Mbed TLS public RSA backend."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tarfile
import uuid

HERE = Path(__file__).resolve().parent
MBEDTLS_RELEASE = 'mbedtls-3.6.7'
MBEDTLS_REVISION = '068ff080b369adfac81509f9b57b2afabaf82dc5'
MBEDTLS_SHA256 = 'a7e8bcbec0e6f761b4af24f25677626b35f762f68eef79c08677a363212d11f6'
VERIFIED_ROOT_REVISIONS = (
    'def026642c6c6e71be0dea267d989df1d29ddc64',
    '974f043d0c71ba2e60331483a41c6c6d35274ee3',
)
MBEDTLS_SOURCES = ('rsa', 'rsa_alt_helpers', 'bignum', 'bignum_core', 'bignum_mod',
                   'bignum_mod_raw', 'constant_time', 'platform_util', 'md', 'oid',
                   'sha256', 'asn1parse', 'asn1write')


def pin(path):
    with path.open('rb') as file:
        return dict(path=str(path.resolve()), sha256=hashlib.file_digest(file, 'sha256').hexdigest())


def exact(record):
    path = Path(record['path'])
    if record != pin(path):
        raise ValueError(f'Signed root policy input changed: {path}')
    return path


def sources(archive, kit, output):
    if pin(archive)['sha256'] != MBEDTLS_SHA256:
        raise ValueError('Mbed TLS archive differs from the pinned 3.6.7 release')
    revision, diff = (
        subprocess.check_output(['git', '-C', kit, *args], text=True).strip()
        for args in (('rev-parse', 'HEAD'), ('status', '--porcelain', '--untracked-files=no'))
    )
    if revision not in VERIFIED_ROOT_REVISIONS or diff:
        raise ValueError('Expected the clean pinned VerifiedRoot component')
    with tarfile.open(archive) as release:
        release.extractall(output, filter='data')
    mbedtls = output / MBEDTLS_RELEASE
    config = '"ZornVerifiedRootCryptoConfig26.h"'
    flags = ['-I', str(HERE), '-I', str(kit / 'include'), '-I', str(mbedtls / 'include'),
             '-I', str(mbedtls / 'library'), f'-DMBEDTLS_CONFIG_FILE={config}']
    inputs = [mbedtls / 'library' / f'{name}.c' for name in MBEDTLS_SOURCES]
    inputs.extend((kit / 'src/verified_root.c', HERE / 'ZornVerifiedRootCrypto26.c'))
    return flags, inputs


def compile_policy(receipt_path, root_table, output, source, kernel_recipe, checked):
    receipt = json.loads(receipt_path.read_text())
    if receipt['table_sha256'] != root_table['sha256']:
        raise ValueError('Signed policy describes a different root table')
    manifest = exact(receipt['manifest'])
    key = exact(receipt['anchor'])
    archive = exact(receipt['mbedtls_archive'])
    kit = Path(receipt['verified_root'])
    volume = uuid.UUID(receipt['volume_uuid'])
    generation = receipt['minimum_generation']
    if not 1 <= generation < (1 << 64):
        raise ValueError('Root policy requires a positive minimum generation')
    # Reject incoherent inputs before linking. The kernel verifies the signature.
    header = manifest.read_bytes()[:160]
    table_bytes = Path(root_table['path']).stat().st_size
    if (len(header) != 160 or header[40:56] != volume.bytes or len(key.read_bytes()) != 395
            or header[56:88].hex() != root_table['sha256']
            or struct.unpack_from('<Q', header, 24)[0] != table_bytes
            or struct.unpack_from('<Q', header, 152)[0] < generation):
        raise ValueError('Signed policy header disagrees with the exact read table or volume')
    policy_dir = output / 'verified-root-policy'
    policy_dir.mkdir()
    flags, inputs = sources(archive, kit, policy_dir)
    sdk = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
    compiler = kernel_recipe['arguments'][0]
    recipe = [compiler, '-target', 'arm64e-apple-ios26.0', '-isysroot', sdk, '-mkernel', '-DKERNEL',
              '-std=gnu11', '-O2', '-fvisibility=hidden', '-fstack-usage', '-D_FORTIFY_SOURCE=0',
              '-Wno-sign-conversion', '-Wno-implicit-int-conversion', *flags]
    objects = []
    commands = []
    for item in inputs:
        target = policy_dir / f'{item.stem}.o'
        command = recipe + ['-c', str(item), '-o', str(target)]
        checked(command, cwd=output, log=target.with_suffix('.log'))
        commands.append(command)
        objects.append(target)
    glue = policy_dir / 'ZornVerifiedRootPolicyBytes26.c'
    assembly = '.section __TEXT,__const\n.p2align 4\n'
    for name, binary in (('zornRootReadManifest26', manifest), ('zornRootReadKey26', key)):
        assembly += f'.globl _{name}\n_{name}:\n.incbin {json.dumps(str(binary))}\n'
    glue.write_text(f'__asm__({json.dumps(assembly)});\n')
    target = policy_dir / 'ZornVerifiedRootPolicyBytes26.o'
    command = recipe + ['-c', str(glue), '-o', str(target)]
    checked(command, cwd=output, log=target.with_suffix('.log'))
    commands.append(command)
    objects.append(target)
    uuid_bytes = ', '.join(f'0x{byte:02x}' for byte in volume.bytes)
    (source / 'ZornVerifiedRootSignedPolicy26.h').write_text(
        'extern "C" const uint8_t zornRootReadManifest26[], zornRootReadKey26[];\n'
        'extern "C" int zornVerifyRootReadPolicy26(const uint8_t *, size_t, const uint8_t *,\n'
        '    uint64_t, const uint8_t *, size_t, const uint8_t *);\n'
        f'constexpr size_t ZornRootReadManifestBytes26 = {manifest.stat().st_size};\n'
        f'constexpr uint64_t ZornRootReadMinimumGeneration26 = {generation}ULL;\n'
        f'constexpr uint8_t ZornRootReadUuid26[16] = {{{uuid_bytes}}};\n')
    verified_root_revision = subprocess.check_output(['git', '-C', kit, 'rev-parse', 'HEAD'], text=True).strip()
    record = dict(source_receipt=pin(receipt_path), manifest=pin(manifest), anchor=pin(key),
                  mbedtls_archive=pin(archive), mbedtls_revision=MBEDTLS_REVISION,
                  verified_root_revision=verified_root_revision,
                  volume_uuid=str(volume), minimum_generation=generation,
                  commands=commands, objects=[pin(obj) for obj in objects])
    evidence = policy_dir / 'build.json'
    evidence.write_text(json.dumps(record, indent=2) + '\n')
    return objects, pin(evidence)
