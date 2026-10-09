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

提供アプリは専用フォルダーへ作成したsnapshotコピーのみを登録する。原本は読むだけで、既存オブジェクトの変更・削除を行わない。`\Hard Disk`と`\Hard Disk2`の直接・常時・無コピーの共有ではなく、選択範囲をコピーしてMTPへ公開する方式。この制限は意図的であり、容量不足時に両ボリューム全体の取得を保証しない。

## バージョン差の扱い

前版WiFiConnectはDLLロード・関数解決のいずれかが失敗すると一律127を表示していた。この表示だけではOSメジャーバージョン差が原因とは断定できない。一般の127は関数が見つからないエラーに対応する。[Microsoftのエラー定義](https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-)

CompatInfo.exeを追加し、OSバージョン、DLLロード直後のエラー、必要な名前付き関数の有無をスクロール表示できるようにした。照会したWLAN・MTP関数自体は実行しない。ただしDLLロードの初期化処理は実行され得る。

MtpExportはordinalによる推測呼出しをせず、名前exportと既知IID `{9CC61FEE-5285-45DE-A3EA-BF3CA888FE8B}` へのQueryInterfaceが成功することを要求する。COM契約確認はファームウェア全体の一致やUSB動作の証明ではない。不足DLL・関数・未対応インターフェースなら停止し、その失敗を表示する。

詳細: [起動条件](startup.md)、[オブジェクト登録・削除・ABI](objects.md)、[診断アプリ](../../tools/ce-compat/README.md)。実機のNK.binが取得できれば、そのROMを使った差分解析へ進める。

提供物: [MtpExportの手順書](../../tools/ce-mtp-export/README.md)。MtpExportの実ARM PEテストは80件、CompatInfoは6件合格。実機のCOM・DB・USB・Windowsでの一覧・ダウンロードは未確認。コピー・登録・起動イベントの模擬APIを用いた検証であり、実機公開成功の証明ではない。

## 実機 Stage 1 / Error 0x57 のフィードバック

CoInitialize表示で停止し、コピー・失敗件数が0という報告を受けた。旧表示は名前検索と関数実行を区別していなかった。コードでは0x57は名前検索失敗のWin32エラーであり、COM呼出しのHRESULTではない。旧版のCoInitialize名前解決は誤りで、取得済みole32.dllにもexportはない。CoInitializeEx(NULL, 0)に変更し、検索/実行を表示で区別した。初期テストのスタブが架空のCoInitializeを提供していたためこの不備を見逃した。実ROMのexport検査をビルドへ追加し、2引数・検索失敗87・S_FALSEの回帰ケースも追加した。実機での再確認はまだ。

## 実機 Stage 3 / Failures 1 / 0x80004005

物理ディレクトリ作成後のDB登録工程で失敗している。旧版のAPI表示が更新されていなかったため、FindOrCreate / SetProperty / Relate / Adjustのどれかはまだ不明。診断版で各API名と最初の失敗コード・IDを保持する。

[追加解析](stage3-init.md)で、純正の媒体DB初期化（COM vtable+0x0c）呼出しが前版に欠けていたことを確認した。未初期化CreateItemがE_FAILになるため有力な候補だが、この初期化には既存DBの削除を伴う失敗経路がある。今回の診断版では初期化を自動追加せず、実機の停止APIを確認し、対象DBパス・整合したバックアップ・復旧条件を確認してから進める。MTP公開は引き続き未達・実機未確認である。
