# ASTro サンプル横断分析

ASTro リポジトリ配下の `sample/*` を **言語特性** と **そこから導かれる
node.def 構成** を中心に横断分析した文書。各サンプル個別の詳細は
`sample/<lang>/README.md` および `sample/<lang>/docs/{done,todo,perf,runtime}.md`
を参照。本書は「27 サンプル並べて何が分かるか」を整理する
(汎用言語 23 + DSL 4 種: 正規表現の `astrogre`、JSON フィルタの `nuq`、
JSON Schema の `arjsv`、CEL の `arcel`)。サンプルのうち 3 つ
(`baruby` / `baruby_precise` / `arawk`) は本書他セクションで GC・テキスト
処理側の観点で追記しているが、§3 の node.def 構成パターン軸では
既存サンプルでカバーされる類型に乗るため新規パターンは増やしていない。

§6 でサンプルバイナリの **コマンドラインオプション** を横断比較、
§7 で各サンプルの `docs/perf.md` から **定量的な性能まとめ** を出し、
最後の §8 で、これだけサンプルが揃ったところで見えてきた
**ASTro フレームワーク自身の Pros / Cons** をまとめる。

> **2026-12-06 の注**: 本文は 2026-05 末の 27 サンプル時点のもの。その後:
> - `sample/koruby` は 2026-12-05 に koruby_precise を改名したもの (slots ABI の v2 + precise moving GC)。
>   §3 以降の `koruby` の記述 (libgc・node 数 119・CLI・optcarrot の数字など) は **旧 koruby** の話で、
>   旧 koruby は `sample/cokoruby/backup/koruby/` に退避した。§1 / §2 の `koruby` の行だけ今のものに直した。
> - 本書に無い sample: `ascheme_precise` (ascheme を precise GC framework に移したもの。§1 / §2 に行を足した)、
>   `cokoruby` (計画中 2026-12-05: koruby を保守的 GC で作り、正確な GC と比べる)。
> - precise GC の backend は 15 個 (`copy_gen_inc` と `copy_scramble` は廃止。[gc_runtime.md](./gc_runtime.md))。
> - 今のサンプル一覧はリポジトリ直下の `CLAUDE.md`。

---

## 1. 言語ラインナップ

サンプルが扱うソース言語の系統と、その規模感を 1 表で。

| sample | 元言語 | パラダイム | 静/動 | 数値 | 備考 |
|---|---|---|---|---|---|
| `calc` | (独自) | 算術式のみ | — | int32 | end-to-end 最小デモ (6 ノード) |
| `abc` | POSIX/GNU bc | 電卓, 動的 | — | **任意精度十進** (GMP 仮数 + scale) | 変数 / 配列 / 関数 (動的スコープ) / `if`-`while`-`for` / `ibase`-`obase` / **LSB-tag fixnum** + libgc、`bc` と差分テスト 5,500+ |
| `pascalast` | Pascal | 命令型, 静的 | 静 | int+real+set | record / 1D・2D 配列 / file I/O / try/except / OOP |
| `naruby` | Ruby サブセット | 命令型, 動的 | 動 (整数のみ) | int64 | **論文評価用** — 1 バイナリで 4 モード切替 |
| `baruby` | Ruby サブセット | 命令型, 動的 | 動 | int64 + Array + String | naruby fork + libgc、 **統一 GC framework testbed の最初の対象** (LSB-tagged VALUE / parse-time method desugar) |
| `baruby_precise` | Ruby サブセット | 命令型, 動的 | 動 | int64 + Array + String | baruby fork + **precise rooting (sp[] spill)** + framework GC `runtime/precise_gc/` の **15 種類の backend** を `make GC=<name>` で切替えて比較する testbed (iter 74 で sample から framework に extract) |
| `abruby` | Ruby サブセット | OO, 動的 | 動 | CRuby 互換 | **CRuby C 拡張** (VALUE / Prism / GC を流用) |
| `koruby` | Ruby | OO, 動的 | 動 | CRuby 互換 | 2026-12-05 に koruby_precise から改名。slots ABI (v2) + **precise moving GC** (既定 `copy_gen`)、CRuby drop-in が目標。optcarrot は CRuby と checksum 一致 (`sample/koruby/README.md`)。旧 koruby (libgc) は `sample/cokoruby/backup/koruby/` |
| `aforth` | Forth | スタックマシン, 静的 | 動 (cell 単位) | int64 | **すべての word (組み込み + ユーザ定義) が AST NODE** — 伝統的な threaded code を使わず ASTro 流に AST で表現 |
| `ascheme` | R5RS Scheme | 関数型 | 動 | 完全数値タワー (GMP 含む) | call/cc, multi-value, port, 完全な末尾呼出最適化 |
| `ascheme_precise` | R5RS Scheme | 関数型 | 動 | (ascheme と同じ) | ascheme fork、libgc → precise GC framework (`runtime/precise_gc/`) に移したもの |
| `asom` | SOM (Smalltalk) | 純 OO, 動的 | 動 | int+double+bignum | AreWeFastYet 16 本完走 / SOM TestSuite 100% |
| `astocaml` | OCaml サブセット | 関数型, 静的 | 静 | int+float | variant / record / class / module / lazy / 末尾呼出最適化 |
| `asml` | Standard ML サブセット | 関数型, 静的 | 静 | int+real | **HM full** (Algorithm W + value restriction) / datatype / record / pattern match / **型駆動 dispatcher 特殊化** / SML/NJ v110.79 比 fib AOT 1.8×, strcat 2.7× 速 |
| `ancaml` | MinCaml (単相 ML サブセット) | 関数型, 静的 | 静 | int + boxed float | **単相 HM 型推論** (破壊的単一化, 未解決変数は int に default) / de Bruijn `(depth,idx)` フレーム / 末尾呼出最適化 (トランポリン) + leaf フレーム alloca / `ocaml` と差分テスト (AOT fib は OCaml bytecode 超え)。**別実装リファレンス + `ANCAML=` ハーネス**同梱。**An\* シリーズ** (ASTro Nutshell) |
| `astr` | R サブセット | 関数型, ベクタ | 動 | int+double+vec+str | tagged VALUE + libgc + ベクタ broadcast |
| `arawk` | POSIX awk サブセット (regex 除く) | スクリプト, テキスト処理 | 動 | fixnum + double + 文字列 | UTF-8 codepoint / BEGIN/END/pattern-action / 6 形態 `getline` / `printf` 全書式 / 連想配列 / lazy field strnum / chunked input |
| `luastro` | Lua 5.4 | 命令型, 動的 | 動 | int + float | metatable / coroutine (ucontext) / weak table / `__gc` |
| `pystro` | Python 3 サブセット | OO, 動的 | 動 | int + GMP bignum + float | class / try-except / for-in / f-string / lambda |
| `jstro` | JavaScript (ES2023+) | OO, 動的 | 動 | small integer (SMI) + inline flonum | **V8 風 hidden class + inline cache (IC)**, Map/Set/Symbol/Proxy/Promise(sync) |
| `anlox` | Lox (Crafting Interpreters) | OO, 動的 | 動 | boxed double + str/closure/class/instance | パース時 resolver で local を `(depth,slot)` 解決 / 単一継承クラス + this/super + bound method / `// expect:` 自己完結テスト。**An\* シリーズ** (ASTro Nutshell) |
| `castro` | C サブセット | 命令型, 静的 | 静 | int64 / double / pointer | tree-sitter-c で型解決 → 1 slot=8byte レイアウト |
| `anpy` | ChocoPy (静的型 Python 3.6) | OO, 静的 | 静 | tagged immediate int + None/bool + heap | **静的型検査器**（適合/代入互換/join + §5.2 規則）、単一継承クラス + 動的ディスパッチ、`global`/`nonlocal` クロージャ、`python3` と差分テスト。**別実装向け実装リファレンス + `ANPY=` で差し込める実装非依存ハーネス**同梱 |
| `wastro` | WebAssembly 1.0+ | スタックマシン, 静的 | 静 | i32/i64/f32/f64 | WAT/WASM 両対応 / spec-test ハーネス |
| `astrogre` | (Onigmo 互換 regex) | DSL — 正規表現 | — | — | **マッチエンジン自体が AST**、`are` grep CLI 付属 |
| `nuq` | (jq 1.7 互換) | DSL — JSON フィルタ | — | tagged fixnum + `nuq_obj` | pipe / comma fan-out / `try-catch` / `reduce` / `foreach` / module / call-by-name / 70+ builtin、jq 1.7 公式 524/526 |
| `arjsv` | (JSON Schema draft-07 / 2020-12) | DSL — 検証器 | — | CRuby `VALUE` | **CRuby C 拡張**、スキーマ → AST → SD で per-validation がアロケーションフリー |
| `arcel` | (CEL / Common Expression Language) | DSL — predicate | — | tagged-union 16B | **standalone**、cel-go/cel-cpp の dropin 代替、conformance 808/808、AOT で cel-cpp の geomean 14× / 最大 42× |

パラダイム軸での広がり:
- **教育用最小 / 電卓**: `calc` / `abc`
- **命令型 (古典)**: `pascalast` / `castro`
- **動的言語のメインストリーム**: `naruby` / `baruby` / `baruby_precise` / `abruby` / `koruby` / `luastro` / `pystro` / `jstro` / `anlox`
- **関数型**: `ascheme` / `astocaml` / `asml` / `ancaml`
- **OO 純化**: `asom`
- **データ解析 / テキスト処理**: `astr` / `arawk`
- **スタックマシン**: `aforth` / `wastro`
- **DSL / エンジン応用**: `astrogre` / `nuq` / `arjsv` / `arcel`

Ruby サブセット系には階層がある:
- `naruby` (32 nodes, 整数のみ) ← 論文評価ベース
- `baruby` (52 nodes, +Array/String/libgc) ← GC testbed の最初の対象
- `baruby_precise` (52 nodes, +precise rooting + 15 種類の framework GC (runtime/precise_gc/)) ← GC algorithm 比較 testbed
- `abruby` (107 nodes) ← CRuby C 拡張、CRuby のサブセット
- `koruby` (180 nodes、2026-12-06) ← precise GC で CRuby drop-in を目指す主力。旧 koruby (libgc、120 nodes) は `sample/cokoruby/backup/koruby/`

