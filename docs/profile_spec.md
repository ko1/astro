# ASTro のプロファイル（PGO / JIT 共通）仕様案 第 2 版

状態: **案。未実装**（2026-12-07）。第 1 版を Codex にレビューしてもらい、指摘をコードで確かめて直したもの。
指摘の解説は付録 A、レビューの全文は `~/ruby/src/trials/2026-12-07-astro-profile-spec-codex-review/review.md`、議論の経緯は `~/ruby/src/trials/2026-12-07-astro-pgo-design/README.md` §7〜9。

目的: プロファイルの取り方・持ち方・使い方を ASTro 側（ASTroGen + runtime）の仕組みにし、JIT と PGO と「走らせていない AOT」を 1 つの式で扱う。koruby の今の実験（PGCOLD・TYHINT・PGSITE）はこの上に載せ替える。

## 0. 第 1 版からの変更

| # | 第 1 版 | 第 2 版 | 理由（付録 A の番号） |
|---|---|---|---|
| 1 | P の鍵は H | **（アプリ、Hn）**。Hn は H に名前（`@sym` のオペランドの名前の文字列）を足したハッシュ。**コードの鍵（H・oH）には名前を入れない** | H は名前を含まないので、名前だけ違う同じ形の本体のプロファイルが混ざる（A4）。コードは名前違いでも共有したい（走らせていない AOT で SD が増えない） |
| 2 | kind の例は型の検査だけ | kind は「**どの近道を試すかを選ぶ値**」。今ある検査（再定義・キャッシュの種類など）は全部残す | 検査を省くと再定義の後に誤動作する（A1） |
| 3 | スロットは 64 ビットの値 + 2 ビット | 値は **62 ビットまで** | 1 語に入らない（A5） |
| 4 | 伝えるのは近道に入れなかった後、send は呼び出しの後 | 伝えるのは**呼ぶ前**。「近道の検査に通ったら全スロットの値が決まる」場合だけ、外れたときだけ伝えてよい | 呼び出しの後だとキャッシュが別の呼び出しの状態になりうる。見ていないスロットを取りこぼす（A5） |
| 5 | 注釈の無い子は親と同じ回数とみなす | 注釈の無い子は**測っていない**。同じと保証できる所だけ復元する | 前の引数が例外で終わる・retry・redo などで崩れる（A6） |
| 6 | 回数は 1 種類 | 「全部数えた期間の回数」と「焼いた後に cold の子を通った回数」を**別の欄**に | 期間の違う数を足すと比がおかしくなる（A7） |
| 7 | oH = 印を付けた木のハッシュ | oH = **先に決めた生成の計画**のハッシュ。計画を決めてから oH と生成物の両方を作る | 今の生成は途中で「中に展開しない」を変えるので、鍵と中身がずれうる（A3） |
| 8 | 走行中の入口の差し替えも流れに入れる | **後の段に回す**。必要な決まり（寿命・裏のスレッドへの渡し方）だけ書いておく | 止まっている fiber が古いコードを使う。ノードは major GC で解放されうる（A2） |
| 9 | P のファイルはスロット数だけ検査 | 本体ごとに**形のダイジェスト**。版を 4 つに分ける。ロックは別のファイル | 並びの違いを検出できない（A8） |
| 10 | interp は状態を読んで分岐する（B） | B を目標にするが**測ってから決める**。今の koruby は「interp は手がかりを見ない」（A） | B は今より重くなりうる（A9） |
| 11 | `compile(oH, orig: H, D)` | 元の木（生成の入力）も渡す。コードの問い合わせと、おすすめの D の問い合わせを分ける | L2 が木を持っていない（A10） |

## 1. 前提と用語

前提（`docs/idea.md` §2）: 特化コード `SD_<鍵>` は鍵で一意に決まる。deopt は無い。だから**型やキャッシュの検査は焼いたコードにも必ず残り**、プロファイルが外れても遅くなるだけで正しく動く。

| 用語 | 意味 |
|---|---|
| E | 入口のノード（メソッド・ブロック・トップレベルの本体の根）。入れ子の本体は別の入口 |
| H | E のハッシュ（今の HASH）。`@sym`・行番号・キャッシュは入らない。プロファイルも入れない |
| Hn | H に、`@sym` のオペランド（メソッド名・ivar 名など）の**名前の文字列**を足したハッシュ。番号でなく名前なので、どのプロセスでも同じ。P を引く鍵にだけ使う |
| P | E を走らせて得たプロファイル情報。E をたどる順に並べたスロット。これまでの走行の分を合わせたもの（今回の走行の分は ΔP） |
| D | P から決めた判定。cold の印と、kind スロットの「焼くときに使う値」 |
| 計画 | D と、生成の都合（展開の予算・循環）から決めた「どの子を中に展開し、どの子を dispatcher 経由にし、どの値を定数にするか」 |
| oH | 計画のハッシュ。`SD_<oH>` の鍵 |

```
D    = decide(P)          機械的。整数だけ。規則の版つき
計画 = plan(E, D)          機械的。生成を始める前に全部決める
oH   = hash(計画)
SD   = generate(計画)      生成の途中で計画を変えない
```

| | P の出どころ | 焼く時期 | 使い始め |
|---|---|---|---|
| 走らせていない AOT | なし（D は初期値だけ） | 前もって | 起動時 |
| PGO | 前の走行・他のマシンの分 | 前もって、または起動時に店から引く | 起動時 |
| JIT（後の段） | この走行で観測した分 | 走行中 | 走行の途中から |

## 2. 観測は 2 種類

