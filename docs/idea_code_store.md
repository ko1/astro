# ASTro Code Store

特化コード (SD) を保存し、次の実行で読み込んで使うためのランタイムライブラリ。
`runtime/astro_code_store.{h,c}`・`runtime/astro_loader.c`・`runtime/astro_hole.h` として提供。
「ハッシュでコードを一意に特定する」という核心アイデア ([idea.md](./idea.md) §2.4–2.5) の実装基盤で、
AOT / PG / JIT ([idea_jit.md](./idea_jit.md)) はすべてこの上に乗る。

- **第 1 章 言語が使う API** — 言語の実装者が読むところ。何を呼び、何を決め、何を守るか。
- **第 2 章 実装** — code store の中身。SD の種類 (plain / pool / patch)、ストアの形、名前の引き方、
  ロード時ノード束縛、ローダ、費用と設計判断。

経緯・過去の計測は `sample/koruby/docs/copy_and_patch.md` と各 trials にある。
dlopen / リンクまわりの罠は [`code_store_quirks.md`](./code_store_quirks.md)。

---

# 第 1 章 言語が使う API

## 1.1 code store がやること・言語が決めること

- **code store の仕事**: 形のハッシュ → 特化コード (SD) の保存と読み込み。ノードに SD を結ぶところまで。
- **言語が決めること**:
  - 何をエントリにするか (メソッド本体、トップレベル、REPL の 1 入力…)。保存単位はエントリのサブツリー丸ごと。
  - いつ焼くか (実行後にオフライン / 1 回目の実行後 / 実行中に非同期)。
  - いつ結び、いつ織り込むか (§1.4)。
- **鍵**: 形のハッシュ `Horg` (AOT)。PG では `(Horg, file, line)` から引く `Hopt`。どちらも code store が管理する。

## 1.2 API

実体は `runtime/astro_code_store.h`。

```c
// 初期化。store_dir/all.so があれば dlopen する。
//   src_dir : node.h / node_eval.c の場所 (生成 .c が #include する)
//   version : ホストバイナリの mtime 等。前回と違えばストアを消す。0 なら検査しない
void astro_cs_init(const char *store_dir, const char *src_dir, uint64_t version);

// prelude など固定部分の SD を別ストア (preload) に置き、プログラムのストアで引けなかったときに探す
void astro_cs_set_preload(const char *path);
bool astro_cs_preload_has(NODE *n);          // 焼くとき: preload にある形は焼かなくてよい

// 結ぶ: ノードの形を引き、あれば結んで true。file != NULL なら PG (PGSD_<Hopt>) を先に試す
bool astro_cs_load(NODE *n, const char *file);

// 織り込む: 結んだノードを、そのノード専用の機械語にして dispatcher に据える。できなければ false
bool astro_cs_instantiate(NODE *n);
bool astro_cs_is_loader_only(void);          // true なら織り込まないと SD で走らない (§1.4)
void astro_cs_instantiate_stats(uint32_t *n, uint32_t *failed, size_t *bytes);

// 焼く: C を生成 → make → 読み直し
void astro_cs_compile(NODE *entry, const char *file); // file==NULL: AOT / else PG (Hopt と索引)
void astro_cs_build(const char *extra_cflags);        // ストアの Makefile で make -j、all.so を atomic rename
void astro_cs_build_objs(const char *extra_cflags);   // .o だけ (exe ビルド・cross 用)
void astro_cs_reload(void);                           // 焼いた all.so を dlopen し直す

// dlopen の無いホスト (wasm32-wasip1): SD を本体にリンクし、生成した表で引く (weak な既定は「表なし」)
node_dispatcher_func_t astro_cs_static_sd_lookup(const char *sym);
uint32_t               astro_cs_static_sd_count(void);

// 診断・exe ビルド
void astro_cs_disasm(NODE *n);
extern bool astro_cs_log_compiles;           // compile した SD を記録 (--generate-executable 用)
```

## 1.3 使い方の流れ

```
[1 回目]  astro_cs_init → ノードを作るたび astro_cs_load (miss) → 実行
          astro_cs_compile(entry, NULL) → astro_cs_build(NULL) → astro_cs_reload()
[2 回目]  astro_cs_init → ノードを作るたび astro_cs_load (hit) → (必要なら初回実行時に astro_cs_instantiate)
```

| モード | compile | build | load |
|---|---|---|---|
| AOT | 実行後にオフライン | 同左 | 次回起動時 |
| PG | 1 回目の実行後 (`file` を渡して Hopt 込み) | 同左 | 2 回目の起動時 (`file` を渡す) |
| JIT | 実行中に非同期 | バックグラウンド | 完了通知のあと |

- **最小の例 (calc の REPL)**: 入力ごとに `compile → build → reload → load`。
- **koruby**: prelude を `preload_store` に焼いておき (`astro_cs_set_preload`)、プログラムのストアと 2 段で引く。
  焼くときは `astro_cs_preload_has` で prelude の形を飛ばす。`astro_cs_is_loader_only()` なら、焼いてある body の
  dispatcher に一度きりのトランポリンを置き、初めてディスパッチされたときに `astro_cs_instantiate` する (§1.4)。
- **JIT** ([idea_jit.md](./idea_jit.md)): JIT で焼いたものは JIT server からの Compiled 通知で届くので、
  起動時の `all.so` に「あるか」を聞く必要は無い。別プロセスが後から焼いたものは L1 への query で知る。

## 1.4 言語側の約束

今は koruby だけが使っている部分で、他の言語も同じことを守る。こなれてきたら改める。

- **ノード値の束縛を使うなら opt-in する**: NodeHead に `pool` / `nholes` を持ち `ASTRO_NODEHEAD_POOL` を定義する。
  どのオペランドをノードごとの値にするかを `Operand#hole?` で宣言する (§2.4.3)。opt-in しない言語は何も変わらない。
