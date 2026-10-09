# 純正アプリの無線電源制御

2026-10-09。対象は展開済み更新ROM `FW/nkbin_dump`。端末操作は行っていない。以下のVAは抽出PEの実行時仮想アドレス。

## 確定した経路

`WiFiSet.exe` と `Podcast.exe` は `GBCommon.dll` の静的メソッド `CGBAPI::WLANPowerON()` / `WLANPowerOFF()` を呼ぶ。このラッパーは無線ドライバを直接操作せず、常駐 `tsbStart.exe` に同期ウィンドウメッセージを送る。

| 機能 | VA | 処理 |
|---|---|---|
| GBCommon WLANPowerON | `0x02df52a0` | `FindWindowW(NULL,L"tsbStartWnd")` → `SendMessageW(hwnd,0x401,0,0)` |
| GBCommon WLANPowerOFF | `0x02df52e4` | 同じウィンドウへ `0x402` |
| tsbStart WindowProc | `0x00011cd4` | `0x401` → `0x12038`、`0x402` → `0x120a0` |
| tsbStart ON handler | `0x00012038` | 制御オブジェクト先頭DWORDが非zeroなら `WLANLib::WLAN_PowerOn()` |
| tsbStart OFF handler | `0x000120a0` | 同条件で `WLANLib::WLAN_PowerOff()` |

GBCommonラッパーの `FindWindowW` import thunkは `0x02df6d14`、`SendMessageW` は `0x02df6994`。両ラッパーともウィンドウがなければ `0x3e7` を返す。

tsbStartの直接IAT呼出しはON `0x1205c`（IAT `0x171a8`）、OFF `0x120c4`（IAT `0x171a4`）。WLANLibが真を返すと、`PmcExtSetIntSetting(5,1)` / `(5,0)` を呼び、呼出元へ0を返す。失敗時は `WLAN_GetLastError()` の値を返す。設定番号5のUI上の意味はこのコードだけでは未確定。

**この仲介層に利用者数の加算・減算はない。ON/OFF要求をそのまま実行する。** WLANLib内部で別の排他・参照数があるかは別途解析が必要。

## ハードウェア条件

`0x12108` は `HKLM\\Software\\Toshiba\\PLATPARAMS` のDWORD `BoardID` を読み、`(~BoardID)&1` を制御オブジェクト先頭へ格納する。したがって、この層ではBoardIDの下位bitが0のとき電源制御が有効、1のとき要求は無操作で0を返す。MET802実機のBoardID値自体は未読出し。

`WiFiCommon.dll` の `CWiFiSettingDB::SetWLanPower` (`0x02dc2ec0`) はオブジェクト `+8` にdirty=1、`+0xc` に引数を保存するだけ。`GetWLanPower` (`0x02dc2ed0`) は `+0xc` を返すだけで、ハードウェアへの電源投入ではない。純正設定の「wireless power」をONに保存することと、実際に無線へ通電することは別。

## アプリ側の停止・再開

| バイナリ | 停止処理例 | 再開処理例 |
|---|---|---|
| WiFiSet.exe | `0x171cc` → `0x171e4` で無条件WLANPowerOFF | `0x1721c`。DB取得成功、DB pointer非zero、GetWLanPower非zeroなら `0x172a4` / `0x172b4` でON |
| Podcast.exe | `0x16340` → `0x1639c` で無条件WLANPowerOFF | `0x163bc`。DB取得成功、DB pointer非zero、GetWLanPower非zeroなら `0x16448` / `0x16458` でON |

上記はアプリのフレームワーク側コールバック表にも登録されている。名前が残っていないため、厳密に「終了」「非表示」「サスペンド」のどの契約なのかは未確定。ただし停止側にOFF、再開側に保存設定で条件付きONという対称的なコードがある。複数のON呼び出しは実際の命令として確認したもので、表の重複ではない。

ほかにもWiFiSetにON/OFF呼出しが多数ある（設定画面・スキャン等）。PodcastにはConnect / Disconnect、IP設定、HTTP要求もあり、電源ONのみではSSID接続・DHCPの成立を保証しない。

今回の `RCApp.exe` / `pmcshell.exe` のimport表にはWLANLibやCGBAPIの直接電源APIはない。これだけでは間接制御を否定できない。RCAppはRhapsody共通ライブラリ等を利用するため、そのDLL経路は別途確認対象。

## tsbStartの自動停止・電源通知

`0x125d0` は `0x123b0` のToolhelpプロセス列挙で `Podcast.exe`（文字列VA `0x11180`）と `WiFiSet.exe`（`0x11198`）を探し、どちらか存在すれば1を返す。任意の「ネットワーク利用アプリ」を列挙しているのではなく、名前が固定されている。

`0x1199c` は、両プロセス不在、`0x12668` でDB値取得成功、その値が非zeroという条件でOFF `0x120a0` を呼ぶ。

WindowProcは `WM_POWERBROADCAST=0x218` を認識する（`0x11ce0`）。wParam=4では `0x1199c`、wParam=7では `0x11c50` へ進む。これらの数値は通常のWindows定義ではサスペンド/復帰通知に相当するが、このCE実機での通知タイミングは未観測。`0x11c50` も両プロセス不在・DB値非zeroの場合にONを試し、ONがエラーを返した場合はOFFして `0x127a0` を実行する。常に復帰直後にOFFするというコードではない。

通常動作で純正アプリから戻るたびのOFFは、アプリ側停止コールバックで説明できる。ARM BLの全走査で `0x1199c` の呼出元は `0x11e48` のみ、`0x125d0` の呼出元は `0x119ac` / `0x11c5c` のみ。tsbStart自身が周期的に「対象アプリがないからOFF」している証拠は今回見つけていない。

`PmcExtSetIntSetting` の実体はpmcapi `0x03522abc`。IPC helper `0x03521914` にopcode `0x1b`、12byte payload（先頭戻り値スロット、index、value）、timeout 1000msを渡す。WLANLibへの直接フィードバックはこのAPI wrapperにない。受信側で設定5が何を起こすかは別途解析対象。

## 常時有効化への含意

1. 通常ファームUI起動後なら、`tsbStartWnd` に `0x401` を送る方法が純正ON経路に一致する。OFF/終了/電源通知との競合は考慮が必要。
2. CEScript内で起動した独自ファイラーは、通常UIの起動前なので `tsbStartWnd` がまだ存在しない可能性がある（起動順からの推測）。その場合はGBCommonラッパーではなくWLANLibのAPIを使う方が試験しやすい。
3. 純正アプリ終了後に1回ONし直せば保持できる可能性がある。ただし接続状態、サスペンド復帰、USB状態、WLANLib/ドライバ側の制御を観測するまでは「常時接続」と断定しない。
4. `Podcast.exe` と同名の常駐ダミーを置く手はプロセス存在判定には影響するが、アプリ自身の無条件OFFには効かず、純正起動との衝突もある。推奨しない。

## 再現・注意

既存 `analysis/vnc/xref.py` の `--arm --dump START END` と `--words` でVA範囲を再確認できる。CE ROM抽出PEではIAT RVAがwrapする場合があり、pefileのimport addressを `&0xffffffff` して、ARM literal値と照合した。import名の存在だけをAPI実行の証拠にはしていない。