| 種類 | 覚えること | 合わせ方 | 使い道 |
|---|---|---|---|
| count | その辺（親から子への呼び出し）を通った回数 | 足し算（あふれたら最大値で止める） | cold の判定 |
| kind | その場所で見た値が「まだ無い / 1 個（その値）/ 2 個以上」 | 下の結びの規則 | どの近道を試すかを選ぶ |

- kind の値は ASTro から見ると意味のない整数（62 ビットまで）。型の種類・呼び方の種類のような小さな番号でも、呼び先の id でもよい。意味は言語が決める。
- 比（「99% は Integer」）は kind では持たない。1 回でも別の値が来たら「2 個以上」。

## 3. node.def の注釈

プロファイル専用のオペランドは足さない。今ある `@eval` / `@ref` / `@eval_all` はそのまま使い、注釈を重ねる。

### 3.1 `@count_profile`（子に付ける。言語のコードは要らない）

```c
node_if(..., NODE *cond, NODE *then_b@count_profile, NODE *else_b@count_profile)
node_begin(..., NODE *body@count_profile, NODE *rescues@count_profile, NODE *ensure_b, NODE *else_b@count_profile, uint32_t flags)
node_resbody(..., NODE *match, NODE *body@count_profile, NODE *next@count_profile, ...)
```

- 意味: この辺の通った回数を独立に数える。cold の候補にしてよい。
- 付ける基準: 流れが分かれる先（分岐の腕、`&&` / `||` の右辺、ループの cond / body、case の本体、rescue、文の並びの後ろ側）。
- **注釈の無い子は「測っていない」**。回数を使う判定の対象にしない。
- 数え方: 数える走行で、入口とこの子の dispatcher を「回数を足してから本体」の版（ASTroGen が種類ごとに生成、中継関数なし）に差し替える。
- ブロックの本体は別の入口なので、その入口の回数として数える（渡す側の親の回数からは分からない）。
- 回数の置き場はノードの `hash_opt` と兼用しない（今の PGCOLD は兼用している）。
- **koruby の今の実装（2026-12-08）とのずれ**: 入口と子の回数は `head.hash_opt` に置いている（`sample/koruby/korb_prof.c`）。集める走行（`--plain`）は焼かず Hopt を計算しない、焼く走行は回数をノードに書かず P から読むので、同じプロセスで衝突しない。ノードに欄を足すと全ノードが大きくなるため。JIT（同じ走行で集めて焼く）に進むときに直す。数える dispatcher も種類ごとの生成でなく中継関数 1 つ（`korb_prof_count_entry`）。

### 3.2 `@kind_profile(名前…)`（ノードの定義の頭に書く、名前付きのスロット）

kind は「**どの近道を試すか**」を選ぶ値。近道の中の検査（型・あふれ・再定義・キャッシュが当たっているか）は今のまま全部残す。

```c
NODE_DEF @kind_profile(ty)
node_opt_plus(CTX *c, NODE *n, korb_value *slots, korb_ref lhs@eval, korb_value rhs@eval, uint64_t flink)
{
    const korb_value l = KORB_REF_GET(lhs);
    if (LIKELY(!c->basic_op_redefined)) {                                /* 再定義の検査は残る */
        switch (ASTRO_KIND(ty)) {
          case KORB_TY2(KORB_TY_FLO, KORB_TY_FLO):
            if (LIKELY(KORB_FLOAT_P(l) && KORB_FLOAT_P(rhs))) return ...;
            break;
          default:                                                       /* 手がかり無し・その他: 今と同じく Integer を試す */
            if (LIKELY(FIXNUM_P(l) && FIXNUM_P(rhs))) { ...あふれなければ return...; }
        }
    }
    ASTRO_KIND_SEE(ty, KORB_TY2(korb_kind_of(l), korb_kind_of(rhs)));   /* 近道が外れたときだけ伝える */
    return korb_plus_generic(c, slots - 1, lhs, rhs, flink);
}
```

**伝えるのは、選んだ近道が外れたときだけ**（段 0 の計測で決定、2026-12-07）。近道の検査が通ったなら種類は記録どおりなので、書くことが無い。一度も外れない場所は未訪問のまま = 初期値の近道で、実際に通っていた道と同じ。近道の前で毎回伝える形は、interp で命令 +4.1〜14.0% だった（`~/ruby/src/trials/2026-12-07-koruby-interp-kind-ab/`）。外れたときだけにすると、nbody は今より速く（命令 −5.5%）、optcarrot は命令 +1.8%、ほかは +0.6〜1.8% で時間の差は見えない（`…-interp-kind-ab2/`）。

（今の `sample/koruby/node.def` の `node_opt_plus` とほぼ同じ形。違いは、手がかりが `korb_tyhint_t ty` オペランドでなくスロットになること。）

```c
NODE_DEF @kind_profile(calltype)
node_send(..., struct korb_inlcache *ic@ref, ...)
{
    korb_send_resolve(c, ic, recv, mid, ...);                 /* キャッシュを引く・外れたら埋める。Ruby のコードは走らない */
    ASTRO_KIND_SEE(calltype, korb_ic_calltype(ic));           /* 呼ぶ前に、今回決まった呼び方を伝える */
    switch (ASTRO_KIND(calltype)) {
      case KORB_SH_ATTR_R: if (今のキャッシュが attr reader で、クラスが合う) return ivar を読む; break;
      case KORB_SH_CFUNC:  if (今のキャッシュが C の関数で、クラスが合う)   return 直接呼ぶ;   break;
    }
    return korb_send_dispatch(c, slots, ic, ...);             /* 汎用の呼び出し */
}
```

