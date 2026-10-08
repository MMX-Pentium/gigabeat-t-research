# gigabeat Tシリーズ改造入口の検証

解析日: 2026-10-05、実機確認追記: 2026-10-08（日本時間）
対象: 作業フォルダーの `gbt_update_1_2_us`。US 1.2パッケージを解析した。実機の型番・搭載版は未確認。

## 結論

**MTPで送信したCEScriptから独自のCE/ARM EXEを実行できることを実機で確認した。BINブートローダー経路は引き続き静的解析・限定エミュレーションのみ。**

1. **S方式に似た、BINレコードによるRAM上のEBoot署名検証の上書き。** Tでも署名検証前にレコードを指定先へロードする。メモリー検証関数は常に成功を返し、個々のレコードの書き込み先をイメージ範囲内に制限する処理は追跡したループに見つからなかった。限定エミュレーションでブートローダー側のアドレスへの8バイト書き込みを確認した。
2. **起動時CEScriptによるCEアプリ実行（実機成功）。** 外部データ領域の `\Hard Disk2\firmware\CEScript` を起動時に処理し、`app` 命令が指定パスを `CreateProcessW` に渡す。Firmware形式でストレージ直下へEXE、CEScriptを送信し、0x9204発行後にUSBを抜いたところ自動再起動し、独自EXEの成功ダイアログが表示された。検証用マーカーの書き込みも成功した。再起動トリガーの正確な原因と、一般のEXEに対する認証ポリシー全体は未確定。[実機手順と証拠](updater/cescript-send-notes.md)。

CEアプリ実行の入口が確認できたため、今後は検証用アプリによるハードウェア情報収集へ進める。OS置換にはBIN経路や起動環境の追加検証が必要であり、今回の成功だけでOS置換の成立を示すものではない。現時点でS用ツールをそのままTに実行する根拠はない。

## 原本と形式

| ファイル | バイト数 | BIN image start | BIN image length | EOF entry | 非EOFレコード数 |
|---|---:|---|---|---|---:|
| NK.bin | 13,955,275 | 0x88128000 | 0x00da7d04 | 0x88129000 | 145 |
| pmcboot_secure.bin | 199,055 | 0x80000000 | 0x00032b7c | 0x80001000 | 8 |
| Recovery.bin | 1,300,171 | 0x80080000 | 0x0014384c | 0x80081000 | 20 |

3つとも先頭は `B000FF\n`。address/length/checksum各32bit + dataというWindows CE BIN構造。全レコードのデータbyte加算チェックサムが一致し、EOF後の余剰データはない。

**加算チェックサムと暗号署名は別物。** 3つともROM拡張に `cat_sig` があり、lengthは0x2540、予約長は0x2800。NKの拡張はリンクアドレス0x88dd6b54、署名データ0x88dd6b80。これは署名データの存在確認であり、証明書チェーンや署名の暗号学的検証まで行ったわけではない。

SHA-256:

- NK.bin: `d06513b83d8de19f6873648ec980be522b969ddaaa6701fb35a1ea7507090c92`
- pmcboot_secure.bin: `22acbb0365ce1b4aa52e8a4655da509bdd84b9e2579b8756a5a0944601b5213e`
- Recovery.bin: `8e29e1b34a320942e054695f084e1a82fcbef1d32f727f9d617b9bcd74e5ffc4`

BINレコードアドレス、ROM内のリンクアドレス、実行時アドレスは同一とは限らない。pmcbootではraw BINから展開PEへの差が0x08040000、Recoveryでは0x080a8000。ROMHDRのレコードとpTOCを照合した。以下のEBoot VAは展開済み `pmcboot_dump/nk.exe` のアドレス表記。

## BIN経路の証拠

ブートPEのImageBaseは0x88040000、entryは0x88041000。PDB文字列に `C:\WINCE500\platform\CHERRY\target\ARMV4I\retail\pmcboot_secure.pdb`、製品文字列に `gigabeat T Series`。Sのファイルを取り違えたものではないことを文字列上も確認した。

| 箇所 | VA | 確認内容 |
|---|---|---|
| ローダー開始 | 0x88069220 | BIN/複数領域形式の処理 |
| 領域検証呼出 | 0x88069430–0x88069448 | イメージ領域単位でコールバックを呼ぶ。T固有の領域分類は完全には解明していない |
| OEMVerifyMemory相当 | 0x88061164 | `mov r0,#1; bx lr`。アドレス・長さを検査しない |
| レコードロード | 0x8806952c–0x88069544 | 指定アドレスを0x88061178で変換し、OEMReadData相当0x8805fed4へ長さと書込先を渡す |
| チェックサム | 0x8806954c–0x8806957c | 書込後にデータbyteを加算し比較 |
| 署名コールバック | 0x880696e0–0x88069714 | レコード読込終了後に呼ぶ。失敗なら停止する |
| 署名wrapper | 0x8805fc2c | 0x88069ca0を呼び、0x8805fcacで戻り値判定 |
| 署名本体 | 0x88069ca0 | ROM拡張・署名を扱い、MinCrypt系処理へ進む |

