"""Mesa compiler inputs shared by the K80 arm64e build scripts."""

IR3_PATCH_COMMIT = '6c8423f5850e5ba292f9cde1c751a132dfa975f9'
IR3_PATCHES = (
    'ir3-fuse-subgroup-reduce-clusters.patch',
    'ir3-opt-hoist-simplify-imul.patch',
    'ir3-dedup-preamble-slots.patch',
)

MESA_COMPILER_LIBS = [
    'src/freedreno/ir3/libfreedreno_ir3.a',
    'src/freedreno/isa/libir3encode.a',
    'src/freedreno/isa/libir3decode.a',
    'src/freedreno/common/libfreedreno_common.a',
    'src/freedreno/fdl/libfreedreno_layout.a',
    'src/compiler/nir/libnir.a',
    'src/compiler/isaspec/libisaspec.a',
    'src/compiler/libcompiler.a',
    'src/util/libmesa_util.a',
    'src/c11/impl/libmesa_util_c11.a',
    'src/util/libmesa_util_simd.a',
    'src/util/blake3/libblake3.a',
]
