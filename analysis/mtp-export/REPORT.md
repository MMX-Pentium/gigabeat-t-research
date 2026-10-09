# MET802の早期MTP起動とファームウェア取得

2026-10-09。実機のError 127と「CE上でコピーしてもPCのMTP一覧に出ない」という観測を受け、取得済み米国TシリーズROMで起動経路とオブジェクト登録を解析した。実機側のROMが異なるため、アドレスをそのまま適用しない。今回は端末への送信・実機変更は行っていない。

## コピーが見えない理由

MTPはファイルシステムのディレクトリを直接列挙せず、メディアライブラリDBのオブジェクト・プロパティ・親子関係を参照する。実ファイルはIDを分解したディレクトリへ格納されるため、PCに表示する名前や階層と物理パスが一致しない。

`GenerateUniqueURL`はIDの上位16bit・中位8bit・下位8bitからディレクトリとファイル名を生成する。従って単に`\Hard Disk2\apps\DiskDump`へコピーしてもMTP登録は増えない。以前のDiskDumpのREADMEで取得できるとした想定は、この実機観測と追加解析により修正した。

## 初期化と公開は別の処理

純正USB functionドライバーは`PMC/Started`イベントを無期限待機する。通常は純正起動準備後にpmcstartがsignalするため、CEScriptのアプリが終了を待たせている間は待機条件が満たされない。mstransfer.exeは媒体管理サービスであり、それを起動するだけではMTP待機解除にならない。

作成アプリは、純正媒体ライブラリを開き、既知のCOMインターフェース契約をQueryInterfaceで確認し、公開するコピーを登録した後に`PMC/Started`をsignalする方式を試す。USBドライバーのInitを二重呼出ししたり、HKLM/initの起動完了を偽装したりする方式ではない。ただしPMC/Started自体はグローバルイベントで、純正UIより前のsignalがその他の依存処理へ及ぼす影響は実機未確認。

## 元のパスを直接公開しない理由

GetObjectはライブラリURL先をCreateFileWで読むため、元ファイルへの参照オブジェクトを作ることは候補になる。しかしDeleteObjectも同じURL先へDeleteFileWを実行する。ProtectionStatusの検査を飛ばす経路があり、保護フラグだけでは元ファイルを守る保証がない。

提供アプリは専用フォルダーへ作成したsnapshotコピーのみを登録する。nk.bin等の公開元ファイルは読むだけで、その削除・移動は行わない。媒体DBには新規項目を追加し、現在のDB guard版ではバックアップ後の純正初期化・終了処理も行う。純正初期化には既存DBの変更・失敗時の削除を伴う経路があり、原本DBの読取り専用処理ではない。`\Hard Disk`と`\Hard Disk2`の直接・常時・無コピーの共有ではなく、選択範囲をコピーしてMTPへ公開する方式。この制限は意図的であり、容量不足時に両ボリューム全体の取得を保証しない。

## バージョン差の扱い

前版WiFiConnectはDLLロード・関数解決のいずれかが失敗すると一律127を表示していた。この表示だけではOSメジャーバージョン差が原因とは断定できない。一般の127は関数が見つからないエラーに対応する。[Microsoftのエラー定義](https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-)

CompatInfo.exeを追加し、OSバージョン、DLLロード直後のエラー、必要な名前付き関数の有無をスクロール表示できるようにした。照会したWLAN・MTP関数自体は実行しない。ただしDLLロードの初期化処理は実行され得る。

MtpExportはordinalによる推測呼出しをせず、名前exportと既知IID `{9CC61FEE-5285-45DE-A3EA-BF3CA888FE8B}` へのQueryInterfaceが成功することを要求する。COM契約確認はファームウェア全体の一致やUSB動作の証明ではない。不足DLL・関数・未対応インターフェースなら停止し、その失敗を表示する。

詳細: [起動条件](startup.md)、[オブジェクト登録・削除・ABI](objects.md)、[診断アプリ](../../tools/ce-compat/README.md)。実機のNK.binが取得できれば、そのROMを使った差分解析へ進める。

