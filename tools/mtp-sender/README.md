# gigabeat検証用 MTP Sender

Windowsの標準WPD APIで、ファイルをMTP機器へ送信・機器からPCへダウンロードするコマンドラインツール。送信時の名前・親オブジェクト・形式を指定できる。外部ライブラリや独自USBドライバーは不要。

実行ファイル: `dist/mtp-send.exe`（v1.1、Windows x64、C++ランタイム静的リンク）。Windows 10/11を想定。2026-10-08、接続済みgigabeat Tで機器認識・一覧取得・公開ロゴのダウンロードを確認した。今回端末への送信は行っていない。Firmware形式の配送先は未検証。

「任意ファイル」はファイル内容を加工せず送るという意味で、機器やWindows MTPドライバーがすべての形式・親を受理する保証ではない。WPDのオブジェクトIDとCE内部の `\Hard Disk2\firmware` のようなパスは別物。

## 最初の確認

PowerShellでこのフォルダーへ移動する。

```powershell
.\dist\mtp-send.exe devices
.\dist\mtp-send.exe ls --device 0
```

既定出力はUTF-8の日本語表示。機器番号（`[0]`等）または完全なIDを`--device`へ指定する。従来のJSON Linesが必要なスクリプトでは`--json`を付ける。`--log`の保存内容は常にJSON Lines。複数機器がある場合は名前を確認して選ぶ。接続し直すとindexやオブジェクトIDが変わり得る。

`ls`の初期親は`DEVICE`（列挙の起点）。返されたストレージの`id`を指定して階層をたどる。

```powershell
.\dist\mtp-send.exe ls --device 0 --parent '<lsで取得したストレージID>'
.\dist\mtp-send.exe inspect --device 0 --object '<調べたいID>'
```

送信先`--parent`には、列挙したストレージまたはフォルダーのIDを使う。ローカルのパス文字列は指定しない。機器によってはfirmwareフォルダーを公開せず、更新ファイルの形式と名前によって内部配送する。

## 機器なしで試す

```powershell
.\dist\mtp-send.exe send --device 0 --parent '<送信先ID>' `
  --file .\samples\probe.txt --name probe.txt --format generic --dry-run
```

ドライランはローカルファイルを読み、サイズ・SHA-256・送信プロパティを出力する。COM初期化や機器への接続は行わない。`--device`や`--parent`の実在確認は行わない。

## 実際の送信

```powershell
.\dist\mtp-send.exe send --device 0 --parent '<送信先ID>' `
  --file .\samples\probe.txt --name probe.txt --format generic `
  --verify --log .\transfer.jsonl
```

`--verify`はCommit後に機器のデフォルトリソースを読み戻し、サイズとSHA-256を照合する。読戻し非対応や配送後にファイルを隠す機器では失敗する場合がある。`committed`イベント後に検証が失敗しても転送済みファイルは残る。成功は「ファイルを受け渡した」ことを示し、コード実行の成功を示さない。

## 端末からダウンロード

`ls`で取得したファイルIDと、PC側の新しい保存ファイル名を指定する。フォルダーの一括取得ではなく、1ファイル単位の取得。

```powershell
.\dist\mtp-send.exe download --device 0 --object '<ファイルID>' --output .\saved.bin
# 実機確認時の例。IDは接続し直すと変わる可能性がある。
.\dist\mtp-send.exe download --device 0 --object oB000005 --output .\DevLogo.fil
```

## 隠れたオブジェクトの走査

`ls` は端末が公開しているオブジェクトだけを返す。端末は内部にもっと多くのオブジェクトを持っており、オブジェクトIDを直接指定すれば問い合わせられる。`scan` はそのIDを範囲で走査し、`tree` は見つかったオブジェクトを子孫までたどる。

```powershell
# 端末に接続せず、走査範囲だけを確認する
.\dist\mtp-send.exe scan --device 0 --prefix 0xB000000 --count 16 --dry-run

# 0xB000000..0xB000FFF を走査してログに残す
.\dist\mtp-send.exe scan --device 0 --from 0xB000000 --to 0xB000FFF --log .\scan-file.jsonl

# 名前に含まれる語で絞り込む
.\dist\mtp-send.exe scan --device 0 --from 0x8000000 --to 0x8000FFF --name firmware

