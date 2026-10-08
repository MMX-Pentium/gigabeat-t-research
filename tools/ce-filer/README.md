# gigabeat T キー専用ファイラー

Windows CE 5 / ARM向けの `KeyFiler.exe`。十字キー・戻る・Windows・再生・OKで操作する。初期表示先は `\Hard Disk2\firmware`。マウス、タッチ、文字入力キーボードを必要としない。

## 操作

| キー | 一覧画面 |
|---|---|
| 上下 | 選択を移動 |
| 左右 | 1画面分移動 |
| OK | フォルダーに入る／EXEを起動 |
| 戻る | 親フォルダーへ |
| Windows | 操作メニュー |
| 再生 | 一覧を再読み込み |

**Windowsキーがシェルに取られる場合、一覧の先頭項目でもう一度「上」を押すと操作メニューが開く。** 空フォルダーでも「上」で開ける。画面下部に最後に受けたキーコードを表示するので、実機のボタン対応を確認できる。

メニューは上下で選択、OKで実行、戻るで閉じる。項目はRefresh、Parent directory、Properties、Run selected EXE、Copy file、Paste file、Rename、Delete、Exit filer。

- **コピー**: 元ファイルを選択→Copy file→コピー先フォルダーへ移動→Paste file。既存の同名ファイルは上書きしない。フォルダーのコピーは未対応。
- **名前変更**: Renameで画面キーボードを開く。十字キーで文字を選び、OKで末尾に追加、戻るで1文字削除、再生で保存、Windowsでキャンセル。画面上の`OK`・`X`・`BS`も保存・キャンセル・削除として使える。新規入力は英数字と一部記号。既存の日本語名は保持できるが、日本語文字の新規入力は未対応。
- **削除**: Deleteの後にNo/Yesを左右で選び、OKで確定。初期選択はNo。戻るでキャンセル。ファイル削除は復元用ごみ箱を使用しない。フォルダーは空の場合だけ削除する。
- **プロパティ**: ファイル名・属性・バイト数を表示。OKまたは戻るで閉じる。
- **終了**: Exit filerでアプリを閉じる。起動した別EXEを閉じると、ファイラーを再び使える想定。ただし各アプリのフォーカス動作は実機確認が必要。

ROM・読み取り専用属性の対象は名前変更・削除を拒否する。ファイル内容編集や属性解除は搭載していない。フォントは端末の既定GUIフォントを使用し、操作説明は英語。日本語ファイル名の描画は端末のフォントに依存する。

## 端末へ送信

作業フォルダーで次を実行する。最初の行は端末に接続しない計画確認。

```powershell
.\tools\ce-filer\deploy.ps1 -DryRun
.\tools\ce-filer\deploy.ps1
```

配布ZIPを展開した場合は、そのフォルダーで `powershell -ExecutionPolicy Bypass -File .\deploy.ps1 -DryRun`、続いて `powershell -ExecutionPolicy Bypass -File .\deploy.ps1` を実行する。ExecutionPolicy指定はこのプロセスだけに適用し、PCの設定を永続変更しない。

既定は機器番号0、ストレージID `s10001`。別の場合は `-Device` と `-Parent` を一覧に合わせて指定する。VID0930/PID001Dのgigabeat Tだけを対象にする。EXE、CEScriptの順にFirmware形式で送信し、ベンダー操作0x9204を発行する。送信名は `KeyFiler.exe`、`CEScript`。

**送信後はUSBを外して起動後の表示を確認する。** 先の検証EXEではUSB抜線直後に自動再起動した。自動再起動がなければ通常の方法で再起動する。通信エラーが出た場合、すでに送信されている可能性があるため盲目的に再送しない。

ファイラーは起動時に `\Hard Disk2\firmware\CEScript` を再生成し、次回の起動でも自身を実行する。最初の導入・更新以外はPCから再送する必要がない。純正ファームの起動設定は変更せず、CEScriptを端末内で維持する。

スクリプトは一時ファイル `KeyFiler.CEScript.tmp` に全量を書き、FlushFileBuffers・CloseHandleの成功後にCEScriptへ移動する。書き込みや配置に失敗すると画面上部に `boot script ERROR` と表示する。成功時は `next boot: ready`。既存CEScriptがある場合は上書きせず、`CEScript exists` と表示する。

ユーザーの実機確認では、起動されたアプリが終了すると純正ファームの起動が自動的に続く。Exit filerはそのまま終了し、次回用CEScriptは残す。次回の自動起動を止めたい場合はCEScriptを削除してからExit filerで終了する（再びファイラーを起動すると再生成する）。

## 制限と検証

1フォルダー最大512項目、パス最大259 UTF-16文字。項目が多いと上限を表示する。コピー処理中は同期処理となり、終了するまでキーに応答しない。フォルダーコピー、大きなファイルコピーの途中キャンセル、関連付けによる非EXEファイルの起動は未対応。

CE公式の構造体サイズをコンパイル時に照合。41個のCOREDLL APIを展開済み実機ファームウェアのexport序数と照合し、ARMv4のPE32（Machine0x1C0、CE subsystem9）を生成する。エミュレーションはWindows CEのローダー・実ファイルシステム・実画面を代替する限定検証であり、実機確認と区別する。

2026-10-08: 実ARMコードを2つのロードアドレスで実行する24検証が成功。一覧・キー操作・EXE起動・コピー・改名・削除確認をCE APIスタブで検証。接続実機へのEXE 293,376バイトとCEScript 62バイトの送信確定も成功し、0x9204応答は0x2001。USB抜線後、ユーザーがファイラーの表示とキー操作を確認した。コピー・改名・削除の実機確認はまだ行っていない。

同日の更新版は294,912バイト。CEScriptの再生成、部分書き込み、保存・配置失敗時の処理、既存スクリプト保持、消費後の再生成を追加し、26ケース×2配置の52検証が成功。更新版の実機送信後、ユーザーがPCから再送せず再起動してもファイラーが再び開くことを確認した。

## ビルド

```powershell
python tools/ce-filer/build.py
python tools/ce-filer/test_emulation.py
```

LLVM/Clangはユーザー承認の上、公式LLVM 23.1.3を `tools/toolchain` に展開した。システムへのインストールやPATH変更は行っていない。ビルドにはclang.exeとld.lld.exeを使用し、CE SDK・CRT・外部ライブラリを実行ファイルへ組み込まない。Python検証は既存のpefile/capstone/unicornを使用する。

取得元: [LLVM公式リリース](https://github.com/llvm/llvm-project/releases/tag/llvmorg-23.1.3)。Windows x64 `.tar.zst` のSHA-256: `7e69dc07a4536b79ff24a651a2611990bf8eaab17ea560f1092707c4f31ba01d`（GitHub配布メタデータと照合）。コンパイラの場所は `build.py --llvm <binフォルダー>` で変更できる。

CEの構造体定義: [WIN32_FIND_DATA](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms892378(v=msdn.10))、[WNDCLASS](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/aa453922(v=msdn.10))。既存アプリ調査は[レポート](../../analysis/builtin-apps/report.md)を参照。
