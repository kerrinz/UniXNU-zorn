#!/usr/bin/env python3
"""Build Route 3 NativeMetal (UniXNU/NativeMetal v417 -> Adreno 750 0x43051401) for Redmi K80 (zorn) iOS 26 (arm64e).

Architecture (zero metal2vulkan, zero Vulkan/Turnip runtime, zero libLLVM, zero IOGPU.framework):
  - objc/NativeAdrenoMetalV2 : arm64e Objective-C++ _MTLDevice plugin (iOS 26 flat bundle)
  - cpp/air-to-nir           : Direct Apple AIR -> Mesa NIR -> Adreno 750 IR3 compiler + Format-v3 cache (v115)
  - cpp/pm4-a740             : Adreno 750 (a7xx_gen3) PM4 command-stream emitter (Concurrent Binning + GMEM + UBWC4 + Sysmem)
  - rust/native-metal-v2-ffi : Checked C ABI bridge + lock-free metal-plan + unlocked backend-xnu-adreno
                               (native arm64e-apple-ios-pauth PAC via rust-nightly-20261103)
  - Mesa 85fda3b36405        : Prebuilt arm64e-apple-ios26.0 compiler-only static libs
"""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys

NATIVE_METAL_COMMIT = '9ab2d5afa41a32601cbdb9a6d870a22409c403e9'
WORKSPACE = Path(os.environ.get('UNIXNU_WORKSPACE', Path(__file__).resolve().parents[2]))
REPO = Path(__file__).resolve().parents[1]
UPSTREAM = Path(os.environ.get('UNIXNU_UPSTREAM', WORKSPACE / 'UniXNU'))
NATIVE_METAL_DRV = Path(
    os.environ.get('UNIXNU_NATIVE_METAL_DRV')
    or os.environ.get('UNIXNU_CAIHONG_DRV')
    or (WORKSPACE / 'NativeMetal')
)
TOOL_ROOT = WORKSPACE / 'out/zorn/ios26-feasibility-20261107/toolchains'
RUST_BIN = TOOL_ROOT / 'rust-nightly-20261103/bin'
TARGET_JSON = WORKSPACE / 'out/zorn/ios26-feasibility-20261107/reference/houji/graphics/ios26/arm64e-apple-ios-pauth.json'
MESA_SRC = WORKSPACE / 'out/zorn/turnip-upstream/src'
MESA_BLD = WORKSPACE / 'out/zorn/turnip-upstream/build'
SCOPED_V1 = os.environ.get('ZORN_METAL_SCOPED_V1') == '1'
GMEM5_FB = os.environ.get('ZORN_METAL_GMEM5_FB') == '1'
GMEM5_FB_MULTI = os.environ.get('ZORN_METAL_GMEM5_FB_MULTI') == '1'
CA_TRIPLE = os.environ.get('ZORN_METAL_CA_TRIPLE') == '1'
CA_FREE_WAKEUP = os.environ.get('ZORN_METAL_CA_FREE_WAKEUP') == '1'
CA_LOWLAT_OFF = os.environ.get('ZORN_METAL_CA_LOWLAT_OFF') == '1'
TILE64K = os.environ.get('ZORN_METAL_TILE64K') == '1'
TILE64K_FBADAPT = os.environ.get('ZORN_METAL_TILE64K_FBADAPT') == '1'
OUT = Path(os.environ['ZORN_METAL_OUT']) if os.environ.get('ZORN_METAL_OUT') else WORKSPACE / (
    'out/zorn/v421-scoped-gmem5-triple2/native-metal-r3' if (SCOPED_V1 and GMEM5_FB and CA_TRIPLE and CA_FREE_WAKEUP and CA_LOWLAT_OFF)
    else 'out/zorn/v421-scoped-gmem5m-wakeup/native-metal-r3' if (SCOPED_V1 and GMEM5_FB and GMEM5_FB_MULTI and CA_TRIPLE and CA_FREE_WAKEUP)
    else 'out/zorn/v421-scoped-gmem5-tile64k/native-metal-r3' if (SCOPED_V1 and GMEM5_FB and TILE64K_FBADAPT and CA_TRIPLE and CA_FREE_WAKEUP)
    else 'out/zorn/v421-scoped-gmem5-tile64k-pure/native-metal-r3' if (SCOPED_V1 and GMEM5_FB and TILE64K and not TILE64K_FBADAPT and CA_TRIPLE and CA_FREE_WAKEUP)
    else 'out/zorn/v421-scoped-gmem5-wakeup/native-metal-r3' if (SCOPED_V1 and GMEM5_FB and CA_TRIPLE and CA_FREE_WAKEUP)
    else 'out/zorn/v421-scoped-wakeup/native-metal-r3' if (SCOPED_V1 and CA_TRIPLE and CA_FREE_WAKEUP)
    else 'out/zorn/v417-scoped-triple/native-metal-r3' if (SCOPED_V1 and CA_TRIPLE)
    else 'out/zorn/v417-scoped/native-metal-r3' if SCOPED_V1
    else 'out/zorn/v417/native-metal-r3'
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


def checked_replace(text: str, old: str, new: str, label: str = '') -> str:
    count = text.count(old)
    if count != 1:
        raise ValueError(f'Expected 1 occurrence for {label or old[:80]!r}, found {count}')
    return text.replace(old, new, 1)


def find_llvm_tool(name: str) -> str:
    for candidate in (f'/opt/homebrew/opt/llvm/bin/{name}', shutil.which(name) or ''):
        if candidate and Path(candidate).is_file():
            return candidate
    raise FileNotFoundError(f'Missing required LLVM tool: {name}')


def stage_and_patch_source() -> Path:
    src = OUT / 'src'
    if src.exists():
        shutil.rmtree(src)
    shutil.copytree(NATIVE_METAL_DRV, src, ignore=shutil.ignore_patterns('.git', 'target'))

    # 1. backend-xnu-adreno/src/abi.rs: add ABI v1 constants and 416 B legacy submit struct.
    abi_rs = src / 'rust/backend-xnu-adreno/src/abi.rs'
    text = abi_rs.read_text()
    text = checked_replace(
        text,
        'pub const NATIVE_ADRENO_ABI_VERSION: u32 = 2;\n'
        'pub const NATIVE_ADRENO_ABI_MAX_BUFFERS: usize = 128;',
        'pub const NATIVE_ADRENO_ABI_VERSION: u32 = 2;\n'
        'pub const NATIVE_ADRENO_ABI_VERSION_V1: u32 = 1;\n'
        'pub const NATIVE_ADRENO_ABI_MAX_BUFFERS: usize = 128;\n'
        'pub const NATIVE_ADRENO_ABI_V1_MAX_BUFFERS: usize = 16;',
        'abi.rs version constants',
    )
    text = checked_replace(
        text,
        '    pub const SET_PRIORITY: u32 = 17;',
        '    pub const SET_PRIORITY: u32 = 17;\n'
        '    pub const SUBMIT_BATCH_V1: u32 = 17;',
        'abi.rs SUBMIT_BATCH_V1',
    )
    text = checked_replace(
        text,
        'pub mod params_flags {\n'
        '    pub const HOST_IMPORT: u32 = 1;\n'
        '    pub const OWNED_COHERENT: u32 = 2;',
        'pub mod params_flags {\n'
        '    pub const HOST_IMPORT: u32 = 1;\n'
        '    pub const OWNED_COHERENT: u32 = 2;\n'
        '    pub const V1_SUBMIT_BATCH: u32 = 2;',
        'abi.rs V1_SUBMIT_BATCH',
    )
    text = checked_replace(
        text,
        'impl Default for NativeAdrenoAbiSubmit {',
        '#[repr(C)]\n'
        '#[derive(Debug, Clone, Copy, PartialEq, Eq)]\n'
        'pub struct NativeAdrenoAbiSubmitV1 {\n'
        '    pub buffer_count: u32,\n'
        '    pub reserved: u32,\n'
        '    pub queue: u64,\n'
        '    pub wait_fence: u64,\n'
        '    pub wait_timeout_ns: u64,\n'
        '    pub buffers: [NativeAdrenoAbiSubmitBuffer; NATIVE_ADRENO_ABI_V1_MAX_BUFFERS],\n'
        '}\n\n'
        'impl Default for NativeAdrenoAbiSubmitV1 {\n'
        '    fn default() -> Self {\n'
        '        Self {\n'
        '            buffer_count: 0,\n'
        '            reserved: 0,\n'
        '            queue: 0,\n'
        '            wait_fence: 0,\n'
        '            wait_timeout_ns: 0,\n'
        '            buffers: [NativeAdrenoAbiSubmitBuffer::default(); NATIVE_ADRENO_ABI_V1_MAX_BUFFERS],\n'
        '        }\n'
        '    }\n'
        '}\n\n'
        'const _: () = {\n'
        '    assert!(size_of::<NativeAdrenoAbiSubmitV1>() == 416);\n'
        '};\n'
        'unsafe impl AbiWirePod for NativeAdrenoAbiSubmitV1 {}\n\n'
        'impl Default for NativeAdrenoAbiSubmit {',
        'abi.rs NativeAdrenoAbiSubmitV1',
    )
    abi_rs.write_text(text)

    # 2. backend-xnu-adreno/src/transport.rs: enable iOS + direct ZornGen7AppIoService26 transport.
    tr_rs = src / 'rust/backend-xnu-adreno/src/transport.rs'
    text = tr_rs.read_text()
    text = checked_replace(
        text,
        '#[cfg(target_os = "macos")]\npub mod iokit {',
        '#[cfg(any(target_os = "macos", target_os = "ios"))]\npub mod iokit {',
        'transport.rs cfg ios',
    )
    text = checked_replace(
        text,
        '    const KERN_SUCCESS: KernReturn = 0;\n'
        '    const K_IO_MAP_ANYWHERE: u32 = 1;',
        '    const KERN_SUCCESS: KernReturn = 0;\n'
        '    const K_IO_MAP_ANYWHERE: u32 = 1;\n'
        '    const K_IO_MAP_WRITE_COMBINE_CACHE: u32 = 0x400;',
        'transport.rs WC flag',
    )
    text = checked_replace(
        text,
        '    enum TransportChannel {\n'
        '        Tunnel { selector: u32 },\n'
        '        Mailbox { base: *mut u32, seq: u32, poisoned: bool },\n'
        '    }',
        '    enum TransportChannel {\n'
        '        Direct,\n'
        '        Tunnel { selector: u32 },\n'
        '        Mailbox { base: *mut u32, seq: u32, poisoned: bool },\n'
        '    }',
        'transport.rs Direct channel',
    )
    text = checked_replace(
        text,
        '    pub fn call_tunnel_raw(\n'
        '        connect: IoConnect,\n'
        '        selector: u32,\n'
        '        abi_method: u32,\n'
        '        input: &[u8],\n'
        '        output: &mut [u8],\n'
        '    ) -> Result<usize, XnuAdrenoError> {\n'
        '        let total_len = 8 + input.len();\n'
        '        let mut stack_buf = [0u8; 4096];\n'
        '        let mut heap_buf: Vec<u8>;\n'
        '        let send_slice: &[u8] = if total_len <= stack_buf.len() {\n'
        '            stack_buf[0..4].copy_from_slice(&NATIVE_ADRENO_TUNNEL_MAGIC.to_le_bytes());\n'
        '            stack_buf[4..8].copy_from_slice(&abi_method.to_le_bytes());\n'
        '            if !input.is_empty() {\n'
        '                stack_buf[8..total_len].copy_from_slice(input);\n'
        '            }\n'
        '            &stack_buf[..total_len]\n'
        '        } else {\n'
        '            heap_buf = Vec::with_capacity(total_len);\n'
        '            heap_buf.extend_from_slice(&NATIVE_ADRENO_TUNNEL_MAGIC.to_le_bytes());\n'
        '            heap_buf.extend_from_slice(&abi_method.to_le_bytes());\n'
        '            heap_buf.extend_from_slice(input);\n'
        '            &heap_buf\n'
        '        };\n'
        '        let mut out_len = output.len();\n'
        '        let (out_ptr, out_len_ptr) = if out_len == 0 {\n'
        '            (core::ptr::null_mut(), core::ptr::null_mut())\n'
        '        } else {\n'
        '            (output.as_mut_ptr(), &mut out_len as *mut usize)\n'
        '        };\n'
        '        let kr: IoReturn = unsafe {\n'
        '            IOConnectCallStructMethod(\n'
        '                connect,\n'
        '                selector,\n'
        '                send_slice.as_ptr(),\n'
        '                send_slice.len(),\n'
        '                out_ptr,\n'
        '                out_len_ptr,\n'
        '            )\n'
        '        };',
        '    pub const DIRECT_WAIT_FENCE_SENTINEL: u32 = u32::MAX;\n\n'
        '    pub fn call_tunnel_raw(\n'
        '        connect: IoConnect,\n'
        '        selector: u32,\n'
        '        abi_method: u32,\n'
        '        input: &[u8],\n'
        '        output: &mut [u8],\n'
        '    ) -> Result<usize, XnuAdrenoError> {\n'
        '        let mut out_len = output.len();\n'
        '        let (out_ptr, out_len_ptr) = if out_len == 0 {\n'
        '            (core::ptr::null_mut(), core::ptr::null_mut())\n'
        '        } else {\n'
        '            (output.as_mut_ptr(), &mut out_len as *mut usize)\n'
        '        };\n'
        '        let kr: IoReturn = if selector == DIRECT_WAIT_FENCE_SENTINEL {\n'
        '            let (in_ptr, in_len) = if input.is_empty() {\n'
        '                (core::ptr::null(), 0)\n'
        '            } else {\n'
        '                (input.as_ptr(), input.len())\n'
        '            };\n'
        '            unsafe {\n'
        '                IOConnectCallStructMethod(\n'
        '                    connect,\n'
        '                    abi_method,\n'
        '                    in_ptr,\n'
        '                    in_len,\n'
        '                    out_ptr,\n'
        '                    out_len_ptr,\n'
        '                )\n'
        '            }\n'
        '        } else {\n'
        '            let total_len = 8 + input.len();\n'
        '            let mut stack_buf = [0u8; 4096];\n'
        '            let mut heap_buf: Vec<u8>;\n'
        '            let send_slice: &[u8] = if total_len <= stack_buf.len() {\n'
        '                stack_buf[0..4].copy_from_slice(&NATIVE_ADRENO_TUNNEL_MAGIC.to_le_bytes());\n'
        '                stack_buf[4..8].copy_from_slice(&abi_method.to_le_bytes());\n'
        '                if !input.is_empty() {\n'
        '                    stack_buf[8..total_len].copy_from_slice(input);\n'
        '                }\n'
        '                &stack_buf[..total_len]\n'
        '            } else {\n'
        '                heap_buf = Vec::with_capacity(total_len);\n'
        '                heap_buf.extend_from_slice(&NATIVE_ADRENO_TUNNEL_MAGIC.to_le_bytes());\n'
        '                heap_buf.extend_from_slice(&abi_method.to_le_bytes());\n'
        '                heap_buf.extend_from_slice(input);\n'
        '                &heap_buf\n'
        '            };\n'
        '            unsafe {\n'
        '                IOConnectCallStructMethod(\n'
        '                    connect,\n'
        '                    selector,\n'
        '                    send_slice.as_ptr(),\n'
        '                    send_slice.len(),\n'
        '                    out_ptr,\n'
        '                    out_len_ptr,\n'
        '                )\n'
        '            }\n'
        '        };',
        'transport.rs call_tunnel_raw direct support',
    )
    text = checked_replace(
        text,
        '    pub fn wait_fence_tunnel_raw(\n'
        '        connect: IoConnect,\n'
        '        selector: u32,\n'
        '        fence_value: u64,\n'
        '        timeout_ns: u64,\n'
        '    ) -> Result<(), XnuAdrenoError> {\n'
        '        let req = NativeAdrenoAbiWaitFence {\n'
        '            fence: fence_value,\n'
        '            timeout_ns,\n'
        '        };\n'
        '        let req_bytes = as_bytes(&req);\n'
        '        let mut buf = [0u8; 8 + core::mem::size_of::<NativeAdrenoAbiWaitFence>()];\n'
        '        buf[0..4].copy_from_slice(&NATIVE_ADRENO_TUNNEL_MAGIC.to_le_bytes());\n'
        '        buf[4..8].copy_from_slice(&method::WAIT_FENCE.to_le_bytes());\n'
        '        buf[8..8 + req_bytes.len()].copy_from_slice(req_bytes);\n'
        '        let kr: IoReturn = unsafe {\n'
        '            IOConnectCallStructMethod(\n'
        '                connect,\n'
        '                selector,\n'
        '                buf.as_ptr(),\n'
        '                buf.len(),\n'
        '                core::ptr::null_mut(),\n'
        '                core::ptr::null_mut(),\n'
        '            )\n'
        '        };',
        '    pub fn wait_fence_tunnel_raw(\n'
        '        connect: IoConnect,\n'
        '        selector: u32,\n'
        '        fence_value: u64,\n'
        '        timeout_ns: u64,\n'
        '    ) -> Result<(), XnuAdrenoError> {\n'
        '        let req = NativeAdrenoAbiWaitFence {\n'
        '            fence: fence_value,\n'
        '            timeout_ns,\n'
        '        };\n'
        '        let req_bytes = as_bytes(&req);\n'
        '        let kr: IoReturn = if selector == DIRECT_WAIT_FENCE_SENTINEL {\n'
        '            unsafe {\n'
        '                IOConnectCallStructMethod(\n'
        '                    connect,\n'
        '                    method::WAIT_FENCE,\n'
        '                    req_bytes.as_ptr(),\n'
        '                    req_bytes.len(),\n'
        '                    core::ptr::null_mut(),\n'
        '                    core::ptr::null_mut(),\n'
        '                )\n'
        '            }\n'
        '        } else {\n'
        '            let mut buf = [0u8; 8 + core::mem::size_of::<NativeAdrenoAbiWaitFence>()];\n'
        '            buf[0..4].copy_from_slice(&NATIVE_ADRENO_TUNNEL_MAGIC.to_le_bytes());\n'
        '            buf[4..8].copy_from_slice(&method::WAIT_FENCE.to_le_bytes());\n'
        '            buf[8..8 + req_bytes.len()].copy_from_slice(req_bytes);\n'
        '            unsafe {\n'
        '                IOConnectCallStructMethod(\n'
        '                    connect,\n'
        '                    selector,\n'
        '                    buf.as_ptr(),\n'
        '                    buf.len(),\n'
        '                    core::ptr::null_mut(),\n'
        '                    core::ptr::null_mut(),\n'
        '                )\n'
        '            }\n'
        '        };',
        'transport.rs wait_fence_tunnel_raw direct support',
    )
    text = checked_replace(
        text,
        '            if kr != KERN_SUCCESS || connect == 0 {\n'
        '                return Err(XnuAdrenoError::IoKitError { method: 0, status: kr });\n'
        '            }\n\n'
        '            let mut probe_hdr = [0u8; 8];',
        '            if kr != KERN_SUCCESS || connect == 0 {\n'
        '                return Err(XnuAdrenoError::IoKitError { method: 0, status: kr });\n'
        '            }\n\n'
        '            // ZornGen7AppIoService26 (iOS 26 K80) dispatches NativeAdrenoABI methods directly\n'
        '            // by selector without the AGXAccelerator NTNL tunnel header.\n'
        '            {\n'
        '                let mut params = NativeAdrenoAbiParams::default();\n'
        '                let mut out_len = core::mem::size_of::<NativeAdrenoAbiParams>();\n'
        '                let qkr = unsafe {\n'
        '                    IOConnectCallStructMethod(\n'
        '                        connect,\n'
        '                        method::QUERY,\n'
        '                        core::ptr::null(),\n'
        '                        0,\n'
        '                        (&mut params as *mut NativeAdrenoAbiParams).cast::<u8>(),\n'
        '                        &mut out_len as *mut usize,\n'
        '                    )\n'
        '                };\n'
        '                if qkr == KERN_SUCCESS\n'
        '                    && out_len == core::mem::size_of::<NativeAdrenoAbiParams>()\n'
        '                    && (params.abi_version == 1 || params.abi_version == 2)\n'
        '                {\n'
        '                    return Ok(Self {\n'
        '                        connect,\n'
        '                        channel: TransportChannel::Direct,\n'
        '                    });\n'
        '                }\n'
        '            }\n\n'
        '            let mut probe_hdr = [0u8; 8];',
        'transport.rs Direct probe',
    )
    text = checked_replace(
        text,
        '        pub const fn wait_fence_handle(&self) -> Option<(IoConnect, u32)> {\n'
        '            match self.channel {\n'
        '                TransportChannel::Tunnel { selector } => Some((self.connect, selector)),\n'
        '                TransportChannel::Mailbox { .. } => None,\n'
        '            }\n'
        '        }',
        '        pub const fn wait_fence_handle(&self) -> Option<(IoConnect, u32)> {\n'
        '            match self.channel {\n'
        '                TransportChannel::Direct => Some((self.connect, DIRECT_WAIT_FENCE_SENTINEL)),\n'
        '                TransportChannel::Tunnel { selector } => Some((self.connect, selector)),\n'
        '                TransportChannel::Mailbox { .. } => None,\n'
        '            }\n'
        '        }',
        'transport.rs wait_fence_handle direct',
    )
    text = checked_replace(
        text,
        '            match &mut self.channel {\n'
        '                TransportChannel::Mailbox { base, seq, poisoned } => {\n'
        '                    Self::call_mailbox(*base, seq, poisoned, abi_method, input, output)\n'
        '                }',
        '            match &mut self.channel {\n'
        '                TransportChannel::Direct => {\n'
        '                    let (in_ptr, in_len) = if input.is_empty() {\n'
        '                        (core::ptr::null(), 0)\n'
        '                    } else {\n'
        '                        (input.as_ptr(), input.len())\n'
        '                    };\n'
        '                    let mut out_len = output.len();\n'
        '                    let (out_ptr, out_len_ptr) = if out_len == 0 {\n'
        '                        (core::ptr::null_mut(), core::ptr::null_mut())\n'
        '                    } else {\n'
        '                        (output.as_mut_ptr(), &mut out_len as *mut usize)\n'
        '                    };\n'
        '                    let kr: IoReturn = unsafe {\n'
        '                        IOConnectCallStructMethod(\n'
        '                            self.connect,\n'
        '                            abi_method,\n'
        '                            in_ptr,\n'
        '                            in_len,\n'
        '                            out_ptr,\n'
        '                            out_len_ptr,\n'
        '                        )\n'
        '                    };\n'
        '                    if kr != KERN_SUCCESS {\n'
        '                        return Err(XnuAdrenoError::IoKitError {\n'
        '                            method: abi_method,\n'
        '                            status: kr,\n'
        '                        });\n'
        '                    }\n'
        '                    Ok(out_len)\n'
        '                }\n'
        '                TransportChannel::Mailbox { base, seq, poisoned } => {\n'
        '                    Self::call_mailbox(*base, seq, poisoned, abi_method, input, output)\n'
        '                }',
        'transport.rs Direct call_tunnel',
    )
    text = checked_replace(
        text,
        '        fn map_cpu_view(&mut self, token: u32) -> Result<(*mut u8, usize), XnuAdrenoError> {\n'
        '            let mut addr: MachVmAddress = 0;\n'
        '            let mut size: MachVmSize = 0;\n'
        '            let kr = unsafe {\n'
        '                IOConnectMapMemory64(\n'
        '                    self.connect,\n'
        '                    token,\n'
        '                    mach_task_self(),\n'
        '                    &mut addr,\n'
        '                    &mut size,\n'
        '                    K_IO_MAP_ANYWHERE,\n'
        '                )\n'
        '            };',
        '        fn map_cpu_view(&mut self, token: u32) -> Result<(*mut u8, usize), XnuAdrenoError> {\n'
        '            let mut addr: MachVmAddress = 0;\n'
        '            let mut size: MachVmSize = 0;\n'
        '            let map_opts = match self.channel {\n'
        '                TransportChannel::Direct => K_IO_MAP_ANYWHERE,\n'
        '                _ => K_IO_MAP_ANYWHERE,\n'
        '            };\n'
        '            let kr = unsafe {\n'
        '                IOConnectMapMemory64(\n'
        '                    self.connect,\n'
        '                    token,\n'
        '                    mach_task_self(),\n'
        '                    &mut addr,\n'
        '                    &mut size,\n'
        '                    map_opts,\n'
        '                )\n'
        '            };',
        'transport.rs map_cpu_view WC',
    )
    tr_rs.write_text(text)

    # 3. backend-xnu-adreno/src/lib.rs: iOS cfg + ABI v1 support + backboardd compositor detection.
    backend_rs = src / 'rust/backend-xnu-adreno/src/lib.rs'
    text = backend_rs.read_text()
    text = text.replace('target_os = "macos"', 'any(target_os = "macos", target_os = "ios")')
    text = checked_replace(
        text,
        '    NativeAdrenoAbiPriority,\n'
        '    NativeAdrenoAbiQueue, NativeAdrenoAbiQueueReply, NativeAdrenoAbiStatus, NativeAdrenoAbiSubmit,',
        '    NativeAdrenoAbiPriority,\n'
        '    NativeAdrenoAbiQueue, NativeAdrenoAbiQueueReply, NativeAdrenoAbiStatus, NativeAdrenoAbiSubmit,\n'
        '    NativeAdrenoAbiSubmitV1,',
        'backend lib.rs import NativeAdrenoAbiSubmitV1',
    )
    text = checked_replace(
        text,
        '    NATIVE_ADRENO_ABI_VERSION, NATIVE_ADRENO_HANDOFF_BASE, NATIVE_ADRENO_SUBMIT_SCOPED_IMPORTS,',
        '    NATIVE_ADRENO_ABI_VERSION, NATIVE_ADRENO_ABI_VERSION_V1, NATIVE_ADRENO_ABI_V1_MAX_BUFFERS,\n'
        '    NATIVE_ADRENO_HANDOFF_BASE, NATIVE_ADRENO_SUBMIT_SCOPED_IMPORTS,',
        'backend lib.rs import V1 constants',
    )
    text = checked_replace(
        text,
        '        core::ffi::CStr::from_ptr(p).to_bytes() == b"WindowServer"',
        '        let name = core::ffi::CStr::from_ptr(p).to_bytes();\n'
        '        name == b"WindowServer" || name == b"backboardd"',
        'backend lib.rs backboardd compositor',
    )
    text = checked_replace(
        text,
        '    scoped_submit_supported: bool,\n'
        '    status_page: Option<SharedStatusPagePtr>,',
        '    is_abi_v1: bool,\n'
        '    v1_submit_batch: bool,\n'
        '    scoped_submit_supported: bool,\n'
        '    status_page: Option<SharedStatusPagePtr>,',
        'backend lib.rs struct fields',
    )
    text = checked_replace(
        text,
        '        if params.abi_version != NATIVE_ADRENO_ABI_VERSION {\n'
        '            return Err(XnuAdrenoError::AbiMismatch("expected NativeAdrenoAbiVersion == 2"));\n'
        '        }',
        '        let is_abi_v1 = params.abi_version == NATIVE_ADRENO_ABI_VERSION_V1;\n'
        '        if !is_abi_v1 && params.abi_version != NATIVE_ADRENO_ABI_VERSION {\n'
        '            return Err(XnuAdrenoError::AbiMismatch("expected NativeAdrenoAbiVersion == 1 or 2"));\n'
        '        }\n'
        '        let v1_submit_batch = is_abi_v1 && (params.flags & params_flags::V1_SUBMIT_BATCH) != 0;',
        'backend lib.rs accept abi v1',
    )
    text = checked_replace(
        text,
        '        let status_page = if (params.flags & params_flags::STATUS_PAGE) != 0 {',
        '        let status_page = if !is_abi_v1 && (params.flags & params_flags::STATUS_PAGE) != 0 {',
        'backend lib.rs status_page guard v1',
    )
    text = checked_replace(
        text,
        '        let manifest_submit_supported = (params.flags & params_flags::SUBMIT_MANIFEST) != 0;',
        '        let manifest_submit_supported = !is_abi_v1 && (params.flags & params_flags::SUBMIT_MANIFEST) != 0;',
        'backend lib.rs manifest_submit guard v1',
    )
    text = checked_replace(
        text,
        '            manifest_flex_supported: true,\n'
        '            manifest_seq: 0,\n'
        '            scoped_submit_supported: true,',
        '            manifest_flex_supported: !is_abi_v1,\n'
        '            manifest_seq: 0,\n'
        '            is_abi_v1,\n'
        '            v1_submit_batch,\n'
        '            scoped_submit_supported: !is_abi_v1,',
        'backend lib.rs init v1 flags',
    )
    text = checked_replace(
        text,
        '            submit_used_spans: Vec::new(),\n'
        '            submit_ib2_place_map: metal_plan::FxHashMap::default(),\n        })',
        '            submit_used_spans: Vec::new(),\n'
        '            submit_ib2_place_map: metal_plan::FxHashMap::default(),\n'
        '            status_supported,\n        })',
        'backend lib.rs init status_supported',
    )
    text = checked_replace(
        text,
        '    submit_used_spans: Vec<(usize, usize)>,\n'
        '    submit_ib2_place_map: metal_plan::FxHashMap<(u32, u32), usize>,\n}',
        '    submit_used_spans: Vec<(usize, usize)>,\n'
        '    submit_ib2_place_map: metal_plan::FxHashMap<(u32, u32), usize>,\n'
        '    status_supported: bool,\n}',
        'backend lib.rs status_supported field',
    )
    text = checked_replace(
        text,
        '            let close_q = NativeAdrenoAbiQueue { queue: q_rep.queue };\n'
        '            let _ = transport.call_tunnel(method::CLOSE_QUEUE, as_bytes(&close_q), &mut []);\n'
        '            return Err(e);\n'
        '        }',
        '            let close_q = NativeAdrenoAbiQueue { queue: q_rep.queue };\n'
        '            let _ = transport.call_tunnel(method::CLOSE_QUEUE, as_bytes(&close_q), &mut []);\n'
        '            return Err(e);\n'
        '        }',
        'dummy_noop',
    ) if False else checked_replace(
        text,
        '        let mut st = NativeAdrenoAbiStatus::default();\n'
        '        if let Err(e) = transport.call_tunnel(method::GET_STATUS, &[], as_bytes_mut(&mut st)) {\n'
        '            if let Some(sp) = status_page {\n'
        '                transport.unmap_status_page(sp.0);\n'
        '            }\n'
        '            let close_q = NativeAdrenoAbiQueue { queue: q_rep.queue };\n'
        '            let _ = transport.call_tunnel(method::CLOSE_QUEUE, as_bytes(&close_q), &mut []);\n'
        '            return Err(e);\n'
        '        }',
        '        let mut st = NativeAdrenoAbiStatus::default();\n'
        '        let mut status_supported = true;\n'
        '        if let Err(e) = transport.call_tunnel(method::GET_STATUS, &[], as_bytes_mut(&mut st)) {\n'
        '            const K_IORETURN_UNSUPPORTED: i32 = -536_870_201;\n'
        '            if is_abi_v1\n'
        '                && matches!(e, XnuAdrenoError::IoKitError { method: method::GET_STATUS, status: K_IORETURN_UNSUPPORTED })\n'
        '            {\n'
        '                status_supported = false;\n'
        '                st = NativeAdrenoAbiStatus::default();\n'
        '            } else {\n'
        '                if let Some(sp) = status_page {\n'
        '                    transport.unmap_status_page(sp.0);\n'
        '                }\n'
        '                let close_q = NativeAdrenoAbiQueue { queue: q_rep.queue };\n'
        '                let _ = transport.call_tunnel(method::CLOSE_QUEUE, as_bytes(&close_q), &mut []);\n'
        '                return Err(e);\n'
        '            }\n'
        '        }',
        'backend lib.rs GET_STATUS unsupported fallback in new()',
    )
    text = checked_replace(
        text,
        '        let mut st = NativeAdrenoAbiStatus::default();\n'
        '        self.transport\n'
        '            .call_tunnel(method::GET_STATUS, &[], as_bytes_mut(&mut st))?;',
        '        if !self.status_supported {\n'
        '            return Ok(NativeAdrenoAbiStatus {\n'
        '                faults: self.last_faults,\n'
        '                suspends: self.last_suspends,\n'
        '            });\n'
        '        }\n'
        '        let mut st = NativeAdrenoAbiStatus::default();\n'
        '        self.transport\n'
        '            .call_tunnel(method::GET_STATUS, &[], as_bytes_mut(&mut st))?;',
        'backend lib.rs poll_status 0-trap when status_supported=false',
    )
    text = checked_replace(
        text,
        '    pub fn owned_is_coherent(&self) -> bool {\n'
        '        (self.params.flags & params_flags::OWNED_COHERENT) != 0\n'
        '    }',
        '    pub fn owned_is_coherent(&self) -> bool {\n'
        '        self.is_abi_v1 || (self.params.flags & params_flags::OWNED_COHERENT) != 0\n'
        '    }',
        'backend lib.rs owned_is_coherent guard v1',
    )
    text = checked_replace(
        text,
        '    pub fn import_uncached_probe_supported(&self) -> bool {\n'
        '        (self.params.flags & params_flags::IMPORT_UNCACHED_PROBE) != 0\n'
        '            && Self::skip_wc_import_maint_enabled()\n'
        '    }',
        '    pub fn import_uncached_probe_supported(&self) -> bool {\n'
        '        !self.is_abi_v1\n'
        '            && (self.params.flags & params_flags::IMPORT_UNCACHED_PROBE) != 0\n'
        '            && Self::skip_wc_import_maint_enabled()\n'
        '    }',
        'backend lib.rs import_uncached_probe guard v1',
    )
    text = checked_replace(
        text,
        '    pub fn has_memory_pressure(&mut self) -> Result<bool, XnuAdrenoError> {\n'
        '        let mut p = NativeAdrenoAbiParams::default();',
        '    pub fn has_memory_pressure(&mut self) -> Result<bool, XnuAdrenoError> {\n'
        '        if self.is_abi_v1 {\n'
        '            return Ok(false);\n'
        '        }\n'
        '        let mut p = NativeAdrenoAbiParams::default();',
        'backend lib.rs has_memory_pressure guard v1',
    )
    text = checked_replace(
        text,
        '    pub fn set_priority(&mut self, foreground: u32, background: u32) -> Result<(), XnuAdrenoError> {\n'
        '        let req = NativeAdrenoAbiPriority {',
        '    pub fn set_priority(&mut self, foreground: u32, background: u32) -> Result<(), XnuAdrenoError> {\n'
        '        if self.is_abi_v1 {\n'
        '            let _ = (foreground, background);\n'
        '            return Ok(());\n'
        '        }\n'
        '        let req = NativeAdrenoAbiPriority {',
        'backend lib.rs set_priority guard v1',
    )
    text = checked_replace(
        text,
        '        } else {\n'
        '            self.transport\n'
        '                .call_tunnel(method::SUBMIT, as_bytes(&sub), as_bytes_mut(&mut rep))\n'
        '        };',
        '        } else if self.is_abi_v1 {\n'
        '            if self.v1_submit_batch {\n'
        '                self.transport.call_tunnel(\n'
        '                    method::SUBMIT_BATCH_V1,\n'
        '                    as_bytes(&sub),\n'
        '                    as_bytes_mut(&mut rep),\n'
        '                )\n'
        '            } else if (sub.buffer_count as usize) <= NATIVE_ADRENO_ABI_V1_MAX_BUFFERS {\n'
        '                let mut leg = NativeAdrenoAbiSubmitV1 {\n'
        '                    buffer_count: sub.buffer_count,\n'
        '                    reserved: sub.reserved,\n'
        '                    queue: sub.queue,\n'
        '                    wait_fence: sub.wait_fence,\n'
        '                    wait_timeout_ns: sub.wait_timeout_ns,\n'
        '                    ..NativeAdrenoAbiSubmitV1::default()\n'
        '                };\n'
        '                let n_ib = sub.buffer_count as usize;\n'
        '                leg.buffers[..n_ib].copy_from_slice(&sub.buffers[..n_ib]);\n'
        '                self.transport\n'
        '                    .call_tunnel(method::SUBMIT, as_bytes(&leg), as_bytes_mut(&mut rep))\n'
        '            } else {\n'
        '                Err(XnuAdrenoError::InvalidArgument(\n'
        '                    "ABI v1 without SubmitBatch exceeds 16 IBs",\n'
        '                ))\n'
        '            }\n'
        '        } else {\n'
        '            self.transport\n'
        '                .call_tunnel(method::SUBMIT, as_bytes(&sub), as_bytes_mut(&mut rep))\n'
        '        };',
        'backend lib.rs ABI v1 SubmitBatch dispatch',
    )
    # Unlocked Phase-2 submit ABI v1 support (PreparedKernelSubmit + execute_prepared_submit_tunnel_raw)
    text = checked_replace(
        text,
        'pub struct PreparedKernelSubmit {\n'
        '    sub: NativeAdrenoAbiSubmit,',
        'pub struct PreparedKernelSubmit {\n'
        '    sub: NativeAdrenoAbiSubmit,\n'
        '    is_abi_v1: bool,\n'
        '    v1_submit_batch: bool,',
        'backend lib.rs PreparedKernelSubmit v1 fields',
    )
    text = checked_replace(
        text,
        '        Ok(PreparedKernelSubmit {\n'
        '            sub,',
        '        Ok(PreparedKernelSubmit {\n'
        '            sub,\n'
        '            is_abi_v1: self.is_abi_v1,\n'
        '            v1_submit_batch: self.v1_submit_batch,',
        'backend lib.rs init PreparedKernelSubmit v1 fields',
    )
    text = checked_replace(
        text,
        '    let res = transport::iokit::call_tunnel_raw(\n'
        '        connect,\n'
        '        selector,\n'
        '        method::SUBMIT,\n'
        '        as_bytes(&prep.sub),\n'
        '        as_bytes_mut(&mut rep),\n'
        '    );',
        '    let res = if prep.is_abi_v1 {\n'
        '        if prep.v1_submit_batch {\n'
        '            transport::iokit::call_tunnel_raw(\n'
        '                connect,\n'
        '                selector,\n'
        '                method::SUBMIT_BATCH_V1,\n'
        '                as_bytes(&prep.sub),\n'
        '                as_bytes_mut(&mut rep),\n'
        '            )\n'
        '        } else if (prep.sub.buffer_count as usize) <= NATIVE_ADRENO_ABI_V1_MAX_BUFFERS {\n'
        '            let mut leg = NativeAdrenoAbiSubmitV1 {\n'
        '                buffer_count: prep.sub.buffer_count,\n'
        '                reserved: prep.sub.reserved,\n'
        '                queue: prep.sub.queue,\n'
        '                wait_fence: prep.sub.wait_fence,\n'
        '                wait_timeout_ns: prep.sub.wait_timeout_ns,\n'
        '                ..NativeAdrenoAbiSubmitV1::default()\n'
        '            };\n'
        '            let n_ib = prep.sub.buffer_count as usize;\n'
        '            leg.buffers[..n_ib].copy_from_slice(&prep.sub.buffers[..n_ib]);\n'
        '            transport::iokit::call_tunnel_raw(\n'
        '                connect,\n'
        '                selector,\n'
        '                method::SUBMIT,\n'
        '                as_bytes(&leg),\n'
        '                as_bytes_mut(&mut rep),\n'
        '            )\n'
        '        } else {\n'
        '            Err(XnuAdrenoError::InvalidArgument(\n'
        '                "ABI v1 without SubmitBatch exceeds 16 IBs",\n'
        '            ))\n'
        '        }\n'
        '    } else {\n'
        '        transport::iokit::call_tunnel_raw(\n'
        '            connect,\n'
        '            selector,\n'
        '            method::SUBMIT,\n'
        '            as_bytes(&prep.sub),\n'
        '            as_bytes_mut(&mut rep),\n'
        '        )\n'
        '    };',
        'backend lib.rs unlocked execute_prepared_submit_tunnel_raw v1 dispatch',
    )
    # Zorn ABI v1: owned BOs are CPU write-combining (WC) -> only need dsb sy, never dc cvac;
    # imported IOSurfaces are IO-coherent (zorn_direct_io_coherent == 2) -> zero dc cvac/civac.
    text = text.replace(
        '                if coherent {\n'
        '                    arm64_release_store_barrier();\n'
        '                } else {\n'
        '                    arm64_clean_dcache_range(unsafe { ring_ptr.add(slice_start) }, total_ring_bytes);\n'
        '                    self.cpu_clean_count += 1;\n'
        '                }',
        '                if coherent || self.is_abi_v1 {\n'
        '                    arm64_release_store_barrier();\n'
        '                } else {\n'
        '                    arm64_clean_dcache_range(unsafe { ring_ptr.add(slice_start) }, total_ring_bytes);\n'
        '                    self.cpu_clean_count += 1;\n'
        '                }',
    )
    text = checked_replace(
        text,
        '            if !coherent {\n'
        '                // G2-2: Clean BOTH IB1 prefix AND all appended IB2 blocks!\n'
        '                arm64_clean_dcache_range(ptr, total_bytes);\n'
        '                self.cpu_clean_count += 1;\n'
        '            }',
        '            if !coherent && !self.is_abi_v1 {\n'
        '                // G2-2: Clean BOTH IB1 prefix AND all appended IB2 blocks!\n'
        '                arm64_clean_dcache_range(ptr, total_bytes);\n'
        '                self.cpu_clean_count += 1;\n'
        '            } else if self.is_abi_v1 {\n'
        '                arm64_release_store_barrier();\n'
        '            }',
        'backend lib.rs locked ib upload WC barrier on v1',
    )
    text = checked_replace(
        text,
        '                if !coherent {\n'
        '                    arm64_clean_dcache_range(ptr, total_bytes);\n'
        '                    self.cpu_clean_count += 1;\n'
        '                }\n'
        '                sub.buffers[idx]',
        '                if !coherent && !self.is_abi_v1 {\n'
        '                    arm64_clean_dcache_range(ptr, total_bytes);\n'
        '                    self.cpu_clean_count += 1;\n'
        '                } else if self.is_abi_v1 {\n'
        '                    arm64_release_store_barrier();\n'
        '                }\n'
        '                sub.buffers[idx]',
        'backend lib.rs unlocked ib upload WC barrier on v1',
    )
    text = checked_replace(
        text,
        '                let mut imp_flags = visibility_flags::REQUIRES_CPU_CLEAN_BEFORE_GPU\n'
        '                    | visibility_flags::REQUIRES_CPU_INVALIDATE_AFTER_GPU\n'
        '                    | visibility_flags::EXTERNAL_SHARED;',
        '                let mut imp_flags = if self.is_abi_v1 {\n'
        '                    visibility_flags::EXTERNAL_SHARED\n'
        '                } else {\n'
        '                    visibility_flags::REQUIRES_CPU_CLEAN_BEFORE_GPU\n'
        '                        | visibility_flags::REQUIRES_CPU_INVALIDATE_AFTER_GPU\n'
        '                        | visibility_flags::EXTERNAL_SHARED\n'
        '                };',
        'backend lib.rs imported IO-coherent skip dc cvac on v1',
    )
    text = checked_replace(
        text,
        '                if !coherent {\n'
        '                    flags |= visibility_flags::REQUIRES_CPU_CLEAN_BEFORE_GPU\n'
        '                        | visibility_flags::REQUIRES_CPU_INVALIDATE_AFTER_GPU;\n'
        '                }',
        '                if !coherent && !self.is_abi_v1 {\n'
        '                    flags |= visibility_flags::REQUIRES_CPU_CLEAN_BEFORE_GPU\n'
        '                        | visibility_flags::REQUIRES_CPU_INVALIDATE_AFTER_GPU;\n'
        '                }',
        'backend lib.rs owned WC skip dc cvac on v1',
    )
    text = checked_replace(
        text,
        '                    imp_rep.handle,\n'
        '                    Some(host_addr as *mut u8),\n'
        '                    None,\n'
        '                    true,\n'
        '                    CoherencyMode::HostImportExplicitMaint,\n'
        '                    imp_flags,',
        '                    imp_rep.handle,\n'
        '                    Some(host_addr as *mut u8),\n'
        '                    None,\n'
        '                    true,\n'
        '                    if self.is_abi_v1 { CoherencyMode::OwnedCoherent } else { CoherencyMode::HostImportExplicitMaint },\n'
        '                    imp_flags,',
        'backend lib.rs imported OwnedCoherent on v1',
    )
    if SCOPED_V1:
        # Only negotiate on K80 v1 Method 17. The v2 Method 5 record is
        # larger, and its retry path is not compatible with legacy v1.
        text = text.replace(
            'if use_manifest || self.scoped_submit_supported {',
            'if use_manifest || self.scoped_submit_supported ||\n'
            '                (self.v1_submit_batch && (self.params.flags & (1 << 30)) != 0) {',
        )
        hook = 'if self.v1_submit_batch {'
        scoped_pack = """
                if (self.params.flags & (1 << 30)) != 0 && scoped_imports.is_some() && imports_all_valid {
                    let n = sub.buffer_count as usize;
                    if n <= sub.buffers.len() && resolved_imports.len() <= sub.buffers.len() - n {
                        sub.reserved = NATIVE_ADRENO_SUBMIT_SCOPED_IMPORTS | resolved_imports.len() as u32;
                        for (dst, &(handle, _, write, _)) in sub.buffers[n..].iter_mut().zip(&resolved_imports) {
                            *dst = NativeAdrenoAbiSubmitBuffer {
                                handle, iova: 0, bytes: if write { 3 } else { 1 },
                            };
                        }
                    }
                }"""
        text = checked_replace(text, hook, hook + scoped_pack, 'v1 locked scoped import suffix')
        # Also pack scoped imports into `sub` inside prepare_submit_ib_segments_with_manifest.
        text = checked_replace(
            text,
            '        let manifest_seq = if use_manifest {',
            '        if self.v1_submit_batch && (self.params.flags & (1 << 30)) != 0 && !scoped_imports.is_empty() && imports_all_valid {\n'
            '            let n = sub.buffer_count as usize;\n'
            '            if n <= sub.buffers.len() && resolved_imports.len() <= sub.buffers.len() - n {\n'
            '                sub.reserved = NATIVE_ADRENO_SUBMIT_SCOPED_IMPORTS | resolved_imports.len() as u32;\n'
            '                for (dst, &(handle, _, write, _)) in sub.buffers[n..].iter_mut().zip(&resolved_imports) {\n'
            '                    *dst = NativeAdrenoAbiSubmitBuffer {\n'
            '                        handle, iova: 0, bytes: if write { 3 } else { 1 },\n'
            '                    };\n'
            '                }\n'
            '            }\n'
            '        }\n'
            '        let manifest_seq = if use_manifest {',
            'v1 unlocked scoped import suffix',
        )
    backend_rs.write_text(text)

    # 4. rust/native-metal-v2-ffi/src/lib.rs: enable iOS target_os everywhere macOS was gated.
    ffi_rs = src / 'rust/native-metal-v2-ffi/src/lib.rs'
    text = ffi_rs.read_text()
    text = text.replace('target_os = "macos"', 'any(target_os = "macos", target_os = "ios")')
    text = checked_replace(
        text,
        '        #[cfg(all(any(target_os = "macos", target_os = "ios"), not(test), not(feature = "host-mock")))]\n'
        '        let transport = match backend_xnu_adreno::transport::iokit::IoKitAdrenoTransport::open(\n'
        '            accelerator_port,\n'
        '        ) {\n'
        '            Ok(t) => t,\n'
        '            Err(_) => return NM_V2_ERR_BACKEND,\n'
        '        };\n'
        '        #[cfg(any(not(any(target_os = "macos", target_os = "ios")), test, feature = "host-mock"))]\n'
        '        let transport = {\n'
        '            let _ = accelerator_port;\n'
        '            #[cfg(feature = "host-mock")]\n'
        '            {\n'
        '                let mut tr = backend_xnu_adreno::transport::MockXnuTransport::default();\n'
        '                tr.enforce_import_alias_class = true;\n'
        '                tr\n'
        '            }\n'
        '            #[cfg(not(feature = "host-mock"))]\n'
        '            {\n'
        '                backend_xnu_adreno::transport::MockXnuTransport::default()\n'
        '            }\n'
        '        };\n'
        '\n'
        '        let backend = match XnuAdrenoBackend::new(transport, 1) {\n'
        '            Ok(b) => b,\n'
        '            Err(_) => return NM_V2_ERR_BACKEND,\n'
        '        };',
        '        #[cfg(all(any(target_os = "macos", target_os = "ios"), not(test), not(feature = "host-mock")))]\n'
        '        let transport = match backend_xnu_adreno::transport::iokit::IoKitAdrenoTransport::open(\n'
        '            accelerator_port,\n'
        '        ) {\n'
        '            Ok(t) => t,\n'
        '            Err(err) => {\n'
        '                let _ = std::io::Write::write_all(&mut std::io::stderr(), format!("K80NM ffi_create_err: transport={:?}\\n", err).as_bytes());\n'
        '                return NM_V2_ERR_BACKEND;\n'
        '            }\n'
        '        };\n'
        '        #[cfg(any(not(any(target_os = "macos", target_os = "ios")), test, feature = "host-mock"))]\n'
        '        let transport = {\n'
        '            let _ = accelerator_port;\n'
        '            #[cfg(feature = "host-mock")]\n'
        '            {\n'
        '                let mut tr = backend_xnu_adreno::transport::MockXnuTransport::default();\n'
        '                tr.enforce_import_alias_class = true;\n'
        '                tr\n'
        '            }\n'
        '            #[cfg(not(feature = "host-mock"))]\n'
        '            {\n'
        '                backend_xnu_adreno::transport::MockXnuTransport::default()\n'
        '            }\n'
        '        };\n'
        '\n'
        '        let backend = match XnuAdrenoBackend::new(transport, 1) {\n'
        '            Ok(b) => b,\n'
        '            Err(err) => {\n'
        '                let _ = std::io::Write::write_all(&mut std::io::stderr(), format!("K80NM ffi_create_err: backend={:?}\\n", err).as_bytes());\n'
        '                return NM_V2_ERR_BACKEND;\n'
        '            }\n'
        '        };',
        'ffi lib.rs nm_v2_device_create logging',
    )
    text = checked_replace(
        text,
        '        g.telemetry.submit_count = g.telemetry.submit_count.saturating_add(1);\n'
        '        d.submit_seq_atomic.store(g.telemetry.submit_count, Ordering::Relaxed);\n'
        '        g.telemetry.last_submit_ns = g.start_time.elapsed().as_nanos() as u64;\n'
        '        lrz_commit_pin.disarm_locked(&mut g);\n'
        '        vsc_commit_pin.disarm_locked(&mut g);\n'
        '        let prof_submit_id = g.telemetry.submit_count;',
        '        g.telemetry.submit_count = g.telemetry.submit_count.saturating_add(1);\n'
        '        d.submit_seq_atomic.store(g.telemetry.submit_count, Ordering::Relaxed);\n'
        '        g.telemetry.last_submit_ns = g.start_time.elapsed().as_nanos() as u64;\n'
        '        lrz_commit_pin.disarm_locked(&mut g);\n'
        '        vsc_commit_pin.disarm_locked(&mut g);\n'
        '        let prof_submit_id = g.telemetry.submit_count;\n'
        '        if prof_submit_id == 1 || prof_submit_id == 10 || (prof_submit_id % 60) == 0 {\n'
        '            let _ = std::io::Write::write_all(\n'
        '                &mut std::io::stderr(),\n'
        '                format!(\n'
        '                    "K80NM perf sub={} gmem={} fused={} sysmem={} ubwc_p={} tex={}/{}/{} clean={}/{}MB ring={}/{} cmds={} vsc_mb={}\\n",\n'
        '                    prof_submit_id,\n'
        '                    g.telemetry.gmem_pass_count,\n'
        '                    g.telemetry.gmem_fused_pass_count,\n'
        '                    g.telemetry.sysmem_pass_count,\n'
        '                    g.telemetry.ubwc_pass_count,\n'
        '                    g.telemetry.ubwc_alloc_count,\n'
        '                    g.telemetry.tiled_alloc_count,\n'
        '                    g.telemetry.linear_alloc_count,\n'
        '                    g.telemetry.cache_clean_calls,\n'
        '                    g.telemetry.cache_clean_bytes / (1024 * 1024),\n'
        '                    g.backend.pm4_ring_hits,\n'
        '                    g.backend.pm4_ring_fallbacks,\n'
        '                    prof_cmd_cnt,\n'
        '                    g.vsc_bo.map_or(0, |v| v.3 / (1024 * 1024)),\n'
        '                ).as_bytes(),\n'
        '            );\n'
        '        }',
        'ffi K80NM perf telemetry',
    )
    text = checked_replace(
        text,
        '                } else {\n'
        '                    prof_on && has_work && sub_idx >= 30 && (sub_idx % 40) == 0\n'
        '                };',
        '                } else {\n'
        '                    let k80_auto_prof = !prof_on\n'
        '                        && total_rp >= 5\n'
        '                        && (sub_idx == 180 || (sub_idx >= 360 && (sub_idx % 240) == 0));\n'
        '                    (prof_on && has_work && sub_idx >= 30 && (sub_idx % 40) == 0) || k80_auto_prof\n'
        '                };',
        'ffi K80NM periodic auto-profile trigger',
    )
    text = checked_replace(
        text,
        '                    } else {\n'
        '                        eprint!("{}", report);\n'
        '                    }',
        '                    } else {\n'
        '                        let mut emitted = 0usize;\n'
        '                        for line in report.lines() {\n'
        '                            if emitted >= 24 { break; }\n'
        '                            let _ = std::io::Write::write_all(\n'
        '                                &mut std::io::stderr(),\n'
        '                                format!("K80NM prof {}\\n", line).as_bytes(),\n'
        '                            );\n'
        '                            emitted += 1;\n'
        '                        }\n'
        '                    }',
        'ffi K80NM line-by-line prof stderr output',
    )
    text = checked_replace(
        text,
        '                            let _ = writeln!(\n'
        '                                report,\n'
        '                                "  #{:02} {:8} {:4}x{:<4} mrt={} tiles={:<2} draws={:<4} c0=f{}/{}{}{} {} bar={} gap={:6.1}us fl={}{}{}{} -> {:7.1} us",\n'
        '                                idx, kind_s, e.width, e.height, e.mrt, e.tiles, e.draws,\n'
        '                                e.c0_fmt, c0_lay, if (e.flags & 256) != 0 { "L" } else { "" }, if (e.flags & 512) != 0 { "S" } else { "" },\n'
        '                                ds_s, e.barriers_before, gap_us,\n'
        '                                if (e.flags & 1024) != 0 { "F" } else { "." },\n'
        '                                if (e.flags & 2048) != 0 { "B" } else { "." },\n'
        '                                if (e.flags & 4096) != 0 { "R" } else { "." },\n'
        '                                fs_s,\n'
        '                                us\n'
        '                            );',
        '                            let _ = (gap_us, &ds_s);\n'
        '                            let _ = writeln!(\n'
        '                                report,\n'
        '                                "  #{:02} {:8} {:6.1}us {:4}x{:<4} t={} d={:<3} f{}/{}{}{} b={} fl={}{}{}{}",\n'
        '                                idx, kind_s, us, e.width, e.height, e.tiles, e.draws,\n'
        '                                e.c0_fmt, c0_lay, if (e.flags & 256) != 0 { "L" } else { "" }, if (e.flags & 512) != 0 { "S" } else { "" },\n'
        '                                e.barriers_before,\n'
        '                                if (e.flags & 1024) != 0 { "F" } else { "." },\n'
        '                                if (e.flags & 2048) != 0 { "B" } else { "." },\n'
        '                                if (e.flags & 4096) != 0 { "R" } else { "." },\n'
        '                                fs_s\n'
        '                            );',
        'ffi K80NM compact prof format for PBLOG line limit',
    )
    if TILE64K_FBADAPT:
        text = checked_replace(
            text,
            '                                                if us >= 1600.0 {\n'
            '                                                    g.linear_fb_adapt.upsert(e.sig, true, 120, 0);',
            '                                                if us >= 750.0 {\n'
            '                                                    g.linear_fb_adapt.upsert(e.sig, true, 120, 0);',
            'ffi lib.rs zorn 2.74M-px linear_fb_adapt 750us threshold',
        )
    ffi_rs.write_text(text)

    # 4b. cpp/pm4-a740/src/ib_writer.cpp: drop writes to A750 CP_PROTECT-locked registers
    #     (0xb602 TPL1_DBG_ECO_CNTL1 is already initialized to 0x000c0700 by kernel GpuGen7Table.h;
    #      0x8e79 RB_UNKNOWN_8E79 is in CP_PROTECT_REG+21 [0x8e79..0x9100]).
    ib_writer = src / 'cpp/pm4-a740/src/ib_writer.cpp'
    ib_text = ib_writer.read_text()
    ib_text = checked_replace(
        ib_text,
        '        // Preserve 0x000c0700 (TP_UBWC_FLAG_HINT | bit 19) on Adreno 750 so TPL1\n'
        '        // and BLIT_OP_SCALE match RB_CMP_DBG_ECO_CNTL bit 19 when decoding UBWC 4.0 flag buffers.\n'
        '        A6XX_TPL1_DBG_ECO_CNTL1(.dword = a750 ? 0x000c0700u : 0x00000724u),\n',
        '        // Zorn A750 kernel initializes TPL1_DBG_ECO_CNTL1=0x000c0700 and protects [0xb602..0xb607].\n',
        'ib_writer.cpp drop CP_PROTECT TPL1_DBG_ECO_CNTL1',
    )
    ib_text = checked_replace(
        ib_text,
        '        RB_UNKNOWN_8E79(A7XX, .dword = 0u),\n',
        '        // Zorn A750 kernel protects [0x8e79..0x9100] (CP_PROTECT_REG+21).\n',
        'ib_writer.cpp drop CP_PROTECT RB_UNKNOWN_8E79',
    )
    ib_writer.write_text(ib_text)

    if GMEM5_FB:
        emitter = src / 'cpp/pm4-a740/src/emitter.cpp'
        emitter_text = emitter.read_text()
        if GMEM5_FB_MULTI:
            gmem5_patch = (
                '                            if (limits.chip_id == NM_ADRENO750_CHIP_ID &&\n'
                '                                ((rp.sample_count ? rp.sample_count : 1u) == 1u) &&\n'
                '                                !rp.has_depth_stencil &&\n'
                '                                rp.color_count == 1u &&\n'
                '                                rp.colors[0].layout == NM_LAYOUT_LINEAR &&\n'
                '                                fb_has_loaded_color &&\n'
                '                                !has_general_midpass_barrier &&\n'
                '                                gmem_active_tiles == 5u &&\n'
                '                                ((fb_fetch_barrier_count <= 1u && (pass_draw_count < 4u || pass_draw_count >= 7u)) ||\n'
                '                                 (fb_fetch_barrier_count >= 2u && pass_draw_count >= 4u && pass_draw_count <= 128u && vsc_pipes_ok))) {\n'
                '                                a750_linear_heavy_fb_keep_gmem = true;\n'
                '                            }'
            )
            gmem5_label = 'emitter.cpp allow multi-barrier 5-tile K80 1125x2436 FB-fetch in GMEM+VSC'
        else:
            gmem5_patch = (
                '                            if (gmem_active_tiles == 5u && fb_fetch_barrier_count <= 1u &&\n'
                '                                (pass_draw_count < 4u || pass_draw_count >= 7u)) {\n'
                '                                a750_linear_heavy_fb_keep_gmem = true;\n'
                '                            }'
            )
            gmem5_label = 'emitter.cpp allow bar<=1 draws<4 or >=7 5-tile K80 1125x2436 FB-fetch in GMEM'
        emitter_text = checked_replace(
            emitter_text,
            '                                if (fb_adapt_has_sig(t_fb_adapt.promote_sigs, t_fb_adapt.promote_count, sig)) {\n'
            '                                    a750_linear_heavy_fb_keep_gmem = true;\n'
            '                                } else {\n'
            '                                    pending_fb_probe_sig = sig;\n'
            '                                }\n'
            '                            }',
            '                                if (fb_adapt_has_sig(t_fb_adapt.promote_sigs, t_fb_adapt.promote_count, sig)) {\n'
            '                                    a750_linear_heavy_fb_keep_gmem = true;\n'
            '                                } else {\n'
            '                                    pending_fb_probe_sig = sig;\n'
            '                                }\n'
            '                            }\n' + gmem5_patch,
            gmem5_label,
        )
        if TILE64K_FBADAPT:
            emitter_text = checked_replace(
                emitter_text,
                '                                (fb_fetch_barrier_count >= 1u) &&\n'
                '                                (pass_draw_count <= 32u);',
                '                                (fb_fetch_barrier_count >= 1u) &&\n'
                '                                (pass_draw_count <= 128u);',
                'emitter.cpp raise a750_linear_fb_candidate draw cap to 128',
            )
        emitter.write_text(emitter_text)

    # 4c. cpp/air-to-nir/src/ir3_pipeline.cpp: upstream NativeMetal@2728550b references
    #     two downstream Mesa hooks not present in stock Mesa 85fda3b36405.
    ir3_pipeline = src / 'cpp/air-to-nir/src/ir3_pipeline.cpp'
    ir3_text = ir3_pipeline.read_text()
    ir3_text = checked_replace(
        ir3_text,
        'void ir3_sched_set_tight_sy_cap(int cap);\n',
        '__attribute__((weak)) void ir3_sched_set_tight_sy_cap(int cap) { (void)cap; }\n',
        'ir3_pipeline.cpp weak stub ir3_sched_set_tight_sy_cap',
    )
    ir3_text = checked_replace(
        ir3_text,
        '        ir3_nir_cap_icache_loop_unroll(nir);\n',
        '        // Dropped: ir3_nir_cap_icache_loop_unroll is absent in NativeMetal@2728550b / Mesa 85fda3b36405.\n',
        'ir3_pipeline.cpp drop missing ir3_nir_cap_icache_loop_unroll',
    )
    ir3_pipeline.write_text(ir3_text)

    # 5. objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm: iOS 26 SDK + ZornGen7AppIoService26 adaptations.
    mm = src / 'objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm'
    text = mm.read_text()
    text = checked_replace(
        text,
        '#import <IOSurface/IOSurface.h>',
        '#include <TargetConditionals.h>\n'
        '#if TARGET_OS_IPHONE\n'
        '#import <IOSurface/IOSurfaceRef.h>\n'
        '#import <IOSurface/IOSurfaceObjC.h>\n'
        '#else\n'
        '#import <IOSurface/IOSurface.h>\n'
        '#endif',
        'mm IOSurface headers',
    )
    text = checked_replace(
        text,
        '#include <mach/mach_vm.h>',
        '#if TARGET_OS_IPHONE\n'
        '#include <mach/mach_time.h>\n'
        '#include <mach/vm_map.h>\n'
        'static inline kern_return_t nm_ios_mach_vm_region_recurse(\n'
        '    vm_map_read_t task, mach_vm_address_t *addr, mach_vm_size_t *size,\n'
        '    natural_t *depth, vm_region_recurse_info_t info, mach_msg_type_number_t *cnt) {\n'
        '    vm_address_t a = (vm_address_t)*addr;\n'
        '    vm_size_t s = (vm_size_t)*size;\n'
        '    kern_return_t kr = vm_region_recurse_64(task, &a, &s, depth, info, cnt);\n'
        '    *addr = (mach_vm_address_t)a;\n'
        '    *size = (mach_vm_size_t)s;\n'
        '    return kr;\n'
        '}\n'
        '#define mach_vm_region_recurse nm_ios_mach_vm_region_recurse\n'
        '#else\n'
        '#include <mach/mach_vm.h>\n'
        '#endif',
        'mm mach_vm_region_recurse',
    )
    text = checked_replace(
        text,
        '    const char *prog = getprogname();\n'
        '    return (prog && strcmp(prog, "WindowServer") == 0) ? YES : NO;',
        '    const char *prog = getprogname();\n'
        '    return (prog && (strcmp(prog, "WindowServer") == 0 || strcmp(prog, "backboardd") == 0)) ? YES : NO;',
        'mm realtime executors backboardd',
    )
    text = checked_replace(
        text,
        '@interface IOGPUMetalDevice : NSObject\n@end',
        '#if TARGET_OS_IPHONE\n'
        '@interface _MTLDevice : NSObject\n@end\n'
        'static bool zornAdjacentPath(const char *name, char *path, size_t capacity) {\n'
        '    Dl_info info{};\n'
        '    if (!dladdr(reinterpret_cast<const void *>(&zornAdjacentPath), &info) || !info.dli_fname) return false;\n'
        '    const size_t length = strlen(info.dli_fname);\n'
        '    if (length >= capacity) return false;\n'
        '    memcpy(path, info.dli_fname, length + 1);\n'
        '    char *slash = strrchr(path, \'/\');\n'
        '    if (!slash) return false;\n'
        '    const size_t room = capacity - size_t(slash + 1 - path);\n'
        '    const int n = snprintf(slash + 1, room, "%s", name);\n'
        '    return n >= 0 && size_t(n) < room;\n'
        '}\n'
        'static BOOL zornProcessAllowed(void) {\n'
        '    const char *process = getprogname();\n'
        '    if (!process || !*process) return NO;\n'
        '    return YES;\n'
        '    char path[1024];\n'
        '    if (!zornAdjacentPath("../NativeAdrenoMetal.clients", path, sizeof(path))) return NO;\n'
        '    FILE *file = fopen(path, "r");\n'
        '    if (!file) return NO;\n'
        '    char data[1024]{};\n'
        '    const size_t bytes = fread(data, 1, sizeof(data) - 1, file);\n'
        '    const bool complete = !ferror(file) && feof(file);\n'
        '    fclose(file);\n'
        '    if (!complete) return NO;\n'
        '    data[bytes] = 0;\n'
        '    char *save = nullptr;\n'
        '    for (char *word = strtok_r(data, " ,\\t\\r\\n", &save); word; word = strtok_r(nullptr, " ,\\t\\r\\n", &save)) {\n'
        '        if (!strcmp(word, process)) return YES;\n'
        '    }\n'
        '    return NO;\n'
        '}\n'
        'static std::atomic<uint64_t> gZornUpdateBegan{0}, gZornLastAsk{0};\n'
        'static std::atomic<uint64_t> gZornWakeCalls{0}, gZornBeginCalls{0}, gZornWakeDue{0}, gZornWakeAhead{0}, gZornWakeGrid{0};\n'
        'static double zornHostSeconds(uint64_t t) {\n'
        '    static mach_timebase_info_data_t base;\n'
        '    if (!base.denom) mach_timebase_info(&base);\n'
        '    return (double)t * base.numer / base.denom / 1e9;\n'
        '}\n'
        'static uint64_t zornHostTicks(double seconds) {\n'
        '    static mach_timebase_info_data_t base;\n'
        '    if (!base.denom) mach_timebase_info(&base);\n'
        '    return (uint64_t)(seconds * 1e9 * base.denom / base.numer);\n'
        '}\n'
        '__attribute__((constructor)) static void zornConfigureCoreAnimationPrefs(void) {\n'
        '    setenv("CA_DISABLE_FRAMEBUFFER_COMPRESSION", "1", 1);\n'
        '    setenv("CA_DISPLAY_EDR_HEADROOM", "1", 1);\n'
        '    setenv("CA_FP16_MIN_HEADROOM", "1e30", 1);\n'
        '    setenv("CA_ALLOW_EDR_MIRRORING", "0", 1);\n'
        '    CFPreferencesSetAppValue(CFSTR("CAEnableDeepFramebuffer"), kCFBooleanFalse, kCFPreferencesCurrentApplication);\n'
        '    CFPreferencesSetAppValue(CFSTR("CAEnableFramebufferCompression"), kCFBooleanFalse, kCFPreferencesCurrentApplication);\n'
        '    CFPreferencesSetAppValue(CFSTR("CAEnableIOSurfaceCompression"), kCFBooleanFalse, kCFPreferencesCurrentApplication);\n'
        '    const char *proc = getprogname();\n'
        + (
            '    if (proc && !strcmp(proc, "backboardd")) {\n'
            '        setenv("CA_FORCE_TRIPLE_BUFFERED_LATENCY", "1", 1);\n'
            + (
                '        setenv("CA_DISABLE_LOW_LATENCY", "1", 1);\n'
                '        setenv("CA_DISABLE_CLIENT_PREFERRED_LATENCY", "1", 1);\n'
                if CA_LOWLAT_OFF else ''
            )
            + '        auto setOption = reinterpret_cast<void (*)(unsigned, bool)>(dlsym(RTLD_DEFAULT, "CASetDebugOption"));\n'
            '        auto optionName = reinterpret_cast<const char *(*)(unsigned)>(dlsym(RTLD_DEFAULT, "CAGetDebugOptionEnvVariableName"));\n'
            '        unsigned index = ~0u;\n'
            + (
                '        unsigned idxLowLat = ~0u, idxCliLat = ~0u, optHiLogged = 0;\n'
                if CA_LOWLAT_OFF else ''
            )
            + '        unsigned optLogged = 0;\n'
            '        for (unsigned i = 0; optionName && i < 1024; ++i) {\n'
            '            const char *name = optionName(i);\n'
            '            if (!name) break;\n'
            '            if (!strcmp(name, "CA_FORCE_TRIPLE_BUFFERED_LATENCY")) index = i;\n'
            + (
                '            if (!strcmp(name, "CA_DISABLE_LOW_LATENCY")) idxLowLat = i;\n'
                '            if (!strcmp(name, "CA_DISABLE_CLIENT_PREFERRED_LATENCY")) idxCliLat = i;\n'
                if CA_LOWLAT_OFF else ''
            )
            + (
                '            if (optLogged < 24u && (\n'
                '                    strstr(name, "TRIPLE") || strstr(name, "SWAP") || strstr(name, "BUFFER") ||\n'
                '                    strstr(name, "SURFACE") || strstr(name, "LATENCY") || strstr(name, "VSYNC") ||\n'
                '                    strstr(name, "WAKEUP") || strstr(name, "PAGE"))) {\n'
                '                fprintf(stderr, "K80NM ca_opt %u=%s\\n", i, name);\n'
                '                ++optLogged;\n'
                '            }\n'
                if CA_FREE_WAKEUP else ''
            )
            + (
                '            if (i > 191u && optHiLogged < 32u && (\n'
                '                    strstr(name, "TRIPLE") || strstr(name, "SWAP") || strstr(name, "BUFFER") ||\n'
                '                    strstr(name, "SURFACE") || strstr(name, "LATENCY") || strstr(name, "VSYNC") ||\n'
                '                    strstr(name, "WAKEUP") || strstr(name, "PAGE") || strstr(name, "RELBUF") ||\n'
                '                    strstr(name, "QUEUE") || strstr(name, "FRAME") || strstr(name, "LIMIT"))) {\n'
                '                fprintf(stderr, "K80NM ca_opt_hi %u=%s\\n", i, name);\n'
                '                ++optHiLogged;\n'
                '            }\n'
                if CA_LOWLAT_OFF else ''
            )
            + '        }\n'
            '        const bool set = setOption && index != ~0u;\n'
            '        if (set) setOption(index, true);\n'
            '        fprintf(stderr, "K80NM ca_triple proc=%s set=%d idx=%u\\n", proc, set ? 1 : 0, index);\n'
            + (
                '        const bool setLowLat = setOption && idxLowLat != ~0u;\n'
                '        const bool setCliLat = setOption && idxCliLat != ~0u;\n'
                '        if (setLowLat) setOption(idxLowLat, true);\n'
                '        if (setCliLat) setOption(idxCliLat, true);\n'
                '        fprintf(stderr, "K80NM ca_lowlat_off lowlat=%d(%u) clilat=%d(%u)\\n",\n'
                '                setLowLat ? 1 : 0, idxLowLat, setCliLat ? 1 : 0, idxCliLat);\n'
                if CA_LOWLAT_OFF else ''
            )
            + (
                '        const double refresh = 1.0 / 120.0;\n'
                '        Class display = objc_getClass("CAWindowServerDisplay");\n'
                '        static SEL wakeSel = sel_registerName("nextWakeupTime");\n'
                '        static SEL beginSel = sel_registerName("beginExternalUpdate:usingSoftwareRenderer:");\n'
                '        Method wake = display ? class_getInstanceMethod(display, wakeSel) : nullptr;\n'
                '        Method begin = display ? class_getInstanceMethod(display, beginSel) : nullptr;\n'
                '        const char *enc = wake ? method_getTypeEncoding(wake) : nullptr;\n'
                '        const unsigned nargs = begin ? method_getNumberOfArguments(begin) : 0;\n'
                '        if (wake && begin && enc && enc[0] == \'d\' && nargs == 4) {\n'
                '            static auto wakeGrid = reinterpret_cast<double (*)(id, SEL)>(method_getImplementation(wake));\n'
                '            static auto beginOriginal = reinterpret_cast<uint64_t (*)(id, SEL, void *, uint64_t)>(method_getImplementation(begin));\n'
                '            method_setImplementation(begin, imp_implementationWithBlock(^uint64_t(id self, void *update, uint64_t software) {\n'
                '                const uint64_t bc = gZornBeginCalls.fetch_add(1, std::memory_order_relaxed) + 1;\n'
                '                if (bc == 1 || bc == 120) {\n'
                '                    fprintf(stderr, "K80NM ca_begin calls=%llu\\n", (unsigned long long)bc);\n'
                '                    fflush(stderr);\n'
                '                }\n'
                '                const uint64_t now = mach_absolute_time();\n'
                '                const uint64_t asked = gZornLastAsk.load(std::memory_order_relaxed);\n'
                '                gZornUpdateBegan.store(asked && now - asked < zornHostTicks(0.003) ? asked : now, std::memory_order_relaxed);\n'
                '                return beginOriginal(self, beginSel, update, software);\n'
                '            }));\n'
                '            method_setImplementation(wake, imp_implementationWithBlock(^double(id self) {\n'
                '                const uint64_t wc = gZornWakeCalls.fetch_add(1, std::memory_order_relaxed) + 1;\n'
                '                const double grid = wakeGrid(self, wakeSel);\n'
                '                gZornLastAsk.store(mach_absolute_time(), std::memory_order_relaxed);\n'
                '                const uint64_t began = gZornUpdateBegan.load(std::memory_order_relaxed);\n'
                '                double ret = grid;\n'
                '                if (grid <= 0 || !began) {\n'
                '                    gZornWakeGrid.fetch_add(1, std::memory_order_relaxed);\n'
                '                } else {\n'
                '                    const double now = zornHostSeconds(mach_absolute_time()), start = zornHostSeconds(began);\n'
                '                    if (now - start > 1.0) {\n'
                '                        gZornWakeGrid.fetch_add(1, std::memory_order_relaxed);\n'
                '                    } else {\n'
                '                        const double due = start + refresh - 0.0005, ahead = start + 1.25 * refresh + 0.001;\n'
                '                        if (now < due) {\n'
                '                            gZornWakeDue.fetch_add(1, std::memory_order_relaxed);\n'
                '                            ret = due < grid ? due : grid;\n'
                '                        } else {\n'
                '                            gZornWakeAhead.fetch_add(1, std::memory_order_relaxed);\n'
                '                            ret = now > ahead ? now : ahead;\n'
                '                        }\n'
                '                    }\n'
                '                }\n'
                '                if (wc == 1 || wc == 120) {\n'
                '                    fprintf(stderr, "K80NM ca_wake_stat calls=%llu begin=%llu grid=%llu due=%llu ahead=%llu\\n",\n'
                '                            (unsigned long long)wc,\n'
                '                            (unsigned long long)gZornBeginCalls.load(std::memory_order_relaxed),\n'
                '                            (unsigned long long)gZornWakeGrid.load(std::memory_order_relaxed),\n'
                '                            (unsigned long long)gZornWakeDue.load(std::memory_order_relaxed),\n'
                '                            (unsigned long long)gZornWakeAhead.load(std::memory_order_relaxed));\n'
                '                    fflush(stderr);\n'
                '                }\n'
                '                return ret;\n'
                '            }));\n'
                '            fprintf(stderr, "K80NM ca_wakeup on (8.33 ms)\\n");\n'
                '        } else {\n'
                '            fprintf(stderr, "K80NM ca_wakeup skipped wake=%d begin=%d enc=%s nargs=%u\\n",\n'
                '                    wake ? 1 : 0, begin ? 1 : 0, enc ? enc : "null", nargs);\n'
                '        }\n'
                if CA_FREE_WAKEUP else ''
            )
            + '        fflush(stderr);\n'
            '    }\n'
            if CA_TRIPLE else ''
        )
        + '    if (proc && (!strcmp(proc, "backboardd") || !strcmp(proc, "SpringBoard") ||\n'
        '                 !strcmp(proc, "PosterBoard") || zornProcessAllowed())) {\n'
        '        fprintf(stderr, "K80NM ctor proc=%s pid=%d\\n", proc, (int)getpid());\n'
        '        fflush(stderr);\n'
        '    }\n'
        '}\n'
        '#else\n'
        '@interface IOGPUMetalDevice : NSObject\n@end\n'
        '#endif',
        'mm _MTLDevice + zorn helpers',
    )
    text = checked_replace(
        text,
        '        sIsWs = (prog != nullptr && strcmp(prog, "WindowServer") == 0);',
        '        sIsWs = (prog != nullptr && (strcmp(prog, "WindowServer") == 0 || strcmp(prog, "backboardd") == 0));',
        'mm is_window_server_proc backboardd',
    )
    text = checked_replace(
        text,
        '@interface NativeAdrenoMetalDevice : IOGPUMetalDevice',
        '#if TARGET_OS_IPHONE\n'
        '@interface NativeAdrenoMetalDevice : _MTLDevice\n'
        '#else\n'
        '@interface NativeAdrenoMetalDevice : IOGPUMetalDevice\n'
        '#endif',
        'mm NativeAdrenoMetalDevice superclass',
    )
    text = checked_replace(
        text,
        '        const char *prog = getprogname();\n'
        '        const BOOL isWs = (prog && strcmp(prog, "WindowServer") == 0);',
        '        const char *prog = getprogname();\n'
        '        const BOOL isWs = (prog && (strcmp(prog, "WindowServer") == 0 || strcmp(prog, "backboardd") == 0));',
        'mm recommendedMaxWorkingSetSize backboardd',
    )
    text = text.replace(
        '    static BOOL sScheduledPresentEnabled = YES;',
        '    static BOOL sScheduledPresentEnabled = YES;',
    ) if False else text
    # PR #74 already defaults scheduled present ON for Adreno 750 via nm_v2_scheduled_present_enabled(chipId).
    # Guard the iOS-unavailable Metal SDK methods/enums without losing functionality.
    text = checked_replace(
        text,
        '- (BOOL)supportsExtendedXR10Formats { return YES; }',
        '- (BOOL)supportsExtendedXR10Formats { return NO; }',
        'mm disable supportsExtendedXR10Formats',
    )
    text = checked_replace(
        text,
        '- (void)synchronizeResource:(id<MTLResource>)resource {',
        '- (void)_nmSynchronizeResource:(id<MTLResource>)resource {',
        'mm _nmSynchronizeResource def',
    )
    text = checked_replace(
        text,
        '- (void)synchronizeTexture:(id<MTLTexture>)texture slice:(NSUInteger)slice level:(NSUInteger)level {\n'
        '    (void)slice; (void)level;\n'
        '    [self synchronizeResource:texture];\n'
        '}',
        '- (void)synchronizeResource:(id<MTLResource>)resource {\n'
        '    [self _nmSynchronizeResource:resource];\n'
        '}\n'
        '- (void)synchronizeTexture:(id<MTLTexture>)texture slice:(NSUInteger)slice level:(NSUInteger)level {\n'
        '    (void)slice; (void)level;\n'
        '    [self _nmSynchronizeResource:texture];\n'
        '}',
        'mm synchronizeTexture impl',
    )
    text = checked_replace(
        text,
        '- (void)optimizeContentsForCPUAccess:(id<MTLTexture>)texture {\n'
        '    [self synchronizeResource:texture];\n'
        '}\n'
        '- (void)optimizeContentsForCPUAccess:(id<MTLTexture>)texture slice:(NSUInteger)slice level:(NSUInteger)level {\n'
        '    [self synchronizeTexture:texture slice:slice level:level];\n'
        '}',
        '- (void)optimizeContentsForCPUAccess:(id<MTLTexture>)texture {\n'
        '    [self _nmSynchronizeResource:texture];\n'
        '}\n'
        '- (void)optimizeContentsForCPUAccess:(id<MTLTexture>)texture slice:(NSUInteger)slice level:(NSUInteger)level {\n'
        '    (void)slice; (void)level;\n'
        '    [self _nmSynchronizeResource:texture];\n'
        '}',
        'mm optimizeContentsForCPUAccess',
    )
    text = checked_replace(
        text,
        '            (scope == MTLBarrierScopeRenderTargets) &&',
        '            (scope == (MTLBarrierScope)(1UL << 2)) &&',
        'mm MTLBarrierScopeRenderTargets #1',
    )
    text = checked_replace(
        text,
        '        } else if ((scope & MTLBarrierScopeRenderTargets) == 0 &&',
        '        } else if ((scope & (MTLBarrierScope)(1UL << 2)) == 0 &&',
        'mm MTLBarrierScopeRenderTargets #2',
    )
    text = checked_replace(
        text,
        '    [self memoryBarrierWithScope:(allColorAttachments ? MTLBarrierScopeRenderTargets : MTLBarrierScopeBuffers)',
        '    [self memoryBarrierWithScope:(allColorAttachments ? (MTLBarrierScope)(1UL << 2) : MTLBarrierScopeBuffers)',
        'mm MTLBarrierScopeRenderTargets #3',
    )
    text = checked_replace(
        text,
        '- (void)textureBarrier {\n'
        '    [self memoryBarrierWithScope:MTLBarrierScopeRenderTargets\n'
        '                     afterStages:MTLRenderStageFragment\n'
        '                    beforeStages:MTLRenderStageFragment];\n'
        '}',
        '- (void)_nmTextureBarrier {\n'
        '    [self memoryBarrierWithScope:(MTLBarrierScope)(1UL << 2)\n'
        '                     afterStages:MTLRenderStageFragment\n'
        '                    beforeStages:MTLRenderStageFragment];\n'
        '}\n'
        '- (void)textureBarrier {\n'
        '    [self _nmTextureBarrier];\n'
        '}',
        'mm render encoder textureBarrier',
    )
    text = checked_replace(
        text,
        '- (void)textureBarrier {\n'
        '    [self _push:^(NMV2RenderCommandEncoder *e) { [e textureBarrier]; }];\n'
        '}',
        '- (void)textureBarrier {\n'
        '    [self _push:^(NMV2RenderCommandEncoder *e) { [e _nmTextureBarrier]; }];\n'
        '}',
        'mm parallel render encoder textureBarrier',
    )
    text = checked_replace(
        text,
        '    const BOOL isManaged = ((options & MTLResourceStorageModeMask) == MTLResourceStorageModeManaged);',
        '    const BOOL isManaged = ((options & MTLResourceStorageModeMask) == (MTLResourceOptions)(1UL << 4));',
        'mm MTLResourceStorageModeManaged',
    )
    text = checked_replace(
        text,
        'static inline BOOL nm_v2_is_ws_linear_iosurface_write(NMV2Texture *tex) {\n'
        '    if (__builtin_expect(!nm_v2_is_window_server_proc() && !nm_v2_is_replayd_proc(), 1)) return NO;',
        'static inline BOOL nm_v2_is_ws_linear_iosurface_write(NMV2Texture *tex) {\n'
        '#if TARGET_OS_IOS\n'
        '    (void)tex;\n'
        '    return NO;\n'
        '#endif\n'
        '    if (__builtin_expect(!nm_v2_is_window_server_proc() && !nm_v2_is_replayd_proc(), 1)) return NO;',
        'mm disable macOS capture sync on iOS swapchain',
    )
    if TILE64K or TILE64K_FBADAPT:
        text = checked_replace(
            text,
            '        const BOOL isSmallHeapRt =\n'
            '            ((uint64_t)desc.width * (uint64_t)desc.height) < 32768ULL;',
            '        const BOOL isSmallHeapRt =\n'
            '            ((uint64_t)desc.width * (uint64_t)desc.height) <= 65536ULL;',
            'mm raise isSmallHeapRt to 64K px for iOS 3x',
        )
        text = checked_replace(
            text,
            '    const BOOL isSmallHeapMipRt =\n'
            '        ((uint64_t)desc.width * (uint64_t)desc.height) < 32768ULL;',
            '    const BOOL isSmallHeapMipRt =\n'
            '        ((uint64_t)desc.width * (uint64_t)desc.height) <= 65536ULL;',
            'mm raise isSmallHeapMipRt to 64K px for iOS 3x',
        )
    text = checked_replace(
        text,
        '    if (!port || !nm_check_publish_marker()) {\n'
        '        return nil;\n'
        '    }\n'
        '    NMV2DeviceState *state = [[NMV2DeviceState alloc] initWithAcceleratorPort:port];\n'
        '    if (!state) {\n'
        '        return nil;\n'
        '    }\n'
        '    Class cls = nm_v2_metal_device_class();\n'
        '    if (!cls) {\n'
        '        return nil;\n'
        '    }\n'
        '    id deviceObj = [[cls alloc] init];\n'
        '    if (!deviceObj) {\n'
        '        return nil;\n'
        '    }\n'
        '    state->_device = deviceObj;\n'
        '    objc_setAssociatedObject(deviceObj, &kNMV2DeviceStateKey, state,\n'
        '                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);\n'
        '    nm_v2_fill_base_limits(deviceObj);\n'
        '    return (NativeAdrenoMetalDevice *)deviceObj;',
        '#if TARGET_OS_IPHONE\n'
        '    const char *proc = getprogname() ?: "?";\n'
        '    const BOOL allowed = zornProcessAllowed();\n'
        '    fprintf(stderr, "K80NM init proc=%s port=0x%x allow=%d\\n", proc, (unsigned)port, allowed ? 1 : 0);\n'
        '    fflush(stderr);\n'
        '    if (!port || !allowed) {\n'
        '        return nil;\n'
        '    }\n'
        '    if (IOObjectRetain(port) != KERN_SUCCESS) {\n'
        '        return nil;\n'
        '    }\n'
        '    uint64_t registryId = 0;\n'
        '    const bool validPort = IOObjectConformsTo(port, "ZornGen7AppIoService26") &&\n'
        '        IORegistryEntryGetRegistryEntryID(port, &registryId) == KERN_SUCCESS && registryId != 0;\n'
        '    IOObjectRelease(port);\n'
        '    if (!validPort) {\n'
        '        fprintf(stderr, "K80NM nonconform port=0x%x\\n", (unsigned)port);\n'
        '        fflush(stderr);\n'
        '        return nil;\n'
        '    }\n'
        '    static BOOL sTried = NO;\n'
        '    static uint32_t sFailCount = 0;\n'
        '    static uint64_t sOpenedRegistry = 0;\n'
        '    static id sDevice = nil;\n'
        '    @synchronized([NativeAdrenoMetalDevice class]) {\n'
        '        if (sTried) {\n'
        '            return (registryId == sOpenedRegistry) ? (NativeAdrenoMetalDevice *)sDevice : nil;\n'
        '        }\n'
        '        if (sFailCount >= 8u) {\n'
        '            return nil;\n'
        '        }\n'
        '        NMV2DeviceState *state = [[NMV2DeviceState alloc] initWithAcceleratorPort:port];\n'
        '        if (!state) {\n'
        '            ++sFailCount;\n'
        '            fprintf(stderr, "K80NM create_nil proc=%s reg=0x%llx\\n", proc, (unsigned long long)registryId);\n'
        '            fflush(stderr);\n'
        '            os_log_error(OS_LOG_DEFAULT, "K80NativeMetalR3 open failed [%{public}s]", proc);\n'
        '            return nil;\n'
        '        }\n'
        '        Class cls = nm_v2_metal_device_class();\n'
        '        if (!cls) {\n'
        '            ++sFailCount;\n'
        '            fprintf(stderr, "K80NM create_nil proc=%s reg=0x%llx\\n", proc, (unsigned long long)registryId);\n'
        '            fflush(stderr);\n'
        '            return nil;\n'
        '        }\n'
        '        id deviceObj = [[cls alloc] init];\n'
        '        if (!deviceObj) {\n'
        '            ++sFailCount;\n'
        '            fprintf(stderr, "K80NM create_nil proc=%s reg=0x%llx\\n", proc, (unsigned long long)registryId);\n'
        '            fflush(stderr);\n'
        '            return nil;\n'
        '        }\n'
        '        state->_device = deviceObj;\n'
        '        objc_setAssociatedObject(deviceObj, &kNMV2DeviceStateKey, state,\n'
        '                                 OBJC_ASSOCIATION_RETAIN_NONATOMIC);\n'
        '        nm_v2_fill_base_limits(deviceObj);\n'
        '        sDevice = deviceObj;\n'
        '        sTried = YES;\n'
        '        sOpenedRegistry = registryId;\n'
        '        fprintf(stderr, "K80NM ready proc=%s dev=%p cls=%s reg=0x%llx\\n",\n'
        '                proc, (__bridge void *)sDevice, class_getName(cls), (unsigned long long)registryId);\n'
        '        fflush(stderr);\n'
        '        os_log(OS_LOG_DEFAULT, "K80NativeMetalR3 opened [%{public}s] reg=0x%llx chip=0x%x",\n'
        '               proc, (unsigned long long)registryId, state->_devInfo.chip_id);\n'
        '        return (NativeAdrenoMetalDevice *)sDevice;\n'
        '    }\n'
        '#else\n'
        '    if (!port || !nm_check_publish_marker()) {\n'
        '        return nil;\n'
        '    }\n'
        '    NMV2DeviceState *state = [[NMV2DeviceState alloc] initWithAcceleratorPort:port];\n'
        '    if (!state) {\n'
        '        return nil;\n'
        '    }\n'
        '    Class cls = nm_v2_metal_device_class();\n'
        '    if (!cls) {\n'
        '        return nil;\n'
        '    }\n'
        '    id deviceObj = [[cls alloc] init];\n'
        '    if (!deviceObj) {\n'
        '        return nil;\n'
        '    }\n'
        '    state->_device = deviceObj;\n'
        '    objc_setAssociatedObject(deviceObj, &kNMV2DeviceStateKey, state,\n'
        '                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);\n'
        '    nm_v2_fill_base_limits(deviceObj);\n'
        '    return (NativeAdrenoMetalDevice *)deviceObj;\n'
        '#endif',
        'mm NativeAdrenoMetalDevice initWithAcceleratorPort',
    )
    text = checked_replace(
        text,
        '    if (nm_v2_device_create((uint32_t)port, &_dev) != NM_V2_OK || !_dev) {',
        '    const int32_t nmCreateRc = nm_v2_device_create((uint32_t)port, &_dev);\n'
        '    fprintf(stderr, "K80NM backend_create port=0x%x -> handle=%p rc=%d\\n",\n'
        '            (unsigned)port, (void *)_dev, (int)nmCreateRc);\n'
        '    fflush(stderr);\n'
        '    if (nmCreateRc != NM_V2_OK || !_dev) {',
        'mm NMV2BackendBox backend_create logging',
    )
    text = checked_replace(
        text,
        '    // Driver messages carry formats, sizes, selectors and error text only, so they are public.\n'
        '    os_log(nm_v2_os_log(), "nmv2-err #%u: %{public}s", seq, msg);',
        '    if (seq < 16u) {\n'
        '        fprintf(stderr, "K80NM err#%u: %s\\n", seq, msg);\n'
        '        fflush(stderr);\n'
        '    }\n'
        '    // Driver messages carry formats, sizes, selectors and error text only, so they are public.\n'
        '    os_log(nm_v2_os_log(), "nmv2-err #%u: %{public}s", seq, msg);',
        'mm nm_v2_oslog_err stderr logging',
    )
    mm.write_text(text)
    return src


def compile_parallel(jobs: list[tuple[list[str], Path]]) -> None:
    def _run(job: tuple[list[str], Path]) -> None:
        cmd, out_obj = job
        out_obj.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(cmd, check=True)

    with concurrent.futures.ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        futs = [pool.submit(_run, j) for j in jobs]
        for f in futs:
            f.result()


def main() -> None:
    for rel in MESA_COMPILER_LIBS:
        p = MESA_BLD / rel
        if not p.is_file():
            raise FileNotFoundError(f'Missing prebuilt iOS26 Mesa compiler lib: {p}')

    OUT.mkdir(parents=True, exist_ok=True)
    sdk = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
    clang_bin = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang'], text=True).strip()
    clangxx_bin = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang++'], text=True).strip()
    ar_bin = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'ar'], text=True).strip()
    res_dir = subprocess.check_output([clang_bin, '-print-resource-dir'], text=True).strip()
    llvm_readobj = find_llvm_tool('llvm-readobj')
    llvm_nm = find_llvm_tool('llvm-nm')

    print('[1/5] Staging and patching NativeMetal v421 for zorn iOS 26 (ABI v1)...', flush=True)
    src = stage_and_patch_source()

    print('[2/5] Building Rust native-metal-v2-ffi (arm64e-apple-ios-pauth, native PAC)...', flush=True)
    rust_target_dir = OUT / 'rust-target'
    cargo_home = WORKSPACE / 'out/zorn/adreno-metal-upstream/rust-build/cargo-home'
    cargo_home.mkdir(parents=True, exist_ok=True)
    rust_env = dict(
        os.environ,
        RUSTC=str(RUST_BIN / 'rustc'),
        CARGO_HOME=str(cargo_home),
        CARGO_NET_OFFLINE='true',
        CARGO_BUILD_JOBS='4',
        CARGO_INCREMENTAL='0',
        IPHONEOS_DEPLOYMENT_TARGET='26.0',
        MACOSX_DEPLOYMENT_TARGET='14.0',
        PAUTHTEST_SYSROOT=sdk,
        PAUTHTEST_RESOURCE_DIR=res_dir,
        CC_arm64e_apple_ios_pauth=clang_bin,
        CFLAGS_arm64e_apple_ios_pauth=f'-target arm64e-apple-ios26.0 -isysroot {sdk}',
        RUSTFLAGS='-Zpointer-authentication=+calls,+return-addresses,+auth-traps,+intrinsics',
    )
    subprocess.run(
        [
            str(RUST_BIN / 'cargo'),
            'build',
            '--release',
            '--manifest-path', str(src / 'rust/native-metal-v2-ffi/Cargo.toml'),
            '--target', str(TARGET_JSON),
            '-Zjson-target-spec',
            '-Zbuild-std=std,panic_unwind',
            '--target-dir', str(rust_target_dir),
        ],
        env=rust_env,
        cwd=src,
        check=True,
    )
    rust_lib = rust_target_dir / 'arm64e-apple-ios-pauth/release/libnative_metal_v2_ffi.a'
    if not rust_lib.is_file():
        raise FileNotFoundError(f'Missing Rust staticlib: {rust_lib}')

    print('[3/5] Compiling pm4-a740 and air-to-nir (arm64e-apple-ios26.0)...', flush=True)
    base_flags = [
        clangxx_bin,
        '-target', 'arm64e-apple-ios26.0',
        '-isysroot', sdk,
        '-std=c++20', '-O2', '-g', '-DNDEBUG=1',
        '-fstack-protector-strong',
        '-Wall', '-Wextra',
        '-Wno-unused-parameter', '-Wno-missing-field-initializers',
    ]
    pm4_dir = src / 'cpp/pm4-a740'
    air_dir = src / 'cpp/air-to-nir'
    pm4_objs = []
    air_objs = []
    jobs = []
    for name in ('descriptors_a740.cpp', 'emitter.cpp', 'gmem_a740.cpp', 'ib_writer.cpp', 'sysmem_3d.cpp', 'ubwc_a740.cpp'):
        obj = OUT / 'obj/pm4' / f'{Path(name).stem}.o'
        pm4_objs.append(obj)
        jobs.append((base_flags + [
            '-I', str(src / 'schema/include'),
            '-I', str(pm4_dir / 'include'),
            '-isystem', str(pm4_dir / 'third_party/mesa-registers/generated'),
            '-c', str(pm4_dir / 'src' / name),
            '-o', str(obj),
        ], obj))
    air_flags = [
        '-DNM_AIR_HAS_MESA=1',
        '-DHAVE_FUNC_ATTRIBUTE_PACKED=1',
        '-DUTIL_ARCH_LITTLE_ENDIAN=1',
        '-DUTIL_ARCH_BIG_ENDIAN=0',
        '-DHAVE_PTHREAD=1',
        '-DHAVE_TIMESPEC_GET=1',
        '-DHAVE_STRUCT_TIMESPEC=1',
        '-Wno-deprecated-declarations',
        '-Wno-c99-designator',
        '-Wno-nested-anon-types',
        '-Wno-gnu-anonymous-struct',
        '-I', str(air_dir / 'include'),
        '-I', str(air_dir / 'src'),
        '-isystem', str(MESA_SRC / 'include'),
        '-isystem', str(MESA_SRC / 'src'),
        '-isystem', str(MESA_SRC / 'src/compiler'),
        '-isystem', str(MESA_SRC / 'src/compiler/nir'),
        '-isystem', str(MESA_SRC / 'src/freedreno'),
        '-isystem', str(MESA_SRC / 'src/freedreno/common'),
        '-isystem', str(MESA_SRC / 'src/freedreno/ir3'),
        '-isystem', str(MESA_BLD / 'src'),
        '-isystem', str(MESA_BLD / 'src/compiler'),
        '-isystem', str(MESA_BLD / 'src/compiler/nir'),
        '-isystem', str(MESA_BLD / 'src/freedreno/ir3'),
        '-isystem', str(MESA_BLD / 'src/freedreno/isa'),
    ]
    for name in ('mtlb_parser.cpp', 'bitcode_reader.cpp', 'air_metadata.cpp', 'air_to_nir.cpp', 'ir3_pipeline.cpp', 'air_to_nir_cabi.cpp', 'air_cache.cpp'):
        obj = OUT / 'obj/air' / f'{Path(name).stem}.o'
        air_objs.append(obj)
        jobs.append((base_flags + air_flags + [
            '-c', str(air_dir / 'src' / name),
            '-o', str(obj),
        ], obj))
    compile_parallel(jobs)

    pm4_lib = OUT / 'libpm4_a740.a'
    air_lib = OUT / 'libair_to_nir.a'
    pm4_lib.unlink(missing_ok=True)
    air_lib.unlink(missing_ok=True)
    subprocess.run([ar_bin, 'rcs', str(pm4_lib), *[str(o) for o in pm4_objs]], check=True)
    subprocess.run([ar_bin, 'rcs', str(air_lib), *[str(o) for o in air_objs]], check=True)

    print('[4/5] Compiling NativeAdrenoMetalV2.mm and linking zero-Vulkan arm64e iOS 26 bundle...', flush=True)
    objc_obj = OUT / 'obj/NativeAdrenoMetalV2.o'
    objc_obj.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
            clangxx_bin,
            '-target', 'arm64e-apple-ios26.0',
            '-isysroot', sdk,
            '-std=c++20', '-O2', '-g', '-DNDEBUG=1',
            '-fno-exceptions', '-fno-objc-exceptions',
            '-fobjc-arc', '-fstack-protector-strong',
            '-DNM_V2_HAS_AIR_COMPILER=1',
            '-DNM_V2_HAS_AIR_CACHE=1',
            '-Wno-deprecated-declarations',
            '-Wno-unused-parameter',
            '-Wno-missing-field-initializers',
            '-Wno-unguarded-availability-new',
            '-I', str(src / 'schema/include'),
            '-I', str(pm4_dir / 'include'),
            '-I', str(air_dir / 'include'),
            '-I', str(src / 'objc/NativeAdrenoMetalV2'),
            '-S', str(src / 'objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm'),
            '-o', str(objc_obj.with_suffix('.s')),
        ],
        check=True,
    )

    # Check the compiler output that feeds the assembler. No binary disassembly.
    assembly = objc_obj.with_suffix('.s')
    source_text = assembly.read_text(errors='replace')
    blraaz = len(re.findall(r'(?m)^\s*blra[ab]z?\s+', source_text))
    retab = len(re.findall(r'(?m)^\s*reta[ab]\b', source_text))
    if not blraaz or not retab:
        raise ValueError(f'Missing arm64e PAC instructions (blra*={blraaz}, reta*={retab})')
    print(f'  Objective-C++ compiler PAC check: blra*={blraaz}, reta*={retab}', flush=True)
    subprocess.run([clang_bin, '-target', 'arm64e-apple-ios26.0', '-isysroot', sdk,
                    '-c', str(assembly), '-o', str(objc_obj)], check=True)

    bundle = OUT / 'NativeAdrenoMetal.bundle'
    if bundle.exists():
        shutil.rmtree(bundle)
    bundle.mkdir(parents=True)
    exe = bundle / 'NativeAdrenoMetal'
    linkmap_path = OUT / 'NativeAdrenoMetal.map'
    subprocess.run(
        [
            clangxx_bin,
            '-target', 'arm64e-apple-ios26.0',
            '-isysroot', sdk,
            '-bundle',
            '-Wl,-dead_strip',
            f'-Wl,-map,{linkmap_path}',
            str(objc_obj),
            str(rust_lib),
            str(pm4_lib),
            str(air_lib),
            *[str(MESA_BLD / rel) for rel in MESA_COMPILER_LIBS],
            '-lobjc', '-lc++', '-lz', '-lm',
            '-framework', 'Foundation',
            '-framework', 'CoreFoundation',
            '-framework', 'Metal',
            '-framework', 'IOSurface',
            '-framework', 'IOKit',
            '-o', str(exe),
        ],
        check=True,
    )

    print('[5/5] Auditing PAC, zero-Vulkan, zero-m2v, signing 4K bundle, and assembling ZornMetalBundleData.o...', flush=True)
    linkmap = linkmap_path.read_text(errors='replace')
    for bad in ('libvulkan_freedreno', 'metal2vulkan', 'RustPacBoundary', '_nmb_pac_call_x', 'vkCreateDevice', 'vkCreateInstance', 'tu_device', 'tu_cmd_buffer'):
        if bad in linkmap:
            raise ValueError(f'Forbidden legacy/Vulkan symbol in linkmap: {bad}')

    undef = subprocess.check_output([llvm_nm, '-u', str(exe)], text=True)
    (OUT / 'undefined.txt').write_text(undef)
    for bad_sym in ('_vkCreate', '_vkGetInstanceProcAddr', '_metal2vulkan', '_nmb_pac_call'):
        if bad_sym in undef:
            raise ValueError(f'Forbidden undefined symbol: {bad_sym}')

    subprocess.run(['strip', '-x', str(exe)], check=True)
    subprocess.run([sys.executable, str(UPSTREAM / 'scripts/macho-self-bind-weak-imports.py'), str(exe)], check=True)

    hdr = subprocess.check_output([llvm_readobj, '--file-headers', '--macho-version-min', str(exe)], text=True)
    if 'CPU_SUBTYPE_ARM64E' not in hdr or 'Platform: ios' not in hdr or 'Version: 26.0' not in hdr:
        raise ValueError(f'Unexpected Mach-O headers:\n{hdr}')

    otool_l = subprocess.check_output(['otool', '-L', str(exe)], text=True)
    if 'IOGPU' in otool_l:
        raise ValueError(f'Unexpected IOGPU linkage in iOS 26 bundle:\n{otool_l}')

    (bundle / 'Info.plist').write_bytes(
        plistlib.dumps(
            {
                'CFBundleIdentifier': 'org.unixnu.zorn.NativeAdrenoMetal',
                'CFBundleExecutable': 'NativeAdrenoMetal',
                'CFBundlePackageType': 'BNDL',
                'CFBundleVersion': '3',
                'CFBundleShortVersionString': '3',
                'MinimumOSVersion': '26.0',
                'NSPrincipalClass': 'NativeAdrenoMetalDevice',
            },
            fmt=plistlib.FMT_XML,
        )
    )
    uuid_out = subprocess.check_output(['xcrun', 'dwarfdump', '--uuid', str(exe)], text=True)
    bin_uuid = re.search(r'UUID:\s+([0-9a-fA-F-]{36})', uuid_out).group(1).replace('-', '').lower()
    (bundle / 'gpu-build.json').write_text(
        json.dumps(
            {
                'architecture': 'Route 3 NativeMetal (Zero m2v, Zero Vulkan/Turnip)',
                'target': 'ios26',
                'board': 'zorn',
                'chip_id': '0x43051401',
                'compiler': 'air-to-nir-v115-a750+mesa-85fda3b36405+nm-2728550b',
                'bundle_uuid': bin_uuid,
            },
            indent=2,
        )
        + '\n'
    )

    subprocess.run(
        ['codesign', '--force', '--sign', '-', '--timestamp=none', '--pagesize', '4096', '--identifier', 'org.unixnu.zorn.NativeAdrenoMetal', str(bundle)],
        check=True,
    )
    subprocess.run(['codesign', '--verify', '--strict', str(bundle)], check=True)
    bundle_cs = subprocess.check_output(['codesign', '--display', '--verbose=4', str(bundle)], stderr=subprocess.STDOUT, text=True)
    cdhash = re.search(r'^CDHash=([a-f0-9]{40})$', bundle_cs, re.M).group(1)
    if 'Page size=4096' not in bundle_cs:
        raise ValueError(f'Bundle signature must use 4 KiB pages:\n{bundle_cs}')

    coderes = bundle / '_CodeSignature/CodeResources'
    plist_file = bundle / 'Info.plist'
    buildjson_file = bundle / 'gpu-build.json'

    asm = OUT / 'ZornMetalBundleData.S'
    asm.write_text(
        '.section __DATA,__const\n'
        '.p2align 4\n'
        '.globl _zorn_metal_plugin_start\n.globl _zorn_metal_plugin_end\n'
        '.globl _zorn_metal_turnip_start\n.globl _zorn_metal_turnip_end\n'
        '.globl _zorn_metal_plist_start\n.globl _zorn_metal_plist_end\n'
        '.globl _zorn_metal_buildjson_start\n.globl _zorn_metal_buildjson_end\n'
        '.globl _zorn_metal_coderes_start\n.globl _zorn_metal_coderes_end\n'
        '_zorn_metal_plugin_start:\n'
        f'    .incbin "{exe}"\n'
        '_zorn_metal_plugin_end:\n'
        '_zorn_metal_turnip_start:\n'
        '_zorn_metal_turnip_end:\n'
        '_zorn_metal_plist_start:\n'
        f'    .incbin "{plist_file}"\n'
        '_zorn_metal_plist_end:\n'
        '_zorn_metal_buildjson_start:\n'
        f'    .incbin "{buildjson_file}"\n'
        '_zorn_metal_buildjson_end:\n'
        '_zorn_metal_coderes_start:\n'
        f'    .incbin "{coderes}"\n'
        '_zorn_metal_coderes_end:\n'
    )
    obj = OUT / 'ZornMetalBundleData.o'
    subprocess.run(
        [clang_bin, '-target', 'arm64e-apple-ios26.0', '-c', '-x', 'assembler-with-cpp', str(asm), '-o', str(obj)],
        check=True,
    )

    (OUT / 'trust.json').write_text(
        json.dumps(
            {
                'architecture': 'Route 3 NativeMetal (Zero m2v, Zero Vulkan/Turnip)',
                'bundle': str(bundle),
                'cdhash': cdhash,
                'plugin_bytes': exe.stat().st_size,
                'turnip_bytes': 0,
                'bundle_uuid': bin_uuid,
                'pac': {'blra': blraaz, 'reta': retab, 'source': 'Objective-C++ compiler output',
                        'sha256': hashlib.sha256(assembly.read_bytes()).hexdigest()},
                'native_metal_commit': NATIVE_METAL_COMMIT,
                'scoped_v1': SCOPED_V1,
            },
            indent=2,
        )
        + '\n'
    )
    print(f'SUCCESS: NativeAdrenoMetal={exe.stat().st_size} B (cdhash={cdhash}, turnip=0 B)')
    print(f'OBJECT: {obj} ({obj.stat().st_size} B)')
    print(otool_l)


if __name__ == '__main__':
    main()
