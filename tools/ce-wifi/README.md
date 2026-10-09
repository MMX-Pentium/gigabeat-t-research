# MET802用 WiFiHold

追補：実機観測で電源復帰だけでは接続できなかったため、保存APの認証・IP取得を行う[WiFiConnect](CONNECT.md)を追加した。新しく接続を試す場合はそちらを使用する。本書は旧版の動作記録。

純正画面の使用中も無線LAN電源を復帰させるための検証用常駐アプリ。ARM / Windows CE 5向け。**実機動作は未確認**。今回はユーザーの指定により端末へ送信せず、静的解析とARMエミュレーションまで実施した。

約2秒ごとにWLANLibの電源状態を読み、OFFだった場合だけ純正tsbStartへONメッセージを送る。tsbStartのウィンドウが存在しない場合はWLANLibを直接呼ぶ。電源ONのまま接続が切れている場合、再接続は強制しない。短時間の切断、APへの自動再接続、IP取得、サスペンド中の維持は保証できない。

## 配置と起動

1. ZIPをPCで展開する。既存のKeyFilerとCEScriptを利用する。
2. 機器なしで送信計画を確認する: `powershell -ExecutionPolicy Bypass -File .\deploy.ps1 -DryRun`
3. 後日転送する場合はMET802を接続し、同じコマンドから`-DryRun`を外す。既定の機器番号は0、ストレージIDは`s10001`。複数機器やID変更時は`-Device`と`-Parent`を指定する。
4. USBを外してKeyFilerを開き、`\Hard Disk2\firmware\WiFiHold.exe`を選んで起動する。
5. WiFiHoldで「戻る」を押して画面を隠し、KeyFilerのExit filerで終了する。純正画面へ戻った後も監視プロセスが残る設計。

**WiFiHoldをCEScriptのapp命令に直接指定しないこと。** CEScriptを実行する純正処理はアプリ終了を待つため、常駐アプリを指定すると純正画面の起動を待たせてしまう。このパッケージのdeploy.ps1はWiFiHold.exeだけを送信し、CEScriptを変更しない。Firmware形式の転送は既存の配送機構によりUSB切断後の再起動を引き起こす可能性がある。

## キー操作と表示

| 操作 | 動作 |
|---|---|
| 戻る | 画面を隠し監視を継続。ファイラーがあれば前面に戻す |
| 再生 | 監視を停止して終了。進行中のWLAN呼び出しの完了を待つ |
| OK / Windows | 表示を再描画 |
| 同じEXEを再び起動 | 常駐中なら既存の画面を表示 |

`Power`は電源状態、`Link`はWLANLibが返す接続状態。Link connectedでもIP取得や通信成功までは示さない。`ON requests`は復帰要求回数、`API error`は最後の照会・要求のエラー、`Last ON`は復帰要求の経路。OFF表示は要求前の標本なので次の周期に反映される。

再起動後は自動起動しないため、各起動でファイラーから実行する。停止しても電源OFF命令は送らない。以後の電源制御は純正アプリに任される。OSがサスペンドしている間は監視スレッドも動作できない。

アプリ自身は設定ファイル、CEScript、認証情報、レジストリを変更しない。ただし呼び出す純正WLAN_PowerOnには地域設定に従うCountryCodeの設定処理がある。元のSSID・認証情報を初期化する処理は今回の静的解析では見つかっていない。

## ビルドと検証

ソースはwifi.c、最小CE宣言はce_abi.h。既存の承認済みLLVMとPython環境で`python tools/ce-wifi/build.py`、`python tools/ce-wifi/test_emulation.py`を実行する。実際のARM PEに再配置とAPIスタブを適用した36ケースが合格。純正DLL内部、実スレッドの並行実行、実機の接続維持はこのテストの対象外。

同梱WiFiHold.exe: 9,216 bytes、SHA-256 `ab5ee7fd3c2e69c7c71125b62fc2b1f1a2a30eab61786660af567570991e5b4f`。
