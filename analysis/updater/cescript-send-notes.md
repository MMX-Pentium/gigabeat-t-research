# CEScript・任意EXEの送信と実機実行（2026-10-08）

## 実機結果

**Firmware形式のMTP送信から、CEScriptによる独自ARM EXEの起動まで成功した。** ユーザーがUSBを抜いた直後に端末が自動再起動し、`CEScript EXE test succeeded` のダイアログを確認した。

このダイアログは `CodexProbe.exe` が `\Hard Disk2\firmware\CodexProbe.ok` に固定文字列を全量書き込めた分岐でのみ表示する。したがって今回の検証EXEの実行とマーカー書き込みは確認できた。マーカーそのもののMTP読み戻し、一般のEXEすべての実行、常駐化、NK差し替え、フラッシュ変更は検証していない。

送信順はEXE、CEScript。両ファイルを同じWPD接続でストレージ `s10001` 直下に送信し、最後にベンダー操作0x9204を発行した。

| ファイル | バイト数 | SHA-256 |
|---|---:|---|
| CodexProbe.exe | 3072 | `4204a5ff4608a1ffc12e15e7f449e5bedc7c6dae90eb5bbea102717d4c582811` |
| CEScript | 64 | `a65fe1878ea7ecfac6149bb2d00aa662cab1cd0735d3eea5e43fd074584179ab` |

両方ともCreateObject/Write/Commitが成功し、特殊オブジェクトID `oFF00000` を返した。0x9204の応答は0x2001。USB接続中は再起動もメッセージもなかった。通常の手動再起動による確認を依頼したところ、その前にUSB抜線だけで自動再起動し、成功ダイアログが出た。

「0x9204による再起動要求がUSB抜線まで保留された」というユーザーの仮説は未確定。通常のUSB切断処理による再起動等の別経路とまだ区別できない。送信・0x9204・抜線をまとめた今回の手順で成功したことと、0x9204単独の必要性は分けて扱う。追加の実送信は行っていない。

## 最終配送のトリガー

通常OS `nkbin_dump/mtpusbfn.dll` のMTPベンダーopcode **0x9204**。

- dispatcher VA 0x338b310〜0x338b324でr7=0x9204。
- VA 0x338b350〜0x338b360でcommand containerのoffset+6の16bit opcodeを読む。
- VA 0x338b450〜0x338b480で0x9204を比較しhandler **0x3397bdc** へ。
- handler引数: r0=context、r1=command、r2=response。handlerではr1(command)入力を参照せずすぐ上書きするので、追加MTPパラメータは必要ないと静的に判断。command opcodeヘッダ自体・session/transaction正常性は共通処理の制約を受ける。
- データフェーズを要求するコードはない。受信済み集合context+0x450〜0x454から対象を選ぶ。
- 0x3397c90〜0x3397ca0で入力ファイル名を33a1c54へ渡し最終配送先を構成。
- 0x3397cd0〜0x3397d08で既存最終ファイルを削除、0x3397d14でMoveFileW(tempFW-path, final-path)。
- このhandlerに署名・暗号検査はない。NK/boot等の後段ブート検証とは別。

## 自動再起動を伴う

非空の更新集合を正常配送した後、**ColdRebootする**。

- VA 0x3397d8c: context+0x374=1。
- VA 0x3397dc4: CloseSession handler0x3394ff8を内部呼出し。
- VA 0x33952b0〜0x33952b8: context+0x374を検査。
- VA 0x33952bc: `ColdReboot`（文字列VA0x3381c9c）を取得。
- VA 0x33952d0: COREDLL ordinal1582=SetSystemPowerState(`ColdReboot`,1,0)。

opcode0x9204は単なるファイルコピー確定に留まらず、端末の再起動を誘発する。handlerにフラッシュ書込の直接API呼出しは見つからないが、再起動後に通常の更新ブート処理が実行される。

## 応答・エラー

- 更新集合が空: VA0x3397dfc〜0x3397e10でresponse code **0x2001 (OK)**、r0=0、再起動なし。
- オブジェクト取得/メタデータ取得/最終パス生成/既存ファイル削除失敗: 0x3397de8を通りresponse **0x2002 (GeneralError)**、r0=1。
- MoveFileW失敗: 0x3397df4で内部HRESULT **0x80004005** を返す。response codeをこの分岐自体では設定しない。
- 正常配送後のコードも0x3397dd4で0x2002を設定する。ColdRebootが戻らないことを期待している可能性がある（推測）。再起動によるUSB切断/HRESULTと、実際に配送が成功したかは分けて判断する必要がある。

## CloseSessionの注意

