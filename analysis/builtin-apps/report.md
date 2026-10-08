# ROM内の診断・テスト・ファイラー候補調査

2026-10-08。対象は展開済み更新ファームウェア `gbt_update_1_2_us/FW`。端末への追加送信・起動は行っていない。

## 結果

**十字キーだけで任意ディレクトリを操作できる既存ファイラーは、今回の更新ROMからは見つからなかった。** 開発者向け診断機能を含む `shell.exe` は存在するが、文字入力を要するテキストシェルであり、今回欲しい操作環境とは合わない。`RCApp.exe` は名前に反して診断ツールではなく Rhapsody Channels の音楽再生アプリである。

一方、工場・開発用の可能性がある **`qtk.exe` の自動起動登録**が残っている。ただし実体はこの更新パッケージに含まれない。名称から品質検査ツールなどを連想できるが、目的・操作方法・実機ストレージ上の有無はいずれも未確認であり、テストアプリが実在すると断定はできない。

## EXE一覧

通常ROM (`nkbin_dump`) のEXEは13本。

| ファイル | バイト数 | 確認した用途・根拠 | ファイラーとしての評価 |
|---|---:|---|---|
| device.exe | 2,056 | DEVMGR.StartDeviceManager をインポート | OSデバイス管理 |
| filesys.exe | 215,716 | AFS・レジストリ・ObjectStore管理API | OSファイルシステムサービス |
| gwes.exe | 724,116 | ウィンドウ・入力・GDIのOS管理 | OS GUIサービス |
| mstransfer.exe | 67,080 | PMC msTransfer、MTPメディア整理API | メディア転送サービス。任意ファイル操作UIの証拠なし |
| nk.exe | 301,728 | CEカーネル | アプリ候補外 |
| pmcshell.exe | 377,004 | PmcShell、メディアライブラリ、再生・設定UI | 端末の通常メディアUI。任意ファイラーの証拠なし |
| pmcstart.exe | 20,144 | 起動画面・デスクトップ・電源管理API | 起動管理 |
| Podcast.exe | 93,612 | XConfigで wireless download 登録 | PodcastダウンロードUI |
| RCApp.exe | 74,608 | RhapsodyChannels、RhDb_* API、楽曲・購入UI | Rhapsody音楽UI |
| shell.exe | 68,744 | Windows CE Shell、診断コマンドのヘルプ | 文字入力式診断シェル |
| tsbFRUP.exe | 10,408 | CEScript、コピー・EXE実行コマンド | 起動時スクリプト。対話ファイラーではない |
| tsbStart.exe | 24,020 | WLAN・Rhapsody状態監視、起動通知 | Toshiba起動・状態管理 |
| WiFiSet.exe | 71,776 | XConfigの wireless power/network settings/MAC address | 無線設定UI |

Recovery ROM (`Rec_dump`) は `device.exe`, `filesys.exe`, `gwes.exe`, `nk.exe`, `pmcrecover.exe`, `shell.exe` の6本。`pmcrecover.exe` は `PMC//MtpAttach` と `PMC//MtpDetach` の文字列を持つ復旧画面候補で、任意ディレクトリ列挙・ファイル操作UIの根拠は得られていない。通常版とRecovery版の `shell.exe` はともに68,744バイトで同じ診断コマンド群を含む。

## shell.exe の診断機能

通常版のファイルオフセットで、以下のヘルプ文字列を確認。

- `Windows CE>` プロンプト、`Welcome to the Windows CE Shell. Type ? for help.`
- `gi`: プロセス・スレッド・モジュール・システム情報。
- `mi`: カーネルメモリ・メモリマップ。
- `win`: ウィンドウ一覧。
- `zo`: デバッグゾーン。
- `run <filename>`: バッチファイルからコマンド実行。
- `s <procname>`: プロセス起動。
- `dd` / `df`: メモリ表示・ファイル保存。
- `log` / `prof` / `memtrack` / `lmem`: CEログ・プロファイル・メモリ追跡。

インポートには Toolhelp のプロセス/スレッド/モジュール列挙、`CreateProcessW`, `ReadFile`, `WriteFile`, `GetProcAddressW` がある。末尾には `_getstdfilex` と `OutputDebugStringW` の動的参照文字列がある。通常GUIの `RegisterClassW`, `CreateWindowExW`, `GetMessageW`, `DrawTextW` はインポートされていない。

これらはテキスト診断シェルという判断を支持する。ただし端末での入力先・出力先・KITL経由などの利用可否は未検証。CEScriptの `app` は引数を渡さないので、バッチ起動への接続も別途検証が必要。

## qtk.exe の起動登録

通常ROM `default.fdf` の該当箇所を確認した。

| フィールド | ファイルオフセット | 値 |
|---|---|---|
| Launch85 | 0x2d0fa付近 | `\Hard Disk2\firmware\qtk.exe` (文字列開始0x2d10c) |
| Depend85 | 0x2d0dc | 二進データ `50 00` = 80 |
| Launch90 | 0x2d0a6 | `pmcshell.exe` |
| Depend90 | 0x2d088 | 二進データ `55 00` = 85 |
| Launch80 | 0x2d16e | `pmcstart.exe` |

Recovery ROMにも同一パスがあり、文字列開始は0x13558。`Launch85` は通常版0x2d0fa、Recovery版0x13546（直前の `3a 00` は値データ長で、文字列には含めない）。

更新パッケージ全体のファイル名検索で `qtk.exe` 本体は見つからなかった。DLLや他EXEにも `qtk` の文字列参照を見つけていない。工場時にストレージへ別途配置したツールの登録だけが残った可能性はあるが推測である。実機の現在の `\Hard Disk2\firmware` を列挙すれば、この不明点を解消できる。

`pmcshell.exe` が85への起動依存を持つため、今回のファイラーを単に `qtk.exe` と改名して常駐起動させるのはまだ適切ではない。SignalStartedを含む起動管理との整合が必要になる。確認済みのCEScript経由で別名EXEを起動する方が、まず操作環境を検証しやすい。

## キー操作GUIの既存実装

`Podcast.exe`, `RCApp.exe`, `WiFiSet.exe` は `GBCommon.dll` の `CGBWnd` や `CGBListBox` 等を使用し、以下のキー処理メソッドをインポートする。

- OnReturnKeyDown / Up
- OnUpKeyDown / Up、OnDownKeyDown / Up、OnLeftKeyDown / Up、OnRightKeyDown / Up
- OnBackKeyDown / Up、OnHomeKeyDown / Up
- OnMediaPlayPauseKeyDown / Up

これは元の製品アプリがハードウェアキー操作に対応している直接の証拠。ただしC++/MFCの内部ABIに依存するクラスであるため、独自ファイラーはOSのウィンドウ・キーAPIを直接使用する構成が扱いやすい。どの物理キーがどのVK/メッセージになるかは、別途ドライバ解析と実機観測を突き合わせる必要がある。

## 調査範囲と再現

`inventory.py` で全EXEのPEインポートを解析し、coredll等のordinalをROM内DLLのエクスポート名で解決、ASCII/UTF-16LE文字列を抽出した。さらに全ROMファイルで診断・テスト・ファイラー名・EXE参照を検索した。`XConfig.0409.xml` の登録とも比較した。未使用コードや圧縮された別領域に隠れた機能までは否定しない。また更新ROMだけを対象にしており、実機データ領域にのみあるアプリは今回の調査範囲外。

ローカルの `inventory.json` と `references.json` は解析生成物で、抽出文字列全体を含む。配布不要。再生成はワークスペースから `python analysis/builtin-apps/inventory.py`。
