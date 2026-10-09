# 保存済みAP設定と純正接続処理

対象は展開済み `WiFiCommon.dll` / `Podcast.exe`。端末アクセス・実機検証は行っていない。以下の VA は再構築 PE 内のアドレス。

## 結論

純正アプリは電源ONだけでなく、保存AP設定を読み、**WLAN_SetIPConfig → WLAN_Connect** を明示実行する。電源ONだけの WiFiHold はこの手順を省略していた。既存AP認証情報を利用した独立接続アプリは、純正DLLのこの接続APIと設定DB読込APIを使うことで実装できる。ただし純正GUIより前の実機起動成功は未確認。

## 保存DB

実ファイルは `\Hard Disk\SettingDB.edb`。単純な固定長ファイルではなく CE EDB。`WiFiCommon` の `0x02dc613c` は CeMountDBVolEx → CeCreateDatabaseWithProps → CeOpenDatabaseInSession を呼ぶ。ルート名は `WIFI_ST_DB_ROOT`、バージョン項目は `WIFI_ST_VERSION`。

`CWiFiSettingDB::Init` (`0x02dc324c`) は保存バージョン5の場合 0x1138 バイトの設定blobを読み出す。バージョン相違や読込失敗ではメモリ上をゼロにする。`IsValidDB` (`0x02dc308c`) はAP数0〜5、各APのindexが配列indexと一致することを検証する。鍵や暗号方式の完全な妥当性検査ではない。

GetInstance自体がEDBマウント/DB作成APIを呼ぶため、ファイル存在確認だけでは完全な副作用ゼロを保証できない。既存DBからの読込後に Flush / SetNetCfg / AddNetCfg / DeleteDB を呼ばないこと。鍵・SSIDをログに出さないこと。

## Cから利用する読込ABI

ARMコードでthisはr0、以降の引数r1/r2。C関数ポインタにthisを第1引数として表せる。エクスポート装飾名をGetProcAddressで解決し、ロードされた実際の関数ポインタを利用する。固定VAを実機に適用しない。

| ordinal | decorated name | C相当 | 戻り値 |
|---|---|---|---|
|51|`?GetInstance@CWiFiSettingDB@@SA?AW4SD_RESULT@@PAPAV1@@Z`|`int get_instance(void **out)`|1成功、その他失敗|
|55|`?GetNetCfgList@CWiFiSettingDB@@QBAABUtagNetCfgList@@XZ`|`const void *get_list(void *db)`|countDWORD +0、entries +4|
|54|`?GetNetCfg@CWiFiSettingDB@@QBA?AW4SD_RESULT@@HAAUtagNetCfg@@@Z`|`int get_cfg(void *db,int index,void *out)`|1成功、3不正index、0未初期化|
|139|`?Shutdown@CWiFiSettingDB@@SA?AW4SD_RESULT@@XZ`|`int shutdown(void)`|1成功、0失敗|

GetNetCfgは出力0x370バイト。GetNetCfgListのentriesは0x370バイト×最大5。Shutdown (`0x02dc2e80`) はhandle close/unmountを行い、Flushを呼ばない。別プロセスの純正設定DLLインスタンスとはプロセス単位に分かれると考えられるが、EDBの同時アクセス挙動は実機未確認。

## tagNetCfgの復元

根拠: `GetNetCfg 0x02dc2f98`、`NetCfgCopy 0x02dc353c`、`NetCfgInit 0x02dc34d4`、Podcast接続呼出し `0x154b4–0x1564c`。

|offset|型/長さ|用途|
|---|---|---|
|0x000|DWORD|AP index|
|0x004|WCHAR[33]|SSID|
|0x048|DWORD|NDIS認証方式、Connect引数3|
|0x04c|DWORD|NDIS暗号/WEP status、Connect引数4|
|0x050|DWORD|key length、Connect引数7|
|0x054|WCHAR[65]|認証鍵文字列、Connect引数6|
|0x0d8|DWORD|key index、Connect引数5|
|0x0dc|DWORD|DHCP選択、SetIPConfig引数1|
|0x0e0|WCHAR[16]|IP文字列、引数2|
|0x100|WCHAR[16]|subnet mask、引数3|
|0x120|WCHAR[16]|gateway、引数4|
|0x140|DWORD|DNS自動選択flag|
|0x144|WCHAR[16]|DNS文字列、引数5|
|0x164–0x36f|未確定|HTTP/proxy等と思われる追加設定、今回接続には不要|

総サイズ0x370。認証/暗号enum値やkey indexの基準はこの呼出し側だけでは確定しないため、WLANLib実装側の検証結果を参照すること。SSID・鍵配列の終端と全フィールド境界を独立アプリ側で検証すべき。

## 純正Podcastの順序

`0x154b4` でGetNetCfgし、`0x15530` でGBCommon WLANPowerON、`0x155a0–0x155d8` でSetIPConfig、`0x15610–0x1564c` でConnect。別の接続処理 `0x18858/0x188c4`、`0x1a678/0x1a6e4` も同じ並び。

```c
set_ip(cfg.dhcp, cfg.ip, cfg.mask, cfg.gateway,
       cfg.dhcp == 1 && cfg.dns_auto == 1 ? NULL : cfg.dns, NULL);
connect(cfg.ssid, 1 /* infrastructure */, cfg.auth, cfg.wep,
        cfg.key_index, cfg.key, cfg.key_length);
```

SetIPConfig第6引数は純正呼出しでは0。エラー時はWLAN_GetLastErrorを読む。Connect自体のAP認証とIP取得待機の内部詳細はWLANLib解析レポートを参照。

## 終了時の切断

Podcastの `0x1366c` は `0x13674–0x13680` でWLAN_Disconnectを呼ぶ。この後の停止経路には前回解析済みWLANPowerOFFも存在する。したがって電源がONになっているだけでは純正アプリを閉じた後の接続維持に足りず、独立常駐アプリは電源・リンク・IPを別々に確認して必要なら保存プロファイルの明示接続を再実行する必要がある。

純正アプリの停止と常駐再接続が競合する可能性、および瞬間的な切断は残る。完全に切断を防ぐための純正OFF/Disconnect抑止パッチは本解析で実装していない。
