# gigabeat T / Windows CE 検証用 EXE

`build_probe.py` は、既存の展開済みファームウェアに含まれる `coredll.dll` の API 序数を照合し、無害な小型 EXE を生成します。ファームウェア原本には書き込みません。

## 実行内容

1. `\Hard Disk2\firmware\CodexProbe.ok` を作成し、固定文字列 `CEScript EXE test succeeded` と CRLF を書き込みます。同名の検証用マーカーは上書きします。
2. 書き込み成功なら `CEScript EXE test succeeded`、失敗なら `EXE started, but marker file creation failed` の英語ダイアログを表示します。
3. ダイアログの OK を押すと `ExitThread(0)` で終了します。

書き込むファイルは上記の検証用マーカーだけです。BIN やフラッシュの書き換え処理はありません。EXE の機能は検証用であり、MTP 転送後に CEScript から起動できるか、OS が未署名 EXE を許可するかは、実機確認が必要です。

## 再生成

```powershell
python tools/ce-probe/build_probe.py
```

生成物は `generated/CodexProbe.exe` と `generated/CEScript`、検証結果は `generated/CodexProbe.verification.json`、ARM 逆アセンブルは `generated/CodexProbe.disasm.txt` です。Python の標準ライブラリで PE を組み立て、既存環境の `pefile`、`capstone`、`unicorn` で検証します。新規のライブラリは導入していません。

CEScriptはBOMなしASCII、CRLFの次の2行です。起動時の処理を検証します。

```text
AC_OFFLINE_FRUP_START
app:\Hard Disk2\firmware\CodexProbe.exe
```

2026-10-08に両ファイルをFirmware形式で実機へ送信しました。USB接続中は表示も再起動もなく、USBを抜いた直後に自動再起動し、ユーザーが `CEScript EXE test succeeded` を確認しました。CEScriptからのEXE起動と検証用マーカーの書き込みが実機で成功しました。0x9204とUSB切断のどちらが再起動を要求したかは未確定です。詳細は[送信記録](../../analysis/updater/cescript-send-notes.md)を参照してください。

## 形式と検証範囲

- PE32、Windows CE GUI subsystem `9`、subsystem version `5.0`、ImageBase `0x10000`。
- 展開済み `tsbFRUP.exe` に合わせて既定の Machine は `0x1C0` (ARM) です。命令は純 ARM モードで、Thumb や BLX 即値には依存しません。ARMV4I の Machine `0x1C2` とどちらが実機のローダーで扱えるかは未確認なので、既存実行ファイルと同じ値を優先しています。比較用には `--machine 0x1c2` も指定できます。
- Import は `coredll.dll` の序数: CreateFileW `168`、WriteFile `171`、CloseHandle `553`、MessageBoxW `858`、ExitThread `6`。全件を `gbt_update_1_2_us/FW/nkbin_dump/coredll.dll` の export table と照合します。
- 絶対アドレスは `.reloc` の HIGHLOW エントリーで再配置します。
- Unicorn の API スタブで API 呼び出し順、パス、文字列、引数、8 バイトのスタック整列、ファイルハンドル、書込バイト数を検証します。成功、ファイル作成失敗、書込失敗、部分書込の 4 経路を、ImageBase `0x10000` と `0x210000` の 2 通りで実行します。
- エミュレーションは API と OS ローダーを代替する限定検証です。OS の署名判定、実機のファイルシステム、実画面へのダイアログ表示は検証していません。
