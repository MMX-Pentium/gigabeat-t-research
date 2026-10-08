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

Tの受信解析には0xB802やファイル名による配送の分岐がある。ただし0xB802を指定すれば必ずCEScriptの配送経路へ入るとは未確定。まず無害な`probe.txt`で形式ごとの受理・配送を確認する。

```powershell
# Firmware形式の計画を確認する。実送信する場合は --dry-run を外す。
.\dist\mtp-send.exe send --device 0 --parent '<送信先ID>' `
  --file .\samples\probe.txt --name probe.txt --format firmware --dry-run
```

このツールは受信先IDやファイル名を明示して送信する。自動的な機器再起動・フォーマット・既存オブジェクト削除は行わない。ただしFirmware形式やnk.bin等の名前を機器が更新命令として扱う場合、**機器側の処理が起動する可能性がある**。ソフトが再起動APIを呼ばないことと、端末が再起動しないことは同じではない。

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
- `test_cli.py`: 全sendを`--dry-run`に固定した既存19テストと人間向け表示・ダウンロード事前拒否の追加テスト。サイズ/ハッシュ、UTF-8/日本語/空/バイナリ、形式、境界値、不正引数、ログと入力保護。
- 実機の`gigabeat_T Series`で公開ストレージと一覧を取得。`DevLogo.fil`の3,729バイトをダウンロードし、展開済み公式ファームウェアの同名ファイルとSHA-256が一致した（`7ce585bfb056dc1ca2ccf5f3b2c7bfae629f9f23d7cf01b5f1646c711cbb5772`）。
- 端末への書き込みは今回行っていない。CreateObject/Write/CommitとFirmware形式配送は今回未検証。

WPDのrawコマンド拡張は公式にvendor opcode向けで、標準SendObjectInfo/SendObjectを直接通せる保証を確認できなかった。今回は通常WPD経路のみ搭載。根拠と公式資料は[protocol-notes.md](protocol-notes.md)。
