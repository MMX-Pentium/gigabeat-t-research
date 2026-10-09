# MET802 無線LAN電源・ドライバ経路の解析

2026-10-09。展開済み米国版 T シリーズ更新 ROM の静的解析。端末への操作はしていない。検証機 MET802 上の DLL とこの ROM が同一かは未確認。

## 結論

無線電源は `WLANLib.dll` の `WLAN_PowerOn` / `WLAN_PowerOff` が `SDH1:` に専用 IOCTL を送って切り替える。SDHC ドライバは **プロセスごとの電源参照数を持たず、単一の要求フラグを直接 1/0 にする**。ハンドルを開いたままにしても純正アプリの PowerOff を阻止できない。

従って、最初に試す低侵襲な方法は純正の PowerOn API を呼ぶ補助アプリである。純正アプリと共存して常時有効にする場合、無効化を検知して再び PowerOn する常駐監視が候補。ただし、電源が戻ることと保存済み AP へ自動接続して IP が戻ることは別であり、後者は実機検証が必要。監視による方式には短時間の切断があり、切断そのものを防ぐ修正ではない。

## 公開 API と ABI

すべて ARM の通常 C 関数 ABI、戻り値は `int` で成功 1 / 失敗 0。名前は C++ 修飾されているがメンバー関数ではない。以下は当該 ROM の export ordinal。

| ordinal | C 相当の宣言 | 関数 VA |
|---|---|---|
| 25 | `int WLAN_PowerOn(void)` | `0x02db26b8` |
| 24 | `int WLAN_PowerOff(void)` | `0x02db27c4` |
| 12 | `int WLAN_GetPowerStatus(int *on)` | `0x02db12e8` |
| 9 | `unsigned WLAN_GetLastError(void)` | `0x02db12d8` |
| 6 | `int WLAN_GetConnectStatus(int *connected, unsigned short *ssid)` | `0x02db19e4` |
| 11 | `int WLAN_GetPowerMode(int *mode)` | `0x02db22b4` |
| 28 | `int WLAN_SetPowerMode(int mode)` | `0x02db2218` |

GetConnectStatus は WZC の BSSID を取得し、6 バイト全部が 0 でない場合 `*connected=1`。SSID は 33 WCHAR を上限にゼロクリア後変換している。まず状態だけ取得するなら第 2 引数 NULL が許される。AP の実際の通信可否や DHCP 成否はこの値だけでは確認できない。

PowerMode は `OID_802_11_POWER_MODE=0x0d010216` の NDIS 要求であり、無線全体の On/Off と異なる。

## PowerOn / PowerOff の処理

PowerOn は最初に GetPowerStatus を呼び、既に有効なら成功して終了する。無効の場合は以下。

1. `HKLM\Software\Toshiba\PLATPARAMS\PlaceToShip` を読む。初期値は 2。
2. `HKLM\Comm\KS7010SD1\Parms\CountryCode` に適切な国コードを書き込む。PlaceToShip が 1 の場合は 2、2 または 10 の場合は 0。この対応は当該コードの読み取りであり、任意の国設定に変更することは推奨しない。
3. `SDH1:` へ IOCTL 2 を送って電源要求を 1 にする (`0x02db2710`)。
4. WZC イベント用メッセージキューを準備し、初期化のイベントを待機する。失敗した場合は電源要求を 0 に戻す (`0x02db2764`)。
5. WZCQueryContext で 16 バイトの context を取得し、DWORD offset 0 を 3000、offset 8 を 8000、offset 12 を `0x7fffffff` にして WZCSetContext へ渡す。この 3 フィールドの名称は未確定。

PowerOff は `KS7010SD1` 名を入れたゼロ初期化済み 0x58 バイトの interface 構造体を WZCSetInterface の `0x00040000` 要求で渡した後、IOCTL 2 で電源要求を 0 にする (`0x02db2800`)。WZC 側の要求に失敗した場合は IOCTL まで進まない。この要求フラグの公式なフィールド名は未確認。

PowerOn 内に SSID / 認証情報 / preferred list を削除・作り直す処理は確認できない。PowerOff 内の WZCDeleteIntfObj は API が返した構造体データの解放とみられ、保存済み接続設定の削除を示す根拠ではない。保存設定を利用した自動接続復帰は期待できるが、実測する必要がある。

追補（2026-10-09）：ユーザーの実機観測ではPowerOnだけで接続が成立しなかった。追加解析でPowerOffの0x40000要求はpreferred listを空にする処理と判明し、純正アプリは保存設定を別途読み出してWLAN_Connectを呼んでいた。上記の自動接続復帰への期待は成立を確認できておらず、電源ONだけの方式を接続維持の解決策とは扱わない。[接続API解析](connection-api.md)を参照。

