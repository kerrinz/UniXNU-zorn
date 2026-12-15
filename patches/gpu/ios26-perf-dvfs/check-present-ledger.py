#!/usr/bin/env python3
"""Check the presenter ledger accepts a completed-fence cache safely.

The fence-line fast path keeps the presentation registry lock while it avoids
borrowing the application issuer.  The cached pair is valid only on that
presenter thread and only until endPresentation clears its capability.
"""
from pathlib import Path
import sys


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit("usage: check-present-ledger.py <ZornGen7HostRing26.cpp>")
    text = Path(sys.argv[1]).read_text()
    begin = text.index("int ZornGen7HostRing26::beginPresentation")
    end = text.index("uint64_t ZornGen7HostRing26::awaitApplicationFenceIrq299", begin)
    body = text[begin:end]
    ledger_start = text.index("extern \"C\" int zorn_gen7_present_ledger245")
    ledger = text[ledger_start:]
    end_body = text[text.index("void ZornGen7HostRing26::endPresentation"):ledger_start]

    assert "presentationIssuerHeld = false;" in body
    assert "__atomic_store_n(&presentationCopyFence394, producer, __ATOMIC_RELEASE);" in body
    assert "const bool cached = __atomic_load_n(&presentationCopyFence394, __ATOMIC_ACQUIRE) != 0;" in ledger
    assert "if (!presentationIssuerHeld && !cached) return 0;" in ledger
    assert "presentationThread != current_thread()" in ledger
    assert "__atomic_store_n(&presentationCopyFence394, 0u, __ATOMIC_RELEASE);" in end_body
    assert "if (!presentationIssuerHeld) return 0;" not in ledger
    print("PASS cached completed-fence ledger scope")


if __name__ == "__main__":
    main()
