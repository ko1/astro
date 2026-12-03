# ASTro Code Store

特化コードの保存・ロードを統一的に扱うランタイムライブラリ。`runtime/astro_code_store.{h,c}` として提供。
「ハッシュでコードを一意に特定する」という核心アイデア ([idea.md](./idea.md) §2.4–2.5) の実装基盤であり、
AOT / PG / JIT ([idea_jit.md](./idea_jit.md)) すべてがこの上に乗る。

## 1. 設計方針

- **保存単位**: エントリノード（関数定義のボディ等）のサブツリー丸ごと。1エントリにつき1つの `.c` ファイル
- **エントリの選択**: 言語側が決める（メソッド単位、トップレベルスクリプト等）
- **保存形式**: C ソース + コンパイル済み共有オブジェクト (`.so`)
- **ロード方式**: `all.so`（全エントリをまとめたもの）を `dlopen` + `dlsym("SD_<hash>")`。
  ローダのある環境の既定 (loader-only) は違い、`all.so` は名前表だけで、コードと記述子は `op/SD_<hash>.o` から
  初回ディスパッチ時に読む → §8

## 2. API

実体は `runtime/astro_code_store.h`。

```c
// 初期化: store_dir/all.so があれば dlopen 済みにする。
//   src_dir : node.h / node_eval.c 等の場所 (生成 .c が #include する)
//   version : ホストバイナリの mtime 等。前回保存時と異なれば store を破棄
void astro_cs_init(const char *store_dir, const char *src_dir, uint64_t version);

// hash 検索 → ヒットすれば dispatcher を差し替え true。
//   file != NULL : PGC ルックアップ (Hopt) を先に試す
//   file == NULL : AOT のみ (Horg)
bool astro_cs_load(NODE *n, const char *file);

// 特化 C ソースを生成。
//   file == NULL : AOT — store_dir/c/SD_<Horg>.c
//   file != NULL : PGC — store_dir/c/SD_<Hopt>.c + hopt_index.txt 追記
void astro_cs_compile(NODE *entry, const char *file);

// store_dir 配下の全 .c を make -j → all.tmp.so → all.so atomic rename。
//   extra_cflags : Ruby 等の追加 -I/-D が必要なら渡す。NULL でも可
void astro_cs_build(const char *extra_cflags);

// build 後に呼ぶと all.<N>.so を新世代パスで dlopen し直す
// (dlopen のパス名キャッシュ回避; code_store_quirks.md 罠 1 参照)
void astro_cs_reload(void);

// 診断: 特化済みノードの dispatcher を objdump で逆アセンブル表示
void astro_cs_disasm(NODE *n);
```

## 3. 利用フロー

```
[1回目の実行]
  astro_cs_init("code_store", ".", VERSION)   all.so がない → load は miss
  ALLOC → astro_cs_load (miss)
  ... 実行 ...
  astro_cs_compile(entry, NULL)                code_store/c/SD_<Horg>.c 生成
  astro_cs_build(NULL)                         全 .c → .o → all.so
  astro_cs_reload()                            新世代 all.<N>.so を dlopen
  astro_cs_load(entry, NULL)                   hit → dispatcher 差し替え

[2回目の実行]
  astro_cs_init(...)                           前回の all.so をそのまま再利用
  ALLOC → astro_cs_load (hit) → 高速実行
```

## 4. モード別の使い分け

| モード | compile | build | load |
|--------|---------|-------|------|
| AOT | 実行後にオフライン | 同左 | 次回起動時 |
| PG | 1回目実行後 (Hopt 込み) | 同左 | 2回目起動時 (file 引数あり) |
| JIT | 実行中に非同期 | バックグラウンドで適宜 | コンパイル完了時に reload |

JIT の場合は `all.so` に加え、新規コンパイル分を個別 `.so` として `dlopen` することも可能。

## 5. ファイル構成

```
code_store/
  c/SD_<hash1>.c     ← 特化 C ソース
  c/SD_<hash2>.c
  o/SD_<hash1>.o     ← コンパイル済みオブジェクト
  o/SD_<hash2>.o
  all.so             ← 全 .o をまとめた共有オブジェクト (atomic mv で更新)
  all.<N>.so         ← reload 用の世代別ハードリンク
  Makefile           ← astro_cs_build が自動生成
  hopt_index.txt     ← PGC: (Horg, file, line) → Hopt のマップ
```

各 `.c` ファイルはサブツリーの特化コードを自己完結で含む。共通する部分木は複数ファイルに重複するが、`static` 関数のためリンク問題は起きない。LTO で重複を最適化することも可能。

dlopen / リンクまわりの罠と暫定対処は [`code_store_quirks.md`](./code_store_quirks.md) を参照。

## 6. 言語側の統合

calc など最小サンプルの REPL は、入力ごとにこう呼ぶ:

```c
NODE *ast = parse(line);
if (!ast->head.flags.is_specialized) {
    astro_cs_compile(ast, NULL);
    astro_cs_build(NULL);
    astro_cs_reload();
    astro_cs_load(ast, NULL);
}
EVAL(c, ast);
```

JIT を持つサンプル (naruby) では、ホットノード検出時に L0 スレッド経由で
`astro_cs_compile` → `astro_cs_build` → `astro_cs_reload` をバックグラウンドで実行し、
完了後に `astro_cs_load` を呼ぶ。code store はハッシュ→dispatcher マップの管理と
`.so` のロードに専念し、「何をエントリとするか」「いつコンパイルするか」の
ポリシーは言語側に委ねる。

## 7. ロード時ノード束縛 (load-time node binding) — パッチ束縛と間接束縛 (設計、2026-09-06)

### 7.0 用語

SD は木の**形**に対しては特殊化されているが、ノードごとの**値**に対しては特殊化されて
いない。その値をロードの時点でノードから取り出して結びつけるのが、この節の技法である。
呼び名を **ロード時ノード束縛 (load-time node binding)** とする。曖昧さを潰したいときは
「ノード値のロード時束縛」と書く。

| 語 | 意味 |
|---|---|
| **ロード時ノード束縛** (load-time node binding) | 技法全体。ノード由来の値をロード時に結びつける |
| **束縛オペランド** (bound operand) | 結びつける値。形の特殊化を生き残ったオペランド |
| **束縛記述子** (binding descriptor) | `SD_<h>_desc`。ノードからその値をどう作るかのレシピ |
| **パッチ束縛** (patch binding) | 束縛先がコード。ノードごとのコードに即値で焼く (copy-and-patch) |
| **間接束縛** (indirect binding) | 束縛先がデータ。共有コード + ノードごとの表を `P[k]` で引く (辞書渡し) |