# 見つけた親IDから子孫をたどる
.\dist\mtp-send.exe tree --device 0 --parent o80000D3 --depth 3 --limit 500
```

オブジェクトIDはWPDのMTPドライバがハンドルを16進で表したもの (`o80000D3` など)。`--from`/`--to` は10進と `0x` 付き16進の両方を受け付ける。`--count` は `--prefix` と組み合わせて使う。`--dry-run` は端末に接続せず予定だけを表示する。

走査結果は `--json` と `--log` に対応する。`--log` のJSON Linesは [tree_report.py](tree_report.py) でツリー表示・パス一覧・ハンドル統計に変換できる。

```powershell
python .\tree_report.py --stats .\scan-folder.jsonl .\scan-file.jsonl
python .\tree_report.py --name nk .\scan-file.jsonl
```

### 2026-10-09 実機で確認したこと

gigabeat T (VID0930/PID001D) を接続した状態での結果。

| 項目 | 結果 |
|---|---|
| ストレージ | `s10001` の1つのみ。`s10002` 以降は存在しない |
| `ls` が返すルート | 6件 (Music, Albums, apps, DevIcon.fil, DevLogo.fil, WMPInfo.xml) |
| ID走査で見つかるオブジェクト | 2830件 (フォルダー251、ファイル2402、画像177) |
| 例 | `apps\MioAutoRun\Programs` 配下に約100アプリ、`Backup`、`Registry`、`Skin`、`Windows` など |
| 隠れたオブジェクトのダウンロード | 端末が取得要求を失敗させる (`0x80004005`)。取得できるのは公開オブジェクトだけ |
| `nk.bin` / `firmware` / `CEScript` / `KeyFiler.exe` | ID走査の範囲内には存在しない |

**内部ディスク (`\Hard Disk\`) はMTPに公開されていない。** このストレージは端末が管理するメディア領域で、PCからMTPで入れた内容 (MioPocket一式など) がそのまま入っている。端末自身のOSやファームウェアのファイルはこの領域に無く、IDを走査しても見つからない。隠れたオブジェクトは名前とサイズまでは見えるが、データ本体は端末側が返さない。

端末は読み取り専用で開く。既存の保存先は上書きしない。保存先フォルダーは先に作成する。途中データは同じフォルダーの一時ファイルへ書き、サイズ照合後に最終名へ移動する。エラー・サイズ不一致・Ctrl+Cでは一時ファイルを削除する。完了時はサイズとSHA-256を表示する。電源断やプロセス強制終了では`.mtp-download-*.partial`が残る場合がある。

MTPで公開されないファイルやCE内部の任意パスを直接読む機能ではない。

```powershell
# 機械向け出力は明示指定
.\dist\mtp-send.exe ls --device 0 --parent s10001 --json
.\dist\mtp-send.exe download --device 0 --object '<ファイルID>' --output .\saved.bin --json --log .\download.jsonl
```

通常の一覧表示例:

```text
[ファイル] DevLogo.fil
  ID: oB000005
  サイズ: 3729 バイト
```

## 形式コードの指定

| `--format` | WPDへ渡す形式 |
|---|---|
| 省略 / `generic` / `unspecified` | MTP Undefined 0x3000 |
| `firmware` / `0xb802` / `47106` | Firmware 0xB802 |
| `0xNNNN` / 10進数 | 指定した16bit MTP形式コード |
| `{GUID}` | 指定GUIDをそのまま使用 |

全送信でcontent typeは`WPD_CONTENT_TYPE_GENERIC_FILE`。形式コードは `{XXXX0000-AE6C-4804-98BA-C57B46965FE7}` に変換して`WPD_OBJECT_FORMAT`に渡す。ドライバーがコードを変更せずUSBへ送ったことまでは、実機の通信観測なしでは確認できない。

Tの受信解析には0xB802、親ハンドル、ファイル名による配送の分岐がある。2026-10-08にストレージ直下へFirmware形式でCEScriptと検証EXEを送信し、両方の転送確定が成功した。USBを抜いた直後に端末が自動再起動し、ユーザーがEXEの成功ダイアログを確認した。内部の最終ファイルの読み戻しは未検証。

```powershell
# Firmware形式の計画を確認する。実送信する場合は --dry-run を外す。
.\dist\mtp-send.exe send --device 0 --parent '<送信先ID>' `
  --file .\samples\probe.txt --name probe.txt --format firmware --dry-run
```

通常の`send`は受信先IDやファイル名を明示して送信し、再起動APIを発行しない。ただしFirmware形式やnk.bin等の名前を機器が更新命令として扱う場合、**機器側の処理が起動する可能性がある**。Firmware配送では機器側が隠れた同名ファイルを置き換える場合もある。

## CEScriptと検証EXEの一括送信

`send-cescript`はT専用（VID0930/PID001D）。入力を両方確認し、同じWPD接続でEXE、CEScriptの順にFirmware形式で送信する。EXEの送信名は既定で`CodexProbe.exe`、`--name`で変更可能。スクリプトの送信名は`CEScript`。CEScript内の実行パスもEXEの送信名に合わせる。