- **`astro_cs_is_loader_only()` なら、走らせる前に織り込む**: そのストアの SD は `astro_cs_load` では dispatcher にならない
  (§2.3.3)。いつ `astro_cs_instantiate` を呼ぶかは言語が決めるが、**初回ディスパッチで織り込む**のが推奨 (理由は §2.7)。
  `astro_cs_instantiate` が false を返した body はインタプリタのまま走る。
- **dispatcher を書き換えたら、全ての経路で、それを複製して持つキャッシュを無効化する**。inline cache / call cache が
  `body->head.dispatcher` を写して持つ言語では、ノードの dispatcher を書き換えただけでは古いままになる。
  織り込みに**失敗した**経路でもトランポリンは外れているので無効化が要る。成功時にしか無効化しないと、失敗する body が
  毎回トランポリンに再入して `.o` を開き直す (koruby で 2026-09-08 に修正: ループ 32,000 回で 0.20 s → 0.04 s。
  `korb_dispatchers_swapped()`)。
- **「全部コンパイル済みで走った」を保証するモード (koruby の `--compiled-only`)** を持つなら、織り込みに失敗した
  body には poison dispatcher を据える。判断は「戻した dispatcher がインタプリタ既定か」で行い、
  `astro_cs_is_loader_only()` (プロセス単位) では行わない — プログラムのストアと preload ストアで形が違う構成がある。

## 1.5 設定と環境変数

| 変数 | 効くとき | 意味 |
|---|---|---|
| `ASTRO_CS_STORE_DIR` | 全部 | ストアの場所を差し替える (書けない場所にバイナリがあるとき・wasm) |
| `ASTRO_CS_SRC_DIR` | 焼く | 生成 `.c` が `#include` する場所 |
| `ASTRO_EXTRA_CFLAGS` / `ASTRO_EXTRA_LDFLAGS`、`CC` / `CFLAGS` | 焼く | ストアの Makefile に足す・差し替える |
| `ASTRO_CS_JOBS=<n>` | 焼く | ストアの `make` の並列度 (既定は `2 * nproc`。共有機で下げる) |
| `ASTRO_CS_LOADER_ONLY=0` | 焼く | ローダがあっても patch ストアにせず pool ストアで焼く (§2.2) |
| `ASTRO_CS_PATCH=1` | 焼く | pool ストアに patch SD (`op/`) も一緒に焼く |
| `ASTRO_CS_NO_SYMIDX=1` | 読む | 名前を GNU hash で直接引かず `dlsym` を使う (検査用) |
| `ASTRO_LD_NEAR=0` | 読む | 織り込み先をホストの近くに探さない (スタブ経路の検査用) |
| `ASTRO_LD_SCRATCH=1` | 読む | 織り込みの値を常に記述子から作る (検査用) |
| `ASTRO_CS_TRACE` / `ASTRO_LD_TRACE` / `ASTRO_LD_PERFMAP` | 読む | 追跡出力 / perf の JIT map に織り込んだコードの名前を出す |

---

# 第 2 章 実装

## 2.1 SD の 3 種類: plain / pool / patch

SD は、ノードごとの値をどう得るかで 3 種類に焼き分ける。種類が決まればロードの仕方 (dlopen かコピーか) も決まる。

| SD | ノードの値の得方 (コンパイル) | ロード | 使う所 |
|---|---|---|---|
| **plain** | 実行のたびにノードを辿って読む (`n->u.X.f`) | **dlopen** (`all.so` の関数を同じ形の全ノードで共有) | 束縛に opt-in しない言語 (koruby 以外の全部) |
| **pool** | 先頭で `P = n->head.pool` を 1 回読み、`P[k]` で表から引く (`ASTRO_SD_POOL`) | **dlopen** + ノードごとに表を作る | opt-in した言語で、ローダの無い環境 (x86-64 以外・wasm) |
| **patch** | 値を即値の再配置として残す (`ASTRO_SD_PATCH`) | **コピー** (`op/SD_<h>.o` をノードごとに写して再配置) | opt-in した言語で、ローダのある環境 (x86-64 Linux) の既定 |

- plain と pool はどちらも dlopen で、違うのは結んだあとに表を作るかだけ (§2.3.3)。patch は値をコードに焼くので
  共有できず、コピーとしか組まない。
- plain の `.c` は束縛を使わない生成物。pool と patch は**同じ `.c`** を `-D` だけ変えて焼き、記述子も共通 (§2.4)。
- どれも呼び出し規約は `(CTX *, NODE *, VALUE *)`。呼ぶ側 (インタプリタ・ic 経由の呼び出し・`astro_sd_indirect`) は
  相手がインタプリタか SD か知らないので `n` を渡す。pool は `n` から `P` を読み、patch は (ほぼ) `n` を使わない (§2.6)。

## 2.2 ストアの形

### 2.2.1 ストア = どの種類の SD を持つか

| ストア | 中身 | `all.so` | コード上の名前 |
|---|---|---|---|
| **plain ストア** | plain SD | plain SD 本体 | — |
| **pool ストア** | pool SD | pool SD 本体 + 記述子 `SD_<h>_desc` | — |
| **patch ストア** (opt-in 言語の既定) | patch SD | 名前 `SD_<h>_desc` だけ (§2.2.3) | loader-only (`ASTRO_CS_LOADER_ONLY`、印 `loader_only`) |
| pool + patch | 両方 | pool SD 本体 + 記述子 | pool ストアを `ASTRO_CS_PATCH=1` で焼いたもの。dlopen で動きつつ一部をコピーで織り込める |

- どれになるか: `ASTRO_NODEHEAD_POOL` を定義すると pool / patch 系。そのうえでローダが使える
  (`ASTRO_LOADER_SUPPORTED` = pool 系 + Linux + dlopen あり + arch backend あり) なら、焼くとき既定で patch ストアにし、
  印 `loader_only` を置く。読む側はこの印でストアの形を知る (焼く意図と手元のストアの形は別の値)。
