# iOS 26 KeyStore output completion

The linked `MiniAppleKeyStore.cpp` reports a complete structure answer after
`IOMemoryDescriptor::prepare()` succeeds, without checking the byte count from
`writeBytes()` or the status from `complete()`. A partial copy can therefore be
reported as a successful full answer.

`output-completion.patch` checks both results. Every successful prepare still
has exactly one complete, including failed writes. A short copy returns
`kIOReturnUnderrun`; otherwise the completion status is returned. The output
length is updated only on success. Inline outputs, selectors, payloads, UUIDs
and existing key wrapping remain unchanged. This does not add keybag storage
or a personal-session backend, and is not evidence that it caused the missing
system Apps.

The exact original source, patch and result hashes are selected in
[the iOS 26 native release plan](../../../profiles/os/ios-26.6.2-23G90/native-release.json).
Clean native releases apply that patch before compilation. The retained-Data
builder applies the same entry to a fresh source copy before optional tracing;
the packer checks its recorded identity. Historical images are not rewritten.

`check-output.py --source /absolute/path/to/MiniAppleKeyStore.cpp --out /new/output`
compiles the actual original and patched `answer()` bodies with ASan/UBSan.
It covers short buffers, prepare failure, partial/zero writes, completion
failure, simultaneous failures, paired cleanup, byte-exact success and unchanged
inline behavior. It also refuses modified/already-patched source and mismatched
pack records. No Apple executable is analyzed or patched.

Risk: callers now receive a real error where they previously received false
success; caller recovery and hardware behavior remain unverified.
See [source, host and native-link evidence](../../../docs/evidence/k80-ios26-keystore-output-2026-11-26.json).
