"""Package WiFiConnect and evidence reports; never connects to a device."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import hashlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
output = ROOT / 'ce-wifi-connect-arm.zip'
items = {
    'WiFiConnect.exe': HERE/'generated/WiFiConnect.exe',
    'mtp-send.exe': ROOT/'tools/mtp-sender/dist/mtp-send.exe',
    'deploy-connect.ps1': HERE/'deploy-connect.ps1',
    'connection-api.md': ROOT/'analysis/wifi/connection-api.md',
    'profiles-connect.md': ROOT/'analysis/wifi/profiles-connect.md',
    'met802-firmware.md': ROOT/'analysis/wifi/met802-firmware.md',
    'met802-name-resolution.md': ROOT/'analysis/wifi/met802-name-resolution.md',
    'met802-ip-status.md': ROOT/'analysis/wifi/met802-ip-status.md',
}
with ZipFile(output, 'w', ZIP_DEFLATED) as archive:
    for name, path in items.items():
        archive.write(path, name)
    readme=(HERE/'CONNECT.md').read_text(encoding='utf-8')
    archive.writestr('README.md',readme.replace('../../analysis/wifi/CONNECTION.md','ANALYSIS.md').replace('../../analysis/wifi/met802-firmware.md','met802-firmware.md').replace('../../analysis/wifi/met802-name-resolution.md','met802-name-resolution.md').replace('../../analysis/wifi/met802-ip-status.md','met802-ip-status.md'))
    report=(ROOT/'analysis/wifi/CONNECTION.md').read_text(encoding='utf-8')
    archive.writestr('ANALYSIS.md',report.replace('../../tools/ce-wifi/CONNECT.md','README.md'))
    archive.writestr('SHA256.txt', '\n'.join(
        hashlib.sha256(path.read_bytes()).hexdigest()+'  '+name for name,path in items.items())+'\n')
with ZipFile(output) as archive:
    assert archive.testzip() is None
    assert archive.read('WiFiConnect.exe')==items['WiFiConnect.exe'].read_bytes()
print(f'{output}: {output.stat().st_size} bytes')
print('SHA256:', hashlib.sha256(output.read_bytes()).hexdigest())
