# MtpExport：DBを準備して純正画面前にMTPを開始する検証版

MET802の実機報告 `DB FindOrCreateItem / 0x80004005` を受け、前版に抜けていた媒体DBの初期化を追加した。タイトルは **MtpExport - DB guard 2**。COM生成とDB初期化は別の処理で、純正の既知インターフェースを使ってDBを開き、コピーしたファイルを登録してからMTP待機イベントを通知する。

**この更新版の実機成功は未確認。** 入手済み米国ROMの解析と、模擬APIを使ったARM実行ファイルの検証に基づく。初期化漏れは実機のE_FAILと整合するが、唯一の原因とまでは確定していない。

## 配置・起動

1. ZIPを展開する。送信計画だけ確認する場合は `powershell -ExecutionPolicy Bypass -File .\deploy.ps1 -DryRun`。
2. 純正MTPが使える状態でUSB接続し、同じコマンドから `-DryRun` を外す。既定は機器0、親ID `s10001`。異なる場合は `-Device` と `-Parent` を指定する。MtpExport.exeとCompatInfo.exeを配置し、CEScriptは変更しない。
3. USB切断・再起動後、純正画面前のKeyFilerから `\Hard Disk2\firmware\MtpExport.exe` を開く。タイトルが **DB guard 2** であることを確認する。KeyFilerは終了せず、純正アプリや別のDB操作アプリを同時に起動しない。
4. まず既定の「nk.bin only」でOK。DBバックアップ・照合・初期化・コピー・登録を行う。
5. `PMC/Started signaled (candidate)` が出たらUSB接続したPCでMTP一覧を確認する。これはイベント通知成功の表示で、PCからの取得成功を保証しない。
6. MTPの `MtpExport-数字\Hard Disk\nk.bin` を取得する。

Firmware形式の送信はUSB切断後の再起動を起こし得る。CEScriptのappへ直接指定せず、ファイラーから起動する。

```powershell
.\mtp-send.exe devices
.\mtp-send.exe ls --device 0 --parent s10001
# 公開フォルダーのID、子Hard DiskのID、nk.binのIDを順に確認
.\mtp-send.exe ls --device 0 --parent '<MtpExportフォルダーID>'
.\mtp-send.exe ls --device 0 --parent '<Hard DiskフォルダーID>'
.\mtp-send.exe download --device 0 --object '<nk.binのID>' --output .\MET802-nk.bin
```

## DB初期化前の保護

純正の媒体DB初期化には、**失敗時に既存DBを削除する経路**がある。次の条件がすべて揃った場合だけ呼び出す。

- 名前exportと既知COM IIDに対応していること。
- 実レジストリのPMC Plugins MediaLibraryが既知CLSID `{F1061EC9-AA03-4350-B0B3-020218D700C4}` と一致すること。
- 同クラスのSettings MediaRootが `\Hard Disk` または `\Hard Disk2` の直下を指すこと。実DBはそこにある `MediaLibrary.edb`。別設定を推測で補わない。
- `PMC/MediaLibraryInit` mutexを取得でき、EDBマウント列挙で対象DBが未マウントと確認できること。mutexが使用中・放棄状態、列挙API不足、列挙エラー、解釈できないパスなら停止する。
- 既存DBを排他読取りで開けること。DBがない・ロック中・空・容量不足等なら停止する。
- 新しいsnapshot内へ手動コピーしてflushし、元DBを排他保持したまま全バイトとEOFを照合できること。

バックアップは `\Hard Disk2\MtpExport-数字\MediaLibrary.before.edb`。画面の `Backup: MtpExport-数字` と同じフォルダーで、KeyFilerから確認できる。**`.partial` は未確定コピーで、復旧元に使わない。** 照合とハンドル終了が成功した後だけ `.partial` から最終名へ変更する。バックアップ自体はMTPへ登録しない。

mutexを保持して再度マウントを確認した後、一度だけ純正DB初期化を呼ぶ。戻り値0のときだけ登録へ進む。戻り値1（新規作成等）や失敗は停止する。DB登録失敗も以降の処理とMTP通知を停止し、半端な登録を増やさない。DB終了・アンマウントとmutex解放が成功した後にMTPイベントを通知する。

バイト一致は、EDBの意味上の整合性・媒体上への永続化・MET802での復旧成功を実証するものではない。mutexを使わない別サービスや設定変更との競合は完全には排除できない。**媒体DBは純正初期化のLCID・flush処理と、新規公開項目の登録によって更新される。** nk.bin等の公開元ファイルの削除・移動・名前変更は行わない。

## 初期化失敗時の表示と復元

最初の失敗API・Error・Failed item IDを保持する。後続の復元結果は画面下部に別表示する。

|表示|意味・対応|
|---|---|
|DB matches backup; stopped|残ったDBとバックアップが全バイト一致。初期化は失敗しており、公開はしない|
|DB changed; backup kept|DBが残るがバックアップと異なる。自動上書きせず停止。バックアップを保持して手動復旧を検討する|
|DB copied back; stopped|元DBが消失していたため、一時ファイルへコピー・flush・全バイト照合後、元パスへrenameした。EDBとしての復旧成功は未確認|
|DB restore error: 0x…|復元または比較に失敗。最初の初期化Errorとは別のエラー。バックアップと途中ファイルを残す|
|DB update failed; stopped|項目登録・属性設定等のDB操作が失敗し、処理を停止した|

