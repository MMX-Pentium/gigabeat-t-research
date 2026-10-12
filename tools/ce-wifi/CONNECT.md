# WiFiConnect — 純正保存APで接続する常駐アプリ

WiFiHoldで不足していた、保存済みAP設定の読込・認証・IP取得を追加した別アプリ。純正画面起動前のKeyFilerから開始し、純正画面へ戻った後も切断を監視して再接続する設計。**2026-10-12、ユーザーからv4で接続できたとの実機報告を受けた。** 接続できたことは確認されたが、長時間の維持、純正アプリとの全競合条件、サスペンド復帰は未確認。

この改訂版はMET802実機から取得したNK.binを基準に再構築した。画面タイトルは **WiFiConnect - MET802 dump v4**。v4ではIP未取得コードの機種差を修正した。詳細は[IP状態の追加解析](../../analysis/wifi/met802-ip-status.md)を参照。v2では保存AP選択前に`Error:127 WLAN_Connect`が表示されたため、接続APIの解決処理を変更した。131文字の装飾名がOS側で処理されない可能性はあるが、長さ制限を原因と断定できる証拠は得られていない。旧版と実機版では接続APIが7引数から10引数、保存APレコードが0x370から0x8e0バイトへ変わっていた。

名前による解決が成功すれば、その結果を使う。失敗時にだけMET802専用のordinal7候補を調べ、短名で取得したPowerOnとConnectCancelがそれぞれordinal36・8と同じポインターであること、候補がPowerOnの0x900バイト前であること、候補の先頭32バイトがダンプの非再配置ARM命令列と一致することをすべて確認する。どれかが異なれば接続せず停止する。未知のDLLへ無条件でordinal7を呼ぶ処理ではない。この照合はDLL全体の同一性やROM以外の不正なコードを完全保証するものではない。[名前解決の解析](../../analysis/wifi/met802-name-resolution.md)を参照。

認証・DHCPはROMのWLANLib/WZC/TCPIPを利用する。SSIDや鍵をPCで入力し直す必要はない。純正でAPを登録済みで、`\Hard Disk\SettingDB.edb`が存在することが前提。新規AP登録やパスワード変更は今回のアプリにはない。対象はOpen・Shared/WEP・WPA-PSK・WPA2-PSKの一般AP。Enterprise認証、未知の認証方式では接続を開始せず独自エラー0x10013を表示する。公衆無線LANサービスの追加ログオンには未対応。

## 起動手順

1. ZIPをPCで展開する。送信計画だけの確認は `powershell -ExecutionPolicy Bypass -File .\deploy-connect.ps1 -DryRun`。
2. 後日端末へ送る場合はUSB接続し、同じコマンドの`-DryRun`を外す。既定の機器番号0・ストレージID`s10001`が異なる場合は`-Device`と`-Parent`を指定する。送信対象はWiFiConnect.exeだけ。
3. USBを外し、既存KeyFilerで`\Hard Disk2\firmware\WiFiConnect.exe`を起動する。旧WiFiHoldが常駐していれば先に再生キーで終了する。
4. 上下で保存APを選び、OKで接続を開始する。1件でもOKを押す。IPが表示されるまで待ち、PCからVNCで疎通を確認する。
5. 戻るで画面を隠すと監視を継続する。そのままファイラーを使える。純正画面へ戻す場合はKeyFilerをExit filerで終了する。

**WiFiConnectをCEScriptのapp命令へ直接指定しないこと。** 純正起動処理が常駐アプリの終了を待ってしまう。既存のCEScriptはKeyFilerのまま利用する。Firmware形式の送信はUSB切断後の再起動を起こす可能性がある。

## キー操作

|キー|動作|
|---|---|
|上下|接続開始前の保存AP選択|
|OK|接続・監視開始。設定取得失敗時は再読込し、成功後もう一度OKで開始。DLL/API欠損時は開始せず、更新版への交換が必要|
|戻る|画面を隠す。接続・監視は継続|
|再生|監視と接続待機をキャンセルして終了|
|Windows|表示を再描画|
|同じEXEを再起動|既存の常駐画面を表示|

APを変えるには停止・終了して再起動する。OS再起動後の自動起動は未実装。停止時に電源OFFやDisconnectは呼ばない。進行中の接続はキャンセルし、ワーカー終了後にDLLを解放する。純正APIの初期化が止まらない場合、終了にも時間がかかり得る。

## 表示と動作

