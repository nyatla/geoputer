"""Keep ASan and UBSan usable while leak checks are explicitly opted in."""

import os


def sanitizer_env() -> dict:
    env = os.environ.copy()
    if env.get("GEOPUTER_LSAN") != "1":
        # LeakSanitizer needs permission to attach to other threads at exit.
        options = env.get("ASAN_OPTIONS", "")
        env["ASAN_OPTIONS"] = f"{options}:detect_leaks=0" if options else "detect_leaks=0"
    return env