`baruby` / `baruby_precise` は GC framework 試作のために naruby から
派生したペア。 言語仕様 (`spec.md`) と AST レイアウト (`node.def`) は同一で、
**ランタイムが触れない部分 (GC backend / rooting / WB / sp threading) のみ
が違う**。 `baruby` が conservative libgc、 `baruby_precise` が precise +
moving + 15-way GC switch、 という pair-of-testbeds 構造。

直交する軸として **型システム** で切ると:
- **静的型** (parser-time に型確定 / または HM 推論): `pascalast` / `castro` / `astocaml` / `asml` / `ancaml` / `wastro` / `anpy`
- **動的型**: 動的言語勢 8 つ (`naruby` / `baruby` / `baruby_precise` / `abruby` / `koruby` / `luastro` / `pystro` / `jstro`) + Scheme + Smalltalk + R + awk + Forth (cell 単位 untyped)
- **型なし / DSL**: `calc` / `abc` / `astrogre` / `nuq` / `arjsv` / `arcel`

静的型 4 つはそれぞれ違う方向 — Pascal (古典手続き型 + variant record),
C (低レベル ABI + ポインタ), OCaml (Hindley-Milner + variant + class),
Wasm (型付きスタックマシン) — を扱っており、§3.1 で見るように
**node.def 上の算術ノード分裂パターン** が型ごとに異なる形で揃う。

「ツリー解釈による言語実装フレームワーク」という前提に対して、
**スタックマシン (aforth/wastro) と DSL 応用 (astrogre)** が乗ったのが面白い。
特に astrogre は「regex のマッチング過程そのものを AST にして、外側の
スキャンループも 1 つのノードに包んで特化器でひとまとめに焼く」という、
ASTro が想定外でも嵌まる例になっている。

---

## 2. node.def 規模 と コードボリューム

| sample | NODE_DEF 数 | node.def 行数 |
|---|---:|---:|
| `calc`           |   6 |    36 |
| `naruby`         |  32 |   479 |
| `ancaml`         |  38 |   495 |
| `anlox`          |  38 |   377 |
| `abc`            |  40 |   361 |
| `anpy`           |  41 |   361 |
| `astr`           |  46 |   578 |
| `arjsv`          |  47 |   971 |
| `baruby`         |  52 |   751 |
| `baruby_precise` |  52 |   768 |
| `astrogre`       |  53 | 1,612 |
| `ascheme`        |  54 |   778 |
| `ascheme_precise` |  56 | 1,206 |
| `arcel`          |  57 |   761 |
| `aforth`         |  68 |   639 |
| `luastro`        |  74 | 1,448 |
| `asom`           |  80 | 1,262 |
| `asml`           |  85 |   956 |
| `astocaml`       |  91 | 1,196 |
| `pystro`         |  95 | 2,165 |
| `castro`         | 101 | 1,019 |
| `jstro`          | 101 | 1,991 |
| `abruby`         | 107 | 3,910 |
| `arawk`          | 115 | 1,447 |
| `pascalast`      | 159 | 1,968 |
| `koruby`         | 180 | 5,407 |
| `nuq`            | 209 | 2,763 |
| `wastro`         | 212 | 2,032 |

(C コード行数とテスト/ベンチ件数はサンプルごとに発展しているので
ここでは追わない — `sample/<lang>/docs/` を見るのが正確。
node.def 数値だけ保守する。`koruby` / `ascheme_precise` の行は 2026-12-06 に
`grep -c '^NODE_DEF' node.def` と `wc -l node.def` で取った。他の行は 2026-05 末の値のまま。
旧 koruby (`sample/cokoruby/backup/koruby/node.def`) は同じ数え方で 120 / 2,847。)

観察:
- **「ノード数 ≒ 言語の表現力」ではない**。動的言語は call/算術を 1 つに
  畳む傾向にあり (`naruby` の 32 ノードで Ruby サブセットが書ける)、
  逆に静的型 (`pascalast`, `wastro`) や型ごとに per-op を持つ
  バイトコード写経 (`wastro`) はノード数が膨れる。
- **naruby → baruby は +20 ノード (52)**。 内訳は `node_ary_*` / `node_str_*`
  系と libgc 統合に伴う引き継ぎ補助。 言語的には Array/String 2 種類の
  値しか増えていないので、 ノード増加は線形に近い。
  **baruby → baruby_precise は ±0 (52)**。 GC backend 差し替えは
  `gc_<name>.c` と `gc.h` のみで、 node.def には触れない。
- **arawk の 115 ノードは awk の演算子数が原因ではなく builtin 数**。
  `printf` 書式 / `substr` / `index` / `split` / `sub` / `gsub` /
  `getline` 6 形態 / pipe / redirect / 32 個前後の数学/文字列 builtin
  に 1 ノードずつ振った結果。 awk 自体の文法は小さい (制御構文は
  `for` / `while` / `if` / `next` / `nextfile` で 5 個程度)。
- `pascalast` の 159 ノードは、`int / real / string / 1D 配列 /
  2D 配列 / set / file I/O / OOP / variant record` を独立に opcode 化
  したため。逆に `castro` は同じ静的型でも 101 で済む — 値が `union { i, d, p }`
  に収まり、配列もポインタ型 1 つで処理できるから。
- `wastro` 212 はほぼ wasm の opcode 表と一対一。スタックマシン
  バイトコードを「ノード = opcode」と見れば自然な数。
- `aforth` 68 ノードで C 851 行、`castro` 101 ノードで C 1,245 行と
  **実装サイズが小さい言語** が成立しているのは、ASTro が EVAL ロジック
  以外を全部生成側に持っていく結果。
- 一方 `nuq` 209 ノードのうち **149 個が `node_b_<builtin>`** という
  per-builtin ノード (jq 1.7 の `length` / `keys` / `map` / `bsearch` ...
  を個別ノード化)、残り 60 が言語構造ノード。`asom` の `send_<receiver>`
  特化や、Forth で「全 word が NODE」とした `aforth` (§3 後半) と同系統
  — DSL/builtin の数だけノードが生える。

---

## 3. node.def の構成パターン (本題)

「言語の特質」と「node.def での表現」のマッピングを軸別に整理する。

### 3.1 算術ノードの分裂 — 動的型 と 静的型 の分岐

すべての言語に「足し算」はあるが、その表現は **言語の型システム** で
ほぼ決まる。

#### (a) 単型 — `node_add(NODE *l, NODE *r)` 1 個

`calc` / `naruby` / `aforth` (Forth は cell 単位 64-bit 整数で型なし) /
`astr` (整数は fixnum タグ + libc に流す) のように、値が **実質 1 種類**
の言語ではノードも 1 つで終わる。最も素朴。`abc` も `node_add(l, r)` は
1 個で、値が任意精度十進 1 種類なのは同じ — fixnum 即値 / GMP ヒープの
二段は **ノードではなく `bc_add` ヘルパ内**で分岐するので、node.def 上は
単型のまま (cf. §4 の値表現)。`anpy` (ChocoPy) も興味深い: **静的型付き**言語なのに
node.def の `node_add` は 1 個で、`int`/`str`/`list` の分岐は `anpy_add` ヘルパ内の
runtime tag 判定で行う。型は別パスの**静的型検査器** (check.c) が担い、ノード自体は
tagged-value のまま単型。「型検査は分離、実行は dynamic-tagged」という構成。

#### (b) 静的型 — 型ごとに別ノード

`castro` の `node_add_i / node_add_d`、`pascalast` の `node_add / node_radd`、
`astocaml` の `node_add / node_add_int / node_fadd`、
`wastro` の `node_i32_add / i64_add / f32_add / f64_add` ... のように、
**parser-time に既に型が決まっている** 場合は別ノードに分ける。

`asml` は同じ「型ごとに別ノード」パターンを **HM 型推論の結果から駆動**
して採用している。parse 後の expr IR を Algorithm W で型推論し、推論済み
型情報を `lower_expr` が見て:

```
EX_BINOP(BO_ADD)  →  ALLOC_node_add_int   (operand が int 確定)
EX_BINOP(BO_LT)   →  ALLOC_node_lt_int    (両 operand が int 確定)
EX_IF             →  ALLOC_node_if_bool   (cond は常に bool 確定)
EX_UNOP(UO_NOT)   →  ALLOC_node_not_bool
```

を選択する。生成された SD は `node_add` / `node_lt` 等の generic 系を
**一切含まない** ことを `grep EVAL_node_ code_store/c/*.c` で確認できる。
parser-time 型情報なしの `astocaml` (HM-lite) と比べて、SML 流の HM full
は SD レベルでより強い特殊化を保証する。

利点: EVAL body が 1 行 (`return l + r`) になり、特化後は C コンパイラの
**SROA** (Scalar Replacement of Aggregates — struct/union/小配列を、
アドレスを取らない範囲で個別のスカラ変数に分解する最適化パス) が
各メンバを浮動小数 (xmm) / 整数 (汎用) レジスタに昇格させられる。
`wastro perf.md` が報告する mandelbrot/nbody の inner-loop 性能は
このパターンに依存。

#### (c) 動的型 — fast/slow 二段構え + IC 駆動の kind swap

ここで言う **kind swap** は、AST ノードのディスパッチャ関数ポインタを
別のノード kind のものに **その場で差し替える** 操作 (`n->head.kind = &kind_node_xxx;`
+ dispatcher 更新)。AST 構造はそのままで、評価ロジックだけが切り替わる。
動的言語の inline cache 機構の核として全動的言語サンプルが採用している。

`abruby`, `jstro`, `luastro` は値が動的型なので、parser-time には
「整数だろう」と仮置きし、ミスったら slow path にフォールバックする。

`abruby` の例 (107 ノード中 35 個が `fixnum_*` プレフィックス):

```
node_plus
node_fixnum_plus            ← parser が IC で吐く fast path
node_fixnum_plus_overflow   ← __builtin_add_overflow チェック付き
node_fixnum_plus_slow       ← Bignum 昇格 / 例外の重い経路
node_integer_plus           ← Bignum 同士
node_flonum_plus
```

`jstro` は parser 後に `node_smi`/`node_smi_add_ii`/`node_smi_lt_ii` など
の SMI 専用ノードに kind swap で置き換える (V8 の inline cache 様式)。
miss するとノード kind が `node_add` (汎用) に戻る。