```powershell
.\dist\mtp-send.exe send-cescript --device 0 --parent s10001 `
  --exe ..\ce-probe\generated\CodexProbe.exe `
  --script ..\ce-probe\generated\CEScript --dry-run
```

最後にT固有のベンダー操作0x9204を発行する。更新キューがある経路では配送と再起動を伴い、キューが空ならOKを返してこのハンドラでは再起動しない。ストレージ直下の特殊経路ではSendObject完了時に即配送し、再起動待ちフラグを立てる処理を確認した。2026-10-08の送信では0x2001が返り、USB接続中は動作がなく、USBを抜くと自動再起動して成功ダイアログが出た。**OK応答だけではEXE実行成功を判定できない**。CEScriptの処理は起動時なので、送信後はUSBを外し、起動後の端末表示を確認する。再送より先に実行結果を確認する。0x9204の必要性とUSB切断から再起動に至る全呼出経路は未確定。

Firmwareの特殊オブジェクトは名前・サイズが公開されず、読み戻しもできない可能性がある。`--verify`は読み戻し可能な場合の追加検査であり、失敗しても転送済みファイルが消えるわけではない。解析根拠と実機結果は[送信記録](../../analysis/updater/cescript-send-notes.md)を参照。

## 動作とエラー

- 親内に同名オブジェクトが見つかれば拒否する。削除して置換する機能は搭載していない。隠れた内部ファイルの存在や、同時に他クライアントが作るファイルまでは検出できない。
- ファイル名にパス区切り・制御文字・DOS予約名・末尾ドット/空白は使えない。最大254 UTF-16単位。日本語名・空ファイルもドライランで検証済み。
- ファイルは読み取りで開き、転送前後のハッシュを確認してからCommitする。チャンク転送と部分書込みを扱うため、ファイル全体をメモリーに載せない。
- Ctrl+Cで処理を中止する。進行中のドライバー呼出しが戻るまで待つ場合がある。確定前の失敗はRevertを試み、結果を記録する。機器が実際に取消したことまで保証しない。
- Commit失敗は`commit_uncertain`として記録する。通信断では端末の状態が不明なので、自動再送せず機器一覧を確認する。
- `--log`はUTF-8 JSONLを追記する。入力ファイル自身や同一ファイルのハードリンクをログ先に指定すると拒否する。
- 終了コード: 0=成功、1=転送/機器/その他の失敗、2=引数の誤り。HRESULTもJSONに出す。

`0x80070005`はアクセス拒否、`0x80070032`等は未対応機能の可能性があるが、原因はドライバー・機器ごとに異なる。WPDに見えない場合はWindowsのMTP機器認識を確認する。今回の接続済みgigabeat Tは認識できたが、別機種や別環境での動作は未確認。

## ビルドとテスト

既存のVisual Studio 2022 C++ Build Tools（Community等も可）とWindows 10/11 SDKを使う。ビルドスクリプトはインストールやネットワーク取得を行わない。

```powershell
.\build.ps1 -Test
python .\test_cli.py
```

- `transfer-tests.cpp`: 実際の書込ループをIStreamテスト実装で確認。部分書込、0バイト/過大応答、HRESULT失敗、取消、バッファ上限、SHA-256の8ケースに加え、ダウンロードの11ケース（部分読み取り、空、エラー、サイズ違い、上書き拒否、取消と一時ファイル清掃等）。
- `test_cli.py`: 全send/send-cescriptを`--dry-run`に固定した28テスト。サイズ/ハッシュ、UTF-8/日本語/空/バイナリ、形式、境界値、不正引数、ログと入力保護、人間向け表示、ダウンロード事前拒否、一括送信の順序と計画を検査。
- 実機の`gigabeat_T Series`で公開ストレージと一覧を取得。`DevLogo.fil`の3,729バイトをダウンロードし、展開済み公式ファームウェアの同名ファイルとSHA-256が一致した（`7ce585bfb056dc1ca2ccf5f3b2c7bfae629f9f23d7cf01b5f1646c711cbb5772`）。
- Firmware形式で検証EXE（3,072バイト）とCEScript（64バイト）を実送信し、CreateObject/Write/Commitが成功。両方とも特殊ID`oFF00000`を返した。0x9204は0x2001を返した。USB抜線直後の自動再起動後にユーザーが成功ダイアログを確認し、CEScriptからのEXE起動とマーカー書き込みが実機で成功。

WPDのrawコマンド拡張は公式にvendor opcode向けで、標準SendObjectInfo/SendObjectを直接通せる保証を確認できなかった。ファイル転送は通常WPD経路、0x9204のみベンダー拡張経路を使用する。根拠と公式資料は[protocol-notes.md](protocol-notes.md)。