- dlopen の無いホスト (wasm32-wasip1) は `all.so` の代わりに、SD を本体にリンクして生成した表
  (`astro_cs_static_sd_lookup` / `astro_cs_static_desc_lookup`) で引く。中身は pool ストアと同じ。
  koruby の wasm `--build` は表も引かず、生成した AST 組み立てコードが `SD_<h>` と `SD_<h>_desc` を直接名指しする。

### 2.2.2 ファイル

```
code_store/
  c/SD_<h>.c          生成した C。PG は c/PGSD_<Hopt>.c
  hopt_index.txt      PG: (Horg, file, line) → Hopt
  Makefile, sdpre.h   astro_cs_build が生成。pch/ に sdpre.h のプリコンパイル済みヘッダ

  plain / pool ストア:
  o/SD_<h>.o          PIC オブジェクト
  all.so              全 o/ をまとめたもの (SD_<h>、pool なら SD_<h>_desc も)
  op/SD_<h>.o         (ASTRO_CS_PATCH=1 のときだけ) patch SD

  patch ストア:
  op/SD_<h>.o         patch SD: 機械語 + .astro_desc 節 (記述子)
  all.so              名前だけ: SD_<h>_desc (値 1 の絶対記号) と astro_cs_names_only
  loader_only         この形で焼いたストアの印
```

- `all.so` は一時ファイルにリンクして rename する (dlopen は inode でハンドルを持つので、新しい inode なら次の
  dlopen が新しい中身を見る。途中の状態は誰にも見えない)。`astro_cs_reload` は世代別の名前で dlopen し直す。
- ストアの版: `astro_cs_init` の `version` に形式の salt を混ぜる。違えば `c/` `o/` `op/` `pch/` `loader_only` まで消す。
  **形式を変えたら salt を上げる** (古いストアはハッシュ一致で再利用されてしまう)。

### 2.2.3 patch ストアの名前だけの `all.so`

- 生成したリンカスクリプト (`SD_<h>_desc = 1;` の並び) と空の `.o` からリンクする
  (`-shared -nostdlib -s -Wl,-z,noseparate-code -Wl,--hash-style=gnu`)。`op/` を作ってからリンクするので、名前があれば `.o` もある。
- 名前が `SD_<h>` でなく `SD_<h>_desc` なのは、`SD_<h>` があると「関数として結べる」(plain / pool) と読まれるため。
- 大きさ (prelude の 5,657 名): 324,368 バイト。縮め方の比較:

  | 手 | バイト |
  |---|---|
  | 記述子入り (pool ストアと同じ置き方) | 3,322,736 |
  | 名前だけ | 642,512 |
  | `DT_HASH` を落とす (`--hash-style=gnu`) | 605,584 |
  | `.symtab` を strip (`-s`) | 328,464 |
  | ページ境界の詰め物をやめる (`-z noseparate-code`) — **採用** | 324,368 |
  | `_desc` を外す — 見送り (関数名と区別できなくなる) | 295,696 |
  | 名前を C ファイルで生成 — 不採用 (少し大きく、リンクが 2 倍遅い) | — |

## 2.3 名前を引く (どのストアでも共通)

### 2.3.1 順序

1. 名前: `PGSD_<Hopt>` (`file` があり、`hopt_index.txt` に載っていれば) → `SD_<Horg>`。
2. 引く先: 静的な表 (リンクされていれば) → プログラムの `all.so` → preload の `all.so`。

`astro_cs_init` / `astro_cs_set_preload` が両方の `all.so` を `dlopen(RTLD_LAZY)` しておく。
名前だけの .so は再配置がほぼ無く、温かいときで約 60 µs (大きさによらない)。

### 2.3.2 GNU hash を直接引く

`dlsym` を呼ばず、リンカが作った `DT_GNU_HASH` (bloom → bucket → chain) を `dlinfo(RTLD_DI_LINKMAP)` で得た
`.dynamic` から直接辿る (`astro_cs_handle_sym` / `astro_cs_gnuhash_find`)。どのストアの `all.so` でも同じで、
plain / pool ストアなら関数の番地が、patch ストアなら値 1 の絶対記号が返る。

- glibc の `dlsym` も同じ表を辿るので形式の追加は無い。局所・hidden 記号は飛ばし、`SHN_ABS` は値をそのまま返す。
- `DT_GNU_HASH` が無い .so と `ASTRO_CS_NO_SYMIDX=1` は `dlsym` に落ちる。起動時に表は作らない。
- 1 回あたり (sp4、ns、時計の約 20 ns を含む):

  | | prelude 無い | prelude ある | railsbench 無い | railsbench ある |
  |---|---|---|---|---|
  | `dlsym` | 90 | 60 | 90〜140 | 80〜150 |
  | GNU hash を直接 | 30 | 40 | 30 | 60 |

  「無い」は bloom でほぼ即座に落ちる。

### 2.3.3 引いたあと

- **plain**: `SD_<h>` を dispatcher に据え、`is_specialized` を立てる。
- **pool**: 同じく dispatcher を据え、`SD_<h>_desc` を引いて表を作り `n->head.pool` に置く (§2.5)。
  記述子が無ければ古いストアとみなして abort する。
- **patch ストア**: `SD_<h>` は無い。`SD_<h>_desc` があれば「焼いてある」として名前を結び `is_specialized` を立てるが、
  dispatcher は**インタプリタのまま**で、表も作らない。機械語は言語が `astro_cs_instantiate` を呼んだときに読む (§2.6)。
  名前だけの `all.so` (`astro_cs_names_only`) には記述子のバイト列を探しに行かない。

### 2.3.4 採らなかったもの

