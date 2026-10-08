# gigabeat T キー専用レジストリエディタ

Windows CE 5 / ARM向けの `RegEdit.exe`。キー専用ファイラー `KeyFiler.exe` と同じ操作感（十字キー・戻る・Windows・再生・OK）で、端末のレジストリを閲覧・編集し、`.reg` ファイルのインポートとエクスポートを行う。マウス、タッチ、文字入力キーボードを必要としない。

## 操作

| キー | 一覧画面 |
|---|---|
| 上下 | 選択を移動 |
| 左右 | 1画面分移動 |
| OK | サブキーに入る／値の編集画面を開く |
| 戻る | 親キーへ（ルート選択では「キーを選べ」を表示） |
| Windows | 操作メニュー |
| 再生 | 一覧を再読み込み |

**Windowsキーがシェルに取られる場合、一覧の先頭項目でもう一度「上」を押すと操作メニューが開く。** 画面下部に最後に受けたキーコードを表示するので、実機のボタン対応を確認できる。F1〜F4も予備として同じ動作に割り当てている。

ファイル選択画面では、戻るが上のフォルダー、WindowsまたはEscが選択をやめて一覧へ戻る。一覧の先頭にある `* use this folder *` をOKすると、そのフォルダーを選んだことになる。

メニューは上下で選択、OKで実行、戻るで閉じる。項目は次の12個。

| 項目 | 動作 |
|---|---|
| Refresh | 一覧を再読み込み |
| Parent key | 親キーへ移動 |
| New subkey | サブキーを新規作成 |
| New value | 値を作成（型→名前→データの順に入力） |
| Edit value | 選択中の値を編集 |
| Delete key/value | 選択中のサブキーまたは値を削除（確認あり、初期値No） |
| Import .reg file | ファイル選択→確認→レジストリへ反映 |
| Export this key (.reg) | 現在のキー以下を `.reg` として保存 |
| Export all keys (.reg) | 4ルート全体を `.reg` として保存 |
| Make next boot: RegEdit | 次回起動スクリプトを `RegEdit.exe` に書き換える |
| Launch Key Filer | `\Hard Disk2\firmware\KeyFiler.exe` を起動する |
| Exit reg editor | アプリを終了する |

## 画面と編集

一覧はサブキーが先、次に値の順に並ぶ。行頭の4文字で種類を示す。`[K]` はサブキー、`SZ`・`EXP`・`MSZ`・`BIN`・`DW` は値の型（`SZ`=REG_SZ、`EXP`=REG_EXPAND_SZ、`MSZ`=REG_MULTI_SZ、`BIN`=REG_BINARY、`DW`=REG_DWORD）。未知の型は `TNN` のように型番号を16進2桁で示す。`(Default)` は名前が空の既定値。

値の編集画面は、上部に編集中の文字列、下部に文字キーパッドを出す。十字キーで文字を選び、OKで末尾に追加、戻るで1文字削除、再生で保存、Windowsでキャンセル。画面上の `OK`・`X`・`BS` も保存・キャンセル・削除として使える。

| 型 | 端末での編集 |
|---|---|
| REG_SZ | 文字キーパッド（英数字と `_-. ()`、最大1023文字） |
| REG_EXPAND_SZ | 同上。既存の日本語などは保持されるが、新規入力はASCIIのみ |
| REG_DWORD | 16進キーパッド（最大8桁、表示は `0x` を左詰めゼロで補う） |
| REG_BINARY | 16進キーパッド（最大128バイト。奇数桁のままでは保存を拒否） |
| REG_MULTI_SZ とその他の型 | 表示・エクスポート・インポートのみ。端末では編集しない |

値の保存時は `RegSetValueExW` の後に `RegFlushKey` を呼ぶ。フラッシュだけが失敗した場合は値自体は反映済みで、`Saved, but flush failed: N` と表示する。

## .reg の形式

エクスポートは UTF-16LE のBOM付き、ヘッダ `REGEDIT4` で書く。PC側のエディターや Windows のレジストリエディターでも読める。インポートはUTF-16LE（BOMあり）、UTF-8（BOMあり・なし）、ASCIIを受け付ける。

