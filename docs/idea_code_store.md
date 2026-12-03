# ASTro Code Store

特化コード (SD) を保存し、次の実行で読み込んで使うためのランタイムライブラリ。
`runtime/astro_code_store.{h,c}`・`runtime/astro_loader.c`・`runtime/astro_hole.h` として提供。
「ハッシュでコードを一意に特定する」という核心アイデア ([idea.md](./idea.md) §2.4–2.5) の実装基盤で、
AOT / PG / JIT ([idea_jit.md](./idea_jit.md)) はすべてこの上に乗る。

この文書は 2 部に分かれる。

- **第 I 部 (§1–§6) code store から読む** — ストアに何が置いてあり、プロセスがそれをどう見つけ、
  いつ読み込むか。SD の 3 種類 (plain / pool / patch) とストアの形・名前の引き方 (GNU hash)・patch SD のコピーと費用。
- **第 II 部 (§7) code store を実現する** — SD は木の**形**ごとに 1 つを共有する。それでいて
  ノードごとの**値**を速く使えるようにする仕組み (ロード時ノード束縛)。生成器・記述子・ローダ。

経緯・過去の計測は `sample/koruby_precise/docs/copy_and_patch.md` と各 trials にある。
dlopen / リンクまわりの罠は [`code_store_quirks.md`](./code_store_quirks.md)。

---

# 第 I 部 code store から読む

## 1. 概要

- **保存単位**: エントリノード (関数定義のボディ等) のサブツリー丸ごと。1 エントリ 1 つの `.c`。
  共通する部分木は複数ファイルに重複するが `static` なのでリンク問題は無い。
- **エントリの選択・コンパイルの時期**: 言語側が決める。code store は「ハッシュ → コード」の管理と読み込みに専念する。
- **鍵**: 形のハッシュ `Horg` (AOT)。PG では `(Horg, file, line)` から引く `Hopt` (`hopt_index.txt`)。

### 1.1 SD の 3 種類: plain / pool / patch

SD は、ノードごとの値をどう得るかで 3 種類に焼き分ける。種類が決まればロードの仕方も決まる。

| SD | ノードの値の得方 (コンパイル) | ロード | 使う所 |
|---|---|---|---|
| **plain** | 実行のたびにノードを辿って読む (`n->u.X.f`) | **dlopen** (`all.so` の関数を同じ形の全ノードで共有) | ロード時ノード束縛を使わないサンプル (koruby_precise 以外の全部) |
| **pool** | 先頭で `P = n->head.pool` を 1 回読み、`P[k]` で表から引く (`ASTRO_SD_POOL`) | **dlopen** + ノードごとに表を作る | koruby_precise で、ローダの無い環境 (x86-64 以外・wasm) |
| **patch** | 値を即値の再配置として残す (`ASTRO_SD_PATCH`) | **コピー** (`op/SD_<h>.o` をノードごとに写して再配置) | koruby_precise で、ローダのある環境 (x86-64 Linux) の既定 |

- ロードは dlopen とコピーの 2 通り。plain と pool はどちらも dlopen で、違うのは結んだあとに表を作るかだけ (§4.3)。
  patch は値をコードに焼くので共有できず、コピーとしか組まない。
- plain の `.c` は束縛を使わない生成物で、pool / patch とは別物。pool と patch は**同じ `.c`** を `-D` だけ変えて焼き、
  記述子 `SD_<h>_desc` も共通 (§7.3)。どちらもノード `n` は受け取る (呼び出し規約 `(CTX *, NODE *, VALUE *)`、
  node.def の本体が遅い経路で `n` を使う) が、速い経路は `n` を辿らない。
- pool が plain より速いのは、値を読む場所が「散らばったノードを辿る依存ロードの連鎖」から「ノード 1 つぶんの
  密な表」になるため (§7.9: 命令数はほぼ同じで L1d miss −63%)。

### 1.2 ストアの形 = どの種類の SD を持つか

