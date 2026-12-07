# code store の置き場と層: ASTro と koruby の変更案（第 2 版、2026-12-07）

user 2026-12-07「さっき設計した code store API について、koruby 側、ASTro 側の変更をまとめ、それを codex にレビューしてもらっといて」→ Codex のレビュー（高 6・中 3・低 1）→ user「新版を artifact にしてレビューさせて」。
仕様（何をしたいか）は `sample/koruby/docs/code_store_spec.md`（了承済み）。ここは**どう変えるか**。まだ実装していない。
レビューの記録: `~/ruby/src/trials/2026-12-07-code-store-api-codex-review/`（`review.md` が Codex の指摘、`README.md` が受け止め）。

## 第 1 版からの変更点（一覧）

| # | 第 1 版 | 第 2 版 | きっかけ |
|---|---|---|---|
| 1 | 最初から `shared/`（全プログラム共有）に焼く | 最初はプログラムごとの層だけ。`shared/` は最後の段で、条件（§1.8）が揃ってから | Codex 1。了承済み仕様とも食い違っていた（lead の書き損じ） |
| 2 | PGC（`PGSD_` と索引 `hopt_index.txt`）も層を順に探す | 移行の間は PGC をプログラム層の同じ世代に閉じる。PG の作り直し（H 1 つ + プロファイル、user 了承 12/07）が済めば `PGSD_` と索引は無くなり、店は `H → コード` だけになる | Codex 2、PGO の設計 |
| 3 | 排他は `astro_cs_build` の冒頭の flock、公開は all.so の rename | 書き手の排他は**最初の書き込みの前**から。成果物（all.so・`op/`・索引・マニフェスト）を**不変の世代**にまとめ、「現行の世代」への参照を 1 回の rename で切り替える。古い世代は使っているプロセスがいる間は消さない | Codex 3 |
| 4 | 層を探すとき、関数・記述子・`op/*.o` を別々に引く | 層と世代を 1 組で選び、ノードの束縛に持つ。weave も同じ世代の `op/` を読む | Codex 4 |
| 5 | build-id = cc の版・CFLAGS・ヘッダ（`cc -M`）・runtime の版 | 2 段に分ける: (a) **マニフェスト**（koruby 本体・runtime・生成 C が読むファイル全部・生成時の設定・店の形式・必要な CPU 機能）の中身のハッシュ = ディレクトリ名、(b) **ツールチェーン**（cc の版・ターゲット・実効フラグ）は世代ごとに記録し、焼くときに照合。読むだけの起動では cc を呼ばない | Codex 5・7 |
| 6 | 末端のディレクトリの所有者と `0700` を確かめる | 信頼できる起点からディレクトリの FD でたどる（symlink を拒否）。`.so` も `.o` も、検査した FD のまま読む。シェル文字列をやめて引数の配列で cc を呼ぶ。**同じ UID の他のプロセスによる改変は守らない**と明記 | Codex 6 |
| 7 | 開発中の木は起動ごとに `cc -M`（mtime で覚える） | Makefile がビルドのときに依存の一覧とマニフェストを作り、起動はそれを読むだけ | Codex 7 |
| 8 | `astro_cs_open` は `bool` を返す | 状態を 4 つで返す（書ける / 読むだけ / 使わない / 設定の誤り）。プロセスに 1 回だけ。既存の `astro_cs_init` は今のまま残し、他のサンプルは移らなくてよい | Codex 8 |
| 9 | 移行は「API → koruby の店 → 再配置 → 検査」 | 「プログラム層 + 排他 + 世代」→「再配置と配布一式（専用の preload 層）」→「PG の作り直し」→「共有」 | Codex 9 |
| 10 | プログラムの鍵は SHA-256 の先頭 16 桁 | SHA-256 の全体。`origin` を照合し、違えば使わない。長いパスは動的に扱う | Codex 10 |
| 11 | （無し） | `shared/` は**追記だけ**の店にする: `SD_<H>` は中身で決まる名前なので、一度置いたファイルは書き換えない・消さない（世代ごと捨てるだけ） | 12/07 の会話 |
| 12 | 「共有して害が無いことは 12/07 の監査で確かめた」 | 削除。監査は「その対象・その構成で取り違えが出なかった」回帰の確認で、共有の保証ではない。焼いた順で中身が変わる、という lead の会話での主張は誤りで撤回済み（予算は入口ごとに初期化） | Codex 1、撤回 |

