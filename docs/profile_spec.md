# ASTro のプロファイル（PGO / JIT 共通）仕様案

状態: **案。未実装**（2026-12-07、user との議論のまとめ。経緯と取り下げた案は `~/ruby/src/trials/2026-12-07-astro-pgo-design/README.md` §7〜9）。
目的: プロファイルの取り方・持ち方・使い方を ASTro 側（ASTroGen + runtime）の仕組みにし、JIT と PGO とプロファイルなしの AOT を 1 つの式で扱う。koruby の今の実験（PGCOLD・TYHINT・PGSITE）はこの上に載せ替える。

前提（`docs/idea.md` §2）: 特化コード `SD_<H>` は Merkle ハッシュ H で一意に決まる。特化は DISPATCH の引数を定数にするだけで、deopt は無い。したがって**型やキャッシュの検査は焼いたコードにも必ず残り**、プロファイルが外れても遅くなるだけで正しく動く。

## 1. 用語と式

| 用語 | 意味 |
|---|---|
| E | 入口のノード（メソッド・ブロック・トップレベルの本体の根）。入れ子の本体は別の入口 |
| H | E のハッシュ。プロファイルを**無視して**計算する |
| P | E を走らせて得たプロファイル情報。E の木をたどる順にスロットを並べたもの。これまでの走行の分を合わせたもの（1 回の走行の分は ΔP） |
| D | P から決めた判定。cold の印（回数から決める）と、kind スロットの有効な値（状態そのまま） |
| oE | E に D を組み入れた木（同じ木。印とスロットの値が入っている状態） |
| oH | oE のハッシュ。プロファイルを**含めて**計算する。P が空なら oH は「既定の値」だけで決まる |

```
D  = decide(P)      機械的に出る。規則の版つき。整数だけで計算する
oE = apply(E, D)
oH = hash(oE)       店は H → code だけ。SD_<oH> を引く・無ければ焼く
```

| | P の出どころ | 焼く時期 | 使い始め |
|---|---|---|---|
| AOT（走らせていない） | なし | 前もって | 起動時 |
| JIT | この走行で観測した分 | 走行中（裏で） | 走行の途中から（入口の dispatcher を差し替え） |
| PGO | 前の走行・他のマシンの分 | 前もって、または起動時に店から引く | 起動時 |

## 2. 観測は 2 種類

| 種類 | 覚えること | 合わせ方 | 使い道 |
|---|---|---|---|
| count | 子が走った回数 | 足し算 | cold の判定（比）。数えていないノードの回数の復元 |
| kind | その場所で見た値が「まだ無い / 1 個（その値）/ 2 個以上」 | 平らな束の結び | 焼くときに値を定数にして近道だけ残す。interp も近道を選ぶ |

- kind の値は ASTro から見ると意味のない整数。小さな番号（型の種類、呼び方の種類）でも 64 ビットの id（呼び先の本体の H など）でもよい。意味は言語が決める。
- 回数以外は全部 kind の形に載る（演算子の型、呼び方の種類、呼び先、受け手のクラス）。比（「99% は Integer」）は kind では持たない。1 回でも別の値が来たら「2 個以上」（Truffle DSL の状態ビットと同じ割り切り）。

## 3. node.def の注釈

プロファイル専用のオペランドは足さない。

### 3.1 `@count_profile`（子に付ける。言語のコードは要らない）

```c
node_if(CTX *c, NODE *n, korb_value *slots, NODE *cond, NODE *then_b@count_profile, NODE *else_b@count_profile)
node_begin(..., NODE *body@count_profile, NODE *rescues@count_profile, NODE *ensure_b, NODE *else_b@count_profile, uint32_t flags)
node_resbody(..., NODE *match, NODE *body@count_profile, NODE *next@count_profile, ...)
```

