# MTPオブジェクト管理の静的解析

対象は入手済みTシリーズ更新に含まれる `FW/nkbin_dump` のモジュール。MET802実機のDLLは取得していないため、以下のアドレス・ABIがそのまま適用できるとは限らない。実機操作は行っていない。

## コピーだけでは公開されない理由

通常MTPの列挙対象はCEファイルシステムのディレクトリ一覧ではなく、PMCのメディアライブラリが持つオブジェクトである。`mtpusbfn.dll` は `mlHelper.dll` のライブラリ生成、アイテム検索・作成、メタデータ調整、URL生成を使用する。`MediaLibrary.dll` / `MediaItem.dll` の公開関数はCOMのクラスファクトリーであり、任意のディレクトリを渡して公開する単純な関数は確認できなかった。

このため、ファイラーやDiskDumpで通常ファイルをコピーしたという事実と、MTPでオブジェクトが列挙されることは別である。従来 `tools/ce-diskdump/README.md` にあった「コピー先をMTPで見て取得できる」という説明は実証されておらず、今回の実機報告により成立しないことが判明した。

## IDによる実ディレクトリ構成

`mlHelper.dll!GenerateUniqueURL` はordinal 4、VA `0x032e30ec`。入力IDを以下に分解する命令がある。

|値|根拠|
|---|---|
|上位16bit|`0x032e3110: lsr r5,r6,#16`|
|中位8bit|`0x032e3128: lsr r3,r6,#8` と `0x032e3130: and r3,r3,#0xff`|
|下位8bit|`0x032e31ec: and lr,r6,#0xff`|

同関数はPMCの設定値を取得してベースパスを得る（設定番号4、`0x032e310c`）が、その番号の完全な設定名は未確認。フォーマット文字列は以下。

- `0x032e19bc`: `%s\%04x\%02x`
- `0x032e19ac`: `%s\%04x`
- `0x032e198c`: `%s\%02x.%s`

これでID別ディレクトリを作成し、その中へID下位バイトと拡張子でファイル名を組み立てる。PCで表示される名前・フォルダー構造がCEの物理パスと一致しないというユーザーの観察と整合する。

## 公開APIと呼出し順

|DLL/API|ordinal|VA|確認できた内容|
|---|---:|---|---|
|mlHelper/PmcCreateMediaLibrary|1|0x032e2f5c|r0は出力COMインターフェースポインターのアドレス。NULLは失敗。設定を読んでライブラリを生成する|
|mlHelper/FindOrCreateItem|2|0x032e2ff0|6引数。r0=ライブラリ、r1〜r3=属性条件、stack[0]=追加値、stack[4]=出力アイテムIDポインターと推定|
|mlHelper/GenerateUniqueURL|4|0x032e30ec|4引数。r0=ID、r1=拡張子または種別文字列、r2=出力WCHARバッファ、r3=文字数上限と推定|
|mlHelper/AdjustItemForMtp|5|0x032e4e10|MTPアイテムの調整。完全な引数型は未確定|
|mlHelper/SetMtpItemAttribute|6|0x032e3234|MTP属性設定。完全な引数型は未確定|
|mlHelper/mlHelper_Init|10|0x032e2ddc|初期化。完全な引数型は未確定|
|mlHelper/mlHelper_Shutdown|11|0x032e2e64|終了処理|

`FindOrCreateItem` はライブラリvtable+0x5cで検索し、失敗すると+0x20で新規アイテム作成、+0x38で属性設定、失敗時+0x24で削除する。出力IDはr7で保持される第6引数へ書く。新規作成は1、既存検索成功は0、失敗は負値を返す。プロパティID/型/オブジェクトの完全な契約は未確認で、推定ABIを実機に投げてDBを書き換える方法は採用しない。

`mtpusbfn.dll` の `0x033a372c` はフォルダー名から検索・新規作成する内部関数。同様にライブラリvtableを使用する。公開エクスポートはInit/Deinitの2個しかなく、この内部関数は安定した公開APIではない。

## dump文字列について