画面は電源投入、古い接続・リース解放、保存IP設定適用、AP認証/DHCP待機、リンク・IP確認、接続監視、失敗の各段階を表示する。`Attempts`は接続試行回数、`Error`は最後の処理エラー。画面下部には`Resolve:`で起動時に最初に読み込めなかったDLL/API名、`Call:`で接続処理の直前のAPI名を表示する。`Resolve: WLAN_Connect / ...`ではPowerOn anchor・Cancel anchor・ordinal 7・layout・prologueのうち不一致になった段階を表示する。`Name lookup GLE`は長名を検索する直前にOSエラーを0へ初期化し、検索失敗直後に取得した値。表示0の場合はOSから追加のエラー番号が得られていない。DLL読込エラーはOSのエラー番号（未設定時126）、エクスポート欠損は127。MET802のWLANLibはIP未取得を22、接続キャンセルを30として扱う。v3までの監視は旧ROMの21を待っていたため、22で接続開始前に待機を繰り返していた。v4は22の場合に保存APへの接続を開始する。他の照会エラーでは既存接続を解除しない。0x10000以降の独自エラーは保存設定の取得・妥当性検査失敗を表す。0x10013（10進数65555）は未対応のAP認証方式。

電源・リンク・実効IPを約2秒ごとに確認する。接続処理が失敗したら15秒間隔で再試行する。AP認証・IP取得の同期APIは別スレッドで実行し、IP取得待機には純正の最大45秒の通知待機がある。IP表示は通信成功の保証ではない。VNCの待受アドレス・APの隔離設定なども疎通に影響する。

照会や電源投入の失敗は2秒後に再確認する。実効IP照会のエラーが「IPなし」以外の場合、既存接続を解除しない。選択したAPと異なるSSIDへ接続中の場合は、選択APへ接続し直すため現在の接続を解除する。

## 副作用と限界

- 純正WLAN_Disconnectを再接続前に呼び、古いIPを新規接続成功と誤認しにくくする。このAPIは**全インターフェースのDHCPアドレスを解放する実装**で、無線以外にも影響し得る。健全な接続を繰り返し解除する処理にはしない。
- 保存APのIP設定をWLAN_SetIPConfigで適用するため、EnableDHCP、IP、mask、gateway、DNSのレジストリ設定が更新され得る。PowerOnにはCountryCode設定もある。任意の設定を作るのではなく純正保存値を渡す。
- WiFiCommonのGetInstanceは既存EDBをマウントし、論理DBの作成APIも内部で呼ぶ。EDBファイル不在なら開始しないが、既存ファイル内の論理DB欠落時の作成までは禁止できない。設定のFlush/Set/Add/Deleteは呼ばない。完全な読み取り専用とは保証できない。
- 認証鍵は画面・ログ・ファイルへ出力しない。AP選択画面にはSSIDを表示する。取得設定はプロセスメモリに保持し、終了時に消去する。
- 純正アプリのOFF/Disconnectを抑止する方式ではないため、瞬間的な切断とVNCセッション切れは残る。OSサスペンド中の維持は未対応。
- MET802実機ROMで必要DLL・全API名・保存AP構造を確認した。純正画面より前に全依存DLL・WZC・ドライバーが初期化済みか、AP認証・DHCPが実際に成功するかは未確認。802.1Xや証明書認証も未対応。
- 新WLAN_Connectの追加3引数は0/null/nullを渡す。追加ログオン関数はmode=0でログオン処理を省略することを解析で確認したが、特殊サービスのmodeを再現する機能はない。

ソースからは`python tools/ce-wifi/build.py --connect`でビルドする。既定では`MET802_firmware/generated/nkbin_dump`のcoredllとWLANLib/WiFiCommonに対し、全静的importのordinalと全動的API装飾名を検証する。Connectの名称・ordinal・anchor距離・非再配置コード指紋を対象DLLから生成し、対応外のレイアウトならビルドを停止する。別の抽出先は`--firmware PATH`で明示する。生成物の`connect-build-report.json`に対象DLLのハッシュと検証APIを記録する。旧WiFiHoldは`--connect`なしで別にビルドできる。[MET802実機ROMの解析レポート](../../analysis/wifi/met802-firmware.md)に変更の根拠を記録している。[旧ROMの追加解析レポート](../../analysis/wifi/CONNECTION.md)は比較用の参考資料。

## 機器なしの検証結果

実ARM PEを2通りのロードアドレスで実行し、44ケース×2の88件が合格。実機ネイティブAPIの10/6引数とスタック位置、保存設定の0x8e0ストライド・境界、未対応認証の停止、AP選択、切断後の再試行、非表示中の監視、キャンセル、スレッド生成失敗、DLL解放、鍵の非表示・終了時消去に加え、仮定した128文字制限、ordinal呼出しABI、誤ったanchor・距離・命令列の拒否、Resolve/Callの表示区別、MET802のIP未取得22からの接続開始と旧番号21の拒否を検証した。APIはスタブであり、ROM内部の実動作・実スレッド競合・AP認証・DHCP通信を確認したものではない。旧WiFiHoldのバイナリは今回変更していない。

WiFiConnect.exe: 27,648 bytes、SHA-256 `2bb560228b9d1a30587e38df75c2b5e43191ca4b3520145509caa089af37b82d`。再現: `python tools/ce-wifi/test_connect_emulation.py`。