`luastro` は `node_int_add_ii` (整数×整数) / `node_flt_add_ff` (float×float)
/ `node_int_arith_ii_miss` (フォールバック) の三役を **kind swap 1 命令** で
切り替える。`luastro/node.def` の `@canonical=node_int_add` 注釈で
**Merkle hash を ii / ii_miss で同一化** しているので、特化キャッシュが
共有される。

→ §3.4 「`@canonical=` の使いどころ」を参照。

#### (d) Smalltalk 流 selector-typed send

`asom` は `send_N` を **selector で再特化** してしまう独自路線:

```
node_send1                  ← 一般 1 引数 send
node_send1_intplus          ← レシーバ Integer + selector # +
node_send1_intminus
node_send1_intlt
node_send1_dblplus          ← レシーバ Double + selector # +
node_send1_arrayat          ← Array #at:
node_send2_arrayatput       ← Array #at:put:
```

(全 `send1_*` は `@canonical=node_send1`。これも §3.4。)

純粋 OO 言語では「`+` も `<` も `Array#at:` も全部 send」なので、
`send_N` ファミリを selector × 受け手型で広げて静的特化する。
**算術と添字アクセスを同じ機構に乗せる** SOM 流の特徴がそのままノード型に
表れている。

### 3.2 関数呼び出し — arity-specialized `call_N`

| 言語 | 形 |
|---|---|
| `naruby` | `call_0..3` |
| `ascheme` | `call_0..4` + `call_n` |
| `astr` | `call_0..3` + `call_n` |
| `pystro` | `call_0..3` + `call_n` |
| `pascalast` | `pcall_0..3` + `pcall_n` (+ `_baked` 変種) |
| `wastro` | `call_0..4` + `call_var` (関数 import 用 `host_call_*` も同形で 0..3+var) |
| `asom` | `send_0..8` (Smalltalk の selector arity 上限が小さいので thinner tail) |

**理由は ASTro の特化機構との相性**: 引数を NODE * オペランドとして
固定 arity で受けると、特化時に各引数評価がディスパッチャごと SD に
インライン展開される。可変引数 (`call_n`) は side-array 経由になるので
特化の利益が一段下がる。だからホットな低 arity だけ別ノードに切り出す。

`abruby` は `node_call0/1/2` + `dispatch_method_*` ヘルパで似たことを
やるが、`@canonical=node_call0` などで hash を統合し、
**動的に IC 状態 (with_block / no_block / pgo) で kind swap** している。

### 3.3 制御フロー融合 — asom と wastro の対極

#### asom の "fused if/while + pool" シリーズ

```
node_iftrue
node_iffalse
node_iftrue_iffalse         ← if-then-else
node_iffalse_iftrue
node_iftrue_pool            ← block レシーバ がリテラルブロックの場合 (#whileTrue:)
node_iftrue_iffalse_pool
node_whiletrue              / node_whiletrue_pool
node_whilefalse             / node_whilefalse_pool
node_times_repeat           / node_times_repeat_pool
node_to_do                  / node_to_do_pool
node_to_by_do               / node_to_by_do_pool
```

Smalltalk は構文レベルでは制御フローを持たない (`#ifTrue:` も
`#whileTrue:` も普通のメッセージ) ので、ナイーブに書くと 1 イテレーションで
何度も `send` が走る。asom は parser-pass で **「メッセージ送信だが
レシーバはブロックリテラル」** と検出した時、**専用ノードに lower** する。
`_pool` 接尾辞は「ブロックフレームを per-bucket free-list で再利用する」
バリアント。

#### wastro の "block / loop / br / br_if / br_table"

wasm は構造化制御 (`block/loop/if/end`) と相対 br depth でジャンプを
表現するため、`node_block`, `node_loop`, `node_br`, `node_br_if`,
`node_br_table`, `node_return` の **6 ノードで全制御フロー** が乗る。
return を持つ block は `_v` (with-value) サフィックスで分ける。

```
node_block / node_loop
node_br / node_br_v
node_br_if / node_br_if_v
node_br_table / node_br_table_v
node_return / node_return_v
node_select
```

両者の対比:
- **asom**: 制御フローを持たない言語 → parser が文脈を見て **大量の融合
  ノードに lower** する
- **wastro**: 制御フローが構造化されている言語 → ノードは少なく、
  実行時ペイロード (depth / index) で分岐先を決める

### 3.4 `@canonical=` で hash を統合 — 特化キャッシュ共有

`@canonical=other_node` 注釈は「**この変種は other_node と Merkle hash を
共有する**」というマーク。ASTro の SD コードストアはハッシュ keyed なので、
これで **kind swap で性質を切り替えても、特化バイナリを同じものを
使い回せる**。

usage の上位:
- `abruby`: 42 件 (整数/浮動小数の fast/slow 切替、call との互換)
- `asom`: 19 件 (`send_N` の receiver-type 別バリアントすべて)
- `luastro`: 10 件 (int_/flt_/_miss の三役)
- `jstro`: 3 件 (smi_add_ii ↔ add ペア)

→ **動的型言語の "型 IC" 機構の核**。ASTro の Merkle ハッシュは構造的に
同じ AST を識別するためのものだが、`@canonical` で「**論理的に同じ
構造**」のマーキングをユーザがオーバライドできるのが効く。

### 3.5 `@always_inline` / `@noinline` — 特化バイナリの形を制御

| sample | @always_inline | @noinline |
|---|---:|---:|
| `aforth`   | 22 | 4 |
| `jstro`    | 67 | 1 |
| `luastro`  | 46 | 9 |
| `wastro`   |  8 | 0 |
| `astocaml` |  0 | 11 |
| `asml`     |  0 |  7 |
| `koruby`   |  0 | 16 |
| `pystro`   |  0 | 11 |

`@always_inline` を多用するのは **個々のノードが極小** で、特化チェーンを
最後まで畳んで初めて利益が出るタイプ (Forth, JS, Lua の SMI 算術)。
逆に `@noinline` を多用するのは **メソッド境界で SD を切りたい** タイプ
(関数型: 関数本体が SD 単位、Ruby/Python: メソッド本体が SD 単位)。

このメリハリは **partial evaluation の単位選択** をユーザが node.def で
コントロールしている、という ASTro 設計の特徴がよく出ている。

### 3.6 `@ref` — IC 状態など mutable 副情報

| sample | @ref ノード数 |
|---|---:|
| `ascheme`  | 25 |
| `abruby`   | 22 |
| `naruby`   | 10 |
| `jstro`    | 10 |
| `luastro`  | 10 |
| `pystro`   |  8 |
| `astocaml` |  7 |
| `asml`     |  4 |

`@ref` は **ノード struct の inline 領域** に struct を埋め込みつつ、
EVAL にはそのアドレスを渡す (`T *foo@ref` 宣言 → struct 内は `T foo` で
領域確保、EVAL 引数は `&n->u.xxx.foo` の pointer) という持ち方をする
オプション。記憶域はノードに付随するが、**Merkle hash には 0 を寄与
させる** (per-sample の `hash_call` で `return "0" if ref?`) ので、
IC のフィールドが更新されても特化キャッシュは無効化されない。
alloc 時には `memset(0)` で初期化される。

→ ascheme の lref キャッシュ、abruby のメソッドキャッシュ、
jstro の hidden class shape ID、luastro の closure call IC など、
**「ノード自身に紐づくが、構造ハッシュからは隠したい」** mutable 副情報の
置き場として全動的言語が利用。

### 3.7 「分岐木」ではなく「継続チェーン」の AST — astrogre 一例

実は ASTro の通常ノードも `EVAL_ARG(c, child)` で次の評価先を指定して
いるので、広い意味では全部 continuation-passing と呼べる。`node_if(c, t, e)`
は「`c` を評価し、結果で `t` か `e` のどちらに継続するかを決める」と
解釈できる。

`astrogre` が特殊なのは、**AST 形が分岐木ではなく一本鎖** なところ。
正規表現 `ab` は構造的には `seq(lit("a"), lit("b"))` でも書けるが、
astrogre は parser-pass で **right-to-left lower** して

```
lit("a", next = lit("b", next = succ))
```

という **`next` ポインタ 1 本の chain** に変換する:

```
node_re_lit    (lit, next)            ← マッチしたら next を呼ぶ
node_re_dot    (next)
node_re_alt    (l, r, next)
node_re_rep    (body, min, max, greedy, next)
node_re_cap_start (id, next)
node_re_cap_end   (id, next)
node_re_succ                           ← 終端: マッチ成功
```

何が嬉しいか:
- 通常の AST だと `seq` ノードを介して 2 段降りるので、特化チェーンが
  `seq → lit → seq → lit → ...` になる
- chain 形だと `lit(next=lit(next=...))` で 1 段ずつなので、特化器が
  **next を末尾まで一気に inline** して 1 つの SD に畳める
- さらにスキャナ層 (`node_grep_search_*`) も `body` operand で chain を
  包むので、**スキャンループ自体まで同じ SD に融合** される

regex / VM dispatch / parser combinator のような「**アクション列を上から
線形に実行する**」エンジンを ASTro に乗せるときの定石。AST 木を
あえて linked-list に潰すことで、特化単位を稼ぐ。

### 3.8 typed-slot union frame — wastro 一例

`wastro/context.h` の `union wastro_slot { int32_t i32; int64_t i64;
float f32; double f64; uint64_t raw; }`。

各ローカルスロットを `union` で持ち、`node_local_get_i32` / `_i64` /
`_f32` / `_f64` で別ノードを使い分ける。

→ EVAL body は `return frame[idx].i32;` の 1 行。SD 化すると **gcc の
SROA (§3.1(b) で説明済) が各 slot を分解してネイティブ型のレジスタに
promote** する。AST 解釈なのにスタックマシン JIT 風の速度が出るのは
この構造のおかげ。

`uint64_t[]` + memcpy reinterpret では gcc の alias 解析が躊躇うことが
あるので、**union を明示する** のがポイント (`docs/perf.md §1`)。

---

## 4. 言語別「ランタイム機構」分布

ノード以外の部分。各サンプルが内製している runtime コンポーネント。

