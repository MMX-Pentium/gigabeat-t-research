# gigabeat T ディスク読み出しブリッジ

追補：ユーザーの実機観測で、コピー先のファイルがMTPに表示されないことが判明した。この版は物理ファイルをコピーするだけで、純正メディアDBへのMTPオブジェクト登録を行わない。以下の「MTPで取得できる」という想定は未成立。追加解析は[オブジェクト公開経路](../../analysis/mtp-export/objects.md)を参照。

Windows CE 5 / ARM 向けの `DiskDump.exe`。MTP に公開されていない内部ディスク `\Hard Disk\`（OS パーティション、`nk.bin` が置かれている場所）を列挙し、通常ファイルを MTP で見えるデータパーティション `\Hard Disk2\apps\DiskDump\` へコピーする。あわせて `manifest.txt`（UTF-16LE）を書くので、PC 側の `mtp-send.exe download` で一覧と `nk.bin` を取得できる。

## 動機

通常 MTP は `s10001`（`\Hard Disk2`）しか公開せず、`\Hard Disk\` は対象外。`mtpusbfn.dll` は更新配送で `nk.bin` を `OSPartition=\Hard Disk` へ書くので、このパスは CE から到達できると判断した。本ツールは読み出し専用で `\Hard Disk\` を触り、書き込み先は新規作成する `apps\DiskDump\` だけに留める。

## 動作

1. `\Hard Disk2\apps\DiskDump\` を作成。
2. `manifest.txt` を作成し、ルート（マウントされているボリューム一覧）と `\Hard Disk\` の中身を記録。
3. `\Hard Disk\` 直下の通常ファイルを `DiskDump\` へコピー（ディレクトリは列挙のみ、再帰しない）。
4. 次回起動用に `KeyFiler.exe` を起動する `CEScript` を復元し、終了。

`manifest.txt` の各行にコピー結果（`copied` / `failed:<HRESULT>`）が残る。`\Hard Disk\` が無い・読めない場合は `list failed:` の行だけが残るので、そこから判断できる。

## ビルド

```powershell
python tools/ce-diskdump/build.py
```

生成物は `tools/ce-diskdump/generated/DiskDump.exe` と `CEScript`。LLVM/Clang はファイラーと同じ `tools/toolchain` を使う。

## 端末へ送信

```powershell
.\tools\ce-diskdump\deploy.ps1 -DryRun
.\tools\ce-diskdump\deploy.ps1
```

Firmware 形式で EXE と CEScript を送り、ベンダー操作 0x9204 を発行する。USB を外すと再起動して `DiskDump.exe` が実行される。終了後は純正ファームが続き、次回起動は復元した CEScript で `KeyFiler.exe`（ファイラー）が開く。

## 取得

USB を再接続して `apps\DiskDump\` を MTP で開き、以下を取得する。

```powershell
.\tools\mtp-sender\dist\mtp-send.exe ls --device 0 --parent s10001
# apps の object ID を確認して、その配下の DiskDump を tree / ls で確認し、
# manifest.txt と nk.bin を download する。
.\tools\mtp-sender\dist\mtp-send.exe download --device 0 --object '<manifestのID>' --output .\manifest.txt
.\tools\mtp-sender\dist\mtp-send.exe download --device 0 --object '<nk.binのID>' --output .\nk.bin
```

`manifest.txt` は UTF-16LE なので `Get-Content -Encoding Unicode` で読む。

## 制限

- サブディレクトリの再帰コピーは行わない。`\Hard Disk\` 直下に目的の `nk.bin` がある想定。
- 大きいファイル（`nk.bin`）のコピーは同期処理で、終わるまで端末は起動シーケンスを進めない。
- コピーは上書きで行う（`CopyFileW(...,0)`）。再実行すると既存コピーを置き換える。
