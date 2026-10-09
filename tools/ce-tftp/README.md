# gigabeat T ルート公開TFTPサーバー

Windows CE 5 / ARM向けの `TftpServer.exe`。無線LAN経由で端末の `\` 以下（`\Hard Disk`、`\Hard Disk2`、`\Windows` など）をTFTPで読み書き公開する。**認証なし**、**起動時は画面非表示**。MTPが内部ディスクやOS領域を公開しない問題を迂回し、`\Hard Disk\nk.bin` のようなファイルを直接取得するために作った。

WiFiの初期化や接続は行わない。CE版VNCが動く環境、つまりWLANとIPアドレスが既に確立している状態を前提にする。TFTPはUDP/69番で待ち受ける。

## できること

- RRQ（読み出し）: 任意のファイルをPCへ取得する。
- WRQ（書き出し）: PCから端末の任意パスへファイルを置く。失敗・中断時は書きかけを削除する。
- ブロックサイズ交渉（RFC 2348 `blksize`、最大8192）、`tsize`、`timeout` に対応。
- **一覧はTFTP標準に無いため独自拡張を用意した。** ディレクトリ名（例 `Hard Disk`）を要求すると、その1階層の一覧を仮想ファイルとして返す。`INDEX`（または`INDEX.TXT`）を要求すると `\` 全体を再帰的に列挙した一覧を返す。一覧は `D <パス>`／`F <サイズ> <パス>` の行形式（UTF-8）。

## パス規則

- TFTPのファイル名は `\` を先頭に付けた端末パスへ対応させる。`/` と `\` は同一視する。
- 先頭の区切りは省略可。`Hard Disk/nk.bin` → `\Hard Disk\nk.bin`。
- `..` を含む要素と `:`（ドライブ指定）は拒否する。ルートより上へは出られない。
- 認証は無いので、LAN上のだれでも読み書きできる。実験用の隔離ネットワークでの使用を前提にする。

## 操作

端末に常駐するが、起動直後は画面を出さない。停止や状態確認は次のとおり。

| 操作 | 動作 |
|---|---|
| ファイラーから同じEXEを再起動 | 常駐中の状態画面を表示する |
| 戻る | 状態画面を隠す（サーバーは継続） |
| 再生 | 停止してプロセスを終了する |

状態画面には割り当てられたIPアドレス、待受ポート69、RRQ/WRQ件数、送受信バイト数を表示する。IPアドレスはUDP connectのsource選択で調べるため、WLANが未接続だと `unknown` になる。

**このEXEをCEScriptのapp命令へ直接指定しないこと。** 純正起動処理が常駐アプリの終了を待ってしまう。既存のCEScriptはKeyFilerのまま利用し、ファイラーから起動する。

## PCからの使い方

端末のIPを確認し、任意のTFTPクライアントで接続する。ポートは既定の69。

Windows標準クライアント（オプション非対応、512バイト固定）:

```powershell
tftp -i <端末IP> GET "\Hard Disk\nk.bin" .\nk.bin
tftp -i <端末IP> GET "INDEX" .\index.txt
tftp -i <端末IP> PUT .\upload.bin "\Hard Disk2\upload.bin"
```

`atftp` などblksize対応クライアント（8192で転送すると速い）:

```sh
atftp --option "blksize 8192" --get --remote-file "\Hard Disk\nk.bin" --local-file nk.bin <端末IP>
atftp --option "blksize 8192" --get --remote-file INDEX --local-file index.txt <端末IP>
```

一覧をたどる例: `INDEX` で全体を把握し、目的のディレクトリ名（例 `Hard Disk2\firmware`）を要求するとその直下だけを確認できる。

## 端末へ送信

作業フォルダーで次を実行する。最初の行は端末に接続しない計画確認。

```powershell
.\tools\ce-tftp\deploy.ps1 -DryRun
.\tools\ce-tftp\deploy.ps1
```

既定は機器番号0、ストレージID `s10001`。別の場合は `-Device` と `-Parent` を指定する。

素の `send --format firmware` はFirmware形式のオブジェクトを置くだけで、**ベンダー操作0x9204を発行しないため `\Hard Disk2\firmware` へ確定配置されない**。`mtp-send`で0x9204まで発行するのは `send-cescript` だけなので、`deploy.ps1` はこれを使い、起動用CEScript（既定は既存のKeyFiler起動 `app:\Hard Disk2\firmware\KeyFiler.exe`）を同内容で送り直す。別のアプリを起動している端末では `-Script` で実際のCEScriptを指定する。

送信後はUSBを外す。配送経路によって端末が自動再起動する。再起動後のKeyFilerで `\Hard Disk2\firmware\TftpServer.exe` を選んで起動する。

## ビルドと検証

```powershell
python tools\ce-tftp\build.py
python tools\ce-tftp\test_emulation.py
```

承認済みのLLVM/Clang（`tools/toolchain`）でARMv4のPE32（Machine 0x1C0、CE subsystem 9）を生成する。importは展開済みファームの `coredll.dll` 序数と47個照合する。Winsockは `\Windows\ws2.dll` を実行時に `LoadLibraryW`／`GetProcAddressW` で解決するため、importは `coredll.dll` のみ。

### 機器なしの検証結果

実ARM PEを2通りのロードアドレス（0x10000、0x210000）で実行し、18ケース×2の36件が合格。読み出しの単一・複数ブロック、blksize/tsize交渉と上限クランプ、欠損ファイルのERROR 1、`..` とドライブ指定の拒否、ディレクトリ一覧、INDEX再帰一覧、ACK欠落時の再送、書き出しのACK順序とブ洛克、書き出し中断時の部分ファイル削除、非表示起動、再起動時の状態画面通知を検証した。

これはソケット・ファイル・スレッド・ウィンドウをPythonスタブで置き換えた検証であり、実機のWLAN接続、DHCP、ROMファイルシステム、割り込みタイミングは対象外。**実機動作は未確認。**

- `TftpServer.exe`: 167,424 バイト、SHA-256 `a5f31ae74b839ef3b993eb9a0443c4289bc7b4781adaa0207a204b0a607739b8`

2026-10-09: 接続実機へ `TftpServer.exe` 167,424バイトとKeyFiler起動CEScript 62バイトをFirmware形式で送信し、両方の転送確定と0x9204の発行に成功した（MTP応答 `0x2001`、KeyFiler配送時と同一）。**USB切断・再起動後の配置、ファイラーからの起動、WiFi経由の実際のTFTP読み書きは未確認。**

## 制限と注意

- `\Hard Disk`（OSパーティション）が通常アプリから読めるかは未確認。読めない場合、RRQはERROR 1を返す。MTPで見えない領域への到達可否はこのツールの実機結果で判断する。
- 一度に1転送だけ処理する。並行要求は待たされる。
- 大きなファイルはblksizeを上げてもUDPの取りこぼしで再送が入る。3秒×5回で応答が無ければ転送を中断する。
- 転送中は `SystemIdleTimerReset` を呼び、アイドルサスペンドを避ける。待受中は呼ばないため、端末がスリープすると応答しなくなる。キー操作で復帰させる。
- 認証も暗号化も無い。LAN上の第三者が読み書きできる。パブリックなネットワークへ持ち込まない。
- WRQは既存ファイルを無条件に置き換える（CREATE_ALWAYS）。ROM・読み取り専用領域はOSが拒否する。