一般CloseSession opcode0x1003はdispatcher0x338b380〜0x338b3f8から0x3394ff8へ。

- VA 0x33950d8〜0x3395140で更新集合を走査しvirtual+0x40の削除/リリース処理を呼び、集合をクリアする。
- 通常CloseSessionではcommitを実行しない。
- したがって、複数Firmwareオブジェクト送信と0x9204は同じMTP session内で行う必要があると推定。CLIを別起動してWPD接続を閉じる実装は集合を失う可能性がある。
- Disconnect/resetでの動作はすべての経路を追跡していない。

## CEScript構文

先頭ヘッダはASCII **`AC_OFFLINE_FRUP_START`（21byte）** にCRLFを付ける。BOMなし。

- 0x12304〜0x12380で最初の21byteをReadFileしstrncmp(21)で表と比較。
- 表VA0x14144にAC_OFFLINE_SCRIPT_DEL、0x1414cにAC_OFFLINE_FRUP_START、0x14154にAC_OFFLINE_PMCMSG_BOX。
- FRUP_START一致は電源オフラインでも続行。
- 0x1168c〜0x11788の読込ではヘッダ一致時にCRLFを探して先頭行を読み飛ばす。
- コマンドはASCII小文字、コロン区切り、CRLF改行。app命令は絶対パスを1引数として渡す。
- `app` は1引数、CreateProcessWへのコマンドライン引数はNULL。実行ファイルパスに空白があること自体はワイドパスとして渡るため問題にならない。
- 最大引数長は260文字未満。`;`開始行はコメント。

## 歴史ソース照合

保存済み `analysis/historical/beastpatcher.c` のsendfirmはmtp_send_fileを呼ぶ。
`mtp_libmtp.c` はLIBMTP_FILETYPE_FIRMWAREとfilename=nk.binを設定してLIBMTP_Send_File_From_File_Descriptorを呼び、0x9204を自前では発行しない。
`mtp_win32.c` はmtp_sendnkへ委譲する。その実装は保存済みファイルに含まれておらず、0x9204発行有無は未確認。

現行libmtpのファイルタイプ対応はFirmwareにPTP_OFC_MTP_Firmwareを設定するが、今回調べたヘッダに0x9204の名称定義はない。[libmtp公式ソース](https://raw.githubusercontent.com/libmtp/libmtp/master/src/libmtp.c)。よってopcode0x9204の一般的な正式名称は断定せず、Tファームウェアの実処理から意味を記述した。

## 作業範囲

解析は保存済みARM逆アセンブルおよびPE読み取りのみ。サブエージェントから端末送信・再起動は行っていない。


## root Firmware オブジェクトの即時配送経路を追加確認

実機で利用した root parent=0 / Firmware B802 の経路について、SendObject完了から最終配送までの相関を静的に確認した。以下は確定した命令列。

1. SendObjectInfo分岐 VA 0x3395588〜0x3395594 はObjectFormat=B802かつparent=0を選択。0x33955acでspecialオブジェクトを0x33a1830により生成する。
2. VA 0x3395660で0x33a15fcの初期化を呼び、入力ファイル名を0x33a1c54の配送先生成へ渡す。VA 0x33956acでspecialオブジェクトをcontext+0x84へ保存、0x33956b4でcontext+0x370=1。
3. データ完了dispatcher VA 0x338a1dc〜0x338a1e8がopcode **0x100d (SendObject)** を選択し、0x338a288で完了handler **0x3392c14** を呼ぶ。
4. VA 0x3392c20〜0x3392c28で受信量とcontext+0x50の予定量が一致すると、0x3392c38でcontext+0x84を取得し、0x3392c44〜0x3392c4cでvtable+0x0cを呼ぶ。
5. special vtable **0x3383124** の+0x0cは **0x33a17a0**。VA 0x33a17fcで **MoveFileW(temp path, final path)** を実行する。従ってroot特殊経路は受信完了時に即時配置し、0x9204のpending collection commitを必要とする経路とは異なる。
6. VA 0x3392cb4〜0x3392cc8でcontext+0x370を検査し、非ゼロならcontext+0x374=1（再起動フラグ）を設定する。完了応答は0x2001。
7. 一般CloseSession handler内VA 0x33952b0〜0x33952d0はcontext+0x374を検査してColdRebootする。今回のUSB切断直後の自動再起動と整合する。ただし **USB切断からCloseSessionに至る呼出経路、実機で発行した0x9204との因果は未確定**。0x9204だけを自動再起動の原因と断定しない。

従前の「同sessionの0x9204が必要」という記述はpending collection経路に関する推定であり、今回使ったroot特殊オブジェクト経路には適用しない。端末への追加操作は行っていない。
