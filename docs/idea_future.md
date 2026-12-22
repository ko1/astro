# 既知の課題と今後の方向

核心アイデアは [idea.md](./idea.md)。実装状況は VMIL2025 から PPL2026 (JIT 試作)
を経て、本書執筆時点 (2026 春) までで進んだ部分・未踏部分が混在している。
以下は **現状のステータス** と **未踏領域** を区別して整理。

## 1. 進捗があった項目

### JIT 階層 (L0/L1/L2) — 試作実装済み
- naruby で L0/L1/L2 すべての層を実装し、PPL2026 で試作評価を発表。
- prime? ベンチで JIT-on 1.11s vs JIT-off 13.64s (12× speedup)、キャッシュヒット時は 1.05s。
- L1 デーモン (Ruby) の Unix socket / TCP プロトコルが実用域。
- 設計の詳細は [idea_jit.md](./idea_jit.md)。

### AOT + JIT の併用
- naruby は AOT (PGC) + JIT を共存。koruby / pystro 等は AOT 中心で
  起動時に既存 SD をロードして使う運用が確立。
- 初回ロード時バーストを AOT が吸収、ホットパスを JIT が再最適化、という構図は naruby で実証済み。

### 例外処理
- jstro (longjmp `throw`)、pystro (`try`/`except`/`else`/`finally`/`raise`)、pascalast (catchable `try/except/finally`)、astocaml (例外) がそれぞれ別方式で実装済み。
- 結論: setjmp/longjmp は C で十分扱える。EVAL 本体は触らず、parser-pass + ranges リスト方式で意外と綺麗に書ける ([perf.md](./perf.md) の各サンプル節参照)。

### 静的型サンプル
- pascalast (Pascal)、castro (C subset)、astocaml (OCaml subset)、wastro (Wasm 1.0) が静的型側を埋めた。
- 結論: 静的型情報を活かした **算術ノードの per-type 分裂** + AOT が、`fpc -O3` 等のネイティブコンパイラと張り合えるケースが出ている (pascalast のタイト数値ループ)。

### 独自ローダ — 実装済み (x86-64 Linux、opt-in した言語だけ)
- `runtime/astro_loader.c` が patch SD (`op/SD_<h>.o`) をノードごとにコピーし、ノードの値で再配置して織り込む。
  arch の backend は `runtime/loader/arch_x86_64.h` だけが有効 (`arch_aarch64.h` は未実装の印、2026-12-06 にコードで確認)。
- 使うのは `ASTRO_NODEHEAD_POOL` で opt-in した言語だけで、2026-12-06 時点では koruby だけ。他の言語は今も `all.so` を dlopen する。
- 設計は [idea_code_store.md](./idea_code_store.md) 第 2 章。dlopen の罠 ([code_store_quirks.md](./code_store_quirks.md)) は dlopen を使う経路には残る。

## 2. 未踏 / 検討中

### 独自ローダの残り
- aarch64 など x86-64 以外の backend。
- opt-in していない言語は dlopen のまま。

### コードストア上限サイズ
- 現在は生成コードを削除しない → 実運用では LRU 等で上限管理が必要。

### 投機的プリフェッチ
- L2 への query が h1, h2, h3... と連続する場合、h4, h5... を投機的にプリフェッチ可能。

### コードサイズ膨張
- 部分評価を無差別に適用するとコードサイズが爆発。
- ハッシュ関数のカスタマイズ (`@ref` で副情報をハッシュから外す等) で制御可能。
- 静的型サンプル (pascalast / wastro) は per-type 分裂でノード数が増えやすく、ここの管理が今後も課題。

### C 意味論への踏み込み

現方針は「EVAL body は不透明テキスト、ASTroGen は C パーサを持たない」([idea.md](./idea.md) §2.3)。
ただしこれは絶対の原則ではなく、将来的には C の意味論に踏み込まないと届かない変換・最適化が
あるという認識。動機の例:

- **継続渡し (CPS) 変換** — first-class continuation や generator 等のサポートには
  EVAL body 自体の変形が必要になる
- **対象言語変数の C 変数化** — lvar をフレーム slot ではなく C ローカル変数に載せ、
  C コンパイラの register allocation に乗せる。body 中のどこで変数が read/write
  されるかの解析が要る
- 実行時 VALUE の literal 焼き込み — body 中のどの式が定数化できるかの特定
- ノード横断の guard 除去や escape analysis — gcc に外注できるのは 1 つの SD に
  インライン化された範囲内だけ

