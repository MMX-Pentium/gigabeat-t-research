# MTP / WPD 実装の根拠と未確認事項

確認日: 2026-10-06。実機は未接続。既存 Windows SDK 10.0.26100.0 の `PortableDevice.h` / `WpdMtpExtensions.h` と Microsoft 公式資料を確認した。

## 形式コードと GUID

Microsoft MTP クラスドライバーではベンダー拡張形式コード `uint16` を、`WPD_OBJECT_FORMAT_UNSPECIFIED` の先頭 16 bit に置いて WPD 形式 GUID にする。例えば `0xB802` は **`{B8020000-AE6C-4804-98BA-C57B46965FE7}`**。実装式はベース GUID の `Data1 = uint32_t(code) << 16`、他のフィールドは保持する。コード入力は 16 bit の範囲に制限する。SDK の標準形式でも `0x3000` = UNSPECIFIED、`0x3002` = SCRIPT、`0x3003` = EXECUTABLE、`0x3004` = TEXT が同じ写像で定義されている。任意の完全 GUID 入力はクラスドライバーの独自形式にも対応する。

出典: [MTP Extension Formats](https://learn.microsoft.com/en-us/windows/win32/wpd_sdk/mtp-extension-formats)、[Object Format GUIDs](https://learn.microsoft.com/en-us/windows/win32/wpd_sdk/object-format-guids)。この写像の確認は、T がその形式を受理する確認とは異なる。

既存静的解析では `mtpusbfn.dll` の `ObjectFormat == 0xB802` 分岐を確認している。ただし `firmware` 別名は用途を説明する表示名であり、任意ファイルが更新配送処理を最後まで通ることは実機未確認。更新形式では通常フォルダーとは異なる場所へ端末が配送し得る。`CEScript` や `nk.bin` といった名前には端末側処理が付く可能性があるため、初回は固有名の無害なテキストで検証する。

## 通常転送を採用する理由

`IPortableDeviceContent::CreateObjectWithPropertiesAndData` へ、親の object ID、データサイズ、名前、元ファイル名、content type、format GUID を渡す。戻る IStream にデータを書き、`Commit` で確定し、`IPortableDeviceDataStream::GetObjectID` で生成 ID を得る。途中失敗は `Revert` で取り消す。同名の作成が置換・重複・拒否のどれになるかは端末依存であり、アプリ側では既存オブジェクトの削除を行わない。

出典: [CreateObjectWithPropertiesAndData](https://learn.microsoft.com/en-us/windows/win32/api/portabledeviceapi/nf-portabledeviceapi-iportabledevicecontent-createobjectwithpropertiesanddata)、[転送サンプル](https://learn.microsoft.com/en-us/windows/win32/wpd_sdk/transferring-an-image-or-music-file-to-the-device)。

`WPD_CONTENT_TYPE_GENERIC_FILE` は SDK 上「他の既定ファイル種別に分類されないファイル」を表す GUID `{0085E0A6-8D34-45D7-BC5C-447E59C73D48}`。これは端末の形式制限を回避するフラグではない。format と content type の組合せにより、ドライバーまたは端末が転送を拒否する場合がある。必要なら content type を完全 GUID で選べる余地を残す。能力照会の `GetSupportedFormats` は content type ごとの GUID コレクションを返すが、一覧への有無だけで実転送の成功を断定しない。

出典: 既存 SDK `PortableDevice.h` の `WPD_CONTENT_TYPE_GENERIC_FILE` 定義、[GetSupportedFormats](https://learn.microsoft.com/en-us/windows/win32/api/portabledeviceapi/nf-portabledeviceapi-iportabledevicecapabilities-getsupportedformats)。なお Microsoft の `wpd-content-type-generic-file` URL は現在 GENERIC_MESSAGE 本文になっていたため、GENERIC_FILE の根拠には採用していない。

`--parent` は端末内の WPD object ID であり、Windows パスや `\Hard Disk2\firmware` を直接指定するものではない。`ls` でストレージ・フォルダーの ID を調べて指定する。Windows エクスプローラーで見える階層と内部の CE パスが一致するとは限らない。

## raw MTP コマンド経路

WPD MTP 拡張コマンドはドキュメントと SDK コメントで vendor-extended opcode を対象としている。標準 `SendObjectInfo (0x100C)` / `SendObject (0x100D)` をこの API で直接送れる保証は確認できなかった。今回は raw 標準 opcode 実行を実装しない。通常 WPD 転送で送信する。

将来ベンダー操作を追加する場合の手順:

1. `IPortableDevice::SendCommand` の command category / command ID を設定。
2. `EXECUTE_COMMAND_WITH_DATA_TO_WRITE`: OPERATION_CODE (VT_UI4)、OPERATION_PARAMS (`IPortableDevicePropVariantCollection`、各要素 VT_UI4)、TRANSFER_TOTAL_DATA_SIZE (VT_UI8) を設定。
3. 戻った TRANSFER_CONTEXT (文字列) と OPTIMAL_TRANSFER_BUFFER_SIZE を保存。
4. `WRITE_DATA`: context、NUM_BYTES_TO_WRITE (VT_UI4)、TRANSFER_DATA (byte vector) を設定し、NUM_BYTES_WRITTEN を検査。
5. `END_DATA_TRANSFER`: context を渡し、RESPONSE_CODE と optional RESPONSE_PARAMS を検査。COM 呼出しの HRESULT に加え `WPD_PROPERTY_COMMON_HRESULT` も検査する。

SDK は OPERATION_PARAMS / RESPONSE_PARAMS を VT_UNKNOWN の interface collection と定義する。一部 Learn の表に VT_UI4 とあるが、単一整数ではなく上記コレクションを使う。

出典: [Supporting MTP Extensions](https://learn.microsoft.com/en-us/windows/win32/wpd_sdk/supporting-mtp-extensions)、[EXECUTE_COMMAND_WITH_DATA_TO_WRITE](https://learn.microsoft.com/en-us/windows/win32/wpd_sdk/wpd-command-mtp-ext-execute-command-with-data-to-write)、[WRITE_DATA](https://learn.microsoft.com/en-us/windows/win32/wpd_sdk/wpd-command-mtp-ext-write-data)、[END_DATA_TRANSFER](https://learn.microsoft.com/en-us/windows/win32/wpd_sdk/wpd-command-mtp-ext-end-data-transfer)。

## 検証の限界

ビルド・引数解析・オフライン dry-run は実機なしで確認可能。Windows から gigabeat T を列挙できること、0xB802 形式の受理、最終配送場所、転送後の自動処理、読み戻し可能性は到着後に確認する。`--verify` の読み戻し成功はファイル内容の一致を示すが、CEScript の実行や改造の成立までは示さない。
