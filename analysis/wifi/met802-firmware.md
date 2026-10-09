# MET802実機ダンプによるWiFiConnectのABI修正

2026-10-10。ユーザー取得の `MET802_firmware/NK.bin` をローカルで展開して静的解析した。実機での接続試験は未実施。ここで示すVAはこのダンプの値であり、アプリが固定アドレスを呼ぶための値ではない。

追補：v2の実機では、AP選択前に `Error:127 WLAN_Connect` が表示された。10引数版の名前はROMに存在するものの、実行時の名前解決に成功していない。これはAP認証やDHCPの失敗ではない。名前解決とv3の検査付き取得については[名前解決の追加解析](met802-name-resolution.md)を参照。

## 判明した原因

MET802のWLANLib.dllは、US版Tシリーズ1.2の7引数 `WLAN_Connect` を公開していない。代わりに10引数版と構造体版を公開する。旧WiFiConnectのGetProcAddress対象名が存在しないことを確認した。これはError127の具体的な原因候補となる。ユーザーの旧画面には失敗API名がなかったため、その実行時Error127がこの箇所だったこと自体は未確定。

さらにWiFiCommon.dllの保存プロファイルはUS版の `0x370` バイトから `0x8e0` バイトへ拡張され、SSID等の先頭フィールドは12バイト後方へ移った。DLL名が同じでも旧レイアウトの利用はできない。OSはユーザー報告どおりCE 5.0であり、メジャーバージョン差だけではこの不一致を説明しない。

## ダンプと展開

入力は15,735,967バイトのB000FF形式で、156レコード、ROM表に191モジュールと35ファイルを持つ。ROM範囲は `0x88128000..0x8908cb08`。

