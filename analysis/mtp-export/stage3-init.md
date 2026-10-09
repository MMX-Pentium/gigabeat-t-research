# Stage 3停止と媒体ライブラリ初期化の追加解析

対象は入手済み米国TシリーズROMである。MET802実機DLLとの差は未確認。実機報告 `Stage=3 / Failures=1 / 0x80004005 / Create snapshot directory` だけでは、どのDBメソッドが失敗したかを確定できない。報告対象版の工程表示はディレクトリ作成後のDB登録でも残るため、物理ディレクトリ作成失敗とは断定できない。

## 確認した初期化漏れ

`PmcCreateMediaLibrary` はCOM生成までで、DBを開く処理を呼ばない。純正 `mtpusbfn.dll` は生成（0x033a5d20）の後、0x033a5d34〜44で同じライブラリの **vtable+0x0cをthisのみで呼ぶ**。MtpExport初版にはこの呼出がない。

既知IIDのMediaLibrary実装では、+0x0cは0x03318038、+0x10は0x03318408。説明用の仮の型は以下である。メソッド名はSDKから取得したものではない。

```c
HRESULT InitializeLibrary(void *self); // vtable + 0x0c
HRESULT UninitializeLibrary(void *self); // vtable + 0x10
```

初期化は成功0、DBを新規作成した一部の経路は1、失敗は0x80004005を返す。+0x10はself+0x1010が非0のとき内部のハンドル等を解放し、同フィールドを0へ戻す。未初期化ならE_FAILを返す。純正MTPは初期化結果が0以外なら別処理へ進み、通常の転送準備を続けない（0x033a5d48〜74）。新規作成成功1も通常成功0と完全に同じ扱いではない。

CreateItemの実メソッド+0x20（0x03314e70）は0x03313590へ進み、0x033135a4〜b4で **self+0x1010が0なら即座に失敗**する。`FindOrCreateItem` はCreateItem失敗を0x032e3064でE_FAILへまとめる。COM生成・QueryInterfaceの成功と、DBの初期化成功は別である。この漏れは実機のE_FAILと整合するが、今回の原因がこの経路であることはまだ実証されていない。

## 初期化の副作用

単なる読み取り専用openではない。

- `MediaRoot` 設定を読み、`MediaLibrary.edb` のパスを組み立てる（0x033180fc〜18144、literal0x033183f4/83fcがそれぞれ文字列0x03309fd0/0x0330a000を指す）。設定取得0x033139c4は、GUIDを文字列へ変換して **HKCR `CLSID\{f1061ec9-aa03-4350-b0b3-020218d700c4}\Settings` のMediaRoot**をRegQueryValueExWで読む。取得済みdefault.fdfの値は `\Hard Disk2`。従ってこのROMの既定実パスは **`\Hard Disk2\MediaLibrary.edb`**。MET802の値は実機レジストリから読む必要がある。設定のGUIDはこのDLLに埋め込まれたCLSIDで、PMC Plugins設定から生成した実クラスが別なら同じとは限らない。
- `PMC/MediaLibraryInit` 名前付き同期オブジェクトを取得して待つ（0x033180c0〜e8、literal0x03318400が文字列0x0330a014を指す）。この名前はPMC/Startedとは別である。
- 0x033181bcで `CeMountDBVolEx`（thunk0x0331b8cc）をflags=0x80000003で呼ぶ。
- マウント失敗時は0x033181e4から作成処理0x03317ee4へ進む。ここではflags=0x80000001の `CeMountDBVolEx` と `CeCreateDatabaseWithProps`（0x03317f8c/17ff0）を使い、テーブルを作る。既存側でもLCID変更、スキーマ確認、セッション生成、flushがある。
- **初期化失敗の共通経路0x03318378〜84は、内部ハンドルを解放した後、そのDBパスへDeleteFileWを呼ぶ。** thunk0x0331b7dcのIATは0x01f270a8、coredll ordinal165=DeleteFileWと照合した。スキーマ不一致等の失敗もこの経路へ到達し得る。

したがって、+0x0cを無条件に追加して「安全な初期化」と説明してはいけない。現在の端末設定から実DBパスを確認し、既存DBの復旧可能なバックアップを確保するか、専用DBへ設定を隔離する方式を検証する必要がある。専用DBへ切り替える場合は純正MTPとのDB一致・設定変更の範囲・復元条件が別途課題になる。固定アドレスで実機へ呼ぶ方式は不可。

既存DBも削除され得ることは、マウント成功後のテーブル情報取得失敗（0x03318290）、既定スキーマとのWORD不一致（0x033182a4）、セッション/DBopen失敗（0x03318300）、flush失敗（0x03318370）から同じ0x03318378へ分岐することで確認した。既存open成功でも0x033181f8〜218の `CeChangeDatabaseLCID`、0x03318364〜70の `CeFlushDBVol` があり、読み取り専用と扱えない。LCID変更そのものが内部で更新を起こす完全条件は未確認だが呼出しはある。

バックアップ候補は、初期化を呼ぶ前に実レジストリ値を取得し、DBが存在する場合に専用の新規パスへCopyFileW(fail-if-exists)でコピーし、コピー後サイズ等を照合する方式。ただし、コピーできた事実だけではEDBの整合性を保証できない。既存の純正サービスやOSによるマウント・書込がまだないこと、必要な別ファイルや同期手順がないこと、復元時のアンマウントと再起動条件を確認する必要がある。現時点でこのバックアップ案を実装済み・復元実証済みとは言えない。別DBへ隔離しても、純正MTPが同じDBを参照することを確定しなければ公開方式として成立しない。

## mlHelper_Initとの違い

`mlHelper_Init(void)`（0x032e2ddc）は入力レジスターを使わず、0x032e9148の参照数付きopenを行う。対象は設定ストアの `\pmcstore.edb`（0x032e91dc）で、ModifiedItems設定の存在確認・不足時の追加がある。`mlHelper_Shutdown(void)`（0x032e2e64）は対応する参照数付きclose（0x032e91e4）を呼ぶ。いずれも32bitの結果を返す。

これはMediaLibraryオブジェクトの+0x0c初期化とは別である。FindOrCreateItem自体はmlHelperの初期化フラグを参照せず、渡されたCOMオブジェクトの検索・作成・設定を呼ぶ。従って、今回のCreateItem失敗に対してmlHelper_Initだけを追加する修正の根拠はない。

## 次の検証

まず各メソッド名を個別表示し、CreateItemなのかURL設定なのかを確定する。CreateItem失敗なら、初期化漏れが有力である。DBファイルのバックアップ・初期化失敗時の削除リスクを扱ったうえで、既知IIDの+0x0cを一度だけ呼び、その正確な結果を記録する実装が候補となる。MET802実機での成功およびDB互換性は未検証。