| sample | 値表現 | GC | パーサ | 特殊機構 |
|---|---|---|---|---|
| `calc` | `int64_t` | なし | 自前再帰下降パーサ | — |
| `abc` | **任意精度十進** (GMP `mpz_t` 仮数 + scale)、LSB-tag fixnum 即値 (scale 0 / 62bit) で GMP・GC 回避 | Boehm libgc (GMP limb も GC atomic に差し替え) | 自前 tokenizer + 再帰下降 | `scale` 伝播規則、`ibase`/`obase` 基数変換 (>16 は空白桁グループ)、bc 互換 68 桁行折り返し、動的スコープ関数 (退避/復元) |
| `naruby` | `int64_t` | leak | Prism (CRuby パーサ) | **L0/L1/L2 JIT デーモン** |
| `baruby` | LSB-tagged `int64` (1-bit fixnum tag) | Boehm libgc (conservative) | Prism (`./prism → ../naruby/prism`) | parse-time method desugar (OO machinery なし)、 `binary_trees` / `list_alloc` / `string_concat` / `gc_combined` / `substr_churn` / `fib_pair` の **6 つの違う GC lifecycle bench** を装備 |
| `baruby_precise` | LSB-tagged `int64` (1-bit fixnum tag) | **15 種類の GC を build-time switch** (`make GC=<name>`) — `none` / `mark` / `mark_gen` / `mark_gen_inc` / `copy` (default) / `copy_gen` / `mark_compact` / `mark_compact_gen` / `bump` / `mark_bump_gen` / `mark_freelist` / `immix` / `immix_gen` / `mark_bitmap_gen` / `mark_card_gen`。 backend 実装は `runtime/precise_gc/` に framework 化済 (iter 74)、 sample 側は context.h で `ASTRO_GC_SCAN_EDGES` macro + AroGcKind 拡張値を提供する contract | Prism (baruby と共有) | **precise rooting (`sp[]` spill)** + WB + 必要なら moving (Cheney / Immix-gen / Compact)、 backend × bench の matrix runner (`bench/matrix.rb`)、 `mark_seconds` / `reclaim_seconds` / pause histogram の per-collector 計装 |
| `abruby` | CRuby `VALUE` | CRuby GC (Ruby 拡張) | Prism (lib/abruby.rb) | Fiber / require / 完全ライブラリ |
| `koruby` | CRuby 互換 (FIXNUM/FLONUM/SYMBOL) | libgc (Boehm) | Prism | state-propagation 例外, 共有 fp closure |
| `astr` | tagged `int64` (low-bit fixnum) | libgc | 自前再帰下降パーサ | ベクタ broadcast |
| `arawk` | tagged `int64` (1-bit fixnum) + `arawk_obj` 判別共用体 | libgc | 自前 awk lexer + 再帰下降 | **lazy field strnum** (`$N` アクセス時のみ allocate)、 chunked input (`fread` 64 KB + `memchr`)、 for-in を bucket walker 直接処理 (snapshot 配列を作らない)、 UTF-8 codepoint length / substr / index (gawk と同じ `LC_CTYPE` 自動判定、 `--byte` / `--posix` で byte mode に切替) |
| `pystro` | tagged `int64` (low-bit fixnum) | libgc | 自前 lexer + parser | GMP bignum, class, try-except |
| `ascheme` | tagged `int64` | libgc | S 式 reader → 構文ツリー → AST | 完全な末尾呼出最適化トランポリン, call/cc, 多値, port |
| `astocaml` | tagged `int64` | libgc | 自前 lexer + parser | クロージャ環境チェイン, lazy, class/module |
| `asml` | tagged `int64` (low-bit fixnum) | leak (interpreter-grade) | 自前 lexer + 再帰下降 | **HM 型推論 + Algorithm W**, 推論結果駆動の dispatcher 特殊化, value restriction, 末尾呼出トランポリン |
| `ancaml` | tagged `int64` (low-bit fixnum) + boxed float | libgc | 自前 lexer + 再帰下降 | **単相 HM 型推論** (破壊的単一化), de Bruijn `(depth,idx)` フレーム解決, 末尾呼出トランポリン + leaf-frame alloca, `ocaml` 差分テスト |
| `asom` | tagged `intptr_t` | libgc | 自前再帰下降 (`asom_parse.c`) | per-bucket free-list frame pool |
| `aforth` | `int64_t` (data stack cell) | なし | 自前 tokenizer | DO-loop frame stack 並列, vars[] エリア |
| `luastro` | tagged `LuaValue` (uint64_t) | 自前 mark-sweep GC | 自前 lexer + 再帰下降 + Pratt 式パーサ | metatable, **ucontext coroutine**, weak table, `__gc` |
| `jstro` | tagged `JsValue` (uint64_t) | 自前 mark-sweep GC + safepoint | 自前 lexer + parser | **hidden class IC, shape transition, closure box** |
| `anlox` | tagged (nil/bool 小定数 + boxed double + str/closure/class/instance) | libgc | 自前 lexer + 再帰下降 + Pratt | パース時 resolver で local を `(depth,slot)` 解決, global は名前テーブル, this/super を local 化, bound method |
| `castro` | union `{i, d, p}` | leak | tree-sitter-c (Ruby 側で IR 構築) | 1 slot = 8 byte の slot メモリモデル, goto-dispatch |
| `anpy` | tagged: 即値 int + None/bool 小定数 + heap (str/list/obj/closure/class) | Boehm libgc | 自前インデント lexer + 再帰下降 | **静的型検査器** (適合/代入互換/join + §5.2 規則)、字句環境フレーム + cell 共有で `global`/`nonlocal` クロージャ、属性スロット平坦化 + メソッド表で動的ディスパッチ |
| `pascalast` | `int64_t` | libgc | 自前 lexer + parser | display 配列 (nested proc), variant record |
| `wastro` | `uint64_t` (raw bits) | leak | WAT tokenizer + 2 系統 (S 式 / stack-style) + .wasm decoder | typed slot union frame, spec-test runner |
| `astrogre` | `int64_t` (内部表現) | leak | 自前 regex parser | Aho-Corasick prefilter, Boyer-Moore-like memmem, scanner ノード |
| `nuq` | tagged fixnum + `nuq_obj` | 自前 Cheney コピーGC + per-run arena | 自前 jq lexer + parser + module 解決 | path 更新 (`..\|=F`)、線形性解析で `+= [$i]` を mutation 化、70+ builtin |
| `arjsv` | CRuby `VALUE` | CRuby GC (Ruby 拡張) | JSON Schema → AST lower (Ruby 側) | per-schema SD bake、Schema 側 consts 配列で per-call alloc 0、`json_schemer` 互換 API |
| `arcel` | tagged-union 16B (`tag` + payload) | per-eval chunked arena (再利用) + per-program bind arena | 自前 CEL lexer + recursive descent | const-list 折り畳み、value.h で hot helper を `static inline` 化 → SD で memcmp が literal cmp に固定、cel-go/cel-cpp と同形式の `eval`/`bench`/`repl` プロトコル |

注目点:
- **値表現は 4 系統**: 純 `int64`, low-bit fixnum tagged, CRuby 互換 (3-bit tag),
  `union {i, d, p}`。tagged が一番多い (動的言語の標準解)。
- **GC は libgc が主流** (6 サンプル: `baruby` / `astr` / `arawk` / `astocaml`
  / `asml` / `koruby` / `pascalast` / `pystro` / `ascheme` / `asom` のうち
  libgc 系)。**自前 mark-sweep** は luastro と jstro だけ — どちらも
  weak table / shape table のような "GC が見るべきだが conservative scan を
  逃したい" 構造を持つ言語で、自前にする動機が立つ。 **自前 Cheney コピー** は
  nuq のみ (per-run arena で短命オブジェクトをまとめてリセット)。
  **ホスト GC を借りる** のは abruby / arjsv の CRuby C 拡張勢。
  **framework GC を 15 種類まとめて build-time switch** している外れ値が
  `baruby_precise` で、 これは「GC algorithm 比較 testbed」 そのもの (§7.5
  で別途扱う)。 iter 74 で GC 本体が `runtime/precise_gc/` に extract され、
  baruby_precise は context.h で contract macro (`ASTRO_GC_SCAN_EDGES` +
  `AroGcKind` 拡張) を提供する側になった。
- **パーサ**: Prism (`naruby`, `abruby`, `koruby`) を使うのは Ruby 系
  3 つだけ。残り全部は **手書き再帰下降** か (`castro` だけ)
  **tree-sitter-c**。ASTro 自体はパーサに何の制約も置かない。
  なお `luastro` は中置式の優先順位処理に **Pratt パーサ** (Vaughan Pratt
  方式の top-down operator-precedence parsing — 各演算子トークンに左/右の
  結合力を持たせて再帰下降の中で混在させる手法、Lua 本家 `lparser.c` と
  同じやり方) を併用している。
- **特殊な runtime**: jstro の hidden class IC (V8 風)、luastro の coroutine、
  asom の frame pool、castro の slot メモリモデル、pascalast の display
  配列 ... と、**フレームワーク本体には何も入っていない言語固有機構** が
  各サンプルで自由に作れている。

---

## 5. 実行モード対応表

ASTro は plain interpreter / AOT / Profile-Guided / JIT の 4 モードを
想定するが、**全モード対応は naruby だけ** (paper の評価対象として
そう作った)。

| sample | interp | AOT (`-c`) | PG | JIT |
|---|:-:|:-:|:-:|:-:|
| `calc`           | ✓ | ✓ |   |   |
| `abc`            | ✓ | ✓ |   |   |
| `anpy`           | ✓ | ✓ |   |   |
| `naruby`         | ✓ | ✓ | ✓ | ✓ |
| `baruby`         | ✓ | ✓ | ✓ |   |
| `baruby_precise` | ✓ | △ |   |   |
| `abruby`         | ✓ | ✓ | ✓ |   |
| `koruby`         | ✓ | ✓ |   |   |
| `aforth`         | ✓ | ✓ |   |   |
| `ascheme`        | ✓ | ✓ | ✓ |   |
| `asom`           | ✓ | ✓ | ✓ |   |
| `astocaml`       | ✓ | ✓ |   |   |
| `asml`           | ✓ | ✓ |   |   |
| `astr`           | ✓ | ✓ |   |   |
| `arawk`          | ✓ | ✓ |   |   |
| `luastro`        | ✓ | ✓ | ✓ |   |
| `pystro`         | ✓ | ✓ |   |   |
| `jstro`          | ✓ | ✓ | ✓ |   |
| `castro`         | ✓ | ✓ |   |   |
| `pascalast`      | ✓ | ✓ |   |   |
| `wastro`         | ✓ | ✓ |   |   |
| `astrogre`       | ✓ | ✓ |   |   |
| `nuq`            | ✓ | ✓ |   |   |
| `arjsv`          | ✓ | ✓ |   |   |
| `arcel`          | ✓ | ✓ |   |   |