PowerOn はイベント待機などを含むため、GUI の描画・キー処理スレッドで繰り返し呼ぶべきではない。常駐監視なら別スレッドから、電源が 0 の時だけ呼び、失敗時には間隔を置く。

## SDH1: 専用 IOCTL

WLANLib の共通呼び出し `0x02db3c28` は `SDH1:` を読み書き共有付きで開き、DeviceIoControl を呼んで閉じる。

| code | 入力側 | 出力側 | ドライバの動作 |
|---|---|---|---|
| 1 | NULL / 0 | DWORD / 4 | 電源要求フラグを返す |
| 2 | NULL / 0 | DWORD / 4 | **出力バッファから 0/1 を読み**、電源要求フラグを変更する |

code 2 は通常の IOCTL 慣習と違い、設定値を出力バッファに置く。この ABI は WLANLib と sdhc 両方の呼び出しを照合済み。

`sdhc.dll` の `SDH_IOControl=0x02f91ae0` → `0x02f91650`。

- code 1: `0x02f91838` で内部フラグ `state+0x18` を返す。
- code 2: `0x02f917e8` でバッファを読み、変更時 `0x02f917f4` で同じフラグを書き、EventModify の operation 3 でドライバを起こす。
- 初期値: `0x02f914cc` で 0。
- `SDH_Open` / `SDH_Close`: 電源保持参照を操作しない。Close は成功を返すだけ。
- `SDH_PowerDown` / `SDH_PowerUp`: このモジュールでは戻るだけ。
- 一方、標準 `IOCTL_POWER_SET=0x00321004` には別処理があり、D0/D1/D2 は退避フラグを復元、D3/D4 はフラグを退避して 0 にする。`IOCTL_POWER_GET=0x00321008` は現在のデバイス電源状態を返す。

IOCTL の成功は要求の受理を示し、物理電源・接続完了の同期保証ではない。そのため単純な IOCTL 2 より、初期化待機も行う WLAN_PowerOn を最初の実験に使う方がよい。

## ROM レジストリ

`default.fdf` の 2,552 レコードを全てパースした。選択的抽出結果は `extract_driver.py` で再生成できる。

| HKLM キー | 値 | ROM 初期値 |
|---|---|---|
| `Drivers\BuiltIn\SDHC_ARM11_1` | Dll / Prefix / Index | `sdhc.dll` / `SDH` / 1 |
| 同上 | Order / ControllerISTPriority | 33 / 100 |
| `Comm\KS7010SD1` | ImagePath | `ks7010sd.dll` |
| `Comm\KS7010SD1\Parms` | PowerSave / SleepDelayTime | 1 / 150 |
| `Comm\KS7010SD1\Parms\Tcpip` | EnableDHCP | 1 |
| `System\CurrentControlSet\Control\Power\State\On` | Default | D0 |
| `System\CurrentControlSet\Control\Power\State\DisplayOff` | Default | D0 |
| `System\CurrentControlSet\Control\Power\State\Suspend` | Default | D3 |

SDHC の起動時無線 On を指定する登録値は確認できなかった。PowerSave を 0 にするだけではアプリが実行する PowerOff を止められない。実機でのレジストリ変更は行っていない。

## 限界と次の検証

- 実機 DLL の同一性を確認するか、公開 API を状態表示付きで呼んで実測する。
- 純正無線アプリの終了で PowerStatus が 1→0 に変わるかを記録する。
- PowerOn 後に BSSID 接続状態・IP・疎通が戻るかを別々に確認する。
- 純正アプリが WZC 接続設定まで解除する場合、再接続処理も必要。資格情報・国設定を独自に作り替える前に純正設定を利用する。
- Suspend 中の継続接続はこの調査で確立していない。通常稼働中の有効維持と区別する。

対象 SHA-256:

```
WLANLib.dll 84f2f6dd0305aef1093003af2d81b4fdeab78907076f3a9e24ff2cca168d1479
sdhc.dll    8366c89d006a31df7f095f1c8e0ba4f194a59ec4ec57d41764976083585c6c25
default.fdf 7a9865d67702832a001e076b1e030c5099185e63825a5ed8467c86c436ef3fee
```

再現: ワークスペースで `python analysis/wifi/extract_driver.py`。生成される JSON と逆アセンブルは原 ROM 内容を含むため配布物には含めない。
