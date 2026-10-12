# MET802の標準HTTPサーバーとPC向けファイル操作

2026-10-12。ユーザーの実機観測と、ローカルのMET802ダンプを分けて記録する。ダンプ・復元DLL・認証情報を外部へ送信していない。

## 実機で確認されたこと

ユーザーはWiFiConnectによる接続成功を報告した。その後、nmapでHTTPサービスを見つけ、ブラウザーからアクセスするとWindows CEのプレースホルダーページが表示されたと報告した。これはHTTPの実通信が成立している根拠になる。画面表示時のIPアドレス、HTTP以外のポート、純正アプリ終了後の長期接続維持は今回確認していない。

## ローカルROMで確認したこと

対象は `MET802_firmware/NK.bin`、SHA-256 `97f5bc2ff4bbdab538dadfb02f26446c6a41a1ba71c942099df10308c9cf2e20`。許可済みのROM展開ツールによる `generated/rom-extract/Registry/default.reg` と `fs/Windows/httpd.dll` を参照した。レジストリはROM初期設定であり、実機の現在のレジストリ値を直接取得したものではない。

ROMには `httpd.dll` と、同内容の `httpd_default.htm` / `www/wwwpub/default.htm` がある。DLLはARM向けで解析時ImageBaseは `0x037c0000`。固定アドレスをアプリで呼ぶ用途には使わない。

| ROMの設定 | 内容 |
|---|---|
| `HKLM\Services\HTTPD` | DLL=`HTTPD.DLL`、Prefix=`HTP`、Index=0、Keep=1、Order=8、Context=1 |
| `Services\HTTPD\Accept\TCP-80` | IPv4 / ポート80 / 全ローカルアドレス |
| 同 `TCP-443` | IPv4 / ポート443 / 全ローカルアドレス |
| 同 `TCP-5120` | IPv4 / ポート5120 / 全ローカルアドレス |
| `HKLM\Comm\HTTPD\VROOTS\/` | `\windows\www\wwwpub\`、`a=0` |
| 同 `/upnp` | `\windows\upnp\`、`a=0` |
| 同 `/upnpisapi` | `\windows\upnpsvc.dll`、`a=0` |
| `HKLM\Comm\HTTPD` | AdminUsers=`ADMIN`、Basic=0、NTLM=1 |

TCP-443の登録だけで実機HTTPS利用や有効証明書の存在を保証しない。ポート5120はUPnP設定との関連が見える。`Comm\UPnP\Port` の既定値も5120である。

HTTPDの公開exportは `HTP_Init/Open/Close/Read/Write/Seek/IOControl/Deinit/PowerUp/PowerDown`、`HttpInitialize`、`HttpInitializeFromExe`、`HttpdStart`、`HttpdStop`、`HttpdStopAndRestart`。`HTP_Write` はサービスドライバーの入口名であり、それだけでHTTPによる任意ファイルアップロードができるとは判断しない。

DLL内には `DirBrowse`、`DefaultPage`、`VROOTS`、`GetExtensionVersion`、`HttpExtensionProc`相当のISAPI処理に関わる文字列、フィルターexport名、`SCRIPTMAP`、`SCRIPTPERSIST`、POST/DELETE/Overwrite関連文字列がある。ディレクトリ表示とISAPI拡張を持つことを支持する。POST/DELETE文字列だけでは、認証・権限設定なしの任意ファイル書込みを支持しない。

## 標準HTTPDを利用できる範囲

既存の80番は利用可能な土台である。仮想ルートを追加すれば静的ファイル配信へ利用できる可能性が高いが、現在の初期設定ではfirmwareディレクトリを公開していない。ディレクトリ一覧の実機設定、レジストリ変更の反映タイミング、認証動作は未検証。

Microsoftの[CE 5.0 ReadClient仕様](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/aa450868%28v%3Dmsdn.10%29)は、ISAPI拡張がPOST本文を分割取得できると記載する。したがって自作ISAPI DLLを追加すれば、本文をファイルへ保存するアップロード処理を実装できる。これは標準サーバーへ拡張コードを追加する方法であり、プレースホルダーHTMLを書き換えるだけで書込み・名前変更・削除が使えるわけではない。[EXTENSION_CONTROL_BLOCK仕様](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/aa450369%28v%3Dmsdn.10%29)で要求本文とコールバックの受渡しを確認できる。

今回の目的では、一覧・転送・名前変更・削除をまとめた独立アプリを別ポート8080で提供する方法を選ぶ。ブラウザーから操作でき、標準HTTPDのサービス登録・既存UPnP設定の変更を必要としない。標準HTTPDへのISAPI組込みは将来の別案として残る。

## 既存TFTP実装との関係

既存の `tools/ce-tftp` はUDP69の読み書きと独自一覧取得を備える。PCにTFTPクライアントが必要で、ディレクトリ表示も専用の取得操作になる。ブラウザーでファイルを選ぶ用途にはHTTP画面の方が操作をまとめやすい。TFTPの実機送信確定とWiFi越し転送成功は別であり、既存READMEでも後者は未確認としている。

## 未確認事項

- 新しいブラウザーファイル管理アプリの実機起動、表示、転送、操作結果。
- firmware領域内の各ファイルの実行中ロック・ROM/読み取り専用属性・書込み可能範囲。
- OSサスペンドや純正アプリ操作後の無線接続維持。
- 標準HTTPDのISAPIファイル管理機能を実機へ組み込んだ場合の互換性。

読み書きの可否はOSのファイルAPIに従う。HTTP画面を実装しても、ROMや保護されたファイルシステムを書き換え可能にするものではない。