「C パーサをフルに書く」前の中間地点の候補:

1. **アノテーション方式** — `@pure` / `@no_gc` 等、意味論的事実をユーザに宣言してもらう。
   解析なしで semantic facts だけ得る。`@ref` / `@eval` の延長線上で現設計と整合的
2. **libclang / tree-sitter の借用** — パーサを書かずに借りる。限定的な解析は可能だが、
   build 依存が重くなり ASTro の軽量性と相性が悪い
3. **body を C サブセット (DSL) に制限** — 新規には現実的だが、既存サンプルの
   node.def 資産が障壁

立場別の損得（現状維持を含む 4 案）:

| 案 | ASTro 提供者 | 言語実装者 | 言語利用者 |
|---|---|---|---|
| 現状 (C パーサなし) | ◎ astrogen を軽量に維持できる | ◎ C をそのまま書ける。制約なし | −（基準点。CPS 由来の機能・速度は来ない） |
| アノテーション | ○ パーサ不要のまま拡張できて最安。嘘アノテーション起因の不具合は framework の評判に返る | △ 記述負担増。嘘を書くと miscompile という新バグクラス。opt-in なら書かない自由は残る | ✗ 実装者の嘘が「原因不明のクラッシュ」として手元に漏れる |
| libclang 借用 | ✗ 重い依存・保守・「軽量」という売りの毀損 | ○ 書き味は不変。増えるのはビルド依存だけ | ○ 解析をビルド時に閉じれば漏れなし（specialization 時に解析が要る設計だと JIT で利用者環境に依存が漏れる） |
| C サブセット DSL | ✗ パーサ+意味論を自前で書く＝最高コスト | ✗ 表現力制限 + 既存 node.def 資産の書き直し | △ 実装者が表現できない分が言語の質として間接的に効く |

観察:

- **利点（継続・generator・速度）は目的から来る** — 実現すればどの手段でも利用者に同じように届く
- **コストは手段から漏れる** — 漏れる先が案ごとに違う。利用者は手段から得をしないので、
  利用者視点の選定基準は「どれが一番漏れてこないか」だけ
- 提供者最安のアノテーション案は利用者に一番危なく、利用者に一番安全な libclang 案は
  提供者が一番つらい、と立場で評価が割れる。全員 ✗ がないのは現状維持のみ（目的も得られないが）
- **最高性能はフル意味論側にある** — gcc が見えるのは 1 SD に展開された C の範囲だけで、
  言語レベルの不変条件 (tag/boxing、escape、deopt 可能点) は見えない。unboxing・
  ノード横断 guard 除去・CPS・lvar の C 変数化は「body の意味論を持つ側」にしかできない。
  上限は「現状 < アノテーション < 限定解析 < フル意味論」で単調に上がり、追い詰めた先は
  Truffle / RPython の領分 (フレームワークが実装言語の意味論を所有する) に収束する
- ただし **content-addressed code store と「C ソースを IR にして backend を外注」は
  意味論の所有と直交** — フル意味論に踏み込んでも、変換後の C を吐いて Horg/Hopt で
  共有する ASTro の骨格は保てる。backend まで自前の Truffle/RPython に対する差別化は
  踏み込んだ後も残る。論点は性能-コスト曲線の knee の位置で、「意味論なし + gcc で
  どこまで詰められるか」の実証が現サンプル群

いずれもコスト大。まずアノテーション方式（opt-in + 嘘検出の検証ツール併設が前提）で
意味論なしにどこまで粘れるかを見極めてから、が現実的な順序か。

### 統一 GC 基盤
- libgc (Boehm) を使う sample が多い (2026-12-06 に Makefile とソースを grep: abc / ancaml / anlox / anpy / arawk / ascheme / asom / astocaml / astr / baruby / pystro)。自前 mark-sweep が一部 (luastro)、CRuby GC 流用 (abruby)。
- precise GC framework は実装済み: `runtime/precise_gc/` に 15 backend、使う sample は `baruby_precise` (最小の reference) / `ascheme_precise` / `koruby` (既定 `copy_gen`)。設計は [gc_design.md](./gc_design.md)、各 backend は [gc_runtime.md](./gc_runtime.md)、移行手順は [precise_gc_quickstart.md](./precise_gc_quickstart.md)。
- 次は cokoruby (計画中 2026-12-05): koruby を保守的な GC で作り、正確な GC と比べる (`sample/cokoruby/README.md`)。