## 0. 今の作り（2026-12-07 の master、確かめた事実）

- API は `runtime/astro_code_store.h` の `astro_cs_init(store_dir, src_dir, version)`。store は 1 つ＋任意の preload（`astro_cs_set_preload`、SD_ の検索の後ろ）。
- 27 サンプルが `astro_cs_init` を呼び、21 本は `astro_cs_init("code_store", ".", 0)`（cwd の store、ヘッダも cwd 基準、版の検査なし）。
- koruby: `astro_cs_init("code_store", KORUBY_SRC_DIR, koruby_store_version())`。版 = exe と prelude の mtime の新しい方。preload は `KORUBY_SRC_DIR/preload_store/all.so`。実行時コンパイルの `-I` はビルド時の絶対パス。
- all.so の差し替えは「一時ファイルに link → rename」。排他は無い。
- x86-64 の既定は loader-only store（all.so は名前と記述子だけ、機械語は `op/<SD>.o`、`astro_cs_instantiate` で weave）。
- PG（実験、環境変数で有効）は `PGSD_<Hopt>` と索引 `(Horg, file, line) → Hopt` を使う。既定の AOT と make test は使わない。

## 1. ASTro（runtime）の変更

既存の関数のシグネチャは変えない。新しい関数を足し、koruby を最初の利用者にする。

### 1.1 `astro_cs_open`

```c
enum astro_cs_status {
    ASTRO_CS_RW,      // 書ける層を開けた（焼く）
    ASTRO_CS_RO,      // 読むだけ（書ける置き場が無い・排他が保証できない置き場・-e など）
    ASTRO_CS_OFF,     // 使わない（<LANG>_CODE_STORE="" など、明示の無効化）
    ASTRO_CS_ERROR,   // 設定の誤り（lang や build-id がパスの 1 要素として不正など）
};
struct astro_cs_config {
    const char *lang;              // "koruby"。環境変数名と XDG の下の名前
    const char *manifest;          // マニフェストのファイル（1.2）。NULL なら開発用の既定
    const char *program_key;       // プログラムの識別（呼び手が決める文字列）。NULL = プログラム層なし（読むだけ）
    const char *src_dir;           // 生成 C が #include するヘッダの置き場
    const char *const *ro_layers;  // 読み取り専用の層（配布物の preload）。NULL 終端
    const char *cflags;            // 焼くときの実効フラグ（ここで確定。astro_cs_build の引数では変えない）
    bool        write;             // false なら焼かない
};
enum astro_cs_status astro_cs_open(const struct astro_cs_config *cfg);
```

- プロセスに 1 回だけ、最初の load より前に呼ぶ。2 回目は `ASTRO_CS_ERROR`。cfg の文字列は中で写す。
- `astro_cs_init` / `astro_cs_set_preload` は今の呼び順・挙動のまま残す（他のサンプルの経路）。新旧を同じプロセスで混ぜない。
- 置き場の決め方（上から順）: `<LANG>_CODE_STORE`（空文字列 = OFF）→ `ASTRO_CS_STORE_DIR`（ASTro 共通の開発用）→ `$XDG_CACHE_HOME/<lang>/` → `$HOME/.cache/<lang>/` → 無ければ RO（ro_layers だけ読む）。どれを選んでも、その下に `<build-id>/` を作る（明示の置き場でも build-id で分ける）。

### 1.2 build-id とマニフェスト

- **マニフェスト**: 生成 C のコンパイルの入力を並べたファイル。koruby 本体の実行ファイル・runtime・生成 C が読むファイル全部（`node_eval.c`・`node_dispatch.c` の直接 include を含め、実効の前処理条件での依存一覧）・生成時の設定（`KORUBY_POOL`・`KORUBY_FLINK` など）・店の形式の版・必要な CPU 機能。
  - Makefile がビルドのときに作る（`make` の依存の規則に載せる）。開発中の木も同じ。起動時に `cc -M` は走らせない。
  - **build-id = マニフェストの中身の SHA-256**。これがディレクトリ名。
- **ツールチェーンの ID**: cc のパス・`-dumpfullversion`・`-dumpmachine`・実効フラグ・`-march` が解決した CPU 機能。
  - 焼くときに（どのみち cc を呼ぶので）計算し、世代のマニフェストに書く。
  - 現行の世代と ID が違えば、新しい世代は前の世代を引き継がずに空から作る。
  - **読むだけの起動では cc を呼ばない。** 焼き上がったコードは cc が変わっても動く。照合するのは CPU 機能だけ（cpuid で確かめ、足りなければその層を使わない）。