| ストア | 中身 | `all.so` | コード上の名前 |
|---|---|---|---|
| **plain ストア** | plain SD | plain SD 本体 | — |
| **pool ストア** | pool SD | pool SD 本体 + 記述子 | — |
| **patch ストア** (既定) | patch SD | 名前 `SD_<h>_desc` だけ (§3) | loader-only (`ASTRO_CS_LOADER_ONLY`、印 `loader_only`) |
| pool + patch | 両方 | pool SD 本体 + 記述子 | pool ストアを `ASTRO_CS_PATCH=1` で焼く。dlopen で動きつつ一部をコピーで織り込める |

- 名前を引く道 (§4) はどのストアでも同じ。違うのは引いて何が得られるか。
- どれになるか: サンプルが `ASTRO_NODEHEAD_POOL` を定義すると pool / patch 系になる。そのうえでローダが使える
  (`ASTRO_LOADER_SUPPORTED` = pool 系 + Linux + dlopen あり + arch backend あり) なら、焼くとき既定で patch ストアにし、
  印 `loader_only` を置く。読む側はこの印でストアの形を知る。
- dlopen の無いホスト (wasm32-wasip1) は `all.so` の代わりに、SD を本体にリンクして生成した表
  (`astro_cs_static_sd_lookup` / `astro_cs_static_desc_lookup`) で引く。中身は pool ストアと同じ。
  koruby の wasm `--build` は表も引かず、生成した AST 組み立てコードが `SD_<h>` と `SD_<h>_desc` を直接名指しする。

## 2. API

実体は `runtime/astro_code_store.h`。

```c
// 初期化。store_dir/all.so があれば dlopen する。
//   version : ホストバイナリの mtime 等。前回と違えばストアを消す (形式の salt も混ぜる)
void astro_cs_init(const char *store_dir, const char *src_dir, uint64_t version);

// prelude など固定部分の SD を別ストア (preload) に置き、プログラムのストアで引けなかったときに探す
void astro_cs_set_preload(const char *path);
bool astro_cs_preload_has(NODE *n);          // 焼くとき preload にある形を飛ばす

// 形を引いてノードに結ぶ (§4.3)。file != NULL なら PGSD_<Hopt> を先に試す
bool astro_cs_load(NODE *n, const char *file);
bool astro_cs_is_loader_only(void);

// op/SD_<h>.o をノード用に写し、ノードの値で再配置して dispatcher に据える (§5, §7.4)
bool astro_cs_instantiate(NODE *n);

// 焼く側: C を生成 → make → (必要なら) 読み直し
void astro_cs_compile(NODE *entry, const char *file); // file==NULL: SD_<Horg>.c / else PGSD + hopt_index
void astro_cs_build(const char *extra_cflags);        // 生成 Makefile で make -j、all.so を atomic rename
void astro_cs_build_objs(const char *extra_cflags);   // .o だけ (exe ビルド・cross 用)
void astro_cs_reload(void);                           // 世代別の名前で dlopen し直す

// dlopen の無いホスト: SD を本体にリンクし、生成した表で引く
node_dispatcher_func_t astro_cs_static_sd_lookup(const char *sym);
```

## 3. ストアの形 (ファイル)

```
code_store/
  c/SD_<h>.c          生成した C (3 つの形で共通)。PG は c/PGSD_<Hopt>.c
  hopt_index.txt      PG: (Horg, file, line) → Hopt
  Makefile, sdpre.h   astro_cs_build が生成。pch/ に sdpre.h のプリコンパイル済みヘッダ

  plain / pool ストア:
  o/SD_<h>.o          PIC オブジェクト
  all.so              全 o/ をまとめたもの (SD_<h>、pool なら SD_<h>_desc も)
  op/SD_<h>.o         (pool で ASTRO_CS_PATCH=1 のときだけ) ローダ用。pool の上で織り込みを試せる

  patch ストア (コード上は loader-only):
  op/SD_<h>.o         機械語 + .astro_desc 節 (記述子)。-DASTRO_SD_PATCH
  all.so              名前だけ: SD_<h>_desc (値 1 の絶対記号) と astro_cs_names_only
  loader_only         この形で焼いたストアの印
```

