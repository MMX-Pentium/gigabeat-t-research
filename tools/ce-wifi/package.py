"""Package the existing build and Japanese reports; never accesses a device."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import hashlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
output = ROOT / 'ce-wifi-arm.zip'
items = {
    'WiFiHold.exe': HERE / 'generated/WiFiHold.exe',
    'mtp-send.exe': ROOT / 'tools/mtp-sender/dist/mtp-send.exe',
    'README.md': HERE / 'README.md',
    'deploy.ps1': HERE / 'deploy.ps1',
    'apps-report.md': ROOT / 'analysis/wifi/apps-report.md',
    'driver-report.md': ROOT / 'analysis/wifi/driver-report.md',
}
with ZipFile(output, 'w', ZIP_DEFLATED) as archive:
    for name, path in items.items():
        archive.write(path, name)
    report = (ROOT / 'analysis/wifi/REPORT.md').read_text(encoding='utf-8')
    archive.writestr('ANALYSIS.md', report.replace('../../tools/ce-wifi/README.md', 'README.md'))
with ZipFile(output) as archive:
    assert archive.testzip() is None
    assert archive.read('WiFiHold.exe') == items['WiFiHold.exe'].read_bytes()
print(f'{output}: {output.stat().st_size} bytes')
print('SHA256:', hashlib.sha256(output.read_bytes()).hexdigest())