**上流のオペランド抽出は完全に共通で、違うのは最終表現だけ**である。`node.def`、
生成 `.c`、hash、束縛記述子、`astro_hole_walk` はすべて同一で、分かれるのは
`runtime/astro_hole.h` の `#if` 一枚:

```c
#if defined(ASTRO_SD_PATCH)   #define HOLE_U64(k) ASTRO_ARCH_HOLE_IMM(k)   /* 即値 */
#elif defined(ASTRO_SD_POOL)  #define HOLE_U64(k) P[k]                     /* 表引き */
```

(「違いは束縛先だけ」と書くと言いすぎになる。パッチ束縛にはコード複製・ELF 再配置・
W^X・ISA バックエンド・コード同一性の分裂が付いてくる。同じなのは上流であって
実装の重さではない。名前も片方が手段・片方が結果で少しずれるが、それぞれの側で
一番はっきりした語を採った。)

型クラスの実装で言えば、間接束縛が辞書渡し、パッチ束縛が単相化にあたる。
間接束縛があることで、ISA バックエンドを書けない環境 (wasm、W^X) でも同じ生成物と
同じ記述子がそのまま使える。

パッチ束縛は copy-and-patch (Xu & Kjolstad, OOPSLA 2021) から**「穴を外部シンボルで表し
ELF 再配置レコードを頼りに実値でパッチする」技法だけ**を借りている。stencil ライブラリも
stencil の選択・連結も入っていない — 選択は構造ハッシュが、連結はベイク時の C コンパイラ
(`static inline` な子 SD) が済ませている。よって「copy-and-patch の変種」ではなく
「その技法を使った」と書く。詳細は `sample/koruby_precise/docs/copy_and_patch.md`。

コード内部の識別子は歴史的に穴 (`astro_hole_*`, `HOLE_U64`) を使っている。抽象として
なら穴は間接束縛にも成立する — 「テンプレートの未束縛パラメータ」と読めば `P[k]` は
「穴 k を表のスロットで実現したもの」である。使わない理由は偽だからではなく、
**copy-and-patch のコードに開いた空白を強く連想させ、パッチ束縛に偏った名前になる**
から。よって**内部実装の語としてはそのまま残し、説明はロード時ノード束縛で統一する**。

### 7.0.1 束縛の時期はポリシーである

「ロード時」と呼ぶが、束縛を**いつ**行うかは選べる (`KORUBY_INSTANTIATE`、`main.c` の
`korb_inst_mode`):

- `all` — ロード時に全 body を束縛する。走らない body のぶんも払う (上限の測定用)
- `first` / `second` / `hot` — トランポリン経由で遅延し、**実際に到達した body だけ**
  束縛する。`second` は「走る body の 46% は 1 回しか走らない」ぶんを丸ごと省く (§7.7)

遅延できることは欠点ではなく利点で、必要なものだけ束縛できる。極端には、呼ばれた
瞬間にロードごと行ってもよい。動的リンカの lazy PLT binding が同じ形である —
`ld.so` は初回呼び出しでシンボルを解決するが、それを理由に load-time binding という
語が偽になるとは言わない。時期はスケジューリングの選択であって、機構の性質ではない。

### 7.0.2 なぜノードを供給源にするのか

束縛記述子は**ノードを読むプログラム**であって、そのノードが**いつできたか**を問わない。
実行中に `def` / `eval` / `Class.new` / `define_method` が作ったノードでも、形が既知なら
その場で束縛オペランドの供給源になる。別途メタデータを持つ必要も、シリアライズも、
コンパイル時の表も要らない。

これは通常の AOT が持てない性質である。**AOT は本来「ビルド時に存在しなかったコード」を
助けられない**が、この構造なら形さえ見たことがあれば助けられる。

散らばって見える以下の性質は、すべてこの 1 つの性質の裏返しである:

- **ストアが intern 順に依存しない** (`@sym`、1b327c48)。シンボルリテラルの VALUE は
  プロセスごとに違うので焼けない。逆に「値はノードから取る」を守る限り順序非依存になる
- **プログラム A で焼いたストアがプログラム B を助ける**。ASTro の R (Reusable) が
  成立する理由そのもの
- **`--build` の exe はパースせずに AST を組み直す**のに、同じ記述子がそのまま効く

間接束縛ではこれが文字通りの形で出る。`n->head.pool` はノードに付いた環境なので、
`(dispatcher, pool)` はノードに対するクロージャである。部分評価の言葉で言えば
**AST ノードが残余環境そのもの**で、ベイク時の部分評価器が形を消費したあと、残った値は
元からあった場所 (ノード) に置いたままでよい。「値をどこかに移す」工程が存在しない。

構造の縁が出るのは 1 点だけ。実行中に生まれ続けるノードに対し、パッチ束縛の
インスタンスは immortal なので (§7 の `astro_cs_instantiate`、活性化が中で走りうる)
無限には作れない。間接束縛はノードごとに配列を足すだけなので、この点では素直に伸びる。

### 7.1 動機

SD は木の形 (hash) ごとに 1 つを共有するので、サイト固有の値 — メソッド名 ID、行番号、
Symbol リテラル、inline cache のアドレス、子 NODE のアドレス — は SD の中で NODE から
読む (`n->u.node_call.mid`、`n->u.node_plus.lhs->u.node_ivar_get.ic` …)。この
**AST の pointer chase** が特化コードの残りコストの大きな部分になっている。
koruby_precise の optcarrot (AOT, sp4) で、ID / 行番号 / Symbol 値だけを即値に焼く実験
(trials の実験パッチ、ツリー外) は **+10.6%** (172.9 → 190.0 fps)、命令数 −6%、L1d miss −22%。
ただし ID を hash に含めるので SD が 1 プログラムの intern 順に鍵づけされ、別プログラムと
SD を共有できない (Reusable の原則に反する)。よって「共有テンプレートはそのまま、値は
インスタンスごとに供給する」機構が要る。詳細と数字は
`sample/koruby_precise/docs/copy_and_patch.md`。

### 7.2 束縛オペランドの抽象 (旧「穴の抽象」)

SD テンプレートの中で「実行時に NODE から読んでいた値」を **穴 k** として番号づけし、
SD は `HOLE_U32(k)` / `HOLE_PTR(k)` マクロで参照する。穴の値をどう供給するかは
2 通りあり、**どちらでも同じテンプレート・同じ hash・同じ穴番号**を使う:

