"""Exercise the Linux Qt bridge and real spawned encoder workers in a fresh process."""

import multiprocessing
import sys
from pathlib import Path
from unittest.mock import patch

from media_services import Cancellation, classic_core, convert_track


def main():
    core = classic_core()
    for vendor in {str(Path(core.__file__).resolve().parent / "vendor"), str(getattr(core, "_BUNDLE_VENDOR", ""))}:
        if vendor and vendor in sys.path:
            raise RuntimeError(f"Legacy vendor path leaked into preview workers: {vendor}")
    with patch.object(core.os, "cpu_count", return_value=2):
        convert_track(Path(sys.argv[1]), Path(sys.argv[2]), "Fast", Cancellation(), lambda message: None)
    print("spawn conversion verified", flush=True)


if __name__ == "__main__":
    multiprocessing.freeze_support()
    main()
