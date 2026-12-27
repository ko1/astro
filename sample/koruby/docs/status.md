# koruby の現状と今後の課題（2026-12-26）

この文書は koruby の「今どこにいるか」を 1 か所にまとめたもの。数字の元は
`~/ruby/src/trials/2026-12-26-koruby-status/`（README.md・`logs/perf/tables.md`・`startup.md`・`cleanup.md`）。
細かい表はそちらにあり、ここには要点だけを書く。**ベンチの集まりの平均は出さない**（本ごとに勝ち負けを書く）。

- 性能の対象: koruby master **1d8c8dd13**（2026-12-26 07:33 JST、todo team 102 の merge 入り）。sp4（Ryzen 9 8945HS）で
  2026-12-26 07:35〜14:44 JST に取った。比べる CRuby は `~/ruby/install/master` = ruby 4.1.0dev **fc64ea34e8**（手元・sp3・sp4 で同じ版）。
  garuby は sp4 の `~/garuby-bench/2026-12-26-status/garuby-8772c90`（版は dir 名から読んだ、確かめていない）。
- 互換性の対象: 同じ木（841d04363、todo team 102 の全体テストの new。1d8c8dd13 と tree が同じ）。sp3、2026-12-26 03:17〜07:31 JST。
- **PIN の後に入った変更**: yield の手 1（7e366d4f4、block frame の link を 1 回の加算に・escape の検査を 1 比較に）。
  sp4 の PGO で yield 定常 2.657 → 2.167 s、blocks・optcarrot は差が見えない（`~/ruby/src/trials/2026-12-25-koruby-beat-garuby/logs/yld/sp4/tables.md`）。
  下の表の yield の行にはこれが入っていない。

## 1. 何ができるか

- CRuby の drop-in を目指した Ruby 処理系。CRuby の rubygems・bundler・stdlib をそのまま読む。
- 実行の形は 3 つ: インタプリタ（`--plain`）、AOT（`--aot-compile` で焼いた機械語の code store）、PGO（`KORUBY_PROFILE` で集めて
  `--pg-compile` で焼く）。`--build` で AST と機械語を 1 つの実行ファイルに埋め込める。
- GC は precise な世代別コピー GC（copy_gen）。
- 動くもの: ruby-bench の 79 本（railsbench・lobsters・optcarrot ほか。AOT / PGO は 4 本を焼かない、rubyboy の AOT は焼きが失敗）、
  Rails 8.1 のアプリ、optcarrot（checksum 59662）、純 Ruby の DOOM（checksum が CRuby と同じ）、C 拡張（nokogiri・sqlite3・puma など、
  CRuby の C API の互換層で無改造のソースを build）。
- 止まっているもの: wasm の build（下の 5）。

## 2. 性能（sp4、1d8c8dd13）

表の全部は `logs/perf/tables.md`。値は中央値 [最小, 最大]。

### 数値・block の 6 本（定常 = N 倍の版 − empty の wall s、n=5）

| 本 | CRuby | YJIT | ZJIT | garuby --jit | koruby interp | koruby AOT | koruby PGO |
|---|---|---|---|---|---|---|---|
| mandelbrot | 15.281 | 4.114 | 4.012 | 0.306 | 8.685 | 3.811 | 2.502 |
| inline_arith | 13.042 | 3.195 | 3.146 | 0.280 | 9.512 | 3.148 | 2.297 |
| nbody | 8.603 | 1.890 | 1.781 | 0.557 | 6.263 | 2.411 | 1.654 |
| yield | 19.723 | 1.688 | 1.244 | 0.455 | 11.264 | 2.556 | 2.556 |
| loop | 21.138 | 21.459 | 21.317 | 0.781 | 29.659 | 1.764 | 1.763 |
| blocks | 3.579 | 1.491 | 1.468 | 0.589 | 1.107 | 0.495 | 0.497 |

- koruby PGO が YJIT・ZJIT より速い本: mandelbrot・inline_arith・nbody・loop・blocks。遅い本: yield（PIN の後の手 1 で 2.167 s、まだ ZJIT 1.244 に届かない）。
- garuby `--jit` に勝つのは blocks だけ（AOT 0.495・PGO 0.497 対 0.589）。負け: mandelbrot 8.2 倍・inline_arith 8.2 倍・nbody 3.0 倍・
  yield 5.6 倍・loop 2.3 倍（PGO / garuby）。