`mtpusbfn.dll` に `\Hard Disk2\dump\*.*`（VA0x03383648）および `\Hard Disk2\dump`（0x03383674）が存在する。それぞれ.dataの0x01f4198c/0x01f41990にポインターも存在する。しかし、そのポインターを使用する有効な処理経路は確認できなかった。現段階で「dumpへコピーすれば特別に列挙される」とは判断できない。デバッグ処理の残存文字列という可能性もある。

## DBを改変せず公開する方法

純正MTP初期化だけで任意のCEパスを一覧へ追加できるとの根拠はない。純正オブジェクト登録を流用すると既存メディアDBへの追加・プロパティ設定が必要になり、現在のライブラリABIを誤るとユーザーデータへ影響する。

代替は、USB functionのMTPトランスポート上で独自の読み取り専用responderを動かし、`\Hard Disk` と `\Hard Disk2` の実ファイルパスからそのセッション専用のobject handleを割り当てる方法。GetObjectHandles / GetObjectInfo / GetObjectをCE列挙・ReadFileへ対応させれば、既存メディアDBにもファイルの実パスにも変更は不要。USB初期化の公開ABI・純正プロセスとの排他・ホスト互換性は別途確認が必要であり、ここでは方式の妥当性までの判断である。

Firmware送信用特別オブジェクト0x0ff00000は `0x033a16e8` / `0x033a16f0` の返値で確認できるが、これは更新配送用である。任意ファイルの読出し公開を提供する根拠にはならない。

## GetObjectの実読出し経路

`mtpusbfn.dll` の0x03392d34はhandleから内部関数0x0338d0c4を通じてオブジェクトを取得する。0x03392d60〜d74はそのオブジェクトのvtable+0x18を `(this, WCHAR *out, 0x104)` で呼び、物理パスを得る。0x03392e34はそのパスを `CreateFileW(GENERIC_READ, OPEN_EXISTING)` で開き、0x03392e60でサイズを取得する。PartialObject側も0x03392fdcの同vtable+0x18→0x03393088のCreateFileWとなる。

よって、MTPデータの読出しは物理ファイルへ最終的に届く。ライブラリへ新規専用アイテムを登録し、そのURLを `\Hard Disk\nk.bin` 等へ設定できればコピー不要で公開できる可能性がある。ただしアイテムURLを設定するAPIと、その親・type・MTP形式・`mtp:oi` の完全な整合条件は未確定。

読出し前にはオブジェクトvtable+0x28で属性0xda82を取得する（0x03392dc8〜e0）。取得成功かつ値が真なら物理読出しをスキップする。この属性がprevent-copyであるとの解釈はMTP標準と周辺文字列に基づく推定。

ユーザーはDB変更を禁止していない。新規専用Exportフォルダー・アイテムの登録は目的に沿う候補であり、既存recordsの変更や削除を避けて行うならcustom responderより実装が少なく済む可能性がある。現時点では完全ABIがないため、static addressによる呼出しや既存レコードの流用を実機で試す段階にはない。

## 新規ファイル登録経路で確定したプロパティ

純正の0x033a38fcは以下の順に登録する。

1. ライブラリvtable+0x20で `type=0x0b` のアイテムを生成し、DWORDのitemIDを得る。`FindOrCreateItem` 第6引数もDWORDのitemID出力であり、IMediaItemポインターではない。
2. `GenerateUniqueURL(itemID,NULL,WCHARbuf,260)` を呼ぶ（0x033a39f4、thunk0x033b8928はmlHelper ordinal4）。
3. vtable+0x38で `SetProperty(library,itemID,2,string,byteCount)` （0x033a3a34）。この文字列は関数の第3引数。
4. 同じメソッドでプロパティ0x19へ第4引数文字列を設定（0x033a3a74）。プロパティ2/0x19の完全な表示名は未確定。
5. 同じメソッドで **プロパティ1へ生成された物理URLを設定**（0x033a3ab4）。引数byteCountは終端NULを含むUTF-16バイト数。
6. vtable+0x4cを `(library,itemID,4,parentID)` で呼ぶ（0x033a3adc）。4は親関係種別との解釈が有力だがメソッド名は未確定。
7. 元ファイルから生成URLへCopyFile（0x033a3af4）を実施して、最後にMTP属性をAdjustItemForMtpで調整する（0x033a3b24）。