- **起動時に記号表を自前のハッシュ表へ写す**: 引く速さは直接引きと同じ (40〜60 ns) で、写す費用
  (1 記号約 45 ns: prelude 0.3 ms、railsbench 6.4 万記号で 3 ms) だけが残る。
- **ファイルの有無で「焼いてあるか」を決める**: 「無い」が 5 µs (§2.6.4) と、表で引く 0.01〜0.04 µs より 2 桁遅い。
- **別形式の索引ファイル (bloom filter・trie)**: 1 回引く速さは GNU hash と数 ns〜数十 ns しか違わない。
  GNU hash は bloom を前段に持っている。

## 2.4 ロード時ノード束縛 (pool と patch の共通部分)

### 2.4.1 問題

SD は木の形 (ハッシュ) ごとに 1 つを共有する。それでサイト固有の値 — メソッド名 ID、行番号、Symbol リテラル、
inline cache のアドレス、子 NODE のアドレス — は SD の中でノードから読むことになる
(`n->u.node_call.mid`、`n->u.node_plus.lhs->u.node_ivar_get.ic` …)。この AST の pointer chase が特化コードに残る
コストの大きな部分である (koruby の optcarrot で ID・行番号・Symbol だけを即値に焼く実験は +10.6%、L1d miss −22%)。

しかし値を焼いてハッシュに含めると、SD が 1 プログラムの intern 順に鍵づけされ、別プログラムと共有できない
(Reusable の原則に反する)。よって **「共有する形はそのまま、値はノードごとに供給する」** 仕組みが要る。

### 2.4.2 用語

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

### 2.4.3 生成: 穴と記述子

上流 — `node.def`、生成 `.c`、ハッシュ、記述子、walker — は pool と patch で同一で、違うのは
`runtime/astro_hole.h` の `#if` 一枚だけ:

```c
#if defined(ASTRO_SD_PATCH)   #define HOLE_U64(k) ((uint64_t)ASTRO_ARCH_HOLE_IMM(k))  /* 即値 (patch) */
#elif defined(ASTRO_SD_POOL)  #define HOLE_U64(k) ((uint64_t)P[k])                    /* 表引き (pool) */
```

- **どれを穴にするか**: `Operand#hole?` で言語が決める (`lib/astrogen.rb`、koruby は `koruby_gen.rb`)。
  koruby では `@sym` オペランド、`line`、`@ref` の cache アドレス、`void *` の記述子、`const char *` の配列、
  Symbol リテラル (VALUE)、子 `NODE *`。穴はハッシュから除外する (共有を保つ)。
- **穴番号**: SD (部分木) ごとに 0 起点の相対番号。親は inline 子 SD を `P + off` で呼ぶ。同じ形の inline SD が
  1 ファイル内で dedup されても同じテキストで済む。子の穴数は `n->head.nholes`。
- **呼び出し規約**: public SD は `(CTX *, NODE *, VALUE *)`、先頭で `ASTRO_POOL_ROOT` が `P` を用意する。
  inline SD は `ASTRO_POOL_PARAM` を足した 4 引数。子の NODE* は穴から取る。lazy 子 (`EVAL_ARG`) は
  (SD 関数, 子の `P`) の対で受ける。no_inline 子 (cycle break / `@noinline`) は `astro_sd_indirect` で
  子の dispatcher へ橋渡しする。
- **記述子**: SPECIALIZE は木の辿り方をバイトコード `const uint8_t SD_<h>_desc[]` として出し、ランタイムの
  walker 1 本 (`astro_hole_walk`) がそれを任意の同形ノードに対して再生する。SD ごとの専用関数は無い。
  - ops: `EMIT off,size` / `ADDR off` / `DOWN off` / `EMIT_AT off,i` / `DOWN_AT off,i` / `UP` / `END`。
    先頭に穴数 (4B) と DOWN の最大深さ (2B)。オフセットと大きさは生成コードの `offsetof` / `sizeof` で出す。
  - inline 子の記述子は親のバイト列に `DOWN … UP` で挟んで埋め込む。public SD は部分木ぜんぶを 1 本の平坦な
    プログラムとして持ち、記述子どうしの相互参照 (再配置) は無い。
  - 穴の番号は「記述子のストリーム順 = walker の `k` の順」の 1 箇所に閉じる。
- **値の作り手は 1 つ**: pool はその出力を表に実体化して実行のたびに引き、patch は織り込むときに 1 回読んで即値にする。
  ローダは表に依存せず、`n->head.pool` が無ければ同じ記述子をスクラッチに展開する
  (`ASTRO_LD_SCRATCH=1` で常にスクラッチを通し、両者の一致をテストする)。
- **記述子の置き場**: pool SD は `all.so` (`SD_<h>_desc`)、patch SD は `op/<SD>.o` の `.astro_desc` 節。

### 2.4.4 記述子の仕様

記述子 `SD_<h>_desc` は「ノードから穴の値を順に取り出すプログラム」のバイト列である。
書き手は `runtime/astro_node.c` (`astro_hole_alloc` / `astro_hole_sub` / `astro_hole_flush_descs`)、
読み手は `runtime/astro_code_store.c` の `astro_hole_walk` 1 本。

**形式** (多バイトの数はリトルエンディアン):

```
header:  nholes : u32      穴の数 (= EMIT / ADDR / EMIT_AT の数)
         depth  : u16      DOWN / DOWN_AT の最大の入れ子 (walker のノードスタックの大きさ)
ops:     op : u8, 引数 …   (下表)、END で終わる
```

