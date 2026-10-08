# 更新・CEScript 入口の静的解析

## 結論

`tsbFRUP.exe` の CEScript から独自のCE/ARM EXEを起動できることを、2026-10-08に実機確認した。Firmware形式でEXEとCEScriptをストレージ直下へ送信し、0x9204発行後のUSB抜線で自動再起動し、ユーザーが検証EXEの成功メッセージを確認した。[手順・ハッシュ・未確定事項](cescript-send-notes.md)。以下はこの入口の静的な根拠。端末全体の認証ポリシーやOS置換の成立までは検証していない。

## tsbFRUP.exe の証拠

対象: `gbt_update_1_2_us/FW/nkbin_dump/tsbFRUP.exe`。ImageBase=0x10000、ARM。本文コードの file offset=VA-0x10c00。

- CEScript パス `\Hard Disk2\firmware\CEScript`: VA 0x111e0 / file offset 0x5e0。
- 通常起動登録: default.fdf file offset 0x2d00e に `tsbFRUP.exe`、直前に `Launch78` と `Depend78`。Depend78 の内容は 02 00。
- メイン VA 0x12638。0x1274c で Hard Disk2 存在確認、0x1275c で CEScript 存在確認。
- 0x12778 で GetSystemPowerStatusEx2。先頭 byte の ACLineStatus が1なら0x127f4へ。
- その他の電源状態では0x12304の関数でCEScriptの先頭21byteを読む。タグ表 VA 0x14144: `AC_OFFLINE_SCRIPT_DEL`, `AC_OFFLINE_FRUP_START`, `AC_OFFLINE_PMCMSG_BOX`。SCRIPT_DEL はスクリプトを削除し中止、FRUP_START は実行継続、PMCMSG_BOX は pmcapi ordinal301のダイアログとACオンライン待ち。未知タグは中止。
- 0x127fc で0x1168c（スクリプト読込）を呼ぶ。その後0x12808〜12810で元スクリプトを削除し、0x12858でメモリ内行を処理。
- 読込は ASCII、改行 CRLF、行長スロット0x213、全体0x42600上限。先頭電源タグ行は検出した場合読み飛ばす。コメント開始文字は`;`。
- コマンド表 VA 0x14160。copy(2引数), del(1), mkdir(1), rmdir(1), rename(2), app(1), print(1), reboot(0)。コマンドと引数は `:` 区切り。VA 0x124f4 がコマンド解析、0x12594〜12618 がASCII引数をMultiByteToWideCharでワイド文字へ変換。各引数は0x104未満を要求。
- app コマンド: 0x124b4〜124bc から0x11e74へ。0x11eb4でCreateProcessW(入力パス, NULL, ...)。0x11edcでWaitForSingleObject(process, INFINITE)。標準コマンドライン引数は渡さない。
- copy はCopyFileExW、delはDeleteFileW、mkdirはCreateDirectoryW、renameはMoveFileW、rebootはKernelIoControl。スクリプト処理・API呼出経路に署名/ハッシュ検査は見つからない。

## MTP ファイル配送

通常版 `nkbin_dump/mtpusbfn.dll` はImageBase=0x3380000。コードVA 0x33a1c54〜0x33a1e38がファイル名から配送先を選択する。

- テーブル VA 0x1f4144c: `.ac3`, `.ttc`, `.ttf`, `recovery.bin`, `eboot.bin`, `nk.bin`, `wmpinfo.xml`, `{DC4F=1}`, `{DC95=38}`, `firmware`。
- 0x33a1c94〜0x33a1d34: nk.bin/eboot.bin/recovery.bin と完全一致する名前はOsPartitionのパスへ。
- 0x33a1d38〜0x33a1d70: ttf/ttc/ac3末尾一致はFontsへ。
- その他は0x33a1d74〜0x33a1dd8でDataPartitionの取得パスに`firmware`を付け、その下へ入力ファイル名を連結。
- ルーティング自体には名前のドットや区切り文字を拒否する処理は見えないが、これを呼ぶ前のMTPパーサの制約は未検証。よってパストラバーサル成立とは断定しない。
- default.fdf off 0x1bdd0 に DataPartition=\Hard Disk2 を確認（直後OSPartition=\Hard Disk）。したがってその他更新オブジェクトの最終配送先は\Hard Disk2\firmware\nameで、CEScriptの参照パスと一致する。

Recovery版 `Rec_dump/mtpusbfn.dll` も同様の配送を含む。コードVA 0x3e4ca18〜0x3e4cc00、テーブルVA 0x1fdb280。復旧USB側にも更新ファイルの受信経路がある。0x3e4c704〜0x3e4c7d4でbootTemp.tmpを生成し、0x3e4c8a8〜0x3e4c918で既存の最終パスを削除して一時ファイルをMoveFileWする。受信側のこの処理に暗号認証は見つからない。ブート側検証とは別。

## PC 更新アプリ

T2Update.exe には Microsoft PMC mincrypt が静的に組み込まれる。以下の文字列を確認（VA / file offset）:

- 0x424140 / 0x24140: Test Signature PASSED.
- 0x424174 / 0x24174: ODM Signature PASSED.
- 0x4241a4 / 0x241a4: Product Signature PASSED.
- 0x4241e0 / 0x241e0: ERROR: Signature validatation test FAILED...
- 0x4244f8 / 0x244f8: ERROR: Signature length is zero...

したがって公式PCアプリが改変ファイルを受け付けるとは言えない。ユーザー独自MTP送信と端末ブート検証を分けて扱う必要がある。

## 実行した確認

初回解析は既存のPython pefile/capstoneを使用した読取専用PE・文字列・ARM逆アセンブル解析。2026-10-08に別途CEScriptと独自EXEをMTPで投入し、実機実行に成功した。ファームウェア原本は改変していない。逆アセンブルテキストは本ディレクトリに保存した。PEは展開されたCE ROMから再構築されているため、data sectionのVAは32bitでwrapする箇所がある。逆アセンブルにはリテラルプールや画像等のデータも含まれるので、出力全行を命令として解釈してはならない。

## 追加確認・未完了箇所

- 通常MTPの0x33a791c以降の受信メタデータ処理ではObjectFormat==0xb802（MTP Firmware）を特別扱いし、\tempFWを構成して入力ファイル名を連結する（0x33a79f0、0x33a7a54）。WPDでFirmware形式を指定した実送信も成功。
- 0x3397bdcはベンダーopcode0x9204のハンドラ。オブジェクト集合を走査し、0x3397ca0で0x33a1c54を呼び最終配送先を生成、0x3397d14でMoveFileWする。この経路に署名検査は見えない。空集合ではOKを返し、このハンドラからの再起動はない。詳細は[送信記録](cescript-send-notes.md)。
- PC公式更新アプリの実際のObjectFormat/操作コードは未確定。mincrypt文字列の存在だけではPC側更新ルート全体の認証仕様を確定できない。