- yield・loop の PGO 列は AOT と同じ SD の集合を結んでいる（PGO が特別なものを焼いていない）。
- loop は YJIT・ZJIT が CRuby と命令数まで同じで、JIT が効いていない形（理由は調べていない）。
- CRuby の yield（13.3 → 19.7 s）と mandelbrot（12.8 → 15.3 s）が 12/25 より遅い。命令数は同じで cycles が増えた。CRuby の版は
  97ba7325bc → fc64ea34e8。原因は調べていない。

### optcarrot（180 フレーム、fps、checksum 59662 は全走行で同じ）

CRuby 59.6・YJIT 309.9・ZJIT 344.1・garuby --jit 822.6・koruby interp 81.1・AOT 384.1・**PGO 481.1**。
koruby AOT・PGO は YJIT・ZJIT より速い。garuby には PGO で 0.58 倍。12/03 は AOT 319.8・PGO 321.4・ZJIT 333.7 で、
ZJIT に負けていたのが勝ちに戻った。

### railsbench（1 反復 ms、4 round）

CRuby 1187.2・YJIT 656.1・ZJIT 688.3・koruby interp 1073.8・AOT 810.9・**PGO 732.1**（725.8〜734.4）。
PGO は ZJIT より 4 round とも 37〜49 ms 遅く、目標（ZJIT を越える）に届いていない。YJIT にも負け。

### ruby-bench の全体（本ごとの表は tables.md の (d)、勝ち負けの名前は (d4)）

- koruby AOT が YJIT より速い本 44 / 73（12/03 は 45）、PGO が YJIT より速い本 53 / 74（49）、AOT が ZJIT より速い 36 / 73（38）、
  PGO が ZJIT より速い 47 / 74（44）、interp が CRuby より速い 64 / 78（59）。AOT は CRuby より 71 / 73、PGO は 72 / 74 で速い。
- 大きく負けている本（PGO / ZJIT）: 30k_methods 4.0 倍・send_bmethod 2.1・send_rubyfunc_inline 1.7・liquid-c 1.5・30k_ifelse 1.5・
  throw 1.5・send_rubyfunc_block 1.45・activerecord 1.4・send_cfunc_block 1.4・block_methods 1.4・ruby-lsp 1.3・graphql-native 1.3。
- 値の無いもの: addressable-equality・addressable-normalize・mail・rubocop の AOT / PGO（焼きが sp4 のメモリを使い切るので焼かない）、
  rubyboy の AOT（焼きが `Failed to activate fiddle` で失敗）。
- 計測の経緯: 主走行は ruby-bench の途中（12/26 13:35 JST）で rc 143 で止まった（原因は分からない）。欠けた 19 本と rubyboy の AOT は
  同じ commit で追加の走行を取った（温度・負荷が主走行と違いうる）。

### 12/03 との差（10% を超えたもの）

- 良くなった（koruby PGO）: optcarrot 636 → 433 ms、setivar 系 10〜12 → 3 ms、structaset 24 → 13、30k_ifelse 79 → 56、loops-times 127 → 95、
  ruby-xor・protoboeuf・object-new-no-escape・knucleotide・gcbench・erubi-rails ほか。interp も object-new-initialize 62 → 39 ms など多数。
- string_malloc_pressure は koruby 3 列とも 3.4〜3.7 s → 88 ms（CRuby 68 ms）。理由は確かめていない（todo）。
- 悪くなった（koruby）: lobsters（interp 539 → 608 ms・AOT 458 → 511 ms）、str_concat（AOT 13 → 15 ms、整数 ms なので誤差の可能性）。
  どちらも todo に 1 行。
- 12/03 に YJIT に勝っていて今回負けた本: AOT は block_methods・hexapdf・send_rubyfunc_block、PGO は block_methods・hexapdf。

## 3. メモリ（最大 RSS、時間と同じ走行）

`/usr/bin/time` の最大 RSS（子を含む。実質は対象の 1 プロセス）。表は tables.md の (f)。

- 数値の本: koruby 36〜54 MiB、CRuby 系 17〜22 MiB、garuby 18 MiB（garuby 自身の値かは確かめていない）。optcarrot は CRuby 53・
  YJIT / ZJIT 55・garuby 96・koruby interp 127・AOT / PGO 133 MiB。