- 意味: この子は、親が 1 回走っても 0 回や何回も走りうる（流れが分かれる先）。
- 付ける基準: 分岐の腕、`&&` / `||` の右辺、ループの cond / body、case の本体、rescue、ブロック、return / raise / break の後ろに来うる文（文の並びの後ろ側）。必ず走る子（`ensure_b`、rescue 節の `match`）には付けない。例外はどこでも起きうるが、全部には付けない。
- ASTroGen が作るもの: 数える走行で、入口とこの子の dispatcher を「回数を足してから本体」の版（種類ごとに生成、中継関数なし）に差し替える。注釈の無い子は親と同じ回数とみなす。
- cold の印を付けてよいのは、この注釈の付いた子だけ。

### 3.2 `@kind_profile(名前…)`（ノードの定義の頭に書く、名前付きのスロット）

```c
NODE_DEF @kind_profile(lk = KORB_KIND_INT, rk = KORB_KIND_INT)
node_plus(CTX *c, NODE *n, korb_value *slots, NODE *left, NODE *right)
{
    RESULT l = EVAL_ARG(c, left);   UNWRAP(l);
    RESULT r = EVAL_ARG(c, right);  UNWRAP(r);
    switch (ASTRO_KIND(lk)) {
      case KORB_KIND_INT:    if (FIXNUM_P(l.value) && FIXNUM_P(r.value) && !overflow) return ...; break;
      case KORB_KIND_FLONUM: if (FLONUM_P(l.value) && FLONUM_P(r.value)) return ...; break;
    }
    ASTRO_KIND_SEE(lk, korb_kind_of(l.value));      /* 近道に入れなかった所で伝える */
    ASTRO_KIND_SEE(rk, korb_kind_of(r.value));
    return korb_general_plus(c, slots, l.value, r.value);   /* 外の関数。近道は持たない（重複させない） */
}

NODE_DEF @kind_profile(calltype)
node_send(..., struct korb_inlcache *ic@ref, ...)
{
    switch (ASTRO_KIND(calltype)) {
      case KORB_SH_ATTR_R: if (korb_class_of(recv) == ic->klass) return ...; break;
      case KORB_SH_CFUNC:  if (korb_class_of(recv) == ic->klass) return ...; break;
    }
    RESULT r = korb_send_cached(c, slots, mid, ic, ...);
    ASTRO_KIND_SEE(calltype, korb_ic_calltype(ic));   /* 埋まった ic から */
    return r;
}
```

- スロットは子の評価に結び付けない。何を・いつ見るかは body が決める（呼び方の種類のように、子を評価しても分からない値がある）。
- `= 値` は初期値（走らせていないときに焼く値）。省略すると 0（近道なし）。
- 受け手と引数は別のスロットにする（組にすると片方が変わっただけで全部消える）。
- 値を求める関数（`korb_kind_of`、`korb_ic_calltype`）は body が直接呼ぶ普通の関数。ASTro には登録しない。

## 4. kind スロットの 1 語

```
[ 値 | poly | visited ]     初期値 = [ 注釈の初期値 | 0 | 0 ]
```

| 操作 | 動き |
|---|---|
| `ASTRO_KIND(名前)`（interp） | visited が立っていて poly でなければ値、そうでなければ 0。1 語をまるごと比べる形に生成する |
| `ASTRO_KIND_SEE(名前, v)`（interp） | visited でなければ「値 = v、visited」。visited で値が同じなら何もしない。違えば poly を立てる。poly なら何もしない |
| `ASTRO_KIND(名前)`（焼くとき） | 定数。visited なら値（poly なら 0）、visited でなければ初期値 |
| `ASTRO_KIND_SEE`（焼くとき） | 空。焼いたコードは観測しない |
| 合わせる（走行・マシンをまたぐ） | visited でない方は無視。両方 visited で値が同じならそのまま、違えば poly |