- 伝える場所は**呼ぶ前**。Ruby のコードを走らせた後でキャッシュを読み直さない。
- 「近道の検査に通ったら、全スロットの値が決まる」ノードでは、近道に入れなかった所でだけ伝えてもよい（手間が減る）。そうでなければ近道の前に置く。
- 値を求める関数（`korb_kind_of`、`korb_ic_calltype`）は body が呼ぶ普通の関数。ASTro には登録しない。
- 初期値（走らせていないときに使う値）は `@kind_profile(名前 = 値)` で書ける。省略は 0 = `default` の道。
- **koruby の今の実装（2026-12-08）とのずれ**:
  - 算術・比較・`[]` の 11 ノード（`@kind_profile(ty)`）: interp が kind を読むのは `KORB_INTERP_KIND=1`（K1、既定）のとき。0（K0）では interp は読まない。K0 の集める走行は「外れたときだけ」でなく毎回観測する（読まない interp は既定の近道 = Integer で外れないので、外れたときだけにすると Integer と Float が混ざる場所が Float だけに見える）。
  - 呼び出しの種類（node_call / node_send の `@kind_profile(sh, korb_sitehint_t)`）: interp は sh を読まないので、集める走行は K0・K1 とも毎回観測している（`korb_site_observe`、`vm->site_observe`）。「外れたときだけ」にするには interp が sh を読む形が要る（未着手）。
  - 初期値の `= 値` の書き方は入れていない（全部 0）。

## 4. kind スロット

見方（user 2026-12-08「言語が使えるキャッシュって感じだなあ」）: kind スロットは、ASTro が各ノードに用意する「言語が値の意味を決められる 1 語のキャッシュ」。interp では前回の種類から近道を選ぶキャッシュ（B が既定）、焼くときは定数、P では次の走行への引き継ぎ、と 3 通りに使う。1 つの値に落ち着く性質のもの（演算の型、呼び出しの種類）は kind スロットに、中身が入れ替わるもの（メソッドのキャッシュ本体）は言語の `@ref` のキャッシュに置く。

```
1 語 = [ 値（62 ビット） | poly | visited ]
```

| 状態 | 意味 |
|---|---|
| 未訪問（visited = 0） | まだ一度も伝えられていない |
| 値 v（visited = 1、poly = 0） | 伝えられた値は v だけ |
| poly（poly = 1） | 2 種類以上の値が伝えられた |

結び（走行中の `SEE` も、走行・マシンをまたいで合わせるときも同じ）:

| | 未訪問 | 値 w | poly |
|---|---|---|---|
| **未訪問** | 未訪問 | w | poly |
| **値 v** | v | v = w なら v、違えば poly | poly |
| **poly** | poly | poly | poly |

- 順番によらず、何度合わせても同じ結果になる。戻らない。
- `ASTRO_KIND(名前)` が返す値:

| | 未訪問 | 値 v | poly |
|---|---|---|---|
| interp | 0 | v | 0 |
| 焼くとき（定数） | 注釈の初期値 | v | 0 |

- 0 は「手がかり無し」で、switch の `default` に行く。値 0 は伝えられない（言語側は 0 を使わない）。
- 更新は VM が直列に行う前提（複数のスレッドが同時に書くと、違う値が上書きされて 1 種類に見える）。別のスレッドに渡すときは写しを渡す。
- 焼いたコードは伝えない（`ASTRO_KIND_SEE` は空）。

## 5. cold の判定

回数の欄は 2 種類。混ぜない。

| 欄 | 数える期間 | 使い道 |
|---|---|---|
| `calls`（入口）と `@count_profile` の各スロット | その本体を**全部 interp で数えながら**走った期間だけ | cold を付ける |
| 各 `@count_profile` スロットの `after`（もう 1 欄） | その本体を焼いたコードで走っている間に、cold の子を通った回数 | cold を外す |

- 付ける: `calls ≥ 最低数` かつ `子の回数 × K < calls`（整数、あふれに注意）なら cold。数えていない（calls = 0）本体は判定しない。今の PGCOLD の「一度も通らない」は K を無限大にした場合。
- cold の子は中に展開せず、焼いたコードからは子の dispatcher 経由で呼ぶ（今ある「展開の予算切れ」と同じ `astro_sd_indirect` の経路。呼び出しの決まり・例外・return・break の扱いは変わらない）。
- 外す: `after ≥ N` なら cold を外す（絶対数）。
- 今回の分（ΔP）と、ファイルから読んだ分（P）は別に持つ。読んだ P をノードに書き戻して続きから数えない（終了時に足すと二重になる）。
- 古い回数を減らす仕組みは最初は入れない（入れると、合わせる順番で結果が変わる）。
- 焼いた後に「よく通っていた子が通らなくなった」「値が変わった」には気づけない。正しく動き、速くなり損ねるだけ。

## 6. 計画と oH

今の生成（`runtime/astro_code_store.c` の `SPECIALIZE`）は、生成の途中で「この子は中に展開しない」（`no_inline`）を決める（予算切れ・循環）。鍵（Hopt）はその印を含み、ノードに覚えてあるので、後から印が変わると鍵と中身がずれうる。そこで順番を変える。

1. 計画を作る: E をたどり、子ごとに「中に展開 / dispatcher 経由（cold・予算・循環）」、kind スロットごとに「焼く値」、そのほか生成に効く選択を決める。
2. oH = 計画のハッシュ。入れるもの: 今の H に入っているもの + 子ごとの展開の選択 + kind スロットの位置と焼く値 + 中に展開する子の鍵。
3. 計画どおりに生成する。途中で変えない。
4. 走らせていない AOT も同じ手順（D が初期値だけ）。

