"""Run the CDC command profile and decode its binary frame with the PC tool."""
import base64
import importlib.util
import io
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("ui_serial", root / "tools/ui_serial.py")
ui_serial = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ui_serial)

with TemporaryDirectory(prefix="geoputer-cdc-") as directory:
    test = Path(directory) / "test"
    frame_file = Path(directory) / "frame"
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic",
                    "-pthread", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-I", str(root / "application"), "-I", str(root / "tests/support/gps-control"), "-I", str(root / "tests/support"),
                    str(root / "tests/cdc_commands_tests.cpp"),
                    str(root / "application/task/ui/UiCommands.cpp"),
                    str(root / "application/apps/ble/NusRequestParser.cpp"),
                    str(root / "application/Settings.cpp"),
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                    "-o", str(test)], check=True, timeout=60)
    subprocess.run([str(test), str(frame_file)], check=True, timeout=10)

    console_test = Path(directory) / "console"
    sources = ["tests/cdc_console_tests.cpp", "application/utils/Console.cpp",
               "application/utils/CdcCommandTransport.cpp", "application/task/ui/SerialUiTest.cpp",
               "application/utils/ConsoleText.cpp", "application/utils/CdcDiagnostic.cpp",
               "application/task/ui/UiCommands.cpp", "application/apps/ble/NusRequestParser.cpp",
               "application/Settings.cpp"]
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic",
                    "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-I", str(root / "tests/support/cdc-console"), "-I", str(root / "application"),
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                    *[str(root / source) for source in sources], "-o", str(console_test)],
                   check=True, timeout=60)
    subprocess.run([str(console_test)], check=True, timeout=10)

    class FragmentedPort(io.BytesIO):
        def readline(self):
            return super().readline(13)

        def read(self, size):
            return super().read(min(size, 17))

    pixels = bytes(i & 255 for i in range(16200))
    binary = FragmentedPort(b"[BOOT] Ready\n\n" + frame_file.read_bytes())
    width, height, depth, palette, decoded = ui_serial.read_frame(binary)
    assert (width, height, depth) == (240, 135, 4)
    assert palette[1] == 0xffff and decoded == pixels

    class ApplyPort(FragmentedPort):
        def write(self, command):
            assert command.endswith(b"\n") and b"\n" not in command[:-1]
            assert ui_serial.json.loads(command) == {
                "jsonrpc": "2.0", "id": 1, "method": "dataset.apply",
                "params": {"dataset": {"id": "jp-n03-y2026-1", "wordbook": "ja"}},
            }

    ui_serial.apply_dataset(ApplyPort(b'{"event":"debug","data":{"text":"checking"}}\n'
                                    b'{"jsonrpc":"2.0","id":1,"result":{"ok":true}}\n'),
                            "jp-n03-y2026-1", "ja", 1)

    legacy = io.BytesIO(b"@SS BEGIN 240 135 INDEX4 16200\n@SS PAL 0000 FFFF\n")
    legacy.seek(0, io.SEEK_END)
    for offset in range(0, len(pixels), 36):
        legacy.write(f"@SS+ {offset:05d} ".encode() + base64.b64encode(pixels[offset:offset + 36]) + b"\n")
    legacy.write(b"@SS END\n")
    legacy.seek(0)
    assert ui_serial.read_frame(legacy)[-1] == pixels

print("PASS: Python decodes CDC binary and Wi-Fi text frames, skipping debug Notify")
