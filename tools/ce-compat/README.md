# CompatInfo：実機のCE・DLL互換性診断

`generated/CompatInfo.exe` をファイラーから起動してください。上下で一覧をスクロール、OKまたはWindowsで再照会、戻るまたは再生で終了します。ファイルや秘密情報は出力しません。

表示内容は次のとおりです。

- `CE major.minor build ...`：実機のOSバージョン。GetVersionExWが取得できなければそのエラー。
- 各DLLの `loaded` または `load error N`：LoadLibraryW直後のエラー番号。
- WiFiConnectが必要とする12個の関数、MTP関連8個の関数について、名前による検索結果 `present` または `missing N`。

127は関数解決に関係するエラーですが、どのDLL・関数に起因するかは実機結果を確認する必要があります。メジャーバージョン差のみで原因を確定できません。名前の一致はABI互換性や機能正常動作まで保証しません。

DLLはすべて `\Windows\...` から読み込みます。存在確認したWLAN、設定DB、MTPの関数そのものは呼び出さず、ordinalによる代替解決も行いません。ただしWindowsのLoadLibrary/FreeLibrary自体がDLLの初期化・終了処理を実行する可能性があるため、完全に副作用がないとの保証はありません。

ビルドは既存のLLVMを使用します。

```powershell
python tools/ce-compat/build.py
python tools/ce-compat/test_emulation.py
```

ARMエミュレーション6件：2配置アドレスで、成功・DLLロード失敗126・関数検索失敗127の表示、戻るによる終了、照会した機器APIが呼ばれないことを確認。実機は未検証です。DLLのファイル版取得は実装していません。
