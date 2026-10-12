"""Package own executable/docs only; no firmware or credentials."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import hashlib
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
items={'WebFiles.exe':HERE/'generated/WebFiles.exe','README.md':HERE/'README.md','deploy.ps1':HERE/'deploy.ps1','mtp-send.exe':ROOT/'tools/mtp-sender/dist/mtp-send.exe','HTTP解析.md':ROOT/'analysis/webfiles/REPORT.md'}
output=ROOT/'ce-webfiles-arm.zip'
with ZipFile(output,'w',ZIP_DEFLATED) as z:
    for name,path in items.items(): z.write(path,name)
    z.writestr('SHA256.txt','\n'.join(hashlib.sha256(path.read_bytes()).hexdigest()+'  '+name for name,path in items.items())+'\n')
with ZipFile(output) as z:
    assert z.testzip() is None
    assert z.read('WebFiles.exe')==items['WebFiles.exe'].read_bytes()
print(output,output.stat().st_size,hashlib.sha256(output.read_bytes()).hexdigest())