- patch ストアの `all.so` は、生成したリンカスクリプト (`SD_<h>_desc = 1;` の並び) と空の `.o` からリンクする
  (`-shared -nostdlib -s -Wl,-z,noseparate-code -Wl,--hash-style=gnu`)。
  - 名前が `SD_<h>` でなく `SD_<h>_desc` なのは、`SD_<h>` があると「関数として結べる」(plain / pool) と読まれるため。
  - `op/` を作ってから `all.so` をリンクするので、名前があれば `.o` もある。
  - 大きさ (prelude の 5,657 名): 324,368 バイト (記述子入りだった頃は 3,322,736)。
- 焼く意図 (`ASTRO_CS_LOADER_ONLY`) と手元のストアの形 (印 `loader_only`) は別の値として扱う。
  pool ストアの `code_store` と patch ストアの `preload_store` が混ざる構成もありうる (§7.6)。

## 4. 名前を引く (3 つの形で共通)

### 4.1 順序

`astro_cs_load` はノードの形の名前を次の順で引く:

1. 名前: `PGSD_<Hopt>` (`file` があり、`hopt_index.txt` に載っていれば) → `SD_<Horg>`。
2. 引く先: 静的な表 (リンクされていれば) → プログラムの `code_store/all.so` → preload の `preload_store/all.so`。

起動時に `astro_cs_init` / `astro_cs_set_preload` が両方の `all.so` を `dlopen(RTLD_LAZY)` しておく。
名前だけの .so は再配置がほぼ無く、温かいときで約 60 µs (大きさによらない)。

### 4.2 GNU hash を直接引く

`dlopen` した `all.so` から名前を引くとき、`dlsym` を呼ばず、リンカが作った `DT_GNU_HASH` (bloom → bucket → chain) を
`dlinfo(RTLD_DI_LINKMAP)` で得た `.dynamic` から直接辿る (`astro_cs_handle_sym` / `astro_cs_gnuhash_find`)。
**どのストアの `all.so` でも同じ**で、plain / pool ストアなら関数の番地が、patch ストアなら値 1 の絶対記号が返る。

- glibc の `dlsym` も同じ表を辿るので形式の追加は無い。局所・hidden 記号は飛ばし、`SHN_ABS` は値をそのまま返す。
- `DT_GNU_HASH` が無い .so と `ASTRO_CS_NO_SYMIDX=1` は `dlsym` に落ちる (検査用)。起動時に表は作らない。
- 1 回あたり (sp4、ns、時計の約 20 ns を含む):

  | | prelude 無い | prelude ある | railsbench 無い | railsbench ある |
  |---|---|---|---|---|
  | `dlsym` | 90 | 60 | 90〜140 | 80〜150 |
  | GNU hash を直接 | 30 | 40 | 30 | 60 |

  「無い」は bloom でほぼ即座に落ちる。

### 4.3 引いたあと (形ごと)

- **plain**: `SD_<h>` が見つかれば dispatcher に据え、`is_specialized` を立てる。
- **pool**: 同じく dispatcher を据え、さらに `SD_<h>_desc` を引いて pool を作り `n->head.pool` に置く (§7.3)。
  記述子が無ければ古いストアとみなして abort する。
- **patch ストア**: `SD_<h>` は無い。`SD_<h>_desc` があれば「焼いてある」として名前を結び `is_specialized` を立てるが、
  dispatcher は**インタプリタのまま**で、pool も作らない。機械語はその body が走るときに読む (§5)。
  名前だけの `all.so` (`astro_cs_names_only`) には記述子のバイト列を探しに行かない。

### 4.4 採らなかったもの

- **起動時に記号表を自前のハッシュ表へ写す**: 引く速さは直接引きと同じ (40〜60 ns) で、写す費用
  (1 記号約 45 ns: prelude 0.3 ms、railsbench 6.4 万記号で 3 ms) だけが残る。
- **ファイルの有無で「焼いてあるか」を決める**: 「無い」が 5 µs (§5.2) と、表で引く 0.01〜0.04 µs より 2 桁遅い。
- **別形式の索引ファイル (bloom filter・trie)**: 1 回引く速さは GNU hash と数 ns〜数十 ns しか違わない。
  GNU hash は bloom を前段に持っている。

## 5. patch SD をコピーして読む

### 5.1 手順

その body が初めて走るとき、一度きりのトランポリンが `astro_cs_instantiate` を呼ぶ:

1. `op/<SD>.o` を読む (プログラムの store → 無ければ preload の store)。
2. `.astro_desc` 節の記述子でノードを辿り、穴の値を作る。
3. `.text` 等を arena に写して再配置し、dispatcher を差し替える (§7.4)。

`.astro_desc` は arena に写さない。読んだ `.o` はすぐ捨てる (同じ形の再利用は 1.1 回/形で、残す得が無い)。
一度も走らない body は何も読まない。初回ディスパッチを選ぶ理由は §7.5。

### 5.2 1 形ずつ読む費用 (sp4、温かいとき、300 形の中央値)

| | µs |
|---|---|
| `op/<SD>.o` を読んで ELF を解析 (記述子込み) | 4.4 |
| 同じ形を 1 本ずつ `.so` にして `dlopen` + `dlsym` | 27 |
| 無い `<SD>.o` を `open` (ENOENT、初めての名前) | 5.0 |
| 同 (2 度目、否定 dentry が効く) | 1.4 |
| 無いパスの `.so` を `dlopen` | 1.9 |

計測の元: `~/ruby/src/trials/2026-12-03-koruby-dlopen-index-cost/`、`.../2026-12-03-koruby-allso-gnuhash/`。

### 5.3 採らなかったもの

- **記述子を `all.so` に入れる** (pool ストアと同じ置き方): 記述子は `.o` を読むときにどうせ手元にあり、`.o` から取っても
  4.4 µs のまま (300/300 形でバイト列一致、記述子の節に再配置 0)。`all.so` が 10 倍になり、焼きも遅い。
- **形ごとの `.so`**: `dlopen` が `.o` の読みの約 6 倍、焼くたびにリンクも要る。
- **`all.so` をさらに縮める候補** (prelude 5,657 名):

  | 手 | バイト |
  |---|---|
  | 記述子入り | 3,322,736 |
  | 名前だけ | 642,512 |
  | `DT_HASH` を落とす (`--hash-style=gnu`) | 605,584 |
  | `.symtab` を strip (`-s`) | 328,464 |
  | ページ境界の詰め物をやめる (`-z noseparate-code`) — **採用** | 324,368 |
  | `_desc` を外す — 見送り (関数名と区別できなくなる) | 295,696 |
  | 名前を C ファイルで生成 — 不採用 (少し大きく、リンクが 2 倍遅い) | — |

### 5.4 残っていること

- 記述子を `.o` へ移し `all.so` を名前だけにしたことで `p 1` の命令数が 191.18M → 189.04M に減った内訳は見ていない。
- 起動 1 回で「焼いてあるか」を何回引き、何回「無い」かは数えていない。
- 大きな store (railsbench) で直接引きの時間の効果 (見積もり約 3 ms) は測っていない。

## 6. 焼く流れと言語側の統合

```
[1 回目]  astro_cs_init → load は miss → 実行
          astro_cs_compile(entry, NULL)   c/SD_<Horg>.c
          astro_cs_build(NULL)            o/ か op/ → all.so
          astro_cs_reload()               新しい世代名で dlopen し直す (dlopen はパス名でキャッシュする)
[2 回目]  astro_cs_init → load は hit
```

| モード | compile | build | load |
|---|---|---|---|
| AOT | 実行後にオフライン | 同左 | 次回起動時 |
| PG | 1 回目の実行後 (Hopt 込み) | 同左 | 2 回目の起動時 (`file` 引数あり) |
| JIT | 実行中に非同期 | バックグラウンド | 完了通知のあと |

- 最小サンプル (calc の REPL、plain) は入力ごとに `compile → build → reload → load` を呼ぶ。
- JIT で焼いたものは JIT server からの Compiled 通知で届くので、`all.so` に「あるか」を聞く必要は無い。
  届いた `.o` は §5.1 と同じ手順で読む。別プロセスが後から焼いたものは起動時の `all.so` に無く、L1 への query で知る。
  idea_jit.md §4 の「ローカルは `<hash>.so`」は、作るときに記述子入りの `.o` に直す (§5.3 の形ごとの `.so`)。

---

# 第 II 部 code store を実現する

## 7. ロード時ノード束縛 (load-time node binding)

### 7.1 問題