| op | 値 | 引数 | 動作 (`n` = 今いるノード、`k` = 次の穴番号) |
|---|---|---|---|
| `END` | 0 | — | 終わり |
| `EMIT` | 1 | `off:u16, size:u8` | `P[k++] = *(uintN *)((char *)n + off)`。size は 1 / 2 / 4 / 8 (それ以外は 8 として読む)、ゼロ拡張 |
| `ADDR` | 2 | `off:u16` | `P[k++] = (char *)n + off` — フィールドのアドレス (`&n->u.X.ic` など) |
| `DOWN` | 3 | `off:u16` | `n` を積み、`n = *(NODE **)((char *)n + off)` — 子ノードへ降りる |
| `DOWN_AT` | 4 | `off:u16, i:u16` | `n` を積み、`n = (*(NODE ***)((char *)n + off))[i]` — `@eval_all` の i 番目へ |
| `UP` | 5 | — | `n` を積んだものに戻す |
| `EMIT_AT` | 6 | `off:u16, i:u16` | `P[k++] = (*(void ***)((char *)n + off))[i]` — `@eval_all` の i 番目の値 |

- **穴の番号は出てきた順**: `k` は 0 から、EMIT / ADDR / EMIT_AT のたびに 1 増える。SD 側の `HOLE_*(k)` はこの順で
  番号を振るので、番号の真実は記述子のストリーム順の 1 箇所にある。
- **オフセットはコンパイラが決める**: 生成 `.c` には数値でなく `ASTRO_OFF_B(path, 0/1)`・`ASTRO_SZ(path)`
  (`offsetof` / `sizeof` の式、`runtime/astro_hole.h`) で書く。焼く先のコンパイラのレイアウトになるので cross ビルド
  (wasm32 の 4 バイトポインタ) でも正しい。代わりに **`struct Node` 内のオフセットは 64 KiB 未満**、`@eval_all` の
  添字は 65,536 未満という制約がある。
- **inline 子は埋め込む**: 親は inline 子 SD の記述子を `DOWN … UP` (または `DOWN_AT … UP`) で挟んでそのまま展開する
  (生成中は `SPLICE` 参照で持ち、書き出すときに展開する。`SPLICE` = 0xff はファイルには現れない)。public SD の記述子は
  部分木全体の平坦な 1 本で、他の記述子を参照しない。子の穴は親の通し番号の中に連続して入る (子 SD は `P + off` を受け取る)。
- **検査**: 書き手は書いた穴の数とヘッダの `nholes` が違えば焼きを止める (abort)。walker はヘッダを超える穴・深さ・
  未知の op で abort する (壊れたストア)。`P == NULL` で呼ぶと `nholes` だけを返す (表の大きさを決めるため)。
- **置き場**: pool ストアは `all.so` のデータ記号 `SD_<h>_desc`。patch SD は `op/<SD>.o` の `.astro_desc` 節
  (`ASTRO_SD_DESC_ATTR`)。ローダは読んだ `.o` から取り、インスタンスには写さない。

**例** (koruby の preload ストアから、`@x[…]` の形 = 受け手が ivar で添字は穴の無い子、`SD_555bd2a9cb91ca38_desc`):

```
5,0,0,0, 1,0                      nholes = 5, depth = 1
EMIT    u.node_aref.recv          P[0] = 受け手の子 NODE*
DOWN    u.node_aref.recv          受け手 (node_ivar_get) へ降りる
  EMIT  u.node_ivar_get.name      P[1] = ivar の名前 (ID)
  ADDR  u.node_ivar_get.ic        P[2] = &ivar の inline cache
UP
EMIT    u.node_aref.idx           P[3] = 添字の子 NODE*
DOWN    u.node_aref.idx           添字 (穴の無い子) へ降りて
UP                                すぐ戻る
ADDR    u.node_aref.ic            P[4] = &[] の inline cache
END
```

### 2.4.5 なぜノードを値の供給源にするのか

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

縁が出るのは 1 点: patch SD のインスタンスは immortal なので、実行中に生まれ続けるノードに対して無限には作れない。
pool はノードごとに配列を足すだけなので素直に伸びる。

### 2.4.6 等値穴: 同じ値の穴を C コンパイラに 1 つの値として見せる (2026-12-11)

**問題**: 穴は「実行ごとに違う値」なので、C コンパイラにとって穴はそれぞれ別の未知数である。2 つの穴がいつも同じ値を持つ
(例: 1 つの本体の中の 2 つの ivar の inline cache が同じ shape を指す) ことを、コンパイラは知りようがない。
そのため `if (o->shape == 穴 a) … if (o->shape == 穴 b) …` の 2 つ目の比較を消せない。

**仕組み**: 言語が「等値に意味がある」と決めた穴 (等値穴) について、

- **ハッシュ**は値そのものでなく、**その値が、ハッシュをたどり始めた根から数えて何番目に現れた値か** (順位) を混ぜる
  (`astro_hole_eq_ord(value)`、`runtime/astro_node.c`)。番号づけは一番外の `HASH()` 1 回ごとに 0 から始まる。
  値は実行ごとに違ってよく、鍵に入るのは「どの穴どうしが同じ値か」という関係だけである。同じ構造でも関係が違えば別の SD になる。
- **SD の文**は `HOLE_EQ_U32(k, c)` (k = その穴の番号、c = 順位) と書く。patch SD では、同じ順位の穴はすべて
  「公開 SD の表の中で、その順位の最初の穴」(番号 `ASTRO_HOLE_EQ_<c>`) を読む。pool SD では自分の穴 `P[k]` を読む
  (inline SD は根の表を持たないので。正しさは同じで、最適化だけが無い)。
