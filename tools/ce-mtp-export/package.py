"""Package MTP snapshot exporter and diagnostics without accessing a device."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import hashlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
output = ROOT/'ce-mtp-export-arm.zip'
items = {
    'MtpExport.exe': HERE/'generated/MtpExport.exe',
    'CompatInfo.exe': ROOT/'tools/ce-compat/generated/CompatInfo.exe',
    'mtp-send.exe': ROOT/'tools/mtp-sender/dist/mtp-send.exe',
    'deploy.ps1': HERE/'deploy.ps1',
    'compat-info.md': ROOT/'tools/ce-compat/README.md',
    'startup.md': ROOT/'analysis/mtp-export/startup.md',
    'objects.md': ROOT/'analysis/mtp-export/objects.md',
    'stage3-init.md': ROOT/'analysis/mtp-export/stage3-init.md',
    'db-guard-review.md': ROOT/'analysis/mtp-export/db-guard-review.md',
    'cedb-enumeration.md': ROOT/'analysis/mtp-export/cedb-enumeration.md',
}
with ZipFile(output, 'w', ZIP_DEFLATED) as archive:
    for name,path in items.items(): archive.write(path,name)
    readme=(HERE/'README.md').read_text(encoding='utf-8')
    archive.writestr('README.md',readme.replace('../../analysis/mtp-export/REPORT.md','ANALYSIS.md').replace('../../analysis/mtp-export/stage3-init.md','stage3-init.md').replace('../../analysis/mtp-export/db-guard-review.md','db-guard-review.md').replace('../../analysis/mtp-export/cedb-enumeration.md','cedb-enumeration.md'))
    report=(ROOT/'analysis/mtp-export/REPORT.md').read_text(encoding='utf-8')
    archive.writestr('ANALYSIS.md',report.replace('../../tools/ce-compat/README.md','compat-info.md').replace('../../tools/ce-mtp-export/README.md','README.md'))
    archive.writestr('SHA256.txt','\n'.join(hashlib.sha256(path.read_bytes()).hexdigest()+'  '+name for name,path in items.items())+'\n')
with ZipFile(output) as archive:
    assert archive.testzip() is None
    assert archive.read('MtpExport.exe')==items['MtpExport.exe'].read_bytes()
print(f'{output}: {output.stat().st_size} bytes')
print('SHA256:',hashlib.sha256(output.read_bytes()).hexdigest())
