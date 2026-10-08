# gigabeat T 用 VNC（EfonVNC Server WinCE Edition）

端末で動かす RealVNC 4.0 系のVNCサーバーと、その設定ファイル。

| ファイル | 説明 |
|---|---|
| `winvnc.exe` | VNCサーバー本体（413,696バイト、SHA-256 `fd30c2eb…b046203`） |
| `vncconfig.exe` | 設定GUI（98,816バイト）。GUI操作できない端末では使わない |
| `noauth.reg` | 認証なしで接続させるための設定 |

EXEは第三者の配布物なのでGit管理から除外している（`.gitignore`）。`noauth.reg` と設定の根拠だけを管理する。

## 設定の保存先

`HKEY_CURRENT_USER\Software\RealVNC\WinVNC4`。`winvnc.exe` はこのキーを読み取り専用で参照し、書き込むのは `vncconfig.exe` 側。

| 値 | 型 | 意味 |
|---|---|---|
| `SecurityTypes` | REG_SZ | 受け付ける認証方式の名前。`None`（認証なし）または `VncAuth`（パスワード） |
| `Password` | REG_BINARY | VncAuth用パスワードの難読化8バイト |
| `PortNumber` | REG_DWORD | 接続ポート（既定 5900） |
| `HTTPPortNumber` | REG_DWORD | Javaビューア用HTTPポート |
| `Hosts` | REG_SZ | 接続を許可するホストのフィルタ |
| `QueryConnect` | REG_DWORD | 接続時に端末側で確認するか |

表の型は `winvnc.exe` の値読み出し（型1=文字列、型3=バイナリ、型4=`"%u"` の10進文字列）と、設定登録時の既定値（`PortNumber` は `0x170c` = 5900）から決めている。`SecurityTypes` を REG_SZ 以外で書くと別の経路で読まれ、`None` にならない。詳細と逆アセンブル根拠は[解析レポート](../../analysis/vnc/report.md)。

`noauth.reg` は同梱のレジストリエディタのインポート処理で取り込めることをエミュレーションで確認済み（キー1件・値1件・エラー0、`SecurityTypes` が REG_SZ の `None` になる）。

## 適用

1. `noauth.reg` を端末へ送る。MTPは通常形式（`--format generic`）でよい。
2. キー専用レジストリエディタ `RegEdit.exe` の `Import .reg file` でこのファイルを選び、確認でYesを選ぶ。
3. `winvnc.exe` を再起動する。

`HKEY_CURRENT_USER` はコールドブートで消える機種があるため、消えるようなら起動のたびに入れ直す。

**実機での動作確認はまだ行っていない。**