0x88060750–0x88060760では起動設定の+0x38が非zeroの場合、コールバック変数0x880953b8へ0x8805fc2cを設定する。署名が無条件に省略されるとの主張ではない。

0x88061178はフラッシュ領域分類と再配置処理を行い、最後にアドレスへ0x20000000をORする。ブートRAM側の0x88069ca0がフラッシュ領域に分類されないという条件では、書込先は非キャッシュ別名0xa8069ca0になる。追跡したレコードループには、個別レコードが宣言image start/length内にあるかを拒否する検査はない。この組み合わせがSと同型の攻撃面になる。

### 限定エミュレーション

`emulate_loader.py` は既存のUnicornを使い、次を確認した。改変BINは生成していない。

- 実OEMVerifyMemory命令を、通常OS領域・ブート側アドレス・0/0xffffffffで実行。すべて1を返した。
- 実レコード読込ブロックと実アドレス変換関数を実行。8バイトの入力が0xa8069ca0へ届き、加算値945がヘッダーchecksumと一致した。
- RAM内に書いた `mov r0,#1; bx lr` をその別名側から実行すると1を返した。

**検証の限界:** OEMReadDataは入力供給スタブ、フラッシュ領域分類関数0x8806110cはブート側について0を返すスタブ。完全なBINファイル・USB・FAT・フラッシュ・MMU・実キャッシュ・署名wrapper全体・最終ジャンプは再現していない。これは条件付きのロード命令の検証であり、実機署名回避成功の証明ではない。

展開PEと元BINでも命令byteを照合した。署名本体VA0x88069ca0を上書きする案は関数入口8バイトを成功returnへ置換する候補であり、実機用パッチとして完成・検証したものではない。既存署名を通ると保証していない。

S用 `DISABLE_ADDR=0x88065A10` はTでは `add lr,lr,#1; subs r4,r4,#1; bne ...` 等の別処理に当たる。アドレスを流用すると別の命令を壊す。

### 実機で残る条件

- 実機搭載EBootがこのパッケージのpmcbootと同じか。パッケージ内の新EBootを解析したことと、更新受信時に走っている旧EBootを解析したことは異なる。
- MTP経由で独自BINが更新配送に入り、PC側の署名確認を独立した送信で回避できるか。
- イメージ単位の領域分類と、OSロード時の再配置値・ブートRAMマップが上記仮定と一致するか。
- 非キャッシュ別名への書込が後の命令フェッチへ反映されるか。
- Sソースが注意するimage lengthによるフラッシュ更新の分岐をT側で正しく把握できるか。

これらの確認前にpmcbootやRecoveryの改変書込みを実機へ試す段階ではない。RAMロード候補と永続ブートローダー書換えを混同しないこと。

## CEScript経路の証拠

詳しいVAと呼出関係は `updater/report.md` に記載。

- `default.fdf` に通常起動登録 `Launch78=tsbFRUP.exe`、`Depend78=02 00`。
- `tsbFRUP.exe` は `\Hard Disk2\firmware\CEScript` を読み込んでから元ファイルを削除し、メモリー内の行を実行する。
- ASCII/CRLF、`;`コメント、コロン区切り。命令はcopy/del/mkdir/rmdir/rename/app/print/reboot。
- `app` は指定パス1引数を `CreateProcessW(path,NULL,...)` に渡し、終了待ちをする。コマンドライン引数は渡さない。
- ACLineStatus=1で処理へ進む。その他は先頭タグによる続行・削除・ダイアログとAC待ち分岐がある。解析範囲でスクリプト署名検査は見つからない。
- 通常 `mtpusbfn.dll` の配送関数0x33a1c54はnk.bin/eboot.bin/recovery.binをOSPartitionへ、フォント等をFontsへ、その他をDataPartitionのfirmwareへ送る。
- `default.fdf` のDataPartitionは `\Hard Disk2`、OSPartitionは `\Hard Disk`。CEScriptパスと配送先は一致する。

2026-10-08にFirmware形式（0xB802）・ストレージ直下・EXE→CEScriptの順序・0x9204発行・USB抜線の手順で独自EXEの実行を確認した。未確認は、0x9204の必要性、全ファイル名の制約、CEカーネルの認証ポリシー全体、実機搭載版。

検証EXEはBINやフラッシュを変更せず、検証用ファイルへの固定文字列書き込みと結果表示だけを行った。CE内での実行成功は、Rockboxが既にTで動作することを意味しない。SoC・ストレージ・LCD・キー・音声などの移植作業は別に必要。

## 当時の資料との比較

