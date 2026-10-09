# Stage 6 / Check DB mounts / 0x32 の解析

対象は手元の米国向け更新ROM。MET802の実ROMはまだ取得していないため、下記のアドレス・DLL名・ABIが実機でも一致するとは断定しない。

## 確認した原因候補

`coredll.dll` ordinal1165 `CeEnumDBVolumes`（VA `0x03f9661c`）は、EDBエンジンがこのプロセスで未ロードの場合、**列挙を開始せずERROR_NOT_SUPPORTED（50）を返す**。したがって今回の50は「DBが破損した」「EDBが機種に存在しない」の証拠ではない。

- 16バイトが全`ff`ならVA `0x03f966d0`からCEDBのカーネルAPI `0xf000af14`へ進む。
- 全`ff`ではなく先頭バイトが`ff`なら、EDBテーブルポインター`0x01fffbc4`を参照する。
- テーブルがNULLならVA `0x03f966c4`で50を設定してFALSEを返す。ここではローダーを呼ばない。
- EDBの開始値`{0xff,0,0,0}`は、VA `0x03f9667c`〜`a4`で全`ff`に変換して、テーブル+`0x2c`の列挙関数へ渡す。

一方、`CeMountDBVolEx`（VA `0x03f96a38`）はテーブルがNULLならVA `0x03f95060`のローダーを呼んでから再確認する。ローダーは`sqlcese30.sys.dll`を`LoadLibraryW`し、0xccバイトの関数テーブルを確保して`Edb*`エクスポートを`GetProcAddressW`で解決する。この違いから、**純正DB初期化前の列挙だけが50となる遅延ロード状態**が有力。ただし実機での直接確認はまだない。

## 50を「未マウント」と解釈してはいけない

このテーブルはプロセス内のAPI解決状態であり、他プロセスで対象DBがマウント済みかどうかを証明しない。[MicrosoftのCeMountDBVolEx仕様](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/aa517182%28v%3Dmsdn.10%29)でも、同じEDBを複数プロセスがマウントでき、GUIDはシステム内で共通とされている。

CEDBを全`ff`から列挙して対象パスが出なかった場合も、EDBの検査を代替しない。CEDB開始値が全`ff`であることは[CREATE_INVALIDGUID仕様](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms923952%28v%3Dmsdn.10%29)と一致する。手元ROMのCEDBカーネル列挙の終端エラーについては、この調査で直接の逆アセンブル根拠を取得できていない。

## 原本をマウントせずにEDB列挙する候補

手元ROMには`sqlcese30.sys.dll`の名前付きexport20 `EdbEnumDBVolumes`（VA `0x035702d8`）がある。coredllが渡す引数は`BOOL(void *guid16, WCHAR *path, DWORD pathChars)`の3引数。ラッパーはポインターを必要に応じてマッピングして`SqlCeEnumDBVolumes`（VA `0x0353dc64`）を呼ぶだけで、直接のマウント・作成・削除はない。

- **直接このexportを呼ぶ場合は全`ff`で開始する。** `ff0000…`をそのまま渡すと開始指定ではなく既存GUID検索になる。
- 終端はVA `0x0353dd4c`〜`54`で259を生成し、`0x0353de54`でSetLastErrorしてFALSEを返す。
- バッファ不足は122。GUIDの先頭が`ff`でなければ引数エラー経路へ進む。

よって、CeEnumDBVolumesのEDB列挙が50で停止した場合に、既存の純正SQL DLLをロードして**名前付きexportを確認した後に列挙だけを行う**方法は候補になる。新規DBや原本をCeMountDBVolExで開く方式より副作用を限定できる。ただしLoadLibrary自体の初期化副作用と実MET802のABIは未確認であり、名前解決失敗・列挙途中失敗・未知終端は引き続き停止すべきである。DLLの固定序数や固定アドレスに頼った実行は避ける。

異なるDB方式へ対応する案ではEDBとCEDBを別々に検査し、対象パスがどちらかにあれば停止する。EDB検査が完了していない50を、単に成功へ変換しない。全バイト照合済みバックアップと排他読取りの既存条件も維持する。

## 公開ABIでエンジンを起動する方法

実装候補としては内部SQL exportへの依存より、公開ABIの`CeMountDBVolEx(guid, probePath, NULL, OPEN_EXISTING=3)`を優先できる。**原本ではなく、新規snapshot内の存在しない専用probeパス**を使い、事前属性照会が2/3以外なら中止する。

- coredll VA `0x03f96a4c`〜`68`は、flagsの高ビットを調べずにテーブルNULL時にローダーを呼ぶ。`CeMountDBVol`とは異なり、`0x80000000`フラグは必要ない。
- VA `0x03f96a84`は高ビットだけを消してEDBに渡すため、3は3のまま。
- SQLの`EdbMountDBVol`（export34、VA `0x0356fc10`）も4引数をそのまま`SqlCeMountDBVol`へ渡す。
- SQL VA `0x0353d7e0`〜`e4`のflags3分岐は`0x0353d840`へ進む。新規作成用0x40（flags1）、作成も許す0x80（flags4）、切詰め0x100（flags5）、flags2の削除/再作成経路を通らない。

[Microsoft CeMountDBVol仕様](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/aa517180%28v%3Dmsdn.10%29)もOPEN_EXISTINGを「既存のみ、存在しなければ失敗」としている。probeの失敗が2/3の場合だけEDB列挙を再試行する。予想外の成功時は返されたGUIDをアンマウントし、成功と見なさず停止する。マウント失敗を「未マウント」の代わりにはせず、再列挙の正常終端を必要条件にする。

これによりDLL/エンジンの遅延初期化は実行されるため、副作用が完全にないという説明はしない。実MET802での契約一致と、電源断・他サービスとの競合は未検証。

## 採用した実装と検証範囲

実機のOS表示はCE 5.0 build 0だった。DB guard 2は公開ABIによる不存在probe方式を実装した。内部SQL export直接呼出しやCEDBへのフォールバックは採用していない。EDB検査が完了していない状態で他方式の列挙だけを根拠に初期化しない。

SetLastError(0)で過去のエラーを消してから列挙・属性・probe操作を実行する。最初の50に対して一度だけ試行し、再度50や列挙途中の50は停止する。probe成功時の出力GUIDはEDB識別子かつinvalid/system sentinel以外であることを確認し、そのGUIDのみ解除する。解除失敗でエラーが0なら31へ正規化して停止する。

ARM模擬APIでは212件に合格した。遅延ロードから完全な列挙・バックアップ・初期化へ進む経路と、ロード後の対象DBマウント検出、未知API・probeの各エラー・不正GUID・再試行制限を検証した。Claude CLI読み取り専用レビューも実施した。実際のMET802 DLLと、ファイルAPI/EDBの競合・電源断時の挙動は未確認。
