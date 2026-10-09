# WLANLib の認証・接続・IP取得 API

2026-10-09。展開済み `gbt_update_1_2_us/FW/nkbin_dump/WLANLib.dll` の静的解析。実機操作は行っていない。MET802 の実際の DLL が解析対象と一致するか、純正画面起動前に WZC サービスが稼働済みかは未確認。

## 結論

`WLAN_PowerOn` は無線電源と WZC 初期化を行うが、SSID・認証方式・鍵を渡す接続処理を実行しない。純正アプリは別の `WLAN_Connect` を呼んで AP 接続と IP 取得まで待つ。前回の「PowerOn 後の自動復帰」という期待だけでは不十分だった。

認証や DHCP を一から実装する必要はない。ROM の WLANLib/WZC/TCPIP に実装があり、保存済み純正設定を取得して `WLAN_Connect` を呼ぶ方式、または保存された WZC preferred list を再適用する方式が候補になる。後者の API は既存リストが残っている場合だけ利用できる。`WLAN_PowerOff` はゼロの preferred list を渡すので、OFF 後のリスト残存を仮定してはいけない。

## 公開 ABI

WCHAR は 16 bit、int/enum/DWORD/ポインタは 32 bit、ARM 通常関数 ABI。戻り値は成功 1 / 失敗 0。GetLastError は DWORD を返す。GetProcAddress には完全な修飾名、またはこの ROM で確認した ordinal を使う。

```c
int WLAN_Connect(const unsigned short *ssid,
                 int infrastructure, int authentication, int encryption,
                 unsigned long keyIndex,
                 const unsigned short *key, unsigned long keyLength);
int WLAN_ConnectCancel(void);
int WLAN_Disconnect(void);
int WLAN_SetIPConfig(int dhcp, const unsigned short *ip,
                     const unsigned short *mask, const unsigned short *gateway,
                     const unsigned short *dns1, const unsigned short *dns2);
int WLAN_GetIPConfig(int *dhcp, unsigned short *ip, unsigned short *mask,
                     unsigned short *gateway, unsigned short *dns1,
                     unsigned short *dns2);
int WLAN_GetIPStatus(unsigned short *ip, unsigned short *mask,
                     unsigned short *gateway, unsigned short *dns1,
                     unsigned short *dns2);
```

| API | ordinal | VA | GetProcAddress 名 |
|---|---:|---|---|
| Connect | 2 | `0x02db1704` | `?WLAN_Connect@@YAHPBGW4_NDIS_802_11_NETWORK_INFRASTRUCTURE@@W4_NDIS_802_11_AUTHENTICATION_MODE@@W4_NDIS_802_11_WEP_STATUS@@K0K@Z` |
| ConnectCancel | 3 | `0x02db264c` | `?WLAN_ConnectCancel@@YAHXZ` |
| Disconnect | 4 | `0x02db1abc` | `?WLAN_Disconnect@@YAHXZ` |
| GetIPConfig | 7 | `0x02db1d7c` | `?WLAN_GetIPConfig@@YAHPAHPAG1111@Z` |
| GetIPStatus | 8 | `0x02db1e2c` | `?WLAN_GetIPStatus@@YAHPAG0000@Z` |
| SetIPConfig | 27 | `0x02db1b84` | `?WLAN_SetIPConfig@@YAHHPBG0000@Z` |

Connect の第 1〜4 引数は r0〜r3、第 5〜7 引数は呼び出し時の sp+0/+4/+8。冒頭の保存/ローカル確保合計は 0xc8、`0x02db176c/1780/1840` における元のスタック引数参照で照合できる。

一般的な NDIS 値では Infrastructure=1、認証 Open=0 / Shared=1 / WPA-PSK=4 / WPA2-PSK=7、暗号 Disabled=1 / WEP=0 / TKIP=4 / AES=6。暗号値の意味は [Microsoft CE 5.0 の WEP_STATUS 定義](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/aa447898(v=msdn.10))、認証方式の意味は [Microsoft NDIS 認証仕様](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff559246(v=vs.85)) を参照。個々の AP で当該ドライバが対応する組み合わせは実機未確認。保存された純正 enum をそのまま使う方が確実。

Connect の ssid は NULL 不可、暗号が Disabled=1 以外なら key は NULL 不可。keyLength は最大64 (`0x02db1784`)。WCHAR の鍵を指定長でマルチバイトへ変換する。鍵や SSID をログへ出力しない。

## Connect の実行順序と DHCP

1. GetPowerStatus で電源確認。OFFなら error=11 で戻る (`0x02db17a4`)。
2. DLL 内部キャンセルイベントをリセット (`0x02db17b4`)。
3. `0x02db2d54` で WZCSetInterface(0,0x40000,&interface,&flags) にゼロの preferred list を渡す。既存接続を解除する処理。
4. WZC イベントキュー初期化 `0x02db31d0`。
5. SSID・鍵を変換し、`0x02db2dc4` でプロファイル生成、WZCSetInterface で preferred list に登録。
6. `0x02db3284` で WZC イベントを待つ。1回の待機8秒、接続関連 event 2/3/6/7 などで分岐する。イベントの正式な名称はこの解析では未確定。
7. `0x02db3898` が GetAdaptersInfo を二段階で呼び、AdapterName=`KS7010SD1` の IP を取得。IP が文字列 `0.0.0.0` の場合は空文字にする。
8. 有効IPがあれば成功。空なら NotifyAddrChange を登録する `0x02db3a6c` でキャンセルイベントとアドレス変更通知を **45秒** 待ち、再度IPを確認。まだ空なら error=15、キャンセル時 error=29。

