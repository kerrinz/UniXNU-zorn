# Native filesystem-control results

`build-writable.py --trace-native-fs-control` is an optional diagnostic for the
23G90 signed-root candidate. It wraps the existing XNU `fsctl_internal`, calls
that implementation once with the original arguments, and returns its result
unchanged. The real backend still owns validation, authorization, dispatch,
copyout and resource release. No filesystem capability is added or advertised.

Only `usermanagerd` and `keybagd` are observed. Each actor retains up to 16
distinct combinations of command number, errno, filesystem type, mount category
and mount flags, with repetition counts. Types are none/HFS/APFS/other; mount
categories are none/root/Data/other. There are no control payloads, key bytes,
filenames, user pointers or retained vnode references. Mount metadata is copied
while the caller still owns the vnode: the native function may release it.
Flags use `vfs_flags(mp)`, matching XNU's live mount flags, rather than the
cached `vfs_statfs(mp)->f_flags` value. The older dd0a871d producer used that
cache; its recorded zero flags must not be treated as live capability evidence.
The observer uses a nonblocking gate and reports contention and overflow.

The alternative stdout observer and this observer share two existing CDC slots
and cannot be selected together. `FSC26` binds the fresh boot identity and
fragment index; `FCMETA26` carries frozen accounting; `FCALL26` carries indexed
results; `FCEND26` checks length and FNV-1a. Both fragments use one frozen
generation per actor. The existing dim10 receipt and cadence capacity remain.
The decoder rejects missing, reordered, overlapping or inconsistent fragments.
Checksums detect accidental corruption, not forgery.

This observes only calls that reach `fsctl_internal`. Path lookup and MAC
failures before entry, `fcntl`, `ioctl`, and calls after the snapshot are outside
its coverage. An empty result is not evidence that every filesystem operation
succeeded. Numeric commands are only associated with names when a matching
definition exists in the selected public source; private payloads are not
decoded. This diagnostic does not qualify APFS, Data Protection, personal
sessions, system Apps or GPU rendering.

`check-native-fs-control.py --out <new-directory>` compiles the actual C observer,
the generated wrapper and C++ packet encoder under ASan/UBSan. It checks native
return preservation, a backend dropping its vnode, bounded accounting,
contention, frozen transport and damaged-fragment rejection. Native validation
must separately rebuild the selected 16 KiB arm64e VFS and board-owner objects,
fully link, package and verify a fresh guarded candidate. Package and admission
records bind both observer sources. No executable userspace patch is used.

The [dd0a871d device record](../../../docs/evidence/k80-ios26-native-fs-control-2026-11-26.json)
received both fragments and returned automatically to TWRP. It captures one
keybagd call returning ENOTTY on HFS Data, but does not establish that call as
the personal-session failure's cause. No public command name was matched.
System Apps remain unresolved. Use that run's Data snapshot for continuity;
the unchanged diagnostic candidate should not be booted again.