| 経路 | 供給方法 | 速さ | 可搬性 |
|---|---|---|---|
| **ローダ** (`astro_cs_instantiate`) | `.o` の `.text` をインスタンスごとにコピーし、ELF 再配置 (穴 = 未定義シンボル) を実値で埋める。即値。 | 最速 (即値、pointer chase 無し) | x86-64 Linux。hot な body だけに限る |
| **dlopen + 初期化** (`astro_cs_load`) | `all.so` の共有 SD をそのまま使い、swap 時に初期化コード `SD_<h>_fill` がインスタンスの **穴の表 (pool)** を作って `n->head.pool` に置く。SD は `P = n->head.pool` を 1 回読み、`P[k]` で参照。 | pointer chase が「深さ d の依存ロード」から「1 + 独立ロード」に。命令数は変わらない | 全 arch / wasm / `--build` |

穴に入れるのは、今 `build_specializer` が「実行時参照」で出しているもの全部:
`@sym` オペランド、`line`、Symbol リテラル (VALUE)、`@ref` の cache アドレス
(`&n->u.X.ic`)、`void *` の記述子、`const char *` の配列、out-of-line 子の `NODE *`
(dispatcher と組で)、そして子を辿るための子 `NODE *` 自体。これで SD 本体は `n` を
穴表の取得以外に参照しなくなる。

### 7.3 生成器 (lib/astrogen.rb)

- `Operand#build_specializer` に 3 つ目の出し方 **hole** を足す。既存は「定数で焼く」
  「`n->u.X.f` を実行時に読む」。どのオペランドを穴にするかはサンプルの Operand
  サブクラスが `hole?` で決める (koruby: `sym?`、`line`、cache 系 `@ref`、`void *`、
  Symbol リテラル、子 NODE*)。hash からは今までどおり除外 (共有を保つ)。
- SPECIALIZE は SD ごとに穴の表を集め、次を `.c` に emit する:
  - `#define SD_<h>_HOLES <n>`
  - `static void SD_<h>_fill(const NODE *n, uintptr_t *pool)` — 木を辿って各穴の値を
    NODE から取り出す初期化コード (`pool[3] = (uintptr_t)&n->u.node_call.argv[0]->u.node_ivar_get.ic;`)。
    ローダ経路もこれで値を得る (パッチの元値)。
  - 穴の種類表 `static const uint8_t SD_<h>_hole_kind[]` (u32 即値 / 64bit ポインタ /
    dispatcher 関数)。ローダが再配置の種類と突き合わせる。
- テンプレート本体の穴参照は `HOLE_*` マクロで書き、ビルドモードで展開を変える:
  - pool モード (`.so`): `#define HOLE_U32(k) ((uint32_t)P[k])`、SD 先頭で
    `const uintptr_t *const P = n->head.pool;`。
  - patch モード (`.o`): `extern char _astro_hole_##k[];`
    `#define HOLE_U32(k) ((uint32_t)(uintptr_t)_astro_hole_##k)` → gcc が
    `mov $imm32` + `R_X86_64_32` を残す。`-fno-pic -fno-plt -fno-jump-tables`。
  同じ `.c` から両方をコンパイルする (`o/` に patch 版、`all.so` に pool 版)。
- インライン展開された子は親と同じ pool / 同じコードコピーに入るので穴番号は body
  単位で通し番号。out-of-line 子 (`@noinline`、block の node_entry) は自分の root を持つ。

### 7.4 ランタイム (runtime/astro_code_store.{h,c})

```c
// NodeHead に 1 語追加
const uintptr_t *pool;          // pool モード: この body インスタンスの穴の表

// dlopen 経路 (既存の astro_cs_load の中):
//   dlsym("SD_<h>") → dispatcher、dlsym("SD_<h>_fill") → pool を作って fill → n->head.pool
bool astro_cs_load(NODE *n, const char *file);

// ローダ経路 (任意、x86-64 Linux):
//   o/SD_<h>.o の .text/.rodata をコピー、.rela.text を SD_<h>_fill の値と
//   dlsym(RTLD_DEFAULT) で解決、n->head.dispatcher にコピーを据える。
//   失敗 (未対応 reloc / arch) は false → 呼び側は astro_cs_load のままでよい。
bool astro_cs_instantiate(NODE *n);
```

- ローダの中身: 最小 ELF リーダ (`.symtab` / `.rela.text` / `.rodata`)、扱う再配置は
  `R_X86_64_64 / 32 / 32S / PC32 / PLT32`。`.rodata` (文字列・定数) もコピーして PC32 を
  つなぐ。コード領域はテンプレート `.so` とホストバイナリの ±2 GB に `mmap` (hint 付き)
  して `call rel32` が届くようにする。`mprotect` で RX。
- hot 判定はサンプル側 (PG の count、または swap 後 N 回呼ばれたら) — code store は
  「呼ばれたら instantiate する」だけ。cold は共有 SD のまま。
- `.o` は `astro_cs_build` が既に `o/` に持っている。patch 版と pool 版で CFLAGS が
  違うので `o/` を 2 系統にする (`o/` = .so 用、`op/` = patch 用)。

### 7.5 サンプル側

- Operand サブクラスで `hole?` を返す (koruby_gen.rb)。
- `n->head.pool` を GC や dump が触る必要は無い (libc 確保、immortal)。
- それ以外は無変更: 呼び出し規約 `(CTX *, NODE *, VALUE *)` は据え置き。

### 7.6 見込みと段取り

- pool モード: 依存ロードが消える分だけ。ID 即値実験 (+10.6%) の一部、たぶん半分程度。
  全 arch で効き、bake 時間も伸びない (テンプレート共有のまま) ので**先にこれ**。
- ローダ: 即値化で残り全部 + ic/子ポインタも即値。I キャッシュは hot 限定で抑える。
- 段取り: (1) astrogen に hole 出力 + `_fill` 生成 (pool モード) → koruby で計測
  (2) `.o` の patch 版ビルド + `astro_cs_instantiate` の spike を SD 1 個で
  (3) hot 判定と optcarrot / microbench で判定。

### 7.7 ローダ経路 (2026-09-06、spike 実装済み・opt-in)

`runtime/astro_loader.c` (`astro_cs_instantiate`、x86-64 Linux + dlopen のみ、他は false)。
store の Makefile に `op/` (patch 用 .o、`make patch`、bake 時 `ASTRO_CS_PATCH=1` で一緒に作る) を追加。
同じ SD .c を `-fno-pic -fno-plt -fno-jump-tables -mcmodel=medium -fno-asynchronous-unwind-tables
-DASTRO_SD_PATCH` でコンパイルし、`astro_hole.h` の patch モードで穴を再配置にする。

