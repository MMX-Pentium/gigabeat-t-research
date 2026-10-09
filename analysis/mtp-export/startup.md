# 純正画面前のMTP起動条件（静的解析）

対象は取得済み米国Tシリーズ更新ROMであり、MET802実機の現在のOSと同一ではない。実機操作・レジストリ変更は行っていない。VAはこのROMの再構成PE内の値で、実機に固定アドレスとして使用してはならない。

## 結論

`mstransfer.exe` の早期起動だけでは、純正MTPドライバの待機条件を解除できない。`mtpusbfn.dll` は **手動リセットイベント `PMC/Started` がsignalされるまで無期限待機する**。またMTPのUSB function部分と媒体ライブラリ部分は別であり、待機解除と任意ファイルの公開は別作業である。

## 起動レジストリ

`default.fdf` HKLM\init の順序は以下。

| Launch | EXE | Depend |
|---|---|---|
| 78 | tsbFRUP.exe | 30（gwes） |
| 79 | tsbStart.exe | 78 |
| 80 | pmcstart.exe | 79 |
| 85 | \Hard Disk2\firmware\qtk.exe | 80 |
| 90 | pmcshell.exe | 85 |
| 91 | mstransfer.exe | 90 |

CEScriptが起動したファイラーの終了をtsbFRUPが待つため、79以降が保留されることと整合する。`Depend91=5a00` はリトルエンディアンWORDの90であり、91秒などの時間指定ではない。

USB function設定は既に `Drivers\USB\FunctionDrivers\DefaultClientDriver=Media_Transfer_Class`、同子キーの `Dll=mtpusbfn.dll` になっている。新規USB function設定が必要である証拠はない。

## ドライバの待機

`mtpusbfn.dll` の内部初期化 `0x03389724`：

1. `0x03389740` で文字列 `PMC/Started`（文字列VA `0x03381368`）を取得。
2. `0x03389754` で `CreateEventW(NULL, TRUE, FALSE, name)`。
3. `0x03389770` で `WaitForSingleObject(event, INFINITE)`。
4. wait成功後、ライブラリ、媒体オブジェクト、転送用イベント等の初期化を続ける。

API輸入thunk `0x033a20a8` はCreateEventW、`0x033a2108` はWaitForSingleObjectと照合済み。

`pmcstart.exe` は `0x00012020` で同じmanual-resetイベントを生成し、起動準備成功後 `0x000120ac` で `EventModify(event, 3)` によりsignalする。`0x000120cc` は別途 `SignalStarted(command-line launch ID)` を呼ぶ。**PMC/StartedとHKLM/initの起動完了通知は別物**である。

pmcstartのsignal前にはディスク到着確認、起動ウィンドウ作成、スレッド作成等がある。イベントを自作アプリから先にsignalすれば待機は解除できると推測できるが、これだけでDB・COM・ストアの全依存が満たされることは未確認。イベントはグローバルであるため、純正側の起動準備が完了したという状態を早期に作ることになる。

## mtpusbfnのInit ABI

exportは `Init` ordinal2、VA `0x03386040`、`Deinit` ordinal1、VA `0x03385284`。

Initはr0だけを入力として保持し、内部 `0x0339b5ac` に渡す。ここでは **CEDDKのCreateBusAccessHandle(input)** を使い、**BusIoControl 0x00220028** によりUSB function親からハンドル・コールバックテーブルを取得する。出力サイズ0x44、先頭バージョン0x50000。したがってこれは一般アプリ用のMTP起動APIではなく、USB function frameworkの有効なactive device起動パスを受けるクライアント初期化と判断する。

レジストリのMedia_Transfer_Classキー文字列を適当に渡す、またはInit(NULL)する方法は親bus access情報が揃わないため成功するとは言えない。USBfnによる既存のactivationを利用するのが候補であり、直接Initを二重実行する実装は採用しない。

## mstransferの役割

mstransferの輸入にはmtpusbfn/USBfnはなく、ole32とmlHelperがある。WinMainは `0x00012b60`、初期化 `0x00014a78`、`mlHelper_Init` 呼出 `0x00012bbc`、通知・メッセージループ `0x000146f0`。マウント通知キュー、taxi IPCウィンドウ、COM媒体オブジェクトを作成する。

HKLM `SOFTWARE\Microsoft\Portable Media Center\msTransfer`：MountFiltersは `\Hard Disk` と `\Hard Disk2`、MountDebounceTimeout=1000、BufferSize=12288。これらはマウント検出・メディア取込みサービス設定であり、実ファイルをそのままPC側へツリー表示する共有フォルダー指定という証拠はない。

mlHelper export `mlHelper_Init(void)` ordinal10 VA `0x032e2ddc` と `PmcCreateMediaLibrary(output*)` ordinal1 VA `0x032e2f5c` は存在する。ただし前者だけで全PMCデータベースが準備されるとは確認していない。媒体COM生成・DB登録は別解析のオブジェクト公開手順に合わせる必要がある。

## 実装候補と未確認点

- 実機の名前exportを動的解決し、COM媒体ライブラリをopenできたことを確認してからPMC/Startedをsignalし、既存のUSB function初期化を進める。
- mstransfer起動は媒体整理サービスとして検討するが、USB MTP初期化の代用品にはならない。
- Hard Disk配下をMTPへ登録するには、USB起動とは別に媒体DBのオブジェクトと親子関係の公開が必要。
- Error127だけでOSメジャーバージョン不一致とは断定できない。存在しないexport/依存DLL解決失敗との切り分けにはGetProcAddressごとの名称・GetLastError記録が必要。
- 現在のMET802の起動順序、イベント、export名、COM DB構造は未取得。上記米国ROMとの一致および実機での起動成功は未検証。