従って、既存ファイルをコピーせず **新規itemIDのプロパティ1へ元の実パスを設定**する方針は具体的な候補となる。削除時にライブラリが物理URL先のファイルも削除するか等の副作用、親関係・MTP属性構造のABI、MET802実装で同じCOMvtable契約かが未確定。公開EXEで推定したCOMメソッドを実機に呼ばせる前に、これらを確定する必要がある。

## helper ABIの追加確定

ARM AAPCS風の通常引数配置でr0〜r3が第1〜4引数、第5〜6引数は呼出時SP+0/SP+4。型名は逆解析による説明名でありSDKの原型を取得したものではない。

```c
HRESULT PmcCreateMediaLibrary(void **outLibrary);
HRESULT FindOrCreateItem(void *library, DWORD type, DWORD property,
                        const void *value, DWORD byteCount, DWORD *outItemId);
HRESULT SetMtpItemAttribute(void *library, DWORD itemId, DWORD selector,
                           const void *value, DWORD byteCount);
HRESULT RelateToUnknown(void *library, DWORD itemId, DWORD unknownType,
                       DWORD relationKind);
HRESULT AdjustItemForMtp(void *library, DWORD itemId, const void *optionsOrNull);
```

`FindOrCreateItem`は入口で36バイトpush+12バイトstack確保を行うため、0x032e300cのSP+0x34が第6引数、0x032e301cのSP+0x30が第5引数となる。第3引数(property)をSetPropertyへそのまま渡せるので、**property=1/value=元実パス/byteCount=終端NUL込みUTF-16バイト数で新規item作成＋URL設定をhelper単独で行える可能性がある**。ただしその場合、作成時の検索も実パスを条件にする。既存itemが同条件で見つかれば0を返すため、その既存itemへ後続のMTP属性設定をしない処理が必要。

`SetMtpItemAttribute`は0x032e3234〜3420でselectorを0〜5へ分岐する。0/4/5はbyteCount=1、2/3は2、1は可変長。内部はライブラリvtable+0x40（MTP追加属性）へ書くので、通常プロパティのURLsetterとは別である。

`RelateToUnknown`は0x032e3424〜34a8。固定Unknown名のアイテムを `FindOrCreateItem(library,unknownType,0x19,fixedName,0x6e,&unknownId)` で取得し、ライブラリvtable+0x4c(library,itemId,relationKind,unknownId)を呼ぶ。任意の専用親フォルダーを指定する機能ではない。

`AdjustItemForMtp`は0x032e4e10から開始する3引数関数。第3引数NULL時も内部取得で処理を進める。非NULL構造体は最初のDWORDがvalid-field maskであり、少なくとも+4の親ID、+0xcの文字列ポインターを読む。全フィールドと最低サイズは未確定のため、推定構造体は使用しない。

### AdjustItemForMtpのNULL時の不足

- 0x032e4f28で通常プロパティ2をUTF-16バッファへ取得し、それを0x032e4f60でMTPのname属性へ設定する。プロパティ2が未登録ならバッファは初期化時の空文字のままになる可能性が高い。結果は実機未確認。
- ObjectInfoのfilenameも通常は同じ文字列から得る（0x032e4f88）。optionsのmask bit4 / +0x0cの文字列ポインターがあればこちらは上書きできる。ただし先のMTP name属性への空文字設定はこの上書きより前である。
- サイズは通常プロパティ0x10（8バイト）を読み、失敗時はプロパティ1の実パスを読み、FindFirstFileW（0x032e5020）で実ファイルサイズを得る。nFileSizeHighが0ならnFileSizeLowを使う。4GiB以上の扱いは保証されない。
- アイテムtype 0x0bにはデフォルトMTP形式0x3000を割り当てる（0x032e509c）。

このためFindOrCreateItem(property1)とAdjust(NULL)だけを組み合わせればURL・サイズは自動処理できそうだが、表示名が空になり得る。MTPGetObjectInfo上のfilenameとWPDが採用するname属性の相互作用も未検証。『公開APIだけで完全な任意ファイル公開が確定した』とはまだ言えない。