SD は木の形 (ハッシュ) ごとに 1 つを共有する。それでサイト固有の値 — メソッド名 ID、行番号、Symbol リテラル、
inline cache のアドレス、子 NODE のアドレス — は SD の中でノードから読むことになる
(`n->u.node_call.mid`、`n->u.node_plus.lhs->u.node_ivar_get.ic` …)。この AST の pointer chase が特化コードに残る
コストの大きな部分である (koruby の optcarrot で ID・行番号・Symbol だけを即値に焼く実験は +10.6%、L1d miss −22%)。

しかし値を焼いてハッシュに含めると、SD が 1 プログラムの intern 順に鍵づけされ、別プログラムと共有できない
(Reusable の原則に反する)。よって **「共有する形はそのまま、値はノードごとに供給する」** 仕組みが要る。

### 7.2 用語

| 語 | 意味 |
|---|---|
| **ロード時ノード束縛** | 技法全体。ノード由来の値をロード時に SD に結びつける |
| **束縛オペランド** (bound operand) | 結びつける値。形の特殊化のあとに残ったオペランド。コード上の名前は **穴** (`HOLE_*`, `astro_hole_*`) |
| **記述子** (`SD_<h>_desc`) | ノードからその値をどう取り出すかのレシピ (データ) |
| **間接束縛** (indirect binding) = **pool SD** | 共有コード + ノードごとの表。SD は `P[k]` で引く。型クラスでいう辞書渡し |
| **パッチ束縛** (patch binding) = **patch SD** + ローダ | ノードごとのコードのコピーに即値で焼く。型クラスでいう単相化 |

パッチ束縛は copy-and-patch (Xu & Kjolstad, OOPSLA 2021) から「穴を外部シンボルで表し、ELF 再配置を頼りに
実値でパッチする」技法だけを借りている。stencil の選択は構造ハッシュが、連結はベイク時の C コンパイラ
(`static inline` な子 SD) が済ませているので、「copy-and-patch の変種」ではなく「その技法を使った」と書く。
コード内部の「穴」はパッチ束縛を連想させる語だが、内部名としてはそのまま残し、説明はロード時ノード束縛で統一する。

### 7.3 生成: 穴と記述子 (両方の束縛で共通)

上流 — `node.def`、生成 `.c`、ハッシュ、記述子、walker — は両方の束縛で同一で、違うのは
`runtime/astro_hole.h` の `#if` 一枚だけ:

```c
#if defined(ASTRO_SD_PATCH)   #define HOLE_U64(k) ((uint64_t)ASTRO_ARCH_HOLE_IMM(k))  /* 即値 (ローダ) */
#elif defined(ASTRO_SD_POOL)  #define HOLE_U64(k) ((uint64_t)P[k])                    /* 表引き (pool) */
```

- **どれを穴にするか**: `Operand#hole?` でサンプルが決める (`lib/astrogen.rb`、koruby は `koruby_gen.rb`)。
  koruby では `@sym` オペランド、`line`、`@ref` の cache アドレス、`void *` の記述子、`const char *` の配列、
  Symbol リテラル (VALUE)、子 `NODE *`。穴はハッシュから除外する (共有を保つ)。これで SD 本体は `n` を
  穴の取得以外で参照しない。
- **穴番号**: SD (部分木) ごとに 0 起点の相対番号。親は inline 子 SD を `P + off` で呼ぶ。同じ形の inline SD が
  1 ファイル内で dedup されても同じテキストで済む。子の穴数は `n->head.nholes`。
- **呼び出し規約**: public SD は `(CTX *, NODE *, VALUE *)` のまま、先頭で `P = n->head.pool` を 1 回読む (pool)。
  inline SD は `ASTRO_POOL_PARAM` を足した 4 引数。lazy 子 (`EVAL_ARG`) は (SD 関数, 子の pool) の対で受ける。
  no_inline 子 (cycle break / `@noinline`) は `astro_sd_indirect` で runtime dispatcher へ橋渡しする。
