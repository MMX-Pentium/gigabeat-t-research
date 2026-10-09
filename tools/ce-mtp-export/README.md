# MtpExport：純正画面前のMTP開始・コピーの公開

MET802でNK.bin等を取得するための検証用CE/ARMアプリ。純正メディアDBへ新規MTPオブジェクトを登録し、純正USBドライバーが待つPMC/Startedイベントをsignalする。**実機未検証**。今回はアプリと診断ツールを作成し、端末には送信していない。

元のパスをMTPへ直接登録すると、PCの削除操作が原本へ到達する経路がある。この版は専用snapshotへコピーしたものだけを公開する。原本の削除・移動・名前変更や、既存ライブラリオブジェクトの更新・削除は行わない。

## 配置と起動

1. ZIPをPCで展開する。機器に接続しない送信計画確認は `powershell -ExecutionPolicy Bypass -File .\deploy.ps1 -DryRun`。
2. 後日配置するときは、純正MTPが使える状態でUSB接続し、同じコマンドから`-DryRun`を外す。既定の機器番号0・親ID`s10001`が異なる場合は`-Device`と`-Parent`を指定する。MtpExport.exeとCompatInfo.exeだけをFirmware形式で配置し、CEScriptは変更しない。
3. 既存のKeyFilerを開き、`\Hard Disk2\firmware\MtpExport.exe`を実行する。**CEScriptのappへ直接指定せず、ファイラーから起動する。** ファイラーを終了せずにMTPを試すので、純正画面の開始を保留したままにできる。
4. 最初は既定の「nk.bin only」でOK。コピー・登録終了後、`PMC/Started signaled (candidate)`が出たらUSB接続したPCで機器を確認する。
5. PCでMTPの`MtpExport-数字`フォルダーを探す。既定モードの取得先は`MtpExport-数字\Hard Disk\nk.bin`。

Firmware形式の配置はUSB切断後の再起動を引き起こす可能性がある。旧DiskDumpの物理コピーだけの版と異なり、このアプリはメディアDBのオブジェクト・表示名・親関係・MTP属性まで登録する。

## PCから取得する例

```powershell
.\mtp-send.exe devices
.\mtp-send.exe ls --device 0 --parent s10001
# MtpExport-数字のIDを確認し、その子Hard DiskのIDを確認する
.\mtp-send.exe ls --device 0 --parent '<MtpExportフォルダーID>'
.\mtp-send.exe ls --device 0 --parent '<Hard DiskフォルダーID>'
.\mtp-send.exe download --device 0 --object '<nk.binのID>' --output .\MET802-nk.bin
```

IDは実機の一覧に出たものを使う。既存のPC保存先は上書きしない。機器が出ない場合やフォルダーが見えない場合、snapshotを作れたことだけではMTP成功と扱わない。画面のStage・Error・失敗API名を確認する。

## キー・モード

|キー|動作|
|---|---|
|上下|開始前に取得範囲を選択|
|OK|選択した範囲をコピー・登録し、条件が揃えばMTP開始イベントを通知|
|戻る|画面を隠す。処理とアプリは継続し、ファイラーへ戻る|
|再生|処理停止を要求して終了。進行中のファイルコピー・API呼出しの完了を待つ|
|同じEXEを再起動|既存画面を表示|

モードはNK.binのみ（既定）、Hard Disk配下、Hard Disk2配下、両方。取得範囲を変更して再実行する場合は一度終了する。各実行で新しいsnapshotフォルダーを作り、前のコピーを上書きしない。

Stage 1はDLL/COM準備、2はライブラリと既知IID確認、3はsnapshotルート、4はコピー・登録、5はPMC開始イベント。`Files copied/published`はコピーと登録が成功したファイル数、Skippedは対象外・上限等、Failuresはコピー・登録等の失敗数。ErrorはWin32エラーまたはHRESULTを16進表示する。Failuresがある場合は最初の失敗API・Error・Failed item IDを保持し、後続の成功や別の失敗で上書きしない。イベントの通知成功はUSB/WPD動作の成功を意味しない。

## 制限・残る変更