- 配布物の preload は、マニフェストと CPU 機能を `dlopen` の**前に**照合し、合わなければ読まない（インタプリタで動く）。

### 1.3 層と世代

```
<root>/<build-id>/
  prog/<key>/            # プログラムごと（key = program_key の SHA-256 全体）
    origin               # program_key の元の文字列。開いたときに照合し、違えば使わない
    lock                 # 書き手の排他
    current -> gen/7     # 現行の世代（symlink、rename で切り替える）
    gen/7/{all.so, op/, c/, index, manifest, inuse}
    profile              # PG のプロファイル（データ、§1.7）
  preload/               # 配布物の preload を焼き直した層（読むのは ro と同じ扱い）
  shared/                # 最後の段（§1.8）まで作らない
```

- **世代は不変。** 一度公開した `gen/N/` の中は書き換えない。焼くと `gen/N+1/` ができる。
- 新しい世代の作り方: 作業用の `tmp/<pid>/` で、現行の世代の `op/*.o` と `c/` をハードリンクで引き継ぎ（`SD_<H>` は中身で決まる名前なので、同じ名前のファイルを書き換えることは無い）、新しい SD を足し、all.so を link し、マニフェストを書く → `gen/N+1` へ rename → `current` を作り直した symlink の rename で切り替える。
- 読むプロセスは、起動時に `current` が指す世代を 1 つ決め、その世代の `inuse` に `flock(LOCK_SH)` を取って終わりまで持つ。
- 探す順: `prog/<key>` → `preload/` → `ro_layers` →（最後の段で）`shared/`。**層と世代を 1 組で選ぶ**: 関数・記述子・`op/*.o` が揃った候補を見つけた層・世代を、ノードの束縛に持つ。遅い weave も reload もそこから解く。下の層に落ちるときは候補ごと選び直す。

### 1.4 書き手の排他

- 書き手は、**最初に何かを書く前に**（`astro_cs_compile` が索引に追記したり C を書いたりする前に）、層の `lock` に `flock(LOCK_EX | LOCK_NB)` を取る。取れなければ、そのプロセスは焼かない（待たない。インタプリタと今ある SD で走る）。
- 書いたものは作業用の `tmp/<pid>/` にだけ置き、ビルドが成功してから世代として公開する。失敗したら `tmp/<pid>/` ごと捨てる。索引も世代の中にあるので、失敗した焼きが索引を汚さない。
- flock が効かない置き場（`statfs` で NFS などと分かるもの）は RO にする。

### 1.5 掃除

- `current` でない世代は、`inuse` に `flock(LOCK_EX | LOCK_NB)` が取れたとき（＝使っているプロセスがいない）だけ消す。
- `--clear-cache` も同じ規則で、使われている世代と `lock` は消さない。

### 1.6 信頼の境界

- 信頼できる起点（`<LANG>_CODE_STORE` で渡された場所か、XDG / HOME の cache）から、ディレクトリの FD で 1 段ずつたどる（`openat` + `O_NOFOLLOW`）。各段で、所有者が自分・グループと他者が書けない・種類がディレクトリ / 普通のファイル、を確かめる。
- 確かめた FD のまま読む: `.so` は `/proc/self/fd/<n>` で `dlopen`、`.o` は FD から読む（weave も実行コードになるので同じ境界）。`.so` の依存の探索先（RUNPATH）も境界に含める。
- cc・リンカ・削除はシェル文字列をやめ、引数の配列（`posix_spawn`）とファイル操作の API で行う（空白を含むパスで壊れない）。
- **範囲外**: 同じ UID の他のプロセスによる改変は守らない（`0700` や flock では防げない。守るなら別の主体が管理する成果物が要る）。

### 1.7 PG（プロファイルで焼く SD）

- **移行の間（今の Hopt の作りが残る間）**: `file != NULL` の焼き（`PGSD_` と索引）はプログラム層にだけ置き、索引と `PGSD_` は同じ世代の中で組にして引く。外れたら普通の `SD_` の探索へ進む。
- **PG の作り直しの後**（`~/ruby/src/trials/2026-12-07-astro-pgo-design/`、user 了承 12/07）: ヒントと cold の印はノードの普通のオペランド / 印になり H に混ざる。SD は全部 `SD_<H>`、`PGSD_` と索引は無くなる。プログラム層に残るのは**データ**としてのプロファイル（前回の走行で落ち着いた注釈、`H0 → [(番号, 注釈)]`）だけ。プロファイルは外れても遅くなるだけなので、世代と排他の対象から外す（読むときに形式を検査し、駄目なら捨てる）。