- 進む向きは一方向（未訪問 → 値 → poly）で戻らない。
- interp での手間: 当たっている間は「1 語を読んで比べる」だけ。ノードごとの初回に汎用の道を 1 回通る。
- 「一度も走らなかった」（未訪問）と「ずっとその値だった」が区別できる。

## 5. cold の判定（count から）

- 付ける（焼く前、interp で数えた P から）: `子の回数 × K < 入口の回数`（整数。K は規則の定数、例 1000）なら cold。今の PGCOLD の「一度も通らない」は K を無限大にした場合。
- cold の子は焼かず、焼いたコードからは子の dispatcher 経由で interp に回す。
- 外す（焼いた後）: 焼いたコードは数えないが、cold の子は interp で走るのでその入口は数えられる。入口の回数は焼いた後は取れないので、外すのは絶対数（N 回以上）で決める。
- ぶれ止めは P の側に入れる（古い回数を減らしながら足し込む等）。前回の判定を見る形にしない（D が P だけの関数でなくなる）。
- 焼いた後に「よく通っていた子が通らなくなった」「値が変わった」には気づけない。正しく動き、速くなり損ねるだけ。

## 6. ハッシュ

- H: オペランドだけ。kind スロットと cold の印は入れない。P を引く鍵。
- oH: オペランド + kind スロットの有効な値（§4 の「焼くとき」の値）+ cold の印。`SD_<oH>` の鍵。
- 入れ子の本体: 外の E の H / oH に中の本体をどう入れるかは未決（§11）。

## 7. P のファイル

- アプリごとに 1 つ。リトルエンディアン、mmap で読む。書き換えは一時ファイル + rename。

```c
struct astro_prof_header {
    char     magic[8];
    uint32_t fmt_version, rule_version;   /* 形の版、decide / apply の版 */
    uint64_t nodedef_hash;                /* 注釈・スロット数が変わったら全部捨てる */
    uint64_t app_key;
    uint32_t nbuckets, nrecords;          /* nbuckets は 2 の冪 */
    uint64_t strtab_off, strtab_len, records_off;
};
struct astro_prof_bucket { uint64_t h; uint64_t rec_off; };   /* 開番地法。H の下位ビットで引く */
struct astro_prof_record {
    uint64_t h, oh;        /* oh は前回の oH の控え（0 = なし） */
    uint64_t calls;        /* 入口の回数 */
    uint32_t nslots, epoch;
    uint64_t slot[];       /* E を先行順にたどり、ノードの中は注釈の宣言順。count は回数、kind は §4 の 1 語 */
};
```

- 読むときは E を同じ順にたどって当てる。スロット数が合わなければその本体の記録を捨てる。
- スロット数（ノードの種類ごと、可変個の子は子の数）は ASTroGen が生成する。
- **持ち運べること**: スロットにアドレス・プロセスの中だけの番号（シンボル id、code repo の番号、ロード順）を入れない。kind の値は決まった列挙値か、本体の H、文字列表の番号。番号の意味を変えたら版を上げる。

## 8. 1 回の走行

1. 本体が初めて呼ばれるとき: H を計算し P の表を引く。
   - 記録があり `SD_<oh>` があれば入口に付ける。
   - 記録があり SD が無ければ、スロットをノードに戻し、cold を判定し、oH を計算して焼く（焼けるまで interp）。
   - 記録が無ければ interp で観測しながら走る。
2. 走行中: 焼いていない本体は数え、kind を進める。焼いた本体は何も観測しない（cold の子の中だけ interp なので観測が続く）。
3. 終了時: ΔP を P に合わせて書き戻す。
4. 走行中に焼き直して入口を差し替えるのは上乗せ（古い SD も正しいので急がない。入口から次に入ったときに効く）。

## 9. L2（`docs/idea_jit.md` §1）

```
初回: ロード時 query(H) → 外れ。温まった後 compile(oH, orig: H, D) → SD_<oH>
次回: ロード時 query(app, H) → oH と SD_<oH>     （手元に H → oH の控えがあれば query(oH) を直接）
```