既存DBを自動上書きしない。復元用一時名 `MediaLibrary.edb.restore.partial` が既に存在する場合や、復元先が途中で作られた場合も停止する。成功してもバックアップを自動削除しない。初期化失敗後に既存DBが変化している、復元エラーが出た場合は、純正画面へ戻す前に結果を記録し、バックアップを保持する。復旧が必要なら、DBを使用していない状態で変更後DBを別名で保存してから照合済みバックアップを戻す必要があるが、実機での復旧手順は未実証。

## 操作・Stage

|キー|動作|
|---|---|
|上下|開始前の取得範囲選択|
|OK|一回だけ処理開始|
|戻る|画面を隠し処理継続、ファイラーへ戻る|
|再生|停止要求。進行中のコピー・DB操作・復元の完了を待って終了|
|同じEXEを再起動|実行中の画面を表示|

モードはnk.binのみ、Hard Disk、Hard Disk2、両方。Stage 1=DLL/COM、2=生成・IID確認、3=出力フォルダー・公開ルート登録、6=DB保護/バックアップ、7=DB初期化、4=コピー・登録、5=MTP開始通知。Stageは **1→2→3→6→7→3→4→5** と進む。

Files copied/publishedは公開成功ファイル数で、DBバックアップは含めない。Failuresは失敗回数。Errorの下のAPI名と、下部のDB状態を併せて確認する。DB操作失敗なら公開成功ファイルが先にあっても通知しない。ファイルコピーのみの一部失敗では、公開成功ファイルが1つ以上あれば通知し得る。

## 取得範囲の制限

直接・常時のボリューム共有ではなくコピーを公開する。DBバックアップも含め、列挙サイズによるコピー試行の合計は512 MiBまで、Hard Disk2の空き容量を16 MiB残す。容量不足・上限後は走査を停止する。原本のサイズ変化、ディレクトリ・DBの管理領域、別プロセスの書込みは計算に含まれない。両ディスクの完全取得は保証しない。

4 GiB以上、コピー先260文字超、深さ32以上、ロック中のファイル等は取得できない。Hard Disk2直下のMtpExport-*は過去分も除外する。初期化後の生のMediaLibrary.edbもコピー対象から除外し、初期化前の照合済みバックアップを別保持する。コピー・新規DB項目・失敗途中の項目は自動削除しない。再生によるキャンセルは進行中の同期APIの完了待ちになることがある。ワーカーのスタック予約は128 KiB。

## Error127とCOM初期化

CompatInfo.exeはOSバージョン・不足DLL/関数を表示する。上下でスクロール、OK/Windowsで再照会、戻る/再生で終了。照会したWLAN/MTP APIは呼ばないが、DLLロードの初期化は実行され得る。

初版が非対応のCoInitializeを探していた不備は、CoInitializeEx(NULL, COINIT_MULTITHREADED=0)へ修正済み。Find: は名前検索、Call: は関数実行を示す。[Microsoft CE CoInitialize](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms863914%28v%3Dmsdn.10%29)。

## 検証と解析

実ARM PEの106ケース×2ロードアドレス、計212件合格。バックアップの失敗・照合不一致・EDB使用中・未知設定ではDB初期化を呼ばず、DB初期化失敗と復元の各失敗、既存DBの非上書き、DB終了前のMTP通知抑止を検証した。テストはARM PEを2ロードアドレスで模擬APIに対して実行する。実機のCOM/DB/USB・PCの一覧/ダウンロード・DB復旧は未確認。Claude CLI読み取り専用レビューとローカルの独立静的解析を実施した。

ビルド: `python tools/ce-mtp-export/build.py`。検証: `python tools/ce-mtp-export/test_emulation.py`。

[解析レポート](../../analysis/mtp-export/REPORT.md)、[初期化漏れと削除経路](../../analysis/mtp-export/stage3-init.md)、[EDB列挙・同期・保護の根拠](../../analysis/mtp-export/db-guard-review.md)。

MtpExport.exe（33,280 bytes）SHA-256: `8e813fd372c9515dcd1ba80810c020bb624c072295c45362be9b318469465f76`。

## Stage 6 / Check DB mounts / 0x32 の修正

実機報告はCE 5.0 build 0。0x32は50（ERROR_NOT_SUPPORTED）。解析済みROMではEDBエンジンがこのプロセスで未ロードの場合も列挙が50を返すため、機種非対応やDB破損とは確定できない。

DB guard 2は、最初の列挙呼出しが50になった場合、一度だけ公開API CeMountDBVolExを専用snapshot内の不存在ファイル `__edb_probe__.edb` へOPEN_EXISTING=3で呼ぶ。新規作成・上書き・切詰めフラグは使わない。事前属性が欠損2/3、マウントも欠損2/3の場合にだけ、EDB GUIDを初期化して列挙を再試行する。

これは実DBをマウントせずにエンジンの遅延ロードを起こす処理で、50を未マウントとして通すものではない。再列挙が259で終わり、対象DBが見つからなかった場合だけ従来のバックアップへ進む。途中エラーや再度50なら停止する。予期せずprobeマウントに成功した場合は、妥当な出力GUIDだけをアンマウントして停止する。不正GUIDなら解除対象を推測しない。APIが不足している、エンジンが実際に非対応、probeが既にある等の場合も停止する。

GUIタイトルのDB guard 2を確認して試す。停止したらStage・Error・API名・画面下部のDB状態を記録する。実機でのエンジンロードとMTP取得は未確認。[遅延ロードの解析](../../analysis/mtp-export/cedb-enumeration.md)。