- 入れ子の本体（ブロック）: 外の計画はブロックの入口を走行時に結ぶ（中に展開しない）。P の並びも入口の境で切る。将来ブロックを外に展開するなら、中の oH を外の計画に入れる。
- コンパイラ・生成器・ヘッダ・設定・CPU の互換は、oH でなく店の側の ID で見る（`docs/code_store_api.md`）。
- H は 64 ビット。他のマシンと共有する（L2）前に、幅を広げるか、照合用のダイジェストを足す。

## 7. P のファイル

- アプリごとに 1 つ。固定幅・リトルエンディアン。mmap で読み、オフセットと長さを検査してから使う。
- 書き戻し: **別のロックファイル**を取り、最新を読み直し、今回の ΔP を合わせ、同じディレクトリの一時ファイルに書いて rename。

```c
struct astro_prof_header {
    char     magic[8];
    uint32_t fmt_version;        /* このレイアウト */
    uint32_t schema_version;     /* 何を数え・何の値を伝えるか（言語側の番号の意味を含む） */
    uint32_t rule_version;       /* decide / plan の規則 */
    uint32_t reserved;
    uint64_t app_key;
    uint32_t nbuckets, nrecords;
    uint64_t strtab_off, strtab_len, records_off;
};
struct astro_prof_record {
    uint64_t hn;                 /* E の名前込みのハッシュ（引く鍵） */
    uint64_t h;                  /* E のハッシュ（名前なし。検査用） */
    uint64_t shape;              /* 形のダイジェスト: たどった順のノードの種類・辺・スロットの名前と種類 */
    uint64_t oh_hint;            /* 前回の oH。rule_version と店の互換 ID が同じときだけ使う控え */
    uint64_t calls;
    uint32_t nslots, reserved;
    uint64_t slot[];             /* E を先行順、ノードの中は注釈の宣言順。count は 2 語（回数、after）、kind は 1 語 */
};
```

- 引く鍵は hn。shape が合わなければその記録は捨てる。
- 名前だけ違う 2 つの本体（`x.foo` と `x.bar`）は、P は別々。判定 D が同じなら oH も同じで、焼いたコードは 1 つを共有する。D が違えば別のコードになる。
- 判定の規則だけ変わったとき（rule_version）は、P はそのまま使い、D と oH を計算し直す。
- 持ち運べること: スロットにアドレス・プロセスの中だけの番号（シンボル id、ロード順）を入れない。文字列を指す値は、ファイルをまたいで比べる前に文字列そのものに戻す。

## 8. 1 回の走行（最初の段: 起動時だけ使う）

1. 本体が初めて呼ばれるとき、Hn で P を引く。
   - 記録があり、`oh_hint` が使えて `SD_<oh_hint>` が店にあれば、入口に付ける。
   - 記録があるが SD が無ければ、D → 計画 → oH を求めて焼く（焼けるまで interp。焼くのは終了時や別の機会でもよい）。
   - 記録が無ければ、interp で数えながら・伝えながら走る。
2. 走行中: 焼いていない本体は観測する。焼いた本体は cold の子の `after` だけ増える。
3. 終了時: ΔP を P に合わせて書き戻す。

走行中に焼き直して入口を差し替える（JIT）のは後の段。そのとき要る決まり:
- 裏のスレッドには、VM の側で作った**変わらない写し**（生成の入力）を渡す。生のノードは渡さない（ノードは動かないが、major GC で使われなくなった単位ごと解放される）。
- 差し替えるときに、対象の入口がまだ生きているか確かめる。
- 古いコードとその付属物は、それを使っている実行（止まっている fiber を含む）が無くなるまで残す。

## 9. L2（`docs/idea_jit.md` §1）

| 問い合わせ | 鍵 | 返るもの |
|---|---|---|
| コードがあるか | 店の互換 ID + oH | コード一式 |
| おすすめの判定 | アプリ + Hn | D と oH（世代つき。古い返事で新しい選択を上書きしない） |
| 焼いてほしい | oH + 生成の入力（木）+ D | L2 が計画と oH を計算し直して確かめ、コード一式を返す |
| 観測の報告 | アプリ + Hn + ΔP + 報告の id | （同じ報告を 2 回足さないよう id で除く） |

## 10. 分担

| ASTro（ASTroGen + `runtime/astro_prof`） | 言語側 |
|---|---|
| たどる順の定義と形のダイジェスト、スロット数 | 入口の登録、名前の引き方（番号 → 名前） |
| 数える版の dispatcher と差し替え | `@count_profile` を付ける場所 |
| kind スロットの結び、`ASTRO_KIND` / `ASTRO_KIND_SEE` の展開（interp・観測する版・焼く版） | body の switch と検査、`ASTRO_KIND_SEE` の 1 行、値を求める関数 |
| cold の判定、計画、oH | 番号の意味と schema_version、アプリの区別 |
| ファイルの読み書き・合わせ方・版の検査 | |

ASTroGen が持つのは小さな共通部分だけ。値の分類と検査は言語側。koruby 以外でも使える（例: `sample/ascheme/node.def` の `node_if` も条件付きの子を持つ）。

## 11. 段取り

| 段 | やること |
|---|---|
| 0 | 測る: (a) interp で kind を読んで分岐する形（B）と、今の形（interp は見ない + 観測する版）の時間・命令数・分岐予測ミス（nbody・optcarrot の `--plain`）。(b) 同じ設定で 2 回走らせると cold の印が 20〜60 件ずれる原因 |
| 1 | `@count_profile` と P のファイル。koruby の PGCOLD を載せ替える（Hn、回数の 2 欄、計画から oH） |
| 2 | 小さいサンプル（ascheme など）で、言語によらず動くことを確かめる |
| 3 | `@kind_profile` で TYHINT・PGSITE を載せ替える |
| 4 | L2、走行中の差し替え |

