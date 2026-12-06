# ASTro: AST-Based Reusable Optimization Framework — 核心アイデア

著者: 笹田耕一 (ko1@st.inc, STORES株式会社)

論文:
- VMIL 2025: "ASTro: An AST-Based Reusable Optimization Framework"
- PPL 2026: "ASTro による JIT コンパイラの試作"

本書は ASTro の **本質的なアイディアだけ** を説明する。
応用・各論はトピック別の `idea_*.md` に分割してある（[§4 ドキュメントマップ](#4-ドキュメントマップ)）。

## 1. 問題意識

高性能なインタプリタを作るには、一般的に以下の段階を経る:

1. AST を構築し、木を辿るインタプリタで実行（簡単だが遅い）
2. バイトコード VM を作る（性能向上するが開発コスト大）
3. JIT コンパイラを追加（さらに高速だが複雑）

各段階で VM の設計・JIT バックエンドなど言語ごとに専用の実装が必要。
Truffle/Graal や RPython は高性能だが、重量級ツールチェインに依存し、ポータビリティやデバッグ性に難がある。

ASTro は「**AST インタプリタを一度書けば、部分評価によって高品質なネイティブコードまで自動で到達できる**」枠組みを、C コンパイラという成熟した基盤の上に軽量に実現する。

## 2. 核心アイデア

ASTro の本質は次の 5 点に集約される:

1. **`node.def` に定義を書く** — ノードの評価ロジックを一度だけ C で書く
2. **その定義から specializer（部分評価器）を自動生成する** — ASTroGen がインタプリタと部分評価器の両方を生成する
3. **specializer は dispatcher を特化するだけで、AST から高品質なネイティブコードが得られる** — エバリュエータは無変更のまま、C コンパイラがインライン展開する
4. **各特化コードは Merkle ハッシュによってプロセスを超えて一意に特定できる** — 構造がそのままコードの ID になる
5. **実行時データをハッシュに含めれば、それを焼き込んだネイティブコードも同じ枠組みで一意に特定できる** — プロファイル情報の焼き込みも同一機構で扱える

JIT コンパイラ（[idea_jit.md](./idea_jit.md)）などは、この枠組みの **応用** である。

### 2.1 node.def — 定義は一度だけ書く

ユーザ（言語実装者）が書くのは、各 AST ノードの評価ロジック（EVAL body）を C コードで記述した `node.def` だけ:

```c
NODE_DEF
node_add(CTX *c, NODE *n, NODE *lhs, NODE *rhs)
{
    return EVAL_ARG(c, lhs) + EVAL_ARG(c, rhs);
}
```

ASTroGen (`lib/astrogen.rb`) がここから、木を辿るインタプリタ・部分評価器・ハッシュ関数・アロケータ等の C コードを一式自動生成する。VM 設計もバイトコードも JIT バックエンドも書かない。
生成物の詳細は [idea_astrogen.md](./idea_astrogen.md)、書き方の実践は [usage.md](./usage.md)。

### 2.2 部分評価 + C コンパイラ

- インタプリタの **部分評価 (Partial Evaluation)** の結果を **C のソースコード** として出力する
- 第一二村射影: インタプリタ I をプログラム P に対して部分評価すると、P の残余プログラム PE(I, P) が得られる
- 残余プログラムを汎用の C コンパイラ（gcc, clang 等）でコンパイルすることで、高品質なネイティブコードを得る
- C コンパイラは成熟した最適化基盤であり、新たなバックエンド開発が不要

### 2.3 specializer は dispatcher を特化するだけ

ASTro の最も重要な設計判断は **ディスパッチャとエバリュエータの分離**:

- **エバリュエータ (EVAL_xxx)**: ノードの評価ロジック本体。ユーザが `node.def` に記述
- **ディスパッチャ (DISPATCH_xxx)**: ノードのフィールドを取り出してエバリュエータに渡す薄い関数。ASTroGen が自動生成

この分離により:

- 部分評価は **ディスパッチャだけを特化** すれば良い（エバリュエータは変更不要）
- 特化ディスパッチャ（SD）は子の特化ディスパッチャを **具体的な関数名** で呼ぶため、C コンパイラがインライン展開できる
- ユーザ定義のエバリュエータに一切手を加えずに、AST 全体が 1 つの最適化されたネイティブコードに溶け合う

何をどう「特化」するのかを calc の `1 + 2 * 3` で具体的に見る。ユーザが `node.def` に書くのは:

```c
NODE_DEF
node_add(CTX *c, NODE *n, NODE *lv, NODE *rv)
{
    return EVAL_ARG(c, lv) + EVAL_ARG(c, rv);
}
```

ASTroGen はここから、`NODE *` オペランドごとに **相棒の関数ポインタ引数** `<name>_dispatcher` を追加した EVAL 関数を生成する。`EVAL_ARG` はトークン連結でその引数を呼ぶだけのマクロ:

```c
#define EVAL_ARG(c, n) ((*n##_dispatcher)(c, n))   // lv → lv_dispatcher

static inline VALUE
EVAL_node_add(CTX *c, NODE *n,
              NODE *lv, node_dispatcher_func_t lv_dispatcher,
              NODE *rv, node_dispatcher_func_t rv_dispatcher)
{
    return EVAL_ARG(c, lv) + EVAL_ARG(c, rv);      // node.def の body がそのまま入る
}
```

汎用ディスパッチャ（= 素のインタプリタ）は、この引数に **実行時の値** `head.dispatcher` を渡す。つまり間接呼び出しになる:

```c
static VALUE
DISPATCH_node_add(CTX *c, NODE *n)
{
    return EVAL_node_add(c, n,
        n->u.node_add.lv, n->u.node_add.lv->head.dispatcher,
        n->u.node_add.rv, n->u.node_add.rv->head.dispatcher);
}

static VALUE
DISPATCH_node_num(CTX *c, NODE *n)
{
    return EVAL_node_num(c, n, n->u.node_num.num);  // scalar operand もフィールドから取り出す
}
```

特化とは、このディスパッチャの写しを AST の各ノードについて 1 つずつ吐き出しながら、**2 種類の引数を定数に置き換える** こと:

1. scalar オペランド → **リテラル**（`node_num` の `num` が `1` になる）
2. 子の dispatcher 引数 → 子 SD の **関数名**（リンク時定数）

`1 + 2 * 3` から実際に生成される特化 C ソース（抜粋、attribute は省略）:

```c
// (node_num 1)
static inline VALUE
SD_ef2d3a2c467c98a6(CTX *c, NODE *n)
{
    return EVAL_node_num(c, n, 1);                 // ← operand がリテラルに
}
// ...
// (node_add (node_num 1) (node_mul (node_num 2) (node_num 3)))
VALUE
SD_dfb75fdabb0d5ef6(CTX *c, NODE *n)
{
    return EVAL_node_add(c, n,
        n->u.node_add.lv, SD_ef2d3a2c467c98a6,     // ← dispatcher が関数名に
        n->u.node_add.rv, SD_fa5c4f2645bc412);
}
```

SD のシグネチャは汎用ディスパッチャと同一なので、ルートの SD を実行時にノードの `head.dispatcher` へ差し込むだけで、通常のディスパッチ経路からそのまま呼ばれる。インタプリタ実行と特化コード実行をノード単位で自由に混在できる（未特化の部分木だけ木巡回で動く）のはこのためである。

ここで「関数ポインタ引数に **関数名（定数）** を渡すと gcc/clang がインライン展開してくれる」という挙動が全体の足場になっている。コンパイラは実行時の値を持つポインタ越しの間接呼び出しは展開できないが、ポインタの値がコンパイル時定数だと分かれば直接呼び出しに置き換えられる:

1. `EVAL_node_add` は `static inline` なので `SD_dfb7...` の中にインライン展開される
2. 展開された body の `lv_dispatcher` に定数 `SD_ef2d...` が **定数伝播** する
3. 間接呼び出し `(*lv_dispatcher)(c, lv)` が直接呼び出し `SD_ef2d...(c, lv)` に化ける（indirect-call promotion / devirtualization）
4. 直接呼び出しになれば `SD_ef2d...` 自身も展開対象になり、1 に戻って連鎖の次の段が潰れる

これが再帰的に効いて、SD → EVAL → 子 SD → … の連鎖全段が 1 つの関数に潰れ、焼き込まれたリテラルが定数畳み込みされる。前提は「呼び先の関数名と EVAL 関数群が同一翻訳単位に `static inline` で見えていること」で、生成された SD の `.c` が `node_eval.c` を `#include` し、子 SD を forward 宣言しているのはこのため。`qsort` の比較関数はインライン化されないが C++ の `std::sort` はされる、という有名な対比と同じ現象を、C のまま定数伝播だけで起こしている。

NODE ポインタ（`n->u.node_add.lv` 等）はプロセスを跨げないため焼き込まないが、インライン展開後には誰も読まなくなり dead code として消える。結果、最外部の SD は `mov $0x7, %eax; ret` にまで縮む。

もうひとつの重要なメリットとして、**ASTroGen は C パーサを持たずに部分評価器を作れる**。EVAL body は不透明なテキストとして `node_eval.c` にそのまま転写されるだけで、ASTroGen が解析するのは `NODE_DEF` のシグネチャ 1 行だけ。上で見たとおり、specializer (SPECIALIZE_xxx) の実体も「定型の写しを吐く fprintf の列」に過ぎない。C コードの意味解析・インライン展開・定数畳み込みはすべて C コンパイラの仕事であり、ASTroGen 自身は C を理解しないまま「C で書かれたインタプリタの部分評価」が成立する。「EVAL body を一切書き換えない（C パーサを書かない）」はフレームワークの根本方針として拡張時にも貫かれている（[idea_variadic.md](./idea_variadic.md) §2）。ただし絶対の原則ではなく、CPS 変換や対象言語変数の C 変数化など、将来 C の意味論に踏み込まないと届かない変換も視野にある（[idea_future.md](./idea_future.md) §2）。

### 2.4 Merkle ツリーハッシュ — 構造がコードの ID になる

- 各 AST ノードに Merkle ツリーハッシュを付与する
- ハッシュは (ノードの種類, 各属性のハッシュ) から計算（子ノードは再帰的）
- 特化ディスパッチャの関数名は `SD_<hash>` 形式
- 同一構造の部分木は同一ハッシュ → コンパイル済みコードを **プロセス間・マシン間で共有・再利用できる**

つまりコンパイル結果は「あの実行でコンパイルしたもの」ではなく「このハッシュのコード」として content-addressable に管理される。コンパイルキャッシュ・AOT・分散コンパイルがすべてこの性質の上に乗る。
保存・ロードの実装は [idea_code_store.md](./idea_code_store.md)。

### 2.5 実行時データの焼き込みも同じ枠組みで (Horg / Hopt)

構造だけから計算するハッシュ **Horg** に対し、実行時に得たデータ（インラインキャッシュの中身などのプロファイル情報）を **ハッシュ計算に混ぜた** ものが **Hopt**:

- 実行時データを定数として焼き込んだ特化コードも `SD_<Hopt>` として一意に特定できる
- 同じ構造 (Horg) でもプロファイルが異なれば別の Hopt → 別のコード、として自然に区別される
- Horg と同様にプロセスを超えて再利用できる: 1 回目の実行でプロファイルを採り、2 回目以降は焼き込み済みコードをロードするだけ（Profile-Guided Compilation）

「実行時情報による特化」という JIT の専売特許だったものが、ハッシュをひとつ増やすだけで AOT 的なキャッシュ機構に載る、というのがこのアイディアの肝。

## 3. 応用: 4 つの利用モード

同じ `node.def`・同じ生成基盤で、以下の 4 モードがすべて動く。違いは「いつ compile し、いつ hash → SD を解決するか」だけ:

| モード | 概要 |
|---|---|
| Plain Interpreter | 部分評価を使わず、DISPATCH → EVAL の木巡回インタプリタとして実行。`node.def` さえあれば動く最もシンプルな形態 |
| AOT Compiler | パース後に AST を特化 → C コンパイル。次回起動時に Horg でロード |
| Profile-Guided (PG) | 1 回目の実行でプロファイル収集、2 回目以降 Hopt で焼き込み済みコードをロード |
| JIT Compiler | 実行中に C コンパイラを呼び、特化コードを動的ロード。階層型キャッシュ (L0/L1/L2) でハッシュをキーにコードを共有 |

評価結果（naruby ベンチマーク）は [idea_evaluation.md](./idea_evaluation.md)。

## 4. ドキュメントマップ

| ドキュメント | 内容 |
|---|---|
| [idea_astrogen.md](./idea_astrogen.md) | ASTroGen の生成物、`node.def` の形式、NodeHead 構造 |
| [idea_code_store.md](./idea_code_store.md) | Code Store — 特化コードの保存・ロード機構。第 1 章は**言語が使う API** (API・使い方の流れ・言語側の約束・環境変数)。第 2 章は**実装**: SD の 3 種類 (plain / pool を dlopen、patch をコピー)・ストアの形・名前の引き方 (GNU hash)・**ロード時ノード束縛** (記述子、間接束縛 = pool / パッチ束縛 = patch + ローダ)・織り込む時期・費用と採らなかった案 |
| [idea_jit.md](./idea_jit.md) | JIT の設計 — L0/L1/L2 階層、通信プロトコル、状態遷移、トリガー条件 |
| [idea_evaluation.md](./idea_evaluation.md) | 論文評価 — naruby の構成とベンチマーク結果 |
| [idea_variadic.md](./idea_variadic.md) | 可変長子ノード列 (variadic node) のための ASTroGen 拡張の**提案** (未実装) |
| [idea_future.md](./idea_future.md) | 既知の課題と今後の方向（コードサイズ、C 意味論への踏み込み等） |
| [usage.md](./usage.md) | ASTroGen + runtime の実践的な利用ガイド |
| [sample_cli.md](./sample_cli.md) | サンプル共通のコマンドライン (`--aot-compile` / `--run` / `--build` / `--compiled-only` 等) と各サンプルの対応状況 |
| [code_store_quirks.md](./code_store_quirks.md) | Code Store の dlopen まわりの罠と対処 |
| [gc_design.md](./gc_design.md) | precise GC framework (`runtime/precise_gc/`) の設計: sample が差し込む hook・root と WB の規約・検査の仕組み |
| [gc_runtime.md](./gc_runtime.md) | precise GC の 15 backend それぞれの中身と環境変数 |
| [precise_gc_quickstart.md](./precise_gc_quickstart.md) | 既存の sample を precise GC framework に移す手順 |
| [wb_audit.md](./wb_audit.md) | WB 漏れ検出の設計メモ (2026-05 の提案と、その後の status) |
| [gc_vs_mmtk.md](./gc_vs_mmtk.md) | ASTro の precise GC と MMTk の違いの表 |
| [samples.md](./samples.md) | 全サンプル横断の比較・分析 (本文は 2026-05 末時点) |
| [perf.md](./perf.md) | クロスサンプル性能知見集 |
| [current_goals.md](./current_goals.md) | 今の目標と優先度 (lead と agent が todo を選ぶ順) |
| [review_2026-05-21.md](./review_2026-05-21.md)・[ascheme_precise_sp_arg_poc.md](./ascheme_precise_sp_arg_poc.md) | 当時のレビュー・PoC 計画の記録 |
