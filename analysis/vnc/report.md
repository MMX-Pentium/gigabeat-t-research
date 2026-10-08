# EfonVNC Server (winvnc.exe) の設定保存先と「認証なし」設定

2026-10-09。対象は `tools/vnc_rev/winvnc.exe`（EfonVNC Server WinCE Edition、RealVNC 4.0 系、ARM）。実機への送信は行っていない。以下は静的解析による結論で、実機での効果は未検証。

## 結論

設定は **`HKEY_CURRENT_USER\Software\RealVNC\WinVNC4`** に保存される。認証を無効にするには、このキーに **`SecurityTypes` という REG_SZ（文字列）値で `None`** を書く。

`NoAuth` のような名前の値は無い。RealVNC 4 系の設定名は `SecurityTypes` で、値はセキュリティ方式の名前を並べた文字列である。

添付の [`tools/vnc_rev/noauth.reg`](../../tools/vnc_rev/noauth.reg) がその内容。

```reg
REGEDIT4

[HKEY_CURRENT_USER\Software\RealVNC\WinVNC4]
"SecurityTypes"="None"
```

## 根拠

解析は PE の読み込みと ARM 逆アセンブルによる。アドレスは好ましいロードベース `0x10000` の仮想アドレス。中間ファイルは無く、すべて [`analysis/vnc/`](.) のスクリプトで再現できる。

### 1. 設定キーは HKCU の Software\RealVNC\WinVNC4

文字列 `Software\RealVNC\WinVNC4` は UTF-16LE で `.data` の VA `0x4da0c` にあり、その先頭ポインタが `0x4da08` に置かれている。

```text
0x00013d64  ldr  r1, [pc, #0x208]   ; 0x4da08 をロード
0x00013d68  ldr  r2, [r1]           ; r2 = 0x4da0c "Software\RealVNC\WinVNC4"
0x00013d6c  mov  r1, #0x80000001    ; r1 = HKEY_CURRENT_USER
0x00013d70  add  r0, r8, #0x400
0x00013d74  add  r0, r0, #0x48      ; r0 = 設定オブジェクト
0x00013d78  bl   #0x1d73c           ; Registry を開く
```

`0x1d73c` は `0x23758` を経由して `RegOpenKeyExW` を呼ぶ。`RegOpenKeyExW` のサンクは `0x15128`（`ldr ip,[pc,#4] / ldr ip,[ip] / bx ip` と IAT `0x4d0c8`）。インポートは序数461で、展開済み `coredll.dll` の `RegOpenKeyExW` と一致する。

ロードベース `0x80000001` は `HKEY_CURRENT_USER`。`winvnc.exe` は `HKEY_LOCAL_MACHINE`（`0x80000002`）を設定キーとして使っていない。

### 2. 値は型を見て読み分けている

設定値の読み出しは `0x23ac8`。`RegQueryValueExW`（サンク `0x15118`、序数463）を2回呼び、1回目でサイズ、2回目で本体を取る。その後 `0x23bbc` で型により分岐する。

```text
0x00023bbc  ldr  r0, [sp, #0xc]     ; r0 = レジストリ型
0x00023bc0  sub  r1, r0, #1
0x00023bc4  cmp  r1, #3
0x00023bc8  bhi  #0x23d18           ; 1..4 以外はエラー
0x00023bcc  add  r0, pc, #4
0x00023bd0  ldrb r0, [r0, r1]
0x00023bd4  add  pc, pc, r0
```

| 型 | 値 | 扱い |
|---|---|---|
| REG_SZ (1) | 0x23c24 | UTF-16 文字列として取り込む |
| REG_EXPAND_SZ (2) | 0x23cc8 | 非対応。エラー文字列を作る |
| REG_BINARY (3) | 0x23bdc | バイナリ値として取り込む |
| REG_DWORD (4) | 0x23c88 | `"%u"`（書式文字列は VA `0x4f31c`）で10進文字列に変換 |
| その他 | 0x23d18 | `unsupported registry type` |

したがって `SecurityTypes` は **REG_SZ** で書く必要がある。`dword` や `hex` で書くと `"%u"` やバイナリ経路になり、`None` にはならない。

### 3. "None" は認証なし（セキュリティ種別1）を意味する

`0x3a2e8` はセキュリティ方式の名前を RFB の種別番号に変換する関数で、名前ごとに `strcmp`（`0x14e30`）して即値を返す。