どこまでできたか（koruby、2026-12-08、試作の記録は `~/ruby/src/trials/2026-12-07-koruby-profile-proto/`、使い方は `sample/koruby/docs/pgo.md`）:
- 段 0: 済み（interp の kind は「外れたときだけ」の形、cold の印のぶれは反復回数の違い）。
- 段 1: 済み。P のファイル（§7、Hn・shape・回数 2 欄・kind スロット）、`@count_profile`（8 ノード）、cold の判定（§5）、計画から oH（§6、`korb_spec_plan`）。PGCOLD（`KORUBY_PGCOLD`）はこの経路に置き換えて消した。ずれ: 回数の置き場（§3.1 の注記）、走らせるときに `KORUBY_PROFILE` は要らない（PGSD はソースの位置で引く `hopt_index.txt`。焼き直しで作り直す。profproto-9）。K1（interp が kind を読む、近道が外れたときだけ記録）は既定。P の kind の `unvisited` は「近道で済んで一度も外れなかった」も含み、サイトが動いたかどうかは表さない（codex レビュー 12/08 の指摘）。
- 段 2: していない（ASTroGen の共通部への切り出しもまだ。koruby_gen.rb と korb_prof.c の中）。
- 段 3: 済み。算術・比較・`[]` の 11 ノードと node_call / node_send（呼び出しの種類）を `@kind_profile` に。`KORUBY_TYHINT` の経路は消した。ずれは §3.2 の注記。
- 段 4: していない。
- 既定（環境変数なし）では集める・焼く・使うのどれも動かない。interp は K1（kind を読み、外れたときだけ記録）が既定（user 2026-12-08 了承）。

## 12. 未決

- interp を B にするか: **決定（user 2026-12-08「いいよ！」）: B を既定にする**（interp が kind を読み、近道が外れたときだけ記録する。koruby の `KORB_INTERP_KIND=1`）。費用は Float の少ないベンチで命令 +0.6〜1.8%、時間には見えない。nbody の interp は 46 → 41〜42 ms。記録 ~/ruby/src/trials/2026-12-07-koruby-profile-proto/README.md の 5〜7 回目。
- Hn に足すのは `@sym` の名前だけ。リテラルの値（`:foo`・Bignum・文字列など）は Hn にも H にも足さない（即値は今までどおり H に入る）。シンボルのリテラルは今も H では定数扱い（`koruby_gen.rb` の `hash_call`）。以前ここに「番号が H に入っている」と書いたのは誤りで、撤回。
- 名前まで同じ本体（例: 2 つのクラスの `def label = @name.to_s`）は同じ Hn になり、P を共有する。まず Hn だけで始め、観測の食い違いを数えてから、入口の識別を足すか決める。
- リテラルを運ぶ形（シリアライズ）はハッシュとは別の話。`--build` の埋め込みと L2 に木を送るときに使う。設計は別に書く。
- kind の poly が戻らない件（初期化のときの 1 回の外れで poly になる）。時期で区切るか、外れた回数を足すか。
- kind スロットと回数の置き場によるノードの大きさ。
- 並行（複数スレッド）での更新の決まり。
- 64 ビットの H の幅。

## 13. ivar の shape（案、2026-12-09。user のレビュー前）

user 2026-12-09「まず、PGO で shape どうするか fix してから」。koruby の試作は branch `worktree-agent-a4304be5015ba8ffe`、記録は `~/ruby/src/trials/2026-12-09-koruby-pgo-shape/README.md`。
前提（`sample/koruby/docs/todo.md` の「見た値そのもの」の項）: プロファイルは inline cache（IC）の中身を読む。shape_id は走行ごとに作られた順の番号なので、そのまま D・H・SD に焼かない。koruby の shape は VM 全体で 1 本の木（root = 1、辺は足した ivar の名前）で、root からの ivar の名前の並びで一意に決まる。shape はクラスに依らない。

### 13.1 (a) ivar の IC を 4 entries に

- `struct korb_ivgcache`（node_ivar_get）: entry 0〜3 =（shape_id, slot）を来た順に入れる。**順番は不変**: 外れたら walk して空いている最初の entry に入れる。当たりで何も書かない（LRU なし）。4 つ埋まった後の 5 つ目からは walk（`korb_shape_index_cached`）で、`mega` に 1 を立てる。send の IC（ic4）と同じ規則。
- mega の地点（D は付かない）だけ、外れの道で walk したとき（4 つのどれにも当たらなかったとき）に entry 0 をその shape に入れ替える（同じ shape が続けば node の中で当たる）。無い ivar（slot −1）は entry 0 に入れない（入れ替えない）。entry 1〜3 は来た順のまま。user 2026-12-09「4 枠が埋まってたら、１枠目を入れ替える、でいい？」。前の版（entry 0・1 を最後の 2 つに書き換える）と書かない版の数字は trials の README。
- slot = -1 は「その shape にはその ivar が無い」（読むと nil）。今の 2 entries 版の 2 つ目の使い方と同じ。
- 速い道は変えない: node の中で見るのは今と同じ entry 0・1。entry 2・3 は外れの関数（`korb_ivar_get_alt`）で見る。
- クラスの受け手（`KORB_IVC_CLASS`、クラスの ivar は hash の中）は entry 0 が空かクラスのときだけ entry 0 に入れる（オブジェクトの shape の並びを崩さない）。
- 大きさ: 16 → 36 バイト（node_ivar_get のノードだけ。D の 32 バイトと合わせて +52）。
- node_ivar_set / node_ivar_arith の IC（`korb_ivcache`、1 entry + 遷移元）は今回は変えない（13.6）。

