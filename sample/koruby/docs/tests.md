# koruby の試験

koruby が「何を、どの試験で守っているか」「変えたら何を流すか」「どこが守られていないか」の一覧。
数は記録から写したもので、日付か commit を添えた。無いものは「未確認」と書いた。
期待値はいつも CRuby master（`~/ruby/install/master/bin/ruby`）の出力で、手で書いた期待値は使わない。

- [早見表](#早見表)
- [比べる相手の CRuby と、spec の置き場](#比べる相手の-cruby-とspec-の置き場)
- [何を変えたら何を流すか](#何を変えたら何を流すか)
- [試験の種類](#試験の種類)
  - [互換（CRuby との差）](#互換crubyとの差) / [GC](#gc) / [AOT・PGO・code store](#aotpgocode-store) / [rubyspec](#rubyspec) /
    [C 拡張・並行](#c-拡張並行) / [総当たりと回帰](#総当たりと回帰) / [gem・ライブラリ](#gemライブラリ) / [review](#review) /
    [速さの退行の見方](#速さの退行の見方試験ではない) / [そのほかの記録](#そのほかの記録)
- [全体テスト（gate）](#全体テストgate)
- [守られていない所](#守られていない所)
- [罠](#罠)

## 早見表

所要は sp3（`JOBS=12`）の 1 本の木の値（2026-12-23、team 94 の gate の progress の secs）。手元の値は未確認。

| 試験 | 何を守るか | 由来 | 流し方 | 所要 | いつ流すか |
|---|---|---|---|---|---|
| make test | 言語と組み込みの出力が CRuby と同じ | rubyharness の手書き・生成（下の表） | `make test RUBY=~/ruby/install/master/bin/ruby` | 約 2.5 分 | 毎回（`CAT=` で絞ってよい） |
| make test（STRESS 64 + PURGE） | GC の rooting 漏れ・動いた後の古いポインタ | 同じ corpus | `make test STRESS=1` | 約 6.7 分 | C の確保・root・moving GC の道を触った回 |
| 同 + 毎回 major | old 世代と AST の node 単位の走査 | 同じ corpus | gate の `s64major` | 約 12.8 分 | gate |
| make test-gc | 間隔 64・17 と major の 3 回 | 同じ corpus | `make test-gc` | 未確認（17 は 1 本で 706 s のものがある） | GC の区切り |
| make rubyspec | 本物の mspec（core / language / library） | 比べる CRuby と同じ revision の `spec/ruby` の写し（`cruby/<rev>/cruby-src`、書き換えない）。koruby にも rubyharness にも spec 本体は無い | `make rubyspec` | 約 1 分 | 毎回の merge 前 |
| cext-test | CRuby の C API の層 | 手書きの api_test.c + CRuby の ext/digest・test/digest | `make cext-test` | 約 16 s | cext.c・kompat を触ったら |
| test-blop | IO の待ちの 3 つの engine | rubyharness の手書き | `make test-blop` | 約 1.3 分 | IO・thread・socket を触ったら |
| AOT の checksum 4 本 | AOT の SD が interp と同じ結果 | 外の app（DOOM・ruby-bench・mame/optcarrot）、driver で手を入れた | `make doom-aot` ほか | 合計約 3 分 | AOT・node.def・parse.c を触ったら |
| PGO の段 | P の採取 → `--pg-compile` → 走行が同じ結果で、SD が結ばれる | optcarrot・ruby-json + 手書き 2 本 | gate の `pgo_stage.sh` | 約 1.3 分 | PGO・生成器・呼び出しの道 |
| test-build | `--build` の実行ファイル | 手書き 2 本 | `make test-build` | 約 5 分 | main.c の `--build`・code store |
| patterns | eval・load・Fiber などの組み合わせを GC の構成ごとに | 手書き。11/19 に AST の node の GC を入れるときに書いた 20 本 + 後で不具合から足した p21〜p23 | gate の `src/stress/p*.rb` | 約 1.8 分 | gate |
| 総当たり（12/23） | 1 つの地点の cache を違う形の呼び出しが使い回さない | 不具合の再現から書いた手書き | `lead_blk_site_matrix_1223.rb` ほかを `--plain` と AOT で | 数秒（未計測） | 呼び出しの道・inline cache を触ったら |
| codeql-check | GC を跨いだ生のポインタ（静的） | koruby のために書いたクエリ | `make codeql-check` | 約 100 s（温まった後） | GC を触ったら（今は緑でない、下） |
| 全体テスト（gate） | 上のほとんどを base と new で並べる | 上の組み合わせ | `ab_go.sh` → sp3 | 前半 約 24 分・BACK 約 14 分（1 本の木） | merge が 5 件前後溜まったら・設計の変更の前 |

## 比べる相手の CRuby と、spec の置き場

koruby の試験は、ほとんどが「同じものを CRuby で流した結果」と比べる。どの CRuby と、どこにある spec を使うかは、試験ごとに決まり方が違う。

### 何がどこにあるか

| もの | 置き場 | 版の決まり方 |
|---|---|---|
| 比べる相手の CRuby | `~/ruby/install/master/bin/ruby` | `install/master` は `master.<revision>` への symlink（2026-12-24 は `master.8c579c076a`）。新しい master に追従する（2026-12-22 に決めた） |
| make test のテスト | `~/ruby/rubyharness/t/`（別の repo。koruby の木の外） | rubyharness の HEAD。koruby と別に進む |
| make test の期待値 | 置いていない | 流すたびに、上の CRuby で同じファイルを流して作る |
| ruby/spec と mspec | CRuby の木の `spec/ruby`・`spec/mspec`。koruby にも rubyharness にも写しは無い | 下の「rubyspec が読む spec」 |
| rubyspec を流す道具と基準の表 | `sample/koruby/tools/spec_sweep/`（`sweep.rb`・`gate.rb`・`baseline.tsv`） | koruby の commit |
| AOT / PGO で流す app | optcarrot・DOOM・ruby-bench の clone（[AOT・PGO・code store](#aotpgocode-store) の節） | 各 clone の HEAD |

### 比べる相手の CRuby

- `make test` は `RUBY=` で渡した ruby と比べる。koruby の Makefile は `RUBY ?= $(HOME)/ruby/install/master/bin/ruby` を `harness.mk` の include の前に置く（2026-12-24 に足した。それまでは rubyharness の既定 `RUBY ?= ruby` で、PATH にある古い版 4.0 系と比べていた）。`make test` / `make rubyspec` とも `RUBY=` を付けなくてよい。
  `make -n test` は流さない: `prelude_ast.so` の再帰 make が止まらず増え続ける（2026-12-24 に手元で起きた。値を見るだけなら別の .mk から `make -f Makefile -f x.mk pr` で変数を echo する）。
- 全体テスト（gate）は、道具に書いた revision（`ab_go.sh` の `CREV`）と、手元と sp3 の `install/master` の `RUBY_REVISION` が同じかを最初に確かめ、違えば止まる。
- CRuby を新しくすると、koruby を変えなくても差の数が動く（例: 2026-12-22 に 3732ab9a9f へ上げて base の差が +55 行、12-23 に 8c579c076a で sort の比較の順が変わり 2 本で差が増えた）。だから差は、いつも同じ CRuby で流した base と new の間で見る。

### rubyspec が読む spec

- `make rubyspec` は `tools/spec_sweep/sweep.rb` が流す。spec の場所は `SPECDIR`。**Makefile の既定は、`RUBY` の `RUBY_REVISION`（先頭 10 桁）に合った写し `~/ruby/src/trials/2026-12-15-koruby-todo-teams/cruby/<rev>/cruby-src/spec/ruby`**（2026-12-24 から。それまでは作業の木 `~/ruby/src/master/spec/ruby` で、その木がいま checkout している commit の spec が流れた）。mspec も同じ写しの `spec/mspec/lib`（`MSPEC_LIB`）。
  写しが無いと、作り方（`mk_cruby_src.sh <rev>`）を表示して止まる。`SPECDIR=` を渡せば上書きできる（gate はこちら）。`sweep.rb` 単体を直接流したときの既定は今も `~/ruby/src/master/spec/ruby`。
- 写しの revision: 写しの `cruby-src/REVISION`（`mk_cruby_src.sh` が書く。足したのは 97ba7325bc の分だけ）、無ければ `git rev-parse HEAD`。`gate.rb` が `baseline.tsv` の先頭の `# spec-revision: <rev>` と見比べ、違えば警告する（止めない）。
- 全体テスト（gate）は作業の木を読まない。比べる相手の CRuby と同じ revision のソースを `git archive` で書き出し（`mk_cruby_src.sh`）、その写しを `SPECDIR` に渡す。写しは revision ごとに `~/ruby/src/trials/2026-12-15-koruby-todo-teams/cruby/<revision>/cruby-src` に置く（spec・ext・bootstraptest・tool と REVISION）。
- spec を rubyharness の submodule にしていないのは、spec が「その版の CRuby の動き」を書いたものだからである。比べる相手の CRuby と版がずれると、CRuby の側の変更が koruby の失敗に見える。CRuby の木の `spec/ruby` は ruby/spec と同期されているので、CRuby の revision を 1 つ決めれば spec も決まる。
- 基準の表 `baseline.tsv` の 1 行目は `# spec-revision: 97ba7325bc (...)`（2026-12-24 team 97: team 96 の全体テストの base・new が spec 97ba7325bc で 3,765 行とも前の baseline と同じだったので、行は変えず版の行だけ直した。前は `3732ab9a9f`）（コメント行。`gate.rb` の読み込みは `#` の行を飛ばす）。`--update` は今の spec の revision を書き直す。

### 今ある食い違い（2026-12-24）

- 基準の表は 3732ab9a9f の spec（io/buffer の 4 行だけ 97ba7325bc）。gate が流すのは今は 97ba7325bc の spec。**gate.rb は revision が違うと警告を出す**ので、表を取り直す（`REBASE=1 … --update`）まではログに警告が出続ける。spec の側が変わったファイルは、koruby を変えなくても増減に見えうる（今は base と new の両方で「退行なし」なので表に出ていない）。
- 直した（2026-12-24、team 96）: koruby の Makefile の `RUBY` の既定、手元の `make rubyspec` の spec の既定、`baseline.tsv` の revision の行と警告。
  確かめたこと: 手元で `make rubyspec`（JOBS=4、約 195 s）が既定の写し 97ba7325bc を読み、上の警告を出して `NO REGRESSIONS`（files=3765・F=46・E=16、koruby は w96-t の 48e7c53c7）。revision が一致すると警告が出ないこと・写しが無いと止まることは、関数と Makefile の条件を単体で見ただけで、通しては流していない。`SWEEP_TMP` を長い path にすると socket の UNIX ソケットの path が長すぎて 31 件の偽の退行（E=128）になる（gate.rb の既定 `/tmp/ksw` を使う）。
- 残り: 手元の `make rubyspec` は、`install/master` の revision の写しを作っていなければ止まる。写しの `REVISION` は 97ba7325bc の分だけ（8c579c076a・3732ab9a9f の写しには無く、`git rev-parse` も効かないので警告に revision が出ない）。

## 何を変えたら何を流すか

どの変更でも `make test` と `make rubyspec` は流す。下は、それに足すもの。

| 変えたもの | 足して流すもの | 理由・出典 |
|---|---|---|
| node.def / parse.c | gate の BACK の段（AOT 4 本・PGO・test-build・patterns） | `make test` は SD を走らせない（MANAGER_BRIEF「gate の BACK の段」） |
| 呼び出しの道・inline cache | 別の目の review、`lead_blk_site_matrix_1223`・`lead_blkfwd_ic_1223`・`cf_call_entries_1223`・`cf_interrupt_entry_args_1223` を `--plain` と AOT で、PGO の段（callentry） | 12/23 に gate と STRESS を通った merge から SEGV が出た（下の「守られていない所」） |
| 引数の束縛・yield・kwargs | 上に加えて CRuby の `test/ruby` の test_keyword・test_proc（`tools/cruby_tests.sh ruby <OUTDIR>`） | gate は sym_proc の空の `**h` の退行を捕まえなかった（10/22、memory feedback_binding_changes_need_test_keyword） |
| eval / binding / cref / 定義先 | gem の c 系（dry-monads・pry） | memory feedback_cref_changes_need_gem_suite |
| 定数の探索・require / load・Module | `make rubyspec`（library を含む）と `require "uri"` の煙テスト | 08/25 に corpus は無傷のまま library が 875 → 782 pass に落ちた（memory feedback_library_sweep_gate）。今は `make rubyspec` が library も流す |
| GC・rooting・C の確保 | STRESS を間隔を振って（64・17・7、疑わしい 1 本は 1〜63）、PURGE、`make test-gc`、`make codeql-check`、review | 間隔 64 だけでは 63 回中 37 回出る bug を見逃した（10/30、memory feedback_stress_interval_sweep） |
| 組み込みメソッドの C | `make test CAT=<class>`、その値を受ける `t/hand/cov_*` も（型が変わると pack・format の古い bug が出る） | brief_common.md の注意。速い道に分岐を足していないかは objdump で |
| prelude の Ruby | `make test`。STRESS は省いてよい | memory feedback_stress_purge_frequency（08/10） |
| code store・ローダ・preload | AOT 4 本・PGO・test-build。C を変えたら `code_store/`・`preload_store` を消してから | 古い SD は C の変更で無効にならず SEGV する（memory feedback_stale_code_store_after_c_change） |
| PGO（profile の使い方・焼き方） | PGO の段（4 本）、`make test-sd-entry`、Codex か別の Opus の review | MANAGER_BRIEF「Codex を review に使う」 |
| C 拡張の層（cext.c・kompat） | `make cext-test`（STRESS + PURGE も入っている）、gem の C 拡張 | |
| IO・thread・Fiber・signal | `make test-blop` | |
| main.c の `--build` | `make test-build` | |
| 生成器（koruby_gen.rb・astrogen.rb） | BACK の段と、`KORUBY_POOL=0` の build と小さいプログラム | 非 pool でも生成できることが関門（memory project_koruby_pool0_keep） |

## 試験の種類

### 互換（CRuby との差）

#### make test（rubyharness）
- 守るもの: koruby の標準出力が、同じファイルを CRuby で流した標準出力と行ごとに同じこと。
- 由来: rubyharness の corpus（下の表）。CRuby の `test/`・`bootstraptest` をそのまま写したものは無い（CRuby 自身のテストの扱いは下の「CRuby の test-all と btest」）。`test/ruby` を流して見つけた差を書き直したものはある（例: `time_fixes_1017.rb` は test_time・test_time_tz の差から）。
- 仕組み: rubyharness（`~/ruby/rubyharness`、別 repo）の `tools/run_specs.rb` が 1 ファイルを 1 プロセスで流し、CRuby の出力（.ref）をその場で作って比べる。
  .ref は置いておかず毎回作る（`RUN_SPECS_KEEP_FAIL=<dir>` を付けると、違ったファイルの .out / .ref を残す）。
  koruby の Makefile は `include $(RUBYHARNESS)/harness.mk` で取り込み、`INTERP=./koruby`。
  全部が `p …` の行のファイルは、SEGV した行を空にして続きを流し直す（1 ファイル 30 行まで）。
- 流し方: `make test RUBY=~/ruby/install/master/bin/ruby JOBS=2`。絞るときは `CAT=array`（`t/**/array*.rb` の先頭一致）、外すときは `SKIP_LIST=<file>`、上限は `TIMEOUT=`（既定 15 s、STRESS では 120 s）。
- 本数（2026-12-24、数えた。`t/cov/cases` を外す前は 3,432）: 走るファイル 3,394。内訳は `t/hand` 3,311（うち cov_* 403、garuby_* 70）、`t/cov` 78（`gen/` 38・`cruby/` 38・`tools/` 2）、`t/syntax` 3。
  `t/cruby_cov`（333）は `.harness-skip` があるので流さない（CRuby の C のカバレッジを埋めるためのもので、`--include-marked` で流せる）。
  README にある `t/method`・`t/spec`（生成物）は今の木には無い。
- 判定（列の順に `TOTAL PASS FAIL CRASH WCRASH TIMEO REFTO REFBAD`）:
  - PASS / FAIL: 出力の行の数。位置で比べるので、1 か所ずれると以降の行が全部 FAIL になる。
  - CRASH: 行を特定できた signal（SEGV など）の数。WCRASH（WHOLE_CRASH）: 行を特定できなかった signal で、ファイルの残りは流れていない。
  - TIMEO: koruby が上限を超えた。REFTO: CRuby の参照が上限を超えた。REFBAD: CRuby が signal か `[BUG]` で死んだ（koruby が同じ終わり方でないとき）。REFTO・REFBAD は比べられなかったという意味で、koruby の FAIL ではない。
  - `REF_EXIT_DIFF`: CRuby が 0 以外で終わり、koruby が別の値で終わったファイルの一覧。数には入れない。
  - 0 以外が 1 つでもあれば exit 1。
- 今の数（sp3、CRuby fc64ea34e8、2026-12-25、team 102 の全体テスト）: 841d04363（master 1d8c8dd13 と同じ木）の素の make test は PASS 951,755・FAIL 10,199（t/hand 9,586・t/cov 613・t/syntax 0）・CRASH 0・WCRASH 1（huge_alloc_team23）・TIMEOUT 8。STRESS 64 は FAIL 10,185・CRASH 0・WCRASH 2・TIMEOUT 10。12/23 の FAIL 7,224 から増えたのは、主に rubyharness に後から足された試験（garuby_*_1225 ほか）の分で、同じ CRuby・同じ rubyharness の base（751d906e4）は 10,340。
  - 前の回（sp3、CRuby 8c579c076a、2026-12-23）: master 3fffee75d は PASS 919,541・FAIL 7,224・CRASH 0・WCRASH 0・TIMEOUT 1。
  FAIL は 0 にならない。既知の差は todo.md と、行ごとの基準線 `t/hand/KNOWN_FAIL.koruby`（507 行、11/28 に作り 12/05 に足した。今の gate は使わず base との差で見る）。
  素で時間切れになる 3 本は `KNOWN_TIMEOUT.koruby`、STRESS 64 + major で切れる 10 本は `KNOWN_TIMEOUT.koruby.stress_major` に書き、gate はこれを `SKIP_LIST` にする。
- 限界: 標準出力だけを比べる。標準エラーは比べない。終了コードは、`run_specs.rb --rc-diff`（rubyharness 7e160567、2026-12-24）を付けたときだけ、要約の後に `RCDIFF-TOTAL <n> (of which REF_EXIT_DIFF <m>)` と `RCDIFF <file> actual=<n> expected=<m>`（koruby と CRuby の終了コードが違うファイル全部）を出す。素の `make test` には付かない。gate は `ab_sp3.sh`・`ab_sp3_back.sh` の run が `RUNSPECS=…` を上書きして `--rc-diff` を渡し、`src/ab_rcdiff.rb <base_log> <new_log>` が「new にだけある RCDIFF」を失敗として出す（道具は手元で base の木の `make test CAT=` 1 本と手で作った 2 つの出力で確かめた。sp3 の gate ではまだ流していない）。SD（AOT の機械語）は走らない。

#### 中身と由来（ディレクトリごと、本数は 2026-12-24 に数えた）
期待値はどれも CRuby master をその場で流して作るので、どこから来たテストでも「正解」は CRuby。rubyharness の最初の commit は 2026-06-07（cd941db、astro の sample/rubyharness から 11/26 に別 repo へ切り出した）。

| ディレクトリ | 本数 | 由来 | 手を入れたか |
|---|---|---|---|
| `t/hand`（下の内訳以外） | 約 2,500（3,311 から下の 4 行を引いた数） | koruby（と前の naruby / baruby）のために書いた手書き。機能の試験と、直した不具合の再現。2026-06-07〜12-23 に足したもの | 書いたもの。CRuby で最後まで走らない・ぶれる行は書き直す（todo の D18 など） |
| `t/hand/cov_*` | 403 | カバレッジを増やすために書いたもの。gcov で koruby（または saruby）の通っていない行の多い関数から選ぶ（手順は trials/2026-11-27-koruby-coverage） | 手書き（生成ではない） |
| `t/hand` の saruby の分 | 327（`SARUBY_ADDED.list` の名前のうち今ある数） | 別の session の ASTrust（saruby）が足したもの。rubyharness 6da73af（2026-11-15〜25） | 写したまま。list は `SKIP_LIST` に使える |
| `t/hand/garuby_*_1224` | 70 | 別の session の garuby で見つけた bug の形（12/23〜24、最初の 50 本は 9489029） | 写したまま（koruby は直していない差が残る） |
| `t/hand/lead_*_1223`・`cf_*_1223` | 4 | 12/23 の呼び出しの道の SEGV と review の指摘の再現から作った総当たり（lead と callfix） | 書いたもの |
| `t/cov/gen/*.rb` | 38 | `t/cov/cases/<Class>.rb`（クラスごとの DSL、11/26 に 3,106 の古い case を移した。`MIGRATION.tsv`）から `t/cov/regen` が生成 | 生成物。直すのは cases の方 |
| `t/cov/cruby/test_*.rb` | 38 | 同じ cases から生成した CRuby の test-unit の形（CRuby の `test/ruby` へ上げるため）。make test では test-unit の要約を比べる | 生成物 |
| `t/cov/cases/*.rb` | 38 | 上の 2 つの元の DSL。`.harness-skip` を置いたので make test では流さない（rubyharness 17360cad、2026-12-24。CRuby も koruby も 5 行目の `cover` で NoMethodError になり、両方の stdout が空で一致して何も試さなかった） | |
| `t/syntax/hand_*.rb` | 3 | 手書きの構文の組み合わせ。README の生成物（`gen_syntax.rb`）は今の木に無い | |
| `t/cruby_cov` | 333 | CRuby 自身の C のカバレッジを埋めるために書いたもの（記録は `~/ruby/src/cov/docs/`）。CRuby 専用 | `.harness-skip` で make test では流さない |
| （README の）`t/method`・`t/spec` | 0 | `gen_golden.rb` の生成と、ruby/spec から式を抜き出す `gen_from_rubyspec.rb`。今の木には無い | |

ファイル名の読み方（規則は記録に無く、名前からの読み）:
- `<題>_<月日>.rb`。月日は足した日（`_1223` = 12/23）。月日の後の英字（`_1125c`・`_1123h`）は同じ日の束の区別と読める（推測）。
- 接頭辞は題の分野（`io_`・`argf_`・`string_`・`hash_` など、多い順に cov 403・argf 197・io 183・string 77・garuby 70）。
- `cov_<分野><番号>_<月日>`（例 `cov_fn86_1129`）はカバレッジの作業の何本目か。`w94c_`・`kfail…` のような接頭辞は、直した作業（team の worker）の名前。
- `KNOWN_FAIL.koruby*`・`KNOWN_TIMEOUT.koruby*` はテストではなく基準線。

#### dev_cmp（1 本ずつの確かめ）
- 守るもの: 直した 1 件が、素・STRESS 7 + PURGE・STRESS 64 + PURGE の 3 構成で CRuby と同じこと。worker は merge の前にこれまで済ませる。
- 由来: 流すファイルは直す件の再現と rubyharness のテスト。道具は 11/21 の todo の作業で作ったもの。
- 流し方: `DEV_SRC=<worktree> DEV_SP3_DIR=dev_<tag> bash ~/ruby/src/trials/2026-11-21-koruby-todo-small/dev_cmp.sh -3 file.rb`（sp3 / sp2 で build して流す。終わりは `DEV_SP3_END rc=`）。
- 限界: `sample/koruby/ruby_prism/` を作らないので、Prism を読むテストは新しい DEV_SP3_DIR で LoadError になる（12/06）。引数を渡せない。

#### CRuby の test-all（`test/`）と btest（`bootstraptest/`）

CRuby 自身のテストは、**定期の試験にも全体テスト（gate）にも入っていない。** 必要なときに手で流す道具だけがある。

- **test-all（`test/**/test_*.rb`）**
  - 道具: `tools/cruby_tests.sh DIR OUTDIR [JOBS]`。CRuby の `test/<DIR>/test_*.rb` を 1 ファイルずつ、`tool/test/runner.rb` で koruby と CRuby の両方に流し、`tests failures errors skips` を並べる。ファイルをまたぐ状態は持ち越さない（`make test-all` とは流し方が違う）。
  - 由来: CRuby の `test/`（`CRUBY_SRC`、既定 `~/ruby/src/master` の今の checkout）を写さずにそのまま流す。`ext/-test-/` の C 拡張は koruby 用に `tools/build_cruby_testext.sh` で build する。
  - 全部を流した記録は 1 回だけ（2026-11-23、sp3、CRuby e4e11a7147、koruby 4094a8440、`~/ruby/src/trials/2026-11-23-koruby-cruby-test-all`）:

    | | ファイル | 全部通った | 失敗あり | 件数の行が出ない | failures | errors | tests |
    |---|---:|---:|---:|---:|---:|---:|---:|
    | koruby | 708 | 556 | 125 | 27（異常終了 19、300 秒の時間切れ 8） | 409 | 3,299 | 19,013 |
    | CRuby | 708 | 682 | 26 | 0 | 11 | 1 | 21,558 |

    - errors 3,299 のうち 2,756 は `test/ruby/test_ast.rb` の 1 本（`RubyVM::AbstractSyntaxTree` が無い）、179 は `test_compile_prism.rb`。
    - 件数の行が出ない 27 本: mkmf 17 本（CRuby のビルドの木を読むので、インストールした CRuby でも通らない）、fiber 5 本・test_regexp・test_socket・test_zlib が時間切れ、test_settracefunc など。
    - ディレクトリごと（全部通ったファイル / ファイル数）: ruby 113 / 165、rubygems 155 / 162、-ext- 80 / 100、psych 43 / 48、openssl 35 / 35、optparse 16 / 16、uri 10 / 10。
  - その後、全部は流し直していない。`test/ruby` と `test/rubygems` だけは status のページのために流している（最後は 2026-12-03、koruby 37eb5ab59）:
    - `test/ruby`: 数えた 129 ファイル・6,951 テストで、失敗 + エラー 401（CRuby 自身は 11）。test_ast・test_compile_prism と、koruby で 0 件の 6 本は数えていない。最後まで走らなかった 7 本（bignum・memory_view・regexp・hash・set・struct・string）も数に入っていない。
    - `test/rubygems`: 163 ファイル・3,665 テストで、失敗 + エラー 16（CRuby 15）。
  - ほかに、引数の束縛を変えたときは `test/ruby` の test_keyword・test_proc を手で流す決まりがある。10/17 からの `test/ruby` の調べで見つけた差は、rubyharness の手書きのテスト（`*_1017.rb` など）と todo に移してある。
  - `test/ruby/enc/`（22 ファイル）は `cruby_tests.sh ruby` が直下しか見ないので、数に入っていなかった（todo）。
- **btest（`bootstraptest/test_*.rb`、35 ファイル）**
  - 道具（2026-12-24 に足した、team 96 の `src/`）: `btest_run.sh`（1 ファイルずつ `runner.rb` を CRuby で動かし、`--ruby=` に koruby / CRuby を渡す。CRuby の写しは書き換えず、`$OUT/w/bootstraptest` に patch した runner.rb とテスト file の symlink を作って流す）、`btest_skip.txt`（外すテストの一覧、下）、`btest_sum.rb`（ファイルごとの通った数 / 全部。テスト行も rc 行も無いファイルは FAIL）。写しは `cruby/<rev>/cruby-src` に `bootstraptest/` と `tool/` を足した（`mk_cruby_src.sh`）。
  - 外すもの（user の決定 2026-12-24）: `test_ractor`・`test_ractor_nt_switch` はファイルごと（247 テスト）、そのほかは、テストの本文に `RubyVM` の文字が出る 14 テスト（test_constant_cache 2、test_eval 1、test_gc 1、test_insns 1、test_yjit 7、test_yjit_rust_port 2）。行番号で外す（runner の `add_assertion` に 1 か所足した patch。runner に選ぶ仕組みは無い）。`RubyVM` の文字を含まず YJIT の API を使うテストがあるかは、残った失敗の本文を見ただけで、網羅は確かめていない。
  - 手元の数（2026-12-24、koruby は w96-b の 12219981b、CRuby 97ba7325bc、J=2、通った / 全部）: 外す前は koruby 2,042 / 2,162・CRuby 2,162 / 2,162（記録の 2,043 / 2,163 は test_fiber の数え方が 1 違う）、外した後は koruby 1,862 / 1,901・CRuby 1,901 / 1,901。外した後の koruby の落ちは 39 件（test_class 4・test_eval 5・test_flow 8・test_load 1・test_method 2・test_proc 2・test_thread 4・test_yjit 12・test_yjit_rust_port 1）。
  - 全体テスト（gate）の BACK の段に入れた。base と new で落ちた番号を比べ、new だけの落ちを FAIL に出す。
  - 2026-12-24 team 97 で足した確かめ: ファイルごとの runner の rc（`btest.<tree>.rc.txt`、rc が 2 以上のファイルは末尾 40 行を `btest.<tree>.killed.txt` に）と、ファイルごとのテストの数が koruby と CRuby で同じこと（違えば FAIL）。team 96 の `btest ko rc=143` は test_load の 2 番で target の koruby が SIGTERM で終わり、runner がその rc で抜けたもの（runner の出力 `#2 test_load.rb:17: SIGTERM`）。テストの数は 33 ファイルとも CRuby と同じで、途中で切れた数ではない。test_load 2 を直した後は rc が 2 以上のファイルは 0。
  - gate の数（sp3、team 97）: base 02729a7c0 は 1,871 / 1,901、new c89226bc2 は 1,880 / 1,901（new だけの落ち 0）。
- **`t/cov/cruby/test_*.rb`（38 本）は別物。** koruby のカバレッジのテストから生成した test-unit の形のファイルで、CRuby の `test/ruby` へ上げるためのもの。CRuby 由来ではない。
- **2026-12-24 の流し直し**（sp3、koruby dcf029598、CRuby 8c579c076a、`~/ruby/src/trials/2026-12-24-koruby-cruby-tests`）:
  - btest（初回）: 全部通ったファイルは koruby 24 / 35（CRuby 35 / 35）、テストは koruby 2,043 / 2,163。runner は koruby を相手に最後まで動き、35 ファイルで約 5 分（うち test_ractor が 196 秒）。落ちた 120 件のうち約 60 は Ractor の隔離の検査が無いこと、約 14 は `RubyVM::YJIT` があるのに `simulate_oom!` などが無いこと。残りは `class` の本体の `break` / `next`（8）、定数の探索（約 5）、`remove_const(:TrueClass)` の後の `true.inspect`（3）、動的な Symbol の alias（2）、SEGV 1 件（test_class 48、`Symbol.dup` の `allocate`）など。
  - test-all（720 ファイル）:

    | | ファイル | 全部通った | 失敗あり | 件数の行が出ない | failures | errors | tests |
    |---|---:|---:|---:|---:|---:|---:|---:|
    | koruby | 720 | 538 | 151 | 31 | 491 | 3,370 | 20,268 |
    | CRuby | 720 | 692 | 11 | 17（mkmf） | 12 | 2 | 23,122 |

    - 「全部通った」には、koruby では 0 件しか走らないファイル（CRuby では走る）が混じる: 11/23 は 556 のうち 80 本、今回は 538 のうち 43 本。実際に走って全部通ったのは 476 → 495 本。
    - 11/23 との差は koruby だけの結果ではない（CRuby もテストのファイルも変わった。悪くなった 93 本のうち 71 本はテストの側が変わっている）。本物の退行の数は切り分けていない。
    - errors の多くは今回も test_ast（2,826）と test_compile_prism（191）。
  - test-all はまだ全体テスト（gate）に入れていない（btest は入れた、上）。
  - Ractor のテスト（btest の test_ractor・test_ractor_nt_switch、test-all の `test_ractor*.rb`）は、当面は流さない・数えない（2026-12-24 に決めた）。
  - `RubyVM` を触るテストも、同じく流さない・数えない（同日）。btest の外し方は上。test-all は、2026-12-24 の koruby のログに `RubyVM` が出るファイル（test_ast・test_compile_prism・test_objspace・test_gc_compact・test_optimization・test_method・test_proc など 11 本）と `test_ractor*.rb`（11 本）で、一覧は team 96 の `src/testall_skip.txt`。記録の数の足し直し（流し直していない）で、720 ファイルの koruby: テスト 20,268・failures+errors 3,861 が、698 ファイルの 16,379・640 になる（CRuby は 23,122 → 19,233、14 のまま）。gate にはまだ入れていない。


#### ruby-bench の micro
- `make rubybench-all` が ruby/ruby-bench の 1 ファイルの micro を全部流して CRuby と結果を比べる。rubyharness の README には 26 / 31 が一致とある（日付は未確認）。
- 由来: ruby/ruby-bench（= yjit-bench）の clone（`apps/ruby-bench`、今の木は 09b76c8、2026-07-17）。`tools/rubybench.sh` が `run_benchmark` の shim を前に置き、`require_relative` を外して 1 ファイルに束ねる（手を入れている）。

#### soundness fuzzer
- 由来: koruby のために書いた生成器。slot・frame の bug が出た形を元にしている（ファイルの頭の注）。
- `ruby tools/fuzz_soundness.rb [limit]`。多重代入・配列 literal・利用者の演算子・rescue・closure を組み合わせた片を作り、SEGV と出力の差を拾う。最後に流した日・結果は未確認。

### GC

koruby は moving GC（既定の backend は copy_gen）なので、C のローカルに残った古いポインタと root の漏れが主な敵。動かす時機を増やし、古い番地を読めなくして、bug を確実な SEGV にする。

#### 環境変数（どれも koruby の実行時に効く）
| 変数 | 何をするか | 見つけるもの |
|---|---|---|
| `BARUBY_GC_STRESS=<N>` | N 回の確保ごとに GC（1 = 毎回）。`ASTRO_GC_STRESS` も同じ | 確保を跨いで持った値の rooting 漏れ |
| `BARUBY_GC_PURGE=1` | GC ごとに新しい面へ写し、古い面を `mprotect(PROT_NONE)`（copy と copy_gen だけ、12/03 から copy_gen も） | 動いた後の古いポインタを読む・辺の訪問漏れを、その場の SEGV に |
| `KORUBY_HW_CHECK=<N>` | GC ごとに、slots の high water から N 個が 0 でなければ abort | high water より上に書いた slot（後で root と読まれる） |
| `ARO_GC_MAJOR_EVERY=1` | 毎回 major GC | minor は old 世代と AST の node 単位を辿らないので、そちらの漏れ |
| `KORUBY_NODE_GC=<0..3>` | AST の node 単位の扱い。0 数えるだけ・1 解放せず PROT_NONE（guard）・2 解放（既定）・3 major を頼むが数えるだけ | 死んだ本体の node を読む |
| `ARO_GC_QUIET=1` | banner を消す | （STRESS の banner が子の koruby の出力に混ざって偽の FAIL になるのを防ぐ） |

- STRESS が効いた証拠は banner（`[aro_gc=copy_gen] STRESS … PURGE …`）。`make test STRESS=1` は最初に `stress-banner` で 1 回だけ出してから、本体は banner を消して流す。

#### make test STRESS=1 と make test-gc
- 由来: make test と同じ corpus。環境変数は ASTro の GC framework（`runtime/precise_gc`）のもの。
- `make test STRESS=1` の既定は `BARUBY_GC_STRESS=1 BARUBY_GC_PURGE=1 KORUBY_HW_CHECK=4096`（毎回の確保で GC、とても遅い）。`GC_STRESS_ENV=` で間隔を変える。gate は 64。
- `make test-gc`: STRESS 64 と 17（minor）→ STRESS 64 + 毎回 major の順に、`TIMEOUT=300` で流し、最初に落ちた回で止まる。落ちたファイルは `tmp/test-gc-fail/` に残る。
  17 の major は 300 s では足りない（Makefile の注: sstack_rescue_mro は 17 で 706 s、io_universal_newline_read は 263 s）。
- 判定: 素と同じ FAIL 以外が出ないこと。WHOLE_CRASH と TIMEOUT の節も読む（10/21 に FAIL の節だけ見て WHOLE_CRASH を見落とした）。
- 今の数（sp3、2026-12-23、master 3fffee75d）: STRESS 64 は FAIL 7,209・CRASH 0・TIMEOUT 3、64 + major は FAIL 7,206・CRASH 0・TIMEOUT 1。素との差は数行で、GC の順に出る CRuby 側の並び（`Object.subclasses` など、todo の記録）。
- 限界: 1 つの間隔は特定の時機しか突かない。gate は 64 だけで、7 や 17 は patterns と dev_cmp と test-build にしか無い。

#### patterns（gate の BACK）
- 由来: 2026-11-19 に AST の node の GC（node arena）を入れるときに書いた負荷パターン p01〜p20（trials/2026-11-19-koruby-node-arena の `src/stress/`）。p21（正規表現の slot）・p23（eval の局所変数）は、make test と p01〜p20 が拾えなかった不具合から足した。p22 の由来は不明。
- `~/ruby/src/trials/2026-12-23-koruby-todo-team94/src/stress/p*.rb` の 23 本（eval・再定義・load・Fiber・Thread・binding・ERB 風・正規表現・at_exit などの組み合わせ）を、
  `KORUBY_NODE_GC=2`（素・STRESS 64・STRESS 7）と `KORUBY_NODE_GC=1`（STRESS 7）の 4 構成で流し、STRESS の構成は `PURGE` と毎回 major を付ける。
- 標準出力と終了コードの両方を CRuby と比べる（make test と違い rc も見る）。2026-12-23 は 92 通りとも SAME。

#### leak-check
- 由来: koruby のために書いた scenario（`tools/leak_check.sh`）。
- `make leak-check`（`tools/leak_check.sh`）: bignum の limb・無名クラスのメソッド表などを STRESS の下で作り捨て、valgrind の definitely lost が小さいままか見る。valgrind が無ければ飛ばす。gate には無い。最後に流した日は未確認。

#### CodeQL（静的）
- 由来: koruby のために書いたクエリ。GC の bug を直すたびに「静的に捕まえられたか」を考えて足す決まり（09/29、memory feedback_gc_bug_codeql_gate）。どの bug から来た規則かは `codeql/README.md`。
- `make codeql-check`（`codeql/run.sh`）: koruby の build を CodeQL で追い、String / Array の生の buffer を GC が起きうる呼び出しの向こうまで持つ・GC 後の値を読む、などの規則（`codeql/*.ql` 26 本、規則の説明は `codeql/RULES.md`）を見る。
  各規則は先に fixture で自分を試験する（壊れたクエリが黙って通らないように）。温まった後で約 100 s、冷えていると 4〜7 分。
- 状態: 2026-12-18 の記録（todo teams の TEAMS.md、team 29）では、門番は value-read-after-gc 231 件（基準 40）で止まっていて緑でない。その後は未確認。gate には入っていない。
- 限界: 静的なので、moving GC の古いポインタを全部は捕まえない（memory feedback_stress_purge_frequency）。`codeql/run.sh` は同じ木を make clean するので、gate や AOT の焼きと同じ木で流さない。

#### Lean の証明
- 由来: koruby のために書いた証明（`lean/`、Lean 4 core のみ）。
- `make lean-check`（`cd lean && lake build`）: GC の規則（Borrow・Rooting・RootingCF の 3 ファイル）を、小さな抽象機械と検査器と健全性の定理として書いたもの。C のコードそのものは検査しない。

#### GC backend の点検
- `tools/gc_stress_sweep.sh [backend...]` が backend ごとに corpus を STRESS + PURGE で流す（`make GC=<name>` で build）。koruby が使うのは copy_gen。
  12/05 に GC=mark（動かさない backend）で出た差は todo.md「GC=mark の koruby で出る差」にある。定期には流していない。

### AOT・PGO・code store

`make test` は code store を使わず、SD（部分評価で作った機械語）を走らせない。AOT・PGO の正しさはここでしか見ていない。

#### アプリの checksum（gate の BACK）
- 由来: 外の app を clone して、driver で手を入れて流す。
  - DOOM: khasinski/doom（`apps/doom`、今の木は d1e3bfb、2026-05-11）と shareware の WAD。`tools/doom.sh` が全部を 1 ファイルに束ね、固定の視点で描いた framebuffer の checksum を出す。
  - rubykon・ruby-json: ruby/ruby-bench の同梱（09b76c8）。rubykon は seed を固定し、best move だけを取り出す専用の driver、ruby-json は結果を JSON.generate で正規化した checksum。
  - optcarrot: mame/optcarrot の clone（`sample/abruby/benchmark/optcarrot`、commit 9c88f5f、2026-02-04）。`lib/optcarrot/config.rb` に手元の変更があり、`bin/runtest`・`node.def` が足されている（中身は見ていない）。gate はこの木を写して送る。
  - rubyboy（rubyharness にあり gate には無い）: sacckey/rubyboy の a60a944（setup で固定）と同梱の ROM。
- 4 本を `--aot-compile` してから `--compiled-only` で流し、checksum を CRuby（optcarrot は koruby の `--plain`）と同じか見る。
  | 本 | コマンド | 2026-12-23 の checksum（base・new 同じ） | 所要 |
  |---|---|---|---|
  | DOOM（E1M1 の描画） | `make doom-aot` | 17930386881013214317 | 約 140 s |
  | rubykon（囲碁の MCTS、games=20 size=9 iters=100） | `make rubykon-aot` | 9790906500116479299 | 約 7 s |
  | ruby-json（itrs=200） | `make ruby-json-aot` | 14207606204983450109 | 約 16 s |
  | optcarrot（180 フレーム） | `make optcarrot-aot FRAMES=180` | 59662 | 約 21 s |
- rubyharness には ほかに rubyboy・protoboeuf・etanni・json-parse・knucleotide の `*-aot` がある（README に CRuby と一致と書かれた時点の記録、gate には無い）。
- 限界: gate の AOT の段は SD の数（tops / bound）を progress に出し 0 なら FAIL にする（下の「守られていない所」。2026-12-24 から、sp3 ではまだ流していない）。`--compiled-only` なので、app の body が interp に落ちると `compile-miss` で止まる。
  AOT の焼きの make が落ちても koruby は exit 0 になる（memory feedback_aot_bake_make_failure_silent）。

#### PGO の段（gate の BACK、2026-12-23 から）
- 由来: 12/23 に team 92 が足した段。optcarrot・ruby-json は上と同じ。evalbind（`src/pgo_evalbind.rb`）は手書き、callentry は rubyharness の `cf_call_entries_1223.rb`。
- `src/pgo_stage.sh` が 4 本（optcarrot 180 フレーム・ruby-json・evalbind = 文字列の eval で定義した本体を 100 回以上呼ぶ・callentry = `t/hand/cf_call_entries_1223.rb`）を、
  CRuby → `--aot-compile` + `--compiled-only` → P の採取（`--plain` + `KORUBY_PROFILE`）→ `--pg-compile` → 走行（`ASTRO_AOT_STRICT=1`）→ `KORUBY_EVALBIND_OFF=1` の走行、と流す。
- PASS の条件: 全部 rc 0、要の行が基準・AOT・採取・PGO で同じ、決定の付いた本体が 0 でなく全部結べた、走行で決定の付いた本体が結ばれた数（run_bound）が 0 でない、evalbind は OFF の時より多く結ぶ（負の対照）。取れなかった数は 0 でなく FAIL にする。
- 2026-12-23 の数（base・new 同じ）: optcarrot bound 261 / run_bound 200、ruby-json 33 / 28、evalbind 13 / 12（lazy 912、OFF 601）、callentry 98 / 36。
- `ASTRO_AOT_STRICT=1`: koruby では「走った top と本体のどれにも SD が当たらなかった」ときだけ落ちる（main.c）。一部だけ interp に落ちたことは見ない。

#### make test-build
- 由来: koruby のために書いた 2 本（`tools/build_test/`、2026-12-07 に足した）。
- `tools/build_test/*.rb`（今は lit_obj・mb_str の 2 本）を `--build` で実行ファイルにし、interp の出力と比べる。素と STRESS 17 + PURGE で、4 通り。2026-12-23 は ok 4 / fail 0、約 5 分。

#### make test-sd-entry
- 由来: koruby のために書いた fixture と機械語の検査（`tools/sd_entry/`）。
- PGO で焼いた SD が C のメソッドを呼ぶとき、呼び出しが直接で、SD の入口の push が増えていないか（その場に展開した版を負の対照に、上限 3）を機械語で見る。gate には無い。

#### KORUBY_POOL=0
- 生成器の非 pool の形（論文用に残す）。12/09 の記録（todo.md）: POOL=0 の make test は pool と同じ（失敗・timeout とも一致）、optcarrot AOT は 3 回 59662。
  wasm の build・POOL=0 の STRESS・rubyspec は未確認と書かれている。12/23 の callfix では新しい 2 本を plain・AOT で確かめた。定期には流していない。

### rubyspec

- 守るもの: ruby/spec の core / language / library を本物の mspec で流した結果が、基準から悪くならないこと。
- 由来: CRuby の repo の `spec/ruby`（ruby/spec の写し）と `spec/mspec`。gate は CRuby の CREV（今は 8c579c076a）を `git archive` で書き出した写し（`mk_cruby_src.sh` → `~/ruby/src/trials/2026-12-15-koruby-todo-teams/cruby/<CREV>/cruby-src`）を使う。spec の中身は書き換えず、外すファイルの一覧も無い（`sweep.rb` に skip は無い）。基準の baseline.tsv は 2026-12-22（92c26a831）に CRuby 3732ab9a9f の spec で取り直したもの。
- 仕組み: `tools/spec_sweep/gate.rb` が `sweep.rb` で全部を流し、`tools/spec_sweep/baseline.tsv`（3,765 ファイル）とファイルごとに比べる。
  failures + errors が増えた・要約を出さなくなった（WFAIL）・基準にあったファイルが消えた、のどれかで落ちる。同じ木では 3 回とも同じ表（11/20）なので、許容幅は置いていない。
- 流し方: `make rubyspec`（`JOBS=`、既定 16。`KEEP=out.tsv` で表を残す）。基準の取り直しは `make rubyspec-update`（退行があると断る）。CRuby や spec が動いたときだけ `REBASE=1 … --update`。
- 今の数（sp3、CRuby 8c579c076a、2026-12-23）: 3,765 ファイル、32,932 pass・F 40・E 16・WFAIL 0、約 55 s。status.html（2026-12-03）は 99.74%（32,869 / 32,954 例）。
- 経過と外した領域は [rubyspec.md](rubyspec.md)（8/21 までの記録）。
- 限界: spec の写しは CRuby の版ごとに作り直す（MANAGER_BRIEF、`cruby/<CREV>/`）。全体の pass の増減は退行の判定に使えない（pass は examples − fail − err なので負になりうる）。

### C 拡張・並行

#### make cext-test
- 由来: `api_test.c` / `api_test.rb` は koruby のために書いたもの（CRuby の header にもそのまま build できる形）。digest は CRuby の `ext/digest` と `test/digest`（gate では cruby-src の写し）を、手を入れずに build して流す。
- `cext/test/run.sh`: C API の試験の拡張（`api_test.c`）を CRuby 用と koruby 用に build し、`api_test.rb` の出力を比べ、koruby をもう一度 STRESS + PURGE で流す。
  続いて `cext/test/digest.sh` が CRuby の ext/digest を koruby 用に build し、CRuby の test/digest を流す。
- 2026-12-23: 222 例、diff 0、STRESS + PURGE の diff 0。test_digest は 126 tests 中 6 failures で、make の rc は 2（base・new とも同じ）。この 6 件の中身は未確認。

#### make test-blop
- 由来: rubyharness の手書き（`t/hand/blop_*.rb`・`tcp_connect_many_threads_*.rb`）。
- `tools/test_blop.sh`: IO の待ちの engine 3 つ（poll の `./koruby`・`./koruby_epoll`・`./koruby_uring`）で、`t/hand/blop_*.rb` と socket の試験を素と STRESS 64 + PURGE で流し、CRuby と比べる。
  2026-12-23: 30 runs（5 本 × 3 engine × 2）、0 differ。

### 総当たりと回帰

#### 呼び出しの地点の cache の総当たり（2026-12-23）
12/23 に、1 つの地点の inline cache を、違う形の呼び出しが使い回して SEGV する不具合が続けて出た（下の「守られていない所」）。その形を表にして全部の組を流す。
由来: `lead_*` は lead が 2e08a86ff の直しと一緒に書いた（rubyharness 3bd08f8）。`cf_*` は callfix の作業（trials/2026-12-23-koruby-callfix、rubyharness fb3d686）が Codex と Claude の review の指摘から書いた。
| ファイル（rubyharness `t/hand/`） | 守るもの |
|---|---|
| `lead_blk_site_matrix_1223.rb` | 1 つの地点をブロック無し・有りの全部の順で呼ぶ × 届くメソッドの種類（attr_reader・define_method・alias・C の関数・private / protected・method_missing など） |
| `lead_blkfwd_ic_1223.rb` | 受けたブロックを渡す地点（`def f(&) = x(&)`）の cache を、ブロック無しの最初の呼び出しが埋めた後 |
| `cf_call_entries_1223.rb` | 長さの違う splat・キーワードとして書いた Hash・後から足した initialize など、呼び先が変わる地点（AOT / PGO では最初の呼び先に結ばれる） |
| `cf_interrupt_entry_args_1223.rb` | メソッドの入口で割り込み（trap・thread の切り替え）が起きても引数が壊れない。局所変数より多い引数の形も |
- 流し方: `--plain` と AOT の両方で（MANAGER_BRIEF の決まり）。`cf_call_entries_1223` は PGO の段の callentry でも流れる。
- 確かめ用の版: callfix（trials/2026-12-23-koruby-callfix）の `src/int_poison.patch` は、`KORUBY_INT_POISON=1` で割り込みを見る所すべてで割り込みを起こし、使ってよい slot を書き換える。確率に頼らず必ず壊す。master には入っていない。
- 新しい形の入口を足したら、表にもその形を足す。

#### garuby から来た形（2026-12-24）
- `t/hand/garuby_*_1224.rb`: 別の Ruby 実装 garuby で見つけた bug の形（JIT の前提が崩れる再定義・ブロックの脱出・backtrace の frame・境界の値など）。
- 由来: 別の session（jissan、garuby）が見つけた bug の形を rubyharness に入れたもの（9489029 と ea0da99、2026-12-23）。koruby の不具合の再現ではない。
- 本数: 今 70 本（2026-12-24 に数えた）。todo.md の記録では、最初の 50 本（rubyharness 9489029）を koruby 2e41e433f で流して 36 本が一致、差は todo.md「jissan（garuby）から」に 6 項目。原因は未調査。

#### 直した不具合の回帰
- 由来: 直した件ごとの再現を書き直したもの。
- 直した件ごとに `t/hand/<作業名>_<題>.rb` を足す（例: `w94c_private_operator.rb`）。CRuby master と素・STRESS 64 で一致するものだけを入れる。

### gem・ライブラリ

#### gem の drop-in
- 由来: gem 自身のテスト。その日の HEAD か release の tag を clone した（131 gem は 09/25 に clone し直し、commit は `corpus_shas.tsv`、w20 は release の tag）。依存は専用の gemhome に入れる。CRuby 側が走らないファイルは分母から外す。
- 有名 gem のテストを 1 ファイルずつ CRuby と koruby で流し、要約の行（`N tests, F failures, E errors`）が同じものだけを「一致」と数える。記録は `~/ruby/src/trials/2026-09-19-gem-dropin/PROGRESS.md`（README の表が要約）。
- 数（README の表、2026-09-27 時点）: 131 gem 4,908 ファイルで CRuby と要約が違うのは 15、追加 39 gem 436 ファイルで 3、追加 24 gem 739 ファイルで 2 など。w20（188 gem、10/26）は CRuby 側だけ作り、koruby は流していない。
- 限界: 10 月の後は全体を流していない。gate には入っていない。共有の gemhome を使わない（memory feedback_shared_gemhome_isolation）。

#### library
- 標準ライブラリの壊れは corpus では見えない（corpus は `require "uri"` などをほとんど読まない）。今は `make rubyspec` が library も流す。手早くは `./koruby -e 'require "uri"; p URI.parse("http://a/b")'`。

### review

- 呼び出しの道・inline cache・GC の rooting・引数の束縛を触る枝は、gate の前に書いた人とは別の review を通す（Codex。断られたら別の Opus）。PGO・生成器を変えた枝も（MANAGER_BRIEF、2026-12-23）。
- 必ず見る点: 1 つの地点の cache を違う形の呼び出しが使い回していないか（ブロックの有り無し・引数の数・キーワード・splat・method_missing で method が NULL・attr_* / define_method / Kernel の関数）。cache を埋める所と使う所の全部の組で条件を突き合わせる。
- 指摘は再現を自分で確かめてから採り、採った / 外したを理由つきで残す。直しも gate を待ってから merge し、master が落ちていて急ぐときは先に元の merge を戻す。
- 12/23 の実績: 12/23 の SEGV 2 件はどちらも review（Codex）と別の作業で見つかり、gate では見つかっていない。team 94 の review（Opus 2 本）は退行 1 + 4 件と、前からの不具合（定数の `**=`・Hash の subclass の `new(&pr)` の SEGV など）を見つけた。

### 速さの退行の見方（試験ではない）

- 数字は sp4 で取る。`bench-lease claim "<目的>"` → 各実行の直前に `bench-lease check` → `bench-lease release`（sandbox の外で）。sp3 も同じ lease（`BENCH_HOST=sp3`）。他人の lease は消さない、`release --force` は user の許可を得てから。
- 1〜2% の差は命令数で決める。ただしインライン展開など機械語の形を変える手は cycles で見る（命令数が 4% 減って cycles が 4% 増えた例、11/07）。
- ベンチの集合の平均は出さない。ベンチごとの値を反復とばらつきつきで出す。
- 道具は `make bench-report`（`bench-report/` に残す。各セルは CRuby と出力を比べ、違えば MISMATCH）、`make optcarrot-report`。表は 6 列（CRuby interp / YJIT / ZJIT と koruby interp / AOT / PGO）。経過は [perf.md](perf.md)・[pgo.md](pgo.md)。
- 速い道の変更は、gate の他に、objdump で速い道の node の本体が変わっていないか・`--plain` の命令数を見る（team 94 の記録の形）。

### そのほかの記録

- cokoruby（保守的 GC にした koruby）: koruby を変えたら変換し直し（`m3/sync_*.sh`）、make test で koruby に無い失敗を比べる。記録は `~/ruby/src/trials/2026-12-05-coruby/README.md`。
- [status.html](status.html): 互換と性能の指標を、計測日・commit・比べた CRuby の版つきで載せる（今の版は 2026-12-03）。区切りごとに更新して artifact も publish し直す（作るのは `~/ruby/src/trials/2026-09-30-koruby-status-artifact/make.sh`）。

## 全体テスト（gate）

merge が溜まってから（前回の gate 以降の koruby の merge が 5 件前後、または GC・パーサ・cref など広く効く変更を含むとき）、base（前回の gate の commit）と new（今の master）を sp3 で同じ手順で流して並べる。
個々の件は worker の段階で dev_cmp まで済ませておき、gate で新しい失敗が出たら原因の commit を特定して直すか戻す。

### 道具（最新の team の `src/`、今は `~/ruby/src/trials/2026-12-23-koruby-todo-team94/src/`）
- `ab_go.sh`（手元）: base と new を `git archive` で書き出し（prism の submodule と optcarrot も）、手元と sp3 の CRuby が道具の CREV と同じ版か確かめ、`bench-lease claim` → rsync → sp3 で `ab_sp3.sh` → log を引き取る → sp3 の作業木を消す → release。終わりの印は `GO_END`。
- `ab_sp3.sh`（sp3）: 前半。最初に参照の検査の自己試験（refcheck: SEGV で死ぬ偽の参照が REFBAD 1 になること）。各段の前に lease がまだ自分のものか確かめる。
- `ab_sp3_back.sh`: 前半 + BACK。`gate_all.sh` が前半と BACK を続けて流す（終わりの印 `GATE_ALL_END`）。
- `pgo_stage.sh`: PGO の段。`ab_cmp.rb`: 下の比べ方。

### 段（1 本の木、sp3、2026-12-23 の secs）
| 段 | 中身 | 守るもの | 所要 |
|---|---|---|---|
| build | `make -j12 koruby koruby_regex.so prelude_ast.so ruby_prism/.done`、警告の数 | build が通る・警告 0 | 約 45 s |
| root | `make root`（CRuby の stdlib・rubygems・bundled gems の写し） | | 約 30 s |
| test | `make test TIMEOUT=60 SKIP_LIST=KNOWN_TIMEOUT.koruby`（`--rc-diff` 付き、2026-12-24 から） | 互換 | 約 147 s |
| s64 | 同 + `STRESS=1`、`BARUBY_GC_STRESS=64 BARUBY_GC_PURGE=1 KORUBY_HW_CHECK=4096`、TIMEOUT=300 | rooting・古いポインタ | 約 400 s |
| s64major | 同 + `ARO_GC_MAJOR_EVERY=1`、TIMEOUT=600、`KNOWN_TIMEOUT.koruby.stress_major` | old 世代・node 単位 | 約 765 s |
| rubyspec | `make rubyspec` | spec | 約 55 s |
| BACK: cext-test | | C API | 約 16 s |
| BACK: test-blop | `make -j4 test-blop` | IO の engine | 約 78 s |
| BACK: AOT 4 本 | doom・rubykon・ruby-json・optcarrot の checksum と SD の数（tops / bound。0 なら FAIL、2026-12-24 から） | AOT の SD | 約 185 s |
| BACK: pgo | 4 本 | PGO の採取・焼き・結び | 約 77 s |
| BACK: test-build | | `--build` | 約 300 s |
| BACK: btest | CRuby の `bootstraptest`（Ractor・RubyVM の分を外す）の通った数を base と new で並べ、new だけの落ちを FAIL | 互換の入口 | 未走行（手元で koruby 約 3 分） |
| BACK: patterns | 23 本 × 4 構成 | GC の構成ごとの組み合わせ | 約 110 s |

2 本の木で、前半は約 48 分（17:39〜18:28 UTC）、BACK は約 28 分（17:07〜17:35 UTC）。wasm・railsbench・gem・CodeQL は流さない。
BACK は PGO / AOT / parse.c / node.def / code store / main.c の `--build` を変えたときに流す。CRuby の参照の出力は sp3 で毎回作るので、置き場は無い。

### base と new の比べ方
- 段ごとの数（progress の行の `TOTAL` と rc、`rcdiff=`）を並べる。`src/ab_rcdiff.rb <base の test.log> <new の test.log> ...` は、new にだけある RCDIFF（終了コードが CRuby と違うファイル）を `NEW_RCDIFF` で出して exit 1 にする。数の差は CRuby の .ref 側の揺れや直った分が混ざるので、それだけでは決めない。
- `ruby ab_cmp.rb <keep_base> <keep_new>`: テストごとに、違う行の集合（参照の行の中身で）を base と new で比べ、new だけで違う行を出す（`MORE <test> base=… new=… new-only-ref-lines=…`、`NEWFILE`）。一時ファイル名・時刻・木のパス・pid・番地は比べる前にならす。
- rubyspec は `spec.<tree>.tsv` を並べ、baseline からの退行（`NO REGRESSIONS`）を見る。
- CRASH・WCRASH・TIMEOUT の行も読む。REFTO・REFBAD が 0 でなければ、その段はそこで止まる（参照が壊れたものを koruby の FAIL と数えない）。

### 結果の読み方
- new だけの失敗は、1 本ずつ単体で流し直して本物か確かめる。本物なら原因の commit を探し、直すか戻す（分かって残すときは todo に書く。例: team 94 の cov_fn147 の 2 行）。
- CRuby 側の揺れ: 同じテストで base も違っていて、new で違う行の中身だけが変わったもの（時刻・PID・ハッシュの順・GC の順で並びが変わる `Object.subclasses` など）。2026-12-23 は exc87・implconv349・opt_ltlt・hashdef112・fn109・fn197 がこれだった。
- 既知の flake（todo.md に記録）: crash_report_1022 の 9・10 行目（SIGABRT で死んだ子がクラッシュレポートを書かないことがある、STRESS の gate で 40 回に 2 回ほど）、builtin_subclass_hash_eql_caseeq の 1 回だけの不一致、cstack_overflow_1206 の CRuby の参照が eval のスタックあふれの後に malloc で止まること（数 % の走行、ref は 1 回流し直す）。
- 2026-12-23 の例（base 2e41e433f、new 3fffee75d）: FAIL は test 7,830 → 7,224、s64 7,814 → 7,209、s64major 7,812 → 7,206。CRASH は 3 段とも 2 → 0。rubyspec は base・new とも 32,932 / 40 / 16。`ab_cmp` の new だけの行は 8〜12 行で、本物の退行は cov_fn147 の 2 行だけ。
- テスト 1 本ごとの出力（`keep_*`、1 回の gate で約 600 MB）は、差を調べ終えたら消す。次の束を選ぶ `topdiff.sh` に使う最新の `keep_test.new` だけ残す。

## 守られていない所

記録から分かるもの。推測は推測と書いた。

- **make test は AOT を焼かない。** 地点の呼び出しを最初の呼び先に結ぶ形（call 命令の書き換え）・SD の入口の形は、BACK の AOT 4 本・PGO の段・総当たりの表を AOT で流したときにしか通らない（callfix README「make test は SD を走らせないので、1 はここでだけ見える」）。
- **gate と STRESS を通った変更から SEGV が出た（2026-12-23）。** 4052817a9（pgo-batch2 の merge）の後、受けたブロックを渡す地点（`def f(&) = x(&)`）で、ブロック無しの呼び出しが埋めた cache をブロックつきの呼び出しがメソッドの種類を見ずに使い、SEGV した。
  直し（d486e29e2）は、method_missing で method が NULL の cache を使う別の SEGV を入れた（gate で WHOLE_CRASH 40）。2e08a86ff で直し、総当たりの表を足した。見つけたのは Codex の review と別の作業で、gate ではない。表は今ある形だけを網羅する。
- **標準エラーは make test で比べない。終了コードは `--rc-diff` を付けたときだけ。** 素の make test では、出力が同じで koruby だけ 0 以外で終わっても PASS になる。gate は 2026-12-24 から `--rc-diff` を付け base / new で比べる作りにしたが、sp3 ではまだ流していない。警告の文面の差は stdout に出す形にしたテストでしか見えない。
- **`t/cov/cases/*.rb`（38 本）は 2026-12-24 に make test の対象から外した**（`.harness-skip`）。koruby 側でも 5 行目の `cover` で NoMethodError になるのを 1 本で確かめた。生成された `gen/` の方は今まで通り流れる。
- **wasm の build は 2026-10-09 から止まっている**（CLAUDE.md、todo.md「wasm のほうもたまには見といて」）。定期の点検は無い。
- **`KORUBY_POOL=0` は build と小さいプログラムだけ。** make test と optcarrot AOT は 12/09 に一度流した。POOL=0 の STRESS・rubyspec・wasm は未確認（todo.md）。
- **railsbench の出力の中身は見ていない。** 速さを測るだけで、正しさは確かめていない（railsbench-pgo README の確かめていないことの節）。gate にも無い。
- **AOT の SD の数は、gate の progress に出すようにした（2026-12-24、sp3 ではまだ流していない）。** 4 本の AOT の段は `KORUBY_PROFILE_VERBOSE=1` を付け、`--compiled-only` の走行が終わりに出す `koruby: lazy bind: tops bound T, bodies waiting W, ran R, bound B, not bound N` を `sd[tops=… ran=… bound=… notbound=…]` として progress の行に載せ、行が無い・T + B が 0 なら `FAIL` の行を足す。
  手元の optcarrot（10 フレーム）の AOT は tops 11・ran 1450・bound 1036・notbound 414。ただし T + B が 0 でないだけでは「app の SD が使われた」とは言えない: 焼かずに interp で流しても tops 10・bound 611（prelude の preload の SD）になる。app の body が interp に落ちたかを見るのは `--compiled-only` 自身の `AOT compile-miss`（空の store で流すと `(program root)` で出て止まる。手元で確かめた）で、これは元からあった。
- **gate の STRESS は間隔 64 だけ。** 64 では 1 sweep に 1 度しか出ない bug があった（10/30）。7・17 は patterns・test-build・dev_cmp だけ。
- **CodeQL は gate に無く、12/18 の時点で緑でない**（value-read-after-gc 231 件、基準 40）。その後は未確認。leak-check・lean-check・test-sd-entry・gem の drop-in・CRuby の test/ruby・library 以外の標準ライブラリのテストも gate に無い。
- **gem の drop-in は 10 月から全体を流していない。** eval / cref の変更は c 系の gem を流す決まりだが、どこまで守られているかは未確認。
- **digest の 6 failures**（cext-test の rc=2）は base・new とも同じで通しているが、中身は未確認。
- **`t/hand` の一時ファイルの残り（2026-12-24 に直した）。** 残っていたのは `io_tmp_*`・`argf_tmp_*`・`rp_tmp_*` のディレクトリと `argf_limit_tmp_*.txt`・`syntax_check_warnings_tmp_*.rb` の計 325 個（`.rb` を含むディレクトリは 0）。どのテストも最後まで走れば自分で消す（`ensure`）ので、上限で殺された走行（STRESS・時間切れ）の残りだった。5 本の作り先を `Dir.tmpdir` にし（rubyharness bfbc4f1d。`param_gc_paths_1021`・`file_read_rb_binary_1022` の cwd の `pgc_tmp.txt`・`rbm.dat` も）、CRuby と koruby の出力が同じことを確かめた。残りは消した。
  `/tmp` にも同名のものが 533 個あるが、手元の他の走行の分で、手を付けていない。`t/hand` の未追跡のうち `out.cr`（12/06）は、どのテストも作らない（grep で 0）ので残してある。
- **既知の失敗が多い。** FAIL 7,224 行（12/23）は位置の比較なので、1 か所の差の後ろにある本物の退行が隠れうる。base との差で見るので、base で既に違っていた行の中の退行は、参照の行の中身が同じなら見えない（`ab_cmp.rb` の作りからの推測）。

## 罠

- STRESS の変数名は `BARUBY_GC_*` か `ASTRO_GC_*`。`KORB_GC_STRESS` は無く、黙って効かない（08/13 に丸一日 no-op）。banner で効いたことを確かめる。
- STRESS は間隔を振る（64 だけで済ませない）。WHOLE_CRASH と TIMEOUT の節も読む。
- copy_gen の PURGE は 12/04 に実装された。11/04〜12/03 の「STRESS + PURGE で差 0」は PURGE が効いていなかった時期のもの。
- `make 2>&1 | grep error` は build の失敗を隠す。古い binary が残って試験が通って見える。make の rc を見る。
- gate が使う木で make しない・ソースを書き換えない。作業は別の worktree で（10/24 に gate を止めた）。prelude / lib の .rb も走行中は触らない。
- C を変えたら `code_store/` と `preload_store` を消す。止められた gate を流し直す前も消す（焼きかけで AOT が全部 compile-miss）。
- 比べる CRuby は `~/ruby/install/master`。koruby の Makefile は `RUBY` を決めておらず、harness の既定は PATH の `ruby` なので、`RUBY=` を付ける（PATH の 4.0 系は偽の修正の元）。
- CRuby の版が変わったら、spec の写しと rubyspec の baseline を作り直してから流す。CRuby の変更から来る差は base にも出るので、それで切り分ける。
- fixture は CRuby でも最後まで走って rc 0 で終わるか先に確かめる。両方が同じ所で落ちると「一致」に見える（11/11 に 4 回）。
- 差の確かめは `p` で型まで見る（`puts` は String と Location の差を消す）。
- `make test CAT=` は先頭一致。全体は `CAT` なしで。
- ruby / koruby を手で流すときは上限を付ける: `systemd-run --user --scope -q -p MemoryMax=4G -p MemorySwapMax=0 timeout -s KILL <秒> <コマンド>`、`ulimit -c 0`（moving GC の core は 100 GB を超え、11/27 に / を埋めた）。
  ただし make test 全体を 1 つの scope に入れると、CRuby の参照走行（`Marshal.load` で 7 GB、cov_branch16 / 26 は 1 本で 16 GB）で scope ごと OOM で止まる（12/22、todo.md）。
- 手元（sp1）は共有機。make は -j4 まで、試験の並列度は 2。足りなければ sp3（lease を取る）か sp2（負荷を見て、lease なし）。
- sp3 の lease は自分の名前で取って、終わったら返す（手で取ったものもその場で）。subagent どうしで lease の持ち主の名前は同じなので、自分で取っていない lease を返させない。
- rubyspec の gate は sandbox の中で流すと err が増える。`/tmp` の bundle の autoload・fork した孤児で runner が止まる偽情報がある（memory feedback_rubyspec_gate_artifacts）。
- `/tmp` は 16 GB の tmpfs。一時ファイルは作業ディレクトリの `tmp/` へ（rubyspec の `SWEEP_TMP=/tmp/ksw` だけは UNIX socket のパスが短い必要があって例外）。
- テストの出力（`keep_*`）は差を調べ終えたら消す。sp3 / sp2 に送ったソースの写しも消す。