- **穴の表現**: `P` は `extern char _astro_hole_base[]` (medium model で 64bit 絶対 = `movabs`)、
  `P + k` の addend = 穴番号 (root からの絶対番号: inline SD の `P + off` を gcc が畳む)。
  ただし素の C 式だと gcc が `base+k` を addressing の displacement に割ったり、別の穴から
  `lea -0x54(%r12)` で導出する (即値を独立に patch すると壊れる) ので、各穴は
  `asm("movabsq $%p1, %0" : "=r" : "i"(P + k))` で不透明な即値にする。"i" 制約のため patch
  モードでは inline SD を `always_inline` (`ASTRO_SD_INLINE_ATTR`)。
- **ローダ**: `op/SD_<h>.o` を読み (名前でキャッシュ)、SHF_ALLOC な .text / .rodata* を arena の
  チャンクへコピー、`.rela.text` を解決: `_astro_hole_base` への R_X86_64_64 は `n->head.pool[A]`、
  未定義シンボルは `dlsym(RTLD_DEFAULT)`、ホスト関数への呼び出しは `-fno-plt` の GOTPCREL(X) を
  チャンク内 GOT で解決 (距離制限なし)、PC32/PLT32/32/32S も対応。`head.dispatcher` に据える。
  書き込み可能セクションや未対応 reloc、範囲外の穴 addend は false (pool のまま動く)。
- **arena は memfd の二重マップ**: 同じページを RW と RX の 2 ビューで持ち、RX 側だけ低位 2GB に
  置く (`MAP_FIXED_NOREPLACE`; medium model の .rodata 32bit 絶対参照が届く範囲)。再配置は exec
  ビューのアドレスで計算して write ビューへ書く。chunk ごとの `mprotect` が要らないので、
  インスタンスは **16B 詰め** (object の最大 `sh_addralign` を尊重。実測 2027 個中 1313 個が
  `.rodata.cst32` を持ち 32B)。ページ粒度だった頃に比べ optcarrot all で 20.0 → 15.4 MB (−23%)、
  hot で 308 → 233 KB、そして**時間で +4.6% → +8.2%** (インスタンスが密になり i-cache/i-TLB が効く)。
  ELF 側は 4KB を要求しない (`.o` に PT_LOAD は無く `sh_addralign` は最大 32)。
- **hot 判定 (koruby main.c、`KORUBY_INSTANTIATE=hot[:N]`)**: 起動時に全 body の dispatcher を計数
  トランポリン (`head.hash_opt` を count に流用、NODE* → 元 dispatcher は open addressing 表) に
  差し替え、N dispatch (既定 200000; optcarrot は ROM 読込が先頭 2M dispatch を占めるので 5000000)
  後に `KORUBY_HOT_RATIO` (既定 0.005) 以上の body だけインスタンス化して全部戻す
  (`korb_dispatchers_swapped` で fat ic を無効化)。`=all` は全 body (上限の測定用)。
  罠: finish で entry 配列を qsort すると、生きているトランポリンが持つ entry ポインタが別 body を
  指す (nil `<<` の NoMethodError で発覚)。orig を先に読み、index 配列を sort する。

結果 (sp4、pool vs pool+loader(hot 0.005 / 5M)、3 round 交互、YJIT 293〜300 不変、checksum 59662):
**207.3 → 223.9 fps (+8.2%)**、master からの累計 171.9 → 223.9 (**+30%**)。microbench 53 (hot:200000):
6 本 ≥3% 速 (exception 0.90 / gcd 0.92 / ackermann・binary_trees・tak 0.95)、4 本 遅
(poly 1.22 = 二峰性 / aryidx 1.05 / casewhen・nbody 1.04)、geomean 1.00。
**`all` と `hot` の比較 (2026-09-07 に sp4 で取り直し、`logs/desc/all-vs-hot-sp4.txt`)**:
5 ラウンド交互の fps は pool 211.3 / **all 230.9** / hot 228.0 (max、median も同順) で、
**定常スループットは全 body 織り込みが一番速い**。プロセス全体の perf stat では cycles が
pool 4.80G / all 4.69G / **hot 4.58G** と hot 最小になるが、これは all が起動時に 1983 body を
織り込む分 (`-e 'p 1'` の起動で 22.5 → 52.3 ms、命令 152.9M → 361.6M) を含むためで、
題材が 1.5 秒しか回らないことの反映である。L1d miss は pool 147.5M → all 65.7M (−55%)、
L1i miss は 1.84M → 14.0M (7.6×)。

`all` の代償は起動時間と常駐量 (optcarrot で 1983 インスタンス 15.7 MB、hot 0.005 は 29 body 233 KB)
で、速さではない。

**しかし `all` は実行されない body まで織り込んでいた**。optcarrot 180f の 60M ディスパッチ全体で
1 回でも呼ばれる body は 2027 中 **485** で、`all` の 1983 のうち約 1500 は使われないコードの
コピーだった。そこで **`first` (初回ディスパッチで織り込む)** を足した (`KORUBY_INSTANTIATE=first`)。
全 body にワンショットのトランポリンを置き、最初に到達したときだけ `astro_cs_instantiate` して
トランポリンを外す。sp4 5 ラウンド交互 (`logs/desc/first-vs-all-sp4.txt`):

| | fps max / median | 織り込み | 起動 (`-e 'p 1'`) |
|---|---|---|---|
| pool のみ | 208.3 / 208.1 | — | 21.9 ms |
| `all` | 232.0 / 231.2 | 1983 body / 14.7 MB | 50.9 ms |
| **`first`** | **234.0 / 233.5** | 492 body / 5.4 MB | 27.0 ms |
| `hot` 0.005 | 223.1 / 222.8 | 29 body / 215 KB | 21.9 ms |

`first` が最速で、常駐は `all` の 1/3、起動は pool +5 ms。到達した body だけを織り込めば十分。

**閾値を 1 より大きくすると OSR が要る (2026-09-07)**。`second` (2 回目のディスパッチで織り込む。
1 ビットを `head.hash_opt` に置くだけ) も入れて測った。optcarrot 180f で 1 回でも呼ばれる body は
2027 中 485、うち**ちょうど 1 回が 224 (46.2%)** なので、`second` の織り込みは 492 → 261 body、
常駐 4,968 → 1,798 KB、起動 25.7 → 21.0 ms まで落ちる。それでも既定にはしない:

- ディスパッチ回数は実行時間の代理指標として壊れている。中でループを回す body は 1 回しか
  呼ばれなくても実行時間を独占する。1 回呼ばれて 2000 万回ループする例で `first` 0.05 s に対し
  `second` 0.31 s (**6 倍**)。optcarrot の 2% 差 (230.1 → 225.5 fps) も同じ理由。
- **回収する手段が無い**。バックエッジを数えて熱いと分かっても、実行中のアクティベーションは
  差し替えられない (制御が entry に戻らない)。OSR の領域で、body が AST 部分木を評価する 1 個の
  C 関数である以上、対応づけられる PC が無い。ループの内側は SD にインライン展開されていて
  別単位で差し替えることもできない。
- `first` が正しいのは、**判断する時点 (ディスパッチ直前) と安全に差し替えられる唯一の時点が
  一致している**から。閾値を 1 より大きくした瞬間にその一致が壊れる。
- `second` は 2 回目に到達しなかった body をインタプリタに残すので、`--compiled-only` の保証も
  静かに破れる (poison は織り込み失敗時にしか発火しない)。

`hot` (窓の終わりに割合で選ぶ) は同じ理由に加えて、**L のみのストアでは成立しない**。選ばれ
なかった body の逃げ場が pool ではなくインタプリタになるため、optcarrot で 172.5 fps
(織り込み無し = 69.8、`first` = 230.1)。P 構成でのみ意味を持つ。

### 7.7.4 L のある環境で P を作らない (`ASTRO_CS_LOADER_ONLY`, 2026-09-07)

`first` まで来ると pool 版 SD は「初回ディスパッチまでの姿」でしかない。L が使える環境では
それも要らないので、**pool 版をそもそもビルドしない**構成を用意した。

- 生成: 記述子をファイル末尾にまとめ (`astro_hole_flush_descs`)、SD 本体を
  `#ifndef ASTRO_SD_DESC_ONLY` で囲む。同じ `.c` を `-DASTRO_SD_DESC_ONLY` でコンパイルすると
  記述子だけの小さな `.o` になる (`od/`)。
- ベイク: **ローダのある backend では既定でこれ**。`all.so` を `od/` からリンクし、`o/` は作らず、
  `op/` は必須。`ASTRO_CS_LOADER_ONLY=0` で従来の pool ビルドに戻る。ストアに `loader_only`
  marker を置くので、消費側は環境変数なしで同じ判断ができる (焼く意図と、手元のストアが何で
  あるかは別問題なので、コード上も別の値にしてある)。
- (2026-12-03 改) `all.so` は名前だけ: `SD_<h>_desc` を値 1 の絶対記号として生成したリンカスクリプトから
  リンクし (`od/` のコンパイルは無くなった)、`astro_cs_names_only` 記号で名前だけの .so だと示す。記述子は
  `op/<SD>.o` の `.astro_desc` 節から取る。PGSD の束縛も pool を作らない。preload の `all.so` 3.3 MB → 324 KB。
  記号は .so の DT_GNU_HASH を直接引く (起動時に表を作らない)。trials/2026-12-03-koruby-allso-gnuhash。
- ロード: `SD_<h>` が無く `SD_<h>_desc` がある形は「焼いてあるが未ロード」。名前と pool だけ結び、
  dispatcher はインタプリタのまま返す。埋め込み側が初回ディスパッチで織り込む。

| | P あり | P 無し |
|---|---|---|
| program `all.so` (502 SD) | 3.66 MB | **280 KB** |
| preload `all.so` (1120 SD) | 7.28 MB | **588 KB** |
| `o/` オブジェクト | 502 | **0** |
| fps (sp4, max/median) | 230.4 / 229.8 (`first`) | 230.3 / 228.4 |
| 起動 (`-e 'p 1'`) | 20.2 ms | 25.4 ms |

速度は `P + first` と同じ (織り込まれたコードが同一なので当然)。差はサイズとビルド量である。

この構成では P は「無い」のが正常であって、縮退先ではない。`--compiled-only` は
「全部コンパイル済みで走った」の意味を保つ必要があるので、織り込みに失敗した body には
poison dispatcher を据える (`@noinline` body は従来どおり除外)。これは実行時コストゼロの
ゲートであって、pool の代わりの受け皿ではない。

L が無い環境 (wasm / `--build` / x86-64 以外) は従来どおり P で焼く。

**撤回**: 2026-09-06 にはここに「`all` は L1i miss 9×・分岐ミス +47% で cycles +12.7% (net 負)」と
書いていた。負荷のかかった手元機での測定で、sp4 では再現しない。hot を既定に選んだ理由は
「all が遅いから」ではなく、起動コストと常駐量である。

ループ内の穴は `movabs` を毎回再マテリアライズ (asm はループ外へ出ない) ので pool の `P[k]`
再ロードと命令数は同じで、効くのは D miss の多い大きな body。インスタンス化は同形 body の
SD 共有 (I キャッシュ共用) を失う。

### 7.7.5 織り込み失敗時にトランポリンが残るバグ (2026-09-08、修正済み)

`first` / `second` のトランポリンは「一度きり」の前提で、`n->head.dispatcher` を
`orig` に戻してから `astro_cs_instantiate` を呼ぶ。ところが**呼び出しキャッシュ**
(fat inline cache / call cache) は `body->head.dispatcher` を**複製して持つ**ので、
ノードの dispatcher を書き換えただけでは既存のキャッシュはトランポリンを指したまま
になる。これを無効化するのが `korb_dispatchers_swapped()` だが、これを
**織り込み成功時にしか呼んでいなかった**。

結果、織り込みに失敗する body は毎回トランポリンに再入し、その度に
`astro_cs_instantiate` → `astro_ld_obj_open` (`op/<SD>.o` の open 2 回) を実行する。
`class` を定義する小さなプログラム (32,000 回ループ) で:

| | 実行時間 | `first: … failed` |
|---|---|---|
| L (ローダのみストア) | 0.04 s | 0 |
| P (pool ストア) 修正前 | **0.20 s** | **32,003** ← ループ回数と一致 |
| P (pool ストア) 修正後 | 0.04 s | 4 |
| インタプリタ | 0.03 s | — |

L では織り込みが必ず成功するので 0 件、つまり**この不具合は P 構成でしか出ない**。
「AOT にすると遅くなる」形で出るので性能バグとして質が悪い。

修正は 2 点 (`sample/koruby_precise/main.c`):

