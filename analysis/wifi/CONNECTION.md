# 純正画面起動前のAP認証・IP取得

## MET802実機ダンプによる更新（2026-10-10）

実機のNK.binで、米国版とはWLAN_Connectの引数と保存APレコード構造が異なることが判明した。以下は米国版を解析した時点の記録であり、記載した7引数ABIと0x370バイトのレコードをMET802へ適用しない。現在の根拠は[MET802実機ダンプの解析](met802-firmware.md)、更新アプリは[WiFiConnect手順書](../../tools/ce-wifi/CONNECT.md)を参照。

2026-10-09。前回のWiFiHoldに続く解析。ユーザーから「純正アプリ起動前は接続できず、純正アプリで接続した後も閉じると切断する」という実機観測を受け、接続設定の読込と接続APIを追加調査した。今回のアプリは機器なしで検証し、端末へ送信していない。

## 原因と必要な処理

WiFiHoldは電源ONだけを行っていた。純正Podcastは別途、保存済みAP設定を読み、WLAN_SetIPConfigとWLAN_Connectを呼ぶ。WLAN_ConnectはSSID・認証方式・暗号方式・鍵をWZCへ渡し、AP接続イベントとIP取得を待つ。PowerOffにはWZCの接続先リストを空にする処理、Podcastの終了経路にはWLAN_Disconnectもあり、電源を戻すだけでは接続設定を復元できない。

```mermaid
flowchart TD
  A[SettingDB.edbの保存済みAP] --> B[電源ON・初期化待ち]
  B --> C[保存IP設定を適用]
  C --> D[WLAN_ConnectにSSID・認証方式・鍵を渡す]
  D --> E[WZCが認証・接続]
  E --> F[TCP/IP側がDHCP取得]
  F --> G[WLANLibが実効IPを照会]
  G --> H[バックグラウンドで電源・リンク・IPを監視]
  H -->|切断| B
```

固定IPの保存設定ではDHCPを使わない。接続先は純正で登録したものから選ぶ。鍵の生成・WPA処理・接続イベント処理はROMの既存APIを利用し、認証実装を独自に置き換えない。

## 純正画面より前に使える根拠と未確認事項

ROMのHKLM\\initはdevice.exe=Launch20、gwes.exe=30、tsbFRUP.exe=78、tsbStart.exe=79、pmcstart.exe=80の依存順になっている。WZCSVC.dllはDrivers\\BuiltIn\\ZeroConfig（Order4、Prefix ZCF、Index1）として登録されている。したがってWZCは純正GUIアプリそのものによって開始される構成ではない。ただし登録内容だけでは、検証機でその時点のWZC・無線ドライバーが使用可能になっていることを保証しない。

新アプリはtsbStartが未起動ならWLAN_PowerOnを直接呼ぶ。保存設定はWiFiCommonのGetInstance/GetNetCfg経由で読めるABIを復元した。保存DBは`\Hard Disk\SettingDB.edb`、AP設定は最大5件、1件0x370バイト。初回設定や鍵の入力は今回実装せず、純正で登録済みの設定を利用する。

EDBは複数プロセスから同時にマウントできる仕様だが、純正設定DLLを含む実機での競合は未確認。[MicrosoftのCeMountDBVolEx仕様](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/aa517182(v=msdn.10))。GetInstanceはDBマウント・作成APIを内部で使うため、アプリ側が設定更新APIを呼ばなくても完全な読み取り専用とは保証できない。

## 認証とDHCPの実装で確認したこと

- WLAN_Connectは通常ARM ABIの7引数。純正と同じInfrastructure=1、保存済み認証・暗号enum、keyIndex、鍵、keyLengthを渡す。
- WEPではhex鍵を変換し、TKIP/AESでは64文字hex鍵を変換するかWZCPassword2Keyを利用する。さらに純正の鍵加工を経てWZCへ登録する。
- 接続状態はBSSIDで照会する。実効IPはGetAdaptersInfoでKS7010SD1を探し、0.0.0.0を無効として扱う。
- IPがまだなければNotifyAddrChangeとキャンセルイベントを最大45秒待つ。WLANLibはDHCPパケットを自前で送らず、OS側の取得結果を待つ実装。
- 保存IP設定と実効IPは別API。SetIPConfigはEnableDHCP・IP・mask・gateway・DNSのレジストリ設定とNDISへの反映処理を持つ。
- 公開Disconnectは全インターフェースのIpReleaseAddressを呼ぶため、無線以外のインターフェースも影響を受け得る。古いIPを誤認しないための利用にはこの副作用がある。

DHCPのパケット処理・リース更新の全状態機械までは逆解析していない。今回必要な純正アプリ側の接続開始、認証情報の受渡し、IP設定、取得待機の経路を確認した。実効IPがあってもVNCの疎通やインターネット到達を保証しない。

詳細: [接続API・引数・イベント待機](connection-api.md)、[保存AP設定・純正アプリの呼出し](profiles-connect.md)。起動設定は`python analysis/wifi/extract_startup.py`で再抽出できる。

## 提供アプリと限界

WiFiConnect.exeの操作・実装上の注意は[手順書](../../tools/ce-wifi/CONNECT.md)を参照。純正画面起動前にファイラーから保存APへの接続を開始できるようにした。実機での成立は未確認であり、成功と断定していない。純正アプリの切断・OFFを抑止するパッチではなく、切断後に再接続する方式なので、その瞬間のVNCセッションは切れる可能性がある。OSサスペンド中の接続維持も未対応。

機器なし検証は実ARM PE・2ロードアドレスで56件合格。API引数、保存設定の境界、リンク/IP監視、再接続、停止・キャンセル、スレッド生成失敗時の後始末を確認した。APIスタブを使うため純正DLL内部や実機の接続成立は未検証。アプリSHA-256は`c75fa6d7a546516a743004c775eef43bf0badda5b4e2cbe558b74171458fac41`。
