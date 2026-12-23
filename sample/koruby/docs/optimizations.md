# koruby の最適化の工夫

koruby に入れた最適化、試して入れなかった最適化、これから試す最適化の一覧である。2026-12-24 に、それまでの記録（案の台帳 `~/ruby/src/ideas/`、実験の記録 `~/ruby/src/trials/`、`docs/perf.md`、PGO の一覧）からまとめた。この文書のために新しく測ったものは無い。

- [採用したもの](#採用したもの): master に入っている工夫。どれだけ効いたか。
- [採用しなかったもの](#採用しなかったもの): 試して、または数えて、入れなかった工夫。なぜ効かなかったかと、見直す条件。
- [予定のもの](#予定のもの): まだ入っていない案。どれだけの効果を見込んでいるか。

3 つの部は同じ分野の順に並ぶ: 呼び出し・引数 / ブロック・yield / インスタンス変数・inline cache / 分岐・コードの配置 / 生成コードの大きさ・共有 / 数値・比較 / String・Symbol / Array・Hash・Range / 正規表現 / 定数・グローバル変数 / 例外・backtrace / GC・メモリ / frame・slots / 起動・読み込み / code store・焼き・ローダ / PGO / C 拡張・ライブラリ / 計測。各分野では、効果の大きいものと教訓のあるものを 1 件ずつ書き、残りを表にまとめた。

## 要点

- **いちばん効いているのは ASTro の AOT そのもの**（AST の部分木ごとに C を焼いた SD）と、SD を共有しながら地点ごとの値を穴で渡す作り、2026-09 の呼び出しの経路の作り直しである。PGO は数値系と optcarrot で大きく効き、railsbench では 1% 前後の手を積み重ねている。
- **入れなかった案は 129 件ある。** 多い理由は「試作したが揺れの中」37 件、「数えたら上限が小さい」28 件で、koruby らしい理由は「命令は減ったが時間は減らない」15 件と「置くコードは減ったが、実行するコードは減らない」13 件である。railsbench では、命令が届くのを待つ時間が支配していて、その待ちは置いてあるコードの量でなく、実行するコードの広さと分岐の数で決まる。
- **だから今の指標は命令数ではない。** 飛んだ分岐の 90% を占める分岐の数（PGO 約 9,600、YJIT 約 5,600、外れ始める境目は約 7〜8 千）と、1 リクエストで実行する SD の量（PGO 1,026 KB、YJIT 707 KB）を見る。railsbench の 1% 前後の時間の差は今の測り方では見分けられないので、小さい手は束ねて測る。
- **未決のことが 1 つある。** AOT と PGO は、実行中に call 命令の飛び先を書き換えている（2026-10-10 から既定）。切ると railsbench は 5% 前後遅くなる。残すかどうかは決まっていない（「呼び出し・引数」の節）。

## 数字の読み方

- 数字は記録の値をそのまま写した。機械（sp4 = 計測用、sp3、手元 = 共有機）と、時間か命令数かを添えてある。「命令」は命令数で、時間ではない。
- 日付が違うと base（その時点の master）が違う。別の件どうしの数字は比べられない。
- ベンチの集合の平均は出していない。ベンチごとの値である。
- 「予定のもの」の期待は、ほとんどが「回数 × 1 回の節約」の上限で、実際の効きより大きく出る。
- 案の台帳（ideas）の状態は、実装より遅れていることがある。台帳で計測中のまま master に入っているものは、「採用したもの」の末尾の表に分けた。

## 採用したもの

いま master に入っている手を分野ごとに並べる。いちばん効いているのは、ASTro の AOT そのもの（ノードの部分木ごとに C を焼く SD）と、その SD を共有しつつ地点ごとの値を穴で渡す作り（pool 化で optcarrot +19.7%）、それに 2026-09 の呼び出し経路の作り直し（send の確認のキャッシュなどで optcarrot AOT 97 → 164 fps）である。PGO（profile を使った焼き）は 12 月に P の形式へ作り直し、数値系（nbody −21.9% など）と optcarrot（ivar の検査を最初の地点だけにして 410.7 → 443.3 fps）で大きく効いた。railsbench では一手ごとの効きは 1% 前後で、分岐の並び（m7 + m8）や eval の本体を結ぶ手が積み重なった。
数字は記録のまま写した。断りのない限り sp4 の時間（ms・fps・cycles）で、「命令」と書いたものは命令数、「手元」は共有機での値である。日付の前後で base（その時点の master）が違うので、別の件どうしの数字は比べられない。範囲は [最小, 最大] で、ベンチの集合の平均は出していない。

### 呼び出し・引数

#### メソッドの入口ノード（simple entry）でフレームを組む
呼び出し側に埋めていたフレーム設定（引数の数・ローカルの数の確認と 0 埋め）を、呼ばれる側の入口ノード `node_simple_entry(body, params_cnt, locals_cnt)` に移した。`params_cnt` / `locals_cnt` は呼ばれる側から見ればパース時の定数で、ASTro の構造ハッシュがもともと焼くので、部分評価器が形ごとに SD を作り、値は SD の即値に畳まれる（EVAL の本体は書き換えていない。SD は部分木で決まる、の原則のまま）。`ic->dispatch` の行き先が本体から入口に変わるだけなので、間接呼び出しは増えない。arity の確認はキャッシュを埋めるときに移した。同じ特殊化を呼び出し側に置いた invoker 表は段が 1 つ増えて AOT +15〜24% の負けだった（rejected/koruby-invoker-table）。

- 効果: AOT（sp4、11 本 + optcarrot + DOOM、3 round 交互）で method_call −13.2%、tak −10.0%、ivar −8.5%、fib −7.1%、optcarrot −4.2%。命令は method_call −20.3%、send −19.7% だが send の時間は −0.4% だけ。インタプリタは入口 → 本体の 1 段が増えて負けた（記録にベンチごとの値は無い）。製品の経路は AOT なので受け入れた。2026-09-09。
- 出典: ideas/shipped/koruby-simple-entry.md、~/ruby/src/trials/2026-09-09-simple-entry/、astro 93a7aca4

#### 実行時に call 命令を書き換えて、SD から SD を直接呼ぶ（korb_entry_call）
焼いた SD の中のメソッド呼び出しは、最初は中継 `korb_entry_call` を呼ぶ。中継は自分の戻り番地から呼び出し元の `call` 命令を特定し、その rel32 を呼び先（織った SD、または焼いていない本体のインタプリタの dispatcher）に書き換える。次からは間接 call でなく直接 call になる。PLT の遅延束縛に近い仕組みで、コードは生成しない（書き換えるのは既存の call の飛び先だけ）。キャッシュが別の本体で埋め直されたら、覚えておいた call 命令を中継に戻す。2026-10-10 から既定（EXPERIMENT acct48 の印がコードに残っている）。

1 つのキャッシュにつき覚える call 命令は 4 つまで（KORB_DC_RETS、2026-10-17）。gcc の cross-jumping が 2 つの地点の call を 1 命令に併合すると前提（1 つの call 命令 = 1 つの地点）が崩れて別の呼び先へ飛ぶので、SD は `-fno-crossjumping` で焼く（2026-10-11、性能は中立）。

- 効果: 同じ binary・同じ P で、焼くときだけ `-DKORB_ENTRY_CALL_INDIRECT`（従来の間接 call）にした store と比べた（2026-12-23、sp4、railsbench 8 round・optcarrot 10 round）。切ると railsbench は AOT 823.4 → 865.7 ms、PGO 760.9 → 806.6 ms（中央値、8 round とも off が遅く範囲は重ならない）。命令数は off が 0.10〜0.29% 少なく、差は間接分岐の外れ（AOT +2.66〜3.12 M / 反復）、op cache の外れ、fe_lat に出た。optcarrot は AOT 354.8 → 351.2 fps、PGO 446.7 → 440.6 fps で、範囲が重なる。fib は AOT 82.4 → 92.7 M cycles / 反復で off が 6 / 6 遅い。命令の数は 1 呼び出しあたりほぼ同じ（on は ic を渡す `mov` + `call rel32`、off は `call *0x30(%rax)`）。
  - 1 キャッシュ 4 か所: attr_accessor 61 → 26 ms、structaref 59 → 26 ms、optcarrot 734 → 718 ms（AOT、2026-10-17）。railsbench は差なし。
- 制限: 書き換えは 4 バイトの非整列の書き込みで、1 スレッドが前提。WASI（wasm）の build では書き換えず、中継がそのまま呼ぶ（戻り番地を取れない）。
- 残すかどうかは未決（user が決める。§57 は実測だけを書いた）。
- 出典: ~/ruby/src/trials/2026-12-20-koruby-railsbench-pgo/README.md §57、ideas/measuring/koruby-sd-entry-direct-call.md、ideas/ready/koruby-dc-rets.md、ideas/ready/koruby-sd-no-crossjumping.md、sample/koruby/korb_runtime.c の korb_entry_call、docs/done.md（WASI の節）

#### 呼び先が変わった地点も call を結び直す
`korb_entry_call` は、地点の呼び先が 1 度変わると「多相」の印を付けて二度と結ばない作りだった。railsbench は起動中にほぼ全部の地点で呼び先が 1 回変わり、その後は単相に戻るので、1 反復あたり約 23 万回が中継を通り続けていた。判定を「新しい本体の dispatcher が結んだ call の行き先と同じか」に変え、違えば外して 8 回まで結び直す（KORB_DC_REBINDS）。結んだ後の呼び出しには比較も書き込みも足していない。この判定の変更で、AOT の splat の地点で前の個数の入口に結んだまま走り、結果が黙って変わる既存の不具合も直った。

```ruby
class X; def w(a, b = :b, c = :c) = [a, b, c]; end
def s(o, a) = o.w(*a)
# s(x, [1]) を繰り返す → ほかの class の w を再定義 → s(x, [1, 2]) を繰り返す
#=> [2, :b, :c]   (expected: [1, 2, :c])
```

- 効果: 中継を通る回数 / 反復は AOT 228,270 → 1.2、PGO 246,346 → 1.1（sp4）。時間は AOT 806.2〜823.1 → 809.1〜819.9 ms、PGO 731.6〜745.9 → 729.8〜746.6 ms で範囲が重なる。間接分岐の外れは PGO で 3.401〜3.534 → 3.258〜3.369 M / 反復（5 / 5 round で少ない）。手元の命令数は AOT −9.1〜−11.0 M、PGO −8.3〜−16.8 M / 反復。
- 出典: catalog call-rebind-changed-site、~/ruby/src/trials/2026-12-20-koruby-railsbench-pgo/README.md §61・§62、master の merge ef0cfa544（commit e95a45d4a）

#### node_send の SD を「IC の確認 + 入口へ」だけにする（lean send）
受け手つきの send の SD は、attr_reader の shape の辿りと組み込みの受け手の判別を中に抱えて長かった。受け手なしの node_call と同じ形（受け手のクラスと IC を比べ、当たれば入口を呼ぶ）に削り、attr_reader も入口の 1 つとして同じ道に乗せた。組み込みの受け手（Fixnum・Float・Array・String・Hash）のクラスの導出は `korb_send_cached` の先頭に移した。その前の形（H5e、組み込みの判定を SD の中に置く）は methodchain −12.1%・DOOM −4.4% を出していたが、user の判断で SD 側の判定は戻さない形（H6h）に決めた。

- 効果: H5e 比（sp4、2 ラウンド）で attr_read +3.9%、object +3.1%、methodchain +5.0%、DOOM −1.5%、optcarrot −1.4%、optcarrot 180 フレーム AOT の fps +7〜8%。methodchain の最大の SD は 836 → 621 命令。2026-09-11。
- 出典: ideas/shipped/koruby-lean-send.md、ideas/shipped/koruby-send-builtin-inline.md（H5e）、~/ruby/src/trials/2026-09-09-simple-entry/、master ddf14856

#### 全オブジェクトのヘッダに klass を持たせる（受け手 → クラスを 1 分岐 + 1 load に）
send の先頭は、受け手のクラスを OBJECT / Fixnum / Float / Array / String / Hash と順に調べて導出していた。組み込みの 23 型すべてのヘッダ（offset 8）に klass 語を持たせ、即値は下位 3 bit で表を引く CRuby の class_of と同じ形にした。String などのサブクラスのクラスは弱い表から引いていたが、これも語に入った。組み込み C メソッドの当たり判定は型タグのまま（klass 語にすると Redmine が 1.4〜2.3% 遅かった）。

- 効果: sp4（copy_gen、5 巡の中央値、基準比）で例外 0.74、特異メソッド付き 0.72、String のサブクラス 0.78、Enumerator 0.71、Method 0.70、素の受け手・組み込み・確保 1.00。Redmine 484.6 → 466.6 ms。copy では確保の多い処理が 1.03 倍、RSS +1.7%。2026-11-02。
- 出典: ideas/shipped/koruby-uniform-klass.md、ideas/shipped/koruby-builtin-subclass-klass-in-header.md、~/ruby/src/trials/2026-10-31-method-cache-invalidation/、master 53c28b8d

#### send の確認をキャッシュし、send(:sym) を直接呼ぶ
`korb_send_impl` は「受け手のクラスが自前の #send を持たないか」を、キャッシュなしの MRO の線形走査で毎回調べていた（optcarrot AOT の 25.6%）。serial 付きのメソッドキャッシュで答えるようにし、`send(:sym)` で :sym が単純なメソッドに解決するときは引数を 1 つずらして直接呼ぶ。引数が `*x` 1 つだけで x が Array なら写さずに渡す。直接呼ぶ道は noinline の関数に出した（太った `korb_call_impl` は sprintfb が +7%、L1i の外れ 12 倍で、配置の効果だった）。

- 効果: optcarrot 180 フレーム AOT 97.2 → 163.7 fps（3 round 交互）。段ごとには、確認のキャッシュで 97.3 → 147.7、send(:sym) の直接呼び出しで 154.1、splat を写さないで 163.9。2026-09-06。
- 出典: sample/koruby/docs/perf.md「2026-09-06: send の class 確認をキャッシュ…」、~/ruby/src/trials/2026-09-06-koruby-precise-perf/

#### 受け手なしの send / __send__ を呼び先の入口へ
optcarrot の CPU は `send(*DISPATCH[@opcode])` のような受け手なしの send が多い。まず外れを呼び先の入口へ直接回した（手 A）。次に、IC を埋めるとき「メソッドが無い・引数の数が固定・名前が send / __send__」なら IC に合成の入口ノード `node_selfsend_entry` を載せ、SD の当たりからそのまま Symbol を確かめて呼び先の入口に入るようにした（手 C）。Klass.new の入口と同じ仕組みで、呼び出しノードの変種は足していない。

- 効果: optcarrot 1800 フレーム PGO（6 回の中央値）で、手 A と Array#rotate! の半分ずつの入れ替え（手 B2）で 335.2 → 349.3 fps、手 C で 379.5 → 393.9 fps（cycles 24.05 → 23.20 G）。micro の send_dyn は 1 回 −76 命令。2026-12-10。
- 出典: ideas/shipped/koruby-selfsend-ic-entry.md、catalog selfsend-miss-entry、~/ruby/src/trials/2026-12-10-koruby-pgo-strong/f2/README.md、master 3c84b868b・fcb3b1d26

#### 戻りの処理を 1 つの判定にし、まれな道を関数の外へ
`korb_invoke_simple_ic` の戻りは 2 段の state の判定と escape の判定を並べ、RAISE のためだけに使う `line` / `mid` を呼び出しをまたいで callee-saved に抱えていた。「state が NORMAL で escape していなければ即 return」の 1 本にし、RETURN / RAISE / escape は out-of-line の関数へ出した。その後、simple entry で戻りの処理が入口側に移ったので、自分宛ての RETURN だけは入口の中で数命令で消費する形にした（明示の `return` が多いメソッドの損を消す）。

- 効果: optcarrot 180 フレーム cycles 4.404 → 4.262 G（−3.2%、2026-09-09）。11 本では ackermann −12.1%、send −9.0%、sieve +2.9%（唯一の退行、配置とみている、未確認）。入口での RETURN の消費は ret_heavy2 −10.5%、他 10 本 + optcarrot + DOOM は ±0.6%（2026-09-10）。
- 出典: ideas/shipped/koruby-call-return-cold-tail.md、ideas/shipped/koruby-entry-inline-return.md、~/ruby/src/trials/2026-09-09-optcarrot-overnight/

#### そのほかの呼び出しの手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| 組み込みの受け手を SD の中で直接呼ぶ（H5e） | node_send の速い道を Float・Fixnum・Array・String・Hash の受け手に広げ、C 関数を SD から直接呼ぶ。後に lean send で SD の外へ移した | methodchain −12.1%・DOOM −4.4%・send −5.1%・optcarrot −0.5%、ivar +2.4%（sp4、2026-09-10） | ideas/shipped/koruby-send-builtin-inline.md |
| main の特異クラスでもトップレベル def を速い道で | main に特異クラスができて SD の速い道から外れていた退行を、特異クラスでの miss も IC に覚える形で直した | fib AOT 10.51G → 2.98G 命令、tak 20.76G → 5.56G（手元、2026-09-30） | ideas/shipped/koruby-main-singleton-call-fastpath.md、sample/koruby/docs/perf.md 2026-09-30 |
| IC からは本体の今の dispatcher を呼ぶ | 覚えた dispatcher が織る前のトランポリンのままだったので、`ic->body->head.dispatcher` を呼ぶ（load 1 つ増、転送 1 段減） | o.m0 −10 命令前後（2026-10-06） | ideas/shipped/koruby-ic-call-current-dispatcher.md |
| 結んだ地点だけ refill で dc_tab を引く | 直接呼び出しを結んだキャッシュに印を付け、埋め直しのたびの表引きをそこだけに | Redmine 命令 −0.38%、optcarrot・railsbench は誤差内（2026-11-05） | ideas/shipped/koruby-dc-bound-refill.md |
| refinement の降格を局所化 | using が 1 つあると呼ばれたメソッドを全部単純経路から外していたのを、refine_set を持つメソッドだけに | Redmine AOT 373.93 → 357.56 ms（−4.4%、5 巡、2026-11-04） | ideas/shipped/koruby-refinement-scoped-simple-demotion.md |
| 組み込みとそのサブクラスの .new を軽く | 弱い表の番地ハッシュを fmix64 に、定数の引き直しを 1 回に、frames を例外時だけ | Redmine AOT −1.7%、SafeBuffer 風 .new 4997 → 2828 命令（2026-11-04） | ideas/shipped/koruby-builtin-new-cascade-trim.md |
| 裸の識別子のラッパノードを外す | `zork` の NameError のために包んでいた @noinline の node_vcall をやめ、印をノードの頭に置いて miss の所だけで読む（ASTro ではノードで包めば成功時も 1 段増える） | optcarrot 180 フレーム AOT 81.7 → 96.4 fps（2026-09-05、退行の修正） | sample/koruby/docs/perf.md 2026-09-05 |
| ブロックを渡すだけなら Proc を作らない（名前なしの `&` の一部） | `def m(a, &)` の転送を名前つきの passthru と同じ道に | AOT 866.3 → 443.0 命令 / 回（手元）、railsbench の上限 0.06%、時間は未計測（2026-12-23） | catalog call-blk-passthru-wide |
| 受け手なしの `m(a, &blk)` に地点のキャッシュ | ブロックなしのときは node_call と同じ「クラス == ekey なら入口へ」 | AOT 470.0 → 154.4 命令 / 回、`&nil` 520.0 → 209.3（手元）、railsbench の上限 0.14%、時間は未計測（2026-12-23） | catalog call-blkfwd-self-ic |
| 受け手つきの splat の呼び出しにも SD の中の当たり | `recv.m(*a)` にも受け手なしと同じ 1 行を置く | `o.g(*a)` 171.0 → 112.1 命令 / 回（手元）、railsbench の上限 0.03%、時間は未計測（2026-12-23） | catalog call-send-splat-entry-hit |

### ブロック・yield

#### ブロックフレームのリンクを yield ごとの関数呼び出しから外す
backtrace のためのフレームのリンクは、ブロックのフレームだけは呼び出し点に焼けず、毎 yield `korb_block_flink()` を呼んでいた（1 yield 約 23 命令のうち 10 が引数・退避）。C メソッドのリンクを CTX にタグ付きで持ち、生きている 2 つの道を inline にし、行番号を詰めた形のまま運ぶ。

- 効果: AOT 命令（sp4、perf stat -r 5）で block −6.49%、iterators −6.52%、methodchain −4.40%、optcarrot −0.30%（fps 276.2 / 279.5 → 284.0 / 283.5）。2026-09-12。
- 出典: ideas/shipped/koruby-yield-frame-link.md、~/ruby/src/trials/2026-09-12-koruby-yield-link、astro 133c2bf4

#### ブロック付き呼び出しは当たりを先に見て、C のイテレータは yseq に寄せる
ブロック付き呼び出しの IC の当たり判定を先頭に出し、`korb_yield` を inline にした（yb1）。yseq（ブロックを呼ぶ共通の道）が `&pr` と配列の展開も扱えるようにし、11 本の C イテレータをそこへ移した（yb2）。

- 効果: sp4（AOT、copy_gen、5〜10 巡の中央値）で master / yb1 / yb2 = yield 0.207 / 0.185 / 0.160 s、ブロック付き呼び出し 0.106 / 0.089 / 0.089、Range#map 0.150 / 0.146 / 0.114、optcarrot 299.8 / 295.6 / 304.2 fps、Redmine 374.5 / 373.0 / 375.2 ms（不変）。2026-11-04。
- 出典: ideas/shipped/koruby-yield-ic-first-yseq-wide.md、~/ruby/src/trials/2026-10-31-method-cache-invalidation/

#### times / each などのループをブロックごと地点の SD に焼く
リテラルのブロックを持つ times / each / upto / downto / step の地点で、組み込みのループとブロックの本体を呼び元の SD に一緒に焼き、yield を本体への直の飛び先にする（AOT と PGO）。上限なしでは optcarrot が遅くなったので、32 ノードの上限を付けて入れた。

- 効果: micro の 1 周 cycles（PGO）は times 13.98 → 6.98、each 14.05 → 6.41、step 15.00 → 6.99。optcarrot 1800 フレームは上限なしで 348.5 → 338.1 fps（負け）、上限 32 で 383.5 → 386.8 fps（差なし。熱いブロックは 148 ノードで上限の外）。2026-12-10。
- 出典: catalog block-loop-inline、~/ruby/src/trials/2026-12-10-koruby-pgo-strong/f3/README.md、master 431a52798

#### そのほかのブロックの手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| yield を持つだけのメソッドも simple entry に | ブロックを渡さない地点から呼ばれた uses_block のメソッドを入口に乗せる（ブロック付きは別ノード・別 IC） | yield_noblk2 −73.2%、他 10 本 + optcarrot + DOOM ±0.7%（2026-09-10） | ideas/shipped/koruby-uses-block-entry.md |
| 単純なブロックの yield を小さいフレームで | `korb_block_yield` を、引数が必須の scalar だけのブロックを inline で処理する薄い関数と、それ以外の full に分けた | aot+cached で structacc 0.192 → 0.16 s、block 0.191 → 0.15 s（best-of-9、2026-06-24） | sample/koruby/docs/perf.md 2026-06-24 |
| ブロックの形の印 | kw / 展開 / rest / opt の判定はパース時の定数なので、最初の yield で `yield_simple` に覚える（毎回 5 load → 1） | fat inline cache と合わせて optcarrot +3.2%（2026-09-06） | sample/koruby/docs/perf.md 2026-09-06 (round 3) |

### インスタンス変数・inline cache

#### 太った inline cache（呼び先の本体・入口・ローカルの数を IC に写す）
0 引数の self 呼び出しの SD は、1 回に約 1.5 回 L1d を外し、その 3 割が korb_method（calloc した 128 B）、2 割 5 分が NODE と IC だった。IC に本体・dispatcher・locals_cnt・params_cnt・simple を写し（40 → 64 B）、当たりの道は IC の値だけでフレームを組む。korb_method と本体の頭の 2 行に触らない。korb_method を 64 B 境界に揃える案は L1d の外れが +43% で逆効果だった（同じ set に揃って衝突する）。

- 効果: 手元の命令 −1.1%、L1d の外れ −6.7%。sp4 の optcarrot 180 フレーム 167.0 → 172.3 fps（+3.2%、3 round 交互）。2026-09-06。
- 出典: sample/koruby/docs/perf.md 2026-09-06 (round 3)、~/ruby/src/trials/2026-09-06-koruby-precise-perf/

#### メソッド探索のキャッシュを GC や特異クラスの変更で捨てない
copy GC はクラスを動かすので、GC のたびに method_serial を上げ、メソッドキャッシュ・super キャッシュ・IC を全部捨てていた。クラスを動かさないピン領域に置き、死んだクラスの番地は隔離して、16384 個たまったときだけキャッシュを全部捨ててから解放する（P3b）。method_serial は上げない。普通のオブジェクトへの extend / define_method も、全クラスの MRO・メソッドキャッシュでなく、そのクラスの分だけ捨てる。

- 効果: P3b は Redmine copy_gen 405.5 → 371.3 ms（0.916 倍）、GC 時間 0.66 → 0.54 s、optcarrot 293.7 → 303.1 fps（2026-11-03）。特異クラスの局所の失効は Redmine の interp 540.8 → 494.5 ms、AOT 500.1 → 455.3 ms（2026-10-29）。その前段のクラスごとの解決表（18fcb503）は railsbench −1.6%。
- 出典: ideas/shipped/koruby-gc-no-global-cache-flush.md、ideas/shipped/koruby-sing-plain-local-invalidation.md、ideas/shipped/koruby-pin-classes-keep-caches-across-gc.md、~/ruby/src/trials/2026-10-31-method-cache-invalidation/、master 625d8550・69080875

#### メソッド探索と MRO の作り直しを減らす
railsbench interp のメソッド探索は CRuby の 6 倍あった。Rails は send などをどこかで undef するので、send / new のたびに祖先を全部辿って undef を確かめていた。その答えを (クラス, mid) で serial 付きにキャッシュし、リクエストごとにできる特異クラスの MRO は親の重複除去済みの MRO から作る。探索もクラスごとの重複除去済みの平らな祖先配列を前から見る形にした（CRuby の iclass の連鎖にあたる）。

- 効果: railsbench interp 命令は MRO まわり 3 点で −8.5%（lobsters −4.1%、erubi-rails −1.0%）、平らな祖先配列で −3.4%（lobsters −4.1%）。どちらも手元、2026-10-03。MRO のキャッシュ（2026-09-30）は activerecord --plain 1 反復 666 → 436 ms（他の修正込み、手元）。
- 出典: ideas/shipped/koruby-mro-cache-singleton-and-undef.md、ideas/shipped/koruby-flat-ancestry-lookup.md、ideas/shipped/koruby-mro-linearize-cache.md、~/ruby/src/trials/2026-10-03-koruby-gc-cache-flush

#### そのほかのキャッシュの手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| 世代別 GC でも cmc と MRO を捨てない | 世代別の 8 backend だけ GC ごとに捨てていたのを、書き込みバリアを入れて残す | copy_gen の Redmine 1.02 → 0.98（copy 比）、lobsters 1.11 → 1.06、ovf +9%（2026-10-31） | ideas/shipped/koruby-gen-gc-keep-cmc-mro.md |
| 特異クラスの持ち主を欄から読む | `vm->sklass` の線形走査をやめ `KorbClass.attached` を先に読む（漏れの直し） | sing_churn defs 0.612 → 0.220 s、Redmine +0.2%（2026-11-02） | ideas/shipped/koruby-singleton-attached-lookup.md |
| is_a? / `when Klass` の答えを地点に 1 組覚える | 前回のクラスと答えの 1 bit を IC の空き欄に置き、同じクラスなら 1 比較 | casecls 257 → 197 命令、2 クラス交互の casepoly 144 → 171（負け）、railsbench −0.16% / −0.11%（2026-11-06） | ideas/shipped/koruby-kind-of-site-memo.md |
| `@a, @b = x, y` を一般の展開に | 代入先ごとに IC 付きの ivar_set になり、PGO で IC が定数に焼ける | optcarrot PGO 命令 −1.1%、時間は master と同程度（2026-12-10） | catalog massign-ivar |

### 分岐・コードの配置

#### P の回数で熱い腕を素通りに並べ、ivar_set の分岐を並べ替える（m7 + m8）
m8: node_if の then / else、and / or の右辺には、P（集める走行の記録）に腕の回数がもうある。比が 8 倍以上の地点だけ、焼くときに熱い腕を飛ばない側に並べる。railsbench の走った node_if の地点の 87.4% が比 8 以上で、向きは then 43% / else 57% と割れるので、固定の向きでなく P の向きが要る。生成器が本体を向きなし・_A1・_A2 の 3 つ出し、SPECIALIZE が名前を選ぶ（lib/astrogen.rb と runtime は変えていない）。`__builtin_constant_p` で 1 つのマクロにする書き方は gcc が expect を落とした。
m7: ivar_set_H は SD の条件分岐の外れの 15.6% を占めていた。いつも store してから holder が old かつ clean のときだけ値を見る順にし、P で遷移の shape が焼かれた地点は遷移の確かめ 1 本を先頭にした。熱い道で飛ぶ条件分岐は setter の SD で 3 → 0 本（逆アセンブルを目で数えた値）。

- 効果: railsbench PGO（8 round）。別 binary の比較で base 778.6〜790.3 ms に対し m7 768.8〜781.3、m8 770.7〜782.5、m7 + m8 753.8〜769.7（m7 + m8 だけ範囲が重ならない、fe_lat・L1i・op cache の外れも 5 round とも下がる）。同じ binary で m8 の向きだけを入り切りすると 769.7〜779.3 → 760.2〜769.1 ms（8 round とも低い）。30k_ifelse 63.7〜65.0 → 55.0〜56.4 ms。cycles は round で符号が変わり、見込みに届いたとは言えない。速くなる機構は未確認。2026-12-22、master a9f063a93。
- 出典: catalog m7-ivar-set-branch-order・m8-pg-arm-expect・m7m8-combined、~/ruby/src/trials/2026-12-20-koruby-railsbench-pgo/README.md §40〜§47

#### そのほかの配置の手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| SD を `-fno-tree-slp-vectorize` で焼く | SLP ベクトル化が staged slot への 8 B store 2 本を 16 B load にまとめ、store-forwarding が失敗する | nested_loop cycles 1398M → 388M（pool 版）、master に付けても −9%、optcarrot 中立（2026-09-06） | docs/perf.md §4.10、sample/koruby/docs/copy_and_patch.md |
| 後判定のループを別ノードに | `begin ... end while` を node_post_while に分け、interp の dispatcher が post を読まない（実行時に変わらない構造はノードの種類で表す） | while2 命令 −3.2%、nested_loop −1.7%、AOT は中立（2026-07-13） | sample/koruby/docs/perf.md 2026-07-13 |

### 生成コードの大きさ・共有

#### 速い道で使わない operand を、使う所で読む（korb_id / korb_line）
メソッド名や行番号の operand は、ほとんど外れの道でしか使わないのに、SD の速い道の先頭で穴から読んでいた（穴は不透明な asm なので gcc が分岐の中へ沈められない）。生成器の型の表に `korb_u32_ref` を足し、operand を「穴の番地」として渡して、使う所で初めて読む。速い道で使わなければ gcc は読み込みを外れの道へ沈める。operand の扱いを名前でなく型で分ける形（user 12/08「型でわけるのが一番かっこいい」）。前段に、二項演算の `line` を `flink` に改名したら穴から外れて即値で焼かれ、fib −2.68% / optcarrot AOT −0.96%（命令、2026-09-13）という観測があった。

- 効果: optcarrot fps +4.0%、cycles −3.8%（sp4、単独）。AOT の SD にも効く。2026-12-10、master b958752f1。
- 出典: catalog lazy-id-line-operand、~/ruby/src/trials/2026-12-10-koruby-pgo-strong/f1/README.md、docs/perf.md §6「オペランドを穴にするか即値で焼くか」

#### 当たりの道で使わない operand を外れ側の関数へ
穴の値は asm の即値なので、外れ側だけで使う operand も SD の先頭で作られ退避されていた。当たりの道だけ NODE_DEF に残し、外れ側は `n->u.<node>.*` を読む本体側の関数（`#ifndef NODE_SKIP_COLD` で本体にだけ定義）に出した。

- 効果: 定数読み `x = Base` 67 → 42 命令（YJIT 30）、`is_a?(Base)` 141 → 104。optcarrot は run 87 で −3%。2026-10-06。
- 出典: ideas/shipped/koruby-sd-cold-operands-out-of-line.md、~/ruby/src/trials/2026-10-04-koruby-railsbench-blunder-hunt、master b001b55d

#### そのほかの大きさの手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| Hash ヒントの `[]` の探索を関数へ | 写しの中の探索を korb_aref_hash へ | railsbench PGO −0.77%（cycles −0.56%）、他 9 本は差なし（2026-11-18） | ideas/shipped/koruby-aref-hash-outline.md |
| `$~` を使うメソッドの入口・出口の退避を関数へ | korb_bref_enter / leave | 写し 1 本約 160 B 減、railsbench ±0（「遅くならないなら小さい方がよい」、2026-11-18） | ideas/shipped/koruby-bref-outline.md |
| Proc#call の当たり側を関数へ | korb_proc_call_site | railsbench −0.50%（巡の幅が重なる）、他 9 本 ±1%（2026-11-18） | ideas/shipped/koruby-proc-call-outline.md |
| void* operand を SD から実行時に参照 | astrogen の既定（NULL で焼く）のせいで @noinline だった多重代入・パターンマッチを焼けるように（@noinline の子は AOT でも interp で走る） | `DISPATCH_node_*` の self 3.2% → 0.08%、round 2 全体で optcarrot +2.0%（2026-09-06） | sample/koruby/docs/perf.md 2026-09-06 (round 2) |

### 数値・比較

#### 算術の地点に、集める走行が見た型を焼く（kind ty）
算術・比較・`[]` の地点で、集める走行が見た型の組を記録し、1 種類だけなら Float の地点に Float の道を SD に入れる。Integer の地点の機械語は 1 命令も変わらない。11/08 は optcarrot・railsbench が Integer ばかりで一度却下したが、user の「Float 主体アプリなら意味あるんじゃない？」で数値系を数え直した。12 月に `@kind_profile(ty)` として P の形式に作り直し、interp は外れたときだけ種類を記録する（K1）。

- 効果: 集合版（branch の時点、sp4）で nbody 163.8 → 127.9（−21.9%）、matmul 634.6 → 476.7（−24.9%）、blurhash 444.6 → 375.3（−15.6%）。最終版で railsbench 936 → 925 ms（−1.18%）、optcarrot +1.33%。master の形は 12 月の作り直しで、branch の commit は master の祖先に無い。
- 出典: catalog tyset-arith-type-hint、~/ruby/src/trials/2026-11-07-koruby-pgo/README.md §13、~/ruby/src/trials/2026-12-07-koruby-profile-proto/README.md

#### そのほかの数値の手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| Fixnum の速い道（あふれの検出つき） | `__builtin_add_overflow` で足し、あふれたら Bignum へ | 記録なし（旧 koruby の記録で「算術の重いベンチで重要」とだけある） | sample/koruby/docs/perf.md「成功した改善 3」 |
| 即値のタグを CRuby と同じ並びに | `RTEST` で nil と false を 1 回の test で判定。2026-07 の並べ替えで FLONUM_P 4 → 2 ops | 記録なし（数字なし） | sample/koruby/docs/perf.md「成功した改善 4」・2026-07-01 |
| `push` 1 個と Fixnum ** 小さい Fixnum を写しの中で | `len < capa` なら直接書く、指数 0..62 は二乗法で | lee 100 → 87 ms（−12.5%、3 巡とも）、他 9 本と railsbench は揺れの中（2026-11-18） | ideas/shipped/koruby-sdi-push-pow-inline.md |

### String・Symbol

#### String に coderange（7bit / VALID / BROKEN）を持たせる
文字位置の変換を毎回 UTF-8 を走査して求めていたので、長い文字列を `s[i]` で回すと二乗になっていた。容量の欄の bit 29-30 に印を置き（容量の上限は 2 GiB → 512 MiB）、7bit なら `s[i]` は O(1)、VALID な UTF-8 は 8 バイトずつ頭のバイトを数える（CRuby の str_utf8_nth と同じ形）。文字数は持たない。書き込みの漏れは CodeQL の規則で 0 件に保つ。

- 効果: 手元で ASCII 4 万字の `s[i]` を回す 0.030 → 0.0026 s（CRuby 0.0027）、UTF-8 2.4 万字 0.808 → 0.078 s（CRuby 0.079）。sp4 の ruby-bench 20 本の時間比の中央値 1.001、遅い方は strfmt 1.05・strscan 1.03・str 1.03。2026-11-18。
- 出典: ideas/shipped/koruby-string-coderange-cache.md、~/ruby/src/trials/2026-11-17-koruby-complexity-survey、master 8c3a7518f

#### そのほかの String・Symbol の手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| symbol の intern を O(1) に | 線形走査と毎回の strlen を、開番地のハッシュ表と長さの表に | 混合ベンチ 28.4B → 7.0B 命令、約 4.2 → 0.66 s（2026-07-01） | sample/koruby/docs/perf.md 2026-07-01 |
| C の文字列リテラルの intern をアドレスで | `korb_intern(vm, "lit", n)` 1,100 か所に (アドレス, 長さ) → id の 512 枠 | railsbench interp 命令 −1.4%、lobsters −1.3%、erubi-rails −1.3%（2026-10-03） | ideas/shipped/koruby-intern-literal-cache.md |
| fstring の弱い表を墓標で 1 件ずつ消す | 死んだ entry が 1 つでもあると索引を全部作り直していた（weak の sweep 606 回中 603 回） | micro 2.032 → 1.212 s、railsbench --plain 1086.9 → 1077.3 ms（範囲は重なる、2026-12-17） | ideas/shipped/koruby-fstr-weak-no-reindex.md |
| encode / Encoding.find などに近道 | 変換が要らない encode / encode! を C で即返す、名前の表、WeakKeyMap の鍵検査を C に | encode 36,419 → 3,020 命令（--plain）、railsbench AOT 1261 → 1229 ms（2026-10-06）。「86 万命令 = 2 割強」は 7.6 倍の過大で撤回 | ideas/shipped/koruby-prelude-builtin-fastpaths.md |
| format の memstream を使い回す | format ごとに open_memstream を開かず VM に 1 本持つ（再入は自前に落とす） | sprintfb 0.612 → 0.44 s（YJIT 0.49、2026-06-24） | sample/koruby/docs/perf.md 2026-06-24 |

### Array・Hash・Range

#### 小さい Array / String / Hash の中身を本体に埋め込む
中身の別確保をやめて確保を 1 回にした（CRuby の embed / ar_table）。Array は容量 6 以下、String は 39 以下、Hash は 4 組以下。読むたびに内外を分岐する版は optcarrot が +2.1% 命令で悪化したので、自分を指す辺と詰め物で分岐をなくした。

- 効果: AOT 命令 / 回で ary_lit 227 → 170、String#== 407 → 340、hash_lit 261 → 198（Hash の検索は +3〜6）。railsbench の確保 3,658 → 2,249 回 / リクエスト、sp4 AOT railsbench 1280 → 1261 ms、optcarrot 746 → 748 ms。「別確保が最大の取りこぼし」という仮説は外れた（確保 −39% で時間 −1% 程度）。2026-10-05。
- 出典: ideas/shipped/koruby-object-embedding.md、~/ruby/src/trials/2026-10-04-koruby-railsbench-blunder-hunt

#### Array#shift / unshift を O(1) に
持ち主の配列が自分自身の view（Array の共有の仕組み）になり、shift は先頭の位置を 1 語進めるだけ、unshift は前の空きを使う。読み出しは変えない。9/28 に却下した形（先頭のずれを持ち、全要素アクセスで足し算する。配列系ベンチが命令 +1〜9%）とは違い、読む側に仕事を足さない。

- 効果: キュー 20 万回が 20 s 超 → 0.15 s（CRuby 0.16 s）。sp4 の ruby-bench 20 本の時間比の中央値 1.000、RSS 1.000。2026-11-17。
- 出典: ideas/shipped/koruby-array-deque.md、~/ruby/src/trials/2026-11-17-koruby-complexity-survey、master 5e8b60943

#### そのほかの Array・Hash の手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| koruby だけ二乗だった 9 件を直す | Float / Bignum の Hash の鍵を索引に、uniq を開番地の表に、Rational の + - * を Knuth の形に、Array#dup を 64 要素以上で共有、ほか | 2 万件の Float 鍵 2.56 → 0.0014 s、調和級数 2 万項 15.48 → 0.62 s（CRuby 1.38）、ruby-bench 20 本の中央値 1.001（2026-11-18） | ideas/shipped/koruby-algorithm-holes-1117.md |
| Hash#dup / Array#dup を一括で写す | ペア・索引・キーの hint をそのまま写す（CRuby の st_copy） | 20 キー 6936 → 847 命令（YJIT 2061）、Array#dup 8 要素 667 → 487（2026-10-06） | ideas/shipped/koruby-hash-dup-st-copy.md |
| Array#hash の要素ごとの判定を 1 回に | 利用者の #hash の有無を 1 回だけ見て、葉は walker を通さない | Redmine 命令 −2.6%・時間 −1.0%（クラスごとの答えの記憶と合わせて、2026-11-04）。初めは refinement の降格の下で測って差なしとして却下し、後で覆った | ideas/shipped/koruby-ary-hash-leaf-inline.md |
| `a[i, n] = 同じ長さの Array` をその場で | 長さが同じなら作り直さずに書く | ary_tiles 104.1 → 78.3 cycles / 反復、optcarrot 命令 −1.6%・cycles は読めない（2026-12-11） | catalog ary-aset-range-inplace |
| Array#rotate! と同じ長さの splice を一括 store | 3 回反転（4n store）を写し + 一括 store 2 回（n store）に | round 2 全体で optcarrot +2.0%（2026-09-06） | sample/koruby/docs/perf.md 2026-09-06 (round 2) |

### 正規表現

#### コンパイル済み正規表現のキャッシュを広げる
regex_bridge の直接写像 128 枠を、128 を超えるパターンを使う gem（grape / Mustermann）が追い出し合い、照合のたびに再コンパイルしていた。1024 枠にし、ソースのアドレスから枠を引くメモでパターン全体のハッシュを省いた（2026-09-30）。次に Rails のパターンも枠を取り合っていたので、16384 枠の 2-way にした（2026-10-03）。

- 効果: grape 141.4G → 63.8G 命令（kwargs の修正込み）、addressable-equality 71.8G → 35.7G（手元）。2-way で railsbench interp 命令 −4.9%、lobsters −1.2%（手元）。
- 出典: ideas/shipped/koruby-regex-compile-cache-1024.md、ideas/shipped/koruby-regex-cache-2way.md

正規表現エンジン（astrogre）の先頭の `.*` を改行の直後だけ試す直し（5 万字の `/.*x/` 8.37 → 0.0008 s）は、上の「koruby だけ二乗だった 9 件」に入っている。

### 定数・グローバル変数

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| `class << self` の中の定数読みをキャッシュ | 名前のない特異クラスが cref の定数読みを、cref の serial 付きで | railsbench interp 命令 −1.5%、lobsters −3.0%、erubi-rails −17.6%（時間 −11%、2026-10-03） | ideas/shipped/koruby-const-singleton-cref-cache.md |
| deprecate_constant があっても A::B をキャッシュ | どこかに deprecated な定数があると全 A::B のキャッシュを埋めなかった（Rails は使う） | railsbench interp 命令 −5.0%、lobsters −2.6%、erubi-rails −1.7%（2026-10-03） | ideas/shipped/koruby-const-path-cache-deprecated.md |
| 名前だけで引く定数検索にキャッシュ | 表は追記と墓標だけなので、名前 → 最初の行の添字を 512 枠で | etanni 55.8G → 33.6G 命令、1 反復 927 → 568 ms（手元、2026-09-30） | ideas/shipped/koruby-const-get-name-cache.md |

### 例外・backtrace

#### ensure 節を EVAL_ARG で呼び、AOT で焼く
node_begin は ensure 節を `EVAL(c, ensure_b, slots + 1)` で呼んでいた。EVAL は実行時に子の dispatcher を引くので、AOT でも ensure 節はインタプリタで走っていた。slots を 1 つ進めて EVAL_ARG で呼ぶ（SD では焼いた子が渡る）。どの抜け方（正常・return・break・throw・raise）でも RESULT の state として node_begin に戻るので、ensure 節の写しは要らず、焼くのは 1 つで足りる（CRuby は抜け口ごとに ensure を写す）。

- 効果: ensure 付きメソッドの 1 呼び出し 33.0 → 25.5 cycles（−23%）、railsbench 941.5 → 934.5 ms（−0.74%、8 組中 6 組で速い）、optcarrot は変わらず。見積もり（0.2〜0.5%）より大きく、理由は調べていない。2026-11-09。
- 出典: ideas/shipped/koruby-aot-ensure-eval-arg.md、~/ruby/src/trials/2026-11-09-koruby-aot-ensure、master 402479b9

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| フレームの識別をアドレスの範囲でなく集合で引く | 性能でなく正しさの直し。identity の欄が method の入口を指すかを登録済みアドレスの最小 / 最大で判定していて、割り当ての位置で backtrace のラベルが化けた。集合で引き、範囲は前段の安い棄却に残す（読むのは backtrace だけで速い道に出ない） | 記録なし（2026-09-22、astro 93ca60d5） | ideas/shipped/koruby-frame-identity-address-range.md |

### GC・メモリ

#### copy_gen の若い領域を 8 MB から始めて伸び縮みさせる
若い領域を 64 MB 固定から、8 MB で始めて minor の残りが 1/4 を超えたら倍、1/16 未満が 8 回続いたら半分にする形（y4、上限なし）にした。minor の時間は残した量にほぼ比例し、回数の固定費は小さい、という観測から。6 つの形を sp4 で比べ、user の「メモリは y4 でいきましょうか」で決めた。

- 効果: 64 MB 固定比で時間の中央値 0.99、RSS の中央値 0.69、hexapdf 0.92。遅れが残るのは binarytrees 1.11・gcbench 1.17（縮める規則が原因、縮めない形なら gcbench 1.00）。splay は RSS 1.66 倍。2026-11-17。
- 出典: ideas/shipped/koruby-copy-gen-young-adaptive.md、~/ruby/src/trials/2026-11-17-koruby-young-adaptive、master 375366f4b

#### AST を parse 1 回ごとの置き場に置き、major GC で解放する
railsbench の生きている malloc 165.7 MB のうち 127.5 MB が AST で、ノードを 1 つずつ calloc していた。eval / load を繰り返すと AST が溜まる（同じ eval 5 万回ごとに +58 MB）。parse 1 回を 1 単位として VM の置き場から取り、major GC で生死を決めて死んだ単位を free する。ノードは機械語・dispatcher・穴の表から番地で指されるので、動かさない領域に置く。

- 効果: railsbench の最大 RSS −16 MB（単位化）、free でさらに −4 MB。起動の命令数 −4〜6.5%。optcarrot・railsbench は遅くならない（sp4、2 巡）。eval_expr 40 万回 42.8 → 43.0 MB（free なしは 20 万回で 57 → 111）。2026-11-20、master 816ce55b8。
- 出典: ideas/shipped/koruby-ast-memory.md、~/ruby/src/trials/2026-11-19-koruby-node-arena

#### そのほかの GC の手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| 世代別 GC を既定に | copy_gen は minor で young だけを走査し、retained を写さない（いまの既定は copy_gen） | gen_gc ベンチで GC 時間 0.092 → 0.025 s（−73%）、wall 0.48 → 0.43 s（2026-06-19） | sample/koruby/docs/perf.md「世代別GC ベンチ」 |
| 止まったスタックも [top, high_water) を 0 に | 性能でなく不具合の直し。止まっている Fiber / スレッドのスタックの使い終わった部分に古いポインタが残っていた | 記録なし（major を毎回にする設定で SEGV が出ていた、2026-11-19） | ideas/shipped/koruby-major-gc-latent-bugs.md |
| 関数ポインタを GC が起きうる / 起きないで型分け | 性能でなく CodeQL の門番の穴を閉じる。1 要素の struct で包み、渡す所を検査 | 速い道の機械語は同じ。旧閉包より増えた候補は 8 件、本当のバグは 0（2026-12-02） | ideas/shipped/koruby-gc-effect-fnptr-types.md |

### frame・slots

#### 開いている closure の env を各フレームの欄に持つ（per-frame EP cell）
eager な TOPLEVEL_BINDING がトップレベルのフレームに env を開いたままにするので、`vm->open_env_cnt >= 1` が常に立ち、全メソッド・ブロックの return が開いた env の表を歩いていた（method_call の約 40%）。開いた env をフレームの欄（当時は base[-1]、いまは base[-2] の EP）に置き、return は自分の欄だけを見る。グローバルな表は全部やめた。frame のヘッダはローカル変数の下に置き、ステージした受け手と引数がそのまま self とローカル変数になる（呼び出しで値を動かさない）。

- 効果: aot+cached の YJIT 比で nested_loop 6.34 → 0.59、while2 4.83 → 0.24、ackermann 5.69 → 1.39、method_call 3.65 → 1.21。2026-06-21。
- 出典: sample/koruby/docs/perf.md 2026-06-21、sample/koruby/docs/gc_frame_slots.md §3

#### フレームの見出しの 0 書きを呼び出し点から呼ばれる側へ
呼び出し点は引数を評価する前に EP = 0 と identity = 0 を書き、入口で identity を書き直していた（毎回 2 回書く）。呼び出し点は link だけ書き、EP = 0 はメソッドの入口が書く（gcc が出口の `EP == 0` の確かめを畳む）。identity の 0 書きを外すため、捕獲のないブロックの識別子だけの env もフレームの EP に繋いで出口で閉じる形にし、その途中で master のバグ（深い所の `$~` の家の取り違え）も直した。user「まぁ入れちゃお。こっちのほうがシンプルでしょう」。

- 効果: ucm の mcall 81 → 76 命令、attrget 83 → 81。railsbench 5,444.6M → 5,425.0M 命令 / 反復（−0.36%、手元 sp1）。2026-11-07。
- 出典: ideas/shipped/koruby-callee-writes-frame-header.md、~/ruby/src/trials/2026-11-05-koruby-call-paths §9

#### そのほかのフレームの手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| ローカルの 0 埋めを数が少なければ inline | `memset` を PLT で呼んでいたのを、4 個までは switch の store に | method_call 命令 −1.6%、optcarrot AOT 1 フレームあたり 119.55M → 117.74M（−1.52%、2026-07-14） | sample/koruby/docs/perf.md 2026-07-14 |

### 起動・読み込み

#### prelude の構文解析を前もって組み立て、読み込み中の HASH を覚える
起動 `-e 'p 1'` の命令を段ごとに削った。本体の分割で子ごとに数え直していたのを表に持ち、strcmp の表引きをシンボルごとの印に、code store の読み込みの間だけ HASH を覚える（読み込みの間はノードを書き換えないので安全）、SD を dlsym でなく store の .so の動的シンボル表から作った索引で引く。最後に prelude の parse の結果を組み立てる C を焼いた prelude_ast.so にした。

- 効果: 起動の命令は preload ありで 528M → 260M、preload なしで 305M → 212M（2026-11-21 前半）、prelude の組み立てで preload なし 212.8M → 126.8M（手元）。optcarrot AOT 180 フレームは命令 −2.4%（起動の分）、fps は負荷の幅の中。sp4 では未計測。
- 出典: sample/koruby/docs/perf.md 2026-11-21 の 2 節、~/ruby/src/trials/2026-11-21-koruby-startup

#### そのほかの起動の手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| ブロック付き・kw の入口を最初の呼び出しで作る | parse 時の登録は焼くときだけにし、IC を埋めるときに入口を作る。全消去は登録のある名前だけ回る | `p 1` 400.23M → 381.54M（−4.7%）、Redmine 5 反復の全体 65.19G → 60.96G（sp3、2026-11-06） | ideas/shipped/koruby-lazy-call-entries.md |
| prelude を preload_store に 1 回だけ焼く | 全プログラムで同じ prelude の SD（約 73 個）を毎回焼いていたのを分けた | aot+compile で ackermann 1.40 → 0.49 s、while 1.07 → 0.25 s（2026-06-24） | sample/koruby/docs/perf.md 2026-06-24 |

### code store・焼き・ローダ

#### AST の部分木ごとに C を焼く（ASTro の AOT）
koruby の AOT は ASTro の部分評価そのもので、ノードの部分木ごとに `SD_<hash>` を生成し、子への dispatch も特化した SD を直接呼ぶ。`static inline` の連鎖なので gcc が木全体を 1 関数に畳める。SD は構造ハッシュで鍵づけされ、同じ形の部分木はプログラムをまたいで共有される（Reusable の原則）。

- 効果: fib(35) 0.55 → 0.24 s（旧 koruby の記録）。
- 出典: sample/koruby/docs/perf.md「成功した改善 1」

#### 地点ごとの値を穴で渡し、SD を共有したまま即値にする（pool → patch）
SD を形ごとに共有すると、地点ごとの値（IC・子の NODE*・mid・行番号）は実行時に NODE から読むことになり、依存ロードが深くなる。symbol ID などを hash に含めて即値で焼く実験は optcarrot +10.6% だったが、別プログラムの同じ形が SD を共有できなくなるので入れなかった。代わりに、SD は値を SD インスタンスの穴の表から読み、表は load 時に記述子を再生して埋める（経路 P、pool）。さらにローダが SD の機械語を写して穴を即値に patch する（経路 L、patch）。arena は memfd の二重マップで 16 B 単位に詰める。穴は asm の即値で包み、gcc に穴どうしを導出させない。

- 効果: pool で optcarrot 180 フレーム 171.9 → 205.7 fps（+19.7%、3 round 中央値）、手元の L1d の外れ 396M → 148M（−63%）、命令はほぼ同じ。ローダ（hot の本体だけ）でさらに 207.3 → 223.9 fps（+8.2%）。4 KB 単位の mprotect の初版は +4.6% で、詰めて密度を上げて伸びた。2026-09-06。
- 出典: sample/koruby/docs/copy_and_patch.md、~/ruby/src/trials/2026-09-06-koruby-precise-perf/

#### 32 ビットの穴を movl にする
patch の穴は全部 `movabsq $imm64`（10 バイト）だった。`korb_id`・行番号・`shape_id` など 4 バイトの欄の穴は、arch backend の `ASTRO_ARCH_HOLE_IMM32` で `movl $imm32`（5 バイト）にする。言語側は変えず、穴 1 つが asm の 1 命令であることも変わらない。

- 効果: optcarrot 1800 フレームの SD の機械語 PGO −3.0%、AOT −2.1%。PGO cycles は中央値で −1.3〜−2.3%（遅い回を除くと −0.9%）、AOT は遅い回を除くと −2.7%。命令数は PGO −0.11%。optcarrot 以外は測っていない。2026-12-10。
- 出典: ideas/shipped/astro-patch-hole-imm32.md、catalog hole-imm32、~/ruby/src/trials/2026-12-10-koruby-pgo-strong/f4/README.md、master d850f11aa

#### そのほかの焼きの手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| よく使う組み込みの send を名前ごとの SD に | 表にある名前（第 3 弾で 61 個）の send の SD を、IC がその組み込みを指していれば本体をその場で / C 関数を直接、に差し替える（ノードは増やさない） | optcarrot AOT −5%（手元）、psych-load AOT 1112 → 892 ms、AOT 命令 sudoku −44%（2026-10-01〜02） | ideas/shipped/koruby-aot-inline-builtin-sends.md |
| SD の共通部分をプリコンパイル済みヘッダに | node.h など展開後 18,616 行を .gch にし、store に 1 回だけ作って使い続ける | 焼き（ccache なし）railsbench 1,147 → 782 s、optcarrot 24 → 17 s（最初の版、2026-11-19） | ideas/shipped/koruby-sdpch.md |

### PGO（profile の使い方）

#### P の形式（観測を node.def の注釈で書く）
PGO を、集める走行が書く P（観測）と、焼くときに P から決める D に分けた。node.def の operand に `@count_profile`（子の回数）・`@kind_profile`（地点の種類）を付け、生成器がそれを読む。本体の鍵 H は 1 つにし、P は P を使わない形の鍵 H0 で引く。仕様は docs/profile_spec.md。9 回に分けて入れ、計画から oH を作る形で焼いた鍵と走る鍵のずれ（nbody で 22 件）を 0 にし、interp は外れたときだけ種類を記録する（K1、user 12/08 了承）を既定にし、古い経路（TYHINT / PGCOLD）を消した。

- 効果: 9 回目で optcarrot（aot → pgo）304.0 → 318.3 fps、nbody / matmul / blurhash / erubi 23 / 82 / 80 / 91 → 17 / 71 / 68 / 92 ms（erubi は 1 ms 遅い）。焼きの CPU は railsbench で 11,899 → 4,464 → 406 s。各回の数字はその回の base に対するもので、回をまたいで比べていない。2026-12-07〜09。
- 出典: catalog profile-spec-design・profile-proto、~/ruby/src/trials/2026-12-07-astro-pgo-design/、~/ruby/src/trials/2026-12-07-koruby-profile-proto/README.md

#### ivar の IC を P から埋め、SD では定数の写しにする
ivar の読み書きの地点は、IC の shape_id と slot を毎回読む。P に地点の shape を名前の並びで記録し、load 時に IC を埋める。node.def の IC の operand の型を `COMPILED_CONST struct korb_ivcache *` に変えるだけで、生成器が SD では IC を定数の写しにする（型で分ける）。shape_id は穴（load 時に今の走行の値を書く）で、slot は定数。写しは書けないので外れは読み取り専用の関数に回す。第 1 案（IC を 4 entries にして別の operand に shape を持つ）は optcarrot で一度 +7.1% 命令になり、railsbench の「−25%」は焼けていない store との比較で撤回した。

- 効果: 読みの第 2 案で optcarrot 180 フレーム 648.8 → 629.5 ms（−3.0%）。書き込み・`@x += v` への拡張（手 2）で optcarrot fps +5.8%・cycles −5.2%、id / line の手と合わせて 1800 フレーム 333.1 → 368.2 fps。2026-12-09〜10、master b179028d6・b958752f1。
- 出典: ideas/shipped/koruby-pg-ivar-shape-const.md、catalog ivar-ic-compiled-const・ivar-set-arith-const、~/ruby/src/trials/2026-12-09-koruby-pgo-shape/、~/ruby/src/trials/2026-12-10-koruby-pgo-cc/

#### self の検査を最初の ivar の地点だけで行う（LEAD / TRUST）
メソッドの本体で、self の型と shape の検査を最初の ivar の地点（LEAD）だけで行い、後の地点（TRUST）は省く。LEAD が外れたら本体を interp で最初からやり直す。最初の形は C で木を歩いて決めていた（node の意味を C で書き直していた）のを、parse が LEAD を選び、同じ値の穴を 1 つのリンク時定数にまとめ、ivar の領域を long long で読み書きして gcc の型による別名解析で後続の検査を消させる形に作り直した。

- 効果: 最初の形で optcarrot 1800 フレーム 386.9 → 398.5 fps、作り直し（f5）で 410.7 → 443.3 fps（命令 115.66 → 106.34 G、cycles 22.29 → 20.71 G）。f5 の数字は merge の commit メッセージから写した値。2026-12-10〜11。
- 出典: catalog selfck-lead-trust、~/ruby/src/trials/2026-12-10-koruby-pgo-strong/f1/README.md、master 48623c52b・1e9833a67

#### `@x += v` が AOT より遅くなる 2 つの形を直す
PGO で AOT より命令数が多くなる形を 2 つ見つけて直した。1 つ目: LEAD の `@x += v` の値が Bignum・String など SD に速い道の無い 1 種類だけのとき、呼ぶたびに本体を interp でやり直していた。LEAD を残すのは Fixnum だけ・Fixnum どうし・kind を焼いた Float のときだけにした。2 つ目: shape を P から焼いた地点で値が道から外れると、空の cache を渡すので shape が合わず毎回いちばん遅い道まで落ちていた。外れの関数が受け手の shape から slot を引いて渡す（node.def は変えないので SD は同じ）。

- 効果: 命令 / 呼び出し（手元の micro）で lead_big 27,716 → 5,541（AOT 5,891）、lead_str 26,916 → 4,723（AOT 5,072）、arith_poly 1,196 → 789（AOT 602、直した後も 1.31 倍）。nbody の既定の PGO は 423.11 → 423.19 M 命令で変わらない。時間は測っていない。2026-12-23、master 4052817a9。
- 出典: ~/ruby/src/trials/2026-12-20-koruby-railsbench-pgo/README.md §50.4・§56

#### 文字列の eval で定義した本体を、PGO のときだけ SD に結ぶ
`class_eval(文字列)` などが定義したメソッドの本体は、焼かれて code store に入っても走る側で結ばれず、解釈器で走っていた。Rails は delegate や属性のメソッドを文字列の eval で大量に作る。PGO のときだけ、P に記録があり入口が 100 回以上の本体を、eval が登録した後に Hn（名前込みの鍵）で P を引いて SD に結ぶ。AOT で全部結ぶ形は 11/04 に却下していた（user「eval のを AOT するのはやりすぎじゃないかな」→ 11/15「Eval は PGO かな。やるなら。」）。

- 効果: railsbench PGO（同じ binary・store・P、8 round）で 776.2〜789.4 → 758.5〜772.4 ms、m7 + m8 の上でも 765.5〜774.4 → 745.1〜756.1 ms（どちらも範囲が重ならない）。命令 −1.14〜−1.22%（手元）、eval の本体に入る回数 230,627 → 0 / 反復。境目なしだと 1 回きりの eval が多い micro で命令 +28%。2026-12-23、master fd0a179eb。
- 出典: catalog pg-eval-bodies-bind、~/ruby/src/trials/2026-12-20-koruby-railsbench-pgo/README.md §48・§52・§58

#### C メソッドの地点から P の C 関数を直接呼び、本体を地点に置く
P が地点で見た C 関数を、SD から `call rel32` で直接呼ぶ（ローダに関数の穴を足した）。当たりは ckey（「このクラスなら P の C 関数に当たる」1 語）の比較。SD に展開すると SD の入口で退避するレジスタが増え（熱い SD で push 1 → 4 本）optcarrot の命令が +0.77% になったので、生成器が地点ごとの noinline 関数を出す形（s2p）にした。入口の push の数は `make test-sd-entry` で見る。続いて nil?・empty?・key? などの本体を cinl/ の X マクロ 1 か所に書き、地点の SD の中に展開した。refinement は、その名前が初めて refine されたら cache を捨て、以後 ckey を立てない（当たりの道から検査を消す）。P が Ruby の入口か attr_reader だけを見た地点は、名前ごとの SD でなく通常の send にした（6 行の変更）。

- 効果: s2p で railsbench PGO 803.1 → 789.5 ms（6 回とも base の範囲の外）。本体ノードは micro の nil_obj 7.5 → 4.6〜4.8 cycles だが railsbench は単独で揺れの中（792.0 → 792.0）。入口の形だけで 792.0 → 787.0（−0.6%）、本体ノードと合わせて 784.8（−0.9%、12 / 12 round で速い）。2026-12-12〜16、master 27c5d63e6・7e08f8bc3。
- 出典: catalog cfunc-site-direct-call・cfunc-body-nodes・sdi-entry-plain-send、~/ruby/src/trials/2026-12-12-koruby-pgo-cfunc-bake/、~/ruby/src/trials/2026-12-15-koruby-pgo-cfunc-inline/

#### そのほかの PGO の手

| 名前 | 何をするか | 結果 | 出典 |
|---|---|---|---|
| send の地点に送り先の種類を焼く（sh） | attr_reader や C メソッドにだけ当たった地点は、その腕だけを SD に置く。12 月に `@kind_profile(sh)` に作り直した | micro attrget 81 → 65 命令。railsbench 単独では時間 ±0 で一度「採用候補」を撤回。Float の `@x += v` と合わせた branch（master の祖先には無い）で nbody 173.7 → 92.7（−46.6%）、railsbench 942 → 925 ms（2026-11-09） | catalog pgsite-send-hint |
| P の entry 集合を足された行だけで更新 | file を load するたびに約 15 万行から作り直していたのを差分に（起動と読み込みだけに効く） | railsbench 2 反復の走行全体 37.33〜37.65 → 27.58〜27.59 G 命令（手元）、時間は未計測（2026-12-23） | catalog prof-entries-incremental |

### C 拡張・ライブラリ

#### JSON の parse / generate を C の組み込みに
json 3.0.2 の純 Ruby 移植のうち、よくある形だけを C で処理し、それ以外（エラー・特殊なオプション）は Ruby 移植へ落とす（文言・位置が CRuby と同じまま）。コンテナは閉じた時点で一度に作り、キー 128 本の直接写像のキャッシュ、8 バイトずつの走査、float は json と同じ Eisel-Lemire / fpconv（CRuby とビット一致）。generate は Ruby のオブジェクトを作らずに malloc のバッファへ書く。

- 効果: Ruby 移植比 14〜84 倍。CRuby の json 拡張と比べて parse twitter 0.716 vs 0.683 ms、canada 3.470 vs 4.002、generate twitter 0.397 vs 0.301、canada 6.21 vs 4.91（sp4、AOT）。2026-09-29。
- 出典: ideas/shipped/koruby-native-json.md、~/ruby/src/trials/2026-09-29-koruby-json-native

### 案の台帳では計測中のまま、master に入っているもの

ideas の台帳では ready / measuring のままだが、実装の commit が master の祖先にあるか、案の名前の仕組み（関数名・実験の印）が master のコードにあるもの。上の各分野には入れていない（工夫ごとの解説をまだ書いていない）。既定で効いているか（環境変数や EXPERIMENT の印で切れていないか）は確かめていない。「要確認」は、台帳の commit が master に無く、コードの印も確かめられなかったもの（11 月の railsbench の直しで、後で作り直して入った可能性が高いが未確認）。

| 名前 | 記録の効き（台帳の 1 行から） | master にある印 |
|---|---|---|
| ready/koruby-aset3-inplace | a[i, n] = 同じ長さの Array をその場で | 647a3dbe6 |
| ready/koruby-blkfwd-outer | mb81 1,461 → 1,174 命令、Proc と Env が ~94k ずつ減る | 4e39ccba、node_send_blkfwd_outer |
| ready/koruby-blop-timed-list | idle 5000 本で epoll 3.19 → 0.049 秒 | blop_timed |
| ready/koruby-builtin-iter-loop-in-site-sd | times 14.0 → 7.0 cycles / 周、optcarrot は差なし | 694841b88 |
| ready/koruby-cext-alloc-cache | railsbench interp 命令 −2.06% / −1.95%、cycles −1.26% | bee4753f |
| ready/koruby-cext-handle-gc-request | graphql-native の +21% を戻す | 3918f159・fd3a87b5 |
| ready/koruby-copy-gen-young-64mb | gcbench 命令 −4.8% など | 形を変えて入った（若い領域を 8 MB から伸ばす、8a1a981f4） |
| ready/koruby-dc-rets | 結んだ call の戻り先を 4 つ | KORB_DC_RETS |
| ready/koruby-fiber-stack-pool・koruby-fiber-stack-pool-gc-every | 生成 + resume 3.2〜3.4 s → 0.156 s、h.each.next 5.9 → 0.9 s | stack_pool |
| ready/koruby-gc-threshold-min-4mib | 常駐 2 × 16 MiB → 2 × 4 MiB、最悪 cycles +1.6% | 要確認 |
| ready/koruby-gvar-reassign-index | 400 万回 3.52 → 0.20 s | adb19fdc |
| ready/koruby-mro-reader-borrow-cache | 8KB の祖先バッファの費用を消す | KORB_MRO_PEEK |
| ready/koruby-rotate-half-swap | rotate!(n / 2) の半分ずつの入れ替え | 28b324ef8 |
| ready/koruby-sd-no-crossjumping | 性能は中立（誤動作の直し） | e6c803e1 |
| ready/koruby-selfsend-miss-entry | 受けなしの send(:name) を入口へ | 89c575776 |
| ready/koruby-site-miss-paths-shared | railsbench 累計約 −8%（sdi15 → sdi28） | korb_ivar_get_alt など |
| ready/koruby-splat-blockarg-view | super(*args, &block) 1,965 → 1,774 命令 | e61d79ea |
| ready/koruby-startup | `-e 'p 1'` 528M → 260M 命令 | perf.md の 2026-11-21 の節 |
| ready/koruby-super-sd-entry | super の地点のキャッシュに入口 | korb_super_sd_ok（台帳の commit は master に無い） |
| ready/koruby-sym-affix-noalloc | end_with? 687 → 475 命令 | 532a66c9 |
| ready/koruby-thread-fctx-switch | Thread.pass 100 万回 1.830 → 1.183 秒 | korb_fctx_switch |
| measuring/astro-copy-and-patch | optcarrot AOT 172 → 206 fps | pool と patch の SD（docs、26efba7a2） |
| measuring/koruby-allocate-sdi | 237 → 152 命令 / 回 | ALLOCSDI |
| measuring/koruby-aref-str-lit・interp-piece-inplace・interp-usascii-part-inplace・chilled-warn-lazy-loc | etanni 2,936M → 1,819M、6,044M → 3,209M、splay の命令の約 5% | AREFSTR・INTERPCPY・INTERPUS・UNCHILLQ（41412a98） |
| measuring/koruby-ary-copy-nofill・ary-share-slice | hexapdf の memset 2.6% のうち 1.8%、hexapdf −27.3% 命令 | ARYNOFILL・ARYSHARE |
| measuring/koruby-blk-entry-yield-inline・kw-dense-entry・eq-default-per-class・send-sym-ic-early | railsbench −0.75%、Redmine −0.18% | fab3afee・1e106c26・7eb74a76 |
| measuring/koruby-blk-site-cold-split | blk 124.6 → 115.5 | BLKSITE |
| measuring/koruby-blop-epoll-uring-engine | idle 1000 本で poll 2.35 → 0.20 秒、既定は poll | c556436f3 |
| measuring/koruby-cext-handle-map-top-bits・cext-send-resolved | graphql-native −6.6%、liquid-c −3.8% | KCXHASH・KCXSEND |
| measuring/koruby-cgi-escape-one-call・date-strftime-c-core | iso8601 97,941 命令 / 回を C に | CGIESC1・DATESTRF |
| measuring/koruby-cmp-fix-flo-direct・cmp-fixnum-fast・range-include-sdi | lee 3,908M → 3,574M → 2,517M | CMPFIX・CMPFIXFLO・RANGEINC |
| measuring/koruby-compile-time | fib の焼き 43 秒を短く（preload を空のプログラムの範囲に） | 要確認 |
| measuring/koruby-const-cell-cache | node_const の当たり 11 → 8 命令 | CONSTCELL |
| measuring/koruby-dm-entry-frame-reuse・dm-entry-sd・dm-send-entry・dm-bare-call-simple | send_bmethod 808.0M → 502.0M | DMFRAME・node_dm_entry・korb_send_entry_direct・korb_invoke_dm_simple |
| measuring/koruby-entry-return-inline-again | fib 1 呼び出し 93 → 67 命令 | RETINL |
| measuring/koruby-eq-immediate-false | 左辺が即値の == を同一性で | EQIMM |
| measuring/koruby-finalizer-copy-skip | dup / clone で __copy_finalizers__ を送らない | ce4a7ff3 |
| measuring/koruby-float-leaf-generic | matmul 2,985M → 2,521M | FLOLEAF |
| measuring/koruby-float-to-s-fast-shortest・float-to-s-fallback-from-15 | 最短桁を printf + strtod の繰り返しなしで（17 桁の値は 1 回 約 4.3 万命令だった） | 22a686a1（fallback-from-15 の印は要確認） |
| measuring/koruby-force-encoding-encoding-first・force-encoding-encoding-obj | ruby-json −2.1% | FENCOBJ |
| measuring/koruby-gsub-bang-block-nohit・regexp-floor-per-call・regexp-n-binary-no-source-walk | ruby-json −2.1%・−2.0%・−4.4% | GSUBNOHIT・REFLOOR・RENBIN |
| measuring/koruby-hash-find-inline-immediate | 即値キーの線形探索を node.h で | korb_hash_find_inl |
| measuring/koruby-hash-hints-survive-compaction・hash-shift-off | 4 万を shift で空に 15.7 s → 0.004 s | b767383b・bf41897d |
| measuring/koruby-hexapdf-slow-paths | hexapdf 45.4G → 29.8G | ARYSUBSEQ・STRSHLB |
| measuring/koruby-ic-same-method-poly・ptab-poly-sites | 多相の地点で詰め直さない | cflip・ptab |
| measuring/koruby-invoke-blk-simple・super-new-short-invoke | 軽い起動経路 | 74a4e781・870f54f9 |
| measuring/koruby-ivar-prealloc-new・ivar-set-imm-no-wb・ivset-hit-or-transition・obj-ivar-embed-self | 生成 + 即値 8 個 579 → 480 命令、外れの 12.2% | 3195a825・IVIMM・KORB_IVC_NO_TR・KORB_OBJ_IV_OFF |
| measuring/koruby-json-object-index-8 | etanni −7.7%（sp3） | JSONIDX8 |
| measuring/koruby-kw-defaults-entry・kw-dense-call・kw-method-no-kw-passed・kw-out-of-order-shape-cache・kw1-cfunc-twin・send-kw-receiver | 370 → 63 命令、graphql −5.2% | 台帳に「master のコードに入っている」の追記、KWPERM・KWTWIN |
| measuring/koruby-lambda-call-inline | 引数の数が合う lambda を軽く | korb_proc_call_inl |
| measuring/koruby-libc-name-lookups | libc の str* / printf 1.6〜1.8% | korb_enc_index_known |
| measuring/koruby-loop-guard-sched-busy | 全ループで −3 命令 / 周 | sched_busy |
| measuring/koruby-mix-bench-and-site-branches・runtime-blunders-acct53 | railsbench cycles −4.6%・−3.9% | 4095eb06 ほか |
| measuring/koruby-new-entry-opt-new・new-kind-once・new-kind3・new-path-short | new1 456 → 308、snew 1,490 → 356 | node_new_entry・NEWKIND・korb_class_new_kind |
| measuring/koruby-op-all-vm-ic・op-eq-entry-ic | a<b 747 → 215、eqp 532 → 279 | OPALL・OPEQIC |
| measuring/koruby-pg-arith-aref-hints・sd-site-type-hints・ty-observe-bake-only | PG ヒントで nbody −46.6% など | KORB_TYHINT・e193bf1a |
| measuring/koruby-pgcold-skip-unrun・sd-cold-cut | 焼き CPU −57〜−60%、cold-cut で railsbench cycles −1.9〜−4% | 形を変えて入った（@count_profile の cold） |
| measuring/koruby-pinned-class-space | Redmine copy −2.1% | korb_quar_release |
| measuring/koruby-refined-site-by-name・refined-site-no-refinement-cache・refinement-site-caches・refno-plain-swap・refno-short-path | hexapdf −8.2%・−14.1%・−2.7%・−3.0% | REFSITE・REFIC・RSWAP・REFSHORT |
| measuring/koruby-rest-entries | (...) 937 → 464 命令 | node_rest_pack |
| measuring/koruby-rt-cache-2way | respond_to が 391M に揃う | f7b4cb7ae |
| measuring/koruby-sd-entry-direct-call | railsbench 時間 −2.0% | korb_entry_call（既定で動いている、上の code store の表） |
| measuring/koruby-sdi-class-mask・sdi-is-a-superclass・sdi-respond-to-cache | SDI の受け手判定 | 6caa6592・a46a33b7・0e23761f |
| measuring/koruby-self-recv-private-hit | tinygql −3.0% | SELFPRIV |
| measuring/koruby-send-blk-inline-cache・send-blk-no-noinline・send-sym-site-cache・singleton-def-no-global-flush | ブロック付き send の IC など | c66870bb・cbb3f74c・9dc7d515・0956b9a5 |
| measuring/koruby-site-kind-respecialize | attr_reader などの地点を専用の種類に | korb_sitehint_t（PGO の sh） |
| measuring/koruby-splat-call-ic | binarytrees 19.50G → 13.72G | SPLATIC |
| measuring/koruby-split-big-bodies | protoboeuf 82 → 49 ms | SPLIT |
| measuring/koruby-str-alloc-nofill・str-shl-byte-no-prologue・str-shl-inplace | 命令 −1.5%、sconc 423 → 188 | aro_gc_alloc_byte・STRSHLB・STRSHL2 |
| measuring/koruby-strscan-c-entry・strscan-c-lean・strscan-matched-size-pos-c・strscan-scan-c・strscan-string-pattern-c | ruby-json 5,037M → 2,641M など | SSCF・SSSHAPE・SSMSZ・SSCAN・SSSTR |
| measuring/koruby-super-sd-hit-fallthrough | 外れの 12.5% | korb_super_sd_ok |
| measuring/koruby-tzset-once | sequel kernel の命令 −40% | 6376d834 |
| measuring/koruby-gc-threshold-factor | railsbench interp 命令 −1.7%、maxrss +19% | 要確認 |
| measuring/koruby-blk-ic-opt-blk・blkfwd-nil-cache・splat-blkproc-nil-cache | 11/11 の汎用の道の直し | 要確認（korb_opt_blk_call_p はある） |
| measuring/koruby-caseeq-memo-klassword・cfunc-klass-tag・cfunc-klass-word | Thread.current 200 → 172 → 167 命令 | 要確認 |
| measuring/koruby-copyhook-strpad・streq-no-tostr-probe | initialize_copy の探索・to_str の探り | 要確認 |
| measuring/koruby-fib-call-path・new-init-entry・super-fastpath-wide・ivar-hint-max | 11/10〜11 の呼び出しの直し | 要確認 |
| idea/koruby-pg-arm-expect-from-counts | P の腕の回数で熱い腕を素通りに（0.4〜0.65%） | m8 として master にある（README §62 の今の PGO は m7+m8 入り） |

### 計測で分かったこと

工夫ではないが、設計を決めた観測。

| 観測 | 何が分かったか | 数字 | 出典 |
|---|---|---|---|
| 分岐予測の外れ 1 回の費用（micro） | 外れ 1 回で frontend が一律約 20 cycles 止まる、という係数は再現しなかった。いつも飛ぶ分岐だけが BTB の大きさを越えて外れる | 外れ 1 回 15.1〜25.1 cycles（飛び先が L2 まで）、L2 の外なら 51.5〜55.6。いつも飛ぶ分岐は 7,168 個で 3.5%、8,192 個で 19%、16,384 個で 94% 外れ、飛ばない分岐は 32,768 個でも外れない（sp4） | catalog fable-fe-lat-mispredict-model、README §60 |
| m7 + m8 の効きを同じ binary で分ける | 約 16 ms の差のうち、m8 の向きだけで約 9 ms 出る。向きは効いているので、向きを広げる案は保留にしない。残り約 7 ms が m7 か binary の配置かは分けていない | 769.7〜779.3 → 760.2〜769.1 ms（railsbench PGO、8 round） | catalog pg-m7m8-same-binary-ablation、README §47 |
| 焼かれていない本体に入る回数 | PGO の走行でも解釈器の本体に 1 反復 428,170 回入る。最大の理由は binding の eval（230,627 回・73 本体）で、eval の本体を結ぶ手に進んだ | new / send の中継 136,601、@noinline の内側 50,584、define_method の写し 10,357、予算・焼きの失敗 0（手元、回数で cycles ではない） | catalog pg-unbaked-entry-count、README §48 |
| frame の出入りの費用 | railsbench 1 反復で frame を積んで降ろす費用は命令の約 9%。そのうち frame の中身（欄の書き込み・検査・nil 埋め）は 1 回 11 命令で、残り 32 命令が call / ret・戻り値・callee-saved。frame を軽くする案はそれぞれ 0.2〜0.5% にとどまる | 4,561 M 命令に対し 395〜430 M（2026-12-20） | ideas/measuring/koruby-sd-entry-direct-call.md の追記、README §5 |
| 命令数は時間の代理にならない | 1 晩で 3 回、命令の増減と時間の増減の符号が逆になった。simple entry でも send は命令 −19.7% で時間 −0.4% | optcarrot cold-tail の夜（2026-09-09）、simple entry（2026-09-09） | ideas/shipped/koruby-call-return-cold-tail.md、ideas/shipped/koruby-simple-entry.md |
| メソッドキャッシュの miss を全部消しても | railsbench の mcache の miss を全部なくしても命令の 1.5% 程度で、YJIT との差（2.9 倍）は埋まらない | miss 1 回約 800 命令、1 反復 32.6 万回（interp、2026-10-03） | ideas/shipped/koruby-pin-classes-keep-caches-across-gc.md |
| 確保の回数と時間 | 小さいオブジェクトの別確保を 39% 減らしても railsbench の時間は 1% 程度しか動かない | 確保 3,658 → 2,249 回 / リクエスト、1280 → 1261 ms（2026-10-05） | ideas/shipped/koruby-object-embedding.md |
| call 命令の書き換えを切ったときの内訳 | 書き換えの有無で命令数はほぼ同じで、時間の差は間接分岐の外れ・op cache の外れ・fe_lat と一緒に動く（どれが何 cycles かは分けていない）。railsbench で直接 call になっているのは 1 反復 AOT 5.13 M 回・PGO 4.35 M 回 | off − on の間接分岐 = 直接 call になっていた呼び出しの数（fib で 7.049 M / 反復、計算と一致） | README §57.7 |

## 採用しなかったもの

試して、または数えて、採らなかった工夫の一覧。元は `~/ruby/src/ideas/rejected/` の koruby・astro・astrogre で始まる 127 件と、PGO の一覧（`~/ruby/src/trials/2026-12-22-koruby-pgo-catalog/catalog.json`）の rejected の 23 件（ideas と重なるものは 1 件にまとめ、一覧にしか無い 2 件を足した）。
却下の理由は 7 つの型に分けられ、多い順に「試作して測ったが揺れの中か、少し悪くなった」37 件、「数えたら上限が小さかった」28 件、「ある道が速くなり、別の道が遅くなった」20 件、「命令は減ったが時間は減らない（増えた）」15 件、「置くコードは減ったが、実行するコードは減らなかった」13 件、「前提が測り違いだった」9 件、「正しさ・規約・方針で採らない」4 件で、ほかに却下の後で形を変えて採ったものが 3 件ある。
「命令は減ったが」と「置くコードは減ったが」の 2 つは合わせて 28 件あり、koruby で何度も出た形である。記録の読みでは、railsbench は命令の取り込みの待ちが支配していて（命令供給の停止が 51.7〜52.1%、trials/2026-11-18-koruby-pgo-threshold）、待ちは焼いたコードの総量でなく実行する行の数で決まる。本文を SD に足す手は行を増やして負け、コードを減らす手は実行する行を減らせなかった（SD を -Os で 29% 小さくしても railsbench は +0.8% で、実行した SD は 1,435 → 1,512 KB と増えた。trials/2026-10-04-koruby-railsbench-blunder-hunt）。
数字は記録の値をそのまま写し、機械（sp4・sp1・手元）と時間か命令数かを添えた。日付はその計測の日である。
各件の「見直す条件」は ideas の「覆る条件」を写したもので、同じ案をもう一度試す前に読む欄である。

### 理由の型ごとの索引

| 型 | 件数 | 件 |
|---|---|---|
| T4 試作して測ったが効かない（揺れの中・少し悪化） | 37 | alloc-prefetch, ary-nolend-after-write, ast-node-arena, bare-cfunc-tag-hit, blockpass-site-cache, body-entry-callee-prefetch, callee-code-prefetch, cext-name-literal-cache, cfunc-hit-by-klass-word, div-float-out-of-line, enc-name-strcaseeq, hash-dup-copy-index, hash-index-threshold-8, ic-version-tag, ivar-alt-shape-index-cached, ivget-miss-cached-walk, mcache-survive-gc, miss-reenter-cached-hit, node-bump-arena, op-eq-deopt-ic, pg-arm-expect-with-ftracer, pg-cfunc-entry, pgo-poly-site-general, polymorphic-inline-cache, ptab-pcount-refill, rotate-word-loops, sd-hit-branchless-klass, sd-template-level-profile, sdi-aset3-inline, send-alt-fold-cfunc, shared-call-cache, slot-elide, staged-child-imm-value, uring-read-write-op, vm-mcache-tlb, young-fit-l2, astrogre-ctx-variable-alloca |
| T3 数えたら上限が小さい（多くは試作せず） | 28 | block-frame-open-call, c-to-ruby-protocol-call, call-shape-entries, cext-default-internal-cache, cframe-skip-pure-cfunc, const-read-cheaper, dup-fast-entry, entry-ret-check-fold, exception-paths-railsbench, frame-header-descriptor, framehdr-skip-zero, gc-pretenure-railsbench, html-escape-railsbench, hw-check-leaf-skip, libc-callers-railsbench, libcrypto-yjit-parity, lower-slots-high-water-at-gc, pack-format-bake, pg-arm-while-case-split, pg-call-site-miss-reason, pg-case-when-hot-first, pg-hash-literal-key-hash, pg-preload-bodies-app-p, regex-fixed-cost-railsbench, self-type-static-hoist, trace-line-pure-fold, trivial-method-site-inline, call-pair-simple-args（一覧だけ） |
| T5 ある道が速く、別の道が遅くなった | 20 | astrogre-mfold-plain-split, astrogre-mfold-whole-literal-first, astrogre-search-g-ascii-step, attr-site-read, bake-fnptr-calls, class-display-subtype, ic-default-dispatch, invoker-table, matchdata-eager-snapshot, mro-buf-plain-malloc, mro-copy-right-sized, new-hit-direct-alloc, op-all-persite-ic, pack-unpack1-kw-ruby-body, proc-binding-nocapture, refill-hit-dispatch, sd-no-tree-sra, super-fastpath-cfunc, trace-line-nop-patch, yield-link-cold-carry |
| T1 命令は減ったが時間は減らない・増えた | 15 | aot-method-inline, blkinl-large-block-in-site-sd, c-send-name-class-cache, dispatcher-no-callee-saved, holemiss-ref-node, ic-as-code-stub, lvar-op-assign-fusion, op-user-method-site-cache, pg-hash-site-key-kind, pg-site-body-expansion, pg-site-receiver-epoch, return-tail-build, runtime-detour-trim, sd-builtin-cfunc-call, shape-field-kind |
| T2 置くコードは減ったが、実行するコードは減らない | 13 | astro-ld-cold-region, ld-hot-pack, pg-skip-unrun-bake, pgo-bake-threshold-sweep, profile-k-finite-railsbench, sd-cflags-size, sd-pgo-stricter-cold-cut, sd-smaller-code, sd-unlikely-cold-split, sd-warm-entries-os, send-fallback-slim-cold, weave-hot-entries-only, pgcold-min-railsbench（一覧だけ） |
| T7 前提が測り違いだった | 9 | boot-major-gc, class-attr-double-read, compiled-method-container-call, ctx-cold-lines, inflections-case-transform, kompat-ext-code-fetch, method-outlier-hunt, path-divergence, rack-headers-lookup |
| T6 正しさ・規約・方針で採らない | 4 | astro-sd-arena-thp, drop-block-preempt, entry-nil-fill-skip, host-pgo（gcc の PGO） |
| 後で形を変えて採った | 3 | binding-eval-bodies-aot, array-shift-items-offset, selfsend-sd-direct |

名前は ideas のファイル名から `koruby-` を落としたもの（`astro-`・`astrogre-` は残した）。

### 呼び出し・引数

#### 学習で単相と分かった地点に、呼び先の本体を展開して焼く
一度走らせて、IC が単純な入口 1 つを指す send / call の地点を、呼び先の本体を子に持つ呼び出しノードに差し替えてから焼く。間接呼び出しと呼び先のプロローグ・エピローグが消える。11 月と 12 月に 3 回作り直した（11/07 の C3、11/08〜09 のフレームの要らない本体だけの pure、12/16 の `@pg_variant` の上の PGRB）。どれも命令は減ったが、本体の複製で命令キャッシュの外れが増えた。

- 効果: 最小ベンチで 1 回 76 → 67 命令（手元）。C3: optcarrot 命令 −4.1%・cycles +3.5〜4%（手元、命令キャッシュ外れ 3〜6 倍）、sp4 で optcarrot cycles 3.49〜3.58 → 3.58〜3.67 G、railsbench 931 / 935 / 940 → 950 / 947 / 941 ms（+1.1%、4,891 地点）。pure は sp4 optcarrot −1.6% と出たが測り直しで +0.2% になり撤回。PGRB（12/16）: 1 回 9.00〜9.07 → 6.90〜7.01 cycles（micro）、optcarrot 1800 フレーム cycles 20.49 → 20.71 G（上限 10）、icache 外れ 0.135 → 0.217 / 0.377、railsbench は載った地点が 22 で変化なし（sp4）。
- 採らなかった理由: 実行される本体の複製が増え、熱い呼び元の実行 line が 96 → 178 → 263 と増えた。12/17 に「呼び元が 1 地点のメソッドだけなら複製が起きない」として再開を問うたが、その形は 11/07 の optcarrot（122 地点）で cycles +1〜2% と出ていたので撤回した。railsbench の P で Ruby の呼び先が記録された地点は 11,249 のうち 96 しかない。上限は入口の待ち 62 M cycles = 1.6%（12/16 pgo-attrib）。
- 見直す条件: 地点を絞る形（回数の多い地点だけ・熱い呼び元の中だけ・同じ呼び先の複製数に上限）で、sp4 の optcarrot の cycles が複数のバイナリ配置で同じ向きに減る。または railsbench で載る地点が大きく増え（今は 22）、cycles か分岐予測ミスが減る。
- 型: T1
- 出典: ideas rejected/koruby-pg-site-body-expansion.md、catalog の site-body-expansion、trials/2026-11-07-koruby-pgo §3・§6・§11.12〜11.17、trials/2026-12-15-koruby-pgo-cfunc-inline §10〜11、trials/2026-12-16-koruby-pgo-attrib §3・§6、tag f7-cfunc-inl-proto-1216

#### 呼び方と呼び先の形を組にした invoker 表（CRuby の cc->call_ の形）
呼ぶ側の argc と呼び先の params_cnt / locals_cnt の組ごとに前もって特殊化した関数（invoker）を 40 個作り、IC に関数ポインタで持たせた。CRuby の `vm_call_iseq_setup_normal_0start_<P>params_<L>locals` と同じ設計である。特殊化そのものは効いた（arity が即値の比較、オフセットが定数）。

- 効果: AOT で時間 ackermann +16.2%・fib +15.0%・method_call +23.9%・tak +15.9%（sp4、2 ラウンド一致、2026-09-09）。呼び出し 1 回 +18 命令。interp は −2.0%〜+7.8% でベンチによる（ackermann は符号が入れ替わった）。optcarrot AOT だけ −1.7%。
- 採らなかった理由: ASTro では呼び出しはすでに SD の中に `always_inline` で展開されている。関数に切り出すと SD のプロローグと invoker のプロローグの 2 段になり、特殊化の得を埋め込みを失う損が上回った。CRuby ではどのみち間接呼び出しなので表はただだが、ASTro では交換になる。12/20 に見直しても理由は今も当たる。
- 見直す条件: (0) callee 側に入口を置く形（間接呼び出しを増やさない）は別物で、まずそれを測る。(1) メソッドのインライン化が入り、invoker が畳めなかった地点の受け皿になったとき。(2) コードの大きさが律速のアプリが増えたとき（optcarrot AOT は −1.7%）。(3) cfunc / attr_r まで広げる裏取りが別に出たとき。
- 型: T5
- 出典: ideas rejected/koruby-invoker-table.md、trials/2026-09-09-invoker、trials/2026-12-20-koruby-railsbench-pgo §8.5

#### IC の dispatch に既定のハンドラを入れて NULL の検査を消す
当たりの判定 `serial && klass && dispatch` の 3 つ目を、常に有効なハンドラ（CRuby の `cc->call_` と同じ発想）にして消す案。ASTro は method entry を EP セルで呼び先に渡すので、既定のハンドラにするとその store が IC の有効な呼び出し全部に乗る。

- 効果: store だけを判定の前に出す 2 行の probe で、ivar +4.6%・ackermann +2.5%（sp4、2 ラウンド一致、2026-09-10）。命令は +0.0〜0.9% しか増えないのに時間が増えた。
- 採らなかった理由: frame を組まない cfunc / attr の呼び出し（DOOM の 95%）に無駄な load + store が毎回乗る。12/20 の見直しでも、当たりの道は `ic->ekey == klass` の 1 比較になっていて、関数ポインタで呼び方を選ぶ形は埋め込みを失う交換のまま。
- 見直す条件: m の受け渡しを EP セルでなく別の手段（ノードに焼く。ただし alias が本体を共有するので `__method__` / `super` の問題を先に解く）に変えたとき。
- 型: T5
- 出典: ideas rejected/koruby-ic-default-dispatch.md、trials/2026-09-09-simple-entry/logs/03-ab-var.log

#### dispatcher を callee-saved レジスタを持たない呼び出し規約にする
gcc の `no_callee_saved_registers` を dispatcher の型に付け、葉の SD の push / pop を消す。命令は減ったが、内側の経路が呼び出しの後に c / slots をスタックから読み直し、その待ちで遅くなった。

- 効果: fib の命令 81 → 76.5。sp4 fib AOT 1 呼び出し 12.04 → 13.07（5 巡の中央値、YJIT 11.27）、interp +4.8%（2026-11-10）。
- 採らなかった理由: callee-saved のときは callee の pop が ret の前に済んでいるが、規約を外すと ret の直後に L1 の読みの待ちが乗る。gcc 14 / 15.2 はこの属性と -fomit-frame-pointer の組で rbp を壊す（-ffixed-rbp で避けた）。12/20 の見直しでも、上限 push / pop ほか 19.2 命令 / 呼び出し（2.3%）は cycles の悪化の前例のまま。
- 見直す条件: 呼び出しをまたいで生きる値（c、slots）を callee が守る形（YJIT の予約レジスタのように一部だけ callee-saved）を gcc で書けるようになる。または読み直しが待ちにならない CPU で命令の差（−1.5 / 呼び出し）が cycles に出る。
- 型: T1
- 出典: ideas rejected/koruby-dispatcher-no-callee-saved.md、trials/2026-11-07-koruby-pgo §16、trials/2026-12-20-koruby-railsbench-pgo §8.5

#### メソッド本体の末尾の return を組み立ての段階で消す
最後の文の `return v` を `v` に、`if c; ...; return a; end; 残り` を `if c then ...; a else 残り end` として最初から作る。RETURN の状態が出ないので入口の C 関数を呼ばない。

- 効果: fib（明示の return）93 → 66 命令 / 呼び出し。命令は optcarrot −0.4%・hexapdf ±0.05% なのに、sp4 で optcarrot +2.8〜3.4%・hexapdf +1〜1.8%（2026-11-16）。
- 採らなかった理由: 命令は減っても時間が増えた。RETTAIL を抜いた版は +0.6% / +0.6%。原因は配置・分岐の並びと見ているが切り分けていない。
- 見直す条件: 変換した形の SD の配置・分岐の並びを揃えて cycles が増えない形が見つかる。return を消した形で CRuby と違う結果になる例（TracePoint・Binding・backtrace の行）や :line の数え方の違いが出たら、そもそも採れない。
- 型: T1
- 出典: ideas rejected/koruby-return-tail-build.md、trials/2026-11-14-koruby-vs-zjit §21

#### node_send の SD が組み込みの受け手の C メソッドをその場で呼ぶ
IC に「公開・arity 一致・ブロック無しの C 関数」の印を持たせ、SD の中で受け手のクラスが合えば cframe を張って直接呼ぶ。send_cached → send_cached_full の 2 段を省く。

- 効果: railsbench interp の命令 −2.2% だが、cycles は interp +1〜2%、sp4 AOT railsbench 1533 / 1521 → 1583 / 1585 ms（+3〜4%、2026-10-04）。
- 採らなかった理由: node_send の SD が太り、命令の減りより取り込みの損が大きかった。
- 見直す条件: node_send の SD を太らせずに済む形（別ノードに分ける、SDI のように名前ごとの SD にする等）で命令の減りだけを取れたとき。または cycles 増の原因が SD の配置と分かり、それを外せたとき。
- 型: T1
- 出典: ideas rejected/koruby-sd-builtin-cfunc-call.md、trials/2026-09-29-rubybench「70」、trials/2026-10-03-koruby-gc-cache-flush

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| aot-method-inline | AOT で単相・単純な本体（≤ 10〜40 ノード、深さ 1）を呼び出し側の SD に取り込む（上限を見るインチキ版） | 約 620 回 / req を取り込み railsbench 命令 −0.9%、cycles は ±1% の中（code store の機械語 +24.5%、2026-10-13）。呼び元 1 か所だけの複製なし版も cycles +0.17%・命令 −0.6% | T1 | 取り込みで呼び出し側の最適化（定数畳み込み・型ガードの共有）まで効いて命令が数 % 減るとき。境界を消すだけの形では覆らない | rejected/koruby-aot-method-inline.md、trials/2026-10-13-koruby-inline-proto |
| trivial-method-site-inline | nil・self・定数・引数を返すだけのメソッドを地点で呼ばずに済ませる（ZJIT は +10 命令、koruby は +35） | CRuby の TracePoint で数えた割合: optcarrot 2.1%、lee・rubykon 0.0%、protoboeuf 0.1%、tinygql 5.4%、hexapdf 8.3%。hexapdf でも 1 反復の 0.16%（2026-11-16） | T3 | railsbench・lobsters で自明な本体の呼び出しが 1 割を超えると数えられたとき | rejected/koruby-trivial-method-site-inline.md、trials/2026-11-14-koruby-vs-zjit §19.1 |
| pg-site-receiver-epoch | 展開した地点の受け手の検査を「前回と同じ受け手で世代も同じ」の比較にする | ucm 11 → 9 命令。sp4 optcarrot フレームあたり 15.631 → 16.003 M cycles（XG なしの −2.96% に対し −0.65%、L1i 外れ 8.6 k → 14.0 k、2026-11-09） | T1 | 同じ受け手への呼び出しが多い熱いループが実ワークロードで見つかり cycles が負に出る。または検証の store と分岐をコード量を増やさず書ける | rejected/koruby-pg-site-receiver-epoch.md、trials/2026-11-07-koruby-pgo §11.14 |
| entry-ret-check-fold | simple_entry の出口の「戻り値の状態と EP」の検査を減らす | 状態の検査は 2 命令 × 5.44 M = 0.24%。12/12 の 28.7 M cycles は検査でなく戻りを待つ依存で、消しても待ちは次の命令に移る（2026-12-20、数えただけ） | T3 | 状態を戻り値の外（条件フラグ・別の戻り番地）で運ぶ呼び出し規約が gcc で書けるようになったとき | rejected/koruby-entry-ret-check-fold.md、trials/2026-12-20-koruby-railsbench-pgo §5 |
| call-shape-entries | 省略可能引数・ブロック付き・super にも simple_entry のような形ごとの入口を作る | micro の単価 × 回数で railsbench の cycles の上限 3.1%、取れるのは 1〜1.5%（手元、2026-10-10） | T3 | 省略可能引数・kw 既定値・super・block pass の呼び出しが 1 リクエストに数千回あるワークロード（railsbench は約 2,600 回 / req）。または yield 1 回 44 cycles × 回数が 3% を超える | rejected/koruby-call-shape-entries.md、trials/2026-10-04-koruby-railsbench-blunder-hunt acct52 |
| call-pair-simple-args | 単相で simple な呼び出しの「引数と受け方の組」を焼く（設計だけ） | 地点はすでに片側ずつ畳み終わっていて、呼び先の同一性まで焼いても 1 回 2〜3 命令。上限 optcarrot 2.0%・railsbench 0.24%（見積もり、2026-12-12） | T3 | 記録なし（一覧の verdict は「小さい本体の展開の土台」） | catalog の call-pair-simple-args、trials/2026-12-12-koruby-pgo-call-pair |
| bare-cfunc-tag-hit | 受け手なしの C メソッド呼び出しを korb_call_site_miss の先頭の判定から korb_send_cfunc_hit へ | 判定は当たったが bemp 141 → 156 命令と増えた（手元 AOT、2026-11-12） | T4 | korb_send_cfunc_hit の push / pop（6 対）が減って korb_cfunc_call より安くなったとき。node_call にも SDI の展開を足すならそちらが本命 | rejected/koruby-bare-cfunc-tag-hit.md、trials/2026-11-07-koruby-pgo §20.47 |
| c-send-name-class-cache | C から送るユーザメソッドの呼び出しに (名前, クラス) で引くキャッシュ | micro は ueq 409 → 162、pm 2571 → 1310。Redmine は命令 2379.2 → 2362.9 M（−0.7%）、時間 7 巡は差なし（手元、2026-11-04） | T1 | 枠の衝突で Redmine の熱い (名前, クラス) が載らない、flush のたびの埋め直しが効きを消す、という前提が変わるとき | rejected/koruby-c-send-name-class-cache.md、trials/2026-11-04-redmine-cache-flush |
| c-to-ruby-protocol-call | C から利用者の #hash / #eql? / #respond_to_missing? を呼ぶ所に IC を足す | Ruby 定義と分かる約 65k 回 / 反復の上限は 5 M 命令 = 0.11%（数えただけ、2026-12-20） | T3 | C → Ruby の呼び出し 1 回の差が 500 命令を超えて測れ、かつ呼ばれる先が Ruby 定義の呼び出しが 200k を超える | rejected/koruby-c-to-ruby-protocol-call.md、trials/2026-12-20-koruby-railsbench-pgo §3 |
| cframe-skip-pure-cfunc | Ruby を呼び戻さない C メソッドで cframe の書き込みを省く | 上限 13〜24 M 命令 = 0.3〜0.5%、cycles 0.15%。表の外れで backtrace が欠ける（2026-12-20、数えただけ） | T3 | 表を作らず「呼び戻すときに初めて frame を作る」形で、呼び戻し側の費用が frame を積む費用以下、かつ cycles で 0.5% 以上の見込み | rejected/koruby-cframe-skip-pure-cfunc.md、trials/2026-12-20-koruby-railsbench-pgo §5 |
| cfunc-hit-by-klass-word | 組み込み C メソッドの当たり判定を型札から klass 語の一致に | Redmine 2 回とも +1.4〜2.3%、小さなベンチは差なし（sp4、2026-11-02）。原因は未調査 | T4 | Redmine の遅れが配置など別要因と分かり、揃えても遅くないと出たとき。Bignum / ヒープ Float の受け手が多い処理で効きが見えたとき | rejected/koruby-cfunc-hit-by-klass-word.md、trials/2026-10-31-method-cache-invalidation |
| miss-reenter-cached-hit | 外れで埋め直した後、当たりの道に入り直す | AOT micro で命令が変わらない（`x.class` 1110 → 1111 など、手元、2026-11-04）。重いのは探索の部分だった | T4 | interp の地点、または SD を経ない C からの send で外れが多いワークロード | rejected/koruby-miss-reenter-cached-hit.md、trials/2026-11-04-redmine-cache-flush |
| refill-hit-dispatch | 外れ側で詰め直した直後を当たりの呼び方で呼ぶ | 2 クラス交互の micro: AOT 507.5 → 475.5、--plain 867.5 → 879.5 命令（増えた、手元、2026-11-11） | T5 | 外れ側の探索と詰め直しが安くなり、呼び方の差が外れ 1 回の大半を占めるとき | rejected/koruby-refill-hit-dispatch.md、trials/2026-11-07-koruby-pgo §20.15 |
| op-eq-deopt-ic | 利用者定義の #== を呼ぶ node_eq をノードの IC 経由に | AOT で 1 回 +5 命令（手元、2026-10-05）。同じ手を node_caseeq（利用者 #===）に入れると −11 命令で、そちらは採った | T4 | deopt_send_ic が単純な ISEQ を窓の移し替え無しで渡せるようになったとき | rejected/koruby-op-eq-deopt-ic.md、trials/2026-10-04-koruby-railsbench-blunder-hunt |
| op-user-method-site-cache | `o << x` の受け手が Array・String 以外のとき地点キャッシュで呼ぶ | 337 → 161 命令 / 回。Redmine 命令 −0.7%、時間 7 巡は差なし（2026-11-04） | T1 | 窓の上に積む 6 セルが別の窓と重なって壊れる、他の演算子に広げて効かない、または演算子ノードが self を持つよう作り直す場合 | rejected/koruby-op-user-method-site-cache.md、trials/2026-11-04-redmine-cache-flush |
| runtime-detour-trim | 回り道の呼び出しをランタイムの中で種類ごとに近道させる（PGO なし） | 1 回 40〜100 命令減。railsbench 命令 −0.2%、cycles 変化なし（2026-10-15） | T1 | 呼び出し箇所の機械語（316 B 対 YJIT 185 B）を縮めたあとで、ランタイムの段数が cycles の主因として残ったとき | rejected/koruby-runtime-detour-trim.md、trials/2026-10-13-koruby-railsbench-ops §11 |
| send-alt-fold-cfunc | korb_send_alt が C メソッドを自分で呼ぶ | railsbench 6 巡で +0.3%（揺れの範囲、2026-10-12） | T4 | C メソッドへの送信が支配的なベンチで効くと確かめられたとき | rejected/koruby-send-alt-fold-cfunc.md、trials/2026-10-12-koruby-call-shrink |
| super-fastpath-cfunc | super の速い道を C メソッド先と特異クラス持ちの受け手に広げる | 3 版とも C メソッド先 −34〜39 命令、普通の super +5〜16 命令（2026-10-14） | T5 | 普通の super の速い道を別関数に分けても命令が増えない形、または super → C メソッドが普通の super より大幅に多くなったとき（今 106 対 97 / 要求） | rejected/koruby-super-fastpath-cfunc.md、trials/2026-10-13-koruby-railsbench-ops §11 |
| new-hit-direct-alloc | korb_send_new_hit の中で直接確保 | new1 −78 だが gcbench の initialize(left = nil, right = nil) で +3.8%。確保の展開 3 か所目で gcc が全部呼び出しに戻す（2026-11-14） | T5 | gcc の inline 判断を always_inline で押さえて展開数を制御できたとき | rejected/koruby-new-hit-direct-alloc.md、trials/2026-11-14-koruby-vs-zjit §12 |
| pack-unpack1-kw-ruby-body | pack(buffer:) / unpack1(offset:) を Ruby の定義にしてキーワードの Hash を作らない | キーワードあり 1,394 → 620・1,665 → 650 命令（AOT）、なしが --plain で 1,140 → 1,406・814 → 1,112（+23% / +37%、2026-11-15）。C メソッドのまま位置引数の双子へ渡す形（measuring/koruby-kw1-cfunc-twin）に置き換えた | T5 | C メソッドの入口に Ruby の枠を挟む費用が今より大きく下がる | rejected/koruby-pack-unpack1-kw-ruby-body.md、trials/2026-11-14-koruby-vs-zjit/notes/pb2.md |
| pg-cfunc-entry | C メソッドにも入口ノードを作り ekey を立て、SD の 1 比較で当てる | micro −17.5 cycles / −38 命令。sp4 railsbench PGO 793.6 [787.2, 799.4] → 792.1 [785.4, 794.4] ms（12 round、幅が重なる）、optcarrot 448.4 → 447.3 fps（2026-12-17） | T4 | C メソッドの地点の外れが 1 反復 100 万回を超える（今は call 17.8 万・send 9.9 万）、または外れ 1 回の差が 17.5 cycles より大きく測れる形 | rejected/koruby-pg-cfunc-entry.md、trials/2026-12-17-koruby-pg-call-site-miss-reason §5〜§7 |
| pg-call-site-miss-reason | SD の send / call の地点が外れる理由を数え、理由ごとの道を焼く | 外れ node_send 12.4%・node_call 11.9%。理由ごとの上限は最大 node_call の C メソッド 0.35%（手元、2026-12-17） | T3 | 数えて外れの大半が多相なら終わり（元の記述）。0.5% を超える理由は無かった | rejected/koruby-pg-call-site-miss-reason.md、trials/2026-12-17-koruby-pg-call-site-miss-reason |

### ブロック・yield

#### ブロックリンクの CFRAME の道だけ inline、carry は cold 関数へ
`korb_block_flink` の速い道を「C メソッドが回すブロック（CFRAME）」だけにし、Ruby の `yield` が持ち込む carry を `noinline, cold` の関数に出す。

- 効果: block −6.94%・iterators −7.00% だが、yield 主体の micro +5.36%（命令、手元 AOT、2026-09-12）。採った版は block −6.46%・iterators −6.49%・yield −8.10%。
- 採らなかった理由: hot path の判定 1 つで 7 命令 / yield、`cold` 属性で cold 関数が -Os 相当になりさらに 7 命令 / yield 増えた。block・iterators・optcarrot は 100% 近くが CFRAME だが、hand corpus 533 本では 30% が carry。
- 見直す条件: 対象が render ループ専用（optcarrot / DOOM のように carry の道が 0.01% 未満）と分かっている場合。
- 型: T5
- 出典: ideas rejected/koruby-yield-link-cold-carry.md、trials/2026-09-12-koruby-yield-link §3

#### C の反復のブロック戻りの preempt 点を外す
`korb_block_preempt` は `vm->sched_busy` を読み、立っていれば 64 回に 1 回 `korb_loop_yield` する。単一スレッドでは 2 命令だけ残る。

- 効果: times / each / map / block の AOT で cycles −2.23〜−3.34%（sp4 2 巡、2026-09-26）。命令は −0.5%。ブロックを回さないものは ±0.3%、optcarrot ±0.5%。
- 採らなかった理由: 外すと `1_000_000_000.times { }` の中のスレッドが CPU を譲らず、concurrent-ruby の synchronization_spec がハングする（それを直すために入れた点）。正しさを優先した。
- 見直す条件: preempt を別の仕組み（タイマで立てる旗をループ側が読むなど）で代替でき、ブロック戻りの検査が要らなくなったとき。または cycles 増が配置由来と分かり、別の置き方で 0 にできたとき。
- 型: T6
- 出典: ideas rejected/koruby-drop-block-preempt.md、trials/2026-09-26-block-preempt-cost

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| block-frame-open-call | each のループ中、ブロックフレームのヘッダを 1 回だけ書く | 9/12 の見積もり +4〜5 命令 / yield。12/20 の数え直しで、railsbench は 1 回のイテレータ呼び出しあたり平均 1.3 要素で、省けるのは 0.43 M 命令 = 0.01% | T3 | 1 回のイテレータ呼び出しあたりの平均要素数が 10 を超えるワークロードで、yseq の要素ごとの 4 store が perf に見えたとき | rejected/koruby-block-frame-open-call.md、trials/2026-12-20-koruby-railsbench-pgo §5 |
| blockpass-site-cache | `recv.m(args, &blk)` を地点キャッシュ経由に | railsbench −0.12%、lobsters −0.02%（interp、2026-10-03） | T4 | AOT でブロック転送の send が上位に出る、または node_send_blkproc 由来の uncached send が多いと数えられた場合 | rejected/koruby-blockpass-site-cache.md、trials/2026-10-03-koruby-gc-cache-flush |
| blkinl-large-block-in-site-sd | 148 ノードの大きいブロックも地点の SD に展開する | optcarrot PGO 命令 128.21 → 127.04 G、cycles 26.24 → 27.03 G、fps 348.5 → 338.1（sp4、6 回、2026-12-11）。32 ノードの上限で避けた。原因は未確認 | T1 | 遅くなる原因が分かって直せる、または 32 と 148 の間で勝ち負けを測って上限を動かせる | rejected/koruby-blkinl-large-block-in-site-sd.md、trials/2026-12-10-koruby-pgo-strong/f3 |
| proc-binding-nocapture | 外側を読まないブロックの Proc にも外側の局所変数を捕まえる（Proc#binding のため） | Proc を作るたび +約 270 命令（+22%、2026-10-16）。rubyspec 1 例のための値段 | T5 | 非捕捉ブロックの Proc 生成が実アプリで稀と分かる（× 270 命令が 0.1% 未満）、または Proc#binding を後から読むアプリが実際に壊れて困る | rejected/koruby-proc-binding-nocapture.md、trials/2026-10-15-koruby-rubyspec |

### インスタンス変数・inline cache

#### 地点のキャッシュの当たりを、(klass, me, 呼び方) ごとに共有する小さな機械語にする
当たりの判定 `ic->ekey == klass(recv)` と ekey / body / fid の読み込みをやめ、klass と本体の番地を即値に焼いた stub（`cmp klass, imm; jne slow; jmp body`）を組ごとに 1 つ作る案（user の案、2026-11-24）。optcarrot の L1d で外れたロードの 68% がノードの IC だったのが動機。

- 効果: 組の数は optcarrot 3,943 地点 → 1,163 組、railsbench 29,393 地点 → 18,612 組。optcarrot の描画ループの SD（cycles の 9.4%）で node_call 37 か所の IC を即値にすると、L1d の外れ 145K → 100K / フレームだが、cycles と fps は大きさだけ揃えた対照と同じ（sp4、5 回、2026-11-25）。逆に外れを 1 つ足すと railsbench で時間 +0.4〜1.7%（外れ 1 回約 5 cycles）。
- 採らなかった理由: 外れは予測の当たる比較と直接呼び出しの陰に隠れていて、待ち時間にならなかった。「外れの数 × 待ち時間」の上限 7〜10% は外れた。railsbench は全部消しても推定 2〜3%（未確認）。
- 見直す条件: 組の数が地点数に近い（共有が効かない）、地点から stub の番地を得る load が残り同じ率で外れる、klass が moving GC で動き即値の書き直しが節約を上回る、なら効かない。railsbench で IC の行の外れを IBS で数え直し約 2,000 万 / 反復より大きいとき、ほかの律速が減って外れが表に出るようになったときは測り直す。
- 型: T1
- 出典: ideas rejected/koruby-ic-as-code-stub.md、trials/2026-11-24-ic-as-code-stub、trials/2026-11-25-ic-load-removal

#### 多相な send 地点を 4 クラスの PIC にする
railsbench で埋め直しの 92% が多相地点の取り合いだったので、IC を最大 4 項目の多相キャッシュ（round-robin）に昇格できるようにした。12 月の PGO でも、多相と分かった地点に汎用の SD を焼く形（PGPOLY）を試し、同じ結論になった。

- 効果: PIC は 1 iteration の命令 −0.19%（lobsters −0.26%、minirails ±0、手元 --plain、2026-10-03）。PGPOLY は多相 micro の cycles 159.14 → 157.97、単相は不変。外れ 1 回は多くて 10 cycles で、railsbench の外れ 59 万回 / 反復を全部消しても 0.13〜1.3%（2026-11-13）。
- 採らなかった理由: 多相の外れは railsbench の差の主因ではなかった。
- 見直す条件: 埋め直し 1 回が高い（mcache の外れや祖先探索が多い）ワークロードで多相地点が多い場合。implicit self 呼び出し側の多相が支配的と数えられた場合。PGPOLY は多相地点の数え漏れ 614 / 1,152 を埋めた上で railsbench の外れの費用を直接測ったら大きかった場合。
- 型: T4（2 件とも）
- 出典: ideas rejected/koruby-polymorphic-inline-cache.md、rejected/koruby-pgo-poly-site-general.md、catalog の pgpoly-site-general、trials/2026-10-03-koruby-gc-cache-flush、trials/2026-11-07-koruby-pgo §20.61〜20.62

#### shape に ivar の値の種類を持たせ、読んだ値の型の検査を消す
deopt の無い koruby で型の検査を消すには、すでにある検査（shape の検査）に型の情報を乗せるしかない。optcarrot の算術・比較・`[]` の operand は ivar の読みが主（1 フレーム 86 万個、すべて種類は 1 つ）なので候補にした。先に、P が 1 種類と言った検査を全部ただで消す unsafe な版で上限を測った。戻り値の型を呼び出し側へ伝える案も同じ trial で数えた。

- 効果: 上限の版で optcarrot 1800 フレーム命令 106,136.8 → 103,862.9 M（−2.14%）、cycles は round ごとの差の中央値 −1.24% [−2.44, +11.52]（sp4、2026-12-15）。戻り値の型の検査は optcarrot 0.05%・railsbench の上限 0.44%（見積もり）。
- 採らなかった理由: ただで消せても cycles は揺れ（±2%）の中。実際には書き込み側（ivar_set）に値の種類の検査が要る。
- 見直す条件: 上限の版の cycles が命令の減り（2.1%）よりはっきり大きく出る。または ivar に Integer / Float を持って算術する別のベンチ（nbody など）で、同じ上限が命令 5% を超える（未計測）。
- 型: T1
- 出典: ideas rejected/koruby-shape-field-kind.md、catalog の type-check-elision-upper、trials/2026-12-15-koruby-pgo-ideas2 §3〜§7

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| attr-site-read | attr_reader の地点で入口を呼ばずに ivar を読む（ekey に印、外れ側で判定） | ucm attrget 83 → 68 命令 / 回（YJIT 51）、railsbench 命令 +0.09〜0.10%（sp1、2 巡、2026-11-07）。send 一般の外れ側に分岐を足した分 | T5 | 地点の種類を焼くときに専用化でき、普通の send の SD に分岐を足さずに置けるとき。または attr_reader の割合が今（本体 SD 1.03%）より大きく増えたとき | rejected/koruby-attr-site-read.md、trials/2026-11-05-koruby-call-paths §8 |
| ic-version-tag | 地点キャッシュをクラスの版番号 1 つの比較で当てる | 命令は不変、Redmine はアドレス比較より 2〜4 ms 遅い、sprintfb は L1i ミスで +8%（2026-10-31） | T4 | キャッシュが GC で動く値（def_class）を持たなくなるか、クラスを動かさない領域に置いて登録表の見回りが要らなくなった場合 | rejected/koruby-ic-version-tag.md、trials/2026-10-31-method-cache-invalidation |
| ivar-alt-shape-index-cached | ivar の外れ側で shape の鎖をたどる代わりに (shape, 名前) 表を引く | railsbench --plain 6,929.5 → 6,928.9 M 命令（2026-11-11）。鎖は浅い | T4 | ivar が数十個の深い shape を多型にたどる地点が熱いアプリ | rejected/koruby-ivar-alt-shape-index-cached.md、trials/2026-11-07-koruby-pgo §20 |
| ivget-miss-cached-walk | 読み・代入の外れ側の詰め直しの walk を表の引きに | railsbench --plain 6,753.9 / 6,755.4 → 6,757.7 / 6,761.4 M 命令（2026-11-12）。外れ側の費用は walk でなくクラスの self と汎用の ivar 表の道だった | T4 | shape の鎖が長いクラスを多型の地点で読むワークロードで、外れの walk が出るとき | rejected/koruby-ivget-miss-cached-walk.md、trials/2026-11-07-koruby-pgo §20.33 |
| mcache-survive-gc | GC 後もグローバル mcache を残す（行を生き残ったクラスに付け替え） | activerecord・railsbench でばらつきの範囲（手元、2026-09-30）。miss の主因は GC でなく `#clone` の特異クラスのコピーで、そちらを直した | T4 | GC が多く同じクラス集合を長く使うワークロードで mcache_fill が上位に出たとき。node の ic も GC で外れない設計と組で | rejected/koruby-mcache-survive-gc.md、trials/2026-09-29-rubybench |
| ptab-pcount-refill | vm->ptab が答えた外れを数え、32 回ごとに地点のキャッシュを詰め直す | micro polyph 255 → 151 だが poly2 170.5 → 201.3 など悪化。sp4 AOT 863 → 864・PGO 856 → 857 ms、命令 +0.07%（2026-11-11）。簡単なほうを残した | T4 | 立ち上がりと定常で受け手のクラスが入れ替わる地点が多いワークロードで AOT の時間に差が出る、または詰め直しで直接呼び出しの結び付けが外れなくなったとき | rejected/koruby-ptab-pcount-refill.md、trials/2026-11-07-koruby-pgo §20.20・§20.22 |
| shared-call-cache | IC を地点ごとでなくクラスの表で (mid, argc) ごとに共有する（CRuby の cc_tbl） | railsbench cycles −0.1〜−1.9%、時間約 −0.6% で揺れの中（2026-10-09）。共有すると直接呼び出しが結ばれないので既定 OFF、11/03 にコードを削除 | T4 | 多型の地点の差し替えが頻繁で地点側への書き込みが増えるときは効かない。地点の機械語を小さくして（今 89 B）命令側の溢れが減った後なら測り直す | rejected/koruby-shared-call-cache.md、trials/2026-10-04-koruby-railsbench-blunder-hunt acct44・acct45 |
| self-type-static-hoist | `OBJECT_P(self)` の検査を def 時に静的に決めて SD から消す | railsbench の検査 4.3k / req、上限は命令 1.3%・cycles 0.2〜1.4%（2026-10-10） | T3 | self 検査の回数が桁で多いワークロード、または入口の費用を削った後に SD の命令数が主因と分かったとき。1 検査 2 cycles を超える観測が出たら再計算 | rejected/koruby-self-type-static-hoist.md、trials/2026-10-04-koruby-railsbench-blunder-hunt acct47・acct50 |
| sd-hit-branchless-klass | SD の当たりの「ヒープ値か」の分岐を cmov に替える | 普通のインスタンスへの呼び出しが 2〜3% 遅い（2026-11-03） | T4 | 即値の受け手への Ruby メソッド呼び出しが多い負荷（immf は 0.876）、受け手の型が混ざる地点が多い負荷、データ依存以外の原因が見つかった場合 | rejected/koruby-sd-hit-branchless-klass.md、trials/2026-10-31-method-cache-invalidation「結果 11」 |
| vm-mcache-tlb | vm->mcache の項目を 40 → 32 B にし、表を 2 MB の huge page に置く（試作 m5） | THP は効いたが、sp4 railsbench PGO 777.8〜787.5 → 776.5〜785.6 ms（6 round）、命令 +0.6〜0.7%、L1 dTLB 外れ 35.3 → 35.1 M（2026-12-21） | T4 | mcache を引く地点が IC の外れの道だけで回数が減らせないとき。引く回数そのものを減らす案は別に残る | rejected/koruby-vm-mcache-tlb.md、catalog の m5-mcache32-thp、trials/2026-12-20-koruby-railsbench-pgo §31.4・§35〜§36 |

### 分岐・コードの配置

#### 熱い写しをローダの arena の先頭にまとめて置く
同じ binary・同じ PGO store で、定常状態で熱い写し（生成コードの cycles 標本の 99%、1262 本 2.16 MB）だけを arena の先頭の区画に積み、写しの番地だけを変える A/B。焼くときに P の回数順に並べる案もこの実測を上限の目安とした。

- 効果: 熱い 4K ページ −28%、L2 で外れる取り込み −4.7%。railsbench 810 → 808 ms（−0.25%）、cycles −0.16%、分岐予測ミス +1.8%（sp4、5 巡、2026-11-13）。
- 採らなかった理由: 詰めても触る行の数は変わらない（熱い行は SD 12,178・ランタイム 4,322・lib 2,444 の 18,944 行 = L1i の 37 倍）。減るのはページ数（iTLB）だけだった。行単位まで詰めた形の上限も 0.4%（外挿）、硬い天井は THP の 1.8%（12/20 の読み直し）。
- 見直す条件: L2 を取り合う相手（ノードの中の IC の読み込み）を減らしたあとに取り込みの外れが時間に効くようになった場合、写しの総量が L2 に近づくまで減った場合、分岐予測ミスが増えない置き方（番地の下位ビットを保つ等）が見つかった場合。
- 型: T2
- 出典: ideas rejected/koruby-ld-hot-pack.md、catalog の ld-hotlist、trials/2026-11-07-koruby-pgo §20.55、trials/2026-12-20-koruby-railsbench-pgo §3・§8

#### SD のコード領域を 2 MB ページ（THP）に載せる
SD 領域は memfd で書き込み用と実行用の 2 枚にマップしていて（W^X）、shmem なので THP が付かない。無名の RWX マップ 1 枚 + `MADV_HUGEPAGE` にすると THP が付く。

- 効果: railsbench AOT で iTLB ミス 8.9〜10.9 → 1.8〜3.1 M（−80%）、cycles −1.8%（手元、6 回、2026-10-05）。12/20 の見積もりでは今の PGO の上で約 0.4%（推測）。
- 採らなかった理由: user 判断「入れない」— RWX マップにしてまで取る 1.8% ではない。iTLB のミスは 1/5 になったが cycles は 2% で、主因でもなかった。
- 見直す条件: W^X を手放してよいと決まったとき（採用）。hugetlbfs（MFD_HUGETLB）か shmem THP を使える環境なら W^X のまま試す。SD の総量が減って iTLB が効かなくなったとき（却下のまま）。
- 型: T6
- 出典: ideas rejected/astro-sd-arena-thp.md、trials/2026-10-04-koruby-railsbench-blunder-hunt、trials/2026-12-20-koruby-railsbench-pgo §8.1

#### SD の入口で、熱い呼び先の SD の入口を prefetch する
呼び出しの地点で出す prefetch は間に合わない（呼び先が決まってから call までの余裕が 50 cycles 以上の地点は 7〜20%）ので、body の入口で、その body の熱い単相の呼び先 SD の入口を `prefetcht1` する（試作 m6）。P に呼び先 body を記録し、ローダが prefetch の番地を呼び先の写しへ書き換える。最初の版は prefetch が 41 SD にしか入らず、記録の条件を直した m6' で 1,221 SD に増やした。

- 効果: m6' で sp4 railsbench PGO 778.6〜785.2 → 776.1〜785.0 ms（8 round、範囲が重なる）、cycles 3,771〜3,875 → 3,887〜3,936 M（3 round）、fe_lat・L1i・ic_cache_fill_sys は差なし（2026-12-22）。
- 採らなかった理由: 範囲が重なり効果が見えない。prefetch が実行されたか・間に合ったかは見ていない。
- 見直す条件: body が短く呼び先を呼ぶまで 50 cycles に満たない body が熱い呼び出しの大半なら効かない。呼び先を先に載せる形（eager load）にして向いた site を 100% 近くにしても同じかは見ていない。
- 型: T4
- 出典: ideas rejected/koruby-body-entry-callee-prefetch.md、catalog の m6-body-entry-callee-prefetch・m6p-callee-prefetch-ekey-fix、trials/2026-12-20-koruby-railsbench-pgo §29・§37〜§40、tag rejected/pgo-calleepf

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| astro-ld-cold-region | プロファイル焼きの SD の .text.unlikely を arena の別領域に集める | 熱い側 77.2 → 64.0 MB、SD 実行行 1308 → 1305 KB、cycles は揺れの範囲（sp4、2026-10-07）。同じ機構は 11/12 に measuring/koruby-ld-cold-split で測り直し中 | T2 | 冷たい部分が熱い塊のページ・行を共有して取り込まれていると分かる負荷（実行行やページ数が明確に減る）が見つかったとき | rejected/astro-ld-cold-region.md、trials/2026-10-04-koruby-railsbench-blunder-hunt acct21 |
| sd-unlikely-cold-split | `UNLIKELY()` の側を cold 呼び出しで .text.unlikely に出す | SD 実行行は 1434 → 1461 KB で減らず、cycles 差なし（2026-10-07） | T2 | 実行プロファイルで冷たい側を決めて分けた焼きで SD 実行行が −30% 以上減ったとき、または `UNLIKELY()` の付け方を実測に合わせて直した後 | rejected/koruby-sd-unlikely-cold-split.md、trials/2026-10-04-koruby-railsbench-blunder-hunt acct19 |
| callee-code-prefetch | 呼び出しの直前に callee の SD の後続の行を prefetcht1 | replay10 で先読みなし 2.61M、4 行 2.63–2.66M、8 行 2.64–2.67M、16 行 2.63–2.69M cycles / req（sp4、2026-10-12）。わずかに悪化 | T4 | IBS で「callee の本体の行を L3 から直列に取っている」ことが直接示されたとき | rejected/koruby-callee-code-prefetch.md、trials/2026-10-12-koruby-replay-opt |
| trace-line-nop-patch | TracePoint `:line` の検査を 5 B の nop にし、有効化時に jmp へ書き換える | optcarrot AOT で分岐方式より遅い（SD +7.3%、icache ミス 2.7 倍、sp4、2026-09-11） | T5 | 地点あたりのコードを nop 5 byte だけにできたとき（traced tail を SD ごとに共有） | rejected/koruby-trace-line-nop-patch.md、trials/2026-09-11-trace-nop B 節 |
| trace-line-pure-fold | `:line` の検査を「左の文が Ruby を走らせ得ないか」の parse 時定数で畳む | 畳めるのは optcarrot で 0.32%（ivar 代入の連続の bench/object.rb では 50%、2026-09-11） | T3 | 文境界の直前の文が call を含まない割合が 1 桁 % を超えるコーパスが主対象になったとき | rejected/koruby-trace-line-pure-fold.md、trials/2026-09-11-trace-nop A 節 |
| pg-arm-expect-with-ftracer | m8（P の腕の回数で熱い腕を素通りに並べる）の向きと gcc の -ftracer を組み合わせる | SD の .text +9.0〜10.8%（railsbench の標本 300 本 × 3）、飛ぶ分岐は変わらず、命令の減りは向きの有無で同じ（sp1、2026-12-23）。時間は未計測 | T4 | SD の byte が 1 割以上増えるとき、2 × 2 で「m8 有り × ftracer 有り」だけが良い形にならないとき（元の却下条件、どちらも当たった） | rejected/koruby-pg-arm-expect-with-ftracer.md、trials/2026-12-20-koruby-railsbench-pgo §54 |
| pg-arm-while-case-split | m8 の向きを while・case_split にも付ける | railsbench の P 20 反復で while の抜ける側が熱いもの 0.17 M 回・case_split 1,080 回（条件は 5.6 M）。micro では向きで飛ぶ分岐が抜け 1 回 +1.08（sp1、2026-12-23） | T3 | 比 8 以上の while / case_split の実行回数が node_if の 56.1 M 回の 1 割に満たないとき（当たった） | rejected/koruby-pg-arm-while-case-split.md、trials/2026-12-20-koruby-railsbench-pgo §54 |
| pg-case-when-hot-first | 即値の when の並びを P の回数で熱い順にする | railsbench で省ける比較 29,148 回 / 反復 = 命令の 0.006%（sp1、--plain の P、2026-12-23）。node_caseeq の 6 割は when Klass | T3 | 即値だけの case が鎖の実行の 3 割未満、当たりの位置の加重平均が 1.5 未満、並べ替えで焼く数が 1% 以上増えるとき | rejected/koruby-pg-case-when-hot-first.md、trials/2026-12-20-koruby-railsbench-pgo §49 |

### 生成コードの大きさ・共有

#### 生成コード（SD）を小さくして命令供給を軽くする
railsbench は SD を 26,149 本・83.9 MB 織り込む。命令の取り込みの待ちが主因なら、コードを小さくすれば速くなると考えた。

- 効果: -Os で 59.9 MB（−29%）にしても cycles +0.8%、L1i miss も減らない。実行する SD は 1,435 → 1,512 KB と増えた。ノードごとのコピーをしない雛形共有の .so は +14%（sp4、2026-10-07）。人工ベンチ cold_ops（K=4000）では koruby だけ 22 倍遅いが、railsbench の形ではない。
- 採らなかった理由: 置いてあるコードの総量は主因ではない。置いても取り込まれないコードは時間に効かず、全体を縮める手は実行するコードを減らさなかった。
- 見直す条件: L1i / iTLB miss が YJIT の 2 倍以上に開くワークロード（巨大なアプリで同じ形のメソッドが大量に 1 回ずつ呼ばれる等）、または冷たい道だけを別領域に出す手で L1i miss が実際に減ったとき。
- 型: T2
- 出典: ideas rejected/koruby-sd-smaller-code.md、trials/2026-10-04-koruby-railsbench-blunder-hunt「生成コードを小さくしても railsbench は速くならない」acct11

#### 熱い entry だけ SD を織り込み、冷たい entry はインタプリタで走らせる
既にある `KORUBY_INSTANTIATE=second|hot:N` で、熱い entry だけを織り込む。

- 効果: railsbench で織り込み量 84 MB → 11 MB（−86%）にしても速くならない（+1〜2%、2026-10-08）。
- 採らなかった理由: 冷たい entry のコードは置いてあっても取り込まれず、実行範囲は変わらない。
- 見直す条件: 織り込み量がメモリ・起動時間・arena の上限で問題になったとき（その目的なら速さを落とさず −86% で有効）。実行範囲が arena の配置に左右される構成で iTLB・L2 の取り込みが減ると観測されたとき。
- 型: T2
- 出典: ideas rejected/koruby-weave-hot-entries-only.md、trials/2026-10-04-koruby-railsbench-blunder-hunt acct25

#### 外れ側だけが使う穴を、ノードから逆算して読む
穴（`movabsq`、10 B の不透明な asm）は gcc が使う枝へ沈められないので、外れ側の名前・NODE*・行番号が当たりの道の先頭で読まれていた。`@ref` の番地からノードへ戻り、外れ側はノードのメモリから読む。ASTro の「SD は穴の表以外で n を見ない」（docs/idea_code_store.md §7.2）から外れ側だけ外れる。

- 効果: 熱い写しの movabs 24,600 → 15,400、.text −3.4%。sp4 PGO railsbench 801.2 → 804.8 ms、cycles +0.41%、命令 −0.56%、熱い SD 行 −1.1%。optcarrot +2.3%、erubi-rails +1.5%（2026-11-18）。
- 採らなかった理由: 命令と静的な量は減ったが、熱い 64 B 行は −1% しか減らず、時間は増えた。
- 見直す条件: 熱い写しの 64 B 行が実際に減る形、または L1i が小さい機械で ic 外れが支配的なとき。
- 型: T1
- 出典: ideas rejected/koruby-holemiss-ref-node.md、trials/2026-11-18-koruby-sdslim「HOLEMISS」

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| sd-cflags-size | SD を -O2 / -Os / 分岐先の整列なしで焼いてコードを小さくする | replay9/10 cycles / req: -O3 2.49–2.62M、-O2 2.49–2.56M、-Os 2.73–2.80M（分岐予測ミス +30%）、整列なし 2.57–2.64M（sp4、2026-10-12） | T2 | 走る行そのものを減らす変更と組み合わせたとき | rejected/koruby-sd-cflags-size.md、trials/2026-10-12-koruby-replay-opt |
| sd-warm-entries-os | 1 リクエストに 1 回しか通らない entry の SD だけ -Os で焼く | 657 entry（走る範囲の 51%）で .text −36%・L3/DRAM 補充 −6% だが、分岐・予測ミス・op$ miss が増え cycles +0.7〜1.6%（2026-10-08） | T2 | 群れを小さくする別の手段で補充が −20% 以上減る、または分岐・予測ミスが増えずに減るとき。L2 が小さい CPU | rejected/koruby-sd-warm-entries-os.md、trials/2026-10-04-koruby-railsbench-blunder-hunt acct30・acct31 |
| send-fallback-slim-cold | send の外れ側を 3 引数の共有関数に、PGO で実体の当たりしか見なかった地点は cold に | sp4 railsbench PGO 806 対 806 ms（5 巡 ABBA）、写し全体 29.44 → 28.98 MB（−1.6%）、熱い 90% は 2,005 → 2,072 KB で減らない（2026-11-18） | T2 | 熱い写しの中身を測って外れ側の呼び出しの準備が大きな割合と分かったとき、または写し 1 本が大幅に小さくなり数十 B が効くとき | rejected/koruby-send-fallback-slim-cold.md、trials/2026-11-18-koruby-sendn |
| op-all-persite-ic | 演算子（OPALL）を地点ごとの ic@ref で | 演算子は同じ速さだが fib 11,704 → 12,236（+4.5%）、call4 131 → 139。穴の movabs が速い道の頭に置かれる（2026-11-14） | T5 | ASTroGen が穴の読みを使う所まで遅らせて出せるようになったとき | rejected/koruby-op-all-persite-ic.md、trials/2026-11-14-koruby-vs-zjit §12 |
| sd-no-tree-sra | SD を -fno-tree-sra で焼いて冷たい出口を末尾呼び出しにする | 葉の SD の sub / add rsp は消えるが、send_rubyfunc_inline 1,300M → 2,130M（+64%、2026-11-15） | T5 | 入口の関数だけ SRA を切る・RESULT を返す形を変えるなど、冷たい出口だけを末尾呼び出しにできる手（musttail は gcc 15.2 で落ちる） | rejected/koruby-sd-no-tree-sra.md、trials/2026-11-14-koruby-vs-zjit/notes/bm2.md |

### 数値・比較

#### 局所変数の `x += v` を 1 ノードに畳む
`x += v` は `node_lset(x, node_plus(node_lget(x), v))` の 3 ノード。ivar 版（`@x += v` → `node_ivar_arith`）が optcarrot +5.2% と効いたので、局所変数にも広げた。

- 効果: `n += 1; i += 1` のループ（480 M 反復）で命令 17.024 → 15.104 G（−11.3%）、cycles 2.763 → 3.002 G（+8.7%）、時間 0.548 → 0.591 s（+7.8%）、L1-dcache-loads は同じ（sp4、2026-09-08）。
- 採らなかった理由: ivar の融合が削ったのはガード（self の型・shape の照合・間接）の重複だった。局所変数には削るガードが最初から無く、ロードは 1 つも減らなかった。融合はスケジューリングの制約を足しただけだった。命令数は時間の代わりにならず、ここでは符号が逆だった。
- 見直す条件: node_lget / node_lset にガード（型タグの検査や書き込みバリア）が入る設計変更があったとき。ガードが無いままなら何度やっても同じ。
- 型: T1
- 出典: ideas rejected/koruby-lvar-op-assign-fusion.md、trials/2026-09-08-koruby-perf/logs/lvar_fusion_rejected.md

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| div-float-out-of-line | node_div の Float の道も外の関数（korb_div_generic）に出す | sp4 aot で floatcalc 命令 +21.1%、divmod +13.5%（2026-10-24）。左辺リテラルの型検査が SD で畳まれなくなる。Float の 3 つの組は node に戻した | T4 | SD が外の関数に定数の operand を渡して畳めるようになったとき（定数伝播つきの clone）、または Float の除算が稀なワークロードだけを見るとき | rejected/koruby-div-float-out-of-line.md、trials/2026-10-24-nodedef-cleanup |
| class-display-subtype | クラスごとに深さと祖先の表を持ち、is_a? / `when Klass` を 1 比較に | 小さいベンチは速い（15 段の継承で外れる is_a? 272 → 101）が、railsbench 命令 +0.17〜0.22%。損は表を引く所でなく表を持つ側（手元、2026-11-06）。呼び出し点に答えを覚えさせる形（shipped/koruby-kind-of-site-memo）に置き換えた | T5 | 呼び出し点に違うクラスが交互に来る判定が実アプリで多い、または表を持つ費用を消せる作りが見つかる | rejected/koruby-class-display-subtype.md、trials/2026-11-05-koruby-call-paths §4・§5 |

### String・Symbol

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| enc-name-strcaseeq | エンコーディング名の strcasecmp の前に先頭バイトで振るう | Redmine の CSV で 1 リクエスト 12.7 万回・perf で 1.7% だったが、CSV ページ 15.06 → 15.02 ms で差なし（手元、2026-10-29）。先頭が違えば strcasecmp はすぐ返る | T4 | 先頭の文字で振るえない表で strcasecmp が支配的に出る、または sp4 で 1% 以上の差が出る | rejected/koruby-enc-name-strcaseeq.md、trials/2026-10-29-koruby-redmine-perf |
| html-escape-railsbench | html_escape と gsub の escape を速くする | html_escape 42.2k 回 / 反復・自分の cycles 0.25%。escape の無い 51 バイトで CRuby の 2.1 倍だが、半分にしても 0.13%。gsub は koruby が CRuby の 2 倍軽い（手元、2026-12-20） | T3 | SafeBuffer の `<<` などが大きい（別の案）、または escape の無い長い文字列が html_escape の大半になる（今は 86% が 32 バイト未満） | rejected/koruby-html-escape-railsbench.md、trials/2026-12-20-koruby-railsbench-pgo §4 |
| pack-format-bake | pack / unpack / format の書式をリテラルのとき地点で解釈済みにする | 回数 25k / 反復、書式は 1〜4 種類。解釈の分は 0.03% 以下の見積もり（2026-12-20） | T3 | 書式の解釈が 1 回 1,000 命令を超えると測れる、または書式の種類が多く回数が 100k を超える地点が出る | rejected/koruby-pack-format-bake.md、trials/2026-12-20-koruby-railsbench-pgo §3 |

### Array・Hash・Range

#### Hash の `[]` / `[]=` の地点に、P が見た鍵の種類を焼く
SD の Hash の地点は korb_aref_hash → korb_hash_find → korb_value_hash_d → korb_value_eq と 3〜4 段を通る。P で地点ごとに鍵の種類を記録し、Symbol / Integer は SD の中で線形探索、String は String 専用の探索を直接呼ぶ（user の「Hash とか簡単なのやるといいと思う」）。

- 効果: micro symsmall −10.3 cycles / −34.0 命令、fstridx −24.1 cycles / −54.8 命令。sp4 railsbench PGO 788.0 [783.8, 791.1] → 792.9 [789.0, 794.5] ms（12 round 中 11 round で遅い）、命令 −36 M（−0.8%）だが cycles +17 M、opc_miss・ic_miss・de_redirect が 1.5〜2% 増（2026-12-17）。optcarrot は差なし。
- 採らなかった理由: 消える命令より取り込み側の損が大きかった。記録はこれを「SD に本文を足すと命令は減っても取り込み側で負ける」の 3 例目としている（前の 2 例は本体の展開と aot-method-inline）。SD の大きさか配置かは切り分けていない。
- 見直す条件: 鍵の種類が単相の地点の回数が Hash の地点の半分に届かない、または専用の探索でも 1 回の cycles が 2 割も減らない（待ちが表の load）なら効かない（元の記述）。本文を out of line に寄せた形は試していない。
- 型: T1
- 出典: ideas rejected/koruby-pg-hash-site-key-kind.md、catalog の pg-hash-site-key-kind、trials/2026-12-17-koruby-pg-hash-array-site、tag f11-pg-hash-array-tip

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| pg-hash-literal-key-hash | Hash の鍵が地点のリテラル String のとき hash 値を焼く | 上限 0.72% × 鍵がリテラルの割合（未取得）。近い案が SD の膨張で +0.6% 遅かった（2026-12-20、数えただけ） | T3 | 鍵がリテラルの割合が 5 割を超え、かつ SD の本体を増やさず入口で受けられる形が作れる | rejected/koruby-pg-hash-literal-key-hash.md、trials/2026-12-20-koruby-railsbench-pgo §3 |
| hash-dup-copy-index | Hash#dup / #merge で要素と索引をそのまま複製 | railsbench −0.44%、lobsters +0.31%（2026-10-03） | T4 | 大きい Hash の dup / merge が多いワークロードで korb_hash_set が上位に出る場合 | rejected/koruby-hash-dup-copy-index.md、trials/2026-10-03-koruby-gc-cache-flush |
| hash-index-threshold-8 | Hash の索引を作り始める件数を 16 → 8 | railsbench interp 命令 +0.26%、lobsters −0.44%（2026-10-03） | T4 | 8〜15 件の文字列キー Hash を大量に引くワークロードで korb_value_eql が上位に出る場合 | rejected/koruby-hash-index-threshold-8.md、trials/2026-10-03-koruby-gc-cache-flush |
| dup-fast-entry | String / Array / Hash の dup を専用の入口にする | korb_obj_copy_impl 178.5k 回 / 反復・自分の 19 M cycles（0.48%）は複製の本体込み。消せる前置きは 1/3 以下の見当（根拠の無い見当、2026-12-20） | T3 | 前置きの命令が 1 回 50 を超えると micro で分かる | rejected/koruby-dup-fast-entry.md、trials/2026-12-20-koruby-railsbench-pgo §3 |
| ary-nolend-after-write | 貸して書かれた配列は以後の切り出しを写しにする | hexapdf 1 反復 14,910M → 14,878M 命令（−0.2%）、memmove の割合は動かず（2026-11-16）。写しているのは借りた側への書き込みで避けられない | T4 | 貸した側への書き込みで全体を写す回数が多いベンチが見つかる | rejected/koruby-ary-nolend-after-write.md、trials/2026-11-14-koruby-vs-zjit §27 |
| rotate-word-loops | Array#rotate! を短い側の退避 + 語の loop で | micro ary_tiles 601 → 716 命令、cycles 128.0 → 129.8（sp4、2026-12-10） | T4 | gcc がこの loop をベクトル化する形にできたとき | rejected/koruby-rotate-word-loops.md、trials/2026-12-10-koruby-pgo-strong/f2 |
| sdi-aset3-inline | `a[s, n] = ary` を PGO の写しの中で要素ごとに | optcarrot 628 638 630 → 643 631 625 で差なし（sp4、2026-11-19） | T4 | `a[s, n] = ary` が 1 周あたり桁違いに多いワークロード、または optcarrot で当たり側を通っていなかったと分かったとき | rejected/koruby-sdi-aset3-inline.md、trials/2026-11-18-koruby-sdslim「ASET3IN」 |

### 正規表現

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| astrogre-ctx-variable-alloca | 照合の作業領域をグループ数ちょうどの alloca で取る | 照合 1 回 +43 命令（グループなし、nog 3,840.2 → 3,926.4 M、手元、2026-11-21）。gcc が stack-clash の probe と 32 バイト揃えを付ける。固定の大きさの手元の領域（192 グループ分）を採った | T4 | gcc が可変 alloca に probe と揃えを付けなくなる、または CTX の固定部分が 7 KB より大きくなりスタックが問題になったら測り直す | rejected/astrogre-ctx-variable-alloca.md、trials/2026-11-20-koruby-todo-triage/probes8 |
| astrogre-mfold-plain-split | /i のリテラル列 "ss" をその場で `(?:ss\|[ßẞ])` に割る | 正しいが ASCII の対象で /first/i +112 命令 / 照合（採った v3 は +77、2026-10-23） | T5 | node を跨いだ融合が入るなど、割っても速さが変わらない観測 | rejected/astrogre-mfold-plain-split.md、trials/2026-10-23-astrogre-mfold-cost |
| astrogre-mfold-whole-literal-first | /i リテラル全体を最初の選択肢にし、変種を後ろに | 成功は速いが失敗位置で 2 回比べる。/\bclass\b/i +42 命令 / 照合（v3 は +17、2026-10-23） | T5 | 候補位置でほとんど外れないコーパスが主な使われ方になる場合 | rejected/astrogre-mfold-whole-literal-first.md、trials/2026-10-23-astrogre-mfold-cost |
| astrogre-search-g-ascii-step | 探索の 1 歩を ASCII なら scheme を引かずに 1 バイトに | gsub_nonascii interp 1.051 → 1.029（before 比）だが match_dot など他の行が少し遅い（sp4、各 5 プロセス、2026-12-17）。簡単な方を残す方針 | T5 | ASCII の多い文字列に先頭バイトの絞り込みの無い UTF-8 のパターンを当てる地点が実ワークロードの上位に入ったとき、または agre_sch_adv の UTF-8 の道が重くなったとき | rejected/astrogre-search-g-ascii-step.md、trials/2026-12-17-astrogre-m17n-pe §14.2 |
| regex-fixed-cost-railsbench | 正規表現の koruby 側の固定費（`$~` の退避・Regexp#===・subject の検査・String パターン）を減らす | 回数 × 1 回の命令で数え直すと 4 項目合計約 0.65%（命令）、最大は bref の push・pop 0.35%。12/17 の上限 1.3〜1.5% の約半分（手元、2026-12-20） | T3 | 別のアプリで bref の push が 1 反復の命令の 1% を超える、または `$~` の退避の設計を他の理由で変えるついでに遅延退避を入れられる | rejected/koruby-regex-fixed-cost-railsbench.md、catalog の rb-regex-fixed-cost-w2、trials/2026-12-20-koruby-railsbench-pgo §2.2 |
| matchdata-eager-snapshot | MatchData を作るたびに対象文字列を写して凍結する（照合後の破壊的変更から守る） | 正しく動くが `=~` / match の micro で +10%（手元の粗い 3 回、2026-09-28） | T5 | 照合を多用する実アプリで差が見えない、または MatchData の確保自体が別の理由で消えたとき | rejected/koruby-matchdata-eager-snapshot.md、trials/2026-09-28-matchdata-snapshot-cost |

### 定数・グローバル変数

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| const-read-cheaper | 定数参照（node_const、1 回 58 バイト・約 15 命令）を YJIT のように軽くする | わざと 2 倍にした感度の計測で railsbench cycles +0.15%（揺れ ±1.5% の内）。軽くしても 0.1〜0.2%（2026-10-15） | T3 | 定数参照の回数が railsbench の数倍あるワークロード、または呼び出し箇所の機械語を減らして命令供給の待ちが小さくなった後に同じ感度計測で効きが大きく出たとき | rejected/koruby-const-read-cheaper.md、trials/2026-10-13-koruby-railsbench-ops §12 |

### 例外・backtrace

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| exception-paths-railsbench | raise / rescue / throw / catch を速くする | railsbench の定常状態で raise 0 回・throw 0・catch 16k（1 回 413 命令 = 0.14%）。koruby の raise + rescue は 3,478 命令で CRuby（5,522）より軽い（手元、2026-12-20） | T3 | 例外を多用する別のワークロード。投げない begin の固定費は別（idea/koruby-begin-node-no-raise-cost） | rejected/koruby-exception-paths-railsbench.md、trials/2026-12-20-koruby-railsbench-pgo §4 |

### GC・メモリ

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| alloc-prefetch | bump 割り当ての 512 B 先を先読みする | railsbench 6 巡で −0.6%（揺れの範囲、sd 1.5%、2026-10-12） | T4 | 割り当てが支配的なベンチ（korb_alloc の単価 40 cycles が新しい行の取り込み待ちと確かめられたとき） | rejected/koruby-alloc-prefetch.md、trials/2026-10-12-koruby-call-shrink |
| ast-node-arena | AST ノードを 1 MiB の塊から bump 割り当て | replay9 で K=1 2.51M 対 2.48M、K=2 3.07M 対 3.13M cycles / req（各 1 回、揺れの範囲、2026-10-12） | T4 | ノードの散らばりが L3 を溢れさせるほどコードが大きいプログラムで、ノード起因の DRAM 補充が支配的と分かったとき | rejected/koruby-ast-node-arena.md、trials/2026-10-12-koruby-replay-opt |
| node-bump-arena | AST ノードを専用の mmap アリーナ（8 MB チャンク）に詰める | sp4 railsbench AOT cycles 6,008 / 5,943 → 5,925 / 5,944 M、L1d miss 167 / 165 → 167 / 166 M で変化なし（2026-10-07）。使うノードが使わないノードの間に散るのは同じ | T4 | ノードを実行される順や hot / cold で分けて置く仕組みと組み合わせたとき、またはノードの総量が L2/L3 に収まる規模のワークロード | rejected/koruby-node-bump-arena.md、trials/2026-10-04-koruby-railsbench-blunder-hunt |
| gc-pretenure-railsbench | 長生きの割り当てを最初から古い世代に置く | railsbench の minor 1 回の kept 約 50 KB・昇格 1 反復約 2 KB。省けるコピー 1.5 MB / 反復（0.04% 前後、手元、2026-12-20） | T3 | 起動直後・warm-up の昇格が測定の対象になる、または minor の kept が大きい別のワークロード（splay・gcbench など） | rejected/koruby-gc-pretenure-railsbench.md、trials/2026-12-20-koruby-railsbench-pgo §4 |
| lower-slots-high-water-at-gc | 値スタックの high water を GC のときに下げる | 深さ 10,000 で minor GC 1 回 29 → 51 us、全体では 0.7 s 中約 5 ms で揺れに埋もれた（手元、2026-12-04）。GC の健全性の前提に手が入る | T3 | GC の停止時間を詰める必要が出たとき、深い再帰の後に割り当ての多い仕事が続く実ワークロードで数 % 以上出たとき、[top, high water) の memset が perf に見えたとき | rejected/koruby-lower-slots-high-water-at-gc.md、trials/2026-12-04-koruby-hw-lower |
| young-fit-l2 | young の bump 確保の流れを L2 に近づけ、コードを L2 に残す（仮説） | ARO_GC_YOUNG_MB 2 / 8 / 64 で ic_cache_fill_sys 155.9 / 155.0 / 156.4 M で動かず、ms は 2 MB 798.8・8 MB 787.0・64 MB 783.0（sp4 PGO、3 走行、2026-12-21） | T4 | 別のワークロードで ic_cache_fill_sys が young の大きさで動くこと | rejected/koruby-young-fit-l2.md、catalog の rb-young-size-w13、trials/2026-12-20-koruby-railsbench-pgo §11.1・§14 |
| boot-major-gc | Rails の起動中に major GC を頼み、最大 RSS を下げる | 343 → 226 MB に見えたが、正体は young が育たないこと（young 8 MB 固定で 232.4 MB）。major GC とは無関係（手元、2026-11-20） | T7 | 起動時の young の育て方を、速さを落とさずに小さく保てる案が出たとき（別の案として起こす） | rejected/koruby-boot-major-gc.md、trials/2026-11-19-koruby-node-arena |
| ctx-cold-lines | CTX の熱い欄を数行にまとめる | W23 の「CTX の L1d 外れ 11.3〜11.5 M」は確保の群の値で、中身は korb_vm 6.5 M と vm->mcache 4.2 M。CTX 自身（1 つ、2,392 B）の外れは 0.58〜0.66 M（2026-12-21） | T7 | 外れが CTX の中の大きい配列 1 つに集まっていて並べ替えで行が減らないとき | rejected/koruby-ctx-cold-lines.md、trials/2026-12-20-koruby-railsbench-pgo §29・§31.4 |
| mro-buf-plain-malloc | 8 KB の祖先バッファを使う 20 か所すべてで malloc / free する（Fiber 上の SEGV の直し） | 8 KB は glibc の tcache に乗らず 1 組 ≈ 500 命令。extend +12.15%、Class.new + include +31.67%、起動 +0.69%（手元 interp、2026-11-15） | T5 | KORB_MRO_MAX を tcache に乗る大きさに戻す、malloc を替える、祖先のバッファを使う所が cache miss の道だけになる | rejected/koruby-mro-buf-plain-malloc.md、trials/2026-11-15-bonsai-eval-merge-perf |
| mro-copy-right-sized | 読むだけの所はキャッシュ済みの祖先をその個数ぶんだけ写す | micro は extend +2.2%・起動 +0.22% まで戻ったが、railsbench の起動 +0.9%（+121M 命令）・1 反復 +0.21%（2026-11-15）。ready/koruby-mro-reader-borrow-cache と組み合わせた形に置き換えた（この写しは残りの所で今も使う） | T5 | 写しを使う所（extend / include の道）が実アプリで目立つなら、そこも借りる形にできるかを 1 つずつ見る | rejected/koruby-mro-copy-right-sized.md、trials/2026-11-15-bonsai-eval-merge-perf |

### frame・slots

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| frame-header-descriptor | 呼び出しごとに書く frame の欄（identity・link・EP）を静的な記述子 1 つへのポインタにまとめる | 省けるのは 14〜23 M 命令 = 0.3〜0.5%。frame の読み手（backtrace・env の close・GC の根・binding）が全部 3 語を前提にしている（2026-12-20、数えただけ） | T3 | header の書き込みが cycles で 1% を超えると perf で見えたとき、または frame の読み手が記述子 1 本に統一された別の理由が出たとき | rejected/koruby-frame-header-descriptor.md、trials/2026-12-20-koruby-railsbench-pgo §5 |
| framehdr-skip-zero | @framehdr の 0 の store 2 つ（EP・identity）を省く / 呼ばれる側でヘッダを作る | 全部消しても AOT で命令の 1% 前後（呼び出しだけのベンチで 2%）。呼ばれる側でずらす方式はそれより重い（手元、2026-10-20） | T3 | 呼び出しだけで回るワークロードで 0 の store が cycles の 1% 以上を占めると perf annotate で見えたとき | rejected/koruby-framehdr-skip-zero.md、trials/2026-10-20-koruby-framehdr-cost |
| hw-check-leaf-skip | slots の high water 検査を葉のメソッドで省く | 全部消せて 0.43%、省けるのは葉だけで 0.08〜0.15%（2026-12-20、数えただけ） | T3 | caller がステージする深さの上限が parse 時に保証され、GC の「[top, high water) を 0 で埋める」不変条件を使わない設計に変わったとき | rejected/koruby-hw-check-leaf-skip.md、trials/2026-12-20-koruby-railsbench-pgo §5 |
| entry-nil-fill-skip | 先頭で即値代入される local の nil 埋めを外れ側だけに置く | 未計測。user 11/18「分岐が入ると複雑になるからやめよう。たいして早くもならないだろうし」 | T6 | 熱い写しで入口の nil 埋め store が cycles の目立つ割合を占めると分かったとき | rejected/koruby-entry-nil-fill-skip.md、trials/2026-11-18-koruby-sdslim |
| slot-elide | 焼くとき `korb_ref x@eval` の slots への置き場を省く | 省けるノードは 48 のうち 4（比較）だけ。sp4 の時間は 6 本とも幅が重なり、matmul は命令 −1.18% で cycles +1.59%（2026-12-08） | T4 | 本体が子を slots の番地で使わず GC の後に ref を読み直さない形に多くのノードが書き換わったとき、または moving GC をやめたとき | rejected/koruby-slot-elide.md、trials/2026-12-08-koruby-slot-elide |
| staged-child-imm-value | 積んだ node の子を値と一緒に渡し、即値ならレジスタの値を使う | AOT で bitops の命令 +13% など悪化が多い（2026-12-06） | T4 | 本体の Fixnum の判定と即値の判定を 1 回にまとめられる形で、bitops・fib・fannkuch の命令が base を下回ったとき | rejected/koruby-staged-child-imm-value.md、trials/2026-12-05-coruby M5 |

### code store・焼き・ローダ

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| bake-fnptr-calls | 焼いた SD どうしを関数ポインタで呼び、gcc の焼く時間を戻す | 焼く時間 −6.5% だが optcarrot cycles +2.6%（sp4、2026-12-08）。user「今のまま（C）: 実行の速さを取ります」 | T5 | 焼く時間が実用上の問題になったとき、または gcc の early inliner の入れ子のやり直しを別の手で止められて実行の速さを落とさずに済むと分かったとき | rejected/koruby-bake-fnptr-calls.md、trials/2026-12-08-koruby-bake-time |
| pg-skip-unrun-bake | P の回数が 0 のメソッドを SD に焼かない | 焼いた 52,441 本のうち貼られた塊は 17,409 個（33%）。SD は遅延で貼られ、走らない SD は arena に無いので、熱い行の密度は変わらない（2026-12-20、数えただけ） | T2 | SD の貼り方が遅延でなくなる変更が入る、または store の大きさ・焼きの時間が問題になる | rejected/koruby-pg-skip-unrun-bake.md、trials/2026-12-20-koruby-railsbench-pgo §3 |

### PGO（profile の使い方）

#### koruby 本体（C ランタイム）や焼いた SD を gcc の PGO で焼き直す
学習用ビルドで走らせて gcc のプロファイルを取り、`-fprofile-use` で作り直す。本体（V2）と、code store に焼いた SD の C（V1）の 2 通りを試した。分岐の並びと inline の判断だけが変わる。AutoFDO の記録は無い。

- 効果: 本体 V2（sp4、学習は optcarrot + railsbench の混合、2026-11-07）: railsbench 947 / 947 / 939 → 919 / 915 / 915 ms（−3.2%、cycles −3.7%、分岐予測ミス −6.5%）、optcarrot 313〜315 → 320〜323 fps（+2.5%、cycles −2.2%）。10/05 の手元の最初の計測は railsbench AOT cycles −4.5%。SD の V1（sp4）: railsbench cycles 101.6 / 101.2 / 102.6 → 99.2 / 99.2 / 99.8 G（−2.4%）、時間 −2.5%、optcarrot 差なし。学習と本番で形が合わない関数が 65%。
- 採らなかった理由: user が 2 回却下した。11/08「gcc の PGO は今回関係ないです。scope から明確に外しましょう」、12/20「全然だめです」。koruby の PGO は ASTro の P（地点の観測を焼く）だけで、gcc の PGO はその外の手とされた。`make pgo` の形まで作ったが、patch は trials に退避しただけで master に無い。12/16 の cold-arm の記録は、V1 の −2.4% を「配置で取れる量」の目安として引いている。
- 見直す条件: 蒸し返さない（user 12/20）。ideas に残る元の条件は「学習に使わないベンチで悪化したとき（却下か学習集合の拡大）、ビルド手順を 2 段にしてよいと決まったとき（採用: make pgo）」。
- 型: T6
- 出典: ideas rejected/koruby-host-pgo.md、catalog の gcc-pgo-host・gcc-pgo-sd、trials/2026-11-07-koruby-pgo §6（src/make_pgo.patch）、trials/2026-10-04-koruby-railsbench-blunder-hunt、memory feedback_no_gcc_pgo

#### P の回数の上位 K 個の body だけを SD にし、ぬるい body は解釈器に任せる
ぬるい body は解釈器の方が icache に優しくて速いのではないか、を確かめた。ソースは変えず、焼いた store の名前表を上位 K body の名前だけに絞って掃引した。11/18 にも、焼く閾値（N 回未満は焼かない）を 1〜1000 に振って同じ向きを確かめている。

- 効果: sp4 railsbench ms / 反復（3 走行の範囲）: 全部（52,711）773–789、上位 2000 794–798、500 979–987、150 1027–1054、50 1069–1075、0 1077–1084、plain 1076–1088（2026-12-21）。ic_cache_fill_sys は全部 154・2000 151〜153・0 90 M / 反復。11/18 の閾値の掃引: SD 62,849 → 4,098 本、焼きの秒 1,604 → 11、ms 806 → 793〜796、命令供給の停止の割合は全構成で 51.7〜52.1%。
- 採らなかった理由: K を減らすほど単調に遅くなった。2000 の外の約 1.5 万 SD は、i 側の外れをほぼ増やさずに cycles を約 3% 減らしている。SD の量は遅さの原因ではない。焼く時間と store を減らす目的は idea/koruby-pgo-bake-top-bodies-only に残した。
- 見直す条件: SD の総量が L2 / L3 を取り合うほど増えたとき（ic_cache_fill_sys が K=2000 と全部で離れる）。
- 型: T2（2 件とも）
- 出典: ideas rejected/koruby-pgo-bake-threshold-sweep.md、catalog の pgo-bake-k-sweep-w20・pgcold-min-railsbench、trials/2026-12-20-koruby-railsbench-pgo §23.4・§24、trials/2026-11-18-koruby-pgo-threshold

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| pgcold-min-railsbench | 「N 回未満しか通らなかった本体・ノードは焼かない」の N を 1〜1000 に振る（一覧だけの件、上の項にまとめた） | 上の項の 11/18 の数字。量を減らす方向は却下、knob は KORUBY_PROFILE_MIN として残った | T2 | 記録なし | catalog の pgcold-min-railsbench、trials/2026-11-18-koruby-pgo-threshold |
| profile-k-finite-railsbench | KORUBY_PROFILE_K を 100 / 1000 にし、まれな腕も SD の外に出す | sp4 railsbench PGO: K=0 779.8〜785.6、K=100 773.4〜793.5、K=1000 772.9〜789.3 ms（8 round、大小が round で入れ替わる）。store の byte は 1,486.7 → 1,482.7 / 1,484.0 M で小さい（2026-12-22）。10 月の別の仕組み（measuring/koruby-sd-cold-cut）では −2〜−4% | T2 | P の腕の回数が今の korb_prof_cold の判定に乗らない形で腕を外す仕組み（別案） | rejected/koruby-profile-k-finite-railsbench.md、trials/2026-12-20-koruby-railsbench-pgo §38 |
| sd-pgo-stricter-cold-cut | プロファイル焼きで、学習回数 < 6 / 60 / 600 のブロックも .text.unlikely へ | 時間・補充・走る行が変わらない（u60 の cycles −1.4% はばらつき程度、2026-10-09） | T2 | 走る行の中の「IBS が当たらないブロック」が本当に走っていないと別の観測で確かめられ、別の手段で走る行が縮んだとき | rejected/koruby-sd-pgo-stricter-cold-cut.md、trials/2026-10-04-koruby-railsbench-blunder-hunt acct33〜36 |
| sd-template-level-profile | SD の冷たい側を雛形（node_eval.c の行）単位で決め、プログラムごとのプロファイルを不要にする | railsbench 自身で学習しても ±0、optcarrot で学習すると +6.5% 遅い。SD ごとのプロファイルは −6.5%（sp4、2026-10-08）。冷たさの大半は呼び出し位置の型・shape で決まる | T4 | 別の印の付け方（確率つき expect、複数プログラムでの学習）で SD ごとのプロファイルの半分以上縮んだとき、または雛形以外の鍵で当たり率が大きく上がったとき | rejected/koruby-sd-template-level-profile.md、trials/2026-10-04-koruby-railsbench-blunder-hunt acct23・acct24 |
| pg-preload-bodies-app-p | prelude の熱い本体を、アプリの P で焼き直してアプリの store に置く | prelude の本体は railsbench の plain の dispatch の 3.19%（boot を足して 3.46%）。見積もりは 0.2% 程度（sp1、試作なし、2026-12-23） | T3 | preload の SD が SD の cycles の 5% 未満のとき（当たった。割合は node の数による代理で、cycles では確かめていない） | rejected/koruby-pg-preload-bodies-app-p.md、trials/2026-12-20-koruby-railsbench-pgo §48 |

### C 拡張・ライブラリ

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| cext-default-internal-cache | `rb_enc_default_internal`（sqlite3 の step が行ごとに呼ぶ）を定数にする | 1 反復 6,970 回 × 1,722 命令 = 0.26%（A/B 実測、手元、2026-12-20）。直すなら 3 行 | T3 | default_internal を変えて使う gem が入る、または名前で定数・メソッドを引く cext の C API の費用がまとめて 0.3% を超える | rejected/koruby-cext-default-internal-cache.md、trials/2026-12-20-koruby-railsbench-pgo §4 |
| cext-name-literal-cache | C 拡張の rb_funcall("name") の名前 → id をリテラルの番地で引く 64 枠の表 | liquid-c 455.43M → 455.46M、graphql-native 2,621.7M → 2,621.1M 命令（±0.03% 以内、2026-11-15）。前任の版の効果は別の変更のものだった | T4 | rb_funcall / rb_intern をリテラルの名前で毎回呼ぶ C 拡張（1 反復に数十万回）で korb_intern が上位に出たとき | rejected/koruby-cext-name-literal-cache.md、trials/2026-11-14-koruby-vs-zjit/notes/gq2.md |
| kompat-ext-code-fetch | C 拡張の .so の fetch が CRuby の 2.4 倍なのを揃える | 箱の定義の違いだった。koruby の正規表現エンジンが箱に入り、CRuby では Onigmo が libruby に入る。同じ拡張どうしは fetch 44.7 対 38.9 M で同じ（2026-12-21） | T7 | 拡張の関数ごとの fetch が両者で離れたとき | rejected/koruby-kompat-ext-code-fetch.md、trials/2026-12-20-koruby-railsbench-pgo §27.2 |
| libc-callers-railsbench | memmove・memcmp・memset・strcmp・malloc / free の koruby 側の呼び元を減らす | 1 つで 0.3% を超える koruby 側の呼び元は無い。strcmp / strlen は OpenSSL・sqlite3 が主（手元、2026-12-20） | T3 | SD から直接の libc 呼び出しが大きいと分かる、または send_impl_vis の小さい引数の写しを 1 命令列にして 8 M cycles が出る | rejected/koruby-libc-callers-railsbench.md、trials/2026-12-20-koruby-railsbench-pgo §4 |
| libcrypto-yjit-parity | libcrypto の cycles の差を取りこぼしとして追う | PGO 140.5 M・YJIT 135.3 M cycles / 反復、SHA256 は 39.8 対 40.3 M。koruby だけ多い分は +5 M = 0.13%（2026-12-20） | T3 | 同じ走行で koruby の libcrypto だけが YJIT より 10 M 以上多い、または EVP_* を呼ぶ回数が CRuby より多いと分かる | rejected/koruby-libcrypto-yjit-parity.md、trials/2026-12-20-koruby-railsbench-pgo §3 |
| uring-read-write-op | io_uring で POLL_ADD の代わりに READ を直接積む | 1 往復の read は 2 → 1 回だが、sp4 で pingpong 1.940 / 1.939 秒、tcp_echo 1.284 / 1.274 で同じ（2026-11-22）。コードは BLOP=uring のときに残した | T4 | 待つ前に試す read も省けたとき（multishot / provided buffer）、regular file の非同期読み、user 側の費用を減らして sys が全体の大部分になったとき | rejected/koruby-uring-read-write-op.md、trials/2026-11-22-koruby-blop-engines |

### 計測の道具（測り違いで消えた案）

#### サンプラの帰属のずれで「YJIT の数十倍遅い」に見えたメソッド
12/21 にメソッドごとの自分の user cycles を koruby と YJIT で比べ、比が 5 倍を超える 20 個（上限の和 721 M cycles / 反復 = 18.7%）を 1 つずつ直す案、`Rack::Headers#[]` / `#has_key?`（koruby 83.5 / 74.0 対 YJIT 8.8 / 1.1 M）を直す案、`Inflections.instance_or_fallback`（1 回 3,318 対 56 cycles）を直す案を立てた。

- 効果: 試作の前に、自分の時間の葉に本文から呼ばれない関数（has_key? に libcrypto、response_body= に正規表現）が出ることに気づいた。サンプラを生きた frame だけ拾うように直すと差が消えた（2026-12-21）。
- 採らなかった理由: 差は戻った frame への帰属の誤りだった。
- 見直す条件: 回数・1 回の費用を数えて上限が 0.3% を下回る、または sp4 の A/B で ms が動かない（3 件とも同じ記述）。
- 型: T7（3 件）
- 出典: ideas rejected/koruby-method-outlier-hunt.md、rejected/koruby-rack-headers-lookup.md、rejected/koruby-inflections-case-transform.md、trials/2026-12-20-koruby-railsbench-pgo §15〜§22

| 名前 | 何をするか | 結果 | 型 | 見直す条件 | 出典 |
|---|---|---|---|---|---|
| path-divergence | koruby と CRuby で呼ばれる回数が違う Ruby メソッドを洗い、互換の差で余分な仕事をしていないか確かめる | YJIT で 0 の 3 メソッドは CRuby でも同じ回数走る（file の key の違いなど）。回数の比較で 1,581 行中 1,282 行が完全一致（2026-12-21） | T7 | 回数・1 回の費用を数えて上限が 0.3% を下回る、または sp4 の A/B で ms が動かない | rejected/koruby-path-divergence.md、trials/2026-12-20-koruby-railsbench-pgo §17・§18 |
| class-attr-double-read | class_attribute の読み手を koruby が CRuby の 2 倍呼ぶ理由を確かめて直す | 計数の名前の違いだった。CRuby の TracePoint は define_method のメソッドに受け手のクラス名を付ける（合計は同じ 8,000、2026-12-21） | T7 | 同上 | rejected/koruby-class-attr-double-read.md、trials/2026-12-20-koruby-railsbench-pgo §17 |
| compiled-method-container-call | compiled_method_container が koruby だけで呼ばれる理由を確かめて直す | CRuby でも無名クラスの名前で 4,000 回呼ばれていた（2026-12-21） | T7 | 同上 | rejected/koruby-compiled-method-container-call.md、trials/2026-12-20-koruby-railsbench-pgo §17 |

この節の外にも、前提が測り違いだった件がある（GC・メモリの boot-major-gc・ctx-cold-lines、C 拡張の kompat-ext-code-fetch）。ctx-cold-lines の基になった IBS の標本の「外れの回数」は、vm-mcache-tlb の試作で perf stat の見える量の約 10 倍と分かった（catalog の m5-mcache32-thp の caveats）。

### 却下の後、形を変えて採ったもの（「採用したもの」の部へ回した）

- binding 経由の eval が定義した本体を AOT で結ぶ案（rejected/koruby-binding-eval-bodies-aot.md）は 11/04 に user が「eval のを AOT するのはやりすぎ」と却下し、11/15 に「Eval は PGO かな」。P に記録があるときだけ結ぶ形（catalog の pg-eval-bodies-bind）で 12/23 に採った。
- Array#shift を items ヘッダの先頭オフセットで O(1) にする案（rejected/koruby-array-shift-items-offset.md）は全配列アクセスに加算が乗り配列系 +1〜9%（9/28）で却下。持ち主自身の view で先頭をずらす形（shipped/koruby-array-deque）で 11/17 に採った。
- 受け手なしの `send(:name, …)` を SD から直接呼ぶ案（rejected/koruby-selfsend-sd-direct.md、見積もりだけ）は、IC に入口ノードを載せる形（shipped/koruby-selfsend-ic-entry）で 12/10 に実装した（optcarrot PGO 1800 フレームの cycles −3.5%）。

## 予定のもの

railsbench で YJIT との差は、実行する命令の数ではなく、命令が届くのを待つ時間（フロントエンドの待ち、fe_lat）にある。koruby を全部焼いた形は YJIT より命令が少ない（1 反復 4,557〜4,569 M 対 4,744〜4,747 M）のに、fe_lat は 2,060 M 対 1,454 M で、cycles の差（約 600 M）とほぼ同じ大きさである（sp4、2026-12-21）。そこで、手の良し悪しは命令数で決めず、次の 2 つを指標にする。1 つは、飛んだ分岐（taken）の標本の 90% を覆うのに要る分岐の番地の数で、PGO 9,576〜9,588、YJIT 5,599〜5,608 である。いつも飛ぶ分岐は約 7〜8 千番地を越えると外れ始める（micro、sp4）ので、PGO はまだ境目の外にいる。もう 1 つは 1 リクエストで実行する SD（焼いた機械語）の量で、PGO 1,026 KB、YJIT の JIT コード 707 KB である（どれも sp4、2026-12-23）。railsbench の 1% 前後の時間の差は、今の測り方（sp4、8 round）では見分けられない。小さい手は 1 つずつ測らず、束ねて、番地の数・SD の量・飛んだ分岐の数と一緒に見る。

この部の読み方:
- 「期待」は記録にある見積もりを写したもので、ほとんどは「回数 × 1 回の節約」の上限である。上限は実際の効きより大きく出る（railsbench の round の記録では、1 案で 1% を超えると確かめられたものは無かった）。分母は、断りが無ければ railsbench の PGO の 1 反復（命令 4,561 M か、user cycles 3,863〜3,976 M）である。
- 「状態」は、未計測（数えただけ・案だけ）/ 計測中 / 裏取り済み / 保留 のどれか。
- 「前提が古い可能性」は、10〜11 月の案で、その後に入った変更で数字や前提が動いていそうなもの（確かめていない）。
- 12 月 15〜21 日の railsbench の案のうち、Ruby メソッド別の時間の差（trials の README §15・§17）を根拠にしたものは、後でサンプラが戻ったメソッドに時間を付けていたと分かった（下の計測の道具の節）。「帰属の誤りを含む可能性」と添えた。

### いま進めているもの

2026-12-24 朝の時点。どれも master には入っていない。

#### define_method のブロックの写しを SD に結ぶ
`$~` を正しく扱うため、define_method に渡したブロックは写し（node_bref_block を 1 枚はさんだ本体）を作って使う。この写しは store に SD があるのに結ばれず、解釈器で走っていた。理由は 2 つ重なっていた。写しを作った後に結ぶ処理が無かったことと、結んでも本体を C の関数の中から EVAL していたので SD の外だったことである。写しをブロック 1 つにつき 1 つにして作ったら結び、node_bref_block が本体を自分で実行する形に直した。速い道に分岐・書き込みは足していない。

- 期待: 見積もりなし（時間は測っていない）。記録の数字: railsbench の写しに入る回数 1 反復 10,357 → 0、解釈器の dispatch PGO 596,097 → 321,658、命令 AOT −1.8〜−7.4 M・PGO −12.2〜−18.8 M / 反復（手元、3 回）。AOT の差は走行の揺れ（3〜4 M）と同じくらい。
- 状態: 試作済み、全体テスト待ち（make test 全体・rubyspec・時間は未）
- 出典: trials/2026-12-20-koruby-railsbench-pgo/README.md §63（branch dm-bref、aa0ec8b33・cd320e2ce）、NEXT_ROUND.md「9 代目の順」

#### いつも飛んで外れる条件分岐を、固定の並びで素通りにする（7 件）
SD の中で飛ぶ条件分岐は 63% が外れ、その 92% は「その番地ではいつも飛ぶ」分岐である（PGO、sp4）。熱い道が飛ぶ側に並んでいるためで、地点によらず同じ側が多い行は、ソースの並べ替えか LIKELY で直せる。組み込みを直に呼ぶ地点の frame の扱い、ブロックつき入口の検査、respond_to? の cache、`when Klass` の cache、String の鍵の判定、最後の引数の印、empty? の 7 件を直した。分類の途中で、send_blk・call・send・simple_entry の出口は固定の並びでは直らない（地点ごとに向きが違う）と分かり、次の項に回した。

- 期待: 外れの減り（PGO 0.29〜0.96 M 回 / 反復）× 外れ 1 回 15〜25 cycles = 4〜24 M cycles = 0.1〜0.7%（記録の計算）。railsbench の ms は new が低い round が AOT 7 / 8・PGO 6 / 8 だが範囲が重なり、見分けられない。確かに減ったもの: 飛んだ分岐 PGO −3.7〜−5.1 M / 反復、taken の 90% を覆う番地 9,587 / 9,606 → 9,258 / 9,295、実行する SD 1,025 → 1,016 KB（方法の揺れ約 2% の中）（sp4、5〜8 round）。
- 状態: 計測済み、全体テスト待ち。String の鍵の判定（fbff83d84）は railsbench の標本で減っていなかったので 29bd073ae で戻した。残りは 6 件。
- 出典: README §64（br-fixed、base 2e41e433f）、NEXT_ROUND.md「9 代目の順」の表、ideas idea/koruby-send-call-ic-hit-arm-first（この案の send / call の部分は固定では直らなかった）

#### 地点ごとに向きが違う分岐に、profile の観測を 2 つ足す
node の本体の中の検査（呼び出しの IC が入口に当たるか、外側の変数の env が生きた frame か）は、地点ごとに向きが決まっているのに、ひな形の並びは 1 つなので片方の地点はいつも飛ぶ。元の案は、検査ごとに 2 bit の向きを P（集める走行の記録）に足し、焼くときに `__builtin_expect` にするもの（ASTro の 3 つめの観測）だった。生成器と P の形式が変わるので、今ある「地点の種類」（`@kind_profile`）に値を 2 つ足す小さい形にした。入口に一度も当たらない呼び出し（MISS）と、外側の変数の最初の env の種類（envk）である。あわせて `!=` に `==` と同じ型の種類を付けた。種類は operand なので SD は部分木で決まるままで、EVAL の本体も生成器も変えない。

- 期待: 上限 cycles の 0.25〜0.5%（DESIGN_branch_bits の計算だけ）。元の一般の形の見積もりは 1〜3%（上位 45 行で外れの約 75% を覆う、FABLE_REVIEW）。単独では ms の差は見えない見込みで、固定の並べ替えと束にして測る。micro（PGO、1 周の飛んだ分岐）: call 23 → 21、send_blk 36 → 35、外側の変数 9 → 7・22 → 15、`!=` の Symbol 18 → 4（命令 145 → 64）。optcarrot の SD の本数は 933 のまま。
- 状態: 試作中（railsbench は未計測）
- 出典: README §65（W58、2c08b0d06・4c6e0b092・7b5870c0f）、DESIGN_branch_bits.md、ideas idea/astro-profile-branch-bits・idea/koruby-lvar-outer-env-kind・idea/koruby-pg-site-arm-layout、カタログ fable-profile-branch-bits・fable-lvar-outer-env-kind

#### `!` の再定義の旗を、プログラム全体の 1 つからクラスごとにする
`c->bang_redefined` は、どこかのクラスに `!` が定義されると立ち、下りない。標準ライブラリの delegate.rb（Delegator#!）を読むので railsbench では常に立ち、全部の `!`（畳まれた `if !x` / `unless` も）が余分に 2 回飛ぶ。即値ならまず旗を見ずにひっくり返し、object のときだけクラスごとの覚え（`==` の korb_obj_eq_default_p と同じ仕組み）を見る形を考えている。CRuby も受け手のクラスのメソッドを見るので、Delegator の `!` はほかのクラスに響かない。

- 期待: 見積もりなし。記録にあるのは、この検査が SD の条件分岐の外れの 3.4%（§64、束で）であることと、その外れ全体が PGO の cycles の 1.8〜3.4%（§62、計算だけ）であること。
- 状態: 案（試作前）。即値にだけ届く `!` の旗（bang_imm_redefined）は別の作業（team 94 の w94c）で master に入った。それに載せる予定。同じ作りの旗 `eqq_defined_any`（どれかの特異クラスに `===` を定義しただけで立つ）も railsbench で立っているかを見る。
- 出典: NEXT_ROUND.md「lead の列の先頭（2026-12-24 2 時ごろ）」と「9 代目の計画」、README §64 段 1、ideas idea/koruby-if-not-fuse（`if !x` を 1 つの node にする別案）、カタログ fable-if-not-fuse

#### 渡すだけのメソッドの frame を作らない入口
`def get_header(name) = @env[name]` のように、必須の仮引数を同じ順でそのまま次の呼び出しに渡すだけのメソッドがある。railsbench で 1 反復 899,628 回入る。案は 2 つある。A は呼び元の地点で委譲を飛ばして先の先を呼ぶ形（P が要る）、B は委譲メソッドに frame を作らない短い入口を置く形（parse で決まり AOT にも効く）。B を先にする。backtrace は frame の link の上位 16 bit に「委譲メソッドの番号」を書いて保つ。A は call 命令の書き換え（1 つの call 命令 = 1 つの cache が前提）と合わない。

- 期待: 計算だけで 27〜40 M 命令 = PGO の 1 反復 4,506 M の 0.6〜0.9%（委譲 1 段は micro で 60 命令、そのうち 30〜45 が消えると置く）。単独では ms の差（約 1%）に届かない。A の上限は 1.17%（受け手が ivar の形だけなら 0.60%）、frame を譲る形は 0.1% 強（どちらも記録の見積もり）。上位の get_header・`[]`・set_header は内側が C の Hash#[] / []= なので、B が効くのは内側が Ruby のメソッドのときに限られる。
- 状態: 設計だけ。lead の返事は「まず数える」（内側が Ruby / attr_reader / C かの内訳）。止める条件: 内側が Ruby か attr_reader の回数が 20 万回 / 反復に届かず、C のときの減りも 1 回 20 命令に届かないとき。
- 出典: DESIGN_forwarder.md、README §51.1、ideas idea/koruby-call-forwarder-site-fuse（A）・idea/koruby-call-forwarder-tail-reuse、カタログ call-forwarder-site-fuse・call-forwarder-tail-reuse

#### rest やキーワードを取る呼び出しの専用の入口（5 件の束）
入口（引数の束縛を済ませて本体へ入る近道）は、固定引数・省略可能引数・一部のキーワードの形にしか無い。rest・`**opts`・キーワードを書いた呼び出しの先がキーワードを取らない形・new から initialize・super から rest の祖先、の 5 つは毎回汎用の束縛を通る（micro で 556〜1,653 命令 / 回、固定引数は 39〜142）。この 5 つに入口を作った。

- 期待: railsbench の命令は 5 件を合わせて PGO −25〜−31 M / 反復（−0.5〜−0.8%）、範囲は重ならない。ms は AOT・PGO とも範囲が重なり差が見えない（sp4、8 round）。1 件ずつの上限は 0.07〜0.48%（回数 × micro の差、手元）。
- 状態: 保留（2026-12-23、lead の判断）。道が 5 種類増え、review で 2 件の指摘が出た（rest の入口での割り込みで引数が壊れる件が new と super に広がる、固定引数の new が約 6〜15 命令増える）。branch aca43ce99 だけ残した。
- 見直す条件: rest / キーワードの多いほかのベンチで時間の効きが見えたら出し直す。
- 出典: README §55・§59・§62、ideas idea/koruby-call-blk-rest-opt-entry・idea/koruby-call-kwrest-entry・idea/koruby-call-kwsite-nokw-entry・idea/koruby-call-new-init-rest-kw-entry・idea/koruby-call-super-rest-kw-entry、カタログの同名 5 件

#### 正規表現を AOT で焼く
koruby の Regexp は astrogre（koruby の正規表現エンジン）の解釈器で走る。astrogre 自身はパターンを部分評価して焼けるので、Regexp を compile するときに SD を焼き、次の走行でそれに差し替える上限測定用の試作を作った。全パターン（約 1,500）を焼いた。途中で astrogre の AOT の焼きが壊れていたのを直した（master には入れていない）。

- 期待: 12/17 の時間の内訳からの上限は 0.8〜1.6%（補正後）。試作の実測は railsbench PGO(1) の ms 中央値 780 → 768（12 round 全部で速い）、命令 4,583 → 4,480 M / 反復（sp4）。ただし全パターンを焼いた上限の形の値。
- 状態: 計測中（効きは確かめた）。user の判断で最後に回す。
- 出典: ideas measuring/koruby-pg-regexp-aot、README §2.3・§2.4、trials/2026-12-16-koruby-pgo-attrib §9〜11、カタログ pg-regexp-aot・pg-regexp-aot-w3w4

### 呼び出し・引数

#### 共有の間接分岐を、熱い呼び元ごとに持つ
PGO で全部焼いても残る間接分岐の外れは、C ランタイムの少数の共有の地点に集まる。korb_invoke_method の間接 call は 73%、korb_block_yield は 52〜55%、korb_entry_call の間接 jmp は 53%、korb_send_blk_site は 41〜44% 外れる。1 つの番地を多くの呼び元が通り、呼び元ごとに行き先が違うためである。熱い呼び元ごとに写しを持たせれば、それぞれの地点では単相になる。C ランタイムの側で唯一まとまっている外れである。

- 期待: 上限 .text の間接 2.3〜2.9 M 回 × 20 cycles = 最大 60 M cycles（1.5%）。取れるのは呼び元ごとに単相になる分だけ（Fable の見積もり、sp4 の LBR から）。
- 状態: 未計測
- 出典: idea/koruby-shared-indirect-sites-replicate、FABLE_REVIEW §4、カタログ fable-shared-indirect-sites-replicate

#### ランタイムの中継関数を末尾呼び出しにして、ret の外れの連なりを減らす
SD の ret の外れは koruby 2.0 M 対 YJIT 0.8 M / 反復。外れた ret の 45% は直前にも外れた ret があり、連なって起きる。深い C の呼び出しから戻るときに戻り番地の予測器（RAS）が尽きる形と合う。korb_invoke_method・korb_dispatch_method・korb_send_impl_vis・korb_block_yield をできる所で jmp にし、C の呼び出しの深さを減らす。

- 期待: YJIT との差 1.2 M 回 × 20 cycles = 24 M（0.6%）、全部で 40 M（1.0%）（Fable の見積もり）。
- 状態: 未計測
- 出典: idea/koruby-trampoline-tail-call-ras、カタログ fable-trampoline-tail-call-ras

#### rest を流すだけのメソッドに、引数の数ごとの固定引数の本体を作る
`def x(...) = y.x(...)` や `def m(*) = super` は、入口で rest の Array を作り、流す地点でそれを slots に展開している（受け手つき 362 命令 / 回）。引数の数ごとの入口は今もあるので、流す地点を固定引数の send に書き換えた本体を付ければ、Array も展開も消えて固定引数の委譲（97 命令）と同じになる。Rails の delegate がこの形を多く作る。

- 期待: 上限 0.55%（`(...)` の委譲 9.5 万回 × 265 命令）。手元の計数では 72,531 回、上限 0.42%。
- 状態: 未計測。却下する条件: 流すだけの rest メソッドの呼び出しが 3 万回 / 反復に満たないとき、本体を k ごとに持つことで SD が増えて railsbench の命令キャッシュの外れが増えるとき。
- 出典: idea/koruby-call-fwd-argc-body、trials/2026-12-23-koruby-call-args-ideas/README.md、カタログ call-fwd-argc-body

#### rest の Array を、配列として使われる所まで作らない
rest の Array は 1 反復 23.1 万回作られ、62% は要素 0 である。rest の変数を読む node だけを「まだ配列でなければ作って置く」版にし、入口は余った引数を frame の予約した欄に置いて個数の印だけを書く。`*rest` で流す・`rest.size`・`rest[0]` は欄から直接読む。ほかのローカルの読みには検査を足さない。

- 期待: 上限 0.86%（23.1 万回 × 163〜180 命令）。外に出ない割合は未取得。
- 状態: 未計測。流すだけの形（上の案と、0 個のとき共有の空配列を置く案）で 8 割が消えるなら、この仕組みは重いので採らない。
- 出典: idea/koruby-call-rest-view-lazy、idea/koruby-pg-rest-array-elide（同じ回数からの同じ見積もり。1 件にまとめた）、カタログ call-rest-view-lazy

#### new・method_missing・super の汎用に落ちる道を、地点の IC の種類として足す
地点の IC（呼び出しのキャッシュ）が当たらず汎用の道に落ちる呼び出しを形ごとに数えると、new（受け手が String / Array / Hash の仲間で IC に NEW を入れない作り、62,167 回 / 反復）、method_missing（3.3 万回）、super の遅い道（3.6 万回）が上位だった。1 つの機構にはならないので、IC の種類を 3 つ足す形の束ねで見積もった。

- 期待: 合計約 1.8%（PGO 命令比）、実際は半分前後（0.9%）。個々には new 0.92%（plain 比、上限）・0.5% 前後（送りの段だけ）、method_missing 上限 0.49%、super 約 0.55%（いずれも記録の見積もり）。12/17 の補正後の new は 0.1% 未満、super は約 0.15%。
- 状態: 未計測
- 出典: idea/koruby-pg-meta-paths-ic-kinds・idea/koruby-pg-new-site-direct・idea/koruby-call-mm-site-entry・idea/koruby-pg-super-site-target、カタログ rb-generic-call-paths-w5w6・pg-new-site-direct・pg-super-site-target・call-mm-site-entry。食い違い: new の上限はカタログ（12/17）で 0.1% 未満、W5（12/20）で 0.92%。後の W5 の方は plain 比の上限。

#### キーワードを渡す地点に、呼び先の受け方との対応を焼く
キーワード引数を渡す呼び出しは、名前の並びを呼び先の宣言と突き合わせる汎用の束縛を通り、1 回 868 命令かかる。地点の名前の並びは静的で、呼び先が単相なら対応（どの名前がどの slot か、省略された既定値はどれか）は地点ごとに 1 つに決まる。P でその対応を記録し、焼いた地点は検査 1 回で直接置く。

- 期待: ≤0.78%（kw を渡す呼び出しの命令、plain 比の上限）
- 状態: 未計測
- 出典: idea/koruby-pg-kw-site-layout-baked、カタログ pg-kw-site-layout-baked・rb-generic-call-paths-w5w6

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| 名前なしの `&`・`...` のブロックも Proc にしない | `def m(a, &)`・`def m(...)`・splat つきの転送でも Proc を作らない | 未計測。1 万回 / 反復あたり 0.09〜0.22%（回数は未取得） | idea/koruby-call-blk-passthru-wide |
| 受け手なしのブロック転送に地点のキャッシュ | node_call_blkfwd に IC を持たせる | 未計測。1 万回 / 反復あたり 0.08% | idea/koruby-call-blkfwd-self-ic |
| `...` のキーワードを専用の欄で運ぶ | キーワードの Hash を rest の配列に入れない（1,731 命令 / 回） | 未計測。天井 0.39%、計数では上限 0.30% | idea/koruby-call-fwd-kwhash-slot |
| `**opts` を流すだけなら Hash を作り直さない | 受けた Hash をそのまま次へ | 未計測。1 万回 / 反復あたり 0.16〜0.29% | idea/koruby-call-kwrest-passthru |
| `opts = {}` の既定値を使われるまで作らない | 読み方を 2 版に分ける | 未計測。1 万回 / 反復あたり 0.015%（優先は低い） | idea/koruby-call-opt-default-lazy |
| 流れてくるキーワードの鍵の並びを焼く | P が見た鍵の並びと呼び先の置き場所 | 未計測。0.2〜0.35% | idea/koruby-call-pg-fwd-kwhash-keys |
| splat・ブロック転送の地点にも地点の種類を焼く | node_send / node_call 以外にも sh | 未計測。0.03〜0.07%（割合は仮定） | idea/koruby-call-pg-fwd-site-kind |
| 名前が変数の `send(name, ...)` に P の名前を焼く | 地点で名前が 1 つなら普通の IC で呼ぶ | 未計測。天井 0.28% | idea/koruby-call-pg-send-name-kind |
| `m(x, *rest)` の中間の Array を作らない | 前の引数を直接並べる | 未計測。1 万回 / 反復あたり 0.04% | idea/koruby-call-presplat-direct-stage |
| 流すだけの rest が 0 個なら共有の空配列 | 凍結した空配列を置く | 未計測。上限 0.29% | idea/koruby-call-rest-passthru-empty |
| `recv.m(*a)` も SD の中で入口へ | 受け手なしと同じ `ic->ekey` の検査 | 未計測。0.15% | idea/koruby-call-send-splat-entry-hit |
| キーワードを省いた呼び出しの入口（kw0） | `def m(a, k: 1)` を `m(x)` で | 未計測。0.1〜0.3%。前提が古い可能性（その後キーワードの入口が増えた） | idea/koruby-kw0-entry |
| attr_writer の地点でその場で ivar に書く | sh に書き込み側を足す | 見積もりなし（前例: attr 読みの地点 81 → 65 命令） | idea/koruby-pg-attr-writer-site、カタログ pg-attr-writer-site |
| respond_to?(:x) の答えを地点の IC に持つ | 2-way の表を引かずに比較 1 回 | 未計測。0.06〜0.10% | idea/koruby-pg-respond-to-site-answer、カタログ同名 |
| respond_to? の答えをクラスと世代で覚える | 同上の runtime 版 | 未計測。0.3%（11.4 M） | idea/koruby-respond-to-cache |
| Math.sqrt などクラス受け手の C メソッドを SD から直接 | korb_send_cfunc_hit を直接 | 未計測。nbody で 1.5% 程度。前提が古い可能性 | idea/koruby-pg-cfunc-class-recv、カタログ pg-cfunc-class-recv |
| 呼び先が決まった地点で型と値を境界の向こうへ | 戻り値の型・引数の型の組・ブロックごとの特殊化 | (1) は 0.44% 以下で見送り、(2)(3) は未計測 | idea/koruby-pg-callee-cross-boundary、カタログ同名 |
| 呼び先 SD の入口を先に prefetch | IC の呼び先の番地を数 node 前に | 入口 64 B の 263 M（6.7%）などの一部。後に、余裕が 50 cycles 以上ある呼び出しは 7〜20% しか無いと分かった | idea/koruby-callee-code-prefetch、カタログ rb-heap-miss-node-ic-w23w24 |
| super の行き先が組み込みでもキャッシュに載せる | BUILTIN も地点のキャッシュへ | 未計測。0.16% | idea/koruby-super-builtin-cache |
| is_a? の答えを地点で覚える | 1 回 24 命令 + 枠 31 | 見積もりのみ（11/05）。前提が古い可能性 | idea/koruby-isa-site-memo |
| is_a? をクラスごとの祖先の配列で | CRuby 3.2 以降と同じ形 | 未計測。0.6%（24 M） | idea/koruby-class-superclass-vector |
| SDI の equal? の呼び出し枠を省く | 見出し 3 + 積み上げ 2 | 約 5 命令 / 回（11/05）。前提が古い可能性 | idea/koruby-sdi-frame-skip |
| Thread.current を地点から直接 | SDI にする | 未計測。0.36% | idea/koruby-thread-current-direct |
| 祖先の並びを iclass の鎖で持つ | DFS で並べ直さない | 設計のみ、見積もりなし | idea/koruby-mro-iclass-chain |
| guard と並べ済みの send の 2 つを持つ node | node_send_pg の代わり | micro で 1 命令 / send 減、時間は未計測。保留（構造の理由） | カタログ send-guard |
| new の initialize の入口（省略可能引数・zsuper） | F11 を広げる | 記録の数字なし。台帳は ready だが commit は master に無い（未確認） | ready/koruby-new-init-opt-entry |

### ブロック・yield

#### Proc#call の地点で、単相の本体の SD を直接呼ぶ
Proc#call は 1 反復 16.4 万回（地点の呼び出し 10.19 万、Hash の default proc 5.09 万）で、1 回 386 命令かかる（CRuby 433）。同じ koruby の yield は約 20 命令。P で地点の受け手が Proc で本体が単相なら、本体の SD を直接呼ぶ入口にする。

- 期待: 10.19 万回 × (386 − 20) = 37 M = 0.8% は過大で、実際は半分以下の見込み（Proc の env を持つ以上、床は 20 より上）。
- 状態: 未計測。先に `&b` を受けて `b.call` するだけなら Proc を作らない案（PG 不要）を試すのがよい、と書かれている。
- 出典: idea/koruby-pg-proc-call-site-direct

#### ブロック付きの send にも地点の種類を焼き、C のイテレータを SD から直接呼ぶ
地点の種類（attr_reader / Ruby の入口 / C メソッド）を焼くのは node_send と node_call だけで、ブロック付きの node_send_blk には無い。railsbench の node_send_blk の行き先は 604,600 回のうち C のブロックメソッドが 435,464 回で、毎回 Ruby の入口の検査で外れてから共有の korb_send_blk_site へ行く。C メソッドの地点から直接呼ぶ形（railsbench −1.5〜1.7% だった手）をブロック付きにも広げる。

- 期待: 上限 命令の 0.12〜0.6%（約 5.4 M 命令〜）、外れの 4 行で 7.1〜11.2 M cycles（0.18〜0.29%）
- 状態: 保留（W41）。案の基準は満たすが、上限が sp4 の round の幅より小さく単独では判定できない。試作していない。
- 出典: idea/koruby-pg-send-blk-site-kind、カタログ pg-send-blk-site-kind

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| `def m(&blk)` の blk を渡す・呼ぶだけなら Proc にしない | CRuby の Feature #14045 と同じ | 未計測。確保 4.7 万個 / 反復（0.1〜0.2%） | idea/koruby-blockparam-lazy-proc |
| `b.call` などの受け手のときも Proc を作らない | kp_blk_passthru を call / yield / === へ | 未計測。前提が古い可能性（10/22、上の案と重なる） | idea/koruby-blkparam-proxy-call |
| 組み込みのループでブロックの形を 1 回だけ読む | times / each / inject の C ループ | saruby で mb_times 211 → 150 命令 / 回（koruby は 144）。koruby の見積もりなし | idea/koruby-builtin-block-loop-shape-once |
| yield の地点で単相のブロック本体を直接 call | 間接 call を直接に | 未計測。≤0.3%（予測ミスの超過分全部で 0.8%） | idea/koruby-pg-yield-block-link、カタログ同名 |
| ブロックを展開するかを P の周回数と走った node の数で | 32 node の固定の上限の代わり | 見積もりなし（optcarrot の熱いブロックは 148 node、railsbench の C イテレータは平均 1.3 要素） | idea/koruby-pg-blk-inline-by-trip-and-hot-nodes、カタログ同名 |
| 外に逃げない lambda literal を heap に置かない | Callbacks::Filters::Before#call の 19,970 個 / 反復 | 未計測。0.1%（推測） | idea/koruby-lambda-literal-nonescape |
| Enumerator#next を Fiber なしで | Array / Range の each に pos を持たせる | saruby で 437〜453 → 26.7〜27.2 ms。koruby の見積もりなし | idea/koruby-enum-next-without-fiber |
| その場で消費される Enumerator を作らない | Enumerator.new / to_enum を直接回す | 未計測。0.8%（31 M）、帰属の誤りを含む可能性 | idea/koruby-enumerator-internal-consume |

### インスタンス変数・inline cache

#### ivar の側表（KorbObject でない物の ivar）の引きを軽くする
koruby の ivar の束は 84 M cycles で CRuby の 40 M の約 2 倍（+44 M）。korb_ivar_get_alt は IPC 0.63 と遅く、korb_wtab_find は 1 反復 273k 回呼ばれる。String / Array などのサブクラス（SafeBuffer の `@html_safe` が 21k）の ivar が側表の hash を引いている、という仮説。

- 期待: 1.1%（CRuby との差 44 M cycles）。W10 の数え直しで側表は PGO 命令の約 0.65%（30 M）。
- 状態: 未計測
- 出典: idea/koruby-ivar-alt-wtab-lookups、カタログ rb-outside-pgo-causes-w10、関連 idea/koruby-pg-ivar-site-self-kind

#### 熱い IC だけを、P の回数順の密な表に移す
malloc の領域の L1d 外れの約 6 割は AST の node の block で、node の中の offset で分けるとその 75% が IC の欄だった（railsbench、sp4）。node は約 280 MB に散っている。熱い本体の node が持つ IC だけを、焼いて結ぶ（織り込む）ときに密な表へ移し、SD はその番地を読む。node 自体は動かさない。

- 期待: [heap] の外れの差のうち IC の分（未測）。外枠は load_not_complete の差 360〜380 M（9%、frontend の待ちと重なる）。
- 状態: 未計測。IC の熱い欄を 1 つの 64 B 行に並べる小さい案は、1 行の node と 2 行の node の外れに差が見えず（−4〜+1%、誤差 5〜6% より小さい）保留になった。
- 出典: idea/koruby-hot-ic-dense-table、idea/koruby-node-ic-hot-fields-one-line、カタログ rb-heap-miss-node-ic-w23w24・rb-ic-line-split-w25

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| attr_reader の本体の SD の IC が shape で外れ続ける件 | 本体の IC を多相に | 未計測。0.3〜0.5% | idea/koruby-attr-reader-body-poly-ic、カタログ fable-attr-reader-body-poly-ic |
| ivar 読みの焼いた shape を回数順に | P の shape 4 個の並び | 未計測。0.09〜0.14% | idea/koruby-pg-ivar-get-shape-hot-first、カタログ同名 |
| ivar の地点に self の種類を焼く | 普通の物 / クラス / 側表の物 | 未計測。0.03〜0.06%（上限 0.65%） | idea/koruby-pg-ivar-site-self-kind、カタログ同名 |
| ivar の遷移の判定を 1 本の分岐に | ivar_set_H の tr を種類で焼く | 未計測。0.2〜0.3%。m7（ivar_set の並び、master にある）で一部が済んだ可能性 | idea/koruby-ivar-set-tr-kind-baked |
| ivar の store でヒープの物の検査を先に | write barrier の前後の 2 本の分岐 | 未計測。0.25〜0.4%。m7 で済んだ可能性 | idea/koruby-ivar-store-holder-check-first |
| node_ivar_arith の遅い道もキャッシュで書く | korb_ivar_set を名前で探さない | 未計測。前提が古い可能性（11/09、その後 FLOLEAF で遅い道が変わった） | idea/koruby-ivar-arith-slow-cached-set |
| IC をコードの近くに置く | node の中の IC の load の外れ（40%） | 見積もりの方法のみ（10/07）。前提が古い可能性 | idea/koruby-ic-near-code |
| IC を node の外へ | ekey / body / fid などを node から出す | 見積もりなし（11/12、L2 外れ 22%）。前提が古い可能性 | idea/koruby-ic-out-of-node |
| method table の slot の外れを数える | korb_class_find_method の地点と表の形 | 0.3〜1%（推測） | idea/koruby-method-table-slot-miss |
| IsolatedExecutionState.[] を YJIT 並みに | Thread.current と Thread の ivar | 未計測。1.5%（57.7 M）、帰属の誤りを含む可能性 | idea/koruby-isolated-state-thread-ivar |

### 分岐・コードの配置

#### SD 関数の先頭 64 B だけを密な領域に置く
railsbench PGO で SD の入口 16 B は cycles の 6.6%（約 255 M）。入口の fetch の 36.6〜37.2% が L1i で外れ、SD の残り（21.5%）より偏る。先頭 64 B だけを別の密な領域に置けば L2 に残りやすくなるかもしれない。熱い行は全部で 1.16 MB あり L2 より大きいので、配置だけで全部は載らない。

- 期待: 約 2% 以下（見積もり、未計測）。先頭と本体の分離で jump と分岐予測の地点が増えうる。
- 状態: 未計測。前例の rejected/koruby-ld-hot-pack は −0.16%。入口の Lat が cycles の 24〜68% しか説明しないので、残りが BTB・op cache なら効かない。
- 出典: idea/koruby-sd-entry-block-dense、カタログ rb-entry-stall-spread-w11w12

#### 外れ・例外の道を cold にして、冷たい区画へ出す
SD の .o は .text.unlikely が 0 バイトで、外れ・例外の道が当たりの道の間に挟まっていた。SD の中から呼ぶ外れ・例外の関数（25 関数）を cold と宣言すると、railsbench の走行全体で PGO cycles −0.6〜−1.3% だった。ところが冷たい部分を別の区画に置くと悪化し、railsbench がよく通る 4 種を外した版でも区画の効きは揺れと区別できなかった。P で一度も走らなかった子の呼び出しを cold・noinline にする形（COLDARM）は micro で −6% だったが、optcarrot は op cache の外れが 1.6 倍に増えた。

- 期待: 記録の数字は railsbench PGO cycles −0.57〜−0.97%（F27）、区画は揺れ（1.4%）の中。COLDARM は micro cycles −6.2%、optcarrot fps 446.1 → 441.9（sp4）、railsbench は途中で止めて数字が無い。
- 状態: 保留。cold の宣言（KORB_SD_COLD）は master のコードにある。区画の分離と COLDARM は入っていない。インスタンスの当たりしか見なかった地点の外れ側を cold にする形（SENDN）も、ivar の micro で 31.82 → 27.68 cycles / 呼び出しだったが railsbench の A/B は誤って止めて結論が無い。
- 見直す条件: railsbench で COLDARM の数字を取る。
- 出典: measuring/koruby-sd-cold-calls・measuring/koruby-ld-cold-split、カタログ f27-cold-declare・cold-arm・sendn-inst-cold-miss、trials/2026-11-07-koruby-pgo §20.38〜40・§20.58、trials/2026-12-16-koruby-pgo-cold-arm

#### SD を -ftracer で焼く
inline された子の戻りは親の続きに合流するので、戻りが複数ある node では片方しか素通りにできない。gcc の `-ftracer`（tail duplication）は合流の先を複製して熱い道を 1 本にする。SD の中の jmp は 1,199 番地・taken の 10%。焼きの flag だけで試せる。

- 期待: 不明（0〜1%）。大きさは増える。確率で道を選ぶので、腕の向き（m8）の後の方が効く見込み。
- 状態: 未計測
- 出典: idea/koruby-sd-ftracer-superblock、カタログ fable-sd-ftracer-superblock

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| 地点ごとに観測した腕を素通りに並べる | 地点の IC の状態で LIKELY 側を選んだ SD | 未計測。上限 2.7〜4.6%（fe_lat の当てはめ）、カタログでは 0.3%。上の「観測を 2 つ足す」の元の案の 1 つ | idea/koruby-pg-site-arm-layout、カタログ pg-site-arm-layout |
| `if !x`・`unless` を腕を入れ替えた 1 つの node に | opt_not_H の分岐を 1 本に | 未計測。0.1〜0.17% + 命令の減り | idea/koruby-if-not-fuse、カタログ fable-if-not-fuse |
| when の値の種類で caseeq の node を分ける | 型の順の検査を 1 本に。Symbol / nil / true / false の when をその場で | 未計測。0.17〜0.27% | measuring/koruby-caseeq-imm-inline、カタログ fable-caseeq-when-kind-static |
| korb_splat_spread の switch を引数の数で焼く | 地点の n を kind slot で | 未計測。0.06〜0.1% | idea/koruby-splat-argc-kind、カタログ fable-splat-argc-kind |
| node_send / node_call の IC 当たりの腕を先頭に | 地点の種類ごとに | 未計測。0.2〜0.35%。W57 で固定の並びでは直らないと分かり、上の MISS の観測に回った | idea/koruby-send-call-ic-hit-arm-first、カタログ同名 |
| `&blk` の入口でブロックの渡され方を焼く | node_blkparam の 1〜3 本の飛び | 未計測。0.04〜0.07%。W57 では命令が増えて外した | idea/koruby-pg-blkparam-kind、カタログ同名 |
| メソッドの入口に戻り方の種類を焼く | RETURN だけの本体の出口を素通りに | 未計測。0.08〜0.13%。W57 の固定版は命令 +1 で外した | idea/koruby-pg-entry-exit-kind、カタログ同名 |
| `== != []= <<` で P の型の腕を先頭に | `[]` と同じ形 | 未計測。0.06〜0.10%。`!=` の分は上の試作に入った | idea/koruby-pg-ty-kind-arm-order、カタログ同名 |
| m8 の向きを付ける比の境目を振る | 8 倍を 2・4・16・無限大に | 0.03〜0.05%、K=2 でも 1 ms 未満の見込み。保留（8 のまま） | idea/koruby-pg-arm-ratio-threshold、カタログ同名 |
| node.h の小さな述語 4 つを飛ばない形に | 「A かつ B」を mask 1 回に | 0.10〜0.17%。保留（micro で飛ぶ分岐が減らなかった） | idea/koruby-pg-small-predicates-straight、カタログ同名 |
| ループの 2 回目の検査を消す | 焼いたループの条件分岐 10 本のうち 2 本 | 見積もりなし（5.0 cycles を 4.0 近くへ）。前提が古い可能性（11/09） | idea/koruby-loop-branch-recheck |
| SD を -falign-functions=64 で焼く | 入口を行の頭に | optcarrot fps 444.9 → 448.8、railsbench は差なし（sp4）。master に入れる提案はしない | measuring/koruby-sd-align-functions-64、カタログ sd-align-functions-64 |
| pool に 64 B 揃えで詰めて配置の揺れを減らす | 16 B 詰めをやめる | 見積もりなし（A/B の揺れ ±2〜9% を減らす目的）。前提が古い可能性 | idea/astro-sd-pool-align-for-stable-layout |
| SD を gcc のジャンプスレッディング上限を上げて焼く | 当たり側に続きを複製 | optcarrot で命令 −3.1% / フレーム、cycles ±0 | measuring/koruby-sd-jump-threading-params |
| ランタイムの熱い関数を連続して並べる | 390 ページを約 68 ページに | 0.2%（iTLB の分だけ、見積もり） | idea/koruby-runtime-hot-text-order |
| 実行プロファイルで SD を焼き直す | -fprofile-use で op/*.o を | railsbench cycles −7.9%、時間 −7%（10/07、学習と同じ入力）。gcc の PGO に当たるので「採用しなかったもの」の扱い | measuring/koruby-sd-profile-guided-layout |

### 生成コードの大きさ・共有

#### SD 関数の callee-saved の退避をやめる
SD 関数の入口 / 出口（push 3〜6 本、sub、pop、ret）は railsbench で SD の ops の 12.8%、全命令の 3.0%（183 M / 反復）だった。YJIT の生成コードには無い。SD どうしの呼び出しは直接 call になった（acct48）ので、SD の間だけ別の呼び出し規約にできる余地がある。

- 期待: 見積もりなし（記録の数字は全命令の 3.0%、10/10）。子呼び出しが多い本体では、call ごとの spill / reload で逆に命令が増える。gcc の no_callee_saved_registers は rbp を壊す誤コンパイルがある（memory の記録）。
- 状態: 未計測。前提が古い可能性（10/10 の数字。その後 SD の量は 1,435 → 1,060 KB に減った）。
- 見直す条件: micro で「子呼び出し k 個の本体」を k = 0, 1, 3, 6 で測り、railsbench の本体あたりの call 数（約 14 / SD）に掛けて正になるときだけ進める。
- 出典: idea/koruby-sd-no-callee-saved

#### 構造ハッシュから flink を外す
60 種類の node が持つ flink（行と、呼び元の base までの距離）は、pool mode では穴として焼かれ、焼いたコードに値は入らない。それなのに構造ハッシュは flink を混ぜるので、行か深さが違うだけの同じ形の部分木が別の SD になる。穴として出す 15 ノード（@framehdr）だけハッシュから外せば SD の数が減る。SD は部分木で決まるという原則の中で、焼いたコードに入らない値はハッシュに入れなくてよい、という整理である。

- 期待: 見積もりなし。記録の数字: SD の数 rubykon 391 → 373、ruby-json 434 → 398、DOOM 598 → 590（checksum は同じ）。命令数は同じ（±0.004%）、cycles は rubykon で +1〜6%（5 回とも高い）・ruby-json で −1%（sp3、配置の差と見るが未確認）。
- 状態: 計測中（11/27 に見送り。「落ちない」と言えないので入れない）
- 見直す条件: sp4 で配置を揃えて cycles に差が無いと確かめられたとき、SD の数が効く場面（焼きの時間・I-cache）で得が測れたとき。
- 出典: measuring/koruby-flink-out-of-hash

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| 定数の operand だけが違う SD を 1 本に畳む | operand は node から読む | 見積もりなし（取り込み待ちの一部）、帰属の誤りを含む可能性 | idea/koruby-sd-dedupe-modulo-operands |
| patch SD の node の番地も穴に | load 時の定数 | 見積もりなし（n を読む 69 本の回数を先に見る） | idea/astro-patch-sd-node-as-hole |
| 穴の読みを枝ごとに | 外れ側専用の穴を当たりの道で読まない | 見積もりなし（全ノードに効く見込み） | astrogen-sinkable-holes（astrogen- で始まる。範囲の外だが同じ筋なので載せた） |
| @children 形の DISPATCH を個数で展開 | super_arity +3.65% の取り戻し | 見積もりなし（interp だけ） | astrogen-children-dispatch-unroll（同上） |
| SD の汎用処理をバイナリの 1 本に共有 | korb_sdi_klass の外側 | railsbench −1.0%（cycles −1.1%、10/08）。後継の「外れ側を共有の関数に」は master にある | measuring/koruby-sd-share-generic-helpers |
| SDI の直接呼び出しを外に出す | SD を細く | protoboeuf −9.5%・erubi-rails −2.8%、lee +2.3%・hexapdf +0.8%、railsbench ±0。保留 | measuring/koruby-sdi-direct-outline |
| 退避用セルへの写しをやめて局所変数のセルを渡す | korb_ref の子が lget のとき | ucm のループで命令 31.1 → 27.1 / 周、cycles 5.05 → 5.06 で動かず | measuring/koruby-lref-local-cell-ref |
| DISPATCH を末尾呼び出しに保つ | SRA が末尾呼び出しを妨げる件 | 速さの見積もりなし（約 15〜17 万文の本体で SEGV する件の直し）。採否は user に確認中 | measuring/koruby-dispatch-no-tree-sra |

### 数値・比較

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| Float の + - * と比較を node に戻す | generic にある Float を node へ | 見積もりなし（div を外に出したら floatcalc +21% だった）。SD は大きくなる。前提が古い可能性 | idea/koruby-arith-float-in-node |
| Float だけの式の木を、途中を箱に入れずに | `a * b + c * d` を double のまま | 見積もりなし（前例 nbody 23 → 16 ms、AOT / PGO(1)） | idea/koruby-pg-float-expr-unboxed、カタログ同名 |
| 静的解析で型ヒントを作る | Prism の上の小さい解析器 | 数値系 5 本で命令 −10.4〜−46.0%（手元、ヒント 0 比）。保留（user「先に PGO で十分に効果を出してから」） | measuring/koruby-static-tyhints、カタログ static-tyhints |

### String・Symbol

#### 動的な intern を呼び元ごとに覚える
korb_intern_enc は 1 反復 116.5k 回（plain）呼ばれ、呼び元ごとの違う文字列は 1〜11 個しかない。1 回 361 命令（micro）。to_sym・send(String)・const_get などの地点に 1 要素の cache を置く。

- 期待: 42 M 命令 = 0.9%、memcmp は残るので消せるのは半分前後（約 0.4%）。to_sym・send・const_get の 55k × 361〜489 = 約 22 M = 0.5% のうち、1 要素の cache で消えるのは多くて 1/3。
- 状態: 未計測
- 出典: idea/koruby-intern-dynamic-memo

#### 凍結文字列の hash 値を物に持たせる
Hash の探索・設定のたびに文字列の hash を計算し直している。fstring は中身が変わらないので、値を持たせれば 2 回目から読むだけになる。railsbench は文字列の鍵の Hash（Rack の env など）をよく引く。

- 期待: 上限 79 万回 × 1 回の hash（20〜40 命令の見当、未測）= 16〜31 M 命令（0.35〜0.7%）
- 状態: 未計測
- 出典: idea/koruby-string-hash-cache

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| 部分文字列を共有にする | str[i..]・byteslice をコピーしない | 見積もりなし（graphql が CRuby の 12 倍だった）。前提が古い可能性（9/30、その後 strscan の C 化などが入った） | idea/koruby-cow-substring |
| `"#{x}"` の部品を一時の String にしない | Symbol / nil / true / false | 未計測。上限 0.26% | idea/koruby-dstr-no-temp-parts |
| defined? の結果を種類ごとの定数で | fstring 表を引かない | 未計測。0.55% | idea/koruby-defined-ivar-static-string |
| 文字列の鍵を全部 fstring の表に | 256 件の小さな表をやめる | 未計測 | idea/koruby-hash-string-keys-all-fstring |
| 組み込みの中の korb_intern を VM のキャッシュに | Time で命令 −37% だった形を他へ | 見積もりなし。前提が古い可能性（9/27） | idea/koruby-intern-in-hot-builtins |
| SafeBuffer 1 個 555 byte を CRuby 並みに | String の子クラスの大きさ | 0.3% 前後（推測）、帰属の誤りを含む可能性 | idea/koruby-safebuffer-object-size |
| String#size の 7 bit の近道を SDI に | 正しさは確認済み | 測るベンチが無い | idea/koruby-sdi-strsize-7bit |
| unpack1(fmt, offset:) を C で受ける | prism の polyfill を通さない | 0.1%（1,000 cycles なら） | idea/koruby-unpack1-offset-kw |

### Array・Hash・Range

#### Hash の探索で、鍵がポインタで一致する場合を先に見る
小さい Hash の線形走査で、hash 計算・内容比較の前に「同じ物か」を見る。railsbench の Hash#[] は 1 回 koruby AOT 324〜347 命令、YJIT 167〜175 命令。

- 期待: 上限 Hash#[] の差 157 命令 × 102 万回 = 160 M 命令（3.5%）。ポインタ一致で str_eq_bytes を飛ばす分だけなら約 38 万回 × 70 = 27 M 命令（0.6%）。
- 状態: 未計測
- 出典: idea/koruby-hash-aref-identity-first、カタログ rb-upper-bound-rounds-w7w8

#### Rack::Request::Env の get_header / fetch_header / set_header を YJIT 並みに
大きい env の Hash を文字列の鍵で引く 3 メソッドが、koruby 92.5 / 58.6 / 56.5 M 対 YJIT 38.3 / 12.8 / 12.3 M cycles / 反復だった。後の計数では 20.6 万回 / 反復、1 回 koruby 449 対 YJIT 186 cycles、自分の時間の葉は korb_hash_find・korb_value_hash_d・korb_aref_hash で 36〜37%。

- 期待: 3 メソッドの差 144 M（3.7%）→ 追記で上限 54 M（1.4%）。帰属の誤りを含む可能性（同じ節のメソッド別の差を根拠にした rack-headers-lookup は却下された）。
- 状態: 未計測。上の 2 つの案（ポインタ一致・hash の保持）と中身が重なる。渡すだけのメソッドの入口（進めているもの）の上位も get_header である。
- 出典: idea/koruby-rack-env-header-access、カタログ rb-method-sampler-attribution

#### Symbol だけを鍵に持つ小さな Hash を shape で持つ
オプションの Hash・キーワード引数の Hash・`{a: 1, b: 2}` のリテラルを、オブジェクトの ivar と同じ shape（鍵の並びの木）＋値の配列で持つ。`h[:key]` / `h[:key] = v` の地点は inline cache に shape と添字を持つ。user の案。

- 期待: 見積もりなし（railsbench の opt_aset は 69% が Hash、という前の計数だけ）
- 状態: 未計測。覆る条件: 最初の計数で該当する参照・代入が 1 反復の命令の 1% に届かないとき、または Hash の一般の操作（each・merge・==）が遅くなるとき。
- 出典: idea/koruby-hash-shape-symbol-keys

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| Array#clear をまとめて | 要素ごとの ARO_STORE(nil) をやめる | 未実装。optcarrot の PGO cycles の 0.82%（1 フレームに 61,440 要素） | idea/koruby-ary-clear-bulk |
| korb_aref_body / aset_body を受け手の型で SD に畳む | SD の外に残る地点 | 上限 24.2 M（0.6%） | idea/koruby-aref-aset-body-direct |
| 利用者の #hash を CRuby より多く呼ばない | 索引の作り直しなど | 0.05% 前後 | idea/koruby-hash-calls-user-hash-more |
| KorbHash の滅多に使わない欄を別に | 1 個を小さく | 23 MB / 反復の書き込み、0.5% 以下の見込み | idea/koruby-hash-header-slim |
| CRuby より多い Array の確保を消す | 1 反復 42 万個多い | 1% 前後（推測）、帰属の誤りを含む可能性 | idea/koruby-extra-arrays-vs-cruby |
| 多重代入の右辺の Array を作らない | 式の値を使わない位置で | 上限 0.06% + 確保の減り（12/21）。11/09 の同じ案を 1 件にまとめた | idea/koruby-massign-no-rhs-array・idea/koruby-masgn-no-array |
| WeakKeyMap の操作を C の組み込みに | 引数の Array を作らない | 0.1% 前後 | idea/koruby-weakkeymap-native |

### 正規表現

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| 正規表現を AOT で焼く | 上の「進めているもの」 | railsbench ms 780 → 768 | measuring/koruby-pg-regexp-aot |
| $~ を後で読まないメソッドの =~ は $~ を書かない | match? 相当に | 上限 0.35〜0.49% + 0.09% + 確保の減り | idea/koruby-dead-backref-elide |
| MatchData の captures を Array で持たない | 位置の配列だけ | 上限 0.06% + 確保の減り | idea/koruby-matchdata-no-captures-array |
| strscan の MatchData を使い回す | 当たり 1 回の確保を省く | ruby-json −4〜5%（見積もり、11/15）。前提が古い可能性（strscan の C 化の後） | idea/koruby-strscan-matchdata-reuse |
| `$~` をメソッドの frame に持たせる | 呼んだメソッドのマッチが呼び元を壊す件（互換） | 上限 0.35〜0.49%（命令）。cycles の見積もり 0.88% は 4〜25 倍過大と分かった方法なので使わない。前提が古い可能性（9/21） | idea/koruby-backref-frame-local |

### 定数・グローバル変数

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| `M1::M2::C` を外側の node で 1 回だけ確かめる | 段ごとの検査をやめる | 見積もりのみ（YJIT より約 +63 命令）、着手しない | idea/koruby-const-path-whole-cache |

### 例外・backtrace

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| 例外が起きない begin の固定費を消す | koruby 80 / 103 命令、CRuby 26 / 0 | 0.56〜0.72%（plain のみ、PGO での値は未取得） | idea/koruby-begin-node-no-raise-cost |
| ensure の固定費 | CRuby より重ければ削る | 0.1%（推測）、帰属の誤りを含む可能性 | idea/koruby-ensure-fixed-cost |

### GC・メモリ

#### minor GC の weak の表は若い entry だけ歩く
railsbench の 1 反復は minor GC が約 30 回で、コピーするのは 1.5 MB（確保 244 MB の 0.6%）だけである。1 回 0.71 ms の大半は copy でなく weak の表の全 entry の走査で、minor の時間の 68〜72% を占める。古い世代しか指さない entry を歩く無駄が 1 反復 14.9〜15.6 ms ある。minor では若い entry だけを歩く。

- 期待: 1.1〜1.2%（ループの関数の自分の cycles）。W10 の数え直しで plain の 1 反復の 0.8〜0.9%。
- 状態: 未計測。若い entry だけを歩くための印が表にあるかは読んでいない。
- 出典: idea/koruby-gc-minor-weak-walk-young-only、カタログ rb-outside-pgo-causes-w10

#### 一時の確保をまとめて省く
1 反復の割り当ては 3.93 M 個（alloc と GC は PGO の 123 M cycles = 3.1%）。省けそうな rest 配列 244k・Proc+Env 186k・キーワードの Hash 約 34k・korb_close_ret の VALUE_ARRAY 48.5k で全体の 12〜15% になる。個々の案（rest・Proc・lambda）の束ねの見積もり。

- 期待: 上限 123 M × 0.15 = 18 M cycles
- 状態: 未計測
- 出典: idea/koruby-pg-temp-alloc-elide

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| Rails 向けに copy_gen（世代別）を既定に | 既定の copy は毎回 full | 上限は GC の 3.4%。前提が古い可能性（10/29） | idea/koruby-copy-gen-for-rails |
| 若い領域に上限を付ける | 1 GB まで伸びる | 見積もりなし（splay 1.80 GB 対 CRuby 244 MB、RSS の話） | idea/koruby-young-gen-cap |
| 古い領域の写し元のページを返す | 片面が生き残りの約 3 倍 | 見積もりなし（RSS の話） | idea/koruby-tenured-release-from |
| KorbProc の滅多に使わない欄を別に | 1 個を小さく | 9.5 MB / 反復の書き込み（効きは未測） | idea/koruby-proc-header-slim |
| C stack の L1d 外れ（YJIT の 3 倍強）を数える | C の frame の大きさと深さ | 見積もりなし（15 対 4.5 M / 反復） | idea/koruby-c-stack-data-miss |

### frame・slots

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| 渡すだけのメソッドの frame を作らない | 上の「進めているもの」 | 0.6〜0.9%（計算だけ） | DESIGN_forwarder.md |
| 葉のメソッドの入口を軽く | EP 書き 1 + high water 3 + 割り込み 3 | 上限 0.2〜0.35%（high water を省けなければ 0.1〜0.2%） | idea/koruby-leaf-entry-diet |
| 割り込みの検査を entry_limit に畳む | 2 つの検査を 1 つに | 見積もりなし | idea/koruby-irq-check-into-entry-limit |

frame を積む費用そのものは分解済みで、frame の欄の中身は命令の 1.9〜2.7% しかなく、欄を削る案はどれも 0.5% 以下なので追わない（カタログ rb-frame-cost-w9）。

### code store・焼き・ローダ

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| 呼び出しの call 命令を実行時に書き換える仕組み（acct48）を残すか | 既定で動いている実験の扱い | 無しにすると railsbench AOT +4.2〜+6.1%、PGO +4.6〜+7.6% 遅い（sp4、8 round）。user の判断待ち | カタログ entry-call-rewrite-ab、README §57 |
| PGO の焼きを上位約 2000 本体だけに | 焼く時間と store を小さく | 速さは −2〜3% 譲る。得るのは焼く時間と大きさ | idea/koruby-pgo-bake-top-bodies-only |
| 上位 K 個のメソッドだけを焼いて K を振る | 取り込み待ちとの関係を見る | 上限は掃引で決まる（未測） | idea/koruby-pgo-bake-threshold-sweep |
| astro_cs_build の make -j を記憶量で決める | cc1 が OOM で殺され「make failed」で exit 0 | 速さの話ではない（焼きの失敗の直し） | idea/astro-cs-make-jobs-by-memory |

### PGO（profile の使い方）

#### 焼かれずに解釈器へ入る呼び出しを数え、eval の本体も結ぶ
PGO の走行でも、SD から解釈器の入口（DISPATCH_node_simple_entry）へ入る呼び出しが残っている。LBR の標本で、SD から出る Ruby の入口の約 6%（simple_entry だけなら約 3.9%）が解釈器の dispatcher だった。理由（eval が定義した本体、予算や穴の上限を超えた本体、焼きの失敗、prelude）の内訳は数えたことが無い。eval の本体は「PGO のときだけ機械語に」が user の方針（11/15）。binding の eval の本体は master に入った（evalbind）。

- 期待: 解釈器と PGO の差は 1 反復 1,075 対 778 ms なので、入口の数 % が解釈器なら 1% 前後が上限（見積もり、粗い）。
- 状態: 未計測。先に計数（手元で済む）。
- 出典: idea/koruby-pg-unbaked-entry-count・idea/koruby-pg-eval-bodies-bind、README §58

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| 焼いた後に cold の子を通った回数を数え、次の焼きで cold を外す | 仕様にある after の欄を使う | 見積もりなし | idea/koruby-pg-after-count-uncold、カタログ同名 |
| 回数を数えていない分かれ道にも @count_profile | `&.`・後置 while・for・rescue の splat | 0.1% 未満 | idea/koruby-pg-count-profile-more-edges、カタログ同名 |
| 集める走行の sh の観測を外れたときだけに | 集める走行を軽く | 見積もりなし（前例 ty で nbody −5.5%・optcarrot +1.8%、解釈器の命令） | idea/koruby-pg-site-observe-miss-only、カタログ同名 |
| 展開の予算を熱い子から使う | 1 本体 4,000 node の予算 | 見積もりなし（前例 protoboeuf 82 → 49 ms） | idea/koruby-pg-budget-by-count、カタログ同名 |
| 上位約 2000 本体だけ深く inline | 呼び先 SD を同じ翻訳単位に | 見積もりなし（速さの 94% は上位 2000 本体の SD から） | idea/koruby-pg-top-bodies-deep-inline |
| Codex に PGO の追加案を聞いた結果 | 配列 store の inline、`send(*args)` に入口など 6 案 | 未計測。SD ごとの gcc PGO の案は採らない（user） | カタログ codex-pgo-ideas |

### C 拡張・ライブラリ

#### C 拡張の境界の固定費を地点の情報で省く
railsbench の 1 反復で korb_cext_invoke 103k 回、値を handle に包む kcx_wrap 477k 回（cell が既にある 334k、新しい 144k）。引数なしの拡張メソッド 1 回の固定費は 887 命令（micro）。非 immediate の wrap 393,802 回の 25.7%（101k）は約 235 個の Class / Module / Encoding の値なので、これらに永続の handle を持たせる案も別にある。

- 期待: 2.0%（91 M、micro の固定費から）、perf の自分の cycles では 40 M = 1.0%。W10 の数え直しで PGO 命令の 1.3〜1.7%（59〜76 M）。json の generate の wrap（173k）だけを無くすと 22 M = 0.5%。
- 状態: 未計測
- 出典: idea/koruby-cext-call-boundary・idea/koruby-cext-class-perm-handle、カタログ rb-outside-pgo-causes-w10・rb-upper-bound-rounds-w7w8（round 2 の上限 1.2%、実際は 0.4〜0.6% の見込み）

#### prelude（Ruby）で書いた組み込みのうち、CRuby が C のものを C に
StringIO#initialize・Encoding#name・String#encode! と __encode_noop?・Encoding.default_external・Kernel#initialize_clone は koruby では prelude の Ruby で、CRuby では C である。

- 期待: 48.7 M（1.26%、全部消えたとき）。帰属の誤りを含む可能性。
- 状態: 未計測
- 出典: idea/koruby-prelude-builtins-to-c-2、関連 idea/koruby-encoding-builtins-c

| 名前 | 何をするか | 期待 | 出典 |
|---|---|---|---|
| Encoding 系の補助 6 個を C に | Encoding#name・#==・String#encoding など | 14〜28 M（0.4〜0.7%、1 回の費用は推測） | idea/koruby-encoding-builtins-c |
| SecureRandom.hex の道を軽く | unpack1 の polyfill と encode! | 60 M（1.5%、C 拡張の帰属のずれを含みうる） | idea/koruby-securerandom-hex-path |
| Time#xmlschema を C に | TimeWithZone#xmlschema | 18.7 M（0.5%） | idea/koruby-time-xmlschema-c |
| Process.clock_gettime を軽く | 引数の解釈・値の作り方 | 上限約 10.7 M 命令（0.23%） | idea/koruby-clock-gettime-fast |
| Monitor#synchronize を C の組み込みに | CRuby は C 拡張 | 上限 5.3 M 命令（0.12%） | idea/koruby-monitor-native |
| dup / clone の道を軽く | korb_obj_copy_impl | 16.4 M（0.4%、上限） | idea/koruby-obj-copy-lean |

### 計測の道具

案の採否を決めるための道具と、案ではない計測の記録。速さは 0 だが、どの案に上限があるかを決める。

| 名前 | 何をするか | 結果または期待 | 出典 |
|---|---|---|---|
| taken の 90% を覆う分岐の番地を指標に | 焼き方を変えるたびに取る | 前書きの指標として使っている（全部焼き 10,125 → 9,576） | idea/koruby-btb-footprint-metric、カタログ fable-btb-footprint-metric |
| 飛んだ分岐の数を A/B の門番に | P から減るはずの量を計算して突き合わせる | 30k_ifelse では門番になる。railsbench では揺れ（8.7 M）が減りの上限（4.4 M）より大きい | idea/koruby-pg-taken-branch-counter-gate、カタログ同名 |
| 30k_ifelse・30k_methods を配置の案の代役に | 焼き 14〜24 秒で振る | 30k_ifelse は m8 にだけ反応（−14%）、30k_methods は差なし。向きの案の振り分けだけに使う | idea/koruby-pg-30k-benches-frontend-proxy、カタログ同名 |
| PGO が AOT に負ける本を 0 にする | 負けた 2 本を二分、全ベンチの表を門番に | 12/11 の負けは今の命令数では再現しない。PGO が AOT より命令が多くなる形を 2 つ直した（branch pgo-aotloser、全体テスト前） | idea/koruby-pg-aot-loser-gate、カタログ同名 |
| P の使い道を 1 種類ずつ切る表 | cold・ty・sh・shape・selfck など | 手元の命令数だけ済み（object-new-no-escape で sh と shape の寄与が大きい） | idea/koruby-pg-hint-family-ablation、カタログ同名 |
| m7+m8 を同じ binary で切り分ける | 別の木の A/B の配置の差を除く | 見積もりなし（m7+m8 の −2〜3% のうち向きの分を決める） | idea/koruby-pg-m7m8-same-binary-ablation |
| SD を貼る順を乱数で変える loader の env | 配置の運の幅を直接測る | 見積もりなし（base の round 間の幅 ms 778.6〜790.3） | idea/koruby-pg-ld-shuffle-layout-noise、カタログ同名 |
| P の向きが入力で変わらないか | P を 2 つ採って比べる | 見積もりなし（1 つの P の中で向きの付かない if が 12.6%） | idea/koruby-pg-p-direction-stability、カタログ同名 |
| P の dump から node の種類ごとの回数を出す | 計数 build の代わり | 見積もりなし | idea/koruby-pg-p-node-exec-counts、カタログ同名 |
| P から熱い SD の上位 N 本を引く | 熱い道のまっすぐさの点数 | 見積もりなし（速さの約 94% は上位 2,000 本体） | idea/koruby-pg-prof-top-sd-list、カタログ同名 |
| hint が付かなかった地点と理由を数える | 付いて外れたか、付かなかったか | 見積もりなし（node_send の 12.4%・node_call の 11.9% が速い道を外れる） | idea/koruby-pg-variant-coverage-count、カタログ同名 |
| fe_lat を外れと op cache の外れで説明する式 | 係数を micro で取る | 「外れ 1 回 fe_lat 20」は W53 で再現しなかった（置き場所で 5〜43） | idea/koruby-fe-lat-mispredict-model、README §60 |
| fe_lat をコードの領域ごとに分ける | SD・C ランタイム・libc・C 拡張 | fe_lat は SD の量によらず 2.0〜2.2 G で一定 | idea/koruby-fe-stall-region-split |
| データの外れを番地の領域で分ける | IBS op の data の番地 | L1d 外れの 47% が malloc の heap（W22）。物を小さくする案の上限は小さい見込み | idea/koruby-data-miss-by-region、カタログ rb-data-miss-region-w22 |
| データ側の待ちを YJIT と比べる | Hash 212 対 142 byte など | 速さは 0 | idea/koruby-data-side-stall-compare |
| heap の外れを確保元に分ける | LD_PRELOAD か計測用 patch | 速さは 0。AST node の block が約 6 割（W23） | idea/koruby-heap-miss-alloc-site |
| C の関数の束ごとに YJIT と比べる | Hash・String・正規表現など | SD の外は koruby の方が少なく、差は SD のコードに集まる（W18） | idea/koruby-category-compare、カタログ rb-bucket-compare-sd-source-w18w19 |
| SD を行情報つきで焼いて中身を分ける | inline されたランタイムと node の糊 | SD の時間の約 88% は node の本体そのもの | idea/koruby-sd-cycles-by-source、カタログ同上 |
| SD の node 別の標本が入口の待ちを背負うか | IBS op | SD の op cycles の約 31% は SD の先頭 64 B（W21） | idea/koruby-sd-stall-landing-check、カタログ rb-yjit-felat-landing-w21 |
| サンプラが戻ったメソッドに時間を付ける件 | メソッド別の帰属を直す | 直した。未解決の標本 155.6 → 19.9 M。§11.2・§15・§17 のメソッド別の差は撤回 | idea/koruby-sampler-stale-frame、カタログ rb-method-sampler-attribution |
| C 拡張を呼ぶ所の時間が別のメソッドに付く件 | Logger#level に sqlite の時間 | 速さは 0 | idea/koruby-sampler-cext-frame |
| kernel の時間の帰属が YJIT と違う件 | build_rotation など | 差は +21 M（0.5%） | idea/koruby-kernel-attribution-split |
| GC の時間を CRuby と直接比べる | 同じ反復で | koruby の GC 120 M（3.1%）、CRuby 側は未取得 | idea/koruby-gc-in-method-compare |
| harness の get_rss が重い理由 | 計測の窓の中か | 窓の中なら 15 M（0.4%）が計測の側の差 | idea/koruby-harness-get-rss-cost |
| 11 月の PGO 全体の 6 列と PGSD の直し | CRuby 3 列と koruby 3 列 | keyword_args PGO 100.16 → 60.09 など（sp4） | カタログ pgall-six-columns-and-fixes |
| 次の PGO の手の計数（IC 4 entries など） | 回数 × 1 回の節約 | 0.03〜0.67%、send の IC 4 entries が 0.45〜0.6% で 1 位 | カタログ pgo-next-count |
| 全ベンチで PGO(N) を比べる | KORUBY_PROFILE_MIN = 1〜1000 | PGO(1) は AOT より 75 本中 26 本で 5% 以上速く、2 本で遅い | カタログ allbench-pgomin |
| railsbench が PGO でも速くならない理由 | perf で分ける | PGO は SD の中しか変えず、cycles の 55% は P を読まない C ランタイム | カタログ railsbench-pgo-perf |
| SD の時間をノードの種類 × 腕に帰属 | 精密な標本で | SD 関数の入口の待ちが SD の 23%。普通の標本の 1 回目の表は撤回 | カタログ sd-cycles-attribution |
| railsbench の 6 列の取り直し | team の出発点 | PGO(1) 778 ms、YJIT 664 ms（sp4、12/20） | カタログ rb-six-columns-w1 |
| 案ごとの安い上限見積もり | 15 + 13 案 | 1 案で 1% を超えると確かめたものは無し | カタログ rb-upper-bound-rounds-w7w8 |
| 熱いコードの広がりと入口の取り込み待ち | micro で N 個のメソッド | 熱い行は 1.16 MB（L2 の 1.16 倍）。N≈2,000〜4,000 で 1 呼び出しの cycles が 3 倍 | カタログ rb-entry-stall-spread-w11w12 |
| IC の熱い欄が 1 行か 2 行かの比較 | 番地の下位 6 bit で自然な A/B | 差は誤差より小さい | カタログ rb-ic-line-split-w25 |
| vm->mcache を引く地点と回数 | 大域の method cache | 1 反復 1,422,593 回、当たり 97.61% | カタログ rb-vm-mcache-count-w26 |
| SD の中のいつも飛ぶ条件分岐の読み直し | Fable が LBR と IBS の生記録を読む | 外れ率 65%、その 94% はいつも飛ぶ番地。15 案と m7・m8 の元 | カタログ fable-sd-taken-branch-review |

### 性能でない案（参考）

台帳の koruby- の案のうち、互換・正しさ・構造の話で、速さの見積もりを持たないもの。

| 名前 | 何をするか | 出典 |
|---|---|---|
| キーワードの印を呼び出しの性質と ruby2_keywords の印に分ける | 名前つき仮引数に束ねた Hash が後でキーワードとして再解釈される件 | idea/koruby-kwargs-tag-vs-ruby2-keywords |
| 同梱 prism を CRuby 同世代に上げる | Prism::Translation::Parser41 が無い（9/22 の記録で 1.4 対 1.9）。前提が古い可能性 | idea/koruby-prism-submodule-upgrade |
| 警告に "file:line:" を前置する | korb_warn が位置を出さない。前提が古い可能性 | idea/koruby-warn-source-location |
| C メソッドの arity を min..max に | 足りない引数で渡していない slot を読む件 | idea/koruby-cfunc-arity-range |
| blop を独立したライブラリに | user の案（今すぐやらない） | idea/koruby-blop-as-library |