- **記述子**: SPECIALIZE は木の辿り方をバイトコード `const uint8_t SD_<h>_desc[]` として出し、ランタイムの
  walker 1 本 (`astro_hole_walk`) がそれを任意の同形ノードに対して再生する。SD ごとの専用関数は無い。
  - ops: `EMIT off,size` / `ADDR off` / `DOWN off` / `EMIT_AT off,i` / `DOWN_AT off,i` / `UP` / `END`。
    先頭に穴数 (4B) と DOWN の最大深さ (2B)。オフセットと大きさは生成コードの `offsetof` / `sizeof` で出す。
  - inline 子の記述子は親のバイト列に `DOWN … UP` で挟んで埋め込む。public SD は部分木ぜんぶを 1 本の平坦な
    プログラムとして持ち、記述子どうしの相互参照 (再配置) は無い。
  - 穴の番号は「記述子のストリーム順 = walker の `k` の順」の 1 箇所に閉じる。
- **値の作り手は 1 つ**: pool はその出力を表に実体化して実行のたびに引き、ローダは織り込むときに 1 回読んで
  即値にする。ローダは pool に依存せず、`n->head.pool` が無ければ同じ記述子をスクラッチに展開する
  (`ASTRO_LD_SCRATCH=1` で常にスクラッチを通し、両者の一致をテストする)。
- pool の要素は `unsigned long long` (LP64 で VALUE = long と TBAA が別クラスになり、slot への store が
  `P[k]` の再ロードを強いない。wasm32 でも 64 bit)。
- 記述子の置き場: patch SD は `op/<SD>.o` の `.astro_desc` 節 (ローダが読んだ `.o` から取る)。
  pool SD は `all.so` (`astro_cs_load` が `SD_<h>_desc` を引いて pool を作る)。

### 7.4 パッチ束縛の実装: ローダ (`runtime/astro_loader.c`)

普通のローダはモジュールを 1 回マップするときにシンボル表から再配置を解決する。このローダは**同じオブジェクトを
AST ノードごとに 1 つずつ実体化し、そのノードの実行時状態から再配置を解決する** — 値は記述子が取り出した
intern 済み ID、inline cache のアドレス、子 NODE のポインタで、どれもコンパイル時には存在しない。
**ノードがシンボル表**であり、共有テンプレートの私的コピーにノードの情報を織り込む (node weaving)。

- **`op/` のビルド**: 同じ `c/SD_<h>.c` を `-DASTRO_SD_PATCH` と arch のフラグ (x86-64: `-fpie -fno-jump-tables
  -fno-asynchronous-unwind-tables`) でコンパイルする。
- **穴の表現**: `P` は `extern char _astro_hole_base[]`、穴 k は `P + k` (再配置の addend = 穴番号)。
  普通の C 式だと gcc が `base+k` を addressing の displacement に畳んだり、別の穴から `lea` で導出したりして、
  即値を独立にパッチすると別ノードの値を読むコードになる。そこで各穴を
  `asm("movabsq $%p1, %0" : "=r" : "i"(P + k))` で不透明な即値にする。"i" 制約のため、このモードの inline SD は
  `always_inline`。32 bit に収まる値の store は `movq $imm32, m64` (R_X86_64_32S、範囲外なら読み込み失敗)。
- **再配置の解決**: `_astro_hole_base` への参照は穴の値、未定義シンボルは `dlsym(RTLD_DEFAULT)`。
  ホスト関数の呼び出しは rel32 の直呼びで、届かなければ arena のスタブ (`movabs $t,%r11; jmp *%r11`) を経由する。
  GOT 形の参照は arena 全体で共有する GOT スロットで解く。扱う種類は R_X86_64_64 / 32 / 32S / PC32 / PLT32 /
  GOTPCREL(X)。書き込み可能な節・未対応の再配置・範囲外の addend は false を返す。
- **arena**: memfd の同じページを RW と RX の 2 ビューで持つ (W^X を保ちつつ、チャンクごとの `mprotect` が要らない)。
  RX 側はホストの text から ±2 GB に収まる場所を探して置き (ホストへの呼び出しを rel32 の直呼びにするため。
  `ASTRO_LD_NEAR=0` で探さない)、見つからなければどこでもよい (届かない呼び出しはスタブを通る)。
  再配置は RX ビューの番地で計算して RW ビューへ書く。
  インスタンスは 16B 詰め (object の最大 `sh_addralign` を尊重、`.rodata.cst32` を持つものは 32B)。
  インスタンスは immortal。
