# Sシリーズ既存手法の根拠とT比較上の注意

取得日: 2026-10-05 (JST)

## 結論

公開ソースを直接確認できた。S用 mknkboot.c をそのままTに適用する根拠はない。S方式は、Windows CE BINレコードを使って既存EBootのRAM上の命令を先に上書きし、その後の署名判定を回避する方式。Tで同じ順序のロード処理・同じメモリ割当・同じ署名判定コードの配置が存在することは未確認。

## 取得できた一次資料

- [ユーザー指定コミット mknkboot.c](https://tangled.org/tsiry-sandratraina.com/rockboxd/blob/694f929a99ae4b2b58cd6b322a7d63d74ad717ec/utils/MTP/beastpatcher/mknkboot.c)。HTMLは不可だったが `/raw/` URLから取得し `mknkboot_694f929.c` に保存。
- [Rockbox公式ミラー beastpatcher.c](https://github.com/Rockbox/rockbox/blob/master/utils/MTP/beastpatcher/beastpatcher.c)。`beastpatcher.c` に保存。
- [同 mtp_libmtp.c](https://github.com/Rockbox/rockbox/blob/master/utils/MTP/beastpatcher/mtp_libmtp.c)。`mtp_libmtp.c` に保存。
- [同 mtp_win32.c](https://github.com/Rockbox/rockbox/blob/master/utils/MTP/beastpatcher/mtp_win32.c)。`mtp_win32.c` に保存。
- [同 README](https://github.com/Rockbox/rockbox/blob/master/utils/MTP/beastpatcher/README)。`README` に保存。
- [Sインストール説明](https://github.com/Rockbox/rockbox/blob/master/manual/getting_started/gigabeats_install.tex) はWeb検索結果で確認。SはMTP転送で150MBのfirmware partitionのnk.binを置換する説明。

ソースは閲覧用に取得しただけで、ビルド・実行・デバイス送信はしていない。

## mknkboot.c の具体的動作

1. 既存nk.binをコピーし、末尾12バイトのEOFレコードを新しい末尾へ移動する。
2. EOFレコードのentry pointを `0x88200000` に変更する。
3. `0x88065A10` 宛て4バイトレコードを追加し、ARM命令 `0xe3a00001` (`MOV r0,#1`) を書く。ソースコメントはこれをEBootのfirmware signature checkを無効化するレコードとしている。
4. Rockbox bootloaderを `0x8a000000` にロードするレコードを追加する。
5. `0x88200000` に28バイトのdualbootコードを追加する。GPIO3_DR `0x53fa4000` のbit 0x10でholdスイッチを読み、hold offならRockboxへ、otherwise元OSへ分岐する。ARM branchの計算上の元OS分岐先は `0x88201000`。
6. レコードチェックサムはデータの各byteの加算を32bit化したもの。暗号学的署名ではない。

BINヘッダは7バイトの `B000FF\n`、image start/length各DWORD、各レコードはaddress/length/checksum各DWORD+data。EOFはaddress=0、length欄にentrypoint、checksum=0。

`verifyfirm` はS 1.2=`dcd8e9042c4d148485beef9ca5e67b90`、S 1.3=`199f975b5eef66f8912c34f2114cb1b4` のMD5だけを認識する。これはPCツール側の既知ファーム認識であり、デバイスの署名検証とは区別すべき。

## S単独ブート生成とMTP転送

`beastpatcher.c` の `create_single_boot` は同じ署名回避レコードを追加し、header image start=`0x88200000`、length=`0xCC0CD8` とする。ソースにはlengthを小さくするとupdateがflashを試みるという注意がある。したがってTへ移す前には、そのlength値の分岐意味もTローダ側で確認が必要。

`mtp_libmtp.c` は `LIBMTP_FILETYPE_FIRMWARE`、filename=`nk.bin` で転送する。`mtp_win32.c` は `mtp_sendnk` を使用する。ファイル名だけを同じにして通常の楽曲転送を行えば成立する、という意味ではない。

## 未確認事項

ユーザー提供 [GigabeatSInfo](https://www.rockbox.org/wiki/GigabeatSInfo.html) と [Tシリーズ議論](https://www.rockbox.org/forums/index.php/topic,21443.msg157172.html#msg157172) は、Web取得では429/取得不可、PowerShell取得ではAnubis bot確認ページのみだった。本文は未読。この調査だけから「当時侵入経路の捜索がされていない」と断定できない。検索でも該当Tスレッド本文は見つからなかった。

Tへの適用可否を判定するには、TのアップデートがWindows CE BINであることに加え、受信したレコードが署名検証前にEBoot RAM領域へ書き込まれるか、範囲検証で拒否されるか、EBootがROM/保護領域に置かれるかを確認する必要がある。パッケージのPC側updaterしか含まれず、デバイス側EBootが含まれていない場合は静的解析だけではここを確定できない。

## 今回のT解析との関係

上の「Tで未確認」は本資料担当の公開ソース比較範囲を指す。親解析でTのEBoot実装を確認し、条件付きのロード命令エミュレーションも実施した。今回の総合判断・確認済み項目・残る仮定は `../REPORT.md` を参照。


## 保存HTMLによる追加確認（2026-10-05）

ユーザー提供のGigabeatSInfo保存HTMLを読めた。従前の「本文未読」は初回Web取得時の状態で、S Wikiについて解消済み。T議論は依然未読。S Wikiはmknkbootによる署名回避、通常OSまたは復旧モードでの更新、BINヘッダー長がflash/RAM分類に影響するという説明を含む。16MB超という目安はSページ筆者の説明であり、Tの確定値ではない。詳しい照合と制約は `../REPORT.md` の追加確認節を参照。