Connect は AP 認証と DHCP 完了をまとめて待つ同期 API であり、GUI スレッドで実行すると長く停止する。ワーカースレッドに分離し、停止時は ConnectCancel を呼んで終了を待つ。GetIPStatus はIPありを判定して成功し、IPなしなら error=21。GetConnectStatus の BSSID接続判定だけでは DHCP 成功を確認できない。

ConnectCancel (`0x02db264c`) は DLL のグローバルイベントを EventModify(operation=3、SetEvent相当) でシグナル状態にし、常に1を返す。Connect の APイベント待機と NotifyAddrChange待機は同イベントを待つため、別スレッドから中止できる実装。ただし Connect 冒頭でリセットするため、開始直前のキャンセルは消える可能性がある。アプリ側にも停止フラグが必要で、停止中はワーカーが終わるまで再度Cancelを呼ぶ方法が候補。初期化やDLL内のすべての処理が即座にキャンセルできる保証はない。

**古いIPの誤認に注意:** Connect は切断後のIPを無条件でreleaseしない。GetAdaptersInfoで有効な文字列が見えると成功するので、以前のリースが残っていれば新しい認証/DHCP成功と断定できない。公開 Disconnect (`0x02db1abc`) は GetInterfaceInfo の全インターフェースを列挙し、各 IpReleaseAddress を呼んでからゼロ preferred list を適用する。無線以外のIFもreleaseする実装なので副作用に注意。MET802で無線のみという前提は未確認。DHCP接続の検証アプリでは、電源ON→Disconnect→保存IP設定適用→Connectを候補順序とする。固定IPではreleaseの意味が異なるため、IP存在だけを認証完了の根拠にしない。

WLANLib の import に IpRenewAddress はない。DHCP 自体は TCPIP/NDIS のアダプタ有効化・リンク通知により動き、WLANLib は GetAdaptersInfo と NotifyAddrChange で結果を待っている。DHCP パケットやリース状態の詳細はこの DLL の解析対象外。

## IP設定の副作用

GetIPConfig は **保存設定**、GetIPStatus は **現在の実効値**。いずれも5本の文字列バッファは各16 WCHAR以上を用意する（IPv4 dotted decimal＋終端）。GetIPConfig の6引数は全てNULL不可。GetIPStatus の各引数はNULL許容だが、DNSはdns1/dns2が両方非NULLの時だけ取得する。

SetIPConfig は `HKLM\\Comm\\KS7010SD1\\Parms\\TcpIp` の EnableDHCP / IpAddress / Subnetmask / DefaultGateway / DNS を変更する。DNS は最大2件のREG_MULTI_SZ。既存設定と同一なら戻るが、違う場合は `0x02db3efc` で `NDIS:` に IOCTL=`0x0017002e` を送ってアダプタの設定反映を要求する。この IOCTL の正式名称は未確定。IP取得のために毎回 SetIPConfig を実行する必要はない。DHCP保存値を読み、既存値の利用を優先する。

## 内部 WZC 構造体（独自再接続の参考）

生成プロファイルは0xc4バイト、interfaceは0x58バイト。以下は命令の読み書きによって確定したオフセット。公式構造体の型名との完全照合は未了。

| profile offset | 内容 | 根拠 |
|---:|---|---|
| 0x00 | length=0xc4 | `0x02db2dec` |
| 0x04 | flags | `0x02db2fa8` |
| 0x10 | DWORD SSID長、その後32byte SSID | `0x02db2e10` |
| 0x34 | encryption enum | `0x02db2e20` |
| 0x60 | infrastructure enum | `0x02db2e18` |
| 0x6c | keyIndex - 1 | `0x02db2ed0/2ed4` |
| 0x70 | key byte length | `0x02db2e4c` / `2f0c` |
| 0x74 | key 32byte | `0x02db2e48` |
| 0x94 | authentication enum | `0x02db2e1c` |
| 0xa0/a4/a8 | WPA時 1 / 0x80000000 / 13 | `0x02db2f98..2fa0` |
| 0xbc | WPA時 encryption enum | `0x02db2fa4` |

WEP=0なら鍵長10/26のASCII hexを5/13byteに変換し、それ以外は指定長コピー。TKIP/AES=4/6なら64hexを32byteに変換し、それ以外はWZCPassword2Keyを呼ぶ。鍵領域は `0x02db2c8c` の独自 XOR を通してから渡されるため、生のパスワードを構造体に入れるだけでは一致しない。

interface+0は adapter名 WCHAR*。interface+0x40がpreferred listバイト数、+0x44がポインタ。list先頭DWORDはcount、+4はindex、+8から0xc4バイト単位のプロファイルが並ぶ。登録ヘルパー `0x02db2b00` はWZCQueryInterface(0,0x7fffffff,...)で既存リストを取得し、SSIDが一致する項目があると更新せず失敗する。新規項目は先頭に追加してWZCSetInterface(0,0x40000,...)で登録。読み出し構造体はWZCDeleteIntfObjで解放。

独自キー生成より、WLAN_Connectに純正保存設定を渡す方式、またはWZC既存リストをそのまま保存・再適用する方式が適切。ただしPowerOffのゼロリスト処理より前に取得する必要があり、起動直後に利用できるという保証はない。

## 未確認事項

- 純正画面起動前の WZC サービス・TCPIP の稼働状態。PowerOn 成否・GetLastError・GetIPStatus を実機で記録する必要がある。
- MET802 の保存 AP 設定 DB の存在場所・選択規則・暗号鍵取得 ABI（別の WiFiCommon 解析で補う）。
- 802.1X Enterprise 認証や証明書認証の設定はこの公開Connect APIで確立していない。
- AP閉鎖時のWiFi状態、認証中の電源競合、DHCP再試行の実機動作。