- **arch backend**: 命令セットに触る部分は `runtime/loader/arch_<isa>.h` に閉じ込め、契約は `runtime/loader/arch.h`:

  | | 中身 |
  |---|---|
  | コンパイル側 | `ASTRO_ARCH_HOLE_IMM(k)` — 穴 k を他の穴から導出されない即値にする。`ASTRO_ARCH_CFLAGS` |
  | ロード側 | `ASTRO_ARCH_ELF_MACHINE`、`astro_arch_reloc_width/needs_got/apply`、`ASTRO_ARCH_STUB_SIZE` (届かない呼び出しのスタブ)、`astro_arch_sync_icache` |

  `ASTRO_ARCH_SUPPORTED 0` の backend (`arch_none.h`、`arch_aarch64.h`) では `op/` を作らず、
  `astro_cs_instantiate` は常に false、pool ストアで焼く。x86-64 でも `-DASTRO_ARCH_FORCE_NONE` でその状態を再現できる。
  `arch_aarch64.h` は未実装で、必要な調査結果 (MOVZ+MOVK 4 本の `_MOVW_UABS_G*`、BL の ±128MB、
  i-cache が非コヒーレントなので `astro_arch_sync_icache` が必須) をヘッダに書いてある。

### 7.5 束縛の時期: 初回ディスパッチで織り込む

patch ストアでは、焼いてある body の dispatcher にワンショットのトランポリンを置き、最初に到達したときだけ
`astro_cs_instantiate` してトランポリンを外す (koruby `main.c` の `korb_inst_mode`。patch ストアなら既定で `first`、
`KORUBY_INSTANTIATE` で `all` / `second` / `hot[:N]` を選べる)。

| (sp4、optcarrot 180f、5 ラウンド交互、2026-09-07) | fps max / median | 織り込み | 起動 (`-e 'p 1'`) |
|---|---|---|---|
| pool のみ | 208.3 / 208.1 | — | 21.9 ms |
| `all` (全 body) | 232.0 / 231.2 | 1983 body / 14.7 MB | 50.9 ms |
| **`first`** | **234.0 / 233.5** | 492 body / 5.4 MB | 27.0 ms |
| `hot` 0.005 | 223.1 / 222.8 | 29 body / 215 KB | 21.9 ms |

`first` にする理由:

- 1 回でも呼ばれる body は 2027 中 485 で、`all` が織り込む大半は使われない。`first` は常駐 1/3、起動 +5 ms で最速。
- **判断する時点 (ディスパッチ直前) と、安全に差し替えられる唯一の時点が一致する**。閾値を 1 より大きくすると
  (`second` / `hot`)、1 回だけ呼ばれて中でループを回す body を取り逃がし (例: 2000 万回ループで `first` 0.05 s、
  `second` 0.31 s)、実行中のアクティベーションを差し替える手段 (OSR) も無い。body は AST 部分木を評価する 1 個の
  C 関数で、ループの内側は SD に inline 展開されているので、対応づける PC が無い。
- patch ストアでは選ばれなかった body の逃げ場が pool SD でなくインタプリタになる (`hot` で 172.5 fps)。
  `hot` / `second` は pool + patch ストアでのみ意味を持つ。

束縛の時期はスケジューリングの選択で、機構の性質ではない (動的リンカの lazy PLT binding と同じ形)。

### 7.6 守ること

- **dispatcher を書き換えたら、全ての経路で呼び出しキャッシュを無効化する** (`korb_dispatchers_swapped()`)。
  fat inline cache / call cache は `body->head.dispatcher` を複製して持つので、織り込みに失敗した経路でも
  トランポリンを外した以上キャッシュは古い。成功時にしか呼ばないと、失敗する body が毎回トランポリンに再入し
  `op/<SD>.o` を開き直す (2026-09-08 に修正。ループ 32,000 回で 0.20 s → 0.04 s)。
- **`--compiled-only` の保証**: 織り込みに失敗した body には poison dispatcher を据える (`@noinline` body は除外)。
  条件は「戻した dispatcher がインタプリタ既定か」で判断する。patch ストアかの判定 (`astro_cs_is_loader_only`) はプロセス単位なので、
  pool ストアの `code_store` と patch ストアの `preload_store` が混ざる構成で誤判定する。
