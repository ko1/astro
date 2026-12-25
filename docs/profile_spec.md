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
  - 算術・比較・`[]` の 12 ノード（node_opt_neq は node_opt_eq と同じ種類と腕。`@kind_profile(ty)`）: interp が kind を読むのは `KORB_INTERP_KIND=1`（K1、既定）のとき。0（K0）では interp は読まない。K0 の集める走行は「外れたときだけ」でなく毎回観測する（読まない interp は既定の近道 = Integer で外れないので、外れたときだけにすると Integer と Float が混ざる場所が Float だけに見える）。
  - 呼び出しの種類（node_call / node_send / node_send_blk の `@kind_profile(sh, korb_sitehint_t)`）: interp は sh を読まないので、集める走行は K0・K1 とも毎回観測している（`korb_site_observe`、`vm->site_observe`）。「外れたときだけ」にするには interp が sh を読む形が要る（未着手）。
  - 呼び出しの種類の値（`KORB_SH_*`、node_call / node_send / node_send_blk。P の schema 5 から。schema 6 で enum korb_cinl の MATH_SQRT が HASH_FETCH の前に入り、P の cinl の番号がずれたので 5 以前の P は読まない。KORB_SH_ATTR_W も schema 6 から）。集める走行は当たり方を 8 つに分けて見て、P には次の 1 つにして書く。1 回目の呼び出し（空のキャッシュ）の外れは数えない。

    | 値 | 見たもの | 焼くときの使い道 |
    |---|---|---|
    | 1 ATTR_R | attr_reader の入口への当たりだけ | node_send / node_call: ivar をその場で読む |
    | 2 ENTRY | Ruby のメソッドの入口への当たりだけ | node_send で inline send の名前のときだけ: 名前の組み込みを試さない |
    | 3 CFUNC | C のメソッドへの当たりだけ | node_send: クラスの検査とその場の呼び出し。node_call / node_send_blk は腕が無いので MISS として使う |
    | 4 MISS | 入口（1・2）への当たりが 1 回も無い（即値の Ruby のメソッド、C のメソッドとの混ざり、埋まったキャッシュの外れだけ、など） | 入口の検査は同じものを同じ順に残し、外れ側（共通の関数の呼び出し）を素通りに並べる。並びだけで、結果は変わらない |
    | 混ざった | 入口への当たりとほかの当たり、または 1 と 2 | 使わない（0 と同じ） |

    MISS は inline send・inline の反復（`sd_inl`）の地点と `@pg_variant` に替わった地点には付けない（その SD は種類を読まないので、共有が減るだけ）。別々に採った P を合わせるとき、CFUNC と MISS は「混ざった」になる。
  - 初期値の `= 値` の書き方は入れていない（全部 0）。

### 3.3 腕の向き（koruby の試作 PGARM、2026-12-22）

`NODE_DEF @kind_profile(arm, korb_armhint_t)` の `arm` は、`@count_profile` の回数から決まる「どちらの腕が熱いか」の 2 bit（0 = 不明、1 = 条件が真の側、2 = 偽の側）。P のスロットは増やさない（`korb_prof_arm` が 2 つの回数のスロットを読んで、比が `KORB_ARM_K`（8）倍以上のときだけ決める）。node_if は (then, else)、node_and / node_or は lhs（そのノード自身の回数）と rhs の回数から (rhs が走る, 飛ばす) を求める（このため lhs にも `@count_profile` が付き、P の schema は 4）。
- 本体は条件を `KORB_ARM(arm, x)` で包むだけ。生成器が本体を `EVAL_<node>_A1` / `_A2`（`KORB_ARM` が `__builtin_expect(x, 1 / 0)`）としても出し、向きのある SD はそれを呼ぶ。`__builtin_constant_p(arm)` の三項で包む形は gcc が expect を落とすため使えない。
- 向きは H に混ぜる（0 は混ぜない）。解釈器と P の無い SD は 0 = 今の並びのまま。`KORUBY_PROFILE_ARM=0` で焼くときに付けない。
- 取った数は `KORUBY_PROFILE_VERBOSE=1` の bake の stderr（`koruby: arm node_if: ...`）。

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