### 13.2 (b) 観測から D を作る規則

- 集める走行（`--plain` + `KORUBY_PROFILE`）の終了時に、各 ivar の地点の IC を読む（`korb_prof_shapes` の RECORD）。P のスロットは地点ごとに 5 語: `[状態, digest × 4]`。状態 = visited（bit 0）| mega（bit 1）。digest = その shape の ivar の名前の並びのハッシュ（13.3）。クラスの受け手の entry は digest にしない（visited だけ立てる）。
- 合わせ方（走行・ファイルをまたいで、§4 の結びの 5 語版）: digest の和集合（前からある方が先、重複は 1 つ）。5 種類以上になるか、どちらかが mega なら mega。visited は or。順番によらず集合と mega は同じ（並びは前からある方が先）。
- D: visited かつ mega でない地点の digest（1〜4 個）。名前から今の走行の shape を引き（13.5）、ノードの名前の ivar の位置を slot にする。mega・未訪問・クラスだけの地点は D なし（今と同じ道）。
- 「4 種類まで」で足りる割合: railsbench の ivar_get の実行の 95.1%、optcarrot は 99.8% が 1 種類（`~/ruby/src/trials/2026-12-09-koruby-pgo-next-count/`）。

### 13.3 (c) D の形と P への保存

- operand の型 `korb_shapes`（node.h: `struct korb_shape_d { uint32_t id; int32_t slot; }` × 4）を node_ivar_get に足す。扱いは型で決める（`koruby_gen.rb` の OPERAND_TYPES に 1 行）:

| 欄 | korb_shapes |
|---|---|
| 保存（P） | shape は名前の並びで保存: スロットには digest、名前そのものは P の shapes 節（`shapes_off`、要素 = `digest u64, 名前の数 u32, バイト数 u32, 名前（NUL 区切り、root 側から）`、8 バイト境界）。P の形式は fmt 2・schema 2（同じアプリの前の形式の P は、集める走行が読まずに書き直す） |
| P の記録（Hn の walk） | `korb_prof_shapes(w, &pd, &ic, name)`: その地点の IC と ivar の名前は、同じノードの `struct korb_ivgcache *` と `korb_id` の operand を型で引いて渡す（生成器の `%{op:<type>}`、ノードの名前で結び付けない） |
| 保存（--build の AST） | 持たない（`KORB_SHAPES_NONE`）。D は走るときにアプリの P から付ける |
| H | slot の並びだけ（`korb_shapes_hash`、id は穴なので入れない）。D の無いノードは H に何も足さない（今の H と同じ値） |
| SD（pool） | `(korb_shapes){{ {HOLE_U32(k), slot}, …, {0, KORB_SHAPE_NONE} }}`: id は穴、slot と「使わない entry」は定数 |
| SD（KORUBY_POOL=0） | id はノードから読む（`n->u.node_ivar_get.pd.e[i].id`）、slot は定数（pool と同じ H・同じ形） |
| interp | 渡さない（`KORB_SHAPES_NONE` の定数）。interp は D を読まない |
| GC | なし（shape は VM の libc の表、消えない） |

- digest が衝突しても誤動作しない: SD は「今の走行の shape_id と一致したら、その shape から求めた slot を読む」なので、別の名前の並びに解決しても、その shape の slot として正しい。

### 13.4 (d) 焼いた SD の読み方

```c
/* 4 つを手で並べる（ループにすると -O2 で展開されず、interp でも KORB_SHAPES_NONE を毎回スタックに書いて比べた） */
if (LIKELY(pd.e[0].slot != KORB_SHAPE_NONE && sh == pd.e[0].id)) return pd.e[0].slot >= 0 ? iv[pd.e[0].slot] : nil;
if (pd.e[1].slot != KORB_SHAPE_NONE && sh == pd.e[1].id) return …;   /* e[2]・e[3] も同じ。slot は定数 */
/* 外れ: 今の道（IC の entry 0・1 → korb_ivar_get_alt） */
```

- D の無い本体・interp では検査が全部畳まれ、今と同じ機械語になる（速い道に検査を足さない）。確かめた: interp の `DISPATCH_node_ivar_get` は master と命令列が同じ（node の中の位置だけ違う）。SD には D の数だけ比較が出る（2 種類の地点: 即値の穴 2 つとの比較、slot は定数の位置の load）。
- D の 1 つ目は LIKELY（無いと当たりが分岐の先に置かれて jmp で戻り、1 種類の地点で 1 回 +1 命令だった）。
- D の近道は IC を読まない（IC への 2 段の load と slot の load が無くなり、比較 1 回と定数の位置の load）。外れたら今の道に落ちるので、プロファイルが外れても正しく遅くなるだけ。

### 13.5 (e) 結ぶとき

- D を付ける時点は今の PGO と同じ（焼く走行の終了時、走らせる走行の起動時・ロード時・`korb_synth_node_ready`）。その時点で、digest → 名前の並び → root から 1 つずつ `korb_shape_child`（無ければ作る）で今の走行の shape_id を求め、ノードの `pd` に書く。SD を結ぶ（eager / `KORUBY_BIND=lazy` の初回）ときは、穴の値をノードの `pd.e[i].id` から読む（今の穴の仕組みのまま）。lazy でも D はその前に付いている。
- shape を前もって作るのは VM の表に数個増えるだけ（オブジェクトは作らない）。
- 名前を引くのに `korb_intern` を使う（`korb_id` と同じく、名前で保存して結ぶときに番号へ）。