- `korb_dispatchers_swapped()` を**無条件**に呼ぶ。トランポリンは成功・失敗に
  関わらず外れているので、キャッシュはどちらでも stale である。失敗した body の
  分だけ bump が増えるが、それは壊れていた経路の数と同じで無視できる。
- poison の条件から `astro_cs_is_loader_only()` を外し、**戻した dispatcher が
  インタプリタ既定かどうか**で判断する。ローダのみ判定はプロセス単位 (preload
  ストアの marker が決める) なので、pool な `code_store` + ローダのみな
  `preload_store` という混在構成で、pool SD を持つ body まで poison していた
  (`--compiled-only` が誤って abort する)。

**教訓**: dispatcher を複製して持つキャッシュがある以上、「ノードの dispatcher を
書き換える」コードは成功パスだけでなく**全ての経路で**キャッシュを無効化しないと
いけない。ワンショットのトランポリンは、外し損ねるとワンショットでなくなる。

### 7.7.2 穴の値の作り方 — 記述子 + walker (2026-09-06 → 09-07)

穴の値を作るのは 1 箇所だけで、**pool 経路とローダ経路がそれを共有**している。pool は
その出力を表に実体化して実行のたびに引き、ローダは織り込むときに 1 回読んで即値にする。

- (2026-12-03 改) `op/<SD>.o` は記述子を自分の節 `.astro_desc` に持ち、ローダは読んだ .o から
  記述子を取る (インスタンスには写さない)。以下は改める前の記録。
- **`op/` (patch ビルド) には値の作り手を出さない** (`-DASTRO_SD_NO_DESC`)。ローダは `all.so` 側から
  値を得るので、patch オブジェクトに入れるとインスタンスごとに**使われないものを複製**する
  ことになる。落とした結果 optcarrot で all 15650 → 14641 KB (−6.4%)、hot 233 → 215 KB (−7.7%)。
- **ローダは pool 配列に依存しない**。`n->head.pool` があればそれを、無ければ同じ記述子を
  スクラッチバッファに展開して使う。これで「表を作らずローダだけ」という構成が選べる。
  `ASTRO_LD_SCRATCH=1` で常にスクラッチ経路を通し、両者が一致することをテストしている
  (異常系 10 ケース・optcarrot・DOOM とも同一結果)。
- **どの値を穴にするかはノードの形の性質**なので、SD ごとの専用関数は要らない。SPECIALIZE は
  木の辿り方を**バイトコードの記述子**として出し、ランタイムの walker 1 本がそれを任意の
  同形ノードに対して再生する。生成物から `SD_<h>_fill()` と `SD_<h>_pool()` が消え、
  `const uint8_t SD_<h>_desc[]` (データ) だけが残る。

  ops は `EMIT off,size` / `ADDR off` / `DOWN off` / `EMIT_AT off,i` / `DOWN_AT off,i` / `UP` / `END`。
  先頭に穴数 (4B) と **DOWN の最大深さ** (2B) を置き、walker はそれでノードスタックを取る。
  オフセットと大きさは生成コード側の `offsetof` / `sizeof` で出すので、レイアウトを人が
  書き写す箇所は無い。inline した子の記述子は親のバイト列に**そのまま埋め込む**ので、
  public な SD は部分木ぜんぶを 1 本の平坦なプログラムとして持ち、記述子どうしの
  相互参照 (= 再配置) は無い。

  **2026-09-06 にはこの案を見送っていた**: 得は `all.so` の 306 KB が 110〜220 KB のデータに
  なるだけで、番号付けの真実が 2 箇所に分かれる危険に見合わないと書いた。撤回する。
  穴の番号は「記述子のストリーム順 = walker の `k` の順」で 1 箇所に閉じ、専用関数と
  そのテキストを持ち回る必要が無くなる方が構造として素直だった。optcarrot の 502 SD で
  記述子は計 184 KB。

### 7.7.1 ローダの位置づけと arch backend の切り分け

普通のローダは、モジュールを 1 回マップするときに**シンボル表**から再配置を解決する。ここでの
ローダは、**同じオブジェクトを AST ノードごとに 1 つずつ実体化し、そのノードの実行時状態から
再配置を解決する** — 値は pool が既に集めてある穴の中身 (intern 済み ID、inline cache の
アドレス、子 NODE のポインタ) で、どれもコンパイル時には存在しない。**ノードがシンボル表**であり、
共有テンプレートの私的コピーにノードの実行時情報を織り込む (node weaving)、というのがこの経路の
性格である。

命令セットに触る部分は `runtime/loader/arch_<isa>.h` に閉じ込め、`runtime/loader/arch.h` が契約を持つ。
それ以外 (ELF 読み・arena・シンボル解決・hot 方針・異常系) は `runtime/astro_loader.c` 側で共有する。

backend が用意するもの:

| | 中身 |
|---|---|
| コンパイル側 | `ASTRO_ARCH_HOLE_IMM(k)` — 穴 k を、**他の穴から導出されない**形の即値にする。`ASTRO_ARCH_CFLAGS` — その形が再配置として残るビルドフラグ (code model / PIC / jump table) |
| ロード側 | `ASTRO_ARCH_ELF_MACHINE`、`astro_arch_reloc_width/needs_got/apply`、`ASTRO_ARCH_ARENA_LO/HI` (コード模型が要求するアドレス窓)、`astro_arch_sync_icache` |

`ASTRO_ARCH_SUPPORTED 0` の backend (`arch_none.h`、現状の `arch_aarch64.h`) では `op/` を作らず
`astro_cs_instantiate` が常に false を返し、**全 body が pool 経路のまま**動く。x86-64 機でも
`-DASTRO_ARCH_FORCE_NONE` でその状態を再現でき、新 arch の出発点をそのまま試せる
(検証済み: ビルド成功、`op/` 0 個、`KORUBY_INSTANTIATE=all` で 0 instances / 0 failed、出力一致)。

`arch_aarch64.h` は未実装だが、必要な調査結果 (MOVZ+MOVK 4 本に分かれる `_MOVW_UABS_G*`、
BL の ±128MB と ADRP+LDR による GOT 経由、ADRP+ADD は ±4GB なのでアドレス窓不要、
**i-cache は非コヒーレントなので `astro_arch_sync_icache` の実装が必須**) をヘッダに書いてある。

### 7.8 実装状況 (2026-09-06): pool 経路 = 実装済み、ローダ経路 = spike (§7.7)