提供物: [MtpExportの手順書](../../tools/ce-mtp-export/README.md)。MtpExportの実ARM PEテストは212件、CompatInfoは6件合格。実機のCOM・DB・USB・Windowsでの一覧・ダウンロードは未確認。コピー・登録・起動イベントの模擬APIを用いた検証であり、実機公開成功の証明ではない。

## 実機 Stage 1 / Error 0x57 のフィードバック

CoInitialize表示で停止し、コピー・失敗件数が0という報告を受けた。旧表示は名前検索と関数実行を区別していなかった。コードでは0x57は名前検索失敗のWin32エラーであり、COM呼出しのHRESULTではない。旧版のCoInitialize名前解決は誤りで、取得済みole32.dllにもexportはない。CoInitializeEx(NULL, 0)に変更し、検索/実行を表示で区別した。初期テストのスタブが架空のCoInitializeを提供していたためこの不備を見逃した。実ROMのexport検査をビルドへ追加し、2引数・検索失敗87・S_FALSEの回帰ケースも追加した。実機での再確認はまだ。

## 実機 Stage 3 / Failures 1 / 0x80004005

物理ディレクトリ作成後のDB登録工程で失敗している。旧版のAPI表示が更新されていなかったため、FindOrCreate / SetProperty / Relate / Adjustのどれかはまだ不明。診断版で各API名と最初の失敗コード・IDを保持する。

[追加解析](stage3-init.md)で、純正の媒体DB初期化（COM vtable+0x0c）呼出しが前版に欠けていたことを確認した。未初期化CreateItemがE_FAILになるため有力な候補だが、この初期化には既存DBの削除を伴う失敗経路がある。前の診断版では初期化を自動追加せず、実機の停止APIを確認し、対象DBパス・整合したバックアップ・復旧条件を確認してから進める。MTP公開は引き続き未達・実機未確認である。

## DB FindOrCreateItemの追加報告を受けたDB guard版

実機停止APIがDB FindOrCreateItemと判明したため、既知インターフェースのDB初期化漏れを修正した。まだ新しい版の実機成功は確認していない。初期化漏れは有力な原因であり、MET802のE_FAILを唯一の経路へ特定できたという意味ではない。

共通mutex `PMC/MediaLibraryInit` を保持し、実設定から対象DBパスを取得する。EDB GUID/終端を正しく扱うマウント列挙、排他読取り、コピー・flush・全バイト照合が成功した後だけ、純正のvtable+0x0cを一度呼ぶ。未知クラス/ルート・マウント済み・バックアップ失敗等は停止する。全バイト照合前は.partial、検証成功後だけMediaLibrary.before.edbの最終名にする。

初期化結果0のみ公開へ進む。DB登録で失敗した場合は以降の登録と通知を止める。DB終了+0x10とmutex解放後にPMC/Startedを通知する。失敗した初期化が元DBを消した場合だけ、バックアップを復元用.partialへコピー・flush・全バイト照合し、元パスへrenameする。既存DBは比較結果を表示して自動上書きしない。復旧の意味上の成功や電源断に対する永続性は未実証。

[DB保護の静的根拠](db-guard-review.md)と[操作・復元状態](../../tools/ce-mtp-export/README.md)を参照。Claude CLIはユーザーがexport.cの送信を明示許可した後にレビューを実施した。未検証バックアップと復元の一時名化、復元前比較、DB登録失敗時の停止、明示128 KiBスレッドスタック等を反映した。COM/EDB/USBの実際の挙動を代替する検証ではない。

## Stage 6 / 0x32：プロセス内EDBエンジンの遅延ロード

実機はCE 5.0 build 0と報告された。DB guard 1はEDBマウント列挙で50となり、DB初期化に進まなかった。追加解析では、coredllの列挙APIがプロセス内EDBテーブル未ロード時に50を返し、ローダーを呼ばないことが分かった。別プロセスのマウント状態を示す結果ではないため、50を未マウント扱いしてはならない。

DB guard 2は公開CeMountDBVolExのOPEN_EXISTINGを専用の不存在probeパスへ呼び、欠損2/3の結果後に列挙をやり直す。作成・削除・切詰めフラグは使わず、実DBをprobeへ渡さない。再列挙完了が必要で、予期せぬ成功や不明エラーは停止する。212件のARM模擬検証に合格。実機成功は未確認。[詳細](cedb-enumeration.md)。