### 1.8 共有の層（最後の段）

有効にする条件:
1. PG の作り直しが済んでいる（同じ名前に違う C が入る経路 = Hopt が無い）。
2. 生成器が「定数として焼く値」「生成を分岐させる値（子の no_inline・`@canonical=`）」「実行時に束縛する値（穴）」を区別し、前の 2 つがハッシュに入ることを生成時に検査する。
3. 検証モード `ASTRO_CS_VERIFY=1`: 焼くときに SD ごとに「ノードの形・焼いた定数・生成の分岐・穴の型と並び」を書き、読むときに照合する（穴に入るプロセス固有の値は比べない）。gate の 1 構成で常に有効にする。

`shared/` は追記だけ: 同じ `SD_<H>` が既にあれば足さない。世代の作り方・排他・掃除はプログラム層と同じ。

### 1.9 インストール

- `make install PREFIX=…` で `runtime/*.h` を `PREFIX/include/astro/` へ。生成 C の `-I` は `ASTRO_INCLUDE_DIR` → 実行ファイルからの相対の既定、の順。

## 2. koruby の変更

### 2.1 再配置

- `KORUBY_SRC_DIR` などビルド時の絶対パスを、実行時に決める `koruby_home()` に置き換える: `KORUBY_HOME` → `/proc/self/exe` の位置から `../lib/koruby/<ver>/`。開発中の木（実行ファイルの隣に `node.def` がある）ではその木。
- 配布物の配置:
  ```
  PREFIX/bin/koruby
  PREFIX/lib/koruby/<ver>/{prelude/, prelude_ast.so, koruby_regex.so, libastrogre.so,
                           manifest, preload/{all.so, op/, manifest}, include/ (prism を含む)}
  PREFIX/lib/ruby/<ver>/
  ```

### 2.2 code store

- `astro_cs_open` は `main.c` で呼ぶ（プログラムの情報と実効フラグが揃う所。今の `node.c` の INIT ではない）。
  - `program_key` = main スクリプトの実パス。`-e`・標準入力は NULL（プログラム層なし、焼かない）。
  - `ro_layers` = `<home>/preload`。
- preload の焼き直しは、通常の起動ではしない。`make install` か明示の焼き（`koruby --bake-preload`）で `<root>/<build-id>/preload/` に焼く。
- `--ccs` を `--clear-cache` に広げる（§1.5 の規則）。
- テスト・gate・rubyspec のスクリプトは、cwd の `code_store/` を `rm -rf` する代わりに `KORUBY_CODE_STORE=<一時ディレクトリ>` を渡す。

### 2.3 Makefile

- ビルドのときにマニフェスト（§1.2）を作る。`make install PREFIX=…`（§2.1 の配置、preload を焼く）。

## 3. 移行の順

1. **プログラム層 + 排他 + 世代**（§1.1・1.3〜1.5・1.7 の移行の間の分）。今の開発中の木の include パスのまま。koruby の店をこれに切り替え、テストのスクリプトを `KORUBY_CODE_STORE` に。
2. **再配置と配布一式**（§1.2・1.6・1.9、§2.1・2.3）。マニフェスト・専用の preload 層・dlopen 前の照合・信頼の境界。
3. **PG の作り直し**（PGO の設計メモの段 1 以降）。`PGSD_` と索引が無くなり、プロファイルがプログラム層のデータになる。
4. **共有の層**（§1.8）。
5. 他のサンプルは今の `astro_cs_init` のまま動く。移るのは各サンプルの都合で（急がない）。

## 4. 未決

- 世代の掃除の頻度（自動でするか、`--clear-cache` だけか）。最初の版は自動の掃除をしない（仕様 §3.6 のまま）。
- `prog/<key>` が増え続ける問題（スクリプトを 1 回走らせるたびに層ができる）。いつ焼くか（明示したときだけか、何度か走ったら焼くか）と、古い層を消す規則を決める必要がある。今の koruby がどの場合に焼くかは、この版では確かめていない。
- NFS の判定の範囲（`statfs` の f_type で十分か）。
