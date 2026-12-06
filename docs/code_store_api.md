# code store の置き場と層: ASTro と koruby の変更案（2026-12-07、lead 案・第 1 版）

**レビュー済み（Codex、2026-12-07）: 高 6・中 3・低 1 の指摘があり、第 2 版で直す予定。** 指摘と受け止めは `~/ruby/src/trials/2026-12-07-code-store-api-codex-review/README.md`。大きな点: 初版は `shared` でなくプログラム層を既定に（§1.3 は仕様と食い違っていた）、排他は最初の書き込みから公開まで・世代ごとの原子的な公開、層の選択を関数・記述子・`op/` で揃える、build-id の入力の不足（`node_eval.c` などの直接 include・生成時の環境変数・CPU 機能）、移行の順の組み替え。

user 2026-12-07「さっき設計した code store API について、koruby 側、ASTro 側の変更をまとめ、それを codex にレビューしてもらっといて」。
仕様（何をしたいか）は `sample/koruby/docs/code_store_spec.md`（了承済み）。ここは**どう変えるか**。まだ実装していない。

## 0. 今の作り（2026-12-07 の master、確かめた事実）

- API は `runtime/astro_code_store.h` の `astro_cs_init(store_dir, src_dir, version)`。store は 1 つ（`store_dir`）＋任意の preload（`astro_cs_set_preload`、SD_ の検索の後ろ）。
- 27 サンプルが `astro_cs_init` を呼び、21 本は `astro_cs_init("code_store", ".", 0)`（cwd の store、ヘッダも cwd 基準、版の検査なし）。
- koruby: `astro_cs_init("code_store", KORUBY_SRC_DIR, koruby_store_version())`（`node.c` の INIT）。版 = exe と prelude の mtime の新しい方。preload は `KORUBY_SRC_DIR/preload_store/all.so`。実行時コンパイルは `-I KORUBY_SRC_DIR -I ASTRO_RUNTIME_DIR`（ビルド時の絶対パス）。
- all.so の差し替えは「一時ファイルに link → rename」。焼く区間の排他（flock など）は無い。
- x86-64 の既定は loader-only store（all.so は名前と descriptor だけ、機械語は `op/<SD>.o`、`astro_cs_instantiate` で weave）。
- SD の名前は `SD_<Merkle hash>`。2026-12-07 の監査（trials/2026-12-07-sd-hash-completeness）で、SD が焼き込む値はすべてハッシュに入っている（`hash_double` の 32 bit 畳み込みを直した後）。

## 1. ASTro（runtime）の変更

既存の関数のシグネチャは変えない（全サンプル共通。memory の決まり）。新しい関数を足し、koruby を最初の利用者にする。

### 1.1 `astro_cs_open`（置き場を決めて開く）

```c
struct astro_cs_config {
    const char *lang;              // "koruby": 環境変数名と XDG の下のディレクトリ名に使う
    const char *build_id;          // NULL なら astro_cs_build_id() で計算（1.2）
    const char *program_key;       // NULL: 共有の層だけ使う。非 NULL: その名前の program 層も作る
    const char *src_dir;           // 生成 C が #include する言語側のヘッダの置き場（今の src_dir）
    const char *const *ro_layers;  // 読み取り専用の store（配布物に同梱の preload など）、NULL 終端
    bool        write;             // false なら焼かない（読むだけ）
};
// 戻り値: 書ける store を開けたら true。false でも ro_layers は読む（焼かずにインタプリタで動く）。
bool astro_cs_open(const struct astro_cs_config *cfg);
```

置き場の決め方（上から順、最初に作れて書けたもの）:
1. `<LANG>_CODE_STORE`（大文字。空文字列 = 書ける store を使わない）
2. `$XDG_CACHE_HOME/<lang>/<build_id>/`
3. `$HOME/.cache/<lang>/<build_id>/`
4. どれも駄目 → 書ける store なし

その下の配置: `shared/`（全プログラム共有、SD は中身で引くので共有できる）と `prog/<key>/`（program_key があるとき。key は呼び手が渡した文字列の SHA-256 先頭 16 桁、元の文字列は `prog/<key>/origin` に書く）。
ディレクトリは `0700` で作り、開くときに所有者が自分で他者が書けないことを確かめる（他人が置いた .so を dlopen しないため）。

### 1.2 build-id

```c
// 生成 C のコンパイルの入力から計算する: cc のパスと `-dumpfullversion`、CFLAGS、
// 生成 C が #include するヘッダ（cc -M で列挙）の中身、ASTro runtime の版。結果は hex 32 桁。
const char *astro_cs_build_id(const char *src_dir, const char *extra_cflags);
```
- 実行時に毎回 `cc -M` を走らせるのは重いので、配布物ではインストール時に計算して `build-id` ファイルに書き、`cfg->build_id` で渡す。開発中の木では起動時に計算してよい（結果を `<src_dir>/.astro_build_id` に、入力の mtime を鍵にして覚える）。
- 今の `version` 引数（mtime）は、新しい API では使わない（build-id のディレクトリが分かれることで古い SD を読まない）。