```text
0x0003a2f0  ldr  r1, [pc, #0xb4]    ; pool 0x3a3ac -> 0x4ec64 "None"
0x0003a2f4  bl   #0x14e30           ; strcmp
0x0003a2fc  moveq r0, #1            ; "None"  -> 1
0x0003a308  ldr  r1, [pc, #0x98]    ; pool 0x3a3a8 -> 0x4f458 "VncAuth"
0x0003a318  moveq r0, #2            ; "VncAuth" -> 2
0x0003a324  ldr  r1, [pc, #0x78]    ; pool 0x3a3a4 -> 0x51364 "RA2"
0x0003a334  moveq r0, #5
0x0003a344  ldr  r1, [pc, #0x58]    ; pool 0x3a3a0 -> 0x5135c "RA2ne"
0x0003a350  moveq r0, #6
0x0003a388  mov  r0, #8 / movne r0, #0   ; 既定は 0（不明）
```

1 は RFB のセキュリティ種別 "None"、2 は "VncAuth"。`SecurityTypes` の説明文も VA `0x4f408` に `Specify which security scheme to use for incoming connections (None, VncAuth)`、既定値は `0x4f458` の `VncAuth` と登録されている（登録コードは `0x241cc`）。

### 4. winvnc.exe は読み取り専用

`winvnc.exe` の COREDLL インポートに `RegSetValueExW` は無い（`RegOpenKeyExW` / `RegQueryValueExW` / `RegCloseKey` / `RegCreateKeyExW` / `RegEnumValueW` / `RegQueryInfoKeyW` のみ）。書き込むのは `vncconfig.exe` 側で、そちらは `RegSetValueExW`（序数464）をインポートしている。つまり設定は外部から与えるだけでよく、この `.reg` の方式と整合する。

## 適用方法

1. `noauth.reg` を端末内のフォルダーへ置く。MTP で送る場合はファイラーやレジストリエディタと同じ通常形式（`--format generic`）でよい。
2. キー専用レジストリエディタ `RegEdit.exe` の `Import .reg file` で選び、確認画面で Yes を選ぶ。
3. `winvnc.exe` を再起動する（設定はプロセス起動時に読まれる）。

`RegEdit.exe` は起動時に `\Hard Disk2\firmware\CEScript` を自分向けに作るので、`Launch Key Filer` でファイラーへ戻れる。作業前に `Export all keys (.reg)` で全体を保存しておくと安全。

## 注意と未検証

`noauth.reg` 自体は、同梱の `RegEdit.exe` のインポート処理に通して `HKEY_CURRENT_USER\Software\RealVNC\WinVNC4` に `SecurityTypes`（REG_SZ）が `None` として入ることをエミュレーションで確認した（キー1件・値1件・エラー0）。

- **実機での確認はまだ行っていない。** 解析は「コードがその名前と型をどう扱うか」までで、実際に認証が外れるかは端末で確かめる必要がある。
- `HKEY_CURRENT_USER` はコールドブートで初期化される機種がある。その場合は起動のたびにこの `.reg` を入れ直すか、起動スクリプトからインポートする運用が要る（`CEScript` は `app` 命令のみで、レジストリ取り込み命令は確認できていない）。
- `winvnc.exe` が設定を読むのは起動時のみ。変更後にプロセスの再起動が必要。
- 解析対象は `tools/vnc_rev/winvnc.exe`（413,696バイト、SHA-256 `fd30c2ebc50ad2932b2335f2f18bb4f05f691d96aba38f3051a703764b046203`）。別ビルドではアドレスも挙動も変わりうる。
- 中間報告として参照したチャットの「HKCU に保存される」という記述は、今回バイナリ側で裏付けが取れた。ただし同チャットの `"Password"=hex:...` / `"SecurityTypes"="VncAuth"` の例は出典不明のため、そのままは採用していない。

## 再現

```powershell
python analysis/vnc/strings.py tools/vnc_rev/winvnc.exe --filter "RealVNC|SecurityTypes|Password"
python analysis/vnc/imports.py tools/vnc_rev/winvnc.exe
python analysis/vnc/xref.py tools/vnc_rev/winvnc.exe --ldr 0x13f74
python analysis/vnc/xref.py tools/vnc_rev/winvnc.exe --arm --dump 0x13d50 0x13d90
python analysis/vnc/xref.py tools/vnc_rev/winvnc.exe --arm --dump 0x23bbc 0x23d20
python analysis/vnc/xref.py tools/vnc_rev/winvnc.exe --arm --dump 0x3a2e0 0x3a3b0
```

`imports.py` は作業フォルダーの `gbt_update_1_2_us/FW/nkbin_dump/coredll.dll` を序数解決に使う。`xref.py` は ARM 前提のため `--arm` を付ける（このバイナリはインポートサンクと本体の大半が ARM コード）。