- **patch SD での読み方 (x86-64)**: 穴ごとのシンボル `_astro_hole_eq_<番号>` の番地の下位 32 ビット
  (`(uint32_t)(uintptr_t)_astro_hole_eq_4`、`ASTRO_ARCH_HOLE_SYM32`)。普通の C の式なので、C コンパイラは何回読んでも
  同じリンク時定数として扱い、`o->shape == 穴` の 2 回目を「さっきと同じ比較」として消す。
  普通の穴の asm (`movl $imm`) ではこれが起きない: asm の結果は、同じ文でも読むたびに別の未知数になる (最初の実装は
  同じ即値を asm で読む形で、機械語の上では 1 つのレジスタにまとまったが、比較は消えなかった)。
  シンボルを穴ごとに分けるのは、1 つの配列の `base + k` だと gcc が別の穴から `lea` で導出するため (§2.6.1)。
  `-fpie` なので番地は `lea sym(%rip), %reg` (R_X86_64_PC32) で作られる。ローダは「結果の下位 32 ビットが穴の値になる」
  ように変位を書く (`astro_arch_reloc_apply_low32`、2^32 を法にいつでも書ける)。上位 32 ビットは値でないが、
  C の式が 32 ビットに切っているのでコンパイラは使わない。対応する形 (PC32・64) 以外の再配置が来たら織り込み失敗で、
  その実体は pool SD で走る。この読み方の無い backend では従来の即値を読む (正しさは同じ)。
- **`ASTRO_HOLE_EQ_<c>`** は SD のファイルごとの `#define` で、SD の文の前に置く。穴の番号は記述子のストリーム順で決まり、
  文を全部作った後でないと分からないので、`astro_cs_compile` は文をいったんメモリに書いてから、定義・文の順にファイルへ書く。
- **表・記述子・walker は変わらない**。等値穴も今までどおり自分の枠を表に持ち (記述子のバイト列は普通の `EMIT`)、
  patch SD の文が読む先だけが変わる。順位は生成中の記述子 (`struct astro_hole_op` の `eq`) にだけ持つ。
  ローダには `_astro_hole_eq_<番号>` への再配置の扱いが足される。

**名前と番号づけの範囲**: `astro_cs_compile` は入口のハッシュを計算してから生成が終わるまで、1 つの番号づけを保つ
(`astro_hole_eq_begin` / `_end`)。中に展開する子の SD の名前 (`SD_<h>`) と文の `c` はその番号づけで決まるので、
同じファイルの中で「同じ名前なら同じ文」が保たれる。子を根としてハッシュを取れば (その子が別の公開 SD の入口でもある場合)
番号づけは子から始まり、公開 SD としての名前になる。ロードする側は `HASH(入口)` を取るだけで、焼いたときと同じ番号づけになる。

**安全である理由**: 同じ順位 ⇔ ハッシュを取った時点で同じ値、である。SD を結ぶのはそのハッシュで引いた直後で、
穴の値は同じノードの欄から埋まる。したがって **等値穴にする欄は、ハッシュを取ってから SD を結ぶまで (正確には、
SD が生きている間) 書き換えてはいけない**。koruby の等値穴は P から埋めた inline cache の shape id で、埋めた後は
書かれない (profile_spec §13.3)。

**決まりごと**:

- ハッシュの関数と specializer は、等値穴について同じ値で `astro_hole_eq_ord` を呼ぶ。specializer が呼ぶ時点では
  入口のハッシュがその値を番号づけ済みである (ハッシュは等値穴のある欄を必ず通るので)。
- 等値穴の順位を混ぜたハッシュは「どの根からたどったか」で変わるので、ハッシュのメモ (`astro_hash_memo_begin`) には
  載せない (`HASH()` が `astro_hole_eq_ord` の呼び出しを数えて判定する)。
- 今は 32 ビットの穴 (`HOLE_EQ_U32`) だけ。値の比較は 64 ビットでするので、幅の違う等値穴を足すときは幅ごとに番号を分ける。
- 言語側の口: koruby は `COMPILED_CONST` の写し (`koruby_gen.rb` の `COMPILED_TYPES`) の shape id の穴を
  `astro_hole_alloc_eq` で確保し、型のハッシュ (`korb_ivg_hash` / `korb_ivc_hash`) で順位を混ぜる。

**効果の確かめ方と結果**: `~/ruby/src/trials/2026-12-11-koruby-ivar-cse/README.md`。

### 2.4.7 関数の穴: 穴の値を直接呼ぶ (2026-12-12)

**問題**: 穴の値が関数の番地のとき、普通の穴 (`HOLE_PTR(k)`) を呼ぶと `mov $imm, %reg; call *%reg` という間接呼び出しになる。
行き先は実体ごとに 1 つに決まっているのに、分岐予測器は間接分岐として扱う。

**仕組み**: 等値穴 (§2.4.6) と同じく「穴ごとのシンボル」を使う。SD の文は `HOLE_EQ_FN(k, c)` と書き、patch SD では
外部関数 `_astro_hole_fn_<番号>` の番地になる (`ASTRO_ARCH_HOLE_FN`、x86-64)。C コンパイラにとっては普通の外部関数なので、
呼び出しは `call rel32` (R_X86_64_PLT32) になる。ローダはこのシンボルの値を「実体の表の、その番号の穴の値」として
他のシンボルと同じ道で解決する (rel32 が届かなければ既存の stub、値が 0 なら織り込み失敗)。この形の無い backend と
pool SD は、穴の値を読んで間接に呼ぶ (正しさは同じ)。

- 番号 `<番号>` は等値穴と同じ `ASTRO_HOLE_EQ_<c>` (公開 SD の表の中の位置)。順位 `c` は値でなく
  **その関数を持つノードの欄の番地**で取る (`astro_hole_fn_ord`)。値で取ると「どの地点どうしが同じ関数か」が
  ハッシュに入り、関数が実行ごとに違う束縛になりうるとき (名前から引く。引けなければ別の番地) に同じ構造が
  別の SD になってしまうため。欄の番地は地点ごとに違うので、順位は「入口から数えて何番目の関数の穴か」になり、
  構造だけで決まる。
- 表・記述子は変わらない (8 バイトの `EMIT`)。穴にする欄を、ハッシュを取ってから SD が生きている間書き換えては
  いけないのは等値穴と同じ。