ユーザーの明示許可を得て[extract-wince-rom](https://github.com/gweslab/extract-wince-rom) と依存の[WinCE Decompressor](https://github.com/KodaSec/wince-decompr) を追加した。前者の使用コミットは `5eedf30beced801fa753b9ab693cd06bb5068133`、後者は `d08163aeda0dec22dbcc363dabf80606413d119c`。ROMのバイト列を変更する再配置推測を避けるため `--fs=raw` を使用した。生成PEは解析用であり、そのまま端末へ再配置して実行するためのものではない。展開ツール自身も完全な独立検証済みとはしていない。

再現手順は `python analysis/wifi/analyze_met802.py`。抽出物、比較JSON、逆アセンブルはgit除外の `MET802_firmware/generated/` に出力する。外部へダンプや認証情報を送信していない。

## 公開APIの相違

WLANLibのImageBaseは `0x02b70000`、WiFiCommonは `0x02b80000`。WLANLibの名前付きexportはUS版28件に対し実機49件。WiFiCommonは149件に対し228件。従来APIの多くは名前が維持されてもordinalが変わっている。旧ROMのordinalをフォールバックに使わない。v3では実機ROMの番号と命令列を検証したWLAN_Connectに限り、名前解決失敗時の番号取得を追加する。

実機の10引数版（ordinal7、VA `0x02b7275c`）の名前は次の通り。

```
?WLAN_Connect@@YAHPBGW4_NDIS_802_11_NETWORK_INFRASTRUCTURE@@W4_NDIS_802_11_AUTHENTICATION_MODE@@W4_NDIS_802_11_WEP_STATUS@@K0KK00@Z
```

命令と修飾名から確認した引数はSSID、infrastructure、authentication、encryption、keyIndex、key、keyLength、追加DWORD、追加WCHARポインタ2本。先頭7引数の順序は旧版と一致する。新関数は `0xd8` バイトのローカル接続エントリーを組み立て、構造体版（ordinal6、VA `0x02b72508`）へcount=1と追加3引数を渡す。

追加DWORDの意味を完全には特定していない。内部 `0x02b73a98` はこの値が0なら直ちに成功を示す0を返し、追加のログオン系呼出しを行わない。0以外は別APIを呼びエラーを変換する。純正Podcastの `0x0001bd24..0x0001bd44` は追加DWORDとプロファイル `+0x37c` / `+0x47c` の文字列を渡す。これらは各128 WCHARのフィールドであり、資格情報のように扱う必要があるが、正式なフィールド名は未確定。

普通のAP向け実装では追加値を `0, NULL, NULL` とし、この追加処理を無効にする候補が取れる。接続成功自体は未確認。企業向け認証や純正の追加ログオン機能はこの値で再現したと主張できない。Open/Shared/WPA-PSK/WPA2-PSKの保存設定を対象とし、Enterpriseや未知の方式は明示的に未対応とする。

PowerOn、PowerOff、GetPowerStatus、GetLastError、ConnectCancel、Disconnect、GetIPConfig、GetIPStatus、SetIPConfigの既存修飾名は維持される。SetIPConfigの6引数修飾名も同じ。ConnectCancelはordinal8へ、PowerOnは36へ、SetIPConfigは40へ変わった。

## WiFiCommonの保存設定

GetInstanceの修飾名は同じで、実機ordinal74 / VA `0x02b84a3c`。出力ポインタNULLでは3、正常取得時は1を返す。GetNetCfgListはordinal83 / VA `0x02b83cbc`、`this+0x10` を返す。list先頭がcount、list+4に各プロファイルを持つ点は同じ。

`GetNetCfg` の `0x02b83dc0..0x02b83dd4` はindexに `0x8e0` を乗算し `this+0x14` 起点から `0x8e0` バイトをコピーする。NetCfgInitも `0x8e0` バイトをゼロクリアする。NetCfgCopyの命令から確認した主要オフセットは以下。

| フィールド | US版 | MET802 |
|---|---:|---:|
| index | 0x00 | 0x00 |
| SSID（33 WCHAR） | 0x04 | 0x10 |
| authentication | 0x48 | 0x54 |
| encryption | 0x4c | 0x58 |
| keyLength | 0x50 | 0x5c |
| key（65 WCHAR） | 0x54 | 0x60 |
| keyIndex | 0xd8 | 0xe4 |
| DHCP | 0xdc | 0xe8 |
| IP / mask / gateway（各16 WCHAR） | 0xe0 / 0x100 / 0x120 | 0xec / 0x10c / 0x12c |
| DNS自動設定 | 0x140 | 0x14c |
| DNS（16 WCHAR） | 0x144 | 0x150 |

新しい先頭 `+4/+8/+0xc` は追加メタデータであり、意味の全確認は未了。NetCfgInitはindexを-1にする。隣接する検査関数 `0x02b83df0` は各項目 `+8` が2/3の場合を区別する。`+0x170/+0x174/+0x178` の既定値は1/2/11だが、これを追加接続DWORDへ直接渡してよいという根拠は得ていない。

通常の保存APは最大5件。AddNetCfgの `0x02b8464c` がcount>=5を拒否し、`0x02b846c4..0x02b846d4` のループが各項目先頭のindexを0..4へ振り直す。従って通常リストの読込みでcount<=5とindex==配列位置を確認する根拠がある。GetNetCfgには5..14の特殊設定を取得する分岐もあるが、これを通常リストへ混ぜて扱わない。

## 起動と無線サービス

実機default.fdfには `Drivers\BuiltIn\ZeroConfig` のDLL `WZCSVC.dll`、Order=4、Prefix=ZCF、Index=1がある。`Comm\KS7010SD1\Parms\Tcpip` の既定EnableDHCP=1、AutoCfg=0、IP/Mask=0.0.0.0を確認した。保存設定による実行時上書きと、CEScript時点のサービス稼働状態は別途実機確認が必要。

実機のHKLM/initは77=tsbFRUP、78=SetClock、79=tsbStart、80=MtpIpSvc、81=pmcstart、85=qtk、90=pmcshell、91=mstransfer。Dependは78→77、79→78、80→79、81→80、85→80、90→85、91→90である。US版の起動順説明をそのまま実機へ適用しない。

WLANLib、sdhc、ks7010sdは実機にも含まれる。DLLが存在することは確認したが、電源制御・認証・DHCPの全内部実装が旧版と同一という意味ではない。更新WiFiConnectで欠損DLL/API名と段階を表示し、実機で電源ON、保存設定読込み、接続、IP取得の各結果を分けて検証する必要がある。
