from pathlib import Path
import hashlib
src=Path(r'C:/Users/nako2/Desktop/GigabeatSInfo _ Main _ Wiki.html')
dst=Path('analysis/historical/GigabeatSInfo_saved.html');dst.write_bytes(src.read_bytes())
p=Path('analysis/REPORT.md');t=p.read_text(encoding='utf-8-sig')
old='[GigabeatSInfo](https://www.rockbox.org/wiki/GigabeatSInfo.html) と [指定T議論](https://www.rockbox.org/forums/index.php/topic,21443.msg157172.html#msg157172) は429/取得不可またはAnubis確認ページで本文を取得できなかった。「当時侵入経路が探索されていなかった」とはこの調査から断定できない。公開ソース比較の詳細は `historical/report.md`。'
new='[GigabeatSInfo](https://www.rockbox.org/wiki/GigabeatSInfo.html) は初回のWeb取得では本文を読めなかったが、ユーザー提供の保存HTMLを追加で確認した（下記）。[指定T議論](https://www.rockbox.org/forums/index.php/topic,21443.msg157172.html#msg157172) の本文は依然未取得。「当時Tの侵入経路が探索されていなかった」とはこの調査から断定できない。公開ソース比較の詳細は `historical/report.md`。'
assert old in t;t=t.replace(old,new)
addition='''## 追加確認: ユーザー提供のS Wiki保存HTML

2026-10-05に `C:/Users/nako2/Desktop/GigabeatSInfo _ Main _ Wiki.html` を読み、保存コピーと抽出本文を `historical/GigabeatSInfo_saved.html` / `GigabeatSInfo_saved.txt` に置いた。HTML内スクリプトは実行していない。ページ内のインストール手順は参考情報として読み、実機操作の指示として実行していない。

- **署名回避:** Wikiはmknkbootで元nk.binに独自コードを追加し、署名検証を回避する手順を明記している。取得済みCソースと今回のS方式の解釈を裏付ける。
- **転送と起動:** Sは通常OSまたは復旧モードで更新を受ける。sendfirmによる転送と、その後の起動ロードを説明している。Sについて通常OSからの更新はフォーマットを伴わず、復旧モードへの所定の操作はHDDをフォーマットすると記載されている。これをTのボタン操作・データ保持の保証へ流用しない。
- **BIN image length:** Wikiはヘッダー長が実データ長と一致しない場合があり、flash/RAMの分類に使われるとの筆者の推測と、16MBを超える値を使うという目安を記載している。この数値はTで検証された閾値ではない。取得済みbeastpatcherの特定値0xCC0CD8（16MiB未満）とも異なるため、Wikiの目安とソースの値を万能な規則として統合せず、Tの領域分類を追う必要がある。
- **同じパッケージ構成:** S 1.2の公式更新展開物もnk.bin/recovery.bin/pmcboot_secure.bin。今回Tで見つかった構成との類似を裏付けるが、同一のアドレスや判定処理を意味しない。
- **ハードウェア比較:** Sはi.MX31L、WM8978、MC13783、64MiB相当のRAMを記載。Tにはmx31/IPU/WM8978/atlas系ドライバー名があるため、S解析資料を比較に使う合理性がある。ただしドライバー名から実機の正確な部品・配線・RAM容量までは確定できない。
- **追加の参照先:** 保存HTMLにはGigabeatSOriginalLoader、更新USBログWpdMon_update_gigabeat_S.txt、boot_sequence.TXTへのリンクがある。今回はリンク先本文を未読で、Tへ適用できる内容とはまだ判断していない。

保存ページの表示改訂はr85、2025-04-05。この保存版だけで各発見がいつなされたかやT側の探索状況を確定できない。今回の2候補の評価は変わらず、S方式の解釈とflash/RAM分類を優先して検証すべき理由が補強された。

'''
t=t.replace('## 成果物と再現',addition+'## 成果物と再現');p.write_text(t,encoding='utf-8')
p=Path('analysis/historical/report.md');t=p.read_text(encoding='utf-8-sig');t+='''

## 保存HTMLによる追加確認（2026-10-05）

ユーザー提供のGigabeatSInfo保存HTMLを読めた。従前の「本文未読」は初回Web取得時の状態で、S Wikiについて解消済み。T議論は依然未読。S Wikiはmknkbootによる署名回避、通常OSまたは復旧モードでの更新、BINヘッダー長がflash/RAM分類に影響するという説明を含む。16MB超という目安はSページ筆者の説明であり、Tの確定値ではない。詳しい照合と制約は `../REPORT.md` の追加確認節を参照。
''';p.write_text(t,encoding='utf-8')
p=Path('analysis/historical/read_saved_html.py');t=p.read_text(encoding='utf-8-sig');t=t.replace('from pathlib import Path','from pathlib import Path\nimport sys\nsys.stdout.reconfigure(encoding="utf-8")',1);p.write_text(t,encoding='utf-8')
print('HTML SHA256:',hashlib.sha256(src.read_bytes()).hexdigest())
print('updated analysis/REPORT.md and historical/report.md')