実装箇所: `lib/astrogen.rb` (`Node.pool_mode?` / `Operand#hole?` / `hole_arg` /
`child_call_emitter` / `sd_pool_*`)、`runtime/astro_hole.h` (`astro_hole_t`、`HOLE_*`、
`ASTRO_POOL_PARAM`)、`runtime/astro_node.c` (`astro_hole_alloc` / `astro_hole_sub` /
`astro_hole_emit_desc`、`--build` builder 末尾の pool attach)、`runtime/astro_code_store.c`
(dedup 表に穴数、`astro_hole_walk`、`astro_cs_load` が `SD_<h>_desc` を dlsym して
`astro_cs_pool_attach`、store format salt)。koruby_precise: `node.h` の NodeHead に `pool` / `nholes` と
`ASTRO_NODEHEAD_POOL`、`koruby_gen.rb` は `pool_mode?` (`KORUBY_POOL=0` で従来出力) と
`hole?` の宣言、SD 出力の上書きを pool 対応。opt-in しないサンプルの生成物は不変
(node_alloc.c の `#ifdef ASTRO_NODEHEAD_POOL` 初期化だけ増える)。

上の設計 (7.2〜7.4) からの差分:

- **穴番号は SD (subtree) ごとに 0 起点の相対番号**。親は子 SD を `P + off` で呼び、
  親の記述子は子の記述子を `DOWN` … `UP` で挟んでそのまま取り込む。同じ形の inline SD が
  1 ファイル内で dedup されても同じテキストで済む (絶対番号だと親ごとに別テキスト)。
  子の穴数は `n->head.nholes` (SPECIALIZE 時、dedup hit でも表から復元)。
- inline SD は `(CTX *, NODE *, VALUE *, ASTRO_POOL_PARAM)` の 4 引数。public SD は
  呼び出し規約据え置きで、先頭で `P = n->head.pool` を 1 回読む。
- lazy 子 (`NODE *` operand、`EVAL_ARG`) は SD TU (`ASTRO_SD_POOL`) では
  `ASTRO_LAZY_PARAM(x)` = (SD 関数ポインタ, `x_pool`) の対で受け、`EVAL_ARG` が
  `(c, n, slots, x_pool)` で呼ぶ。no_inline 子 (cycle break / `@noinline` kind) は
  `astro_sd_indirect` (runtime dispatcher へ橋渡し、pool 引数は NULL)。interp TU は従来どおり
  (`node_eval.c` はマクロで両 TU に対応)。
- `SD_<h>_HOLES` / 穴の種類表 / 生成関数は出さず、`const uint8_t SD_<h>_desc[]` 1 本に
  集約 (§7.7.2)。ローダ経路の穴種別は `.o` の再配置種別 (R_X86_64_32 = u32 /
  R_X86_64_64 = ptr) で判る。
- pool 要素は `unsigned long long` (LP64 では VALUE = long と TBAA が別クラスなので slot
  store が `P[k]` の再ロードを強制しない。wasm32 でも 64 bit)。
- 旧 (pool 前) の code_store は hash 一致で再利用されるので、store の version に format
  salt を混ぜて自動で消す (koruby の program store は version 0 だったため)。
- `line` operand: koruby の多くの body は `(void)line` して slow path で `n->u.X.line` を
  読む (fast path に値を抱えない既存方針) ので、その穴は埋まるが読まれない (1 語の無駄、
  実行コスト無し)。
- 罠: SD を `-O3` で焼くと SLP ベクトル化が staged slot への scalar store 2 本を 16B
  load にまとめ、store-forwarding が失敗して 3× 遅くなる形が pool 経路で顕在化した
  (nested_loop)。koruby は SD CFLAGS に `-fno-tree-slp-vectorize` (`docs/perf.md` §4.10)。

結果 (sp4, optcarrot 180 frames AOT, 3 round 交互, YJIT 対照 295〜300 で不変):
**172 → 206 fps (+19.7%)**。ローカル `perf stat -r 3`: 命令数 −1.1%、cycles −13.5%、
**L1d miss 396M → 148M (−63%)**、L1i miss 2.0M → 1.7M。即値 bake 実験 (+10.6%) を超えたのは
ic / 子 NODE* まで密な表に載り、SD の複製 (I キャッシュ) が無いため。microbench 53 本は
15 本 ≥3% 速く (send 0.56 / fannkuch 0.73 / hashiter 0.89 / while 0.89)、4 本 ≥3% 遅い
(casewhen 1.09 / aryidx 1.05 / fib 1.04 / ivar 1.04)。詳細は
`sample/koruby_precise/docs/copy_and_patch.md` と
`~/ruby/src/trials/2026-09-06-koruby-precise-perf/` (経路 P)。

## 8. ロード戦略 — loader-only の既定構成 (2026-12-03)

焼いたコード (SD) をプロセスがどう見つけ、どう読み込むか。対象は**ローダのある環境の既定構成**
(loader-only、x86-64)。pool 構成 (wasm / `--build` / ローダ無しの arch) は §7、loader-only の経緯は §7.7.4。
計測の元は `~/ruby/src/trials/2026-12-03-koruby-dlopen-index-cost/` と `.../2026-12-03-koruby-allso-gnuhash/`。

### 8.1 要点

| 問い | 答え | どこで |
|---|---|---|
| この形 (hash) は焼いてあるか | `all.so` の **DT_GNU_HASH を直接引く** (表を作らない) | `astro_cs_handle_sym` / `astro_cs_gnuhash_find` |
| 機械語はどこにあるか | `op/SD_<h>.o` (1 形 1 ファイル) | `astro_ld_obj_open` |
| 穴の記述子はどこにあるか | 同じ `op/SD_<h>.o` の `.astro_desc` 節 | `astro_ld_obj_desc` |
| いつ読むか | その body が**初めてディスパッチされたとき** (`KORUBY_INSTANTIATE=first`) | koruby `main.c` |
| どこに置くか | memfd の arena にノードごとに写し、ノードの値で再配置 (copy-and-patch) | `astro_cs_instantiate` |

`all.so` は「何が焼いてあるか」の**名前の表だけ**で、コードもデータも持たない。

### 8.2 ストアの形

```
code_store/
  c/SD_<h>.c         生成した C
  op/SD_<h>.o        機械語 + .astro_desc 節 (記述子)。-DASTRO_SD_PATCH
  all.so             名前だけ: SD_<h>_desc (値 1 の絶対記号) と astro_cs_names_only
  loader_only        この形のストアであることの印
```