## COM契約の一致確認

`PmcCreateMediaLibrary` のCoCreateInstanceに渡すIIDはVA0x032e273cにあり、GUID **{9CC61FEE-5285-45DE-A3EA-BF3CA888FE8B}**、メモリー上の16バイトは `ee1fc69c8552de45a3eabf3ca888fe8b`。

クラスIDはHKLM `Software\Microsoft\Portable Media Center\Plugins` の `MediaLibrary` 値を読み、CLSIDFromStringで変換する。default.fdfの既定値は **{F1061EC9-AA03-4350-B0B3-020218D700C4}**。クラスIDをハードコードするより端末設定を尊重すべきである。

この既知IIDへのQueryInterface成功を要求すれば、単純なDLLメジャー番号比較よりCOMインターフェース契約の一致を確認できる。標準的なCOMでは同じIIDのvtable契約は変更しない。MET802がこの契約を守るかは実機未確認。

既知IIDで確認したライブラリメソッドの配置:

```c
// 引数名は逆解析から付けたもの
HRESULT CreateItem(void *self, DWORD type, DWORD *outItemId); // +0x20
HRESULT SetProperty(void *self, DWORD itemId, DWORD property,
                    const void *value, DWORD byteCount);    // +0x38
HRESULT Relate(void *self, DWORD itemId, DWORD relationKind,
               DWORD targetItemId);                        // +0x4c
```

type=8はAdjustItemForMtpの0x032e50b8〜50d0でMTP形式0x3001（association）へ変換される。親関係種別4は純正フォルダー作成処理の0x033a3ad0で使用される。

## 元ファイルへの直接URL登録の削除リスク

genericオブジェクト削除の0x033a7f04はURL先をDeleteFileW（0x033a7f58）で削除してからライブラリレコードも削除する。従って、元のnk.bin等を直接URLへ設定したaliasは、PCから削除されると元ファイルを失う可能性がある。

self+0x22cが0の場合は、0x033a7f3cでObjectInfo+6のWORD ProtectionStatusを読み、1なら即エラーを返して物理削除を避ける。しかしself+0x22cが非0の場合はこの検査を飛ばす。そのフラグの完全な意味は未確定。SetObjectProtection等でPCから保護を解除できるかも未確認。

ProtectionStatusは `SetMtpItemAttribute` selector3ではない（selector3は `mtp:uRating`）。`AdjustItemForMtp` のoptions mask0x20と+0x18のWORDがObjectInfoのProtectionStatusへ設定される。表示名mask4/+0xc、サイズmask0x10/+0x14等を含め、少なくとも+0x20まで読み取る。

保護解除や強制削除の全経路を確定するまで、公開アイテムのURLは専用Exportディレクトリへコピーしたsnapshotだけを指す方がよい。これならPC側の削除があっても元ファームウェアファイルへ到達しない。必要容量とコピー時間は増えるが、復旧用nk.binの元を保持できる。

## MTPルートへのフォルダー登録

GetObjectHandles経路0x033a5f18では、MTP親0（全件）をフィルター親-1へ、親0xffffffff（ルート）をフィルター親0へ変換する。0x033a561cのフィルター設定後、ライブラリvtable+0x68で列挙する。専用公開フォルダーには明示的な親0の関係が必要。

MediaLibraryのRelate（vtable+0x4c、VA0x03315eb8）は、ターゲット親0なら0x03315f10〜f14で存在確認を省略し、0x03315fec/16028で親フィールドをDBプロパティ0x50003へ0として書く。親取得（vtable+0x48、VA0x03315c4c）は関係種別4の同フィールドを読み、lowID=0なら0x03315e10〜e20で出力親を0xffffffffにする。

従って`Relate(library, exportRootId, 4, 0)`がルート登録の契約であり、ターゲット0は特別に許される。提供アプリはこの成功を必須にし、Adjust optionsのmask0x21（親と保護）・+4親0xffffffff・+0x18保護1を指定する。子フォルダーとファイルは作成した親IDへ関係4で接続する。この契約は当該米国ROMの静的解析で確認したもの。MET802での表示は未確認。