- 焼く要求には P でなく D を送る。L2 は H の木 + D から oH を計算し直して確かめる。
- 全マシンの P を合わせたいときは ΔP を別の報告として送る（足し算と束の結びなので順不同）。その場合、判定は L2 の 1 か所でして oH を配る。
- 1 マシンの中ではプロセスが ΔP を L1 に送り、L1 がまとめる。L1 が無い間はロック + 読み直して合わせる + rename。

## 10. 分担

| ASTro（ASTroGen + `runtime/astro_prof`） | 言語側 |
|---|---|
| スロット数の表、P ⇔ ノードの読み書き、合わせ方 | 入口の登録 |
| 数える版の dispatcher と差し替え | `@count_profile` を付ける場所の判断 |
| kind の 1 語の進め方、`ASTRO_KIND` / `ASTRO_KIND_SEE` の interp 用・焼く用の展開 | body の switch と `ASTRO_KIND_SEE` の 1 行、値を求める関数 |
| cold の判定と印、H / oH の 2 通りのハッシュ | アプリの区別（app_key）、番号の意味の版 |
| ファイルの読み書き、版の検査 | |

## 11. 未決・確かめていないこと

- interp で `ASTRO_KIND` の比較が 1 つ増える重さ（nbody・optcarrot の `--plain` で時間と分岐予測ミス）。重ければ値ごとに畳んだ dispatcher に付け替える生成に変える（node.def は同じ）。
- 走らせていない AOT で、初期値と違う型の場所（Float の演算など）が外の汎用関数に回る遅さ。
- 入れ子の本体（ブロック）: 外の H が中の木を含むか。含むなら中を変えただけで外の記録が使えなくなる。スロットの並びを本体の境で切るか。
- kind の poly が戻らない件（初期化のときの 1 回の外れ、どこか 1 台の外れで poly になる）。時期ごとに作り直すか、外れた回数を足すか。
- 走行中に入口の dispatcher を差し替えて安全か。裏で焼くときに GC で動くヒープに触れないか。
- kind スロットの置き場（ノードの構造体に ASTroGen が足す欄）によるノードの大きさ。今の `hash_opt` を count に使い続けるか（Hopt との兼ね合い）。
- 同じ設定で 2 回走らせても cold の印が 20〜60 件ずれる（nbody・knucleotide、`~/ruby/src/trials/2026-12-07-koruby-pgcount-cheaper/README.md`）。oH が揃わず焼き直しが増える。原因未調査。
- アプリの区別の決め方（1 台なら main スクリプトの実パス。L2 では他のマシンと揃う名前が要る）。
- 64 ビットの H の衝突（L2 で多数のマシンの分を集める場合）。

## 12. 今の実装との対応（koruby）

| 今 | この案 |
|---|---|
| PGCOLD: 全ノードの dispatcher を数える中継に差し替え、`hash_opt` に回数、`pg_cold` を付けて同じ走行の中で焼く（`sample/koruby/main.c` の `korb_pg_*`） | `@count_profile` の子と入口だけ数える。P をファイルに残す |
| TYHINT: `flags.ty_l` / `ty_r` に見た種類のビット、`korb_tyhint_of` が 1 種類なら手がかり（`sample/koruby/node.h`） | `@kind_profile(lk, rk)` |
| PGSITE: `korb_site_observe` がキャッシュの種類を記録、`sh` オペランドに書く | `@kind_profile(calltype)`。`sh` オペランドは要らなくなる |
| Hopt（`hash_opt`、Horg → Hopt の対応） | H と oH。対応は P の記録の `oh` |

計測済み（sp4、`--plain`、5 回の中央値、interp を 1.00 とした時間）: 全ノードを数える今の形 1.01〜1.42、分岐の先だけ数える + 数える版を生成 1.00〜1.01（optcarrot・nbody・knucleotide・blurhash・matmul。erubi は取れず）。