[ユーザー指定mknkboot.c](https://tangled.org/tsiry-sandratraina.com/rockboxd/blob/694f929a99ae4b2b58cd6b322a7d63d74ad717ec/utils/MTP/beastpatcher/mknkboot.c) はraw URLから取得し確認できた。Sは追加BINレコードでRAM上のEBootの署名判定を上書きする。PC側verifyfirmもS 1.2/1.3 MD5に限定される。Tの署名が単に存在しないという話ではなく、検証前の書込みが弱点となる点が共通する。

[Rockbox beastpatcher.c](https://github.com/Rockbox/rockbox/blob/master/utils/MTP/beastpatcher/beastpatcher.c) にはimage lengthが小さすぎるとflashを試みる旨のコメントがある。Sの値をTに無検証で流用しない。[mtp_libmtp.c](https://github.com/Rockbox/rockbox/blob/master/utils/MTP/beastpatcher/mtp_libmtp.c) はfirmware種別・nk.binで送信している。

[GigabeatSInfo](https://www.rockbox.org/wiki/GigabeatSInfo.html) は初回のWeb取得では本文を読めなかったが、ユーザー提供の保存HTMLを追加で確認した（下記）。[指定T議論](https://www.rockbox.org/forums/index.php/topic,21443.msg157172.html#msg157172) の本文は依然未取得。「当時Tの侵入経路が探索されていなかった」とはこの調査から断定できない。公開ソース比較の詳細は `historical/report.md`。

## 追加確認: ユーザー提供のS Wiki保存HTML

2026-10-05に `C:/Users/nako2/Desktop/GigabeatSInfo _ Main _ Wiki.html` を読み、保存コピーと抽出本文を `historical/GigabeatSInfo_saved.html` / `GigabeatSInfo_saved.txt` に置いた。HTML内スクリプトは実行していない。ページ内のインストール手順は参考情報として読み、実機操作の指示として実行していない。

- **署名回避:** Wikiはmknkbootで元nk.binに独自コードを追加し、署名検証を回避する手順を明記している。取得済みCソースと今回のS方式の解釈を裏付ける。
- **転送と起動:** Sは通常OSまたは復旧モードで更新を受ける。sendfirmによる転送と、その後の起動ロードを説明している。Sについて通常OSからの更新はフォーマットを伴わず、復旧モードへの所定の操作はHDDをフォーマットすると記載されている。これをTのボタン操作・データ保持の保証へ流用しない。
- **BIN image length:** Wikiはヘッダー長が実データ長と一致しない場合があり、flash/RAMの分類に使われるとの筆者の推測と、16MBを超える値を使うという目安を記載している。この数値はTで検証された閾値ではない。取得済みbeastpatcherの特定値0xCC0CD8（16MiB未満）とも異なるため、Wikiの目安とソースの値を万能な規則として統合せず、Tの領域分類を追う必要がある。
- **同じパッケージ構成:** S 1.2の公式更新展開物もnk.bin/recovery.bin/pmcboot_secure.bin。今回Tで見つかった構成との類似を裏付けるが、同一のアドレスや判定処理を意味しない。
- **ハードウェア比較:** Sはi.MX31L、WM8978、MC13783、64MiB相当のRAMを記載。Tにはmx31/IPU/WM8978/atlas系ドライバー名があるため、S解析資料を比較に使う合理性がある。ただしドライバー名から実機の正確な部品・配線・RAM容量までは確定できない。
- **追加の参照先:** 保存HTMLにはGigabeatSOriginalLoader、更新USBログWpdMon_update_gigabeat_S.txt、boot_sequence.TXTへのリンクがある。今回はリンク先本文を未読で、Tへ適用できる内容とはまだ判断していない。

保存ページの表示改訂はr85、2025-04-05。この保存版だけで各発見がいつなされたかやT側の探索状況を確定できない。今回の2候補の評価は変わらず、S方式の解釈とflash/RAM分類を優先して検証すべき理由が補強された。

## 成果物と再現

- `bin_inventory.py`: 原本SHA-256、BINレコード、加算チェックサム、文字列抽出。
- `full_disasm.py`: 展開EBootのARM命令出力。データ/リテラルプールも含むので全行を命令として解釈しない。
- `crosscheck.py`: 重要命令の展開PEと元BIN照合。
- `rom_headers.py`: ROMHDR、cat_sig拡張。イメージ別再配置値を使う。
- `emulate_loader.py` / `emulation_results.json`: 条件・スタブを明記した限定検証。
- `updater/report.md` と逆アセンブル: 更新/スクリプト経路。
- `historical/report.md` と取得Cソース: S手法の一次資料比較。

既存Pythonと既存pefile/capstone/unicornを使用。新たなOSSツールのインストールはしていない。サンドボックス初期化エラーがあったため、解析コマンドは承認された昇格実行で進めた。ファームウェア原本や実機への書込みはしていない。