- `hot` の終了処理で entry 配列を並べ替えると、生きているトランポリンが持つ entry ポインタが別 body を指す。
  元の dispatcher を先に読み、添字の配列を並べ替える。

### 7.7 なぜノードを値の供給源にするのか

記述子はノードを読むプログラムで、そのノードがいつできたかを問わない。実行中に `def` / `eval` / `Class.new` /
`define_method` が作ったノードでも、形が既知ならその場で値の供給源になる。別のメタデータもシリアライズも
コンパイル時の表も要らない。通常の AOT は「ビルド時に存在しなかったコード」を助けられないが、この構造なら
形さえ見たことがあれば助けられる。次の性質はすべてこの裏返しである:

- **ストアが intern 順に依存しない**。シンボルリテラルの VALUE はプロセスごとに違うので焼けないが、値をノードから
  取る限り順序に依存しない。
- **プログラム A で焼いたストアがプログラム B を助ける** (ASTro の R = Reusable)。prelude の preload ストアもこれに乗る。
- **`--build` の exe はパースせずに AST を組み直す**が、同じ記述子がそのまま効く。

部分評価の言葉で言えば **AST ノードが残余環境そのもの**で、ベイク時に形を消費したあと、残った値は元の場所
(ノード) に置いたままでよい。間接束縛では `(dispatcher, pool)` がノードに対するクロージャになる。

縁が出るのは 1 点: パッチ束縛のインスタンスは immortal なので、実行中に生まれ続けるノードに対して無限には作れない。
間接束縛はノードごとに配列を足すだけなので素直に伸びる。

### 7.8 実装箇所と注意

- `lib/astrogen.rb`: `Node.pool_mode?` / `Operand#hole?` / `hole_arg` / `child_call_emitter` / `sd_pool_*`。
- `runtime/astro_hole.h`: `HOLE_*`、`ASTRO_POOL_PARAM`。`runtime/astro_node.c`: `astro_hole_alloc` / `astro_hole_sub` /
  `astro_hole_emit_desc`、`--build` builder 末尾の pool attach。
- `runtime/astro_code_store.c`: `astro_hole_walk`、`astro_cs_pool_attach`、ストア形式の salt (形式を変えたら上げる。
  古いストアはハッシュ一致で再利用されてしまうため)。`runtime/astro_loader.c` + `runtime/loader/`。
- サンプル側: NodeHead に `pool` / `nholes` と `ASTRO_NODEHEAD_POOL` (koruby_precise)。opt-in しないサンプルの生成物は不変。
  `n->head.pool` は libc 確保・immortal で、GC や dump は触らない。
- `line` オペランド: koruby の多くの body は slow path で `n->u.X.line` を読むので、その穴は埋まるが読まれない
  (1 語の無駄、実行コストは無い)。
- ループ内の穴は、ローダでも `movabs` を毎回再マテリアライズする (asm はループ外へ出ない) ので、命令数は pool の
  `P[k]` 再ロードと同じ。効くのは D miss の多い大きな body。織り込みは同形 body の SD 共有 (I キャッシュ共用) を失う。
- SD を `-O3` で焼くと SLP ベクトル化が staged slot への scalar store 2 本を 16B load にまとめ、store-forwarding が
  失敗して 3 倍遅くなる形がある。koruby は SD の CFLAGS に `-fno-tree-slp-vectorize` (`docs/perf.md` §4.10)。

### 7.9 効果 (sp4、optcarrot 180 frames)

| 構成 | fps | 主な変化 |
|---|---|---|
| plain SD (束縛なし、2026-09-06) | 172 | — |
| pool SD (間接束縛) | 206 | L1d miss −63%、命令数 −1.1% |
| patch SD (パッチ束縛、patch ストア、`first`、2026-09-07) | 234 (max) | L1d miss は pool からさらに −55% (`all` で測定) |

pool が即値の実験 (+10.6%) を超えたのは、ic や子 NODE* まで密な表に載り、SD の複製が無いため。
ローダは残りの依存ロードも即値に変える。ベンチ毎の数字・microbench・経緯は
`sample/koruby_precise/docs/copy_and_patch.md` と `~/ruby/src/trials/2026-09-06-koruby-precise-perf/`。