### 13.6 (f) 書き込み（ivar_set）の地点

- 試作では D を付けない（今のまま）。案: IC を 4 entries の（遷移元 shape, 遷移先 shape, slot）にして、D も同じ 3 つ組を名前の並び 2 本（遷移先 = 遷移元 + この ivar なので、遷移先の名前の並びだけで足りる: 遷移元 = 最後の 1 つを除いた並び、遷移しない書き込みは遷移元 = 遷移先）で保存。SD は `sh == from_k` なら（遷移するときは容量の検査 `slot < ivar_capa` を残して）`shape_id = to_k` と定数の slot に書く。凍結の検査（flags）は今のまま SD に残る。
- ivar_set の近道の得は、今の entry 0 の当たり（遷移と書き込みを 1 回の比較にまとめてある）からは load 1〜2 個で、ivar_get より小さい見込み（測っていない）。

### 13.7 (g) KORUBY_POOL=0

- 穴が無いので SD は id をノードから読む（13.3 の表）。slot・使わない entry は pool と同じく定数なので、H は pool と同じ式。D の無いノードの SD は今と同じ。

### 13.8 (h) 名前で引けない場合

koruby で確かめたこと（`korb_runtime.c`）:
- **too complex な shape は無い**（shape の数に上限が無く、木が伸びるだけ）。
- **remove_instance_variable** は root から残りの名前で遷移し直す（`korb_shape_transition`）ので、結果も名前の並びで引ける普通の shape。
- **freeze** は flags のビットで、shape を変えない（ivar_get には関係しない。ivar_set は今の flags の検査が残る）。
- **無名のクラス・singleton** : shape はクラスに依らないので、名前で引ける（クラスの名前は要らない）。
- **名前で引けないもの = D を付けない**: クラスの受け手（ivar は class_ivars の hash）、KorbObject 以外（Exception・String・Array などの ivar は脇の表、Struct / Data のメンバーは ivar でない）、即値。これらは IC でも shape の entry にならず、D に出てこない。
- 名前の無い ID（`korb_intern` で作れない名前）は無い（ivar の名前はいつも `@…` の文字列）。

### 13.9 未決

- D の並び（来た順）を H に入れているので、同じ集合でも並びが違えば別の SD になる。並べ替える（digest 順）と並びの情報（先に来た = 多い、とは限らない）が消える。今は来た順。
- ivar_set・ivar_arith（13.6）。send の地点の D（クラスを名前で、ic4 の entry 1〜3）も同じ形で足す。
- mega の地点: 13.1 の entry 0 の入れ替え（2026-12-09 に簡単にした）。数字は trials/2026-12-09-koruby-pgo-shape の README の 4 人目の節。

---

## 付録 A: Codex の指摘の解説

第 1 版への指摘 11 件を、例を付けて説明する。「確認」は、lead が指摘の根拠のコードを読んだかどうか。

### A1（高）近道の検査が足りない

第 1 版の例は、`+` の近道で「両方 Integer か」だけを見ていた。

```ruby
class Integer; def +(o) = 42; end    # 走行中に再定義
1 + 2                                 # 42 にならなければいけない
```

今の koruby の `node_opt_plus` は `c->basic_op_redefined` を見てから近道に入る。例がこれを省いていたので、そのまま作ると再定義の後も 3 を返す。send も同じで、「クラスが合う」だけだと、同じクラスでメソッドが attr reader から普通のメソッドに再定義された後に、古い近道（ivar を直接読む）を通ってしまう。

→ kind は「どの近道を試すか」を選ぶだけ。検査は今のものを全部残す（§3.2）。
確認: 済み（`sample/koruby/node.def` の `node_opt_plus`）。

### A2（高）cold の子の呼び出しと、走行中の差し替え

2 つの話が入っている。

- **cold の子を dispatcher 経由で呼ぶ**: 子が同じ決まり（同じ引数、`RESULT` を返す）で呼ばれる限り、例外・return・break の途中でも正しい。今も「展開の予算が切れた子」を同じ経路（`astro_sd_indirect`）で呼んでいる。問題なし。
- **走行中に入口を差し替える**: 危ない点が 2 つ。
  - fiber A が古いコードの途中で止まっている間に、古いコードを捨てると、A が再開したときに落ちる。
  - 裏のスレッドでノードを読みながら焼くと、その間に major GC がそのノードの入った単位を解放しうる。

→ 差し替えは後の段に回し、要る決まりだけ書いた（§8）。
確認: ノードが major GC で単位ごと解放されることは済み（`sample/koruby/node.c` 冒頭のコメント）。fiber と pool の寿命は未確認。

### A3（高）oH と生成物がずれうる

今の生成は、たどりながら「この子は中に展開する / しない」を決める。

```
本体 E を焼く: 子 X を展開、子 Y を展開、…、予算が尽きた → 子 Z は展開しない（no_inline を立てる）
```

鍵（Hopt）は「Z は展開しない」という印を含む（`hash_node_opt`）。しかもノードに覚えてある。印が立つ前に鍵を計算して覚えていると、「鍵は Z を展開する前提、中身は Z を展開していない」になる。同じ鍵で中身の違うコードが店に入りうる。

→ 先に計画（どの子を展開するか・どの値を焼くか）を全部決め、そこから鍵と中身の両方を作る（§6）。
確認: 済み（`runtime/astro_code_store.c` の `SPECIALIZE` が循環・予算切れで `no_inline = true` にする。`sample/koruby/node.c` の `hash_node_opt` が印を含めて覚える）。実際にずれが起きているかは未確認。

### A4（高）H はメソッド名を含まない

```ruby
def a(x) = x.foo
def b(x) = x.bar
```