`baruby_precise` の AOT 列が △ なのは、 iter 36 で Makefile 絶対パス macro
+ `-I` extra_cflags / code_store invalidation 経由で修復済だが、 perf 計測の
正本が plain mode に固定されており AOT の matrix 数値は §7 の表に含めて
いないため (perf.md §0 の fairness contract)。

PG をやっているのは `abruby` / `ascheme` / `asom` / `luastro` / `jstro` / `naruby` / `baruby`。
JIT は `naruby` のみ (L0/L1/L2 デーモンの試作)。 `baruby` は naruby から
PG パスを引き継いだが、 fork 直後で JIT (`-j`) は未配線
(`astro_jit.c` フックは残してある — `baruby/docs/todo.md` 参照)。

→ **ASTro のキー機構 (Merkle hash 起点の AOT bake) は全サンプルが使う**
が、PG は「IC 情報を特化器に渡す」発想が必要な言語、JIT は naruby に
集中している、という分布。

---

## 6. コマンドラインオプション横断

各サンプルバイナリの実行モード切替・dump・quiet 等を横並びで見る。
**フレームワーク標準が無いのでフラグ名は割と不統一**。これも 1 つの
発見。

### 6.1 共通カテゴリ — どのフラグでどのモードに入れるか

| sample | code store 無効 | AOT bake → run | AOT bake → exit | PG bake | code store クリア | AST dump | quiet |
|---|---|---|---|---|---|---|---|
| `calc`           | `--no-compile` | (default) | — | — | — | — | `-q` |
| `abc`            | `--plain` | `--aot-compile --run` | `--aot-compile` / `--build OUT` | (`--pg-compile`) | (`make clean`) | `--disasm` | `-q` |
| `anpy`           | `--plain` | `--aot-compile --run` | `--aot-compile` / `--build OUT` | (`--pg-compile`) | (`make clean`) | `--dump-ast` | `-q` |
| `naruby`         | `-i` / `--plain` | `-c` / `--aot` / `--aot-compile-first` | `--aot-compile` | `-p` / `--pg` | `--ccs` | — | `-q` |
| `baruby`         | `-i` / `--plain` | `-c` / `--aot` / `--aot-compile-first` | `--aot-compile` | `-p` / `--pg` / `--pg-compile` | `--ccs` / `--clear-code-store` | — | `-q` |
| `baruby_precise` | `-i` / `--plain` | `-c` / `--aot` (iter 36 で修復) | — | `-p` / `--pg` | `--ccs` | — | `-q` |
| `abruby`         | `--plain` | `-c` / `--aot-compile-first` | `--aot-compile` (mode) | `-p` / `--pg` | `--clear-code-store` / `--ccs` | `--dump[=MODE]` / `-d` | (none) |
| `koruby`         | (default 起動で SD 無し) | `--aot-compile` | `-c` (= node_specialized.c 出力) | — | (env のみ) | `--dump` | `-q` |
| `aforth`         | `--no-compile` | `--aot-compile` (compile→run) | — | — | — | `--dump-ast` | `-q` |
| `ascheme`   | (default plain) | `-c` / `--compile` | — | `--pg-compile` / `--pg` | `--clear-cs` | — | `-q` |
| `asom`      | `--plain` | `-c` / `--aot-compile-first` | — | `-p` / `--pg` | (none) | `--dump-ast` | `-q` |
| `astocaml`  | `--no-compile` | `-c` / `--compile` | — | — | — | — | `-q` |
| `asml`      | `--no-compile` | `-c` / `--compile` | — | — | — | — | `-q` |
| `astr`      | `-i` / `--plain` | `-c` / `--aot` | `--aot-compile` | — | `--ccs` | `--dump-ast` | `-q` |
| `arawk`     | `-i` / `--plain` | `-c` / `--aot` | `--aot-compile` | — | `--ccs` | `--dump-ast` | (none) |
| `luastro`   | `--no-compile` | `-c` / `--aot-compile-first` | `--aot-compile` | `-p` / `--pg-compile` | — | `--dump-ast` | `-q` |
| `pystro`    | `--no-compile` | `-c` | `--aot-compile` | — | — | `--dump-ast` | `-q` |
| `jstro`     | `--no-compile` | `-c` / `--aot-compile-first` | `--aot-compile` | `-p` / `--pg-compile` (≡ `-c`) | — | `--dump` | `-q` |
| `castro`    | `--no-compile` | `-c` / `--compile-all` | — | — | — | `--dump` | `-q` |
| `pascalast` | `--no-compile` | (`-c` のみで bake、走らせない) | `-c` | — | — | `--dump-ast` | `-q` |
| `wastro`    | `--no-compile` | `-c` (compile→run) | `--aot` / `--aot-compile` | — | `--clear-cs` / `--ccs` | — | `-q` |
| `astrogre/are` | (default; opt-in `--aot`) | `--aot` | — | — | — | `--dump PATTERN` | `-q` (grep `-q`) |
| `nuq`       | `--no-compile` | (default; `code_store/all.so` を使う) | — | — | — | `--dump-ast` | `--quiet` |
| `arcel`     | `--no-compile` | (default; bench/eval/repl サブコマンド形式) | — | — | — | `--dump-ast` | `-q` |

`arjsv` は CLI を持たない CRuby C 拡張。`Arjsv.schema(...).valid?(value)` の
ライブラリ呼びで使い、`code_store/all.so` の有無で interp / AOT が自動切替。

`arcel` は cel-go / cel-cpp と互換のサブコマンド形式
(`eval -e EXPR -i JSON` / `bench -e EXPR -n N` / `repl`) を持ち、harness
からは binary を入れ替えるだけで切り替えられる。

### 6.2 命名の不統一が見える

同じ意味のフラグがサンプルごとに名前違い:

- **「code store を引かない」**:
  - `--no-compile` 系: `aforth` / `astocaml` / `castro` / `jstro` / `luastro` / `nuq` / `pascalast` / `pystro` / `wastro` / `calc` / `arcel`
  - `--plain` 系: `abruby` / `asom`
  - `-i` / `--plain` 系: `naruby` / `baruby` / `baruby_precise` / `astr` / `arawk`
  - default off: `ascheme` / `astrogre/are` (opt-in が `--aot`)
- **`-c` の意味が違う**:
  - 「bake してから run」: `naruby` / `abruby` / `ascheme` / `asom` / `astocaml` / `astr` / `luastro` / `pystro` / `jstro` / `castro` / `wastro`
  - 「bake のみで exit」: `pascalast` / `koruby` (後者は `node_specialized.c` を吐く別機構)
  - 「count マッチ件数」(grep 流): `astrogre/are`
- **`--aot-compile`** も「compile→run」(aforth) / 「compile→exit」(jstro/luastro/pystro/wastro/abruby) と分かれる
- **PG モードの呼び名**: 持っているのは 6 サンプル (abruby / ascheme / asom / luastro / jstro / naruby) だけだが、その中でも `--pg-compile` / `--pg` / `-p` のどれが alias でどれが別物かは差がある。`jstro` の `-p` は **現状 `-c` と同等の no-op** とコメントされている

これは「lib/astrogen.rb 側で標準オプションパーサを生やす」案の動機。
今は各サンプル main.c で argv loop を自前で書いていて、規約が揺れる。

### 6.3 サンプル固有オプション

各サンプルにしかない / その言語の都合で固有に増えたフラグ:

| sample | 固有オプション | 意味 |
|---|---|---|
| `naruby` | `-j` | **JIT モード** (L1 デーモンへの UDS 接続) |
| `naruby` | `-s` | static-lang モード (parse-time call resolution) |
| `naruby` | `-b` | AOT/PG どちらの bake もスキップ |
| `asom` | `-cp PATH` / `--classpath` | SOM の `.som` 検索パス |
| `asom` | `--preload=...` | bake 前に追加クラスを eager load |
| `asom` | `--pg-threshold=N` | PG bake のディスパッチ回数閾値 (env `ASOM_PG_THRESHOLD`) |
| `abruby` | `--pg-threshold=N` | 同上 (env `ABRUBY_PG_THRESHOLD`) |
| `abruby` | `--code-store=DIR` | code store 場所 (env `ABRUBY_CODE_STORE`) |
| `abruby` | `--compiled-only` | デフォルトディスパッチャに落ちたら abort |
| `abruby` | `--aot-only` | PGC index 引かず AOT のみロード |
| `abruby` | `--run` | `--aot-compile` 後に走らせるファイルを区切る |
| `astocaml` | `-T` / `--check` / `--no-check` | 型検査の on/off |
| `aforth` | `--no-codegen` | 特化 SD を生成しない (load のみ) |
| `castro` | `--no-spec` | 同上 |
| `castro` | `--sx` | **入力を S 式 IR で受ける** (parse.rb をスキップ) |
| `pascalast` | `--no-run` | parse 後に実行しない (bake 専用パス) |
| `wastro` | `--test FILE.wast` | wasm spec-test ハーネス |
| `jstro` | `--show-result` | top-level の最終式を print |
| `jstro` | `--dump-ic` | exit 時に IC / GC カウンタを出す |
| `astrogre/are` | `--engine=astrogre|onigmo` | バックエンド差し替え (head-to-head 比較用) |
| `astrogre/are` | `--encoding=utf-8|ascii` | regex エンコーディング |
| `astrogre/are` | grep フラグ群 (`-i -n -c -v -w -F -l -L -H -h -o -A -B -C -m -e -f -t -T --include --exclude --hidden --no-ignore -a --no-recursive -j N --color`) | grep 互換 |
| `nuq` | `--tab` / `--indent N` / `--seq` / `--exit-status` / `--arg K V` / `--argjson K V` / `--slurpfile K F` / `--rawfile K F` / `-L PATH` | jq 互換 |
| `nuq` | `--no-specialize` | SD 生成を抑止 (interp + cs load のみ) |
| `arawk` | `-e EXPR` | awk program を文字列で渡す (`-e 'BEGIN { print "hi" }'`) |
| `arawk` | `-f FILE` | awk program をファイルから読む |
| `arawk` | `--byte` / `--posix` | UTF-8 codepoint mode を切り、 mawk 互換の byte mode に (`LC_ALL=C` でも切替可) |
| `arawk` | `-b` / `--skip-bake` | `-c` した時の bake 自体をスキップして bench |
| `baruby` | `-s` | naruby 由来の static-lang モード (parse-time call resolution)。 baruby では機能未調整 |
| `baruby` | `-b` | bake をスキップ。 ベンチで「code_store にすでに焼かれた状態の純粋実行」 を測る用 |
| `baruby` | `-j` | naruby JIT (L0/L1/L2 デーモン) の hook。 baruby fork ではエラーで exit (`docs/todo.md` で再配線予定) |
| `baruby_precise` | `make GC=<name>` | build-time に GC backend を選択 — `none` / `mark` / `mark_gen` / `mark_gen_inc` / `copy` (default) / `copy_gen` / `mark_compact` / `mark_compact_gen` / `bump` / `mark_bump_gen` / `immix` / `immix_gen` / `mark_bitmap_gen` / `mark_card_gen` |