- 元の両ボリュームの直接・ライブ共有ではない。列挙時サイズによるコピー試行の合計は512 MiBまで、Hard Disk2の空き容量を16 MiB残す。容量不足や上限に達した後は走査を停止するため、両ボリューム全体の取得を保証しない。
- 4 GiB以上のファイル、260文字を超えるコピー先パス、深さ32以上、ロックされているファイル等は取得できない。Hard Disk2直下のMtpExport-*は過去分も除外し、出力自身を再コピーしない。
- ファイルコピーは同期APIをワーカーで実行する。キー画面は応答するが、キャンセルは現在のコピー終了後になることがある。
- 作成したコピーと新規ライブラリレコードは終了・再起動後も残る。自動削除しない。失敗・中断時には部分コピーや未公開のレコードが残ることもある。PCの削除が到達し得るURLはsnapshotに限定する。
- PMC/Startedはグローバルイベント。純正起動準備より前の通知が他の処理に及ぼす影響は実機未確認。終了時にresetせず、既存USBドライバーのInit/Deinitも直接呼ばない。
- 名前exportが不足する、ライブラリが開けない、既知IIDに未対応の場合は処理を停止する。実機と解析用米国ROMの差をordinalや固定アドレスで補わない。
- 一部成功・一部失敗の場合、公開成功ファイルが1つ以上ありキャンセルされていなければイベントを通知する。Skipped/Failuresも必ず確認する。

## Error 127の診断

`CompatInfo.exe`をファイラーから実行する。OSバージョン、DLLロード失敗、WiFi/MTP関数のpresent/missingを一覧表示する。上下でスクロール、OK/Windowsで再照会、戻る/再生で終了する。前のWiFiConnectはDLLまたは関数の取得失敗を一律127としていたため、メジャーバージョン差だけで原因を確定できない。診断結果で不足箇所を区別できる。

## 検証

実ARM PEの40ケース×2ロードアドレス、計80件合格。スナップショットのみの公開、親ID0のルート登録、子の関係、既知IID不一致拒否、native/確認済みインターフェースの使い分け、容量・サイズ・中断・部分失敗、イベント通知条件、DLL解放前のjoinを確認。CompatInfoは6件合格。APIはスタブであり、実機のCOM/DB/USB・Windowsの一覧・ファイル取得は未確認。

ビルド: `python tools/ce-mtp-export/build.py`。テスト: `python tools/ce-mtp-export/test_emulation.py`。

MtpExport.exe（14,848 bytes）SHA-256: `00f7b92f4373c1d3458dcfb0842c7a4257ca6c9dcb14cc821017f0ec49bacff3`。

[解析レポート](../../analysis/mtp-export/REPORT.md)に根拠と未確認事項を記録している。

Claude CLI（Sonnet）の読み取り専用レビューも実施。失敗コピーに残り得る部分ファイルを容量枠へ計上するため、試行前に列挙サイズを予約するよう修正した。コピー中の原本のサイズ変化、ディレクトリ・DBの管理領域、他プロセスの書込みはこの容量計算に含まれない。PEのスタック予約は128 KiB。

## Stage 1 / Error 0x57 / CoInitialize の修正

旧版は非対応のCoInitializeを名前で探していた。解析済みole32.dllのexportにも存在せず、純正mstransfer.exeはCoInitializeExをimportしている。CoInitializeEx(NULL, COINIT_MULTITHREADED=0)へ修正した。Find: はGetProcAddressWによる検索、Call: は関数実行での失敗を区別する。S_FALSEも成功としてCoUninitializeと対応させる。実機でこの先の初期化に成功するかは未確認。

根拠: [Microsoft CE CoInitialize](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms863914%28v%3Dmsdn.10%29)、[CoInitializeEx](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms863915%28v%3Dmsdn.10%29)。

## Stage 3 / Failures 1 / 0x80004005 の診断版

旧版のCreate snapshot directory表示はDB登録でも残っていた。Failures=1からディレクトリ作成後のregisterItem内で停止したと判断できる。この版はDB FindOrCreateItem、DB SetProperty name (2)、DB SetProperty title (25)、DB Relate root (0)、DB Adjust rootを個別表示し、最初の失敗IDも表示する。再転送してAPI名・Error・Failed item IDを確認する。

純正MTPがCOM生成後に行う媒体DB初期化（vtable+0x0c）の欠落が確認され、E_FAILの原因候補になった。しかし、その初期化は失敗時に既存DBを削除し得るため、診断版にはまだ追加していない。MTP公開成功を保証する修正ではない。[追加解析](../../analysis/mtp-export/stage3-init.md)に根拠と未確認事項を記した。Claude CLIの読み取り専用レビューを実施し、最初の失敗保持・表示順序・失敗IDの改善も反映した。