- 空の script: CRuby 系 17 MiB、koruby interp 36・AOT / PGO 38 MiB。
- railsbench（反復 11 → 22）: CRuby 89 → 92・YJIT 116 → 119・ZJIT 103 → 105・koruby interp 261 → 261・AOT 332 → 333・PGO 335 → 335 MiB。
  koruby は反復を倍にしても増えない。ただし CRuby の 2.8〜3.6 倍。
- koruby の内訳（smaps_rollup）: interp だけ取れた（例: mandelbrot Rss 49 MB のうち Anonymous 34 MB・file-backed 15 MB）。AOT / PGO は
  読めず、機械語の分は分けられていない（原因は調べていない）。

## 4. 起動

内訳は `startup.md`。

| 構成（rubygems を読む） | empty wall ms | 命令 M | RSS MiB | `require "json"` wall ms |
|---|---|---|---|---|
| CRuby（読む） | 20.9 | 142.0 | 17.2 | 22.7 |
| CRuby `--disable-gems`（読まない） | 5.6 | 24.7 | 17.2 | 7.0 |
| koruby interp（読む） | 31.4 | 168.5 | 35.8 | 35.2 |
| koruby AOT（読む） | 38.1 | 183.9 | 38.2 | 44.9 |
| koruby PGO（読む） | 38.6 | 187.6 | 38.4 | 46.6 |

- 比べる相手は CRuby の「読む」行（koruby に `--disable-gems` 相当は無い）。YJIT / ZJIT は CRuby とほぼ同じ。
- 12/25 の表の「koruby 0.017 s」は rubygems を読まない木（root/ が無い）で測った値の可能性が高い（命令数が一致）。garuby の 0.002 s は条件未確認。
- 事前に用意しているもの: prelude の AST を組み立てる `prelude_ast.so`、prelude と起動で読むものの機械語 `preload_store/all.so`、
  app の code store、`--build` の全埋め込み。
- 織り込みの時期の既定は boot（`KORUBY_INSTANTIATE` 未設定、2026-12-27。起動の間は織り込まず、main script から first）。以前の既定に戻すには `KORUBY_INSTANTIATE=legacy`（`0` は織り込みを切る）。
- 起動のたびにしていること: rubygems・did_you_mean などの .rb の prism での parse と評価（前もっての組み立ては無い）、記号表と class / method の
  表の初期化、all.so の dlopen と記号の引き・SD の貼り付け、本体ごとの HASH。
- 段ごと（手元の命令数、11/21 → 今回）: prelude 104 M → 組み立て 16〜21 M、rubygems 94 → 96 M（減っていない）、束縛 21.7 → 19〜34 M、
  初回の織り込み 14 M → dlopen・貼り付け 1.5〜2.7 M + dlsym 7〜9 M。起動の終わりのクラスは 613・module 37・メソッド 4,584（rubygems あり。
  CRuby は rubygems なしで 311・26・3,207）。1 メソッドあたり束縛と組み立てで約 10 k 命令（推定）。
- サブクラスを作るとき（`korb_class_new`）は親のメソッドの表を走査しない。メソッド数に比例するのは include / prepend
  （`korb_include_apply_raw` が入れる module の全メソッドに basic op の再定義の検査をする）だけ（コードの読み、`~/ruby/src/ideas/idea/koruby-lazy-class-init.md` の追記 2）。

## 5. 互換性（841d04363 = 1d8c8dd13 の木、sp3、CRuby fc64ea34e8）

| 項目 | 値 |
|---|---|
| ruby/spec（本物の mspec、3,765 ファイル） | 32,931 例が通る、失敗 46・エラー 16（12/03 は 32,869 / 32,954 例） |
| make test（rubyharness の t/hand・t/cov・t/syntax） | PASS 951,755 行・FAIL 10,199 行（hand 9,586・cov 613・syntax 0）・CRASH 0・WHOLE_CRASH 1（huge_alloc_team23）・TIMEOUT 8 |
| 同じく GC STRESS 64（PURGE・HW_CHECK） | FAIL 10,185・CRASH 0・WHOLE_CRASH 2・TIMEOUT 10。+ major 毎回でも CRASH 0 |
| btest（CRuby の bootstraptest） | 1,880 / 1,901（CRuby 1,901）。Ractor の 2 ファイルと RubyVM に触るテストは外す |
| C API の試験 | 222 ケース、CRuby との差 0（STRESS でも 0） |
| AOT の checksum | doom・rubykon・ruby-json・optcarrot（59662）が CRuby と同じ |
| PGO の段・`--build` の試験 | 6 PASS・ok 4 / 4 |
| build の警告 | 0 |
| gem のテストスイート | 例が走ったファイル 19,811 / 19,866 が一致（10/28）、回帰検査 4,880 / 4,908（12/03）。その後は取り直していない |
| Rails | railsbench（Rails 8.1 + sqlite3）が 6 列とも走る（12/26） |
| cokoruby（保守的 GC 版） | 12/23 で止めた。make test は koruby と同じ程度（koruby に無い失敗は想定内の 2 件） |
| wasm | 12/07（da0715d26）に一度 build が通った。12/18 に naraku を読むようになってから wasi の Makefile が追いついておらず、今は通らない見込み（確かめていない） |