### 6.4 入力経路のバリエーション

ファイル/コードの渡し方も微妙にバラバラ:

- **`-e <code>` で文字列実行**: `abruby` / `ascheme` / `koruby` / `luastro` / `pystro` (REPL/one-liner で重宝)、`arcel` (各サブコマンドの引数として)、 `arawk` (awk one-liner)、`abc` (`-e EXPR`)
- **stdin から読む**: `ascheme` (`-`)、`abc` (非 tty の stdin を丸ごと実行)
- **複数ファイルを順に実行** (共有 state): `abc` (`abc f1 f2 ...`、本物の bc 流儀)
- **ファイル/標準入力でプログラム全体を実行**: `anpy` (ChocoPy ソース 1 本を型検査 → 実行)
- **REPL モード**: `calc` (引数無しで起動)、`ascheme` (script 無しで起動)、`arcel repl` (1 行 1 JSON envelope を stdin から)、`abc` (tty stdin。 ブレース均衡まで行を蓄積)
- **クラス名 / モジュール名指定** (file path ではない): `asom` (`asom <ClassName>`)、`wastro` (`wastro module.wat <export> [args...]`)
- **サブコマンド形式**: `arcel {eval|bench|repl} -e EXPR ...` (cel-go / cel-cpp と同形式 — harness が binary 入替で切り替えられる)
- **`--` 末尾 sentinel**: `ascheme` / `luastro` / `pystro` (option 終端、以降は script ARGV)

### 6.5 環境変数

CLI に出ないが環境変数で挙動を変えるもの:

- `ABRUBY_CODE_STORE` / `ASOM_CODE_STORE` / `KORUBY_CODE_STORE` —
  code store 配置場所
- `KORUBY_SRC_DIR` — koruby の source 検索場所
- `ABRUBY_PG_THRESHOLD` / `ASOM_PG_THRESHOLD` — PG bake 閾値
- `BARUBY_GC_STATS=1` — `baruby` / `baruby_precise` 終了時に
  `__GC_STATS__ alloc_bytes / heap_bytes / gc_count` を出力
- `BARUBY_DUMP_AST=1` — `baruby_precise` で AST dump (CLI フラグ未配線のため env のみ)
- `LC_CTYPE` / `LC_ALL` — `arawk` の UTF-8 codepoint mode 自動判定の入力
  (gawk と同じ慣習)
- `CCACHE_DISABLE=1` — bake 時の ccache 回避 (各サンプル共通の罠)

### 6.6 標準化への余地

サンプル横断で見ると、**フレームワーク側で `--no-compile` / `-c` /
`-p` / `--clear-cs` / `--dump-ast` / `-q` / `-v` / `-h` は共通フラグ
として lib 側で生やす** のが筋。今は各 main.c の手書き argv loop で
微妙にずれている。`koruby gen.rb` 等の per-sample subclass で追加
フラグだけ載せる形に揃えると、`abruby --plain` と `naruby --plain`
で意味が一致したり、`-c` の意味揺れが消えたりして、サンプル間の
学習コストが下がる。

この標準化は `runtime/astro_build.{c,h}` (`astro_build_extract_flags` +
`astro_print_build_help`) として実装済で、**`calc` / `naruby` / `koruby` /
`abc` / `anpy` が移行済**。中でも `abc` / `anpy` は per-sample alias を一切持たず
(`--plain` / `--aot-compile` / `--pg-compile` / `--run` / `--build OUT` /
`-q` / `-v` / `-h` / `--version` を全て framework に委ね、固有フラグは
`-e` / `-l` / `-w` / `--disasm` のみ)、統一 CLI の参照実装になっている。
toolchain 系は `ASTRO_BUILD_OPTS` 環境変数に分離。なお framework 共通則
として **引数の無い単独 `-v` はバージョン表示して終了** する
(usage.md「Bare `-v` rule」)。

---

## 7. 性能まとめ — どこで何にどれだけ勝てているか

各サンプルの `docs/perf.md` から最新の代表値を抜き出して横並びにする。
**注意点を先に**:

- 比較対象が言語ごとに違う (host JIT / bytecode VM / 同言語の native
  AOT / 自前 interp baseline)。「速い」が指す相手は表ごとに別もの
- bench セットも揃っていない (3〜15 本、種類もまちまち)。サンプル間で
  「何倍」を直接比べるのは意味が薄い
- 単位混在 (`aforth` `astrogre` `castro` は ms、他は秒)
- 詳細・methodology は各 `sample/<lang>/docs/perf.md` を参照

### 7.1 ベンチ vs リファレンス エンジン まとめ

| sample | リファレンス | bench 数 | AOT vs リファレンス |
|---|---|---:|---|
| `aforth` | gforth (成熟した direct-threaded Forth) | 9 | **8/9 勝** (ack のみ 0.95× で薄敗)、最大 13.9× (gcd) / 8.1× (factorial) / 7.2× (collatz) |
| `arawk` | gawk 5.2.1 / mawk 1.3.4 / goawk 1.31.0 | 18 (regex 系 6 件は未実装) | **geomean vs gawk 0.95×** (AOT), vs goawk **0.95 / 1.07 = 0.89 (≈goawk と同等)**, vs mawk 0.95 / 1.95 = 0.49 (届かず)。 場面別 `tt.14_function_call` **2.56×**, `tt.x2_sum_loop` **1.92×** (BEGIN-only fixnum loop)、 `tt.02_print_NR_NF` **1.45×**。 改善履歴: lazy field strnum + chunked fread + for-in bucket walker で 1 セッションで geomean 0.59 → 0.95 (+61%) |
| `ascheme` | chibi-scheme 0.12 / guile 3.0 (JIT) | 7 + 11 | **vs chibi 18/18 勝** (1.5–7.5×)、**vs guile 17/18 勝** (matmul のみ 1.2× 負け、最大 27×) |
| `pystro` | CPython 3.12 / 3.14 (no-JIT) / 3.14+JIT | 4 macro + 10 micro | **vs 3.12 13/14 勝**、**vs 3.14+JIT 12/14 勝**。`while_loop` 17×、`for_range` ~10× |
| `asom` | SOM++ (g++ -O3 bytecode VM) / TruffleSOM (Graal JIT) | 12 | **vs SOM++ 11/12 勝**、PG なら **12/12 勝**、最大 10× (Sieve)。Truffle warm peak には 4–28× 負け |
| `abruby` | CRuby 4.0.2 / YJIT | 15 + optcarrot | **vs CRuby 整数ループ系 4–8×**、optcarrot で +90% (PGC で 86.5 fps vs CRuby 45.6 fps)。YJIT は recursive で 1.5–2× 先 |
| `koruby` | CRuby 4.0 / YJIT | optcarrot | AOT で **~100 fps** (gcc-15 -O3、CRuby ~42 fps の **2.4×**、YJIT 175 fps の 0.57×)。PGO 効果は +1 fps |
| `naruby` | gcc -O0..-O3 (同等 C) + CRuby/YJIT | 15 | **gcc -O3 と ≤1.1× が 5/15** (gcd, compose, collatz, early_return, prime_count)。fib/ackermann/tak のみ 4–13× 差 |
| `astocaml` | OCaml 4.14 (toplevel/bytecode/native) | 5 | **toplevel 5/5 勝**、**bytecode 3/5 勝**、native (ocamlopt) は 3.5–20× 先 |
| `ancaml` | OCaml 4.14 (bytecode `ocaml` / native `ocamlopt`) | 3 (fib/ffib/ack) | leaf-frame alloca + TCO で **interp 比 fib 3.1× / ack 1.7×**。**AOT fib は bytecode 超え** (0.151 vs 0.398s)、float-fib・ack は bytecode 負け (float boxing / 呼出境界が残る)。native (ocamlopt) は 1–2 桁先 |
| `anlox` | (system Lox 無し、自 interp との比較。`ANLOX_REF` で本家 jlox/clox 差分可) | 2 (fib/loop) | interp→AOT は **~1.0–1.1× (横ばい)**。Lox は全数値が boxed double + global を名前ハッシュ参照のため、AOT が畳む dispatch の取り分が小さい (unboxed 数値 / global IC が次の一手) |
| `castro` | gcc -O0/-O1/-O3 (同 source) | 11 | **-O0 を 3 本上回り**、crc32 で **-O1 と 1.11× タイ**。-O3 への残ギャップ 3–5× |
| `wastro` | native gcc -O2 / wasmtime (Cranelift JIT) | 3 | native に 3–6× 負け、wasmtime とはループでタイ・call で負け |
| `jstro` | node v18 (V8 TurboFan) | 13 | **try/catch 45×、cold-start 53×、Redux 系 2.25×、large sieve 2.45×** で勝ち。fib/mandel/nbody は 3–14× 負け |
| `astrogre` | ripgrep / GNU grep / Onigmo | 17 | **vs Onigmo 8/8 勝** (3–15×)、**vs grep 6/8 勝** (最大 10×)、ripgrep には 3/8 + 1 タイ (識別子系で 10× 負け) |
| `anpy` | CPython 3.12 | 7 | **ループ主体は CPython 超え** (`loop_sum` 0.53× / `collatz` 0.53× / `list_sum` 0.41×)、呼び出し主体は負け (`tak` 6.2× / `fib` 3.7× — 呼び出しごとの env フレーム確保 + 名前ハッシュ)。geomean 1.26×。AOT ~0.95×（dispatch は畳むが env/helper が残る）。次の一手は名前→スロット解決 |
| `abc` | GNU bc 1.07.1 | 8 | **interp で全 8 本 bc 超え (geomean ~6×)** — 多倍長が効く `factorial` **42×** / `sqrt_loop` **25×** (GMP `mpz_mul`/`mpz_sqrt`)、整数ループは LSB-tag fixnum で 2–5×。`bc` との出力一致を確認しつつ計測。AOT 列は **~1.0× (横ばい)**: 算術が `bc_add` 等 out-of-line helper のまま SD に inline されず、dispatch 除去の取り分が小さい (helper の statement-expr 化が次の一手) |
| `pascalast` | (外部 Pascal なし、自 interp との比較のみ) | 4 | interp → AOT で 2× (recursive) 〜 25× (tight loop) |
| `baruby` | (自 interp baseline、 perf 最適化は未着手) | 6 GC lifecycle bench | plain → AOT (`-c`) で `gc_combined` 2.74× / `list_alloc` 2.02× / `fib_pair` 2.00× / `substr_churn` 1.78× / `binary_trees` 1.34× / `string_concat` 1.01× (ホットパスが allocator 内に消えると AOT 利得が薄れる) |
| `baruby_precise` | 14 自前 GC backend × 19 bench の matrix (+ libgc column = baruby) | 19 × 15 | サンプルとしての「対戦相手」 ではなく、 GC algorithm 比較 testbed。 場面別の傾向: nursery + write-barrier 系 (`copy_gen` / `mark_gen` / `mark_bitmap_gen` / `mark_card_gen`) は短命 alloc が多い bench (`list_alloc` / `string_concat` / `fib_pair`) で non-gen 系を 1.5-3× 上回り、 long-lived heap が支配的な bench (`binary_trees`) ではほぼ並ぶ。 libgc は `substr_churn` のような large long-lived + small short-lived の組合せで強い (conservative scan が薄い heap で blame しないため) |
| `nuq` | jq 1.7 / jaq 3.0 / gojq | 11 real + 14 micro + 4 big | **real 11/11 vs jq 2.6–5.0×**、micro 13/14 (`min-max 1M` 9×, `reverse 1M` 16×, `upto 8k` 51×)。jq 1.7 公式 524/526 |
| `arjsv` | json_schemer 2.5 / rj_schema 1.0 (Rust+RapidJSON FFI) | 5 schemas × 2 scenarios | **vs `rj_schema` (parsed-Hash) 7.5–86×**、**vs `json_schemer` 90–280×**。gateway-flow (JSON文字列入力) は rj_schema 比 4–11× |
| `arcel` | cel-go 0.28 / cel-cpp HEAD | 11 | **vs cel-cpp 6/11 で 8.8–42.6×、最小 1.93×** (geomean ~14×)、realistic K8s ValidatingAdmissionPolicy で **22.4×** (52 ns/op)。`bool_ladder` は constant-fold で `return 1;` まで畳まれて 5 ns/op = cel-cpp 比 42.6×。conformance 808/808 (cel-go reference は同 harness で 89.7%) |
| `aforth` ~ `wastro` の interp 列は省略。各 perf.md の表参照。 |