## 13. ivar の shape: IC そのものを `COMPILED_CONST` で焼く（2026-12-10 実装、branch pgo-cc）

経緯: 第 1 案（D 用の別の operand `korb_shapes pd` をノードに足す）は branch `worktree-agent-a4304be5015ba8ffe` に試作があり、その §13 に書いてある（比較の基準として残す）。user 2026-12-09 夜「struct korb_ivgcache きれいなのはこれを直接使うことかなあ。インタプリタだと mutable だし、SD だと定数になる」で作り直す。名前は user 2026-12-10「COMPILED_CONST はいい気がする」。記録は `~/ruby/src/trials/2026-12-09-koruby-pgo-shape/README.md` の「設計の作り直しの決定」。

考え方は Truffle の `@CompilationFinal` と同じ: interp では書き換えてよい値を、特化コードでは特化した時点の値の定数として扱う。ASTro には deopt が無いので、定数にした値が外れても検査に落ちて遅い道に行くだけ（§1 の前提）。

### 13.1 node.def の書き方

```
node_ivar_get(CTX *c, NODE *n, korb_value *slots, int32_t self_off, korb_id name, COMPILED_CONST struct korb_ivgcache *ic@ref)
```

- `COMPILED_CONST` は型の修飾子。C では中身の空のマクロで、生成器が型の一部として読む（12/08「型で分ける」。名前や注釈での特別扱いにしない）。`@ref`（ノードの中の欄へのポインタを渡す）と組み合わせる。
- 扱いは型ごとの規則（koruby では `koruby_gen.rb` の OPERAND_TYPES と同じ表）で決める。`struct korb_ivgcache` の規則が持つもの: 空かどうかの判定、H に足す値、SD に書く定数の写しの式（穴を含む）、P との読み書き。
- 第 1 案の `korb_shapes pd` の operand は無くなる。ノードの大きさは IC の 4 entries 分だけ（16 → 36 バイト、第 1 案は +52）。

### 13.2 interp と SD での扱い

| | IC が空（どの entry も shape_id 0）または mega | IC に中身がある |
|---|---|---|
| interp / DISPATCH | ノードの IC へのポインタ（読み書き、今と同じ） | 同じ |
| H | 何も足さない（今の H と同じ値） | entry の slot の並び（来た順）と使った entry の数。shape_id は入れない（走行ごとに違う番号） |
| SD（pool） | ノードの IC へのポインタ（今と同じ。読み書き） | 定数の写し `&(const struct korb_ivgcache){ HOLE_U32(k0), slot0, … }`。slot と「使わない entry」は定数、shape_id は穴 |
| SD（KORUBY_POOL=0） | 今と同じ | ノードの IC を読むだけ（id と slot を同じ entry から読むので、写しがずれても誤った slot を読まない）。H は pool と同じ式 |

- 空の IC と mega の IC は今の AOT と同じ SD になる。PGO でない AOT は今と何も変わらない（焼く時点では IC は空）。
- 速い道: SD の当たりは「shape_id の比較 1 回と定数の位置の load」。IC の欄を読む load が無くなる（第 1 案の D の近道と同じ形）。

### 13.3 焼いた SD の中では IC を読むだけ

実装（1d2a64937）: `flags` は 0 / `KORB_IVG_MEGA` / `KORB_IVG_FROM_P` のどれか 1 つ。SD の写しでは `flags` が定数なので、node.def の外れの道は `KORB_IVG_BAKED(ic)`（`__builtin_constant_p((ic)->flags) && ((ic)->flags & KORB_IVG_FROM_P)`、node.h）で読むだけの `korb_ivar_get_ro(c, self, name)` を呼び、それ以外（interp・普通の AOT）は第 1 案と同じ入口の `korb_ivar_get_alt(c, self, name, ic)` を呼ぶ。interp で P から埋めた IC に来た外れは、alt の中の walk とクラスの道で `flags == KORB_IVG_FROM_P` なら書かない（入口で印を読むと外れ 1 回 +4〜6 命令だったので、入口には足さない）。下の「書かない入口の作り方（案）」は試作前の案で、この形に置き換わった。