### 1.3 層（layers）

- SD_ / PGSD_ を探す順: `prog/<key>` → `shared` → `ro_layers[0..]`。今の preload は `ro_layers` の 1 つとして扱う（`astro_cs_set_preload` は互換のため残す）。
- 焼く先: 既定は `shared`（共有して害が無いことは 2026-12-07 の監査で確かめた範囲）。`program_key` があり呼び手が望めば `prog/<key>`（PGC / Hopt のようにプログラムの実行結果に依る SD はこちら）。
- loader-only store の `op/<SD>.o` も層ごとに持つ。weave（`astro_cs_instantiate`）は SD が見つかった層の `op/` を読む。

### 1.4 焼く区間の排他

- `astro_cs_build` の冒頭で、焼く先の層の `lock` に `flock(LOCK_EX | LOCK_NB)`。取れなければ焼かずに戻る（待たない）。
- all.so の差し替えは今の rename のまま。読む側は rename 前後のどちらかの all.so を見るだけで、半端な状態は見ない。

### 1.5 取り違えの検査（原則 (4)）

- 生成時の検査（astrogen）: SD が定数として焼くオペランドが、ハッシュに入る種類であることを生成時に確かめる（入らない種類 `void *` などを SD が焼こうとしたら生成エラー）。
- 検証モード `ASTRO_CS_VERIFY=1`: 焼くときに SD ごとの「形」（ノードの種類とオペランドの列の正規形）を `<layer>/shape/<SD>` に書き、読むときに今のノードの形と比べる。違えば標準エラーに報告して、その SD を使わない（gate の 1 構成で常に有効にする）。

### 1.6 インストール

- `make install PREFIX=…` で `runtime/*.h` を `PREFIX/include/astro/` へ。生成 C の `-I` は、`ASTRO_INCLUDE_DIR`（環境変数）→ 実行ファイルからの相対の既定、の順で決める。

## 2. koruby の変更

### 2.1 再配置（ソースの木なしで動く）

- `KORUBY_SRC_DIR` などのビルド時の絶対パス（prelude・`lib/ruby`・`prelude_ast.so`・`preload_store`・`-I` の 2 つ）を、実行時に決める `koruby_home()` に置き換える: `KORUBY_HOME` → 実行ファイル（`/proc/self/exe`）の位置から `../lib/koruby/<ver>/`。開発中の木（実行ファイルの隣に `node.def` がある）ではその木を使う。
- 配布物の配置:
  ```
  PREFIX/bin/koruby
  PREFIX/lib/koruby/<ver>/{prelude/, prelude_ast.so, koruby_regex.so, libastrogre.so, build-id, preload/all.so, include/}
  PREFIX/lib/ruby/<ver>/        # 今の root/lib
  ```

### 2.2 code store

- `node.c` の INIT: `astro_cs_init("code_store", …)` をやめ、`astro_cs_open(&(struct astro_cs_config){ .lang = "koruby", .program_key = <main スクリプトの実パス、-e なら NULL>, .src_dir = <home>/include, .ro_layers = { <home>/preload }, .write = true })`。
- `main.c` の preload: インストール時に焼いたものを ro 層として読む。build-id が違う・無いときは `shared` に焼き直す（書ければ）。
- `--ccs` を `--clear-cache` に広げる（`<store-root>/<build-id>` と、古い build-id のディレクトリを消す）。`KORUBY_CODE_STORE` で置き場を指定できる。
- 開発中の木も同じ決め方にする（user 了承 12/07）。テスト・gate・rubyspec のスクリプトが cwd の `code_store/` を前提にしている所は、`KORUBY_CODE_STORE=<一時ディレクトリ>` を渡す形に書き換える（`rm -rf code_store` の代わり）。

### 2.3 Makefile

- `make install PREFIX=…`（2.1 の配置、preload を焼く、build-id を書く）。
- 開発中の木の build-id は 1.2 の方法で起動時に。

## 3. 移行の順

1. ASTro: 1.1〜1.4（`astro_cs_open`・build-id・層・flock）。既存の `astro_cs_init` はそのまま。
2. koruby: 2.2（store だけ）。テスト・gate のスクリプトを `KORUBY_CODE_STORE` に。
3. koruby: 2.1・2.3（再配置と install）。
4. ASTro: 1.5（検査・検証モード）と 1.6（ヘッダの install）。
5. 他のサンプルの切り替え（各サンプルの作業、急がない）。

## 4. 未決・レビューで見てほしい点

- 共有の層に焼いた SD を別のプログラムが使う安全性（1.5 の検証モードで足りるか）。
- 他人が書けるディレクトリ・別ユーザーの cache を dlopen しない守り（1.1 の検査で足りるか）。
- build-id に入れるもの（cc・CFLAGS・ヘッダ・runtime 版）の過不足と、`cc -M` の費用。
- NFS など flock が効かない置き場。
- 層ごとの `op/` と weave（loader-only store）の扱い。
