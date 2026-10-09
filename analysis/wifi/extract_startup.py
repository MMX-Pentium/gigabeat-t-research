"""Extract ROM startup settings relevant to pre-shell WLAN; no device access."""
from pathlib import Path
import json
from extract_driver import fdf_records

ROOT = Path(__file__).resolve().parents[2]
records = fdf_records((ROOT/'gbt_update_1_2_us/FW/nkbin_dump/default.fdf').read_bytes())
selected = [r for r in records if r['key'] in (
    'init', 'Drivers\\BuiltIn\\ZeroConfig', 'Comm\\KS7010SD1\\Parms\\Tcpip')]
dest = Path(__file__).with_name('startup-registry.json')
dest.write_text(json.dumps(selected, ensure_ascii=False, indent=2), encoding='utf-8')
print(f'{len(selected)} records -> {dest}')