### 7.2 速度をどこで稼げているか (パターン別)

定量数値を縦に見ると、**ASTro の AOT が大きく勝てる場面 / 勝てない場面**
がはっきりする。

#### (a) 大勝するパターン

- **tight inner loop で型が parser-time に確定**: aforth (gcd 13.9×),
  pystro (while_loop 19×), ascheme (sumloop 20× vs guile),
  asom (Sieve 10×), naruby (loop で C コンパイラがループ自体を消す)
- **AST literal が hot に乗る predicate / filter**: arcel
  (`bool_ladder` 42.6× vs cel-cpp、`string_starts` 31.9×) — `node_str_lit`
  の payload が SD で C リテラル化され、`memcmp(s, "...", N)` が
  literal-length cmp に固定される
- **インタプリタ起動が遅い処理系との比較**: jstro vs node は
  cold-start で **53×** 勝つ (V8 の tier-up が間に合わない領域)
- **バイトコード VM 全般**: SOM++ / chibi-scheme / gforth のような
  "成熟したが JIT を持たない" 処理系には全勝に近い
- **Onigmo に対する astrogre**: AC prefilter + AOT で 12-way alt が
  特化されると Onigmo を 7× 引き離す
- **CRuby (no-JIT)**: 整数ループ系で 4–8× — abruby/koruby/naruby
  全部に共通

#### (b) 互角〜辛勝のパターン

- **ocamlopt / gcc -O3 系 native AOT** との比較: 同じ C ベース AOT 同士
  なので大きな差は出ない。castro `crc32` が gcc -O1 タイ、naruby が
  gcc -O3 と 5/15 タイ、astocaml が ocamlc bytecode に 3/5 勝
- **native code をバイパスできない部分** (heap allocation 集中、
  GC pause、文字列処理): abruby/koruby は string/binary_trees で
  CRuby に 1.5–2× 負け

#### (c) 大きく負けるパターン

- **TurboFan の数値最適化**: jstro vs node の mandelbrot/nbody/fib は
  V8 の type feedback + escape analysis が支配的で 3–14× 差
- **Graal の partial escape analysis**: asom warm peak は TruffleSOM に
  4–28× 負ける。Truffle の "全部 inline + escape elision" には届かない
- **recursive call の deep nest**: 関数呼び出し境界の indirect dispatch が
  残るので、純 recursive (fib/ack/tak) は naruby/koruby/abruby ともに
  gcc -O3 / YJIT に水を空けられる
- **ripgrep の Aho-Corasick / Teddy multi-literal**: アルゴリズム差で
  astrogre が識別子パターンで 10× 負け (ASTro 関係なく engine 設計の問題)

### 7.3 「ASTro AOT がどこに位置づくか」 1 行サマリ

実測ベンチを横断すると、ASTro AOT の性能ポジションは概ね:

> **「成熟した bytecode VM や non-JIT インタプリタを 2–10× 突き放し、
> 同言語の C ベース native AOT (ocamlopt / gcc) には 1.5–5× 残ギャップ。
> 動的言語の本気 JIT (V8 TurboFan / Graal) には 3–28× 負ける」**

そう聞くと地味に響くが:

- **「処理系作成コスト 1/10 で V8/Graal のクラスを目指せる」フレームワーク**
  ではなく、**「処理系作成コスト 1/10 で bytecode VM クラスの倍速を出せる」
  フレームワーク** という現実的な位置取り
- 教科書的な "tree-walking interpreter は遅い" の壁は確実に超えている
  (interp 比 5–25× が普通)
- bytecode VM を書いた場合の最適化労力 (peephole / inline cache /
  super-instruction / 命令ディスパッチ最適化…) と比べると、`node.def`
  + AOT bake で同等以上が出るのは破格

### 7.4 補足: 実測で気付かれている注意

各 perf.md からの拾い物で、サンプル横断で意識しておきたい点:

- **bench は ~1 秒スケールで取る**。ms 級だと setup-bound でノイズが
  支配する (memory にも保存済の規律)
- **`/dev/null` への出力は grep 系の比較を破壊する** (GNU grep の
  `af6af28` 最適化、380,000× の不公平。astrogre perf.md §A 参照)
- **dlopen / ccache / sandbox の罠** (`CCACHE_DISABLE=1`、初回 bake と
  cached run の分離計測、`code_store/` 削除リセット) はサンプル間で
  共通に踏むので perf.md の前置きを最初に読むこと
- **JVM bootstrap fixed cost** (~1.5 s): TruffleSOM との比較で warm peak
  だけ取るために `ITERS=N outer × best-of-3 trials × warmup discard` の
  方法論が asom にある。長時間 bench と短時間 bench で評価が逆転するので
  両方並べる必要がある (asom: warm peak は Truffle 圧勝、wall-clock は
  asom 勝ち)
- **GC 比較の "fairness contract"** (`baruby_precise/docs/perf.md §0`):
  build flags / mode / repeats policy / charging model / trigger
  threshold / header sizing を全 backend で統一しないと、 GC
  algorithm の差ではなく measurement 差を測ることになる。 baruby_precise
  iter 35 で 7 件まとめて修正したのでチェックリストが揃っている

### 7.5 GC algorithm 比較 testbed — `baruby_precise`

`baruby_precise` は他のサンプルと違い、 **言語処理系を比較する** のではなく
**collector を比較する** ためのサンプル。 同じ AST、 同じ runtime、 同じ
ベンチ、 build flag だけ揃えて、 collector 部分の `.c` を 14 通りに
差し替える。 GC 設計空間を一直線に並べると:

| 軸 | non-gen | generational |
|---|---|---|
| **non-moving (mark + sweep)** | `mark` (slab page), `mark_freelist` (region + per-class freelist), `immix` (block + line, no evac) | `mark_gen`, `mark_gen_inc` (+ SATB infra), `mark_bump_gen`, `mark_bitmap_gen` (per-page bitmap), `mark_card_gen` (+ card remset), `immix_gen` (nursery → tenured copy) |
| **moving (compact / copy)** | `copy` (Cheney semi-space, default), `mark_compact` (Lisp-2 slide) | `copy_gen` (bump nursery + semispace tenured), `mark_compact_gen` (bump nursery + slide tenured) |
| **その他** | `none` (libc malloc + leak), `bump` (bump alloc only, leak) | — |

