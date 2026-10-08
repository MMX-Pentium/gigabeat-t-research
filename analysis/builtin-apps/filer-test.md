# キー専用ファイラーの作成・投入記録

2026-10-08。更新ROMの内蔵アプリ調査で汎用キー操作ファイラーが見つからなかったため、独自のCE/ARMアプリを作成した。[操作方法](../../tools/ce-filer/README.md)。

## ファイルと投入

| ファイル | バイト数 | SHA-256 |
|---|---:|---|
| KeyFiler.exe | 293376 | `ffdbdd3bbc611a2c64d082a71f40cb856a0d22994396065d9b8da19a346ddf26` |
| CEScript | 62 | `a0abeadfc10326cd9d75cac8d05c5f64d3df4df8ed848cc4d6bb6ff2da870ef1` |

`send-cescript --name KeyFiler.exe` によりストレージ直下 `s10001` へFirmware形式で投入。EXE→CEScriptの順。両方のCreateObject/Write/Commitが成功、IDは特殊オブジェクト `oFF00000`。最後の0x9204は0x2001。USB抜線後、ユーザーが「表示され、キーで操作できる」と回答し、実機の起動・表示・キー操作を確認できた。

起動スクリプトはASCII/BOMなし/CRLF:

```text
AC_OFFLINE_FRUP_START
app:\Hard Disk2\firmware\KeyFiler.exe
```

## キーの静的根拠

`pmc_keybd.dll` のキーマトリクス→VK配列 VA0x01ece130:

```text
25 26 28 27 00 08 0D B3 24 00 AF AE B1 00 B0 00
```

VA0x02f21a34でliteral0x02f21a8cを読み、0x02f21a4cで配列からVKを取得する。0x02f22f5c〜0x02f22f70からラッパー0x02f232f4へ押下・離しイベントを渡す。0x02f2345c→thunk0x02f236e0→COREDLL ordinal833 `keybd_event`。アプリは標準WM_KEYDOWN/WM_SYSKEYDOWNを使用する。

戻る=0x08、OK=0x0D、再生=0xB3、Windows=0x24を候補として対応した。VK配列の存在とイベント経路は確認済みだが、各物理ボタンとの同定は実機確認が必要。Windowsキーはシェルに先取りされる可能性があるため、一覧の先頭で上を押してメニューを開く代替操作も実装。

画面の幅・高さはGetSystemMetricsで取得し、行数を動的計算する。レジストリには240×320と320×240の両スキームがあり、静的情報だけで実機方向を固定しない。

## 検証

- ClangのARMv4 freestanding Cでビルドし、コンパイル時にCE構造体サイズをassert。
- 38個のCOREDLL import序数を展開済みROMと照合。
- PEのHIGHLOW relocationを実適用し、ImageBase0x10000/0x210000でARMコードをUnicorn実行。
- 各配置12ケース、計24通過。一覧sort、上下左右境界、親子移動、キーイベント、再生更新、EXE起動・ハンドル解放、非EXE拒否、CopyFile上書き拒否、改名衝突拒否、削除No初期→Yes確認、ROM/読み取り専用拒否、画面寸法取得。
- 転送ツールの19単体テスト、28CLIテストが成功。ファイラー用の送信名をドライランで確認。

CE APIとファイルシステムはエミュレーション用スタブ。実機では表示・キー操作をユーザーが確認した。全ボタンのVK対応や日本語フォント、実機でのコピー・改名・削除は個別には未確認。コピーはファイル単位、フォルダー削除は空の場合だけ。端末上の操作はユーザーがメニューで指定するまで行わない。

## 更新: 次回起動用CEScriptの端末内再生成

ユーザーの要望により、ファイラー起動時にCEScriptを再配置する機能を追加。ユーザーから、アプリ終了後に純正ファームの起動が自動的に続くことが報告されたため、アプリ終了の動作は変更していない。

tsbFRUPが今回用CEScriptを読み込んで削除した後、ファイラーが次回用の同じ62バイトを生成する。一時ファイルへCreateFileW/WriteFile（部分書き込み対応）で書き、FlushFileBuffersとCloseHandleの成功後にMoveFileWでCEScriptへ配置。既存CEScriptは上書きせず保持する。画面上部にready／exists／ERRORの状態を表示する。

更新版KeyFiler.exeは294,912バイト、SHA-256 `d91d9b8c757fc995748771f9ff2b48f78d2bfb6c53abfea8a2f059def5247cf5`。EXEと同じ62バイトCEScriptを実機へ送信し、双方のCommit成功、0x9204応答0x2001を確認した。その後ユーザーが「再送なしで再びファイラーが開いた」と回答し、端末内でのCEScript再配置とPC不要の次回起動を実機確認できた。

26ケース×2ロードアドレスで52検証通過。新規14ケースはexact script bytes、部分書き込み、ゼロ／過大書込数、WriteFile失敗、Flush／Close／Move失敗、一時ファイルの片付け、ファイル作成失敗、属性アクセスエラー、既存CEScript保持、配置競合、スクリプト消費後の再生成を検証する。テスト中に不存在確認のGetLastError=2/3を持ち越す実装不具合を検出し、errorを0へリセットして修正した。修正前のバイナリは端末へ送信していない。