| 値 | 書き方 |
|---|---|
| REG_SZ | `"名前"="文字列"`（`\` と `"` はエスケープ。制御文字を含む場合は `hex(1)`） |
| REG_EXPAND_SZ | `"名前"=hex(2):...`（型を保つため。文字列としては書かない） |
| REG_DWORD | `"名前"=dword:0000002A` |
| REG_BINARY | `"名前"=hex:01,02,03` |
| REG_MULTI_SZ | `"名前"=hex(7):...` |
| その他 | `"名前"=hex(N):...`（Nは型番号） |

名前が空の値は `@=` で書く。`hex:` の行末が `\` の場合は次行へ継続する（Windowsが長い値を折り返す形式）。`;` で始まる行と空行は無視する。

インポートは上書きマージである。ファイル中の各キーを `RegCreateKeyExW` で作成し、値を `RegSetValueExW` で設定する。存在しない値は追加され、同名の値は置き換わる。**値の削除やキーの削除は行わない。**

## 端末へ送信

作業フォルダーで次を実行する。最初の行は端末に接続しない計画確認。

```powershell
.\tools\ce-regedit\deploy.ps1 -DryRun
.\tools\ce-regedit\deploy.ps1
```

配布ZIPを展開した場合は、そのフォルダーで `powershell -ExecutionPolicy Bypass -File .\deploy.ps1 -DryRun`、続いて `powershell -ExecutionPolicy Bypass -File .\deploy.ps1` を実行する。ExecutionPolicy指定はこのプロセスだけに適用し、PCの設定を永続変更しない。

既定は機器番号0、ストレージID `s10001`。別の場合は `-Device` と `-Parent` を一覧に合わせて指定する。VID0930/PID001Dのgigabeat Tだけを対象にする。EXE、CEScriptの順にFirmware形式で送信し、ベンダー操作0x9204を発行する。送信名は `RegEdit.exe`、`CEScript`。

**送信後はUSBを外して起動後の表示を確認する。** これまでの検証ではUSB抜線直後に自動再起動した。自動再起動がなければ通常の方法で再起動する。通信エラーが出た場合、すでに送信されている可能性があるため盲目的に再送しない。

`-NoBootScript` を付けると `RegEdit.exe` だけを送り、既存のCEScript（通常はファイラーを指す）を残す。ファイラーを常用の入口にして、レジストリエディタは必要なときだけファイラーの `Run selected EXE` から起動したい場合に使う。**この経路は実機未検証。**

### 起動スクリプトの扱い

ファイラーと同じ規則で動く。起動時に `\Hard Disk2\firmware\CEScript` が無ければ `RegEdit.exe` を指すスクリプトを作り、既にあればそのまま残す（`Existing CEScript kept` と表示）。`Make next boot: RegEdit` を選ぶと、既存スクリプトを消してから書き直す。書き込みは一時ファイル `RegEdit.CEScript.tmp` に全量を書き、FlushFileBuffers・CloseHandleの成功後にCEScriptへ移動する。失敗時は画面上部に `boot script ERROR`、成功時は `next boot: ready`、既存スクリプト保持時は `CEScript exists` を表示する。

ユーザーの実機確認では、起動されたアプリが終了すると純正ファームの起動が自動的に続く。`Exit reg editor` はそのまま終了し、次回用CEScriptは残す。次回の自動起動を止めたい場合はCEScriptを削除してから終了する。

## .regファイルの端末への置き方

インポートする `.reg` は、端末内の好きなフォルダーに置いてから `Import .reg file` のファイル選択で辿る。MTPツールで送る場合は、ファイラーと同じくFirmware形式ではなく通常形式で送る。

```powershell
.\tools\mtp-sender\dist\mtp-send.exe send --device 0 --parent '<送信先ID>' `
  --file .\tools\ce-regedit\samples\example.reg --name example.reg `
  --format generic --verify --log .\regedit-transfer.jsonl