`foo` と `bar` はシンボルで、シンボルの番号はプロセスごとに違うので H に入れていない（焼いたコードは走行時に読む）。だから a と b は同じ H になる。焼いたコードを共有できるのは利点だが、プロファイルを H だけで引くと、a の観測（foo は attr reader）と b の観測（bar は C の関数）が同じ記録に混ざり、どちらも「2 個以上」になって手がかりが消える。

→ P の鍵を、名前込みのハッシュ Hn にする（§7）。コードの鍵（H・oH）には名前を入れないので、共有は今までどおり。
試作（`~/ruby/src/trials/2026-12-07-koruby-sym-name-hash/`、tag `symhash-1207`）: 名前をコードの鍵にも入れると SD は optcarrot で 944 → 976、knucleotide で 24 → 25 に増え、ほか 4 本は同数、速さは変わらず。増やす理由が無いので、名前は P の鍵にだけ入れる（user「ノープロファイルの AOT は分けない方がいい」）。
確認: 済み（`sample/koruby/koruby_gen.rb`「@sym: interned symbol ID — per-process, so excluded from the hash」）。

### A5（中）kind スロットの細かい所

- 64 ビットの値に 2 ビットを足すと 1 語に入らない → 値は 62 ビット。
- 第 1 版の `+` の例は右辺のスロット `rk` を記録するだけで、switch では使っていなかった。近道に入れた回は伝えないので、右辺が変わっても気づかない。→ 左右を 1 つの値（組）にして 1 スロットにした。今の TYHINT と同じ。
- 第 1 版の send は、呼び出しから戻った後にキャッシュを読んで伝えていた。

```ruby
def m(x) = x.foo      # ここの呼び出しの最中に…
def foo = m(other)    # …同じ場所をもう一度通る（再入）。キャッシュは other 用に埋め直される
```

  戻ってきたときのキャッシュは、今回の呼び出しのものとは限らない。fiber の切り替えや GC の後も同じ。→ 呼ぶ前に伝える。
- 結びの表に「poly と値」の場合が抜けていた → 表にした（§4）。
- 複数のスレッドが同時に書くと、違う値が上書きされて 1 種類に見える → 直列に更新する前提を書いた。

確認: 済み（今の観測 `KORB_TY_OBSERVE` は近道の前にある）。

### A6（中）注釈の無い子の回数

「注釈の無い子は親と同じ回数」は、次の所で崩れる。

```ruby
foo(a, raise_something, c)    # 2 番目の引数で例外 → c は評価されない
begin; x; rescue; retry; end  # body は begin より多く走る
```

後置 while の条件（本体の break で飛ばされる）、redo（本体だけ増える）、ブロックの本体（渡した親の回数とは無関係）も同じ。

→ 注釈の無い子は「測っていない」とし、回数の判定に使わない（§3.1）。
確認: 文の並びの後ろ側は、試作で実際に出た（return の後ろの文が cold にならなかった）。ほかは未確認。

### A7（中）焼いた後の回数を足すと比が壊れる

```
1 回目（全部 interp）:   入口 1000 回、else 2 回        → 比 0.002、cold にする
2 回目（焼いたコード）:  入口 数えない、else 500 回（interp に回るので数えられる）
足すと:                  入口 1000 回、else 502 回      → 比 0.5 ？
```

2 回目の入口は 100 万回だったかもしれない。期間の違う数を足している。もう 1 つ、ファイルから読んだ回数をノードに書き戻して続きから数え、終了時に「今回の分」として足すと、前の分が二重になる。

→ 欄を分け（§5）、今回の分と読んだ分を別に持つ。
確認: 論理として妥当と判断（コードはまだ無い）。

### A8（中）P のファイル

- スロットの数が同じでも、並びが変わっていたら（注釈の順を入れ替えた、たどる順を変えた）気づけない → 形のダイジェスト。
- 文字列表の番号はファイルごとに振るので、別のファイルの番号と比べても意味が無い → 比べる前に文字列に戻す。
- 「前回の oH」をそのまま信じると、判定の規則を変えた後も古い選択を使い続ける → 規則の版と結び付けた控えにする。
- 置き換えるファイルそのものをロックすると、rename の前後で別のファイルをロックしていることになる → ロック用のファイルを別に持つ。

確認: 論理として妥当と判断。

### A9（中）interp の B は今より重くなりうる

今の koruby の interp は、手がかりを見ない（生成器が手がかりの引数を 0 にして body を呼ぶので、Float 用の分岐は消えている）。観測は VM のフラグで入り切りする。B にすると、実行のたびに「スロットを読む + 値で分岐」が増える。

→ 測ってから決める（§11 段 0）。
確認: 済み（`koruby_gen.rb`「`korb_tyhint_t ty` is storageless — 0 in DISPATCH, … baked by SPECIALIZE」）。lead が「今の koruby は B」と言ったのは誤りで、撤回した。

### A10（中）L2 に木を渡していない

`compile(oH, orig: H, D)` と書いたが、L2 は H だけでは木を作れない。今の JIT の案は `compile(h, src)` でソースを送っている。

→ 生成の入力（木）を一緒に送る。「コードがあるか」と「このアプリのこの入口のおすすめは何か」は別の問い合わせにする（§9）。
確認: 第 1 版の書き漏れ（議論では src を送ると言っていた）。

### A11（低）ASTroGen に入れる範囲

条件付きの子と名前付きのスロットは、koruby に限らず使える。ただし koruby の `@eval_all`（引数の並び）や `@sym` は言語独自の決まりなので、共通部分は小さくしておく。

→ §10 の分担のとおり。