- `all.so` は生成したリンカスクリプト (`SD_<h>_desc = 1;` の並び) と空の `.o` からリンクする。
  リンク: `-shared -nostdlib -s -Wl,-z,noseparate-code -Wl,--hash-style=gnu`。
- `op/` を作ってから `all.so` をリンクするので、名前があれば `.o` もある。
- 名前は `SD_<h>` でなく `SD_<h>_desc`。`SD_<h>` があると「関数として束縛できる」(pool 構成) と読まれるため。
- 大きさ (prelude の 5,657 名): 3,322,736 → 324,368 バイト。内訳は §8.5。

### 8.3 起動から実行まで

1. `astro_cs_init` / `astro_cs_set_preload`: プログラムの `code_store/all.so` と prelude の `preload_store/all.so` を
   `dlopen(RTLD_LAZY)`。名前だけの .so は再配置がほぼ無く、温かいときで約 60 µs (大きさによらない)。
2. ノードを作るとき `astro_cs_load`: `PGSD_<Hopt>` (PG の索引にあれば) → `SD_<Horg>` の順に、
   プログラムの `all.so` → preload の `all.so` で名前を引く。あれば名前を結び `is_specialized` を立てるが、
   dispatcher は**インタプリタのまま**。pool も作らない。
3. その body が初めて走るとき、一度きりのトランポリンが `astro_cs_instantiate` を呼ぶ:
   `op/<SD>.o` を読む (プログラムの store → 無ければ preload の store) → `.astro_desc` から記述子を取り、
   ノードを辿って穴の値を作る → `.text` 等を arena に写して再配置 → dispatcher を差し替え。
   `.astro_desc` は arena に写さない。読んだ `.o` はすぐ捨てる (同じ形の再利用は 1.1 回/形で、残す得が無い)。
4. 一度も走らない body は何も読まない。

### 8.4 引く仕組みと、その費用

#### 8.4.1 GNU hash を直接引く

リンカが作る `DT_GNU_HASH` (bloom → bucket → chain) を、`dlinfo(RTLD_DI_LINKMAP)` で得た `.dynamic` から辿る。
glibc の `dlsym` も同じ表を辿るので形式の追加は無い。局所・hidden 記号は飛ばし、`SHN_ABS` は値をそのまま返す。
`DT_GNU_HASH` が無い .so と `ASTRO_CS_NO_SYMIDX=1` は `dlsym` に落ちる (検査用)。

1 回あたり (sp4、ns、時計の約 20 ns を含む):

| | prelude 無い | prelude ある | railsbench 無い | railsbench ある |
|---|---|---|---|---|
| `dlsym` | 90 | 60 | 90〜140 | 80〜150 |
| 起動時に作っていた koruby の表 (廃止) | 40〜50 | 40 | 50 | 60 |
| GNU hash を直接 | 30 | 40 | 30 | 60 |

「無い」は bloom でほぼ即座に落ちる。廃止した表は起動時に全記号を写し直しており (1 記号約 45 ns:
prelude 0.3 ms、railsbench 6.4 万記号で 3 ms)、直接引けばその費用が丸ごと無くなる。

#### 8.4.2 1 形ずつ読む費用 (sp4、温かいとき、300 形の中央値)

| | µs |
|---|---|
| `op/<SD>.o` を読んで ELF を解析 (記述子込み) | 4.4 |
| 同じ形を 1 本ずつ `.so` にして `dlopen` + `dlsym` | 27 |
| 無い `<SD>.o` を `open` (ENOENT、初めての名前) | 5.0 |
| 同 (2 度目、否定 dentry が効く) | 1.4 |
| 無いパスの `.so` を `dlopen` | 1.9 |

### 8.5 採らなかったもの

- **起動時に記号表を自前のハッシュ表へ写す** (f5e0f7947 〜 2026-12-03): 引く速さは GNU hash の直接引きと同じで、
  写す費用だけが残る。廃止。
- **記述子を `all.so` に入れる** (`od/` を `-DASTRO_SD_DESC_ONLY` でコンパイルしてリンク): 記述子は `.o` を読むときに
  どうせ手元にあり、`.o` から取っても 4.4 µs のまま (300/300 形でバイト列一致、記述子の節に再配置 0)。
  `all.so` が 10 倍になり、焼きも遅い。廃止。
- **形ごとの `.so`**: `dlopen` が `.o` の読みの約 6 倍、焼くたびにリンクも要る。
- **ファイルの有無で「焼いてあるか」を決める**: 「無い」が 5 µs と、表で引く 0.01〜0.04 µs より 2 桁遅い。
  起動時の store は必ず表で引く。
- **別形式の索引ファイル (bloom filter・trie)**: 1 回引く速さは GNU hash と数 ns〜数十 ns しか違わない。bloom は
  1% の偽陽性で 1 名約 10 ビット (railsbench で約 80 KB)。GNU hash は bloom を前段に持っている。
- **`all.so` をさらに縮める候補**:

  | 手 (prelude 5,657 名) | バイト |
  |---|---|
  | 記述子入り (以前) | 3,322,736 |
  | 名前だけ | 642,512 |
  | `DT_HASH` を落とす (`--hash-style=gnu`) | 605,584 |
  | `.symtab` を strip (`-s`) | 328,464 |
  | ページ境界の詰め物をやめる (`-z noseparate-code`) — **採用** | 324,368 |
  | `_desc` を外す — 見送り (関数名と区別できなくなる) | 295,696 |
  | 名前を C ファイルで生成 — 不採用 (少し大きく、リンクが 2 倍遅い) | — |

### 8.6 JIT との関係 ([idea_jit.md](./idea_jit.md))

- JIT で焼いたものは JIT server からの Compiled 通知で届くので、「あるか」を `all.so` に聞く必要は無い。
  インタプリタは届いた `x.o` を §8.3 の 3 と同じ手順で読む。`all.so` は起動時に焼いてあった分の名前表で、`x.o` の読みとは独立。
- 別プロセスが後から焼いたものは起動時の `all.so` には無い。それは L1 への query で知る。
- idea_jit.md §4 の「ローカルは `<hash>.so`」は、作るときに記述子入りの `.o` に直す (§8.5 の形ごとの `.so` を参照)。

### 8.7 残っていること

- B (記述子を `.o` へ) と C (`all.so` を名前だけ) で `p 1` の命令数が 191.18M → 189.04M に減った内訳は見ていない。
- 起動 1 回で「焼いてあるか」を何回引き、何回「無い」か は数えていない。
- 大きな store (railsbench) で A (直接引き) の時間の効果 (見積もり約 3 ms) は測っていない。