```

配送先の内部パスはFirmware形式ほど特定できていない。ファイル選択画面は `\` から全ドライブを辿れるので、置かれた場所を探して選ぶ。`Export` はファイル選択で決めたフォルダーへ書き出す。同名ファイルがあれば `-1`、`-2` と番号を足し、既存ファイルを上書きしない。

## 安全性と注意

レジストリは端末の起動構成や `qtk.exe` の自動起動登録を含む領域である。編集を誤ると起動しなくなる可能性がある。作業前に `Export all keys (.reg)` で全体を保存し、PCへダウンロードしておく。

削除は確認ダイアログで初期値No、確定には左右でYesを選んでOKを押す。既定値の値名は `(Default)` と表示する。読み取り専用属性の判定やROM領域の保護はレジストリには無いため、ファイラーのような属性による拒否は行わない。

**Windows CE の `RegDeleteKeyW` はサブキーごと削除する実装が知られている。** 今回のエミュレーションは再帰削除として模擬しており、実機での挙動は未確認である。確認ダイアログの説明文もその前提で表示する。

## 制限と検証

1キーあたり最大512項目、キーパス最大259 UTF-16文字。項目が多いと上限を表示する。値のエクスポートは64KiBまでで、それより大きい値は `; skipped value (read error 234)` とコメントして飛ばす。インポートの1行は16383文字まで、16進データは64KiBまで。端末上で編集できるREG_BINARYは128バイトまで、文字列は1023文字まで。

キーの改名、サブツリーのコピー、`.reg` 内のキー削除命令（`[-HKEY...]`）、引用符付きキー名、ANSI(CP932)の上位バイトは未対応。`.reg` のインポートはマージのみで、事前の自動バックアップは行わない。

CE公式の構造体サイズをコンパイル時に照合。53個のCOREDLL APIを展開済み実機ファームウェアのexport序数と照合し、ARMv4のPE32（Machine0x1C0、CE subsystem9）を生成する。エミュレーションはWindows CEのローダー・実レジストリ・実ファイルシステム・実画面を代替する限定検証であり、実機確認と区別する。

レジストリAPIの引数個数は `nkbin_dump/coredll.dll` のARMコードから逆算して照合した。プロローグのpush量とフレーム確保量からスタック引数の開始位置を求め、実装が読み書きする最大オフセットと突き合わせる。`RegCreateKeyExW` は5個、`RegEnumValueW` と `RegEnumKeyExW` は4個、`RegQueryValueExW` と `RegSetValueExW` は2個、`RegOpenKeyExW` と `RegQueryInfoKeyW` はそれぞれ1個と8個のスタック引数を実際に使っており、`ce_abi.h` の宣言（9・8・8・6・6・5・12引数）と一致した。`check_abi.py` で再確認できる。

2026-10-09: 実ARMコードを2つのロードアドレスで実行する25検証×2配置の50検証が成功。起動時のCEScript生成、ルート選択、キー移動、4型の値プレビュー、DWORD編集、文字列編集、編集キャンセル、サブキー作成、値作成、削除確認の初期No、値削除、キー削除、UTF-16の `.reg` 取り込み（dword/hex/hex(2)/行継続）、ANSIの取り込みとエラー表示、キー単位と全体のエクスポート、上書き回避、既存CEScript保持、次回起動の書き換え、Key Filer起動、フォルダー選択の移動、空キーの表示、全画面（一覧・メニュー・編集・型選択・ファイル選択）の描画をCE APIスタブで確認した。描画はアプリが `DrawTextW` へ渡す文字列そのものを検査している。**実機への送信と実機確認はまだ行っていない。**

## ビルド

```powershell
python tools/ce-regedit/build.py
python tools/ce-regedit/test_emulation.py
python tools/ce-regedit/check_abi.py
```

LLVM/Clangはユーザー承認の上、公式LLVM 23.1.3を `tools/toolchain` に展開したものを既定で使う。システムへのインストールやPATH変更は行っていない。ビルドにはclang.exeとld.lld.exeを使用し、CE SDK・CRT・外部ライブラリを実行ファイルへ組み込まない。Python検証は既存のpefile/capstone/unicornを使用する。

`build.py` は作業フォルダーの `gbt_update_1_2_us/FW/nkbin_dump/coredll.dll` を読み、宣言したAPIが実ファームウェアに存在することを確認する。場所が違う場合は `--coredll`、コンパイラは `--llvm` で指定できる。

取得元: [LLVM公式リリース](https://github.com/llvm/llvm-project/releases/tag/llvmorg-23.1.3)。Windows x64 `.tar.zst` のSHA-256: `7e69dc07a4536b79ff24a651a2611990bf8eaab17ea560f1092707c4f31ba01d`（GitHub配布メタデータと照合）。

CEのレジストリAPI: [RegOpenKeyEx](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms891958(v=msdn.10))、[RegQueryValueEx](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms892008(v=msdn.10))、[RegSetValueEx](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms892014(v=msdn.10))、[RegDeleteKey](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms891947(v=msdn.10))。既存アプリ調査は[レポート](../../analysis/builtin-apps/report.md)を参照。