これだけバリエーションが揃うと、 「ASTro が precise GC を要求する型の
言語に向くか」 「nursery + write-barrier がどの bench で効くか」 が
測定可能になる。 言語サンプルとしての位置づけは baruby と同じ (Ruby
サブセット, Array/String) なので、 結果は §7.2 の (a)(b)(c) に直交する
**「collector 設計の選択肢を測る軸」** として読む。

具体的な観察 (`baruby_precise/docs/perf.md §2`):

- **短命 alloc が支配的なベンチ**: nursery がある backend
  (`copy_gen` / `mark_gen` / `mark_bitmap_gen` / `mark_card_gen` /
  `immix_gen`) が non-gen を 1.5-3× 上回る。 `list_alloc` /
  `string_concat_dyn` / `fib_pair` などが該当
- **long-lived heap が支配的なベンチ**: `binary_trees` のように
  ほぼ全 alloc が tenure に上がるケースは、 nursery の意味が薄く、
  collector 間の差はほぼ消える
- **`bump`** (leak baseline) は collector を一切走らせないので
  「ベンチが alloc rate だけにどれだけ依存しているか」 を測る floor として
  使える。 `bump` と各 backend の差 = collection に支払っているコスト
- **libgc 比較** は別バイナリ (`sample/baruby`) なので、 数値の差は
  「collector アルゴリズム差」 ではなく「runtime + rooting + collector の
  合計差」 として読む必要がある。 conservative + non-moving (libgc) は
  `substr_churn` のような large long-lived + small short-lived の組合せで
  特に強い (薄い heap で blame しないため)
- **`copy_gen_inc`** は実体が `copy_gen` の clone (iter 35 監査で判明) で
  matrix からは除外。 命名が紛らわしいので注意

---

## 8. ASTro 自身の Pros / Cons (冷静な分析)

サンプルが揃ったところで、ASTro フレームワーク自体を評価する。
論文 (`docs/idea.md`) の主張と、サンプル実装で見えた現実を突き合わせる。

### 8.1 効いている設計 (Pros)

- **EVAL と DISPATCH の分離が、ノード追加コストを劇的に下げている**。
  どのサンプルも「言語の表現力 × 数十行 / ノード」程度で実装できている
  (calc 36 行, naruby 516 行, koruby は本格 Ruby で 1,380 行)。
  Truffle のように DSL を覚えなくても、C の関数 1 つ書けば特化が効く。
- **Merkle hash + `.so` キャッシュは強い**。複数プロセス・複数マシン間で
  特化バイナリが共有でき、起動時に dlopen 1 発で AOT 状態に入れる。
  AOT は naive な「コンパイル待ち」感がない。
- **C コンパイラを backend にする選択は移植性とデバッグ性で当たり**。
  サンプル全部 `gcc/clang -O2/-O3` 1 行で動く。LLVM/Cranelift backend を
  メンテしなくていい。`-flto` や PGO を素直に重ねられる (aforth で全 bench
  3-10% gain)。
- **`@canonical=` / `@ref` / `@always_inline` / `@noinline` が型 IC・
  動的特化に綺麗に使える**。動的言語 5 つ (abruby/asom/luastro/jstro と
  ascheme の lref キャッシュ) が同じ機構で「論理同型ノードのキャッシュ
  共有 + 動的 mutable 情報」をやれている。
- **生成コード以外を全部ユーザに開く設計** が、想定外言語にも嵌まる。
  astrogre の "regex マッチを CPS チェーン AST で表現してスキャナ層と
  融合" や、wastro の "wasm の構造化制御をそのまま 6 ノードで全網羅"
  は ASTro 設計時に想定していたとは思えないが、フレームワークが
  邪魔せず通る。

### 8.2 効きが弱い・運用上のコスト (Cons)

- **動的 dispatch を消す手段が部分評価では不足**。動的型最適化 (jstro,
  luastro, abruby) は結局ユーザが kind swap + IC + `@canonical=` で
  自力実装。フレームワーク提供の「型に基づく自動特化」は無く、
  Truffle/Graal の self-optimizing AST に比べると **オートマティズムは低い**。
  `koruby` の README が認める通り「AST 特化はノードグラフのインライン化
  までで、メソッド呼出ディスパッチ自体は完全には消せない」。
- **JIT 機構 (L0/L1/L2 デーモン) はオーバヘッドが見合う言語が限定的**。
  naruby しか実装がないのは、構成が重い (Unix socket + Ruby デーモン +
  リモート C コンパイラ) のと、AOT で十分速いケースが多いから。短い
  ワークロードで JIT を立ち上げる利益は出にくい。
- **特化バイナリの呼び出し品質がリンクで死にやすい**。`.so` 経由の
  dlsym 呼びは GOT 経由の間接呼びになるため、`-rdynamic` /
  `-Wl,-Bsymbolic` / wrapper post-pass を入れないと「特化したのに速くならない」
  になる (`docs/perf.md §0` が大原則として真っ先に挙げる)。
  これはユーザに **C リンカ知識を要求する** 障壁。
- **AOT bake パイプラインの罠**。ccache・dlopen キャッシュ・サンドボックス
  で書けないディレクトリ等で bake が落ちる。`CCACHE_DISABLE=1` が
  プロジェクト共通の memory 化されているのが象徴。
- **生成 .c が 7 本** (`node_eval.c` / `node_dispatch.c` / `node_alloc.c` /
  `node_hash.c` / `node_dump.c` / `node_specialize.c` / `node_replace.c`)、
  プラス `node_head.h`。サンプルディレクトリが膨れがち。Makefile が
  ASTroGen 呼び出しを毎回回す。
- **`EVAL body は触らない` という設計上の規律をユーザが破りやすい**。
  EVAL に手書き fast path を積むと "見せかけ早いが特化器が活かせない"
  になる。`docs/perf.md §0` が原則として明記しているが、規律はユーザ責任。
- **AST 解釈モデルなので、本来 control-flow ベースの最適化が難しい**。
  loop hoisting / strength reduction / ループ展開は C コンパイラに丸投げで、
  AST レベルでは触れない。castro の sieve が gcc -O1 に 3.7× 負けるのは
  AST 解釈のオーバヘッドが残る局面 (`castro perf.md`)。
- **冷スタートではコンパイル時間が見える**。AOT bake は all.so 1 個に
  集めれば dlopen 1 発に圧縮できるが、初回 bake 自体は秒〜数十秒
  かかる (大きいサンプルだと方分単位)。短命スクリプトには向かない。
- **PG の IC 情報を特化器に渡す経路は言語ごとにアドホック**。abruby 流
  (`hopt_index.txt`)・ascheme 流・jstro 流とそれぞれ実装している。
  共通フレームワーク化されていない。

### 8.3 適性マトリクス (どんな言語に向くか)

| 言語タイプ | ASTro との相性 | 根拠サンプル |
|---|---|---|
| 静的型 + 単純 ABI (Pascal/C/Wasm) | **◎** | castro, pascalast, wastro が gcc -O0/-O1 に肉薄 |
| 関数型 (末尾呼出最適化が必須) | **○** | ascheme/astocaml が成立。トランポリン or RESULT 経由でやる |
| 動的型 OO (Ruby/Lua/JS/Python/Smalltalk) | **△ → ○** | 型 IC ぶん殴り実装は要るが、koruby が optcarrot 完走、jstro が node v18 に勝つケース有 |
| 純動的 (Scheme) | **○** | ascheme が chibi/guile に並ぶ AOT 性能 |
| スタック VM (Forth/Wasm) | **○** | aforth が gforth を 8/9 で上回る |
| DSL (regex) | **○** | astrogre が onigmo の隣に並ぶマッチ性能 |
| DSL (JSON フィルタ / Schema / predicate) | **◎** | nuq が jq を全域 2.6–5.0×、arjsv は Rust+RapidJSON FFI を 4–86×、arcel は cel-cpp を geomean 14× / K8s policy 22.4×。スキーマ / フィルタ / policy 式が SD 1 個に焼き切れる類は ASTro と相性が良い |
| ホスト言語の C 拡張 | **○** | abruby / arjsv が CRuby ext として成立。ホスト VALUE / GC / Parser を借りて初期実装コストを大幅短縮 (代償は §8.2: hot path に host cfunc が残ること) |
| イベント駆動 / async | **未検証** | サンプル無し |
| GC の精度が要る (precise GC) | **△ → ◎** | jstro/luastro が自前 mark-sweep を書いており、 そこは依然 sample 側。 一方 **`runtime/precise_gc/` に 15 種類の precise GC framework を本体化 (iter 74)**、 `baruby_precise` は context.h の contract macro (= `ASTRO_GC_SCAN_EDGES` + `AroGcKind` 拡張) でその framework を呼ぶ形に。 移動 GC 化に必要な抽象 (`AstroGc` instance / edges/visit protocol / rooting protocol) は `docs/gc_design.md` で成文化済、 他 sample が活用可能 |
| 短命スクリプト (CLI ツール) | **△** | bake コストと dlopen キャッシュの初期化が見える。プレ bake 推奨 |

### 8.4 まとめ

ASTro は **「AST 解釈で書きやすい × 部分評価 + C コンパイラで AOT 速度」**
という二点を両立する設計で、サンプル群を見るかぎり想定通り回っている。
ただし **「Truffle 並みの動的型最適化」は得られない**。動的言語の高速化
分は kind swap + `@canonical=` + IC でユーザが組み立てる必要がある。
言い換えれば、ASTro は「**動的言語の最適化機構をユーザが書きやすい**
土台」 — 自動最適化基盤ではなく、**最適化機構の DIY キット** に近い。

実証された範囲では:
- 静的型・スタック VM → AOT で gcc -O1 級 (castro/aforth/wastro)
- 動的言語 → 既存処理系 (CRuby, lua5.4, node v18) と同水準〜部分的勝利
- 関数型 → 既存トリ系処理系 (chibi/guile) と並ぶ
- DSL → 専用エンジン (onigmo) と肉薄、jq / JSON Schema 系では既存実装を
  抜く (nuq vs jq 2.6–5.0×、arjsv vs Rust+RapidJSON FFI 4–86×)

** AOT に頼った "tree-walking interpreter の限界突破" としては成功**
していると言える。一方で **JIT の枠組みは試作段階** (naruby のみ) で、
ここを充実させると ASTro の射程が広がる。