- make test の FAIL 行が 12/23（7,224）や team 101（7,401）より多いのは、主に rubyharness に後から足された試験（garuby_*_1225 ほか）の分。
  同じ rubyharness・同じ CRuby の base（751d906e4）は 10,340 で、そこから 141 行減った。
- 合わせないもの（user が決めたもの）: `class << self` の中のブロックの return、Ractor と RubyVM に触る試験、backtrace の並び、
  GC の集計（GC.stat など）、callcc、割り当ての正確な数。todo.md の「合わせないもの」の節に 39 項目。
- 開いている todo（数え方で幅がある）: `[Pn]` の付いた項目 1,164（P1 87・P2 595・P3 469、完了の印も混ざる）。NEXT_SMALL.md 27 項目。

## 6. 今後の課題

事実（測った・読んだ）と見込み（未確認）を分けて書く。

### 性能の目標 2 本（user 2026-12-25、`docs/current_goals.md`）

1. **数値・block の本で garuby `--jit` に勝つ。** 今は blocks だけ勝ち。
   - 事実: gcc の flag 3 つ（751d906e4）と yield の手 1（7e366d4f4）は採用した。C だけで取れた分は mandelbrot 2.567 → 2.509 s・
     yield 2.657 → 2.167 s など小さい（`2026-12-25-koruby-beat-garuby/README.md` の「0. 結論」）。
   - 事実: C では届かない理由は、ループの中に遅い道の出口があると gcc が slots の store を外に出さないこと、Float が VALUE として
     ノードの間を通る限り flonum の検査と enc / dec が消えないこと。
   - 方針（user）: 「まず C で出来るところを極限まで」「理想は gcc が unboxing して計算してくれること」。AST の解析つきの書き換え
     （FASTLOOP・Float の式の書き換え・型つきの別の入口・手書きの SD）は上限の実験で、ASTro の本筋ではないので採用しない。
     上限は mandelbrot で garuby と同じ 0.307 s（FASTLOOP）まで届く。
   - 次に sp4 で測る候補: **ubx**（flonum の decode を符号の select で書く。解析なし。手元の命令数で mandelbrot −7.7%。cycles −34% は共有機の値で
     未確認、sp4 の時間は無い。branch bg-ubx）。
   - 保留: **CPS**（遅い道を「やり直し」にする形。PGO の loopm −15.6%、AOT では約 2 倍遅い。branch bg-obs）。yield の手 2（地点の IC）。
2. **railsbench の PGO で ZJIT を越える。** 今は 732 ms 対 688 ms で 4 round とも負け。
   - 事実: 命令数は ZJIT より少ないが IPC が低い（1.247 対 1.410）。差は前段（命令 cache・iTLB）。熱い機械語の text の 42.5% は
     「その機械語では通らない腕」（W90〜W94）。
   - 事実: 効いたのは貼り先を 2 MB page にする試作（W93 −13.5〜−19.9 ms、W^X なし）だけ。W^X を保った形（W97）でも同じ大きさ。
     align・cold の貼り分け・通らない腕の cold 化は差なし。熱い順に固めて貼るのは +13.5〜15.1 ms で逆効果。
   - user の判断（2026-12-26）: W^X を保ったまま 2 MB page に貼る形を作ってよい。
   - W97（2026-12-26、branch w97-thpwx、huge page〈THP、2 MB〉の上の W^X。su-thp で既定にした、`ASTRO_LD_THP=0` で memfd の 2 ビュー）: arena を無名の 1 枚にし普段は RX、書く間だけ
     2 MB の塊を RW（X なし）にする。sp4 の railsbench PGO で ms 727.6 → 707.4（s1）、732.1 → 709.7（s2、同じ P の焼き直し）、
     同じ round の差 −18.7 / −20.3 で 8 round とも速い。W^X を捨てた形との差は見えない。iTLB の L2 外れ 4.77 → 1.01 M / 反復。
     代わりに 1 反復目が約 20 ms 遅い（mprotect 約 2.26 万回）。fork の後に書くと 2 MB page が割れ、khugepaged が 60 s 以内に戻した。
     docs/idea_code_store.md の「memfd の 2 ビュー」の説明は今の形に直した。

