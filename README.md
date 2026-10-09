# gigabeat T解析・検証ツール

- [ファームウェア解析レポート](analysis/REPORT.md)
- [Windows用MTP送信ツール](tools/mtp-sender/README.md)
- [キー専用CEファイラー](tools/ce-filer/README.md)
- [キー専用CEレジストリエディタ](tools/ce-regedit/README.md)
- [内蔵診断アプリの調査](analysis/builtin-apps/report.md)
- [MET802の無線LAN電源制御の解析](analysis/wifi/REPORT.md)
- [無線LAN電源の復帰を試みる常駐アプリ](tools/ce-wifi/README.md)
- [純正保存APで認証・IP取得するWiFiConnect](tools/ce-wifi/CONNECT.md)
- [純正画面起動前の無線LAN接続の追加解析](analysis/wifi/CONNECTION.md)
- [早期MTP開始・NK.bin等のコピー公開](tools/ce-mtp-export/README.md)
- [MTPの起動・オブジェクト管理の解析](analysis/mtp-export/REPORT.md)
- [実機CE・DLL互換性の診断](tools/ce-compat/README.md)

MTPツールは`tools/mtp-sender/dist/mtp-send.exe`へビルドする。原ファームウェア・展開モジュール・生成EXEはGit管理から除外している。解析スクリプトの入力は作業フォルダーの`gbt_update_1_2_us`。

静的解析や機器なしのテスト結果と、実機での確認済み事項を区別して記録する。gigabeat TでCEScript経由の独自EXE実行とマーカー書き込み、独自ファイラーの表示・キー操作を実機確認済み。機器認識・一覧・公開ロゴのダウンロードも実機確認済み。
