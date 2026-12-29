"""Test USB and Wi-Fi application coordination and the BLE pairing controls."""
from pathlib import Path
import subprocess,tempfile
r=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='rgp-panel-apps-') as folder:
 binary=Path(folder)/'apps'
 flags=['g++','-std=c++17','-O1','-Wall','-Wextra','-Werror','-pedantic','-fno-access-control','-DGEOPUTER_TEST_START_TASKS',
  '-fsanitize=undefined','-fno-sanitize-recover=all','-pthread',
  *['-I'+str(r/p) for p in ['tests/support/gps-control','tests/support/storage-task','tests/support/usb','tests/support','application']]]
 subprocess.run([*flags,*[str(r/p) for p in ['tests/panel_app_tests.cpp','application/apps/usb/UsbApplication.cpp','application/apps/wifi/WifiApplication.cpp',
   'application/task/storage/log/LogReader.cpp','application/task/storage/log/LogWriter.cpp','application/task/storage/export/LogExporter.cpp',
   'application/utils/ConsoleText.cpp','application/task/ui/UiCommands.cpp','application/apps/ble/NusRequestParser.cpp','application/Settings.cpp']],'-o',str(binary)],check=True,timeout=120)
 subprocess.run([str(binary)],check=True,timeout=20)
 clock=Path(folder)/'clock_gate'
 subprocess.run([*flags,str(r/'tests/mode_clock_gate_tests.cpp'),str(r/'application/apps/common/ModeClockGate.cpp'),
  str(r/'application/Settings.cpp'),
  '-o',str(clock)],check=True,timeout=120)
 subprocess.run([str(clock)],check=True,timeout=20)
 ble=Path(folder)/'ble_settings'
 subprocess.run([*flags,*[str(r/p) for p in ['tests/ble_settings_tests.cpp','application/apps/ble/BleUiModel.cpp',
   'application/task/ui/LicenseText.cpp','application/Settings.cpp','application/BootMode.cpp']],'-o',str(ble)],check=True,timeout=120)
 subprocess.run([str(ble)],check=True,timeout=20)
 print("PASS: BLE pairing and disconnect screen, system settings, restart and bond removal")