### 起動

- 事実: 空の script で koruby は CRuby の 1.5〜1.8 倍（31〜39 ms 対 21 ms）、命令は 168〜188 M 対 142 M。rubygems の分（約 96 M）は
  11/21 から減っていない。
- user の案（12/26、`~/ruby/src/ideas/idea/koruby-lazy-class-init.md`）: クラスのメソッドの表まで事前に用意し、本体は最初の呼び出しで読む
  （起動の仕事をクラスの数に比例させ、メソッドの数を入れない）。決まり切った .rb（prelude・rubygems など）は事前に binary に。
- 見込み（未試作、命令数からの読み）:
  - rubygems の .rb を prelude_ast.so と同じ形で前もって組み立てる: 対象 40〜60 M（prism の parse だけで約 28 M）。prelude では同じ手で −40% だった。
  - 同じ手を json などよく読まれる stdlib に広げる: `require "json"` の koruby の増え 32 M（CRuby 7 M）の一部。
  - メソッドの登録・束縛を遅らせる（user の案）: 束縛 19〜34 M と組み立て 16〜21 M、dlsym 7〜9 M が対象。rubygems の事前の組み立てと
    合わせた上限は rubygems ありで 70〜140 M。
  - 記号表を前もって作る（最大 7 M 前後）、preload の記号の引きを減らす（約 10 M）、AOT / PGO の貼り付けの分（sp4 で `--plain` との差 15〜19 M）。
- 起動の表は今後、koruby が本物の rubygems を読む条件（root/ のある木）に揃える。

### メモリ

- railsbench で CRuby の約 3 倍（335 対 92 MiB）。空の script でも 2 倍（36〜38 対 17 MiB）。内訳（機械語の mmap か heap か）は AOT / PGO で
  取れていない。次は smaps を読めなかった理由を直して内訳を取る。

### user の判断（2026-12-26 に出たもの）

1. 実行時の call 命令の書き換え（korb_entry_call、2026-10-10 から既定）は、細かい技として正式に残す（optimizations.md の
   「実行時に call 命令を書き換えて、SD から SD を直接呼ぶ」）。切ると railsbench の AOT +4.2〜6.1%・PGO +4.6〜7.6% 遅い。
2. railsbench: W^X を保ったまま 2 MB page に貼る形を作ってよい（上）。→ W97 で作った（上、既定にするかは未決）。
3. 機械生成のもの（build の出力・code store・古い作業 dir）は消してよい。status のページは聞かずに更新してよい。

### 止まっているもの

- wasm の build（上の 5）。
- todo team の流れ（team 102 で一旦止めた。次の束の候補は TEAMS.md の team 102 の節）。
- eval の本体の PGO（user「Eval は PGO かな。やるなら。」）。
- Regexp の AOT（最後に回す）。

### 互換性の残り

- 失敗 46・エラー 16 の rubyspec、make test の FAIL 行の多い試験（topdiff.sh の上位）、btest の 21 件。
- 前からの差: 行番号が 65,535 を越えると caller_locations の行が 65,535 で止まる（todo に 1 行）。
- 非決定と言われた試験 4 本の扱い（todo に 1 行ずつ）: garuby_enc_loop は koruby の遅さで時間の行が変わるだけ、enc_binary3・enc_misc は
  4 GB の上限の下で落ちる（gate では TIMEOUT）、cov_stdh230 は再現しなかった。

## 7. 確かめていないこと

- 主走行が ruby-bench の途中で rc 143 で止まった原因。
- AOT / PGO の smaps_rollup が読めなかった原因。
- garuby の版・条件（起動に rubygems を読むか、RSS が garuby 自身の値か）。
- CRuby の yield・mandelbrot が 12/25 より遅い理由。
- string_malloc_pressure が速くなった理由、lobsters が遅くなった理由。
- 非決定の 4 本は手元の古い build（12/21）で見た。今の master では見ていない。
- wasm の build が今通らないこと（見込み）。