- 言語側の口: koruby は `COMPILED_CONST struct korb_inlcache *` の写しの `cfn` (`COMPILED_TYPES` の `fn_holes`、
  profile_spec §14)。

## 2.5 pool SD (間接束縛)

- **`P` の出どころ**: public SD の先頭で `P = n->head.pool` (`ASTRO_POOL_ROOT`)。inline 子には `P + off` を渡す。
- **表を作る**: `astro_cs_load` が `SD_<h>_desc` を引き、`astro_cs_pool_attach` が walker で穴の数を数えて `malloc` し、
  もう一度辿って値を詰め、`n->head.pool` に置く。`--build` の exe では生成した AST 組み立てコードが同じ関数を呼ぶ。
  表は libc 確保・immortal で、GC や dump は触らない。
- **要素型**は `unsigned long long` (LP64 で VALUE = long と TBAA が別クラスになり、slot への store が `P[k]` の
  再ロードを強いない。wasm32 でも 64 bit)。
- **plain より速い理由**: `n` は受け取るが、速い経路は `n` を辿らない。値を読む場所が「散らばったノードを辿る依存
  ロードの連鎖」から「ノード 1 つぶんの密な表への独立したロード」になる。命令数はほぼ同じで L1d miss が −63% (§2.9)。
  (依存の連鎖が消えた分と、表が密になった分の内訳は分けていない。)

## 2.6 patch SD とローダ (パッチ束縛)

普通のローダはモジュールを 1 回マップするときにシンボル表から再配置を解決する。このローダ (`runtime/astro_loader.c`) は
**同じオブジェクトを AST ノードごとに 1 つずつ実体化し、そのノードの実行時状態から再配置を解決する** — 値は記述子が
取り出した intern 済み ID、inline cache のアドレス、子 NODE のポインタで、どれもコンパイル時には存在しない。
**ノードがシンボル表**であり、共有テンプレートの私的コピーにノードの情報を織り込む (node weaving)。

### 2.6.1 穴を即値にする

- `op/` は同じ `c/SD_<h>.c` を `-DASTRO_SD_PATCH` と arch のフラグ (x86-64: `-fpie -fno-jump-tables
  -fno-asynchronous-unwind-tables`) でコンパイルする。
- `P` は `extern char _astro_hole_base[]`、穴 k は `P + k` (再配置の addend = 穴番号)。実行時に `P` という表は無い。
- 普通の C 式だと gcc が `base+k` を addressing の displacement に畳んだり、別の穴から `lea` で導出したりして、
  即値を独立にパッチすると別ノードの値を読むコードになる。そこで各穴を
  `asm("movabsq $%p1, %0" : "=r" : "i"(P + k))` で不透明な即値にする。"i" 制約のため、このモードの inline SD は
  `always_inline`。32 bit に収まる値の store は `movq $imm32, m64` (R_X86_64_32S、範囲外なら織り込み失敗)。
- 自分自身のノード `n` だけは今も引数から取る。koruby の preload ストアで `n` 引数を読む patch SD は 6,741 本中 69 本
  (約 1%、遅い経路のために callee-saved へ退避)。`n` も穴にする案は ideas の `astro-patch-sd-node-as-hole`。

### 2.6.2 織り込む

1. `op/<SD>.o` を読む (プログラムのストア → 無ければ preload のストア)。読んだ `.o` はすぐ捨てる
   (同じ形の再利用は 1.1 回/形で、残す得が無い)。
2. `.astro_desc` 節の記述子でノードを辿り、穴の値を作る。`.astro_desc` は arena に写さない。
3. `.text` 等を arena に写して再配置する。`_astro_hole_base` への参照は穴の値、未定義シンボルは `dlsym(RTLD_DEFAULT)`。
   ホスト関数の呼び出しは rel32 の直呼びで、届かなければ arena のスタブ (`movabs $t,%r11; jmp *%r11`) を経由する。
   GOT 形の参照は arena 全体で共有する GOT スロットで解く。扱う種類は R_X86_64_64 / 32 / 32S / PC32 / PLT32 /
   GOTPCREL(X)。書き込み可能な節・未対応の再配置・範囲外の addend は false を返す。
4. dispatcher を差し替える。インスタンスは immortal。

### 2.6.3 arena

- 既定は arena を無名の 1 枚（huge page〈THP、2 MB〉、`MADV_HUGEPAGE`）にして普段は RX、書く間だけ 2 MB の塊を RW（X なし）にする窓で W^X を保つ（織り込み 1 回・call の書き換え 1 回ごとに mprotect の対）。窓の中は loader の C だけが走り SD は走らない。`ASTRO_LD_THP=0` で従来の形（memfd の同じページを RW と RX の 2 ビューで持ち、`mprotect` が要らない。shmem は THP に載らない機械では 4 KB page）に戻る。map に失敗したときも 2 ビューに落ちる。
  再配置は RX ビューの番地で計算して RW ビューへ書く。
- RX 側はホストの text から ±2 GB に収まる場所を探して置き (ホストへの呼び出しを rel32 の直呼びにするため。
  `ASTRO_LD_NEAR=0` で探さない)、見つからなければどこでもよい (届かない呼び出しはスタブを通る)。
- インスタンスは 16B 詰め (object の最大 `sh_addralign` を尊重、`.rodata.cst32` を持つものは 32B)。

### 2.6.4 費用 (sp4、温かいとき、300 形の中央値)

| | µs |
|---|---|
| `op/<SD>.o` を読んで ELF を解析 (記述子込み) | 4.4 |
| 同じ形を 1 本ずつ `.so` にして `dlopen` + `dlsym` | 27 |
| 無い `<SD>.o` を `open` (ENOENT、初めての名前) | 5.0 |
| 同 (2 度目、否定 dentry が効く) | 1.4 |
| 無いパスの `.so` を `dlopen` | 1.9 |

