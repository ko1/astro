# code store の置き場と扱い（配布向けの提案仕様、2026-12-07 lead 案）

状態: **提案**（user の判断待ち）。user 2026-12-07「code store については、提案仕様をまとめてください」。
前提の議論: 配布は Docker イメージ（gcc 込み）と tarball（rbenv / mise）と koruby.wasm。
ソースは astro に残し、配布用のリポジトリを別に作る案（未決）。

## 1. 目的

- インストール先（読み取り専用でもよい）から起動した koruby が、ソースの木なしで動く。
- AOT の結果（SD の .so）は、使う人ごとの書き込める場所に溜まり、次の起動で使われる。
- koruby を入れ替えたら、古い SD は使われない（SEGV しない）。
- 別のプログラムが焼いた SD を誤って使わない（下の §5 の健全性の問題が片付くまでは、分けて置く）。
- 書き込める場所が無くても、焼かずにインタプリタで正しく動く。

## 2. 今の作り（2026-12-07 の master で確かめた事実）

| もの | 今の置き場 | 根拠 |
|---|---|---|
| プログラムの code store | cwd 相対の `code_store/` | `node.c` の `astro_cs_init("code_store", KORUBY_SRC_DIR, …)` |
| プリロード | `KORUBY_SRC_DIR/preload_store/all.so` | `main.c` の `KORUBY_PRELOAD_DIR` |
| 実行時コンパイルのヘッダ | `-I KORUBY_SRC_DIR -I ASTRO_RUNTIME_DIR`（ビルド時の絶対パス） | `main.c` 584 行付近 |
| 置き場の上書き | `ASTRO_CS_STORE_DIR`（ソースは `ASTRO_CS_SRC_DIR`） | `runtime/astro_code_store.c` の `astro_cs_init` |
| 版の判定 | `preload_version()` = exe と prelude の **mtime** の新しい方。store の `version` ファイルと違えば中身を消す | `main.c` `preload_version` / `koruby_store_version`、`astro_cs_check_version` |
| all.so の差し替え | 一時ファイルに link して rename（原子的） | `astro_code_store.c` 1297 行付近 |
| 同時に焼くプロセスの排他 | flock などの排他は無い（rename だけ） | 同上（`flock` は 0 件） |

## 3. 提案

### 3.1 置き場の決め方（上から順に最初に当たったもの）

1. `KORUBY_CODE_STORE`（明示。空文字列なら AOT の store を使わない）
2. `$XDG_CACHE_HOME/koruby/<build-id>/`
3. `$HOME/.cache/koruby/<build-id>/`
4. どれも作れない・書けない → store を使わない（焼かない、読まない）。警告は `-W` のときだけ出す。

`ASTRO_CS_STORE_DIR` は ASTro 共通の開発用として残す（koruby では 1 より弱い）。

### 3.2 build-id

- koruby の実行ファイルと、AOT がコンパイル時に読むヘッダ一式と、gcc の版（`cc -dumpfullversion`）の **中身のハッシュ**（mtime ではない）。
- インストール時（`make install`）に一度だけ計算し、`PREFIX/lib/koruby/<ver>/build-id` に書く。実行時は読むだけ。開発中の木では今の mtime の判定を続けてよい。
- gcc を版に入れる理由: SD は実行時に gcc で作るので、gcc の版で機械語も性能も変わる（例: soundB の no-tree-sra は gcc 15 の SRA への対処）。
- koruby を入れ替える・gcc を更新すると別のディレクトリになるので、古い SD を読む経路が仕組みとして無くなる。古いディレクトリは `--clear-cache` か、下の §3.6 の掃除で消える。

### 3.3 中の分け方

```
<store-root>/<build-id>/
  shared/                 # (将来) 全プログラム共有。§5 が片付くまで使わない
  prog/<key>/             # プログラムごと。key = main スクリプトの実パスの SHA-256 先頭 16 桁
    all.so, version, od/, op/ …   # 今の code_store の中身そのまま
  prog/<key>/origin       # 元のパス（人が見るため。判定には使わない）
```

- `-e` や標準入力のプログラムは key を `-e` とし、焼かない（今の挙動を確かめて合わせる）。
- §5 の健全性の問題が片付いたら、`shared/` 1 つに寄せる（中身で引くストアなので、gem のメソッドなどは全プログラムで使い回せる）。

### 3.4 プリロード（prelude と起動時に読むもの）

- インストール時に焼き、`PREFIX/lib/koruby/<ver>/preload/all.so` に置く（読み取り専用）。
- 実行時はそれを読むだけ。無い・build-id が違うときは、`<store-root>/<build-id>/preload/` に焼き直す（書ければ）。

### 3.5 同時に走るプロセス

- all.so の差し替えは今の「一時ファイル + rename」のまま。
- 焼く（cc を呼んで all.so を作り直す）区間は `prog/<key>/lock` の `flock(LOCK_EX | LOCK_NB)` で 1 プロセスに絞る。取れなかったプロセスは焼かずに進む（待たない）。

### 3.6 大きさと掃除

- `koruby --clear-cache`: `<store-root>` を消す（今の `--ccs` を広げる）。
- 自動の掃除（今の build-id 以外のディレクトリを、最後に使ってから 30 日で消すなど）は最初の版ではしない。必要になってから決める。

### 3.7 ヘッダと gcc

- AOT のヘッダは `PREFIX/lib/koruby/<ver>/include/` に置き、実行時コンパイルの `-I` はそこを指す（実行ファイルの位置から決める。`KORUBY_HOME` で上書き）。
- `cc` が見つからない（tarball を gcc の無い環境で使う）ときは、焼かずにインタプリタで動く。Docker イメージは gcc を固定して同梱する。

### 3.8 wasm

- koruby.wasm は AOT 済みのものを埋め込むので、code store を使わない（今の `KORUBY_EMBED` の経路）。

## 4. 実装の順（案）

1. 再配置: `KORUBY_SRC_DIR` などの焼き込みをやめ、実行ファイルの位置から決める（§3.7）。
2. 置き場の決め方と build-id（§3.1〜3.3）。開発中の木では今の挙動（cwd の `code_store/`）を残すか、同じ決め方に揃えるかは決める（下の §6 の問い 2）。
3. 焼く区間の flock（§3.5）。
4. プリロードをインストール時に焼く（§3.4）。

## 5. 依存: SD の取り違え（健全性、調査中）

- 2026-09-21、cwd の code_store を別のプログラムと共有して、子プロセスが焼いた SD を親が拾い、クラス本体のフレームが `<main>` になった（rubyspec absolute_path_spec）。ノードのハッシュが SD の中身を一意に決め切れていない = ASTro の原則 (4) に反する。
- 手掛かり: docs/usage.md で `void *` のオペランドはハッシュに入らない（「プロセスごとのポインタ」）。SD がその値に依存していれば取り違える。
- user 依頼（2026-12-07）で agent hashA が調べている（`~/ruby/src/trials/2026-12-07-sd-hash-completeness/`）。結果で §3.3 の `shared/` を使えるかが決まる。

## 6. 決めてほしいこと

1. §3.1 の置き場の決め方（XDG のキャッシュ、書けなければ焼かない）でよいか。
2. 開発中の木（ソースから make したもの）も同じ決め方にするか。今の cwd の `code_store/` は、取り違え（§5）とテストのたびの掃除（`rm -rf code_store`）の元なので、揃える方がよいと lead は考える。ただし gate や rubyspec のスクリプトが cwd の code_store を前提にしている所は書き換えが要る。
3. build-id に gcc の版を入れるか（lead は入れる案）。