- user 2026-12-09「てっきり、焼いたらインラインキャッシュしない(read only) かと思った」→「じゃあそれでいっか」。
- SD の外れは runtime の関数に任せる。グローバルな表の引き方は SD に焼かない（user 2026-12-09「グローバルな表を引くのは、焼かないでいいでしょう(runtime 側の関数に任せる）」）。
- 書かない入口の作り方（案）: 生成器が `COMPILED_CONST` の operand ごとに「定数の写しか」を表す定数（interp と空の IC の SD では false、写しの SD では true）を EVAL に渡す。本体は外れの関数を `korb_ivar_get_alt(c, self, name, ro ? NULL : ic)` と呼び、IC が NULL なら書かずに `korb_shidx_cache`（(shape_id, 名前) → slot の 4096 枠の表、`korb_runtime.c`）を引くだけにする。`ro` は定数なので、どちらの経路でも分岐は畳まれる。
  - 外れの費用は 1 回約 30 命令（第 1 案の 1 人目の計測: k=6 入れ替わりで AOT 309 vs master 321、同じ shape が続くと 312 vs 281）。
  - 定数の写しへ書く経路が生成されたらビルドを落とす（写しを `const` にし、書き込みは C コンパイラのエラーにする）。

### 13.4 P と IC の行き来

- 集める（`--plain` + `KORUBY_PROFILE`）: 終了時に各 ivar の地点の IC を読んで P に書く。形は第 1 案と同じ（地点ごとに `[状態, digest × 4]`、名前の並びは P の shapes 節、合わせ方も同じ）。
- 使う: ロード時（今 D を付けている所: 焼く走行の終了時、走らせる走行の起動時・ロード時・`korb_synth_node_ready`）に、P の digest → 名前の並び → root から辺をたどって（無ければ作って）今の走行の shape_id を引き、slot（その shape での名前の位置、無ければ −1）と一緒に IC の entry 0〜3 に来た順で入れる。mega・未訪問・クラスだけの地点は IC を空のまま。
- interp も 1 回目から当たる（第 1 案では interp は D を読まなかった。`interp: KORB_SHAPES_NONE` の例外が消える）。

### 13.5 H・穴・IC がずれない決まり

実装: P から埋めた IC（`KORB_IVG_FROM_P`）は interp も含めて二度と書かれない（13.3）ので、埋めた後の IC の slot は変わらず、結ぶときの確かめは要らない。H には `korb_ivg_hash`（korb_prof.c、P から埋めた IC の slot の並び、それ以外は 0 で H を変えない）を足す。以下は試作前の案。

- SD の slot は H の中の定数、shape_id は結ぶ時点の IC から埋める穴。両者が別の時点の IC から来ると、別の shape の slot を読む（メモリ安全でない）。
- 決まり（案）: H は「P から埋めた直後の IC」で計算し、結ぶときに今の IC の slot の並びが H に使った並びと同じかを確かめる。違えばその本体は写しを使わず、空の IC と同じ SD（今の AOT の形）にする。
  - interp の外れは空いた entry に入れるだけで、埋まった entry を書き換えない（13.1 の来た順・mega の地点だけ entry 0）。lazy は本体の初回の実行で結ぶので、普通はそれまでにその本体のノードは走っていない。確かめは保険。
  - 今の H は確保の時点で計算して覚えている（hash-at-alloc、57c8ca26a）。P から IC を埋めるのはその後なので、埋めたときに覚えた H を計算し直す必要がある。どこで計算し直すかは試作で確かめる（未確認）。

### 13.6 他の地点

- send の IC（`struct korb_inlcache`、ic4 で 4 entries）も同じ型の道具で焼ける（クラスは名前で保存して穴、PGO のインライン化・profile_targets の土台）。ivar の IC の 4 entries 化は send と一緒に（user 2026-12-09）。
- node_ivar_set / node_ivar_arith の IC（`korb_ivcache`）も同じ型の表（`COMPILED_TYPES`）で焼く（2026-12-10、f1）。
  - IC は 1 entry のまま。`flags` を足した: 別の shape で埋め直したら `KORB_IVC_MULTI`、P から埋めたら `KORB_IVC_FROM_P`（以後は interp も書かない）。
  - P の形は ivar_get と同じ 1 + 4 語（先頭: 1 = 見た、2 = shape が複数、4 = 遷移を見た。続きは shape の digest 1 つ）。埋めるのは shape が 1 つの地点だけ。遷移元（`from_shape`）は「その shape の最後の ivar がこの名前」のときの親 shape。
  - SD の写しは `shape_id` が穴、`slot` が定数、`from_shape` は遷移を見た地点だけ穴で、見ていない地点は定数 0（遷移の検査と shape の書き戻しが畳まれる。`KORB_IVC_NO_TR`）。H には slot と「遷移あり」を足す（`korb_ivc_hash`）。
  - 写しの外れは `korb_ivar_set_ro` / `korb_ivar_arith_ro`（IC を渡さない。空の IC で今の遅い道を呼ぶ）。

### 13.7 def の本体で self の検査を 1 回にする（LEAD、2026-12-11 に f5 で作り直し）

狙い: `@a += 1; x if @b <= @a` のような本体で、self の型と shape の検査を最初の ivar 地点だけにする。後の地点の検査は node.def に普通に書いたままにし、**消すのは C コンパイラ**（評価の順をたどって「ここは検査済み」と決める解析を koruby は持たない）。

- **LEAD** = def の本体で最初に走る self の ivar 地点で、その前に「やり直すと 2 回起きること」が何も無いもの。parse が木の形から決めて IC の `sck` に印を付ける（`parse.c` の `kp_def_lead`。P は見ない）。見るノードは、最初に評価する operand が決まっているものだけ: seq（先頭、効果が無ければ次）・if（条件）・lvar_set（値）・`opt_plus/minus/lt/le/gt/ge`（左、効果が無ければ右）・ivar_set / ivar_arith（値、効果が無ければ自分）・ivar_get（自分）。lit・self・lvar_get は効果なし。それ以外のノードに当たったら LEAD なし。本体に ivar 地点が 1 つしか無ければ付けない（消せる検査が無いので）。
- **SD の写しの中でだけ**、LEAD の外れは本体を最初から interp でやり直す（`korb_selfck_redo`）。やり直しの値は `return v` と同じ形（`KORB_RETURN`、`return_target = NULL`）で本体の外へ出すので、本体を呼ぶ側は何も変わらない。interp の LEAD は普通の外れを取る（interp には消す検査が無い）。
- これで SD の中では「LEAD の後ろに来るのは LEAD が当たった道だけ」になる。`korb_selfck_leave`（node.h）がやり直しの戻り値は KORB_NORMAL でないと C コンパイラに伝える。後の地点が同じ shape なら、その穴は LEAD の穴と同じ値として見える（等値穴、docs/idea_code_store.md §2.4.6）ので、型・shape の比較は「さっきと同じ比較」として消える。後の地点の外れの道も消えるので、その先の地点も続けて消える。
- 消えるかどうかは C コンパイラが決める。間に self の型・shape を変えうるもの（関数の呼び出し、`o->shape_id` への書き込み）があれば、そこから先の検査は残る。ivar の値への書き込みは型が別（`korb_field_value`）なので切れない。書き込みの地点（set / arith）は検査に FROZEN を含む。その後の読みの地点が型だけの検査を消せるように、当たった道で「型は OBJECT」と書いてある（node.def の `__builtin_unreachable`）。
- ivar_arith の LEAD は値の外れ（fixnum でない・桁あふれ・`+` の再定義）でもやり直す（書き込みの前なので）。P が複数の kind を見た arith の地点と、SD に道の無い kind を 1 つだけ見た地点（Bignum・String など。Float の kind も `KORUBY_PROFILE_KIND=0` で印を付けないとき）は、MARK が LEAD を外す（値が外れるたびに本体をやり直すことになるので。`korb_prof_arith_lead_ok`、2026-12-22: Bignum の LEAD で PGO が AOT の 4.7 倍の命令数だった。interp は既定の fixnum の道の外れだけを記録するから、kind の印が無い地点は「fixnum だけ」か「走っていない」）。
- 写し: `sck` は数字、LEAD の地点だけ `home`（ノードの IC の番地が入る穴。穴の番地で渡し、外れの道でだけ読む。KORUBY_POOL=0 は番地そのもの）。`home` から本体と frame の大きさを引く（parse が登録した表、`korb_sck_root`）。`sck` は H に入る（`korb_ivc_hash` / `korb_ivg_hash`）。
- 切る方法: `KORUBY_PROFILE_SELFCK=0`（bake のときの設定。P と一緒に凍結される rule の 8 の bit）。MARK が写しの `sck` を 0 にする。
- 2026-12-10 の形（f1 手 3: P を当てた後に本体を評価の順にたどる `korb_sck_walk` が LEAD / TRUST / UNFROZEN を付け、TRUST の地点は node.def の分岐で検査を飛ばす）は消した。node の意味を koruby の C がもう 1 回書いていたため。経緯と比較は trials/2026-12-11-koruby-ivar-cse/README.md。

### 13.8 未決

- 査読 2（クラスの受け手がインスタンスより後から来ると entry 0 を取れず、その地点で 1 回 +15 命令）: user 2026-12-10「あとで考える」。案（クラス用の欄を IC に別に持つ）は記録の README「査読 2 の扱い」。
- 生成器の型の規則（`COMPILED_TYPES`）は koruby の生成器（koruby_gen.rb）に置いた。ASTro 共通（`lib/astrogen.rb`）に上げるかは send の IC を焼くときに決める。
- `korb_shidx_cache` は全体で 4096 枠の衝突があり、グローバル変数（規約より前からある）。広く使うなら VM に移す。
- 第 1 案との比較: 命令数（手元）と時間（sp4、5 回）は `~/ruby/src/trials/2026-12-10-koruby-pgo-cc/README.md`。optcarrot PGO 180 フレームは master 648.8 / 第 1 案 655.6 / 第 2 案 629.5 ms。第 2 案が第 1 案より遅い計測は無い。外れの道（t4 TRANSIENT1）は両案とも master より約 11% 遅い（shape の形の共通の負け）。railsbench の PGO は未計測。

---

## 14. send 地点の C メソッド: 関数を SD から直接呼ぶ（2026-12-12、branch f6-cfunc-s2、master には未 merge）

対象は `node_send` の地点のうち、収集の走行で「C メソッドへのクラス一致」だけが観測されたもの（地点のヒント `KORB_SH_CFUNC`）。
記録と計測は `~/ruby/src/trials/2026-12-12-koruby-pgo-cfunc-bake/README.md` §9・§13。

### 14.1 node.def の書き方

`COMPILED_CONST struct korb_inlcache *ic@ref`。腕は 1 つで、`KORB_IC_LIVE(ic)`（ノードの IC）の `ckey` を受け手のクラスと比べ、
当たれば C 関数を呼ぶ。SD の写しを持つ地点では、呼び出しは SD の中のその地点専用の関数（`KORB_CFN_SITE_DEF`、生成器が写しの型の行 `site_fn` から出す）で、その中で関数の穴を直接 call する（SD にその場で展開すると、呼び出しをまたぐ値のレジスタ退避が SD 全体の入口に付き、呼び出しを通らない経路も払う。1 つの補助関数を SD の全地点で共有すると、関数の違う地点が並んだとき間接呼び出しになる）。関数とブロックを取るかどうかは、SD の写し（`KORB_IC_BAKED(ic)`）なら写しの定数
`cfn` / `cblk`、それ以外（interp・写しの無い SD・`KORUBY_POOL=0`）は生きた `ic->m` から読む。

### 14.2 IC の 2 語

- `cfn`: P がその地点に名指した C 関数の番地。MARK（P をノードに載せるとき）に 1 回だけ書き、以後書かない。NULL = 無し。
- `ckey`: 「この地点が C メソッドを自分で呼んでよい」クラス。`klass` と同じ場所（init・fill・flush）で書く。fill は
  今までの `cfunc_ok && ekey == NONE` の条件に加えて、`cfn` があるなら **メソッドの関数が `cfn` と同じとき**だけ立てる。
  fill の後で入口（`ekey`）を足す 2 か所（`Klass.new` の入口、`send` の入口）は `ckey` を消す。

したがって「`ckey` が当たる」⇒「最後の fill 以降 flush されておらず、その fill のときメソッドの関数は `cfn`」。
メソッドの entry をその場で書き換える道（`korb_class_method_slot` が既存の entry を返すとき）は、返す前にその名前の IC を
flush する。これで「IC が埋まっている間に `ic->m` の関数が変わらない」が構造で成り立つ。

### 14.3 P と名前

スロットは `korb_prof_ic` の 1 個（種類の join）: `名前の digest | ブロックを取る << 2 | 1`。名前は shape の名前と同じ表に
`"i<クラスのパス>"`（そのクラス / モジュール）か `"s<クラスのパス>"`（その特異クラス）で入る。関数は「その名前のクラス自身の、
地点のメソッド名の entry」。記録するのは、収集の走行の終わりに、IC が最後に持っていた entry（`ic->m`。flush は消さない）を
自分の表に持つクラスが定数から見つかり、その名前から引き直して同じ関数に戻れるときだけ（無名クラス・定数から届かない
クラスは記録しない）。**IC が埋まっていることは条件にしない**: major GC は全 IC を flush するので、走行の終わりに埋まっている
地点はごく一部（railsbench で約 1,000 地点中 77）。`ic->m` は番地の比較にだけ使い、読むのは生きているクラスの表の entry。

MARK は名前からクラスを引き（autoload は起こさない）、entry が C メソッドでブロックの有無が P と同じならその関数、
そうでなければ「どのメソッドでもない番地」（`korb_cfn_unbound`）を `cfn` に入れる。**写しにするかどうか（H）は P だけで決まり、
引けたかどうかでは変わらない**: 焼く走行は終わりに、使う走行はファイルのロード時に MARK するので、引ける名前が違いうる。
引けなかった地点は `ckey` が立たず、ヒントの無い地点と同じ道（`korb_send_alt`）を通る。主スクリプトは prelude の実行より前に
束縛されるので、そのときだけ Kernel / BasicObject へ移す前の Object の表も見る。

### 14.4 SD

写しは `&(struct korb_inlcache){ .cfn = HOLE_EQ_FN(k, c), .cblk = 0/1, .home = HOLE_PTR(k2), .baked = 1 }`。`cfn` は関数の穴
（`docs/idea_code_store.md` §2.4.7）で、呼び出しは `call rel32` になる。`cblk` は数として焼く（H に入る）。`home` はノードの IC。
写しにするのは `korb_ic_bake_p`: `cfn` があり、地点のヒントが `KORB_SH_CFUNC` で、inline send（`sd_inl`）でない地点。
それ以外の地点の H は変わらない。

### 14.5 検査用ビルド

`make optflags='-O2 -DKORUBY_CFN_CHECK'`（SD にも同じ定義が渡る）。腕が当たるたびに、生きたメソッドの関数と `cfn`、
ブロックの有無を照合し、違えば abort。`KORUBY_CFN_CHECK_REPORT=1` なら終了時に照合した回数を stderr に出す。`KORUBY_CFN_TRACE=<file>` は MARK のたびに
「名前 メソッド名 引けたか」を 1 行足す（どのビルドでも）。収集の走行に付けると、RECORD が C だけを見た地点ごとに
「rec メソッド名 IC が埋まっていたか 名前が付いたか」を足す。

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