計測の元: `~/ruby/src/trials/2026-12-03-koruby-dlopen-index-cost/`、`.../2026-12-03-koruby-allso-gnuhash/`。

採らなかったもの:

- **記述子を `all.so` に入れる** (pool ストアと同じ置き方): 記述子は `.o` を読むときにどうせ手元にあり、`.o` から取っても
  4.4 µs のまま (300/300 形でバイト列一致、記述子の節に再配置 0)。`all.so` が 10 倍になり、焼きも遅い。
- **形ごとの `.so`**: `dlopen` が `.o` の読みの約 6 倍、焼くたびにリンクも要る。
  (idea_jit.md §4 の「ローカルは `<hash>.so`」も、作るときに記述子入りの `.o` に直す。)

### 2.6.5 arch backend

命令セットに触る部分は `runtime/loader/arch_<isa>.h` に閉じ込め、契約は `runtime/loader/arch.h`:

| | 中身 |
|---|---|
| コンパイル側 | `ASTRO_ARCH_HOLE_IMM(k)` — 穴 k を他の穴から導出されない即値にする。`ASTRO_ARCH_CFLAGS`。任意: `ASTRO_ARCH_HOLE_IMM32(k)` — 値が符号なし 32 ビットに収まる穴 (`HOLE_U32` / `HOLE_I32`) の短い形 (x86-64: `movl $imm32, %r32`、5 バイト、R_X86_64_32。収まらない値はロード側が拒む)、`ASTRO_ARCH_HOLE_STORE32(k, lv)` — 即値のままメモリへ書く形。定義しない backend では `ASTRO_ARCH_HOLE_IMM` に落ちる |
| ロード側 | `ASTRO_ARCH_ELF_MACHINE`、`astro_arch_reloc_width/needs_got/apply`、`ASTRO_ARCH_STUB_SIZE` (届かない呼び出しのスタブ)、`astro_arch_sync_icache` |

`ASTRO_ARCH_SUPPORTED 0` の backend (`arch_none.h`、`arch_aarch64.h`) では `op/` を作らず、
`astro_cs_instantiate` は常に false、pool ストアで焼く。x86-64 でも `-DASTRO_ARCH_FORCE_NONE` でその状態を再現できる。
`arch_aarch64.h` は未実装で、必要な調査結果 (MOVZ+MOVK 4 本の `_MOVW_UABS_G*`、BL の ±128MB、
i-cache が非コヒーレントなので `astro_arch_sync_icache` が必須) をヘッダに書いてある。

## 2.7 織り込む時期: 初回ディスパッチ

いつ `astro_cs_instantiate` を呼ぶかは言語が決める (§1.4) が、どの時期が正しいかは言語に関係しない。
koruby では `KORUBY_INSTANTIATE` で `boot` (既定、起動の間は second・main script からは first) / `first` / `all` / `second` / `hot[:N]` / `0` (織り込まない) / `legacy` (boot の前の既定。織り込まない。loader だけの store では first) を選べる。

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

## 2.8 実装箇所と注意

- `lib/astrogen.rb`: `Node.pool_mode?` / `Operand#hole?` / `hole_arg` / `child_call_emitter` / `sd_pool_*`。
- `runtime/astro_hole.h`: `HOLE_*`、`ASTRO_POOL_PARAM` / `ASTRO_POOL_ROOT`。`runtime/astro_node.c`: `astro_hole_alloc` /
  `astro_hole_sub` / `astro_hole_emit_desc`、`--build` builder 末尾の pool attach。
- `runtime/astro_code_store.c`: 名前の引き方、`astro_hole_walk`、`astro_cs_pool_attach`、Makefile の生成、版と salt。
  `runtime/astro_loader.c` + `runtime/loader/`: ローダと arch backend。
- `line` オペランド: koruby の多くの body は slow path で `n->u.X.line` を読むので、その穴は埋まるが読まれない
  (1 語の無駄、実行コストは無い)。
- ループ内の穴は、patch でも `movabs` を毎回再マテリアライズする (asm はループ外へ出ない) ので、命令数は pool の
  `P[k]` 再ロードと同じ。効くのは D miss の多い大きな body。織り込みは同形 body の SD 共有 (I キャッシュ共用) を失う。
- SD を `-O3` で焼くと SLP ベクトル化が staged slot への scalar store 2 本を 16B load にまとめ、store-forwarding が
  失敗して 3 倍遅くなる形がある。koruby は SD の CFLAGS に `-fno-tree-slp-vectorize` (`docs/perf.md` §4.10)。

## 2.9 効果 (sp4、optcarrot 180 frames)

| 構成 | fps | 主な変化 |
|---|---|---|
| plain SD (2026-09-06) | 172 | — |
| pool SD | 206 | L1d miss −63%、命令数 −1.1% |
| patch SD (patch ストア、`first`、2026-09-07) | 234 (max) | L1d miss は pool からさらに −55% (`all` で測定) |

pool が即値の実験 (+10.6%) を超えたのは、ic や子 NODE* まで密な表に載り、SD の複製が無いため。
patch は残りの依存ロードも即値に変える。ベンチ毎の数字・microbench・経緯は
`sample/koruby/docs/copy_and_patch.md` と `~/ruby/src/trials/2026-09-06-koruby-precise-perf/`。

## 2.10 残っていること

- 記述子を `.o` へ移し `all.so` を名前だけにしたことで `p 1` の命令数が 191.18M → 189.04M に減った内訳は見ていない。
- 起動 1 回で「焼いてあるか」を何回引き、何回「無い」かは数えていない。
- 大きなストア (railsbench) で直接引きの時間の効果 (見積もり約 3 ms) は測っていない。
- 第 1 章 §1.4 の約束は koruby でしか使われていない。2 つ目の言語が opt-in したら見直す。
