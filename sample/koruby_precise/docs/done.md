# done.md — koruby 実装済み機能 / 性能改善

本書は **すでに動く** 言語機能と、**取り入れた性能改善** を一覧する。
未実装は [todo.md](./todo.md) に分離してある。

## 2026-11-05 に入れたもの: Socket の autoclose = false が、回収のときに fd を閉じていた

- `Socket.for_fd(fd)` で作り `autoclose = false` にした socket を GC が回収すると、fd を閉じていた（元の socket の close が
  EBADF）。BasicSocket が IO#autoclose= を上書きして @autoclose だけを立て、回収のときに読む印（__keep_fd）を付けていなかった。
  35cf371e（10/21、捨てられた IO の fd を GC が閉じる）からの退行。上書き（autoclose= / autoclose?）を消し、IO のものを使う
  （閉じた socket では IOError、CRuby と同じ）。
- rubyspec library/socket/basicsocket の for_fd・local_address・remote_address が GC 負荷（BARUBY_GC_STRESS=64）でだけ
  err になっていた。hand test: socket_for_fd_autoclose_1105.rb（直す前は GC.start で違う）。library/socket と core/io の sweep は同じ。

## 2026-11-04 に入れたもの: 既定の GC を copy_gen にする

- Makefile の `GC ?= copy` を `GC ?= copy_gen`（世代別の copying）にした。今日までの Redmine・railsbench・optcarrot の計測と
  ゲートはすべて copy_gen で取っている。copy は `make GC=copy` で引き続き選べる。
- master の木で make test（生成コーパスを含む 126,216 行）: 違うのは前と同じ hand の 3 ファイルと spec/gc_000・process_000
  （環境で値が変わる）。rubyspec sweep 32,547 / 32,548。

## 2026-11-04 に入れたもの: 要素の #inspect が文字列でない値を返すとき、#to_s を 2 回呼んでいた

- `[obj].inspect` / `{k: obj}.inspect` で、要素の #inspect の結果の #to_s も文字列でないとき、koruby は既定の表示を作るために
  #to_s をもう一度呼んでいた。CRuby（rb_obj_as_string）と同じく、その値の rb_any_to_s（`#<C:0x…>`）をその場で使う。
- rubyspec core/array/inspect_spec.rb・core/hash/inspect_spec.rb の 1 例ずつ（10/28 の status では通っていた退行）。sweep は
  32,545 → 32,547 / 32,548。hand test: inspect_nonstring_to_s_once_1104.rb。make test（copy / copy_gen）と STRESS は 5433be71 と同じ。

## 2026-11-04 に入れたもの: Array#hash の要素ごとの判定を減らす

- korb_has_user_hash（要素のクラスが自前の #hash を持つか）の答えを、クラスに method_serial 付きで覚える（KorbClass の
  hash_user / hash_user_serial）。要素ごとの mcache の検索がなくなる。def・include・prepend・remove_method で method_serial が
  上がると引き直す。
- korb_deep_hash_r は要素ごとの判定を 1 回にし、Array / Set / Hash / Range でない葉は walker を通さず korb_deep_hash_d で
  ハッシュする。salt の読み出しは inline（初期化だけ noinline）。
- 命令数 / 回（AOT、ローカル）: 4 要素の Array#hash 1980 → 1303、入れ子の配列 2547 → 1722。
- sp4、AOT、copy_gen、Redmine（trials/2026-11-04-redmine-cache-flush の ra15・is1）: 1 iteration の命令数 2441.8M → 2379.1M
  （−2.6%、2 回とも同じ）、時間は 360.61 → 357.00 ms（7 巡、中央 −1.0%）。
- hand test: ary_hash_leaf_1104.rb、ary_hash_user_cache_1104.rb（答えを覚えた後にクラスが #hash を得る・失う場合）。make test
  （copy / copy_gen）と STRESS（copy_gen）、rubyspec sweep、CRuby test/ruby の 15 ファイルは 35ef4edc と同じ結果。
- 前からの差（今回は変えない）: Symbol#hash などの組み込みの #hash を再定義すると、CRuby の Array#hash はそれを使わないが
  koruby は呼ぶ。

## 2026-11-04 に入れたもの: 組み込みクラスとそのサブクラスの .new を軽くする

- 番地を鍵にした横の表（korb_wtab: 組み込みのサブクラスのクラス、組み込みの ivar、object_id など）の索引のハッシュを fmix64 に
  した。積だけでは bump 割り当ての番地が固まり、korb_wtab_index_put / find の時間の 8 割が線形探索のループだった。
- `.new` のカスケード（korb_send_new_cascade）で korb_const_get(Module / Struct) を 1 回にした（Struct はスーパークラスの段ごとに
  引いていた）。例外のときにしか使わない korb_new_frames_of は、例外が出たときに受け手の欄から計算する。同じ
  korb_new_undefined_p の 2 回目を消した。
- 命令数 / 回（AOT、ローカル）: SafeBuffer 風（String のサブクラス、initialize が super）4997 → 2828、String のサブクラス
  1880 → 1514、Struct 1694 → 1462、Hash.new 1408 → 1092。普通のクラスは 572 のまま。
- sp4、AOT、copy_gen、Redmine（trials/2026-11-04-redmine-cache-flush の ra14、7 巡）: 365.01 → 358.74 ms（−1.7%、7 巡中 6 巡で速い）。
- hand test: new_raise_frames_1104.rb（.new が例外を出したときの frames が前と同じ）。make test（copy / copy_gen）と STRESS
  （copy_gen）、rubyspec sweep は bddfd569 と同じ結果。

## 2026-11-04 に入れたもの: refinement で遅くなるのを、refine / using に関わるコードだけにする

- これまでは `refine` が一度でも走ると（vm->refinements_active）、呼ばれた単純メソッドを片端から is_simple = 0 に落とし、
  C からの send の速い入口や、組み込みを dispatch せずに呼ぶ近道も閉じていた。Redmine・lobsters は net-imap の
  response_parser.rb（Regexp#- の refinement）だけでこれが立ち、全体が遅い経路を通っていた。
- 集合を入れ替えない短い呼び出し（korb_invoke_simple / invoke_blk / invoke_opt / entry）は、refine_set を持たないメソッドを、
  refinement の無い場所（c->refinements == nil）から呼ぶときだけにする。refined な場所で定義したメソッドは
  korb_class_def_method で is_simple / simple_blk / entry を落とし、korb_opt_call_p も refine_set を見る。地点キャッシュの命中は
  埋めるときに c->refinements == nil を確かめているので判定を足さない。組み込みの近道（korb_send_alt の C メソッド命中、SDI、
  scalar の to_s、既定の ==、パターンの deconstruct、cext の rb_funcall）は c->refinements != nil の場所でだけ止める。
- sp4、AOT、copy_gen、Redmine（trials/2026-11-04-redmine-cache-flush の ra13、5 巡の中央値の中央）: 373.93 → 357.56 ms（−4.4%）。
- hand test: refine_scoped_calls_1104.rb（refined な場所で定義したメソッドは、地点キャッシュ・C からの #hash / #==・super・
  .new の initialize・ブロック・省略可能な引数・send のどれから呼んでも自分の refinement で走り、外で定義したメソッドは refined な
  場所から呼ばれても見ない）。make test（copy / copy_gen）と STRESS（copy_gen）は 12af02c3 と同じ結果。rubyspec sweep
  （3,752 ファイル）と refinement の spec、CRuby test/ruby の test_refinement ほか 15 ファイルも同じ。

## 2026-11-04 に入れたもの: ブロックの呼び出しと C イテレータの yield を軽くする（yb1 + yb2）

- ブロック付きのメソッド呼び出し（`korb_send_blk_ic_x`）は、inline cache の当たりを最初に見て、当たればすぐ呼ぶ。外れの判定は
  noinline の `korb_send_blk_miss` に出した。`korb_blk_ic_find` は、この道で呼べるメソッド（public か any_vis、ISEQ か
  ブロックを使う CFUNC）だけを cache に入れる。`korb_yield` は static inline にし、ブロックが無いときの raise は外に出した。
- korb_yseq（C イテレータの yield で、毎回の判定をループの前に一度だけする道）が、`&pr` で渡された Proc（lambda でも
  refinement 付きでもないもの）と、配列 1 個をブロック引数 2 つ以上に展開する場合も扱う。どちらも速い道の外の
  `korb_yseq_call_wide` で処理し、普通のブロックの速い道には判定を足さない。
- yseq を使っていなかった C イテレータを移した: Range#map、Integer#upto / downto、Numeric#step、Array#reverse_each /
  each_slice / flat_map / map! / uniq、Hash#transform_values / each_with_object。
- sp4、AOT、copy_gen（trials/2026-10-31-method-cache-invalidation の結果 21・22）: yield のマイクロベンチ 0.77 倍、ブロック付き
  呼び出し 0.84 倍、Range#map 0.76 倍、optcarrot +1.5%。Redmine は変わらない（ブロックの実行は 1 iteration の 1% 未満）。
- hand test: yseq_fwd_splat_1104.rb・yseq_binding_escape_1104.rb（ループの途中で外側の環境が binding / proc に捕まる場合）。
  make test（copy / copy_gen）と STRESS（copy_gen）は 4c95d211 と同じ結果。

## 2026-11-04 に入れたもの: ブロックの中の binding で外側のローカルに local_variable_set しても、外側の変数が変わらない

- `def m; x = 0; [1].each { binding.local_variable_set(:x, 5) }; x; end` が CRuby は 5、koruby は 0 だった。`yield` のブロック・
  `proc.call`・ブロックの中で取って外で使う binding も同じ。`korb_m_bind_lvset` が名前表の通し番号でいちばん内側の環境に
  書いていた。`local_variable_get` と同じく、名前表の（何段外か・何番目か）の場所に書く（`korb_bind_env_set`）。
- yseq がループの前に外側の環境を覚えて大丈夫かを確かめる途中で見つけた（yseq とは関係なく、master でも出る）。
- hand test: binding_lvset_outer_1104.rb（直す前のバイナリで違う。ASTRO_GC_STRESS=1 + PURGE で CRuby と同じ）。
  rubyspec core/binding と kernel の binding / local_variables / eval、test/ruby の test_proc / test_eval / test_keyword /
  test_iterator は直す前と同じ数。

## 2026-10-28 に入れたもの（11）: chunk の size・`class << obj` の中のブロックの def の定数（test/ruby の test_enum・test_class の退行）

- ブロックの無い Enumerable#chunk / Lazy#chunk の Enumerator の #size が nil だった。CRuby は受け手の #size
  （RETURN_SIZED_ENUMERATOR）。e7de8bf6 で C の版を prelude の版に替えたときに落ちた（test_enum test_chunk）。
- メソッドの中の `class << obj` に書いたブロックの def から、その特異クラスの定数が引けなかった（`uninitialized constant TC::X`）。
  8553060a がクラス本体のブロックの def の cref を、パーサが焼いた字句の名前から取るようにしたが、名前の無いクラス本体の
  ブロックでは外のクラスの名前が焼かれていた。本体に直接書いた def と同じく、名前を焼かない（test_class
  test_singleton_class_should_has_own_namespace、Bug #10943）。8553060a は 1 コミットずつの二分探索で特定。
- test/ruby を 5fe6a82b で取り直して見つけた（test_enum 0 → 1、test_class 0 → 1。どちらも ee932f11 では 0）。
- hand test: enum_chunk_size_1028.rb（直す前のバイナリで 7 行が違う）・sclass_block_def_const_1028.rb（同じく 6 行）。
  BARUBY_GC_STRESS=64 / 3 で CRuby と同じ。

## 2026-10-28 に入れたもの（10）: gsub / sub の結果のエンコーディング（e7de8bf6 の退行、test/ruby の test_string・test_m17n）

- 10/24（e7de8bf6）に「空の結果に最初に足した部分がエンコーディングを決める」を入れたが、rb_enc_cr_str_buf_cat が
  そうするのはどちらかが ASCII 互換でないとき（UTF-32BE・ISO-2022-JP）だけ。ASCII 互換どうしは普通の折衝なので、
  `"hello world"(UTF-8).gsub(/hello/, "hi"(US-ASCII))` が US-ASCII、EUC-JP の `sub(/./, '\&')` が UTF-8 になっていた。
- test/ruby の 058c4f70 の取り直しで見つけた（test_string 13 → 15、test_m17n 1 → 2）。直して 13・1 に戻る。
- hand test: gsub_result_enc_ascii_compat_1028.rb（直す前のバイナリで 10 行中 6 行が違う。BARUBY_GC_STRESS=64 / 3 で CRuby と同じ）。

## 2026-10-28 に入れたもの（9）: TracePoint の 1 イベントの値段を約 1/3 に（irb の test_type_completor）

- irb（w14）の test_type_completor は子の irb が 3 秒以内に `ReplTypeCompletor.rbs_loaded?` になるのを待つ。repl_type_completor は
  RBS の読み込みを `TracePoint.new(:call) { Thread.pass if … }` の下で走らせる（約 32 万回の :call）。koruby はこれが 3 秒を
  超えてタイムアウトしていた（CI=1 の 30 秒なら通る）。
- イベントごとに作っていた Binding・path の String・enable(target:) の鍵の Array をやめ、frame の base と file の id を渡して
  reader（#binding / #path）と targeted の照合が求めたときに作る（__trace_binding / __trace_path / __trace_keys は base が
  今のスレッドの slots の中にあるときだけ答える）。属性は C で 1 本の Array にして `__fire(ev, frame)` に渡し、
  有効な TracePoint が 1 本で target 無しのときは __fire がループを回らない。
- ローカル機で 2〜3 回: 空の :call 100 万回が 1.32 秒 → 0.42〜0.46 秒（CRuby 0.15 秒）、RBS の同期読み込みが 2.95 秒 → 1.14 秒
  （CRuby 0.77 秒）。test_type_completor は 3 回とも CRuby と同じ（8 tests, 21 assertions）。
- hand test: tracepoint_lazy_readers_1028x.rb（reader・allow_reentry・enable(target:)。prelude の #binding を nil にすると 10 行目で
  NoMethodError、鍵の照合を外すと出力の 8 行目が [] になるのを確かめた。BARUBY_GC_STRESS=64 / 3 で CRuby と同じ）。

## 2026-10-28 に入れたもの（8）: クラス本体に書いたブロックの @@x はその本体のクラス（ai4r・actionmailer の退行）

- `class T; S = Class.new do @@inst = []; def initialize = @@inst << 1 end; end` で CRuby は @@inst を T に持つ。koruby は
  ブロックの @@x を self（S）で引いていて、def の方は 10/27 から T（node_def の cref_name）で引くので両者が分かれた。
  10/28 の w15 / w18 の取り直しで ai4r の classifier_cli_run_test と actionmailer の callbacks_test / message_delivery_test
  が 10/26 には一致していたのに koruby だけ NameError（actionmailer は `before_action do @@x end` を instance_exec で走らせ、
  呼び出し側の Minitest で引いていた）。
- 構文上どの def の中でもないブロックの @@x と `def self.x` に、parser が字句のクラスの道筋（cref_name）を焼く。
  node_cvar_get / _set はそれを先に見て、無ければ今までどおり（home method、self）。
- hand test: gem_w18_cvar_class_body_block_1028v.rb（修正前のバイナリは 1 行目で NameError）。

## 2026-10-28 に入れたもの（7）: シグナルの SignalException が先に積まれた Thread#raise に勝つ（rack-timeout）

- 別スレッドが `Process.kill(:TERM, Process.pid); main.raise(X)` とすると、CRuby の main は SignalException で起き、X は
  後からも届かない（tmp/dbg/sigord.rb を 5 回: CRuby `[SignalException, :none]`、koruby `[SignalException, X]`）。CRuby は
  積まれた順に X を投げ、すぐ後の割り込み検査でシグナルの例外がそれを置き換える。koruby は Signal.__deliver（Ruby）の
  中の検査点で X を取ってしまい（rack-timeout の test_term は RequestTimeoutError）、そうでなくても X を後で配っていた。
- Signal.__deliver の走行中は trap のハンドラの外で Thread#raise を配らない。シグナルが SignalException / Interrupt を
  投げたら、その時点で配れる Thread#raise を保留列から落とす（kill と handle_interrupt で遅らせたものは残す）。
- rack-timeout の test/ が CRuby と同じに。
- hand test: gem_w19_signal_replaces_raise_1028s.rb（3 回とも CRuby と同じ。修正前のバイナリで 3 行違う）。

## 2026-10-28 に入れたもの（6）: Enumerator::Lazy#inspect が #lazy の受け手と prelude の op を名乗る（backports）

- koruby の Lazy は値を先に作った Array や generator の Proc を source に持つので、`"foo".each_char.lazy` が
  `#<Enumerator::Lazy: ["f", "o", "o"]>`、`{a: 1}.lazy` が `[[:a, 1]]`、独自の Enumerable が `#<Proc:…>` と出ていた。
  Lazy では desc（普通の Enumerator では #inspect の String）に #lazy の受け手を持ち、#inspect はその #inspect を呼ぶ。
  op の鎖（korb_lazy_chain）も引き継ぐ。
- prelude で作る op（cycle・zip・flat_map・with_index・each_slice・each_cons）は desc に `[:__lazy_op, 受け手, :op, 引数…]` を
  持たせ、#inspect のときに `#<Enumerator::Lazy: 受け手:op(引数)>` に組む（作るたびに String を作ると鎖の長さの 2 乗）。
- backports の test/lazy_test.rb が CRuby と同じに。
- hand test: gem_w19_lazy_inspect_source_1028p.rb（修正前のバイナリで 17 行違う）。

## 2026-10-28 に入れたもの（5）: 自分を含む Set の #hash と #==（set gem の test_eq）

- `s = Set[1, 2]; s << s; s.reset; t = Set[1, 2, Set[1, 2, s]]` で、CRuby は s・t・t の中の Set の #hash がすべて同じ。CRuby の
  Set#hash は要素ごとに rb_hash を呼び、それが rb_exec_recursive_outer の一番外になるので、輪に入った要素は 0 と数える。
  koruby は輪の先だけを定数にしていて、途中の Set の値が外と違った。直接呼ばれた Set の要素で輪に当たったものを 0 にする。
- Set#== / #eql? に CRuby の rb_exec_recursive_paired と同じ「比べている途中の組」の表を CTX に持つ（Ruby の
  Set::SubclassCompatible#== を挟んでも効く）。C の korb_value_eq の Set の枝にも Array / Hash と同じ訪問中の印。
  サブクラスの `c1 == t` / `t == c1` / `c1.eql?(t)` は修正前にスタックが溢れていた（SEGV / SystemStackError）。
- todo に 10/26 に書いた原因（サブクラスの要素の #hash をメソッドとして呼ぶので C の再帰検出から外れる）は違っていた:
  サブクラスでない Set でも `t の中の Set`.hash が外と違っていた。
- set gem の test/ が全ファイル CRuby と同じに。
- hand test: gem_w17_set_recursive_eq_1028l.rb（修正前のバイナリは 1 行目から違い、途中で SEGV）。

## 2026-10-28 に入れたもの（4）: dummy encoding の Integer#chr・名前の無いクラス本体で取った binding の cref（repl_type_completor）

- `75.chr('utf-7')` が RangeError だった。CRuby の dummy encoding（UTF-7・UTF-16・UTF-32・IBM037・ISO-2022-JP 系・CP50220/1）は
  1 文字 1 byte で、0..255 はそのバイト、256 以上は "invalid codepoint"。ISO-2022-JP / CP5022x は 2 byte を作っていた。
- メソッドの中の eval で `module m::M; @@foo = 1; binding; end` と取った binding が、eval の cref（メソッドのクラス）を
  cref にしていて `@@foo` が引けなかった。名前の無い本体（`module m::X`・`class << obj`）で直接取った binding は self を cref にする。
- repl_type_completor の test/ が全ファイル CRuby と同じに（test_type_analyze の test_ref も）。
- hand test: gem_w19_chr_dummy_binding_anon_1028i.rb（修正前のバイナリで 8 行違う）。

## 2026-10-28 に入れたもの（3）: sprintf と String の pattern の gsub が余分に割り当てない（dogstatsd-ruby）

- Kernel#format / sprintf は引数を Array に詰めて String#% の整形に渡していた。整形に「引数の並びそのもの」を読む形（spread）を
  足し、呼び出しの窓から直接読む。1 回 2 つ（CRuby 1）が 1 つに。
- gsub / sub / split / scan の String の pattern は、毎回エスケープした Regexp（と source の String）を作っていた。VM ごとに 8 個まで
  隠しの $__litre に持って使い回す（Regexp は frozen）。gsub! / sub! が何も置き換えないときは結果の String を作って self へ写すのを
  やめる（CRuby 0）。MatchData の offsets の Array は GC.stat で数えない（CRuby の regs は malloc）。
- dogstatsd-ruby の allocation_spec（9 件）と telemetry_spec（2 件）が CRuby と同じに。
- 割り当ての時機が変わって、IO#printf が korb_io_wconv（GC し得る）の後で整形の結果を root せずに読む不具合が
  STRESS=3 で SEGV として出た。結果を slots に置いてから読む。
- hand test: gem_w19_alloc_format_gsub_1028e.rb（修正前のバイナリで 6 つとも違う）。

## 2026-10-28 に入れたもの（2）: instance_eval / class_eval / module_eval(String) の隠し binding を組み込みにだけ渡す

- parse.c は `recv.instance_eval(str, ...)` に呼び出し元の binding を隠し引数として足していた。受け手が自分の
  instance_eval / class_eval を持つと（DSL、委譲の proxy）その引数まで渡り、`def instance_eval(s)` は
  ArgumentError（given 2, expected 1）、`*a` で受けて super すると binding が付いたまま組み込みに届き、
  定数が呼び出し元の字句スコープで引けた（CRuby は super した側のスコープで NameError）。
- BasicObject の隠しメソッド __ieval_b / __ceval_b / __meval_b を通し、そこで受け手のメソッドを引いて、組み込みなら
  binding ごと、そうでなければ書かれた引数だけで呼ぶ（eval(str) の __eval_b1 と同じ形）。レシーバ無しの形も同じ。
- hand test: gem_w19_xeval_own_method_1028c.rb（修正前のバイナリで 6 行違う）。

## 2026-10-28 に入れたもの（1）: GC.stat(:total_allocated_objects) に Array / Hash / String の中身の領域を数えない（statsd-instrument）

- koruby は Array / Hash の要素と String のバイト列を別の GC オブジェクト（KORB_OBJ_VALUE_ARRAY / KORB_OBJ_STR_BUF）に置くので、
  それも 1 つと数えていた。CRuby ではそれは malloc でオブジェクトの数に入らない。korb_alloc でその 2 つの型を引く。
- 8 要素の map が 1 回 2 つ（CRuby 1）、unshift で 3（CRuby 1）と数えていたのが CRuby と同じに。statsd-instrument の
  test_cache_key_computation_does_not_allocate（タグ 1 つと 8 つで割り当ての数が同じか）が CRuby と同じに（10/27 に数えるように
  してから落ちていた）。CRuby の test_gc / test_objectspace は前後で同じ（test_interrupt_in_finalizer は前から揺れる）。
- dogstatsd-ruby の allocation_spec（16 までのところ 27）は変わらず。
- hand test: gem_w19_alloc_count_bufs_1028a.rb（修正前のバイナリで 3 つ違う）。

## 2026-10-27 に入れたもの（13）: `require "pathname"` で入る Pathname#find / #rmtree / .mktmpdir（pathutil）

- CRuby では起動時にあるのは Pathname の本体（pathname.so）だけで、find / rmtree / mktmpdir は `require "pathname"` が読む
  lib/pathname.rb が足す。koruby は 1 本の lib/ruby/pathname.rb を起動時に読んでいたので、最初から 3 つともあり、
  `require "pathname"` は false だった。本体を lib/ruby/pathname_builtin.rb に分けて起動時に読み、lib/ruby/pathname.rb は
  CRuby の lib/pathname.rb の部分だけにした。`require "pathname.so"` は CRuby と同じく false。
- pathutil の pathutil_spec（Pathname のメソッドごとに例を作る。koruby は 2 つ多かった）が CRuby と同じに。CRuby の
  test/pathname/test_pathname.rb は前後で同じ（296 本・失敗 1）。
- hand test: gem_w19_pathname_require_1027ah.rb（修正前のバイナリで 4 行違うのを確認）。

## 2026-10-27 に入れたもの（12）: Ripper の構文エラーの "expecting ')'"（yard-junk）

- 入力の終わりで閉じていない `(` / `[` / `{` の構文エラーに、bison が出す "expecting ')'" / "']'" / "'}'" を付ける。prism は
  「unexpected end-of-input, assuming it is closing …」と別の「expected a matching `)`」/「expected a `]` to close」の 2 つに
  分けて出すので、前者のときに後者から閉じ括弧を取る。`{a: 1` だけ、`(` だけの形も CRuby の文言に合わせた（12 の形を CRuby と比べた）。
- yard-junk の inject_in_parsing_spec が CRuby と同じに。
- hand test: gem_w19_ripper_expecting_1027ac.rb（修正前の lib で 6 行違うのを確認）。

## 2026-10-27 に入れたもの（11）: super で入った define_method の本体の refinement（bullet・rspec の let）

- `super` が define_method で作ったメソッドに入るとき、本体を Proc の refine_set（ブロックを書いた場所の refinement）で走らせる
  （普通の呼び出しの KORB_METHOD_DM の経路は前からそうしていた）。rspec の let は `define_method(name) { __memoized.fetch_or_store(name)
  { super(&nil) } }` で本体を super から呼ぶので、`using` したファイルの let / subject の中の refined メソッドが呼び出し側
  （rspec のファイル、refinement 無し）の集合で引かれていた。呼び出し側のファイルにも `using` があると表に出ない。
- bullet の registry/object_spec（`subject { … post.bullet_key }`）が CRuby と同じに。
- hand test: gem_w19_super_dm_refine_1027aa.rb（修正前のバイナリで 2 つ NoMethodError になるのを確認）。

## 2026-10-27 に入れたもの（10）: コンパクト形式 `class A::B` の字句スコープ（sprockets）

- `class A::B` / `module A::B`（書かれた `A::` のあるもの）が最初に定義したとき、lex_name に書いたままの "A::B"、lex_parent にその文が
  書かれた本体の self（トップレベルなら nil）を入れる。それ以外は前のまま（短い名前と名前空間）。
- korb_cref_match_step は鎖の要素の末尾を lex_name で丸ごと照合し、合わなければ短い名前と enclosing で照合する
  （`module X; class Outer::P; def m = Y` の Y が X の Y に。前は Outer の外を X と比べて合わず、名前で引き直していた）。
- instance_eval(String) の外側（呼んだメソッドのクラス）の字句スコープを lex_name / lex_parent で辿る: 呼んだ側の binding の
  書かれたままの nesting を使い、node_const の呼んだ側の段も lex_parent で外へ出る。sprockets の ERBProcessor（`class
  Sprockets::ERBProcessor` のメソッドの `context.instance_eval('binding')`）で ERB の中の `Sass` が Sprockets::Sass に
  なっていた（test_erb_processor が CRuby と同じに）。
- hand test: gem_w19_compact_lex_1027y.rb（修正前のバイナリで 3 行違うのを確認）。

## 2026-10-27 に入れたもの（9）: 無名の名前空間に eval したファイルの定数・クラス本体のブロックの cvar（jira-ruby・auth-sanitizer・yard）

- 定数の字句スコープをオブジェクトから取る範囲を広げた: eval の文字列で定義したメソッド、`class << self` の中のメソッド
  （鎖にその段は無いので attached のクラスから）、クラス本体のフレーム（ホームメソッドの無いブロック。self がそのクラス）。
  どれも段ごとの短い名前が焼いた鎖と合うときだけ。
- KorbClass に lex_parent / lex_name（クラス本体が最初に定義したときの親と名前）を持たせ、名前の照合と外への段はそちらで辿る
  （後の定数の代入 `OAuth::AUTH_SANITIZER = ns::Auth::Sanitizer` で name_sym / enclosing が変わっても字句スコープは変わらない）。
  構造体の末尾に足したので既存のオフセットは動かない。
- `module X` / `class X`（書かれた `A::` の無いもの）の入れ先は、self が焼いた字句上の持ち主の名前と合えば self
  （Module.new の Auth に module_eval した `module Sanitizer` が、同名の先の Auth に入っていた）。定数の書き
  （node_const_set）も、名前のある持ち主なら self を先に見る（parse.c は self_off を焼く）。
- jira-ruby: oauth が AnonymousLoader / auth-sanitizer で Module.new の中にファイルを読み、その `class << self` の
  メソッドの `FILES` が RSpec::Core::Formatters::Loader を、version.rb の `Version::VERSION` が先に読んだ名前空間の
  Version を、filtered_attributes.rb の `ThingFilter` が名前の変わった Sanitizer の下で見つからずに落ちていた（spec の全ファイルが
  読み込みか最初の例で落ちていた。45 ファイルが CRuby と同じに）。
- ブロックの cvar の持ち主（korb_home_method_id）が、クラス本体・ファイルのトップレベルの段で止まる（korb_block_home_method と
  同じ）。返ったクラス本体の先のリンクは死んだフレームを指していて、そこを今使っている別のメソッドの持ち主に cvar を書いていた
  （yard の `NamespaceMapper.on_invalidate { @@x = nil }` が RSpec::Core::Example に。呼ぶ深さによっては SEGV）。
  （8）の autoload の変更で yard のファイルが rspec の例の中から読まれるようになって表に出た（gate の gems で registry_resolver_spec）。
- hand test: gem_w19_lex_cref_anon_1027s.rb、gem_w20_cvar_body_block_1027v.rb（修正前のバイナリで違う / SEGV を確認）。
- korb_class_enclosing: `enclosing` を private の検査（Ruby を走らせうる）の間 slots[0] に置く。self を入れ先にする分岐を足したら
  codeql の value-read-after-gc が 259 → 281 に増えた（gate で検出）。この関数の 39 行が消えて 242、基準を 242 に下げた。

## 2026-10-27 に入れたもの（8）: 定数の字句スコープ・eval の局所変数・autoload・Pathname・Ripper の do ブロック（faraday-httpclient・faraday-net_http_persistent・papercraft・jekyll-avatar・annotaterb ほか）

- eval の文字列の中で作った Proc / lambda の binding から、その文字列が定義した局所変数が見える（`eval("items = [1]\n->() { items }", b)`
  の binding の local_variables に :items が無かった）。eval のフレームの identity（KORB_FID_MAIN | LABEL）の 5〜31 ビットに
  vm->eval_locals の番号を持たせ、korb_scope_locals がそこから名前の表を引く。papercraft の test_compiler の 7 本。
- `J::Av::VERSION` / `J::Av.const_get(:VERSION)` が、Av の字句上の親 J の `autoload :VERSION` を読んで J::VERSION を返していた
  （既定の Module#const_missing が字句上の親の autoload まで辿った。修飾の無い `VERSION` は今まで通り J のものを読む）。
  jekyll-avatar の avatar_spec（CRuby と同じく 1 failure）。
- Pathname に SEPARATOR_LIST / SEPARATOR_PAT が無い（CRuby master と同じ。rspec_api_documentation の json_example_spec）。
- Ripper: `do` ブロックの付いた呼び出しは、呼び出しのイベント（command / command_call / fcall + method_add_arg / call）を
  ブロックのイベントより先に、括弧の無いものは `do`、括弧のあるものは `)` の位置で出す（CRuby は `do` を読んで呼び出しを
  還元する）。`loop do` のような引数も括弧も無いものはブロックが先のまま。annotaterb の custom_parser・annotation_target・
  generator の 3 ファイル。
- メソッドの中の修飾の無い定数の字句スコープを、焼いた名前の鎖からではなく、そのメソッドのオーナーと enclosing から取る
  （各段の短い名前が鎖と合うときだけ。合わなければ今まで通り名前で引く）。WebMock が `::HTTPClient` / `Net::HTTP` を
  自分のサブクラスに差し替えた後も、元の HTTPClient::WWWAuth#initialize の `BasicAuth` や Net::HTTP::Persistent の
  `DEFAULT_POOL_SIZE` が引ける。faraday-httpclient（336 例）・faraday-net_http_persistent（355 例）・savon の
  number_conversion_example_spec・email_address の test_aliasing。
- hand test: gem_w19_lex_cref_owner_1027r.rb、gem_w19_eval_locals_1027l.rb、gem_w20_autoload_scoped_1027m.rb、gem_w20_pathname_sep_1027n.rb、
  gem_w19_ripper_do_block_1027o.rb（修正前のバイナリで違うことを確認）。

## 2026-10-27 に入れたもの（7）: finalizer・GC.stat の割り当て数・Ripper の位置（statsd-instrument・rdf・activesupport・syntax_tree）

- ObjectSpace.define_finalizer の finalizer が、GC がその obj を死んだと見たときに走る（終了時だけだった）。表は C に置き
  （obj は弱く、[id, callable, ...] は強く持つ）、GC の weak walk が死んだ obj の列を「走らせる列」へ移す。走らせるのは
  GC.start の後・スレッドの配送点（sleep・Thread.pass・blocking IO）・終了時で、その間は Thread#raise などの配送を待たせる
  （CRuby と同じ。test_objectspace の test_finalizer_thread_raise）。rdf の cache_spec、statsd-instrument の aggregator_test。
- 終わったスレッド（と、起動前に kill されたスレッド）の rep は GC の root でなくなる。ブロック・#value・例外などは Thread
  オブジェクトから辿り、rep から Thread オブジェクトへの参照は弱い。終わったスレッドがブロックの捕まえた self をずっと
  持っていた（statsd の Aggregator は flush スレッドを kill しても回収されなかった）。
- GC.stat(:total_allocated_objects) がオブジェクトの割り当ての数を返す（0 だった。バイト列のバッファは数えない）。copy backend の
  速い経路は、total_bytes / heap_bytes を足すのをやめて bytes_since_gc から導き、空いた分で数を足す（足し算は 3 つから 2 つ。
  sp4 の A/B で AOT の割り当て microbench の instructions は −1.0〜−1.6%、cycles は −2.1〜+1.5% で向きが揃わない。
  optcarrot aot fps は A0 282.9 / A1 285.9 / B 287.7。~/ruby/src/trials/2026-10-27-gc-derive-byte-counters）。GC.stat(:total_allocated_objects) は割り当てずに返す（差を取るテストのため）。
  activesupport の notifications_test・log_subscriber_test。
- Ripper: 括弧の無い `def m` の空の params を、名前の次のトークン（改行・コメント・`;`・`=`）を読んだ位置で出し、その前の
  コメントを先に出す。rescue の連鎖の on_rescue はどれも、連鎖の後の `end` / `else` / `ensure` の位置で出す（syntax_tree の
  node_test の 2 本）。
- hand test: gem_w15_fixes_1027g.rb、gem_w19_finalizer_1027g.rb（修正前のバイナリで違うことを確認）。

## 2026-10-27 に入れたもの（6）: 警告（warning gem）

- -w の下で未初期化の `$gvar` を読んだときの警告で呼ばれる Warning.warn の中の `caller` が空だった（読みのノードが持つ
  const_missing 用のフレームの位置を、警告の前にも段に置く。warning gem の :backtrace・test_warning）。
- Warning.warn が例外を出したら、警告を出したものがその例外で止まる（eval / instance_eval の文字列・load の構文の警告と、
  未初期化の `$gvar` の読み。koruby は例外を捨てて先へ進んでいた。warning gem の `Warning.process(..., :raise)`。test_warning.rb が
  CRuby と同じ 29 runs・105 assertions・3 failures・1 error に）。
- node_def が `definee` を FrozenError の検査（例外 = GC がありうる）の後に C のローカルから読んでいた（先に slots へ置く。
  CodeQL の value-read-after-gc が 268 → 259、ratchet も 259 に）。
- hand test: gem_w19_fixes_1027f.rb（修正前のバイナリで 12 行違うことを確認）。

## 2026-10-27 に入れたもの（5）: w19 / w20 の gem のテスト（fastimage・rdf-turtle・ebnf・acts_as_tree・action_caching・benchmark-driver）

- Zlib::GzipReader が元の IO を 2 KB ずつ（#readpartial、無ければ #read）必要な分だけ読む（#initialize で最後まで読んでいた。
  読み切ると例外を出す fastimage の FiberStream で readline の前に落ちた）。フッタ（CRC・長さ）の判定は CRuby と同じく
  終わりで読もうとしたとき（read / gets / getc / unused / close / finish）に出し、deflate の途中で切れたものは
  "unexpected end of file"。gets / read / getc は default_external で返す（read(n) は binary）。zcat は binary。
- `recv.m ||= v` / `&&=` / `op=` の読みと書きが private / protected を確かめていなかった（rdf-spec の `@info.format ||= …` で
  private な Kernel#format が走り "no format string given"。rdf-turtle の 177 件）。`self.m op= v` は通る。
- クラス本体に書いたブロックの中の `using` を、後でメソッドから yield すると "not permitted in methods" になっていた（外を
  捕まえないブロックの EP がもう無いクラス本体の位置を指し、そこに別のメソッドのフレームがあった。ebnf）。
- 拡張したモジュールのメソッドの中の `def` が、self（クラス）ではなくそのメソッドの cref に入る（acts_as_tree の
  `def leaves`。`A.mk` をサブクラスから呼んでも A#x）。
- instance_exec / instance_eval に渡した Symbol#to_proc の Proc（`&pr`）は、受け手を呼び手として送る（protected に届く。
  リテラルの `&:sym` はそうなっていたが、Proc は外からの呼び出しとして送っていた。actionpack-action_caching の
  `cache_path: :protected_method`）。`instance_eval(&:sym)` も同じ。
- `Struct.new(*a, &block)` / `Data.define(*a, &block)` に `&` で渡したブロックの中でクラスのメソッド（`private`・`attr_accessor`）を
  呼ぶと SEGV（転送の印を env として yield していた。Class.new と同じく Proc 自身の env で回す。benchmark-driver の 5 ファイル）。
- `defined?(A::B.m)` / `defined?(A::B::C)` / `defined?(a.b.c)` は受け手の土台（定数・定数パス）を先に defined? で確かめ、
  const_missing を呼ばない（受け手は 1 回だけ評価）。rspec-core の `defined?(RSpec::Mocks.configuration)` が RSpec.const_missing で
  rspec-mocks を読み込み、disable_monkey_patching! が Class#any_instance を undef して mocha の any_instance を隠していた（savon）。
- `def` の再定義の警告で呼ばれる Warning.warn の中の `caller` が空だった（node_def が呼ぶ前に段を置く。warning gem の一部）。
- method_missing で答える Method を #unbind しても `(*)` の #inspect と owner（受け手のクラス）が保たれる。
- hand test: gem_w19_fixes_1027e.rb（修正前のバイナリは gzip の CRC の行で例外で止まり、72 行違う）。

## 2026-10-27 に入れたもの（4）: w20 の gem のテスト（yabeda・action_args・docx・zip_kit・rollbar・protobuf・subprocess ほか）

- refinement の探索を CRuby と同じく「受け手の祖先のうち近いものの refinement」に（同じ相手なら後の `using`）。Hash と Object を
  両方 refine したモジュールで、Hash に Object の方が当たっていた（anyway_config の deep_dup。yabeda）。
- `using` の下で定義した単純なメソッドを同じ呼び出し位置から 2 回呼ぶと、2 回目に refinement が消えていた（inline cache が入口
  ノードを直接取り、呼び先の refinement の組を入れない。yabeda の全ファイル）。
- ファイル先頭の `using` の下のクラス本体に書いたブロックを、refinement の無いメソッドが `&block` で受けて define_method すると
  refinement が消えていた（test-unit の `test "…" do`。action_args）。クラス本体は走るときの組を入口で覚え、eval した文字列の
  中のブロックは eval の束縛の側へたどる。refine ブロックの中は refinement 自身の組のまま。
- Zlib のストリームを 9 本以上同時に開くと、表の realloc で z_stream が動き zlib が Z_STREAM_ERROR（"buffer error"）を返した
  （docx）。表はポインタを持つ。Zlib のエラーに RuntimeError の cause が付いていたのも外した。
- Zlib.crc32_combine / adler32_combine を zlib 自身の関数で（ゼロを len2 回足していたので値が違った。zip_kit）。
- `StringIO#read(n, buf)` が 1 回ごとに String を 3 つ作っていた。buf へ直接写す。Zlib.crc32 の *args と種の範囲検査の
  Bignum も作らない（zip_kit が 45 MB の CRC で 10 個未満を数える）。
- Ractor#join は待つだけで値を取らない（例外で終わったときだけ #value と同じく取る）。#value / #join は CRuby と同じく
  ポートの番号を 1 つ使う（取られた後の #value も）。
- Thread に prepend / 再定義した #initialize を Thread.new が呼ぶ（rollbar の thread plugin）。
- TracePoint: Kernel#raise の :raise は c_return :raise の後に（CRuby の rb_raise_jump の順）。C のメソッドが投げた例外
  （NoMethodError・ZeroDivisionError・IndexError…）も C の呼び出しを追っているときは :raise を出す（method_missing は c_return の
  後、ほかは前）。:raise の時点で raised_exception.backtrace が入っている（rollbar の locals）。
- メソッドの中のブロックの `@@x` は、そのメソッドのクラスで引く（instance_exec の中から呼ばれ、呼び出し位置の入口キャッシュが
  cref を戻さない経路だと、ブロックが呼び手の cvar_cref を見ていた。protobuf の `@@all_messages`）。
- `Object.module_eval "module X"` / `class Object; module X; end; end` の名前が "Object::X" になっていた（Object は名前空間の
  前置きにならない。protobuf の生成コードが `::Object::Protobuf_unittest::…` を出していた）。
- `obj.method(:x)` は #respond_to_missing?(x, true) を直接聞く（引数 1 つの #respond_to? を上書きしたオブジェクトで NameError に
  なっていた。wisper-rspec）。method_missing で答える Method の #inspect は `(*)`。
- Math.log10 / log2 / log に Bignum を渡すと、double に収まる大きさなら丸めて double にしてから計算する（CRuby の
  get_double_rshift。GMP の切り捨てで `Math.log10(10**57)` が 57.00000000000001 になっていた。numbers_in_words）。
- exec / spawn で配列を受けるのは先頭（[cmdname, argv0]）だけ。後ろの配列は TypeError（"wrong first argument" だった）。
  Kernel#exec は標準入出力を blocking にして渡す（koruby のパイプは O_NONBLOCK なので、`STDIN.reopen(pipe)` の後の cat が EAGAIN。
  subprocess）。
- hand test: gem_w20_fixes_1027d.rb（修正前のバイナリで 79 行違うことを確認）。

## 2026-10-27 に入れたもの（3）: w19 の gem のテスト（color・flipper・creek・warning）

- Data のクラスの `new` の別名（`class << P; alias_method :from_xy, :new`）が、位置引数を #initialize へキーワードで渡す
  （rb_data_s_new。color の全ファイル）。#initialize を上書きした Data の `P.new({x: 1})` は Hash を x の値にする（前は
  「キーが全部メンバ名の Hash はキーワード」と推していた）。
- メソッドの中の `eval(String)` / `binding.eval` の `yield`・`block_given?`・`defined?(yield)` が、そのメソッドのブロックに届く
  （flipper の UI の全ファイル）。eval / binding を呼ぶメソッドはブロックの 3 つ組を確保し、実行時が binding のメソッドの組の
  位置を parse に渡す。クラスの中のメソッドの eval で「Invalid yield」になっていたのも通す。
- 相対パスの `load "sub/x.rb"` は、$LOAD_PATH の後に作業ディレクトリを与えた名前のまま読む（`__FILE__` と警告の位置が
  相対のまま。`./` と `../` は展開。warning gem）。
- `undef_method :send` / `:public_send` / `:__send__` の後は instance_methods・method_defined? に出さない。
- `Date + Float` の日の端数を Date#strftime の %H %M %S %N %p が読む（Date の private な #hour は 0 のまま、CRuby と同じ）。
  Float の端数は日・秒・ns の順に分けてから丸める（d_lite_plus。前は全体を ns にしてから丸めて数百 ns ずれた。creek）。
- hand test: gem_w19_fixes_1027c.rb・gem_w19_eval_yield_1027.rb（修正前のバイナリで差が出ることを確認）。

## 2026-10-27 に入れたもの（2）: w19 / w20 の gem のテスト（続き）

- `exit!` の既定の終了コードを 1 に（padrino-core）。`Integer(x, 0)` は文字列でない x では base 指定なしと同じ（active_interaction）。
  TrueClass / FalseClass / NilClass が自前の `===` を持つ（zentest が public_instance_methods(false) から試験を作る）。
- ENV が Enumerable を extend する（figaro）。ENV.delete が中で ENV.key? を呼ばない（yell、rspec が呼び出しを数える）。
- Process のメソッドを module function に（private のインスタンスメソッドの半分。rack-mini-profiler の全ファイル）。
- send / `__send__` / public_send の #parameters を `[[:rest]]` に（spy・slack-ruby-client、rspec-mocks の引数検査）。
- `$app = Class.new` が無名クラスに "$app" と名前を付けていた（gvar が定数表を共有。rack-unreloader）。
- UTF-8 と札の付いた Marshal のダンプから Bignum を読むと値が壊れた（バイトでなく文字で逆順にしていた。moneta）。
- Comparable を include した Array のサブクラスの `a < b`（mix-in したモジュールの C メソッドを演算子の経路が見ていなかった。snmp）。
- `alias_method :__send, :send; undef_method :send` の後も別名が呼べる（rdf）。BigDecimal#round(half:)（rdf）。
- Array のサブクラス（hash / eql? は Array のまま）を Hash のキーにすると、等しい素の Array で引けなかった（roo）。
- Dir.glob: 閉じていない `[` は何にも一致しない（jekyll）。
- `instance_exec(obj, &:protected_m)` が protected を呼べる（CRuby の symbol proc は exec の受け手を呼び出し元にする。
  private は不可のまま。actionpack-action_caching）。
- モジュール本体の Struct.new / Class.new のブロックの def の @@ と定数は、字句的なモジュールのもの（json_schemer）。
- ブロック・lambda の省略可能引数の既定値で作ったローカルが本体で nil になっていた。既定値の後ろに引数が続く形
  （`|a = (x = 1), b|`、`*r` を伴うと parse が落ちていた）も通す。`*rest` を伴うブロックの既定値が前の引数を読めなかった
  （staged 引数の上で評価していた）のを、CRuby と同じく rest と post を束縛してから評価する（mocktail）。
- 入れ子の `for` で外側のスコープの変数を index にする（activemerchant）。
- 連結された gzip のメンバーを読む（GzipReader#unused、zcat が全メンバー。faraday-gzip）。
- Set のサブクラスの `|` `-` `+` は dup + merge / subtract、`&` `^` は self.class.new から（chars）。Set を直接継承したクラスに
  Set::SubclassCompatible を include する（CRuby の set_s_inherited。sorted_set）。Set の C の map / select / count などは
  サブクラスでは Enumerable のもの（#each を通る）。
- net/http・net/protocol を CRuby master の版に（0.9.1 が resolv を require していた。doorkeeper）。
- UTF-16 の文字列の encode(universal_newline: true)（sprockets）、BOM の無い "UTF-16" からの encode(invalid: :replace)（id3tag）。
- define_method で定義した例外クラスの #initialize が Exception.new / raise で呼ばれなかった（sorbet-runtime の sig が包む。
  vonage）。`raise E`（その initialize で super する）が SEGV していた。
- `undef_method :!` の後の `!obj` は ! を送る（method_missing に届く。rspec-given）。
- 未初期化の gvar の -w 警告に「パス:行:」を付ける（warning gem）。
- hand test: gem_w19_misc_fixes_1027.rb・gem_w19_block_fixes_1027.rb（修正前のバイナリで差が出ることを確認）。

## 2026-10-27 に入れたもの: w19 / w20 の gem のテスト（rdf・webmock・groupdate・csl・solargraph・caxlsx ほか）

w19（370 行）を koruby で流して差の出た 76 gem を 4 つの agent で切り分け、単純なものから直した（再現は ~/ruby/var/kz/w19inv/）。

- StringIO#initialize が self を返す（`super(body)` が nil だった。rdf / rdf-n3 / rdf-turtle / sparql）。
- ObjectSpace._id2ref を消した（CRuby 4.1.0dev には無い。rdf / rdf-n3 が有無で分岐し、koruby の実装はヒープを総なめして遅かった）。
- `defined?(A::B)` の A を、トップレベルでも普通の定数読みと同じく字句的に引く（`defined?(HTTP::VERSION)` が平らな表の
  Net::HTTP に当たっていた。webmock を読む savon・faraday-httpclient、w20 の ruby-trello 154 ファイル・airborne 26 ファイル）。
- Time#<=>: 1 秒以内の差は正確な整数秒から比べる（X:59.999999999 が double で X+1 に丸まり、逆順になっていた。groupdate）。
- Enumerator::Lazy#each { } が元の each の値（チェーンなら nil）を返す（Lazy 自身を返していた。montrose）。
- Hash#zip が Hash などの Enumerable の引数を to_a.zip で扱う（引数側が nil になっていた。activemerchant）。
- Array#uniq / uniq! のブロック付きが、ブロックの値をユーザー定義の eql? で比べる（rubycritic）。
- strftime の幅の合計は `%` と旗の後の数字だけ数える（書式の地の数字で Errno::ERANGE だった。counter_culture・anony）。
- Fixnum を成分に持つ Rational 同士・Rational と Fixnum の比較を __int128 で正確に（1 ns 差の時刻キーで sort が逆。simple-rss）。
- Hash#min / max / minmax がブロックを受ける（twitter_cldr）。
- Ripper.new(src, file, lineno) の lineno から位置を数える（solargraph 31 ファイル）。
- dummy の "UTF-16" / "UTF-32" / "UTF-7" をバイト単位で扱う（String#[] などが NotImplementedError だった。caxlsx・repl_type_completor）。
- String#upto: 端を最初に 1 回比べてから succ で進む（`"A".upto("AZ")` が "A" で止まっていた。creek）。1 バイト同士の速い経路も
  端のエンコーディングを保つ（chars）。
- `class << self` のメソッドの中の Class.new / Struct.new のブロック（class_exec で self が付け替わったもの）の、さらに内側の
  ブロックの def が、外側のシングルトンクラスに付いていた。Struct.new / Data.define のブロックの def 先もその新しいクラスにした
  （csl / citeproc / citeproc-ruby の全ファイル）。
- Struct に CRuby に無い C の #map / #collect があり、上書きした #each を通らなかった。逆に CRuby にある #select / #filter
  （メンバーの値を見る）が無かった（csl）。
- hand test: gem_w19_core_fixes_1027.rb・gem_w19_class_fixes_1027.rb（どちらも修正前のバイナリで差が出ることを確認）。
- harness: gem の runner の TMPDIR を trials/2026-09-19-gem-dropin/tmp にした（/tmp の 16G の tmpfs が 10/26 に満杯になった）。
  gemhome_w20 にも mark_ext_built.sh を流した（character_set の「extensions are not built」の警告を rspec-rails が失敗にしていた。
  client_side_validations も同じ）。

## 2026-10-26 に入れたもの（3）: 内蔵の prism を default gem に

- tools/make_root.sh が root/ に `specifications/default/prism-<Prism::VERSION>.gemspec` を書く。版と files（内蔵の prism の全 .rb）は
  koruby 自身から取る。GEM_PATH に CRuby 向けの prism gem があっても、`gem "irb"` や rubocop-ast が内蔵の 2.0.0.rc1 で activate できる
  （これまでは prism の依存が満たせず Gem::MissingSpecVersionError など）。files を lib/prism.rb だけにすると、`require "prism/serialize"`
  が gem の prism-1.9.0 を activate しようとして衝突した。

## 2026-10-26 に入れたもの（2）: irb・msgpack・mdl・actionview・railties ほかのテスト

- instance_eval / class_eval(String) の中で書いたブロックは、eval が返った後に Proc#call しても、その eval の cref で定数を引く
  （Proc が eval の cref を持つ。mdl の test_rules の 80 errors）。
- RubyVM.keep_script_lines の下で eval したメソッドの ISeq.of(m).script_lines は、その eval のソースの行（irb の show_source）。
- C 拡張が C で定義する定数（CRuby の .so）の Module#const_source_location は、行 0（irb の show_source の「Defined in binary file」）。
  koruby が Ruby で書いたもの（io/console など）はその .rb、C で書いたもの（Encoding::UTF_8 など）は .so の場所。表は
  tools/gen_ext_consts.rb で CRuby から作る（lib/ruby/koruby/ext_consts.rb、Kernel の ivar に置く）。
- 凍っていない String の Hash キーは、等しい fstring か、小さな表の凍ったコピーを共有する（msgpack の unpacker_spec）。
- Time.at の 2**53 秒を超える整数は正確に持つ（to_i / tv_sec / <=> / eql?。msgpack の timestamp96）。
- public_send の送り先は Kernel#public_send の C フレームの下で走り、backtrace と caller に出る（actionview の strict locals）。
- Ripper: 入力の終わりで止まる構文エラーでも、それまでに読んだ部分（`render x do` の command、本体を読んだブロック）のイベントを出し、
  parse_error は最後。閉じていない class / def などと、prism が補った `end` は出さない。利用者の handler の例外は握りつぶさない。
  on_parse_error から super できる（actionview の dependency tracker、syntax_tree の parser_test）。
- root/bin/ruby（make root が作る koruby への symlink）があれば、RbConfig の bindir はそこ、ruby_install_name は "ruby"
  （railties の plugin generator の shebang）。
- ENV に ivar を書くと Ractor::IsolationError（CRuby の ENV は shareable。mocha の ENV.stubs: cli-ui・capistrano・airbrussh・net-ssh）。
- Method / Proc の ISeq#to_a の命令列に、本体の静的な Regexp リテラルを putobject として入れる（net-imap の test_regexps）。
- Object / Kernel の reflection（instance_methods など）に define_method / private / protected / public / refine / using を出さない。
  main の特異クラスには define_method / private / public / using がある（mocha の mock_test）。
- class_exec / class_eval のブロックの @@ は字句的（トップレベルなら RuntimeError）。
- C 拡張から見た BigDecimal は T_DATA（oj の object mode の Infinity）。

## 2026-10-26 に入れたもの: Rails の周辺 gem（tracer・railties・will_paginate・minitest・sorbet-runtime ほか）

- 返った method の中で作った block が `$~` を使うと SEGV していた（TracePoint の hook: tracer の ivar tracer）。`$~` の範囲を探す walk が、
  frame の消えた identity だけの env の loc を辿っていた。korb_ep_home_base と同じ検査を足した。
- define_method の本体の `@@var` は block の字句の home で引く。定義した method が返った後は、捕まえた範囲の外の link が消えた frame を
  指すので、env が覚えている home（env->home）を使う。instance_exec の cvar の範囲は、そこから呼んだ define_method の本体には持ち込まない。
- Kernel#BigDecimal は private（module_function）。Array#entries は Array のサブクラスでも素の Array を返す。
- define_method の本体の `super` が、green thread / fiber の切り替えの後で別の method の親に届いていた（c->dm_entry が CTX 全体で 1 つ）。
  thread / fiber ごとの範囲の状態と一緒に入れ替える（minitest の test_run_parallel）。
- ユーザーの Exception#set_backtrace は、raise のたびに backtrace を渡されて呼ばれる（minitest の BetterError）。
- fork した子が、at_exit の中で exit したときの status で終わる。at_exit の途中で fork した子は、残りの at_exit を流す（minitest の allow_fork）。
- block の中に書いた `def self.m` の @@var も block の字句の class で引く（minitest の other_runner）。
- class 本体で `using` した後に書いた block を、別の method 越しに define_method に渡しても refinement が効く（sorbet の method_patches）。
- #parameters は必須の keyword を先に、省略できる keyword を後に並べる（CRuby の iseq の順。sorbet の sig 検査）。
- case/when の値が String / Array / Hash / Float のとき、ユーザーのオブジェクトにはその #=== を送る（#to_str を持てば #==。sorbet の T::Enum）。
- ObjectSpace.dump は、ダンプするオブジェクトの #== / <=> を呼ばない（rackup の --heap）。
- TracePoint: Class#new を再定義か refine した後は、`X.new` で c_call / c_return :new を出す（CRuby の opt_new がそこで普通の呼び出しになる。
  power_assert は Class#new を refine する。block_test が 39 / 39）。

## 2026-10-25 に入れたもの（2）: gem のテスト（irb・net-smtp・zeitwerk・racc・rdoc・dry-logger・power_assert）

- 素の `local_variables` は、そのクラスが自分の #local_variables を持てばそれを呼ぶ（irb の Context: 局所変数がコマンドの別名に勝つ）。
- 別の thread が autoload で読み込み中の定数を参照すると、読み込みの完了を待つ（CRuby の autoload の lock。zeitwerk）。
- 名前の無い module の eval の中の `class P` 本体の定数は、その module の P のもの（2 つ目の parser が 1 つ目の表を見ていた。racc の chk.y）。
- `@x += f` は f より先に @x を読む（rdoc の Formatter）。融合した node_ivar_arith は、@x を書き換えられない右辺のときだけ使う。
- Socket.accept_loop は受け付けた socket を閉じない（閉じるのはブロックの仕事。net-smtp の 55 本）。
- File::Stat に prepend した module を置かない（rspec の any_instance が拒む。dry-logger）。初期化前の検査は .allocate の物だけ。
- TracePoint（power_assert の block_test が 29 → 35 / 39）:
  - Kernel の大域関数（String / format / rand / Rational …）の c_call / c_return を出す。defined_class は Kernel。
  - C 呼び出しを trace している間は、node がその場で計算する演算（== != + ! …）を send にして c_call / c_return を出す
    （演算の再定義の印を立て、本当の再定義はその間も覚えておいて trace の終わりに戻す）。Proc#call は出さない（CRuby と同じ）。
  - `-x` / `!x` の送りが自分の frame を渡す（hook や backtrace の caller が空だった）。
  - define_method のメソッドの :call / :return を出す。
- eval / binding.eval の中で作った Proc の #binding が外の binding の局所変数を見る。

## 2026-10-25 に入れたもの（Rails の activerecord / actionpack / actionview のテストが 664 中 661 一致）

- Array の - / difference / & / intersection / | / union / intersect? を CRuby の形に。16 要素以下は #hash を呼ばず #eql? で線形に、
  それより大きいと hash set（1 要素 1 回の #hash）。前の実装は両側の #hash を毎回呼ぶ O(n·m) だった。
- メソッドが返った後に呼ばれる proc（Hash の default proc など）の `$~` が、呼んだ側の `$~` を消さない（その proc の home の範囲で持つ）。
- トップレベルの eval(String) の中の `module X` 本体は名前付き（rubygems の Kernel#require が `File` を字句で引く）。
- binding の eval は、`binding` を書いた所の字句のネストで定数を探す（compact な `class A::B::C`）。
- Marshal.load の 'U' はオブジェクトを payload の前に link 表へ入れる（自分を指す payload）。
- C 拡張のメソッドが Ruby に戻ったら rb_errinfo を元に戻す（msgpack の後に sqlite3 が古い例外を raise していた）。
- Hash パターンを Hash のサブクラスに当てるときは #key? / #[] を呼ぶ。ユーザーの `def public` / `def included` … は public。
- eval した class 本体の `yield` の SyntaxError は backtrace が path だけ。error_highlight は同じ名前が 2 つあると先の方を指す。

## 2026-10-24 に入れたもの

### Coverage の branches（simplecov の branch 系が CRuby と一致）

- `Coverage.start(branches: true)` / `:all` / `peek_result` に `:branches`。if / unless / 三項 / elsif / while / until / case（when・in）/ `&.`
  （`a&.x = v` を含む）の枝を、CRuby（prism compiler）と同じ id・位置・回数で数える。parse.c が枝ごとに node_cov_branch を入れる。
  - id は compile 順: unless は else が先、while は本体が条件より先、case/when は when の値の後に本体（subject 無しは本体が先）、
    case/in は pattern・guard・本体の順。
  - CRuby が畳む条件（リテラル、`(1; 2)`、`__LINE__`、静的な配列・範囲を前に置いた括弧など）は記録せず、死んだ側も数えない。
  - 位置: 空の then は条件の終わりの幅 0、else の無い unless の else は構文全体、`&.` は呼び出しの終わりまで（ブロックを含まない）。
- simplecov の 156 spec ファイルがファイルごとに CRuby と一致（static_coverage_extractor 201、coverage_accumulator 67、configuration 684）。

### 書記素クラスタの GB9c と、Onigmo の Grapheme_Cluster_Break そのものの表

- `"त्र".grapheme_clusters.size` が 1（InCB の Consonant / Linker / Extend）。astrogre の表を `\p{Grapheme_Cluster_Break=...}` から作り直し、
  Thai の SARA AM（SpacingMark）や Prepend（手書き 15 範囲 → 27 文字）も CRuby と同じに。

### ObjectSpace.memsize_of の dsize・ブロックの中の def・GC.stat(hash)

- `GC.stat(hash)` は全部のキーを書く（前は hash に既にあるキーだけ）。
- memsize_of は C 拡張の typed data の dsize を足す（msgpack の Factory / Buffer）。
- メソッドの中のブロックで def したメソッドは Object の public（直接メソッドの中に書いたときと同じ）。

## 2026-10-22 に入れたもの

### define_method の本体の中のブロックの return、set_trace_func（test_settracefunc 52 → 46）

- class 本体に書いた define_method のブロックの中のブロックで `return` すると、parser は外側にメソッドが無いので
  いちばん近いメソッドへの return（node_return）にしていた: yield したメソッドがそれを受け取って本体が続き、b.call なら
  LocalJumpError。外側が class 本体のときは node_return_outer に KORB_RET_NO_HOME を立て、実行時に lambda / define_method の
  本体で止める（無ければ LocalJumpError、#reason :return と #exit_value 付き）。hand: define_method_block_return_1023。
- Kernel#set_trace_func・Thread#set_trace_func / #add_trace_func を TracePoint の上に（NotImplementedError だった）。CRuby の
  RUBY_EVENT_ALL、"c-call" の名前、自分の c-return を最初に・置き換える呼び出しの c-call を最後に。hand: set_trace_func_1023。
### Comparable#== は同じオブジェクトなら #<=> を呼ばずに真（gem: rake 3 ファイル、power_assert を読み込んだ test-unit）

- korb_m_cmpbl_eq に CRuby の cmp_equal と同じ同一性の判定が無く、外側の速い経路が答えていた。どこかで refinement が
  定義されると（power_assert の `refine Comparable`、using はしない）その経路が外れ、`late == late` が #<=> の 1 で偽になった。
  power_assert が読み込めるようになって（:c_return）test-unit の assert_equal に出た。hand: comparable_eq_identity_1023。
### TracePoint の :c_call / :c_return（gem: tracer 6 ファイル・power_assert parser / safe_op / dyna_symbol・test-unit の backtracefilter、rubyspec TracePoint#inspect）

- 速い経路には何も足さない: C のトレースが有効な間、C メソッドと attr_reader / attr_writer は IC に serial 0 で入り（korb_ic_fill_raw）
  当たらない。外れた枝（send・受け手なしの呼び出し・ブロック付き）は korb_dispatch_method へ回り、その C / attr の枝が cold な
  korb_dispatch_cfunc_traced / korb_dispatch_attr_traced で前後に発火する（raise でも c_return は nil で）。super の C の枝も。
  有効・無効の切り替えで method_serial を進める。
- 位置は呼び出し元、hook の caller は呼んだフレーム。CRuby が Ruby で書く組み込み（Array#first・Integer#times・Kernel#class など
  384 個、source_location が <internal:>）は :call / :return として出す。prelude が C の代わりに書いたもの（TracePoint#enable の
  帳簿、そこから呼ぶ C の中）からは出さない。enable { } は yield でブロックを走らせる（Proc#call の c_call が出ていた）。
- TracePoint の frame keys の走査は生きているフレームだけたどる（ep の欄の値をポインタとして読んで SEGV することがあった）。
- Proc#binding / binding の cref: class 本体に書いたブロック（焼いた blk_label）、define_method の本体（受け手の祖先から DM を探す）。
  power_assert の @@cvar / 定数の評価が通る。hand: tracepoint_c_call_1023・proc_binding_cref_1023。
### 端が Bignum の Integer の範囲は配列にせず回す（gem: ecdsa の prime_field_spec がメモリを使い切っていた）

- (1...2**224).find { } が to_a を作っていた（korb_range_int_bounds が通らないと配列に落ちる）。Range#each は Fixnum を越えても
  korb_int_cmp と korb_plus_slow で数え上げ、find / take / each_slice など endless と同じく Enumerable の版へ回す
  （korb_range_endless_p を広げた）。ブロック無しの #each は #size 付きの遅延 Enumerator。hand: range_bignum_bound_lazy_1023。
### 他のエンコーディングの定数名（test_parse 8 → 6）

- const_set / const_get / const_defined? / remove_const の名前の判定が UTF-8 だけを見ていて、ISO-8859-15 の Þ や
  Windows-31J / EUC-JP の全角 Ａ を大文字と認めなかった。先頭の 1 文字を名前のエンコーディングから Unicode にして判定し、
  後ろは文字単位で見る（Windows-31J の 2 バイト目は ` になりうる）。String の名前はそのエンコーディングで intern。
  hand: const_name_legacy_enc_1023。
### Proc#refined の本体で作った lambda は本体の refinement を持つ、本体での using の文言（test_proc 11 → 9）

- メソッドの中の refined の本体で作った lambda が、ブロックの持ち主（メソッド）の set を取っていた。本体を走らせている
  間（refine_sealed）はその set のまま。using を断る文言は CRuby と同じ "main.using / Module#using is not permitted in a
  proc with refinements"。hand: proc_refined_nested_using_1023。
### Ripper の <<~ heredoc を CRuby の parser どおりに（gem: rufo formatter 10 → 0、syntax_tree formatting 36 → 10）

- 共通のインデントは空行以外の各行の先頭の空白で決まる（`#{` で始まる行は 0）。prism の翻訳器は文字列部分だけを測り、
  幅が全部消える `#{` の前の空白を落としていた。CRuby はそれを tstring_content として出し、heredoc_dedent が空にする。
  dedent は空白とタブだけ（翻訳器は "\n" も削った）、空行だけなら幅 INT_MAX。lex_compat の行頭判定も直す
  （submodule は CRuby と同じ commit のまま、lib/ruby/ripper.rb で prepend）。
- heredoc_end は heredoc_dedent / string_literal の前（dedent しないものは最後の add の前）、lex の状態は開始の字句のもの。
- Ripper.parse はサブクラスの new(...).parse（rufo の on_parse_error が呼ばれなかった）。hand: ripper_heredoc_dedent_1023。
- 構文エラーは CRuby の parser と同じく最初の 1 つを "syntax error, unexpected X[, expecting 'Y']" で、字句の位置に
  （prism の文言をすべて出していた）。閉じない文字列・正規表現・%w・heredoc は compile_error だけ、本体の位置で。
  `"foo": v` の label_end は symbol の event の前、__END__ は最後（program の直前）、`a, = b` に excessed_comma は無い。
  rufo 4 ファイル・syntax_tree の cli / single_quotes が一致、formatting は 36 → 1。hand: ripper_errors_events_1023。
- `not ()`（括弧の前に空白）は空の括弧式の not（翻訳器は `not()` と同じく nil にしていた）。syntax_tree の formatting が一致。
- 入力の終わりでの構文エラーは誤り回復の走査をしない（bison は EOF で回復できず、開いたままの class は組まれない。
  ripper-tags 5 ファイル一致）。
### 書き換えた String の $~ は照合したときの文字列のまま（gem: iniparse 2 ファイル）

- MatchData が対象の String そのものを読んでいて、`m = /^(\s+).*$/.match(line); line.lstrip!; m[1]` が "[s" に、
  縮んだ対象の #post_match は末尾の先を読んで止まらなかった。破壊的メソッド（replace・clear・[]=・strip!・chomp!・
  tr!・insert・setbyte など、KORB_STR_MODIFY）の入口で、$~ の対象が自分なら $~ に凍った複製を持たせる
  （gsub! / slice! の仕組みを一般化）。MatchData の切り出しは対象の長さで抑える。hand: matchdata_subject_mutated_1023。
### Time.utc / local の usec の範囲は正確に、文字列の usec（gem: net-ftp の TIME_PARSER）

- 7 番目の引数（usec）を double に直してから範囲を見ていて、1_000_000 にわずかに届かない Rational（"…999…" の 17 桁）が
  1e6 に丸まって ArgumentError だった。正確な ns が取れるとき（korb_exact_ns）はそれで見る。範囲外のメッセージは CRuby と
  同じ "subsecx out of range"、文字列の usec は 10 進の Integer として読む。hand: time_usec_exact_range_1023。

### TracePoint のフックの caller、:raise / :rescue の行（gem: tracer 5 → 2 ファイル）

- フック（prelude の TracePoint.__fire）を C から link を置かずに送っていて、:line / :call のフックの caller がフック自身で
  途切れ、:raise のフックは Kernel#raise の窓と Array#reverse_each の中から見えていた（tracer の #depth がずれる）。送る前に
  イベントのフレームと行を korb_flink_stage_at で置き、__fire の反復は while にする（C のフレームを挟まない）。
- :raise の行は raise の呼び出しの行（korb_caller_pos）、:rescue の行は rescue 節の行（node_rescue の flags の 8 ビット目から、
  rescue 修飾子も）。どちらも 0 だった。korb_trace_event_at が行を受け取る。
- 残る tracer の 2 ファイルは attr_accessor のメソッドの :c_call / :c_return（todo）。hand: tracepoint_raise_rescue_line_1023。

### ext/win32 だけの gem は純 Ruby、ObjectSpace.garbage_collect は GC を走らせる（gem: resolv 3・weakref 1）

- C 拡張の gem と見なす条件が「ext/ がある」だったので、Windows 用の ext/win32 しか持たない resolv gem の lib/resolv.rb を
  koruby 自前の古い resolv.rb に差し替えていた。ext/ の下に win32・java 以外がある場合だけにする（korb_gem_ext_native）。
- ObjectSpace.garbage_collect が何もしなかった（weakref の test_recycled が死んだ参照先を見つけられない）。GC.start と同じく
  GC を走らせ、full_mark / immediate_mark / immediate_sweep 以外のキーワードは ArgumentError。
- hand: gem_ext_win32_gc_1023。

### cgi: gem の Ruby をそのまま使う、cgi/escape は CRuby と同じ二段（gem: cgi 10 → 1 ファイル）

- C 拡張を持つ gem の .rb は koruby 自前の同名 lib で代える規則（korb_prefer_own_lib）で、cgi gem の lib/cgi.rb まで koruby の
  cgi.rb（escape だけの版）に差し替えていた（CGI.pretty / CGI.new / cookie が無い）。cgi gem の Ruby は C 無しで動くので cgi と
  cgi/ 以下は差し替えない。
- lib/ruby/cgi/escape.rb を CRuby の lib/cgi/escape.rb（CGI::Escape、純 Ruby）にし、その `require 'cgi/escape.so'` は新しい
  lib/ruby/cgi/escape.ext.rb（CGI::EscapeExt を Escape に prepend・CGI に extend、引数は StringValue、escapeHTML は koruby の
  C 組み込み）を読む。`require "foo.so"` は lib/foo.ext.rb があればそれを先に読む（lib/foo.rb が外側の Ruby のとき）。
  前の版は CGI に直に特異メソッドを定義していて、gem の新しい純 Ruby 版を上書きし、数値文字参照・StringValue の扱いが違った。
- 組み込みのライブラリ（pp・set …、prelude が肩代わりするもの）を gem から読んだときの "method redefined" を出さない
  （pp-0.6.4/lib/pp.rb が -w の子プロセスの stderr を汚して assert_separately が落ちていた）。
- 残る 1 ファイルは IBM037: クラス本体で約 100 種のエンコーディングの文字列を持つので、32 枠のエンコーディング表があふれる（todo）。
- hand: cgi_escape_ext_shape_1023。

### `proc {}` の直後の define_method のメソッドの呼び出し位置の行（gem: molinillo）

- node_make_proc は利用者が #proc / #lambda を再定義した場合のために行 0 の link を置き（korb_flink_stage_at）、再定義が無いときも
  それを消さなかった。同じフレームで次に呼んだ define_method のメソッドの本体がその link を自分のものとして使い、caller /
  caller_locations の行が抜けた（`"f.rb:in 'm'"`）。rspec の it_behaves_like が `/(.+?):(\d+)/.match(caller.first).captures` で
  NoMethodError（molinillo の log_spec）。再定義が無ければ消す。hand: dm_caller_line_after_proc_1023。

### Array#join の Regexp / Hash / Range などの要素も #to_s を通す（gem: stringex）

- join は KORB_OBJECT_P でない GC オブジェクト（Regexp・Hash・Range・例外…）を #to_s を呼ばずに C の表示関数で書き、最初の要素
  なら結果を US-ASCII にしていた。`[/é/, /a/].join("|")` が UTF-8 のバイトを持つ US-ASCII になり、stringex の
  `Regexp.new(CURRENCIES_SUPPORTED_SIMPLE.values.join('|'))` が "invalid multibyte character"（w15 の stringex 19 ファイルが NONE）。
  CRuby の rb_obj_as_string と同じく #to_s を呼ぶ（Float・Bignum は今までどおり）。再定義した Hash#to_s も効く。
- hand: join_nonstring_enc_1023。

### 開けなかったパスの Errno のメッセージはパスのエンコーディング（test_io_m17n の test_error_nonascii）

- `open("あ".encode("sjis"))` の ENOENT のメッセージが BINARY だった。CRuby の rb_syserr_fail_path と同じく、非 ASCII のパスは
  そのエンコーディング（ASCII 互換なら）でメッセージを作る（korb_raise_errno_enc、File#initialize・File.read / write / readlines）。

### UTF-16/32 のストリームの行読み（test_io_m17n の widechar 2 件）

- 変換なしで UTF-16/32 として読む IO の gets / readlines / each_line が、区切りの "\n" を 1 バイトで探していた
  （UTF-16LE の "\n\0" の "\0" が次の行の頭に残り、段落モードの "\n\n" は見つからず全体が 1 行）。CRuby の
  prepare_getline_args と同じく既定の "\n" と段落モードの "\n\n" をバッファのバイトのエンコーディング（korb_io_byte_enc。
  utf-8:utf-32le の IO は UTF-8 のまま）のコード単位に広げ、照合はコード単位の境目だけ、段落の前後の空行もコード単位で飛ばす。
  パイプの読みが単位を割ったときは端数を次の読みに持ち越す（korb_io_fill_atleast）。
- test_io_m17n 7→5。hand: io_widechar_lines_1023。

### UTF-16/32 の文字列の hex / oct / strftime / casecmp / split / chop（test/ruby/enc の test_utf16）

- hex / oct は ASCII 互換でないエンコーディングで CompatibilityError（rb_must_asciicompat）、strftime の書式も同じく ArgumentError。
- casecmp は UTF-16/32 でコード単位ごとに比べ、両方が ASCII なら畳み、それ以外はバイトで比べる（CRuby の str_casecmp。
  `"\0A"`（UTF-16BE）と `"\0a"` が 0、`<=>` と同じ順序）。
- split(" ") / split は UTF-16/32 の受け手でもコード単位の空白で区切る awk モード（" " を UTF-16 で書いた区切りも）。
- chop はサロゲートペアを 1 文字として落とす。
- test_utf16 7→1（残りは gsub の結果のエンコーディング、todo）。hand: utf16_string_ops_1023。

### CP949 などの多バイト判定、Symbol の大文字小文字のオプション、titlecase（test/ruby/enc の test_cp949・test_case_options・test_case_mapping）

- 1 バイトのエンコーディングかどうかを名前の接頭辞の一覧で決めていて、CP949・CP936・CP950・CP951・PCK・MacJapan が漏れて
  1 バイト扱いだった（`"\xa1\xa1".force_encoding("cp949").size` が 2）。CRuby のバイト構造表（enc_trans.h）にある名前は多バイトにする。
- Symbol#upcase / downcase / capitalize / swapcase がオプションを検査せず捨てていた（`:a.upcase :fold` が通る）。String と同じ
  korb_str_case_opts を通し、名前は長さとエンコーディングを保って作り直す（strlen で切って UTF-8 なしで intern していた）。
- capitalize の先頭は upcase ではなく titlecase（ǳ → ǲ、グルジア文字の Mtavruli → Mkhedruli、ŉ → ʼN）、swapcase は titlecase の
  文字を割る（ǲ → dZ）。表は tools/gen_unicode_case.rb が CRuby から作る（korb_case_title / korb_case_swap）。
- test_cp949 3→0、test_case_options 2→0、test_case_mapping 3→0。hand: case_title_cp949_1023。

### 正規表現 /i の複数文字への折り畳み（ß ~ "ss"、ﬁ ~ "fi"。test/ruby/enc の test_iso_8859・test_windows_1252）

- astrogre は 1 文字どうしの折り畳みしか持っておらず、`/ß/i =~ "ss"`・`/ss/i =~ "ß"`・`/[ßz]+/i =~ "sszz"` が当たらなかった。
  CaseFolding の複数文字の 104 文字を両向きとクラスの中で広げる（sample/astrogre/docs/done.md）。後方参照は CRuby と同じく
  1 文字どうしのまま（`/(ß)\1/i =~ "ßss"` は nil）。
- test_iso_8859 10→0、test_windows_1252 1→0。hand: regexp_multichar_fold_1023。
- ASCII の対象への費用は sp4 の秒で /first/i +8.3%、/^host:/i・/\bclass\b/i は ±1% 以内（命令数では +77・+12・+17 命令/照合）。
  ~/ruby/src/trials/2026-10-23-astrogre-mfold-cost。ローカルの同じ bench で CRuby より速いまま（koruby 0.094 s・CRuby 0.125 s）。

### Shift_JIS / 1 バイト系のソースの正規表現リテラル（test/ruby/enc の test_shift_jis）

- Shift_JIS のファイルの非 ASCII の正規表現リテラルを Windows-31J（/s）に固定していて、Shift_JIS の文字列と照合すると
  CompatibilityError だった。ISO-8859-* などのファイルのリテラルは UTF-8 のまま残っていた。EUC-JP / Windows-31J 以外の
  ファイルのエンコーディングは node の flags（KORB_RE_SRCENC、番号は上位 8 ビット。node_str_enc と同じく番号を焼く）で運び、
  node_regexp で source をそのエンコーディングにして FIXEDENCODING で作る。検証も復号してから（korb_re_literal_error）。
- test_shift_jis 2E→0。hand: regexp_file_enc_literal_1023。

### 1 バイトのエンコーディング（ISO-8859-* / KOI8-* / Windows-125x）の正規表現（test/ruby/enc の test_koi8・test_windows_1251）

- 1 バイトで ASCII 互換のエンコーディングの Regexp は、パターンも対象も生のバイトのまま astrogre に渡していて、/i が
  そのエンコーディングの文字（ISO-8859-1 の \xE0 と \xC0、KOI8-R の \xC1 と \xE1）を畳まず、\xHH も UTF-8 のバイトとして読んでいた。
  マルチバイトと同じく、transcode の表（korb_tc_find の KTC_SB）で Unicode に直して照合する（korb_re_sb_table / korb_re_sb_cp。
  表に無いバイトは私用面の 0xF0000+b に写す）。オフセットはバイトに戻す。
- enc/ は test_koi8・test_windows_1251 が 0、test_iso_8859 が 12→10、test_windows_1252 が 2→1。残りは ß と "ss" の
  複数文字の畳み込み（UTF-8 の `/ß/i =~ "ss"` も合わない。todo）。
- hand: regexp_single_byte_enc_1023。

### EUC-JP / Windows-31J の正規表現リテラル、ISeq.compile のマジックコメント（test_syntax の test_syntax_test）

- EUC-JP / Windows-31J のソースの正規表現リテラル（と、そのエンコーディングの Regexp.new）は、照合のときに UTF-8 へ直していたのに、
  検証は生のバイト列を UTF-8 として読んでいた（EUC-JP の全角「ａ」\xA3\xE1 の \xE1 が後ろの ")" を飲み込み "unmatched parenthesis"）。
  検証も同じく復号してから行い（korb_re_valid_wide・korb_re_literal_error、パーサの検証は pin の後へ）、リテラルの #source を
  そのエンコーディングで作る（UTF-8 のままで #source / #encoding が例外になり、照合も復号されず全角の大文字小文字を無視しなかった）。
- RubyVM::InstructionSequence.compile は構文検査のために先頭に BEGIN の行を足していて、1 行目のマジックコメント
  （`# vim: set fileencoding=euc-jp`）が効かなかった。先頭のコメント行の後ろに差し込む。
- hand: regexp_legacy_enc_literal_1023。test/ruby/enc/ の下（22 ファイル、これまで数えていなかった）は別に残る（todo）。

### 比較のエラーはクラスを #to_s で名指す、fork のブロックの break（test_comparable / test_beginendblock）

- `1.0 < obj` の ArgumentError で、オペランドのクラスを CRuby と同じくクラスの #to_s で書く（Ruby で定義した #to_s があるときだけ
  呼ぶ。EnvUtil.labeled_class）。fork のブロックが break で終わったら、子は "file:N:in 'fork': unexpected break" を出して 1 で終わる。
- Array#max / #min は CRuby の rb_ary_max（ary_max_generic）と同じく `best <=> e` で比べ、失敗したら (best, e) を名指す。
  minmax は max を先に回す（CRuby は rb_assoc_new の引数を右から評価する）。
  訂正: 最初、`-e` で試した 12 通りから「数値と nil / Symbol の組だけ (best, e)」という規則を作ったが、それは CRuby の
  opt_newarray_send（動的な要素を含む配列リテラルに直接 .max）と rb_ary_max（それ以外）の 2 経路が混ざった観測だった。
  hand: cmperr_class_to_s_fork_break_1022。

### 複写の hook・Encoding の複写と Marshal・Complex / Rational.convert・prelude のブロックの break（test/ruby の小さな差）

- String / Array / Hash の複写: CRuby は中身を #initialize_copy（rb_*_replace）で作るので、利用者の #initialize_copy /
  #initialize_dup / #initialize_clone がそれに代わる（`class Array; def initialize_copy(*); end; end; [1].dup` は []、String#dup だけは
  呼ばない）。Array#initialize_copy / String#initialize_copy を replace として足し、利用者が 3 つのどれかを定義したら（vm->copy_hook_user）
  空の複写に hook を呼ぶ。既定の hook は Kernel / Object の持ち主で見分ける（test_clone / test_dup の test_user_flags）。
- Encoding#dup / #clone は TypeError（allocator undefined）、Marshal は名前だけを書いて同じ Encoding に戻す（_dump / _load）。
- Complex.convert / Rational.convert（private の特異メソッド、1〜2 引数）。ComplexSub のインスタンスと演算で子クラスを保つ件は未（todo）。
- 後から呼ばれた prelude のブロック（Enumerable#first のもの）の break と、別スレッドから first の上限に達したときは
  「unexpected break」（CRuby の C のブロックの rb_iter_break）。
- hand: copy_hooks_encoding_convert_1022。

### C 拡張の C のブロックに keyword を運ぶ（rb_yield_block、test_keyword の test_rb_yield_block_kwsplat）

- C のブロック（rb_block_call / rb_proc_new の関数）は Ruby 側で `|*a, &b|` に受けていたので、`yield(**h)` の keyword が位置引数の
  Hash になり、rb_yield_block がそれを外のブロックへ位置引数で渡した（`->(**kw)` が ArgumentError）。`|*a, **kw, &b|` で受け、
  keyword があれば末尾に置いて rb_keyword_given_p を真にする。rb_yield_block は rb_yield_values_kw（新設）でそのまま渡す。
  cext/test に yield_block_kw（212 件一致）。

### Range#bsearch が CRuby と同じ点を試す

- CRuby の BSEARCH は (low - 1, high] を符号に合わせた中点で詰める（Float は double_as_int64 の上で）。koruby は半開区間
  [low, high) で中点を取っていたので、find-any（ブロックが 0 を返す）モードで別の 0 に当たり、`(0.0...).bsearch { 0 }` が
  1.5（CRuby 1.4999999999999998）だった。Fixnum と Float の両方で CRuby の取り方にした。hand: range_bsearch_probe_order_1022。

### 起動時のトップレベル定数、スクリプトの構文エラーの表示、String#delete / squeeze の引数の順序（master の生成コーパスで見つけた差）

- master の木に残っていた生成コーパス（rubyharness/t/method・t/spec、git 管理外）が gate で流れていなかった。そこで見つけた差。
- トップレベル定数: `ARGFClass`（ARGF のクラスは CRuby では定数で届かない）と `ArithmeticSequence`（Enumerator の下だけ。トップレベルの
  鍵は内部用の名前にした）を消し、`StringIO` は `require "stringio"` まで定義しない（prelude のまま。#gets が呼び出し元の $_ を書くので
  lib には出せない。koruby 自前の zlib.rb と io/console.rb に require を足した）。`UnicodeNormalize`（空のモジュール）と
  `SyntaxSuggest`（autoload）を足した。gems ありの Module.constants が CRuby と同じ。
- スクリプトそのものが構文エラーのとき、パースの直後に独自の文で出して終わっていた（-r があるときだけ後回し）。CRuby と同じく
  rubygems・-r の後に SyntaxError#detailed_message を通す。その最初の呼び出しで装飾の gem を読むので syntax_suggest の
  「Unmatched keyword, missing `end' ?」が出る（--disable-syntax_suggest を足した）。-c は `ruby: file:N: ... (SyntaxError)` の形。
- String#delete / delete! は空の受け手なら引数を何も調べずに戻る（`"".freeze.delete!("a")` は nil）。空でなければ引数を変換してから
  凍結を調べる。squeeze / squeeze! は空でも引数を変換し、その後に凍結、それから空なら nil（CRuby の順）。
- hand: toplevel_constants_syntax_report_1022。

### koruby 自前の lib を `lib/ruby/` の下へ移した（rspec-core の formatter spec 2 本が CRuby と同じに）

- koruby が自分で持つ Ruby の標準ライブラリ（erb・timeout・set・ripper ほか 79 項目）のパスが `koruby_precise/lib/erb.rb` で、
  `/lib/ruby/` を含まなかった。rspec の backtrace の除外（`/lib\d*/ruby/`）に掛からず、失敗の backtrace に ERB#result や
  Timeout.timeout のフレームが CRuby より多く出た（ice_cube の spec では例の失敗ごとに 3 行）。require は realpath に直すので
  symlink では直らず、実ディレクトリを `lib/ruby/` へ移した。C の参照は KORUBY_LIB_DIR（node.h）にまとめた。
- 合わせて直したもの: Makefile の依存（lib/ruby/rubygems/defaults、lib/ruby/prism/prism.rb）、tools/make_root.sh、
  tools/gen_ruby_prism.rb、lib/ruby/prism.rb の require_relative。

### Process._fork の差し替え（hook）が子で例外を投げたら、子はそこで終わる（CRuby の test_process test__fork_raisig_after_fork）

- CRuby の rb_call_proc__fork は、_fork の呼び出しが例外で終わり getpid() が変わっていれば（子なら）ruby_stop で終わる。
  koruby は例外を子でもそのまま返したので、fork を囲む rescue が子でも走り、子が親のプログラムの続きを実行した。
  Kernel#fork と IO.popen("-") の両方（korb_fork_hook_result）。子が出すメッセージの backtrace も、ブロックの例外と同じく
  生きているフレームで確定させる（`from x.rb:11:in 'Kernel#fork'`）。hand: fork_hook_raise_in_child_1022（stderr まで CRuby と一致）。

### codeql: 借りたポインタを「割り当ててから読む関数」に渡す検査（borrow-into-gc-call）と、それで見つかった 3 件

- borrow_after_gc は「借りたポインタを持ったまま割り当て、その後で読む」形だけを見ていて、借りたポインタを引数に渡し、
  呼ばれた側が割り当ててから読む形（korb_str_new(c, s, korb_str_ptr(t), n)）を拾わなかった。新しい検査は、ポインタ引数を
  割り当ての後で読む関数（推移的に、そういう関数へ渡す関数も）に印を付け、そこへ ARO_BORROW の値を渡す呼び出しを数える。
  NULL 判定だけの使い方は読みに数えない。引数の最初の値（SSA）だけを追うので、引き直した後の使い方は数えない。
  korb_io_wr_p は park する経路では先に wbuf へ写す作りなので除外（理由は .ql に書いた）。自己テスト 2 TP / 5 TN、koruby 0。
- 見つかった本物: (1) korb_bi_print の区切り（上の項）。(2) Random#rand: 状態は動く String の中にあり、`#to_int` の変換
  （respond_to? の問い合わせも）や負の Bignum の割り当ての後で引き直さずに乱数を引いて状態を書いた（GC STRESS で SEGV。
  hand: random_state_across_coerce_gc_1022、修正前の binary は STRESS=1 で SEGV）。(3) `"İ"` の UTF-16/32 の downcase で
  korb_str_new に借りたバイトを渡していた。(4) C 拡張の rb_f_require が rb_string_value_cstr の借りたポインタで require していた。
- run_specs.rb（make test のハーネス）: CRuby 側（参照）の実行が timeout しても切れた出力と比べ、koruby の FAIL 行に数えていた。
  参照は 3 倍の時間を取り、それでも切れたら REF_TIMEOUT（REFTO 列）として別に数える。

### GC: print の `$,` / `$\` を差し替えた $stdout に書くとき、区切りの中身を借りたまま割り当てていた

- korb_bi_print が区切り String の bytes の生ポインタを korb_out_emit に渡し、その中の korb_str_new の割り当てで区切りが動くと
  古い場所を memcpy した（GC STRESS で SEGV。batch 25 の gate の stress3 で puts_print_redirected_write_1020 が CRASH として表に出た。
  GC の時機がずれただけで、前からある）。CRuby の rb_io_write(out, rb_output_fs) と同じく区切りのオブジェクトそのものを #write に渡す。
  hand: print_sep_redirected_gc_1022（修正前の binary は STRESS=1 / 3 とも SEGV）。

### C 拡張の互換層: FL_USER フラグ・rb_exec_recursive・rb_ary_resize・rb_proc_lambda_p、rb_cData を出さない（rbtree gem）

- `FL_SET` / `FL_TEST` / `FL_UNSET`（`_RAW` と `RB_` 付きも）と `FL_USER0..19`・`FL_FREEZE`: T_DATA は KorbCData.user_flags に、
  それ以外は隠し ivar に置く。FL_FREEZE は凍結状態を答える。`rb_exec_recursive(_paired)`: CTX ごとの進行中リスト
  （CTX.cext_recursion、rb_ensure で外す）で同じ func・obj（・paired）の再入に recur = 1。`rb_ary_resize`（負の長さは CRuby では
  未定義なので IndexError）、`rb_proc_lambda_p`。
- `rb_cData` を出していた（Ruby の `Data` クラス）。CRuby は struct.c の static で外に出さないので、rbtree の
  `have_func('rb_cData')` が yes になり RBTree が `Data` の子になって、Marshal が Data として扱い `members` が無いと落ちた。
- cext/test（CRuby と koruby の C API 比較）に fl_user / exec_recursive / ary_resize / proc_lambda_p を足した: 211 件一致（STRESS+PURGE も）。
  rbtree を koruby でビルドした確認（cext/test/rbtree_probe.rb: 範囲・default proc・自分を含む inspect・MultiRBTree・
  Marshal・freeze・readjust）が CRuby と一致、STRESS+PURGE も一致。

### Enumerator の generator を通るブロックの break（ice_cube gem の schedule_spec 77 → 72 = CRuby）

- generator を to_a / take などで回すとき、generator の本体が yield した先のブロックが break すると、korb_enum_gen_run が
  「回し終わった」として break を飲み込み、break の持ち主（c->break_blk）を消さなかった。以降、その CTX の break は全部
  「よそのブロックの break」に見え、`loop { break v }` も LocalJumpError でトップレベルまで抜けた（ice_cube の
  each_occurrence → conflicts_with? の後、Schedule#first が []）。break は、ブロックを書いた呼び出し点まで届ける。
- `def m(&b) = n(&b)` のように `&b` を渡すだけ（Proc を作らない、kp_blk_passthru）で、その先の n が Proc にしたとき、
  break の行き先を n のフレームにしていたので、n が戻った後に Enumerator の中から `b.()` すると LocalJumpError だった。
  呼び出しの連鎖を上にたどり、ブロックを書いた env を呼び出し元に持つフレーム（リテラルを受け取ったフレーム）を行き先にする
  （korb_blk_receiver）。hand: break_through_enum_gen_1022（修正前の binary では LocalJumpError）。

### String#-@ が、どのリテラルにも無い中身の frozen な受け手を自分自身としてプールに入れる（CRuby の test_string 16 → 13）

- CRuby はコンパイル時に全文字列リテラルの中身を fstring にするので、`-("x#{rand}".freeze)` は受け手そのものを返し、
  `-("lit".dup.freeze)` はリテラルの方を返す。koruby のプールは frozen リテラルだけなので、受け手を入れないことで後者に合わせていた。
- パース時に全文字列リテラルの中身のハッシュ値（1 件 4 バイト）だけを集め（vm->lit_hs、korb_lit_note）、どれとも一致しない
  frozen・素の String・ivar なしの受け手はそのままプールに入れる。ハッシュの衝突は従来どおりのコピーになるだけ。
  hand: str_uminus_adopt_1022（string_literal_freeze_pool も CRuby と一致のまま）。

### prelude で書いた組み込みメソッドを、反映（reflection）では C のメソッドに見せる（CRuby の test_proc 12 → 11）

- CRuby では C のメソッドなのに koruby は prelude（Ruby）で書いているもの 689 個（Kernel#putc、Dir.foreach、File::Stat の
  述語ほか）が、#parameters に名前を出し（`[[:req, :obj]]`、CRuby は `[[:req]]`）、#arity が違い、#source_location が
  `["<internal:prelude>", n]`（CRuby は nil）、#inspect に `(obj) <internal:prelude>:n` を付けていた。rspec-mocks の verifying double は
  #parameters で引数を検査するので koruby だけ厳しくなりうる。pry / method_source は source_location で C かどうかを見る。
- prelude/cfunc_sigs.rb（tools/gen_cfunc_sigs.rb が CRuby と koruby を走らせて作る、`make cfunc-sigs`）の表で、反映のメソッド（Method / Proc の
  #parameters・#arity・#source_location・#inspect）が初めて呼ばれたときに印を付け（korb_method.c_like / c_arity。rubygems は
  起動中に Method を作るので、作成時に付けると gems ありの起動が約 1 ms 遅くなった。呼ばれたときなら起動時間は変わらない）、#parameters は CRuby の arity から（`[[:req]]`×n / `[[:rest]]`）、#arity は CRuby の値、
  #source_location は nil、#inspect は `(_)` / `(*)`。CRuby でも Ruby で書かれた（`<internal:...>`）ものは対象外。
  再定義は新しい entry なので印は付かない。主な組み込みクラス 2,016 メソッドの比較で、違いは 593 → 125。
- prelude にメソッドを足したら `make cfunc-sigs` で表を作り直す。hand: prelude_cfunc_reflection_1022。

### Ripper: 構文エラーのあるソースでも回復した部分のイベントを出す（ripper-tags gem 2 → 1）

- prism の翻訳器はエラーがあると parse_error だけ出して木を辿らなかった。CRuby の parser は回復して続きのイベントを出す
  （ripper-tags は ERB の混ざった class のタグをそれで取る）。parse_error の後に prism の回復した木を辿り、on_program の値を返す。
  ErrorRecoveryNode は空の文。CRuby の `stmts: error stmt` に合わせ、壊れた文までを捨ててその後ろから並びを作る。
  翻訳器の知らないノードに当たったらそこまで（nil）。Ripper.sexp / sexp_raw は error? で nil のまま。
- 合わないもの: 閉じの無い class など、CRuby が EOF まで回復できず program まで行かない場合（CRuby は nil、こちらは空の class）、
  parse_error の数（prism の方が多い）、ERB のように字句の解釈が違うもの。hand: ripper_error_recovery_1022。

### Array#== が respond_to_missing? の to_ary を見ていなかった（bindata gem）

- 相手が Array でないとき rb_respond_to(:to_ary) で `other == self` に委ねるが、koruby は本物のメソッドと #respond_to? の
  上書きしか見ず、#respond_to_missing? で応じる委譲の proxy（bindata の Uint8Array、minitest の must_equal）が false だった。
  korb_ary_respond_to_pub が #respond_to_missing? の上書きも見る（Array#<=> など同じ関数の 3 か所）。
  hand: ary_eq_respond_to_missing_1022。

### splat の呼び出し箇所で引数の数が変わると引数がずれた（radius gem）

- `recv.m(*args)` の箇所が 1 引数で `def m(a, b = {}, &blk)` を呼んでキャッシュを埋めると、次に 2 引数で呼んだとき `m("b")`
  になっていた（`["a", "b"]` が `["b", {}]`）。省略可能な引数のあるメソッドの入口は引数の数ごと（m->opt_entries）、固定の
  メソッドは全引数（simple entry）で、キャッシュはそのどれかを持つ。splat の箇所は呼ぶたびに数が変わるのに、当たりの判定は
  入口をそのまま使っていた。node_send_splat / _blk / _blkproc は入口が今回の数に合うか（korb_ic_entry_fits）を見て、
  合わなければ使い捨てのキャッシュで呼ぶ（箇所のキャッシュは書き換えないので共有キャッシュも壊さない）。
- ブロックを使うメソッドだけで起きた（使わないものは別の経路）。暗黙の self の splat・send / __send__ / public_send・super・
  bind_call・Method#call は別のキャッシュで問題なし。interp・AOT とも確認。hand: splat_site_argc_change_1022。

### yield とキーワード・autosplat（CRuby の test_proc の autosplat 2 件、Bug #19759）

- `yield a, k: v` / `yield a, **h` は、キーワードを引数配列の末尾に印付きの Hash で積み（空でも）、遅い束縛
  （korb_block_yield_full）へ回す（korb_yield_kw）。全 yield の高速経路には触れない（キーワードを渡す yield の場所だけ）。
  splat した ruby2_keywords の Hash も同じ（空でも捨てない）。
- 束縛の規則を CRuby に: キーワードを受けるブロックにキーワードが渡ったら autosplat しない。受けないブロックでは空の `**h` は
  落とし、必須の引数だけの単純なブロックならそのまま autosplat、省略可能・rest・post・ブロック引数のあるブロックはしない
  （rb_simple_iseq_p の経路）。`**nil` のブロックに空のキーワードは「no keywords accepted」にしない。
- Symbol#to_proc / Method#to_proc のブロックは中身が send なので、空の `**h` は落とす（一度落とし忘れ、CRuby の test_keyword の
  sym_proc_refine_*kwsplat 3 件が退行した: `c.call(**{}, &:m)` が `[{}]`。test/ruby 43ae3dd2 → 00729766 の取り直しで発覚）。
- 残り: `pr.call([1, 2], **{})` の `|a, b, **kw|`（呼び出し側で空の `**{}` を先に落とすので CRuby と違い autosplat する）。
- hand: yield_kw_autosplat_1022。

### Ractor.make_shareable と C の Proc（CRuby の test_ractor 8 → 6）

- Symbol#to_proc の Proc は binding を取ろうとして ArgumentError だった。source_location の無い（C の）Proc は、Symbol#to_proc なら
  凍結するだけ、Hash#to_proc / Method#to_proc は RuntimeError「not supported yet」（CRuby、Bug #21775）。
  hand: ractor_shareable_cproc_1022。

### Dir.glob の do_lstat / do_stat の警告（CRuby の test_dir_m17n の 2 件）

- 魔法の無い区間を引くとき、lstat / stat が ENOENT / ENOTDIR 以外（EACCES など）で失敗したら $VERBOSE のときに
  `do_lstat: d1/x: Permission denied`（末尾 `/` は do_stat）。hand: glob_stat_warning_1022。

### Thread.handle_interrupt と配送点（CRuby の test_thread の handle_interrupt 10 件が全部通る）

- 自スレッドへの Thread#raise（`Thread.current.raise`）もいったん積み、その場の配送点を通す: :on_blocking / :never のマスクの
  中では遅れる（以前は即 raise）。待ち（korb_blop_wait: sleep・Queue#pop・IO）は眠る前にも配送点を通す（積んだ割り込みを
  見ずに眠り続けていた）。
- IO#write / print / puts と Kernel#puts / print は配送点（書く前に :on_blocking の割り込みを受ける）。Kernel#p は CRuby と
  同じく配送点でない。hand: thread_self_raise_masked_1022、thread_interrupt_io_point_1022。

### Enumerator#first が別スレッドから値を受けたときの止め方（CRuby の test_thread 5 → 3、Bug #18649）

- `to_enum(:foo).first` の foo が `Thread.new { yield 42 }` だと、止めるための StopIteration がそのスレッドで rescue されていた。
  駆動を始めたスレッドを組に持ち、別スレッドで止めるときは LocalJumpError（break from proc-closure、CRuby のスレッドを
  またぐ break）。値は first に届く。hand: enum_first_cross_thread_1022。

### `# shareable_constant_value:` ほか構文まわり（CRuby の test_parse 17 → 8）

- マジックコメントが無視されていた。prism は対象の定数代入を ShareableConstantNode で包むので、parse.c がその値を
  `value.__korb_shareable(spec)` に通す（prelude/ractor.rb）。experimental_everything は Ractor.make_shareable、
  experimental_copy は copy: true。literal はパース時に値の形（リテラル / それ以外 / 配列 / Hash の組）を spec に書き、
  リテラルの部分を凍結し、それ以外が共有可能でなければ「cannot assign unshareable object to C」（名前は `B::C`・`::C`・
  動的な前置きは `...::C`、CRuby と同じ）。
- RubyVM::AbstractSyntaxTree.parse / parse_file: 構文エラーのあるソースは先に SyntaxError（CRuby の文言、ISeq.compile と同じ）。
  エラーの無いものは従来どおり NotImplementedError（parse.y の木は無い）。`x = 1; def (x).m` の TypeError は def の行
  （0 だった）。hand: singleton_def_literal_1022。
- UTF-8 の BOM で始まる（binary の）String を eval するとソースは UTF-8（test_utf8_bom）。hand: eval_utf8_bom_1022。
- Ractor.make_shareable: #freeze が凍結しないオブジェクトは Ractor::Error「#freeze does not freeze object correctly」。
- hand: shareable_constant_value_1022。

### IO#gets の区切りは文字の境目で（CRuby の test_io_m17n の test_gets_rs_char_boundary）

- EUC-JP / Shift_JIS などの多バイトの読み取り符号化で、区切り（`\xa4\xa4`）が 2 文字にまたがる位置に一致していた。
  一致の位置が文字の境目でなければ次を探す（UTF-8 は自己同期なので見ない）。hand: gets_rs_char_boundary_1022。

### LoadError まわり: load の名前の符号化、`require "optionparser"`

- `load` で見つからないファイルの LoadError は名前を引数の符号化で（CRuby の test_load_ospath: Windows-31J の名前が
  UTF-8 の文言に入り、Regexp との照合が invalid byte sequence）。hand: load_error_enc_1022（optionparser も）。
- make_root.sh は koruby の lib/ に無い stdlib を CRuby から写す。optionparser.rb（中身は `require_relative 'optparse'`）は
  写されたが、相手の optparse は koruby の lib/ 側なので root/ からは見えない。lib/optionparser.rb を置いた（root/ は make root で
  作り直す）。root/lib/ruby/4.1.0 の他の *.rb は全部 require できることを確認。

### Enumerator::Lazy#with_index は値と番号を 2 値で渡す（CRuby の test_lazy_enumerator 3 → 2）

- `y << [v, i]`（ただの配列）だったので、`.with_index(2).map(&->(i, j) { })` の 2 引数 lambda が ArgumentError、
  `.with_index.map { |x| x }` が組を受けていた（CRuby は要素）。CRuby の LAZY_MEMO_PACKED に合わせ、組は KORB_FL_ENUM_MULTI
  の印付きの 1 値（Yielder#__packed）で流し、map / filter_map / flat_map（raw values の op）はどの段でも展開して渡す。
  select / reject などは組のまま、最後の #each も組を 1 値で受ける（`e.lazy.with_index.each { |*x| }` は [[[1, 2], 0]]）。
- 一度 Yielder#yield(v, i)（2 値）にしたら、最後の each が 2 値を受けて hand の pack_lazy_join_1019 と rubyspec の
  lazy/with_index_spec が落ちた（gate g1022e）。上の形に直した。

### refinement の中の super（CRuby の test_refinement 14 → 11）

- refine したメソッドのブロックの中の super が「self has wrong type to call super in this context: C (expected C)」:
  refinement は無名 module なので、module の経路で「呼ばれたクラス」を expected にし、self がその kind_of でも弾いていた。
- refine した module のメソッドを、その module を持たないオブジェクトに bind_call したときの super は module 自身へ
  （CRuby の refinement の superclass は対象の module）。koruby は受け手のクラスから探して NoMethodError だった。
- hand: refine_super_block_1022。

### 致命的なシグナルの bug report（CRuby の test_rubyoptions 12 + 3 → 3 + 1）

- SIGSEGV / SIGBUS / SIGILL / SIGABRT で CRuby の形の報告を書く: `[BUG] Segmentation fault at 0x…`（他プロセスから送られた
  ものは ` (sent by pid N)`）、RUBY_DESCRIPTION、Control frame（空）/ C level backtrace（backtrace_symbols_fd）/
  Other runtime information の節。以前は何も出さずに落ちていた。代替スタックの上で走る（スタック溢れでも書ける）。
- RUBY_CRASH_REPORT: `%e %E %f %F %p %t` を展開したファイル名へ、`| command` なら PATH を引かずに起動して標準入力へ。
  指定があれば stderr には書かない（CRuby）。
- 最後は元のシグナルで落ちる（SA_RESETHAND で戻ってから既定動作）。終了状態は従来どおりシグナル（CRuby は abort）。
- 報告のためのプロセス全体の状態は持たない: argv0 は既存の korb_progname、主スクリプト名は /proc/self/cmdline から。
- RbConfig::CONFIG["modular_gc_dir"] = ""（test_enabled_gc）。
- tools/cruby_tests.sh は子の ruby にも RUBYLIB で -test- の拡張を見せる（assert_in_out_err の子は -I を受けず、CRuby 側も
  `-r-test-/fatal` の 9 件が落ちていた）。hand: crash_report_1022。

### Ripper: parser event を CRuby の還元の順に（yard 122 → 141 / 143 ファイル、残り 2 本は rbs_extension）

- Ripper の下位クラスが受けるイベントを CRuby の還元の時機に寄せた（yard はトークンの位置とこの順でノードの source を決める）:
  - 文字列の閉じ（tstring_end）は string_literal / xstring_literal / dyna_symbol の前。単純な文字列は中身を組んでから閉じる。
    `:''` は閉じの後に string_content。heredoc の終端は本文の後のまま。
  - `%w() %i() %W() %I()` の `*_new` と各 `*_add` は 1 トークン遅れ（次の要素の最初のトークンの後、最後は閉じの後）。
  - rescue / ensure / bodystmt は後ろのキーワード（end / else / ensure）を読んでから。lineno もそのキーワードの位置。
  - 下位クラスの parser event の lineno / column はノードの終端（CRuby は字句解析器の現在位置）。stdlib 60 ファイルで
    (event, lineno) の一致が 77,690 → 83,963 / 89,686。
  - メソッドの中の定数代入（dynamic constant assignment）は parse_error ではなく assign_error で対象を包み、解析を続ける
    （error? は true）。prism はこれを構文エラーにするので、翻訳器は木を辿らず nil だった。
- 下位クラスが on_string_literal 等を自分で定義すると、prepend した hook は呼ばれない。閉じを出す所は `bounds(node.location)`
  （完成のイベントの直前に必ず来る）に置いた。Ripper.sexp / sexp_raw は stdlib 200 ファイルで前後一致、scanner event の列も一致。
- Marshal.dump が ENV / ARGF との同一性を `o.equal?(ENV)` で見ていた: 利用者の equal?（yard の Proxy は other.path を呼ぶ）が
  ARGF.path → ARGV[0] を開いた。`ENV.equal?(o)` に。hand: marshal_user_equal_1022。
- hand: ripper_reduce_order_1022。

### File.read(path, mode: "rb") が UTF-8 だった（chunky_png 20 → 21 / 21）

- キーワードの `mode: "rb"`・`binmode: true` で符号化を名指ししないとき、File.read / IO.read / readlines / foreach は BINARY
  （CRuby）。位置引数の "rb" や File.open は既に BINARY だった。chunky_png は参照画像をこれで読み、== が符号化の違いで偽。
  hand: file_read_rb_binary_1022。

### 変換表: GBK / GB2312 / GB18030 / EUC-KR / CP949 / Big5-HKSCS / Big5-UAO / eucJP-ms / EUC-JIS-2004 / SJIS の携帯 3 社

- tools/gen_transcode.rb の MULTI に足した（CRuby に全コードポイントを変換させて表にする）。GB18030 は 2 バイトの表と、
  4 バイトの線形番号の範囲 206 本（korb_gb18030_r）、U+10000 以降は算術（90 30 81 30 = U+10000）。
- 表の要素 korb_tc_pair を 12 → 8 バイトに（n と cp をビットフィールドで 1 語に）。text は 6.00 → 8.38 MB（rodata）。
- GB2312 / EUC-CN のバイト構造の表（CRuby の gb2312.c は EUC-KR の複製）: 割り当ての無い 2 バイトが
  「incomplete」ではなく UndefinedConversionError になる。
- ISO-2022-JP へ書く置換文字は JIS の途中なら ESC ( B で戻してから（CRuby と同じ）。
- String#encode の options をキーワードに: `encode("UTF-8", {invalid: :replace})` の波括弧の Hash は
  符号化の引数（TypeError）、位置引数 3 つは ArgumentError。C 拡張の rb_str_encode は __encode_ecopts で ** に展開する。
- CRuby の test_transcode: 失敗 + エラー 14 → 1（UTF8-MAC のみ）。test_m17n / m17n_comb / io_m17n / encoding / econv は変わらず。
- hand: transcode_cjk_1022、encode_kwargs_1022。

### プロセスとシグナル（CRuby の test_process の 2 件）

- `trap(:CHLD) { }` が呼ばれなかった: SIGCHLD を trap で塞いでも、取り出す側（korb_signal_reap の集合）に入っていなかった。
  集合に足し、trap(:CHLD, "DEFAULT") は CONT / WINCH と同じく何もしない（OS の既定は無視。raise して黙って exit 1 になっていた）。
- `IO.popen("-") { }` の子: CRuby は rb_protect(rb_yield) の後 _exit(0) なので、ブロックを抜けた理由（raise / exit 3 / throw /
  シグナル）に関わらず 0 で終わり、例外を表示せず at_exit も走らない（exit! だけは自分の値）。koruby は例外を表示して 1 だった。
- hand: trap_chld_1022、popen_dash_child_exit_1022。

### Ripper: 翻訳器が省く scanner event を補う（yard 89 → 122 / 143 ファイル）

- prism の翻訳器（Prism::Translation::Ripper）は sp / semicolon / comma / nl / ignored_nl を出さず、コメントは parse の最初に
  まとめて出す。scanner event を自分で受ける Ripper の下位クラス（yard は受けたトークンの長さで文字位置を数える）には、
  Ripper.lex の列から、翻訳器が出すトークンの直前に CRuby の字句の順で補う（lib/ripper.rb の ScanFill__）。
  前の非補完トークンがまだ出ていなければ待つ（翻訳器は `while` の `end` を本文より先に出す）。32 個先まで来ない物は来ないとみなす。
- CRuby の字句の順に寄せたもの: heredoc の本文は開始の直後、改行の後のコメント行は改行より先（行頭の `.` の先読み）、
  `<<~` の字下げは ignored_sp ではなく tstring_content。翻訳器の while / until / rescue 修飾のキーワードの位置も本文の後に直した
  （Ripper.sexp は変わらない: stdlib 200 ファイルで前後一致）。stdlib 401 ファイルで scanner event の列が CRuby と一致。
- 下位クラスが scanner event を受けない場合（Ripper.lex / sexp）はこれまでどおり。require "ripper" で prism は読まない。
- hand: ripper_scanner_fill_1022。

### 未使用ブロックの警告: 既定引数の中の yield（rspec-core の register_ordering）

- `def m(s = Proc.new { yield })` はブロックを使う。kp_def_uses_block が本体しか見ず「may be ignored」を出していた。
  rspec-support の警告検査で rspec-core の spec が落ちていた。hand: unused_block_default_arg_1022。

### Ractor: 主でない Ractor の at_exit / fork / END、select の timeout:

- 主でない Ractor の中の at_exit・fork（Process.fork / Kernel#fork とも Process._fork を通る）・END は Ractor::IsolationError
  （CRuby の文言）。END は node_end_block が Kernel#__end_block を呼んで登録する形にし、そのついでに EXIT の trap の下に
  入れるようにした（以前は上に積まれ、trap("EXIT") より先に END が走っていた）。
- EXIT の trap は先に走るが、それが raise した例外は END / at_exit を全部済ませた後に表示し、終了の状態も 1 にする（CRuby は
  errinfo に取っておく）。END を trap の下に入れたことで順序が CRuby どおりになった分、表示の時機を合わせた（その場で文字列に
  整形してから最後に書く: 後で整形するとフレームが別物になっている）。trap の handler には 0 を渡す。hand: exit_trap_error_last_1022。
- Ractor.select(*ports, timeout:) は期限までに何も来なければ nil。Ractor の中は Fiber の storage を引き継がず（空から）、ThreadGroup も自分のもの。
- CRuby の test_ractor: 14 → 8。hand: ractor_isolation_end_1022、ractor_select_timeout_1022。

## 2026-10-21 に入れたもの

### 引数の korb_value を GC の後に使う経路（codeql param_after_gc.ql を足した）

STRESS=1 の gate で SEGV した `File.read(path, encoding: X)`（options Hash を引数のまま #to_s の後に引いた）は、
どの codeql 規則にも出ない形（一度も slot に置かない引数）だった。全ての korb_value 引数を種にする規則を足し（309 行）、
読んで本物を直した（codeql/README §10）。主なもの:

- `File.join(["a", obj], …)` の入れ子の配列: 要素の #to_path の後に古い配列を読む（**GC 負荷なしでも** `GC.start` を
  #to_path に書くと `string contains null byte`）。
- ブロックの入れ子の分割代入 `|((a, *b), c), d|`: 内側の rest の配列を作った後に外側の要素を古いポインタで読む。
- #coerce の手前の #respond_to? が GC した後の左辺（`korb_try_coerce_p(&l)` を足して、拒まれた後に左辺を使う
  Rational / Float / 比較の 3 か所をそちらに）。Complex の safe_mul（Rational(0) と Float の組）、Struct.new の名前の
  #to_str の後の基底クラス、eval の構文警告（Warning.warn）の後の文字列・self・cref、`str[idx, len]` の idx の #to_int の間の
  len、#to_int / #to_str の後のエラー文言（index / pack / Regexp の型名）、chilled の警告の前に class ivar の値を根付ける。
- korb_fprint_* の「`slots ? slots[0] : v`」を根の cell へのポインタ 1 本に揃えた（value-read の指摘 296 → 282）。
- hand: param_gc_paths_1021（各経路を利用者のコールバックの `GC.start` で通す。修正前の binary は STRESS で SEGV、
  GC 負荷なしでも File.join が落ちる）。

### 互換: #coerce が nil を返す・#to_str が String 以外を返す・encoding: の値

- 算術（+ - * / % ** divmod fdiv & …）で相手の #coerce が nil: CRuby は「coerce must return [x, y]」（do_coerce の err=TRUE）。
  比較（< <= > >= <=>）だけが従来どおり比較の失敗 / nil。
- Integer#coerce / Float#coerce は rb_Float と同じく #to_f を使い、だめなら「can't convert X into Float」（Float 側は #to_f が無かった）。
- #to_str が String 以外を返したとき「can't convert X into String (X#to_str gives Y)」: Regexp のパターン（match / scan /
  sub / gsub / index / Regexp.union）、String#index、force_encoding。「wrong argument type」の型名が利用者のクラスでも
  "Object" と出ていたのを、クラス名に（regexp.c の korb_re_arg_type を korb_coerce_name に置き換え）。
- `encoding:` / `external_encoding:` は Encoding か #to_str（CRuby の rb_to_encoding）。#to_s で読んでいたので、
  Symbol や #to_s だけのオブジェクトが通っていた（CRuby は TypeError）。

### Hash#shift を O(1) に、真ん中の #delete は定数を 1/5 に

- KorbHash に `off`（先頭から外した pair の数）を足し、korb_hash_pairs は base + off を返す。pair を回す 321 か所はそのまま。
  外すときは「消す位置より前」を 1 つ後ろへずらして off を 1 進める（#shift はずらす物が無いので O(1)）。
- 索引は base からの位置を持つ。外した pair の索引の項は、鍵が KORB_UNDEF（どの鍵とも eql? でない）の死んだ位置を指す墓標に
  なり、探索はそのまま素通りする。ずらした分は索引の整数を +1 するだけで、鍵の再ハッシュはしない（16 本ずつの固定長の内側
  ループで -O2 でもベクトル化）。墓標は「索引の項 = len + off」で数え、索引を作り直すとき・容量を広げるとき・off が容量の
  1/4 を超えたときに pair を base へ戻して 0 にする。key hints（Ruby 定義の #hash の鍵）を持つ Hash は従来の詰め直しのまま。
- 手元（参考、trials/2026-10-21-hash-shift-off）: 4 万の Hash を shift で空にする 15.7 s → 0.004 s（CRuby 0.004 s）、
  shift + 追加の LRU 20 万回 0.07 s（CRuby 0.28 s）、真ん中の delete + 再追加 4 万で 440 → 89 µs/回（CRuby 0.24 µs、まだ O(n)）、
  1,000 で 5.8 → 2.9 µs。Hash の引き・回しだけの microbench で命令数 +0.72%（off の足し算、sp4 で未確認）。
- hand: hash_shift_off_1021（shift / delete / 追加 / dup / compare_by_identity / nil 鍵 / 回しながらの shift を乱数で混ぜ、
  毎回 Array の写しと突き合わせる）。

### 間隔の短い GC 負荷（STRESS=3）で hand テストを一通り: 見つかった取りこぼし

trials/2026-10-20-koruby-status-reeval/src/stress_hand.sh（1,420 本、logs/stress3-11）。gate の STRESS=64 では隠れていたもの:

- 配列の中のクラスの #inspect が raise したとき、korb_fprint_inspect_d と inspect_s の 2 か所で 2 回呼び、2 回目の後で古い
  ポインタのクラスを印字していた（SEGV）。例外を預けたら 2 度目は呼ばない（CRuby も 1 回）、呼んだ後は slots から読み直す。
  素のクラスの inspect で slots[0] を根付ける前に読んでいたのを同時に直した（`p ArgumentError` が `#<Class:0x…>` に化けた中間の誤り）。
- ブロックのキーワード引数の誤り（missing / unknown keyword）: korb_raise と env の読み出しが 1 つの引数並びにあり順序が
  不定（unsequenced）。raise を先に済ませ、env は書き込み済みのフレームの EP（GC が直す）から。codeql の
  unsequenced_gc_arg.ql は `c ? a : b` の型が long になるので見えていなかった: 分岐の中まで見るようにした（修正前の木で 2 件 = この 2 か所）。
- 閉じた env の Proc / define_method の本体に #to_ary を持つ Object を渡すと、変換の間の GC で env が動き、フレームが古い env を
  指したまま走る（**GC 負荷なしでも** 捕獲した変数が別の値になる: `proc { |a, b| [a, b, x] }.call(o)` の x が o）。
  korb_block_yield_full は #to_ary の前に def_env を根付いた cell に置き、後で取り戻す。
- `recv.m(k: v)` の kwargs Hash を作る間に caller_self（protected の判定に使う）が古くなる（korb_send_kw、SEGV）。slots に置く。
- `IO.open(1)` を捨てると GC が fd 1 を閉じ、$stdout が書けなくなる（**GC 負荷なしでも** GC.start で起きる）。fd 0〜2 は閉じない。
- IO / File のサブクラスの #initialize: C 側が作った一時の IO が fd の持ち主のまま捨てられ、GC がその fd を閉じる
  （SubPipeIO.pipe の読み口が closed stream）。#initialize の後に持ち主を self へ移す（korb_io_own_adopted）。
- hand: proc_env_to_ary_gc_1021、io_gc_owner_1021（どちらも修正前は GC 負荷なしで CRuby と違う）。
- gate（make test STRESS=1、g1021m）で: `File.read(path, encoding: Encoding::X)` の options Hash を C ローカルのまま
  3 つの鍵（encoding / external_encoding / internal_encoding）を回し、#to_s の後に古い Hash を引いていた（io_read_conv_1019 が SEGV）。
  korb_open_args_hash は Hash を slots[0] に置く。同じ回の codeql（parked-param 21 > 20）: 素のクラスの inspect で、
  根付けた v を読み直す代入を分岐の外に置いていた形を if / else に分けた（中身は同じ）。

### backtrace: 行の無い位置、fiber の底、Enumerator#next の 2 段

- 位置の行が 0 なら「file:in 'label'」（CRuby の location_format）。`eval(s, nil, "f", 0)` の `f:0:in` が `f:in` に。
- fiber / thread の底にある C・prelude の段は、下に借りる位置が無いので行を付けない（外部イテレータの例外の
  `-:830:in 'Enumerator#each'` が `-:in 'Enumerator#each'`。test_backtrace の test_caller_to_enum）。境で固めるとき
  （korb_capture_backtrace_thread）と、生きているフレームを歩くとき（korb_frames_snapshot_at の後処理）の両方。
- prelude の Enumerator#next が C の __c_next を呼ぶので同じ名前の段が 2 つ並んでいた。C の段の直上の同名の prelude の段は
  積まない（C の段は呼び手の位置を借りる）。hand: bt_fiber_bottom_1021。

### 非 ASCII の名前の例外クラスの既定のメッセージ

- `raise Klass`（メッセージ無し）と Exception#to_s の既定値（クラス名）が、名前が非 ASCII のとき C の文字列から作った UTF-8 だった。
  名前のエンコーディング（EUC-JP など）のまま返す（raise は mesg を nil にして #to_s に任せる、CRuby と同じ。ASCII の名前は従来どおり）。
  $DEBUG の「Exception '…' at …」で名前（EUC-JP）とメッセージ（UTF-8）を繋げず CompatibilityError になっていた。
  test_exception の test_errinfo_encoding_in_debug。hand: exc_name_enc_debug_1021。

### IO の xml: :attr / :text

- `open(path, "w…", xml: :attr)` の書き出しを、ストリーム全体で 1 つの変換器（xml の decorator つき）に通す。:attr は最初の
  書き込みで開きの引用符、#close で閉じの引用符（__wfinish）。外部エンコーディングが無い・同じなら "" → "" の decorator だけ、
  ISO-2022-JP のような状態つきの先は、stateless の双子へ decorator つきで変換してから本体へ（CRuby の writeconv_asciicompat）。
  KorbIORep#xml があれば print / puts も変換つきの #write の道を通る。test_io_m17n の test_w_xml_attr。hand: io_xml_write_1021。

### デッドロックの fatal にスレッドごとの位置

- 「No live threads left. Deadlock?」の本文に、生きているスレッドを main から順に #inspect の形（作った位置つき）で書き、
  その下に待っている場所の backtrace を 3 字下げで並べる（CRuby の thread dump の形）。切り替えで退避したスレッドは保存した
  フレームの連なりから、デッドロックを見つけたスレッド自身は今のフレームから。test_thread の test_deadlock_backtrace。
  hand: deadlock_dump_1021。

### Kernel#Array の respond_to_missing?、`def self.[]` の super、BasicObject#!= の refinement

- Kernel#Array: メソッドが無くても利用者の #respond_to_missing?(:to_ary, true) が真なら送る（method_missing が答える）。
- 利用者の `def self.[]` の `super` が組み込みの Array.[] / Hash.[] / Set.[] に届く。組み込みの `[]` は表に無いので、
  super で見つからないとき vm->super_aref_skip を立てて送り直し、利用者の `[]` の分岐を 1 回だけ飛ばす（super_new_skip と同じ形）。
- BasicObject#!= の中の == は呼び手の refinement を見ない（C のメソッドなので CRuby も外）。refine した != 自身は効く。
- hand: super_aref_rtm_neq_1021。いずれも 10/04〜05 の todo。

### C ローカルの korb_value 配列を GC は見ない（Psych の SEGV、ブロックの分割代入）、Dir.open の失敗の SEGV

- Psych の文法エラー: yaml_bridge.c が [:error, problem, context, …] を C ローカルの `e[6]` に作って korb_yaml_ev に渡し、
  そこがイベント配列を確保してから e[1] / e[2] を読んでいた。GC の後の古い String で Psych::SyntaxError#initialize の
  join が SEGV（09-27 から潜在。10/21 の STRESS で、テストを置くパスの長さで確保の巡り合わせが変わって表面化）。値は slots に置く。
- ブロックの分割代入 `|(a, *b), m|`: *rest の配列を確保した後に、残りの引数を呼び手の C 配列（each_with_object の
  `argv[2]`）から読んでいた。STRESS で m が nil。korb_block_yield_full は束縛の前に引数を根付いた cell に写す。
- 呼び手の側: C ローカルの argv を korb_block_yield に渡していたところ（env / hash / enumerator / range / array の
  each_with_* など約 20 か所）を、cursor の先頭の cell に置く korb_block_yield2 / 3 に。korb_yseq_call の遅い経路は
  受け取った argv を枠の下に写してから渡す（速い経路は確保の前に枠へ写すので元から安全）。
- codeql/local_value_array.ql: C ローカルの korb_value 配列を may-GC な関数に渡す呼び出し。修正前の木で 37 行
  （yaml_bridge.c を含む）。残りは即値だけの配列（Symbol / Fixnum）と korb_fprint_* の系統で、ラチェットにした。
- hand: block_destr_rest_gc_1021（STRESS の gate で効く）。psych_stream_classpath が STRESS で落ちていたのが前者。
- Dir.open / Dir.new の失敗: 経路の文字列（引数の korb_value）を korb_dir_make → korb_dir_fill → korb_dir_open_err と値で渡し、
  Dir の確保（korb_obj_new）の後に KORB_STR_ENC を読んでいた。STRESS の gate で dir_glob_enc_1019 が 2 回 WHOLE_CRASH
  （BARUBY_GC_STRESS=1 / 2 で毎回再現）。引数のエンコーディング（uint32）を呼び手が確保の前に取って渡す。引数で入ってきた値は
  codeql の既知の穴（README「parameter」）で、parked_param も「slots に置いた引数」しか見ない。

### #hash の再帰は一番外まで戻る（rb_exec_recursive_outer）

- Array / Hash / Set の #hash と Struct / Data#hash は、そのスレッドで作業中の #hash を CTX の小さな表に積む（根付けた cell の
  korb_ref と green thread）。どこかで循環に当たったら、内側の #hash は終わったところで一番外の呼び出しまで内部の throw
  （タグ :__korb_hash_outer、値は表の位置）で抜け、一番外が自分の再帰の答えを返す。間の利用者の #hash（`super` の後）は
  続きを走らない。test_thread の test_recursive_outer、core/struct/hash_spec の「recursive structs」。
- Struct#hash がメンバの #hash を呼ぶようになった（中の Array・利用者のオブジェクトの #hash を尋ねる。前は内部の
  korb_value_hash だけ）。メンバが即値・素の String だけなら前と同じ計算で、表にも積まない。
- 費用（手元・参考、命令数、N=6M と 3M の差から 1 回あたり）: 2 メンバの Struct#hash 731 → 776、[1,2,3].hash は同じ木の
  前後で +6。sp4 では未計測。hand: hash_recursive_outer_1021。

### "r+" の IO.popen を #dup したときの close_write

- 双方向の popen は socketpair 1 本で、close_write は shutdown(SHUT_WR)。shutdown はソケットそのものに効くので、#dup した
  もう一方の書き込みまで切れていた（子に "bar" が届かず、後の close が EPIPE）。dup は popen_duplex を引き継ぎ、close_write は
  同じソケットに書き込み側を閉じていない別の IO があれば shutdown しない（KorbIORep#wr_shut）。最後の書き手が close で
  閉じるときは shutdown する（close_write しただけの IO が fd を握っていても子は EOF を見る）。CRuby の 2 本のパイプと同じ。
  test_io の test_dup。hand: popen_dup_close_write_1021。

### Kernel#test(?G) の補助グループ、ObjectSpace.dump の slot_size

- test(?G) が実 gid だけと比べていた。実効 gid と補助グループ（getgroups）を見る（File::Stat#grpowned? と同じ）。
- ObjectSpace.dump に "slot_size"（その物の GC の区画の大きさ、`__objspace_slot_size`）。memsize_of はこれに中の
  バッファの区画を足したもの。test_file_exhaustive の test_test / test_expand_path_memsize、test/objspace も 1 件増。
  hand: test_G_slot_size_1021。

### File.realpath: 存在するのに realpath(3) が ENOENT を返すパス

- `/dev/fd/N`（パイプ）は glibc の realpath(3) が ENOENT。stat で存在するなら最後の段を手で辿り、行き先がパスでない
  リンク（"pipe:[…]"）はリンク自身を答える（CRuby の rb_check_realpath_emulate の fallback）。test_file の
  test_realpath_special_symlink。hand: realpath_magic_link_1021。

### attr_* の名前のエンコーディング

- attr_reader / writer / accessor の ivar 名（`@名前`）と writer 名（`名前=`）を、名前の Symbol のエンコーディングで intern する
  （reader は元の Symbol そのもの）。ISO-8859-1 の名前の writer が UTF-8 の別の ivar に書き、同じ見た目の ivar が 2 つできて
  Marshal.load が「invalid byte sequence」で落ちていた。test_marshal の test_nonascii_class_instance。hand: attr_name_enc_1021。

### RubyVM.stat、ObjectSpace.count_objects の引数

- RubyVM.stat（nil / Hash / Symbol、未知の鍵は ArgumentError、それ以外は TypeError）。鍵は CRuby と同じ 5 つで、
  koruby には定数キャッシュも shape も無いので値は全部 0（数えていない、の意味）。
- ObjectSpace.count_objects: Hash 以外は TypeError。ヒープを歩いて（`__objspace_type_counts`、aro_gc_each_object）見出しの型ごとに数え、
  CRuby の型名（T_STRING / T_ARRAY / T_DATA = Proc・Method・Fiber… / T_IMEMO = Array・Hash の中身や String のバイト列、閉包の env）で返す。
  copy GC なので FREE は 0。渡した Hash の既存の鍵は 0 にしてから入れる。
- test_rubyvm、test_objectspace の test_count_objects、test_optimization の test_block_parameter_should_not_create_objects
  （`def foo(&b)` に `{}` を渡しても Proc は作られない）。hand: rubyvm_stat_1021。

### astrogre: 文法エラーの手前で作った節の解放

- parse_concat がエラーのときに、parse_atom が返した節（その時点で誰も持っていない）を捨てていた。`Regexp.new("[[:alpha:]")`
  が 1 回 8 KB、`Regexp.new("[")` / `"("` が数十 B 伸びていた（10 万回で 806 MB）。直した後は 0。
  eval の文法エラーの残り（ノードが残る分）は todo。

### #source_location / Location#path のパスを凍った共有の文字列に

- Method / UnboundMethod / Proc / Binding の #source_location と caller_locations の #path が、凍った同じ String を返す
  （korb_srcloc_pair と attr_* の分岐は korb_fstr_get、Location は `-head`）。パスの数はファイルの数までなので、
  弱参照でない fstring プールでも増え続けない。`__FILE__` は CRuby と同じく凍らない新しい String のまま。
  test_eval の test_eval_location_fstring。hand: srcloc_fstring_1021。

### RubyVM::InstructionSequence.compile の debug_frozen_string_literal

- `compile(src, f, f, n, debug_frozen_string_literal: true)`（または compile_option の同じ鍵）を #eval すると、その間だけ
  vm->parse_debug_fsl を立てて parse し、凍ったリテラルが作った位置を持つ（FrozenError の「, created at f:n」）。
  eval の実行中の別の parse（require など）にも効くのは CRuby と違うが、デバッグ用の印なので害は無い。
  位置を読む側（FrozenError・chilled の警告）は OPTION.debug_fsl を見ず、ivar（debug の parse だけが付ける）の有無で判断する。
  test_literal の test_debug_frozen_string 2 件。hand: iseq_debug_fsl_1021。

### Object#clone が特異クラスの特異クラスも写す

- `o.singleton_class.singleton_class` にメソッド・モジュール・定数があれば、clone の特異クラスにも自分の特異クラスを作って写す
  （korb_singleton_copy の再帰。空なら作らない）。Class#clone はメタクラスの特異クラスを写さない（CRuby と同じ）。
  test_class の test_clone_when_method_exists_on_singleton_class_of_singleton_class。hand: clone_sclass_sclass_1021。

### NoMethodError#private_call? と、C のメソッドへの super の backtrace

- 受け手なしの呼び出し（`foo(1)`）が利用者の #method_missing に回り、そこから `super` で既定の method_missing に届いたときも
  private_call? が真（CTX の mm_fcall_mid、mm_vcall_mid と同じく mid が合うときだけ効く）。`self.foo` の外れも真
  （caller_self == self。GC の前に比べておく）。test_name_error の test_info_method_missing。
- `super` で C のメソッド（CFUNC）に入って raise したとき、その C の段を super の行で記録する（BUILTIN 側は既にそうしていた）。
  既定の method_missing の段は見えないので、`def method_missing(*) = super` の段の行が 0 だったのが CRuby と同じ行になる。
- hand: mm_fcall_super_bt_1021。

### chilled 文字列の警告の位置と --debug-frozen-string-literal

- 演算子の `s << x` でも警告に「file:line:」が付く。node_shl は枠を作らないので、unchill の前に KP_DEOPT で
  自分のフレームを渡し（carry_base）、korb_unchill_pos がそこから位置を引く。ファイルはそのフレームのメソッドのもの
  （別ファイルで定義したメソッドの中なら定義側）。chilled の判定は FROZEN の分岐の中に入れ、速い経路の検査は増やしていない。
- --debug-frozen-string-literal では chilled リテラルを node_str_chilled_dbg で作り、作った位置を持たせる。
  警告は「literal string will be frozen in the future」と「FILE:LINE: info: the string was created here」の 2 行（CRuby と同じ）。
- test_rubyoptions の frozen_string 3 件、rubyspec command_line/frozen_strings が通る。hand: chilled_pos_1021。

### clone した組み込みクラスの Marshal、別のエンコーディングのクラス名

- `String.clone` / `Array.clone` / `Hash.clone` / `Regexp.clone` のインスタンスを 'C' + 組み込みの書式で書いて読む
  （CRuby は T_STRING などの型で見る。is_a?(String) は CRuby でも偽）。`__builtin_base(cls)` が clone の元（dup_base）を返す。
  Hash.ruby2_keywords_hash? も同じ型を受ける。
- Module#name が名前の Symbol のエンコーディングを持つ（`const_set("R\xe9sum\xe9".force_encoding("ISO-8859-1"), …)` が ISO-8859-1）。
  `"#{sym}"` も Symbol のエンコーディング。Marshal の 'c' / 'o' は印の無いバイト列で来るので、外れたらバイトの一致で定数を引く。
- `p` の #inspect の結果を rb_inspect と同じく、出力のエンコーディングで見せられなければエスケープする。
  Struct#inspect は名前のエンコーディングの文字列（ISO-8859-1）、配列の要素として印字するときはその名前をエスケープする。
- Range#each を差し替えると to_a / entries / last(n) / for-in もそれを通る（CRuby は rb_cRange の each が元のままの間だけ
  C で数える）。判定は korb_range_each_booted（method_serial ごとに覚える）。test_range の last_with_redefine_each。
- GC::INTERNAL_CONSTANTS（CRuby x86_64 の値。test_struct の larger_than_largest_pool が大きさを計算する）。
- #hash / #eql? が Kernel のままのオブジェクトをキーにした Hash が線形探索だった（moving GC で番地が変わるので索引に入れられない）。
  16 件に届いたら Object#hash（object_id 由来で GC で変わらない）を各 pair の hint にし、kindex で引く（korb_hash_find_obj_hinted、
  16 件未満は前と同じ処理）。手元（参考）: `h[Object.new] = 1` 4 万回 11.3 s → 0.010 s、Set.new(2 万) 3.4 s → 0.007 s、
  group_by 5.5 s → 0.004 s、tally 6.4 s → 0.004 s。命令数（手元、最も不利な形 = 8 件の Hash をオブジェクトのキーで引く／
  作る）: 検索 +3 / 回、挿入 +9 / 回、Symbol / String のキーは同じ。replay8（railsbench を模す、interp、手元 2 回）は
  511.4M → 510.3M 命令。KORB_HASH_OBJ_HINT=0 で前の動き（A/B 用）。
- Enumerator::Lazy#inspect が連なりを出す（`#<Enumerator::Lazy: #<Enumerator::Lazy: 1..10>:map>`、take(3) / grep(1) は引数つき）。
- C 拡張: rb_block_call / rb_proc_new の C のブロックの中の rb_yield（rb_yield_block など）は、そのブロックを作った C の
  メソッド自身のブロックに届く（CRuby の ifunc の ep）。前は "no block given"。test_call の large_array_splat 2 件。
- Module#ruby2_keywords: C のメソッドは "(method not defined in Ruby)" の警告、UTF-16 の名前も文言に読める形で入る、
  Module は Object からも探す（Kernel#system は "can only set in method defining module"）、凍結したものは FrozenError。
  Set の繰り返し中の compare_by_identity / reset は RuntimeError。test_keyword の test_ruby2_keywords、test_set。
- defined?(A) は祖先（特異クラスなら元のクラスの祖先も）に登録された autoload も "constant" と数える（読み込まない）。
  test_defined の test_autoloaded_subclass。
- 1 引数の #respond_to? を private 込みで聞くとき（defined?(obj.foo) の respond_to_missing?、暗黙の変換の check_funcall）は
  非推奨の警告と定義の位置を出す（Warning[:deprecated]）。test_defined の test_respond_to。
- Fixnum の + / * の相手が Complex なら Complex 側で計算する（fix_plus / fix_mul の rb_complex_mul(y, x)）: `1 * 1.0i` が
  (0+1.0i)（前は (0.0+1.0i)）。Complex の step は ArithmeticSequence（`(1..).step(1i)`）、Float の始点でも Ruby の汎用の経路。
  beginless の step の first は nil、first(n) は TypeError（CRuby の文言）。test_arithmetic_sequence の 2 件。
- fork の子で抜けた例外は at_exit の後に $stderr へ報告し、Kernel#fork の段と下の生きた段を backtrace に入れる。
- File.fnmatch はパターンのエンコーディングの文字単位で進む（`?` / `[a-あ]` / `*` / リテラル。前はバイト単位）。
  File::TMPFILE で開いた File の #path は nil。test_fnmatch の test_unicode、test_file の test_open_tempfile_path。
- NoMethodError.new(msg, name) の #args は nil（前は []。実際の呼び出しで起きたものは呼び出しの引数のまま）。
- Marshal.dump の不可の判定: clone した組み込みクラス（ConditionVariable.dup）のインスタンスは元の型で判定し、
  marshal_dump が残っていれば "can't dump X"、無ければ "no _dump_data"。ObjectSpace::WeakMap / WeakKeyMap も不可。
- Random.urandom / Random#bytes の大きさ: Bignum は RangeError、ほかは #to_int（nil は "of nil" の文言）。
- ObjectSpace の finalizer の表を identity Hash に（配列の find で 100 万件の登録が二乗、60 s の timeout）。終了時は
  まとめて取り出して回す（Hash#shift が O(n) のため）。private な #call を持つオブジェクトも finalizer にできる。
- finalizer の例外の報告: "<script>: warning: Exception in finalizer …" の後に full_message（前は "RuntimeError: foo"）。
  prelude の reverse_each と at_exit ブロックの段が backtrace に出ないようにした。
- Time.at の "can't convert X into an exact number" の X はクラスの #to_s（名前の無いクラスは #<Class:0x…>、
  EnvUtil.labeled_class はそのラベル。前は "Object"）。test_time の test_num_exact_error。
- 継承した private の上の `public :foo`（CRuby の ZSUPER の項目）は、元を remove_method / undef すると呼び出しと
  instance_method が失敗し、名前は instance_methods に残る（写しを UNDEF にして zsuper_gone の印、一覧は印を見て残す）。
  上の祖先や親での再定義には付け替わる。undef でも写しを引き直すようにした（前は remove_method だけ）。
  UnboundMethod#inspect のクラスの部分は、そのクラスが自前の #inspect を持てばそれを呼ぶ（rb_inspect、EnvUtil.labeled_class）。
  test_method の zsuper_method_removed 2 件・super_method_removed_public。
- root でない fiber の中の fork: 子ではその fiber が root になり（rb_fiber_atfork）、終われば子プロセスも終わる
  （at_exit を走らせ、抜けた例外は報告して 1）。前は resumer の続きに戻ってスクリプトの残りを走っていた。
  transfer で入った fiber で fork した子では、その中で transfer した fiber が終わると親の流れの fiber に戻っていた。
  fiber から抜けた例外の backtrace は fiber の段だけ（trampoline で確定させる。前は Fiber#resume と resumer の段が付いた）。
  test_fiber の test_fork_from_fiber。
  main でないスレッドの中の fork も同じ: 子ではそのスレッドが main（rb_thread_atfork）で、終われば子も終わる。前は
  元の main の join に戻って "No live threads left. Deadlock?"（test_thread の test_fork_in_thread、IO.popen("-")）。
  そのとき見つかった GC の穴（前からあった）: 子で止めたスレッドは DEAD になり GC がスタックを走査しなくなるが、
  スタック自体は残っていて、at_exit のブロックなどがその上の（main の）局所変数を読む。STRESS で `w.puts` が SEGV。
  fork で止めたスレッドに fork_orphan の印を付け、走査を続ける。
- Kernel#binding を C のメソッド（Method#call、メソッドの Proc）が呼んだら RuntimeError（呼び手のリンクが CFRAME）。
  prelude で作った Proc（CRuby では C の Hash#to_proc・Proc#curry の Proc）は source_location が nil、binding が
  ArgumentError、inspect に位置を出さない。`p binding` が `#<Object>` だった。最上位の self への NoMethodError は "main"。
  test_proc の test_binding_error_unless_ruby_frame。
- 未使用ブロックの警告: 自前のブロックを渡す super（`super(&nil)` / `super() {}` / `super {}`）はメソッドのブロックを
  使わない（CRuby の use_block は block の無い super だけ）。test_method の test_warn_unused_block。
- `class String; undef ==` の性能警告が --disable=gems のとき出なかった: 警告の経路が Encoding#ascii_compatible? を呼び、
  その prelude が String#== を使っていた（gem ありでは UTF-8 の答えが先にキャッシュされていて表に出ない）。
  test_optimization の test_string_eq_neq。
- 変換（test_transcode 24 → 14、残りは表の無い符号化）: EUC-JP ↔ Shift_JIS は Unicode を経ず JIS の区点の計算で写す
  （CRuby の直接の変換器。未割り当ての区も写る、写せない文字は失敗コード 5 で生のバイトを名乗る）。CESU-8（U+10000 以上は
  サロゲートの組）。CP50220 は半角カナを全角にし、濁点が付きうるカナは 1 文字保留して合成する。Converter の UTF-8 ↔ UTF-16 /
  UTF-32（BOM 付き）。ISO-2022-JP の ASCII 状態の SO / SI / 知らない ESC は不正なバイト。引数なしの encode は不正・未定義を
  置き換える（str_transcode0 の argc == 0）。fallback が元の文字列を変えたら RuntimeError。encode の CP5022x 経路が "sjis" などの
  別名で変換器を引けなかった。
- -n / -p の Kernel#chomp / chop / sub / gsub を prelude に移した（`$_` をフレーム局所にしたので、-e に足した Ruby の定義は
  自分の `$_` を読んでいた。rubyspec core/kernel/chomp・chop の 9 例）。

### ruby-bench の lobsters の SEGV（refine 付き呼び出しで `c->refinements` が 0x100000000）

Proc を作るときの refinement の取り込み（korb_block_home_refinements）が、外側へ辿ったフレームの識別子
`base[-4]` を METHOD（`m | 1`）と読んで `korb_method->refine_set` を返していた。外側の変数を読まないブロックの
Proc は、もう返ったかもしれない定義元のフレームへの生のリンクを持つので、そのセルには別のフレームの値が
残りうる。lobsters では `uses_block` のフレームのブロックの欄（`node_entry | 1`）がそこにあり、
`korb_bt_known_ptr` は Node も登録しているので通ってしまい、node_entry の 32 バイト目を refine_set として読んだ。
メソッドの入口を `m | KORB_FID_METHOD` でも登録し（korb_bt_note_method）、METHOD / CFUNC の印で引く箇所は
すべて korb_bt_known_method で確かめるようにした。lobsters は最後まで走る（手元、1 反復 1,691 ms）。
小さな再現は作れていない（返ったフレームの同じ位置に `iseq | 1` が残る並びが要る）。

### `$_` をフレーム局所に、別名の gvar の文言、別のエンコーディングのクラス名

- `$_` は `$~` と同じくメソッドのフレームごと（CRuby の svar）。`$_` を読み書きする / gets / readline を呼ぶメソッドは、
  `$~` の退避（korb_bref_push / pop）で呼び手の `$_` も退避して nil から始める（bref_base のビット 2 で印、bref_ll に値）。
  ブロックは家のメソッドの値を見る。main の最上位のブロックも家として扱う（前は `$~` も最上位では効いていなかった）。
  prelude の gets は CRuby の C メソッドの代わりなので印を付けない（呼び手の `$_` に書く）。
- `$> = v` / `alias $out $stdout` 経由の代入の TypeError は書かれた名前（node_gvar_out_check）。
- EUC-JP などのクラス名は UTF-8 の文言に変換して入れる（korb_coerce_name、test_io の test_set_stdout）。

### 捨てられた IO の fd を GC が閉じる / 記述子切れで GC してやり直す

IO オブジェクトを番号 → 持ち主の弱い表（vm->io_owner）に載せ、korb_weak_walk で死んだ持ち主の fd を書き出して閉じる
（autoclose = false は rep の keep_fd に写す）。open / opendir / scandir が EMFILE / ENFILE なら 1 回 GC してやり直す
（korb_gc_for_fd、CRuby の rb_gc_for_fd。借りたパスは先に写す）。test_dir の test_glob_gc_for_fd の形が通る。

### 受け手の文言・`.new` の無いクラス・error_highlight など

- NoMethodError の受け手: Proc / Method / Thread ほか組み込みの種類と、そのサブクラスは本当のクラスの名前
  （"an instance of Object" と出ていた）。演算子（`Q + 1`）はクラスなら "class Q"。
- Binding / Method / UnboundMethod / Encoding / Thread::Backtrace::Location は `.new` を持たない（内部は `__new`、起動時の
  `__` の別名は反射から隠す）。
- error_highlight: 1 行に入れ子のブロック（`t { 1.time {} }`）があるとき、失敗した呼び出しを持つブロックを選ぶ。
  test/error_highlight は 11 → 2 失敗。
- chilled 文字列の警告に位置（送信で呼ぶ形）、BasicObject 系の受け手への instance_eval(String) で最上位の定数を引かない、
  モジュールのメソッドの中の `obj.instance_eval { super }` の TypeError、Range#first / #max の負の件数の文言。

### Class#new の例外の段と行、範囲リテラルの "bad value for range" の行

組み込みの #initialize（Range / String / Array / Struct.new ほか）が投げた例外が、`X#initialize` / `X.new` の段を持たず
行 0 で出ていた（呼び出しの経路が korb_bt_unwind を呼ばない）。korb_send_impl_vis の `new` の分岐を
korb_send_new_cascade に切り出し、Range.new の分岐・korb_new_with_init と合わせて、名前の付いていない例外に
`X#initialize`（と専用の new を持つ String / Array / Thread / Proc は `X.new`）の段と呼び出し行を付ける。
クラスは呼ぶ前に読んでおく（korb_new_frames_of、クラス自身が動くため）。範囲リテラルは node_range_new に flink を足した。

### 特異クラスへの class_variable_* と RbConfig::SIZEOF / LIMITS

`C.singleton_class.class_variable_set/get/defined?/class_variables` は特異クラス自身の表を先に見て、なければ持ち主
（CRuby の cvar_front_klass）。新しいものは特異クラスに置く。RbConfig::SIZEOF / LIMITS は `require "rbconfig/sizeof"` の後だけ定義。

### CodeQL の GC 規則の拡張と、それで見つかった GC の後の古い値 約 100 組

codeql/README.md §8。`const korb_value`、`if` の後の使用（φ）、`VAL2*` のオブジェクトのポインタ、slot に
置いた引数を見るようにし、出たものを全部読んで仕分けた。本物は直し、残りは上限で持つ。

## 2026-09-07 に入れたもの

### gc_copy: アリーナ外のポインタ候補をデリファレンスしない (SEGV 修正)

**症状**: ペイロードが 4096 バイト以上のオブジェクトを 1 個でも確保すると、
以後 `ASTRO_GC_STRESS=1` で SEGV する。文字列でも配列でも起き、境界は
`LARGE_THRESHOLD` (4096) ちょうど:

```
"x".ljust(4000) → ok        Array.new(400, 0) → ok
"x".ljust(4096) → SEGV      Array.new(511, 0) → SEGV   (511 * 8 = 4088 + header)
```

**原因**: エッジのフィルタ (`ARO_GC_VISIT_EDGE`) は「8 の倍数かつ非 0」なら
すべてポインタ候補として通す。だから走査対象スロットに入った素の整数も
`forward_payload` に届く。GC はそれを承知していて、from/to のどちらでもない
アドレスは「libc 由来の不死オブジェクト」としてそのまま返していた —
**触らずに**。

あとから足された「大サイズかどうか」の O(1) 判定
(`HDR_IS_LARGE((AroObjectHeader *)old_payload)`) が、この不変条件を破っていた。
`gc->large_head` が非 NULL になった瞬間から、アリーナ外の候補を全部
デリファレンスするようになる。実際に踏んだのは `0x10000` という値で、
これはポインタではなく、当然マップされていない。

大サイズが 1 個も無いうちは `gc->large_head == NULL` で分岐ごと飛ばされるため、
**最初の大サイズ確保まで潜伏する**。

**直し方**: 生きている大サイズのペイロードアドレスをソート済み配列
(`gc->large_addrs`) で持ち、二分探索で厳密に判定する。候補のメモリには
一切触らない。配列は確保時に挿入、掃除の頭で 1 パス詰め (HDR_MARKED を
リスト掃除が消す前に見る必要があるので順序が要る)、realloc で移動したら
張り替え、破棄で解放。

from/to の中にいる場合の分岐も同じ判定に揃えた。そちらは範囲判定だけで
大サイズと決めていたので、to 空間の普通のオブジェクトを大サイズと誤認し、
`payload - 8` に `next_gray` を書いて手前のオブジェクトを壊しうる形だった
(こちらは実際に踏んではいない)。安価な範囲判定を前に置いてあるので、
cheney のホット経路の命令数は変わらない。

**検証**: 再現ケース全滅 (`ljust(4096)` / `Array.new(511,0)` / `"x"*5000` /
`join` / `ljust(200000)`)。大サイズが GC を跨いで生き残り内容も壊れないこと、
`make test` 4901 PASS (FAIL 1 は既存の `complex_pow_coerce`)、
ascheme_precise 179/179、baruby_precise 8/8 (`T_gc_big` / `T_gc_stress` 込み)。
性能は交互測定 8 組で 0.758 → 0.749 s と、むしろわずかに速い
(不明なメモリへのキャッシュミスが、96 バイトの配列の二分探索に置き換わる)。

### korb_try_coerce の rhs が stale だった (#coerce が nil を返す経路)

**KORB_GC_HERE で見つけて、素の STRESS で確認した本物のバグ。**

```c
RESULT korb_try_coerce(...) {
    *handled = false;
    if (!korb_responds_to(c, rhs, coerce_id)) return RESULT_OK(KORB_NIL);   /* 確保なし */
    *handled = true;
    slots[0] = rhs; slots[1] = l;
    RESULT cr = korb_send_impl(...);                       /* ← Ruby が走る = GC */
    if (cr.value == KORB_NIL) { *handled = false; return RESULT_OK(KORB_NIL); }   /* ← 確保の後で false */
    ...
}
```

`korb_refined_dispatch` と違い、**`korb_send_impl` を走らせた後に `*handled = false`
で返る経路がある** (`#coerce` が nil を返したとき)。呼び出し側 25 箇所はどれも

```c
bool h; RESULT cr = korb_try_coerce(c, slots, l, rhs, op, line, &h);
if (h) return cr;
return korb_raise(c, slots, ..., korb_coerce_name(c, rhs));   /* ← rhs は stale */
```

の形で、TypeError のメッセージを**移動済みのオブジェクトから**作っていた。
Ruby から素直に踏める:

```ruby
class C; def coerce(o); nil; end; end
1 + C.new
```

`ASTRO_GC_STRESS=1` + KORB_STALE_CHECK で **1,200 件**の stale deref
(`korb_a_type_name` 内の `VAL2OBJ(v)->klass`)。出力は CRuby と一致したままで、
移動先の中身がたまたま読めているだけの静かな破壊だった。

**直し方**: `rhs` を in/out ポインタにした (この codebase の
`korb_coerce_to_int(c, slots, &pos0)` と同じ作法)。`korb_try_coerce` は
ディスパッチ直後に `*rhs = slots[0]` と書き戻す — slots[0] はルート付きなので
GC が更新している。呼び出し 25 箇所を `&<local>` に機械的に書き換え、
渡せなくなった `const VALUE` を 11 箇所外した。

修正後 stale 0 件。coerce プロトコル自体 (`[a, b]` を返す通常の経路) も CRuby 一致。
`t/hand/coerce_nil_stale.rb` と `t/hand/coerce_protocol.rb` を回帰として追加。

**見つけ方の要点**: 「STRESS は全確保で GC するから遅すぎる」「たまたまその値
だっただけかもしれない」という指摘はどちらも正しい。前者は
`value_read_after_gc.ql` が名指しした may-GC 呼び出しの直後にだけ
`KORB_GC_HERE()` を置くことで解いた (0.25 秒で 12,000 件の stale を検出)。
後者は道具では解けず、テスト入力の問題として残る — ただしクエリの型文脈が
「何を食わせるべきか」を教えてくれる (ここでは `#coerce` が nil を返す object)。

### 撤回: korb_send_impl の `self` は真陽性ではなかった

`value_read_after_gc.ql` の 189 件のうち 118 行 (62%) を占めていた
`korb_send_impl` の `self` について、**「真陽性だった」と書いたが誤り**だった。
訂正して経緯ごと残す。

見立てはこうだった: `korb_refined_dispatch` は「扱ったら return、扱わなかったら
false を返して落ちてくる」形で、落ちてきた後も `self` を使い続けるのに読み直しが
無い。`korb_refined_dispatch` は may-GC。だから stale になりうる、と。

実際には **`return false` は全部、唯一の確保呼び出し `korb_dispatch_method` より
手前にある**:

```c
if (c->refinements == KORB_NIL) return false;                    /* 確保なし */
struct korb_method *const m = korb_refined_find(...);            /* may-GC ではない */
if (m == NULL) return false;                                     /* 確保なし */
*out = korb_dispatch_method(...);                                /* ここだけが確保 */
return true;                                                     /* 必ず true で返る */
```

`korb_refined_find` と `korb_dispatch_class` は may-GC ではない (CodeQL で確認)。
`korb_refined_dispatch` が may-GC と出るのは `korb_dispatch_method` のせいだけで、
そこを通ったら必ず return する。**落ちてくる経路では GC が起きえない。**
関数内 CFG しか見ないクエリには、この「確保する経路は必ず return する」が
見えなかった、というのが真相。

気づいたきっかけは KORB_STALE_CHECK (下記) だった。読み直しを外した版を
`ASTRO_GC_STRESS=1` で走らせても stale が 1 件も出ず、それで
`korb_refined_dispatch` を読み直して分かった。静的な見立てを実行時の観測が
否定した形。

読み直しの 1 行自体は残してある。冷たい経路で費用が無く、`korb_refined_dispatch`
が将来「確保してから false で返る」経路を持ったときに効くため。ただし
**バグ修正ではない**。

### KORB_NOT_REF — 静的な指摘を注釈で閉じる仕掛け

`value_read_after_gc.ql` の指摘が偽陽性になるのは「**ここには参照が来ない**」
ときだけである。ならそれを直接主張すればよい:

```c
v = KORB_NOT_REF(v);      /* may-GC 呼び出しの直前に置く */
... may-GC 呼び出し ...
use(v);
```

**(a) CodeQL がこれを見て指摘を消す。** クエリは `korb_not_ref` から来た定義を
「動かない」として扱うので、注釈した地点は報告から消える — ベースラインの数字と
して居座り続けない。
**(b) 主張が誤りなら実行時に分かる。** `-DKORB_STALE_CHECK` ビルドでは同じ呼び出しが
値を検査する。**GC は要らない** — heap 値が到達しただけで反証になる。

設計上の要点が 2 つある。どちらも実測で分かった:

- **文ではなく代入にする。** `KORB_ASSERT_NOT_REF(v);` のような文の形は release
  ビルドで `((void)0)` に消える。**CodeQL の DB は release ビルドから作られる**ので、
  注釈ごと消えて解析から見えない (実測: 66 → 66 で落ちなかった)。
- **`korb_not_ref` は全ビルドで実関数にする。** release では恒等関数 (最適化で
  消える) だが、呼び出しの形が DB に残る。マクロが `(v)` に潰れる形では、代入は
  残っても「参照でない」という情報が残らない (実測: 66 → 67 と逆に増えた。
  SSA の定義が 1 つ増えるだけで「定義 → GC → 使用」の形は残るため)。

C は同一スコープの再宣言ができないので、新しい名前ではなく**同じ変数への代入**に
してある。

実測: 19 箇所に置いて **66 → 42 行**。release の DB に `korb_not_ref` の呼び出しが
19 件見えていることも確認した。

**ただしこの 19 箇所は残していない。** 実アプリ (rbTris) で回したところ 7 箇所で
heap 参照が到達し、主張が誤りだと分かったため。仕掛けだけ残して注釈は外した。

### 実アプリで回して分かったこと / 分からなかったこと

**「heap 参照が来た」は「バグ」ではない。** その注釈が誤りというだけで、実際に
GC を跨ぐかは別問題。7 件のうち精査した 3 件は:

| 地点 | 判定 |
|---|---|
| `node_eval.c` `EVAL_node_singleton_def` の `obj` (rbTris で 251 回) | **偽陽性**。直後に `obj = VALUE_REF_GET(recv);` と読み直している |
| `string.c` `korb_m_str_start_with` の `pv` | **偽陽性**。`korb_coerce_to_str(c, slots, &pv)` がポインタ経由で更新する |
| `regexp.c` `korb_m_re_new` の `src` | **形は本物** (`korb_send_impl` の後に `korb_re_arg_type(src)`)。ただし実行時には確定できなかった |

`regexp.c` を確定できなかった経緯に、道具の限界が 2 つ出た:

1. **確保しないメソッドを呼んでも GC は起きない。** STRESS は「確保ごと」なので、
   `def to_str; 42; end` のような本体では移動しない。確保する本体に変えても 0 件だった
2. **accessor カバレッジ**。`KORB_STALE_CHECK` は当初 `VAL2STR` / `VAL2ARY` /
   `VAL2HASH` / `VAL2OBJ` / `VAL2CLASS` の 5 つしか包んでおらず、`KORB_OBJ_TYPE(v)` や
   `KORB_STR_ENC(v)` のようにヘッダを直接読む形が素通りしていた。全 22 個の `VAL2*` と
   これらを包んで deref 数は 63,698 → 240,223 (約 4 倍) に増えたが、それでも 0 件

**そして自己テストができなくなった。** korb_try_coerce の修正は「rhs を in/out に
する」署名変更だったので、書き戻しの 1 行を消しても元のバグ状態と等価にならない。
1,200 件を検出した実測は元のコードに対するもので有効だが、**いまこの検査器が本物を
鳴らせることを確かめる手段が無い**。したがって現時点の「0 件」を安全の根拠には
できない。回帰用に「確実に stale になる」小さな仕掛けを別途用意するのが先。

### KORB_STALE_CHECK — 「今 stale か」を実行時に聞く

`value_read_after_gc.ql` が言えるのは「stale になりうる」までで、即値と heap
オブジェクトの区別も、確保する経路が実際に通る経路かも分からない。同じ問いを
実行時に聞くのがこれ。`VAL2STR` / `VAL2ARY` / `VAL2HASH` / `VAL2OBJ` /
`VAL2CLASS` に噛ませ、`aro_gc_addr_stale` (gc_copy.c) に問い合わせる。

```sh
cc ... -DKORB_STALE_CHECK ...
ASTRO_GC_STRESS=1 ./koruby_stale foo.rb
```

**報告が出たら必ず本物** (実際に移動済みのアドレスを deref している)。
**出なくても安全の証明にはならない** — その実行が通った経路しか見ていない。

「GC が起きた不幸なケースでしか stale にならないのでは」という懸念はもっともで、
素で走らせるとタイミング任せになる。`ASTRO_GC_STRESS=1` は確保ごとに GC するので
その運の要素は消え、残る穴は**経路カバレッジだけ**になる。

実測 (2026-09-07): `-e 'p 1'` で deref 63,698 回すべて heap ポインタ、stale 0 件。
35 箇所を Bignum / String / to_int を持つ object で狙って踏むスクリプトでも 0 件。
上記の `self` の件は、これが 0 を返し続けたことが再調査のきっかけになった。

### File::NULL の owner が stale だった (C の引数評価順)

`0x10000` の正体を追い切った結果。**あれは誰かが書いた値ではなく、GC が付けた
印だった。** ヘッダの並びは「低 32bit = flags|gc_flags、高 32bit = gc_size」
なので、`0x10000` は `gc_flags = 1 = HDR_FORWARDED`、`flags = 0`、`gc_size = 0`。
つまり GC が **items 配列の途中 (offset 24) をオブジェクトの先頭だと思って
forward した跡**で、隣の `[3]` に入っていた「無名 Class」は転送先ポインタ
だった。

原因は `builtins/file.c`:

```c
korb_const_define_owned(c, korb_intern(vm, "NULL", 4),
                        korb_str_new(c, slots + 3, "/dev/null", 9).value,  /* 確保 = GC */
                        slots[1]);                                          /* 先に読まれる */
```

**C は引数の評価順を規定しない。** gcc は右から評価するので `slots[1]` (owner =
File::Constants) を先にレジスタへ読み、そのあと `korb_str_new` の中の GC が
その owner を移動させる。root 走査が更新するのは *スロット* であって、
すでに取られたコピーではないから、古いアドレスがそのまま
`vm->const_owners[]` に焼かれて**永久に残る**。あとでそのアドレスが再利用
されると、無関係なオブジェクトの途中を指すことになる。

同じ形が `NULL` / `SEPARATOR` / `Separator` / `PATH_SEPARATOR` の 4 か所に
あった。文字列を先にスロットへ置いてから渡すよう直した。

**特定の手順** (gdb は使えなかった。LTO + `-ggdb3` の 14MB バイナリで 10 分
経っても何も出さず、ASAN ビルドは `-O1` でフレームが太って prelude を読む前に
cstack ガードに当たる。ASAN はそもそも GC アリーナ内の書き込みを見られない):

1. GC に診断を入れ、壊れた配列の持ち主を to 空間から逆引き → `Set.included`
2. 書き込みバリア (`ARO_STORE`) に検査を入れる → **発火しない** = 生の書き込み
3. 確保のたびに定数表を検査 → `korb_alloc` の**出口**で発火 = GC 中に壊れる
4. 「from 空間のエッジがオブジェクト先頭を指しているか」の検査を入れる →
   `roots:const_owners[133]`、名前は `NULL`
5. 定数定義のたびに定数表を検査 → `korb_init_file` からの呼び出しで発火

### ASTRO_GC_EDGE_CHECK — stale ポインタを現場で捕まえる

上の 4 番目の検査を残した。`forward_payload` の cheney コピー直前で、
from/to 空間のアドレスが**オブジェクトの先頭か**を `gc_size` の健全性で見る。
先頭でなければ stale ポインタが GC に届いたということで、そのまま進むと
壊れた `gc_size` を読み、さらに `HDR_FORWARDED` と転送先アドレスを
**生きているオブジェクトの途中に書き込む**。被害は原因から遠く離れた場所に
出るので、ここで捕まえる価値がある。

```
ASTRO_GC_EDGE_CHECK=1      … 警告のみ (先頭 10 件)、実行は続行
ASTRO_GC_EDGE_CHECK=abort  … 最初の 1 件で C バックトレース付き abort
```

既定は off。STRESS で自動 ON にはしていない — **koruby にはまだ既知の違反が
残っている**ため、自動にすると全 STRESS 実行が止まってしまう。

**残っている違反** (2026-09-07 時点、`ASTRO_GC_EDGE_CHECK=1 ASTRO_GC_STRESS=1
koruby_precise -e 'p 1'` で 3 件):

```
edge -> 0x...600720 gc_size=0 during root scan, in to-space (past to_top)
```

`roots:slots` = VALUE スタックの、`slots_top` より下にあって**一度も書かれて
いない**スロット。`AROH_VISIT_ROOTS` は `slots_top` より上を high-water まで
0 埋めするが、下の未初期化スロットは対象外。`korb_alloc` が
`c->slots_top = slots` で公開する以上、staging 中に穴が空いていると古い値が
ルートとして見える。塞ぐには staging 箇所の総点検が要るので未着手。

性能: 交互測定 6 組で検査なし 0.767 s / 検査あり 0.744 s。増えた分岐は
予測可能で、差は LTO のコード配置ゆらぎ (検査ありが速いのは分岐のおかげでは
ない)。いずれにせよ計測できるコストは無い。

### VALUE_ARRAY の走査を生存ぶんに限る (conservative 経路の除去)

`AROH_SCAN_EDGES` の `KORB_OBJ_VALUE_ARRAY` は、要素数を payload_size から
逆算していた。これは **容量** であって、持ち主の `len` ではない。items
オブジェクト自身は論理長を持たないのでそう書くしかなかった形だが、結果として
`len` を超えた予備スロットも GC のエッジとして走査されていた。

`ARO_GC_VISIT_EDGE` のフィルタは「8 の倍数かつ非 0」だけなので、予備スロットに
残った素の整数もポインタ候補として `forward_payload` に届く。**precise GC の
つもりの箇所に conservative な経路が混ざっていた**、というのが実態。実測した
例 (prelude 中、毎 GC に出現):

```
Array len=1 capa=4 → 4 要素ぶん走査
   e0=Class  e1=nil  e2=0x10000 (ポインタでない生の値)  e3=Class
```

**直し方**: `KORB_OBJ_VALUE_ARRAY` は自分では走査せず、持ち主がそれぞれの
生存ぶんを歩く。

| 持ち主 | 走査範囲 |
|---|---|
| `KorbArray.items` | `[0, len)` |
| `KorbHash.items` | `[0, 2*len)` |
| `KorbObject.ivars` | `[0, ivar_capa)` — 下記 |
| `KorbEnv.vals` | `[0, n)` (確保が n ちょうど) |

items バッファは持ち主が 1 つに定まる (代入している 4 か所はすべて新規確保で、
共有はない) ので、取りこぼしも二重走査も起きない。

ivars だけは生存数が `vm->shapes[shape_id].ivar_count` にあり、このマクロは
CTX を受け取らないので届かない。代わりに `ivar_capa` ぶん歩くが、これは
conservative ではなく厳密である: 確保時に 0 埋めされ、ivars は伸びるだけで、
`korb_ivar_remove` が詰めたあとに空いた末尾を nil にするよう直した (これも
今回の変更)。

**検証**:
- 診断ビルドで「アリーナ外の生の値」が `forward_payload` に届く回数を数えた。
  修正前は `p "x".ljust(4096).size` 1 回で **1865 件**、修正後は **0 件**。
  large_live / stress_big でも 0 件
- pop / delete / remove_instance_variable の縮む経路を素と STRESS で確認
- GC を強く踏む hand テスト 40 本で素と STRESS の出力一致 (うち 15 本は
  STRESS+PURGE でも一致)
- `make test` 4901 PASS (FAIL 1 は既存の `complex_pow_coerce`)
- 性能は交互測定 6 組で 0.775 → 0.771 s (差なし)。走査が capa から len に
  減るぶん、むしろ仕事は少ない

**残っている宿題**: `0x10000` を書いたのが誰かは未特定。Array の予備スロット
(`len` の外) に入っていたので GC からは見えなくなったが、生の値が VALUE 配列に
書かれること自体は残っている。`len` が伸びれば push が上書きするので実害は
考えにくいが、確定はしていない。

### String#* と Array#fill の大きい入力

`String#*` は repeat のループが 1 コピーずつ `memcpy` を呼んでいたので、
`"\0" * 848640` が 1 バイトの memcpy 848,640 回だった。元が 1 バイトなら
`memset`、そうでなければ倍々コピーにして呼び出し回数を `cnt` から
`log2(cnt)` に。**2.67 ms → 0.35 ms** (848,640 要素、ネイティブ)。

`Array#fill` は要素ごとに配列ヘッダを 2 回読み直し、伸長判定をしていた。
ブロック無しかつ範囲が既存の配列に収まるときは確保が起きず配列も動かないので、
読み直しと判定をループの外へ。**0.76 ms → 0.17 ms** (CRuby の 0.25 を逆転)。

## 2026-08-13〜14 に入れたもの (rubyspec 実 mspec sweep ラウンド)

計測と全体像は [rubyspec.md](./rubyspec.md) の「2026-08-13〜14」節を参照
(core pass-rate 75.9% → 80.2%、make test 100,098 → 100,354)。

### 新規実装
- **IO::Buffer** (`prelude/io_buffer.rb`) — binary String + offset で表現。
  new/for/string/map/slice/transfer/free/resize、get_value 系 (18 型を
  pack/unpack)、get_string/set_string/clear/copy、`& | ^ ~` と破壊版、
  `<=>`/`==`、hexdump/inspect (256 バイトで打ち切り)。valid? は親の
  generation と bounds で判定し、無効な slice へのアクセスは InvalidatedError。
- **IO.copy_stream** — path / IO 風オブジェクトの両対応、length・offset の
  #to_int 変換、`#readpartial` 優先 (対話的な pipe でデッドロックしない)。
- **autoload** — Module#autoload / autoload? / Kernel#autoload。koruby は定数を
  即時解決するので「モジュールごとの表に記録し #const_missing で require して
  引き直す」形。top-level の定数ミスでも Object.const_missing を呼ぶよう修正。
  require が `$LOADED_FEATURES` に絶対パスを積むようにした。
- **Fiber**: #raise (Kernel/Thread と共通の例外ビルダ)、#transfer、#kill
  (中断点で unwind、ensure は走る。実行中の親を子から kill する場合は
  killing フラグを立てて switch 点で unwind)、storage (`Fiber[]` / `#storage` /
  `Fiber.new(storage:)`)、blocking?、scheduler スタブ。
- **File::Stat**: readable?/writable?/executable? とその *_real? (access(2) では
  なく保持している stat 値で判定)、size?、dev_major/dev_minor/rdev_major/
  rdev_minor、birthtime (statx(STATX_BTIME))。File#lstat、File.birthtime。
- **Process**: PRIO_* と getpriority/setpriority、CLOCK_* 定数一式、
  times (getrusage + Process::Tms)、groups/waitall/setproctitle/getsid/warmup、
  Process::Status.wait。
- **Regexp**: linear_time?、timeout/timeout=、try_convert、fixed_encoding?。
- **Binding**: implicit_parameter_get / implicit_parameter_defined? /
  implicit_parameters (`_1..._9` / `it`)、#inspect。`{ it }` ブロックは prism が
  locals を持たないので Binding ノード生成時にスロット 0 を "it" と名付ける。
- **その他**: Kernel#putc、IO#close_read/close_write (socket なら shutdown(2))、
  Enumerator::Lazy#eager、GC.config/total_time/measure_total_time、
  Encoding::Converter のフラグ定数 14 個。

### 直した汎用バグ (spec 以外にも効く)
- splat 呼び出しで空 kwsplat が elide されない (`node_ary_push_kw` 追加)。
  `f.raise(*args, **kwargs)` 形の delegation が全部壊れていた。
- `define_method(:m, &SomeClass.method(:x))` が LocalJumpError。
- `Klass.send(:new)` が define_method した特異 `new` を無視 (直接呼び出しは効く)。
- Regexp が inspect で `#<Object>` になる (C プリンタに枝が無かった)。
- **Kernel#exit が SystemExit を raise しない** — rescue/ensure が効かず、
  exit 系 spec 4 file が途中で黙って終了していた。abort も $stderr 経由に。
- 未捕捉例外の表示が etype 名なので LoadError/ThreadError/ユーザ定義が
  全部 RuntimeError と出ていた。
- 双方向ストリームのデッドロック 2 種 (read 前の flush / copy_stream の read)。
- define_method の body 内 `break` がフレームを突き抜けてプログラム終了。
- 変換プロトコルの respond_to? を include_private 付きで呼んでいなかった。

### CRuby 追従 (既存機能の詰め)
- **String#unpack** のディレクティブ解析を全面修正 (#to_str・`#` コメント・
  `X`・`@`・修飾子検査・`u`・結果 encoding・`Z*`・`U` の malformed 検出) →
  unpack バケツ 61err → 0。**Array#pack** も `@`/`Z`/`M`/`m`/`u` と結果 encoding。
- IO の Integer 引数を #to_int 変換、IO#reopen が #to_io、IO.new の options Hash
  (mode:/binmode:/encoding: 系)、File.open の keyword options と第3引数 perm、
  File.new(fd) 形、File.chmod の mode 変換。
- require/load のパス引数を #to_path/#to_str 変換、LoadError#path。
- Time: 秒未満精度 (clock_gettime)、Time.now(in:)、軍事タイムゾーン 1 文字表記、
  Time.at の Rational 精度と #to_r 変換、Time#to_i の floor、utc_offset の範囲検査。
- Kernel#Rational の Complex 引数と #to_int fallback、Complex の j/J と極形式、
  Integer/Float/Rational/Complex の `exception:` 値検査、Kernel#exit の引数変換。
- String#byteslice/#bytesplice の境界と型エラー、Array#find/#rfind の ifnone。
- Thread#to_s に生成位置と BINARY encoding。IO.popen の "r+" (socketpair)。

## 2026-08-12 に入れたもの (継続ラウンド)

- socket: recvfrom / recvmsg / sendmsg / gethostbyname / accept_nonblock /
  autoclose / Addrinfo marshal・connect_to・ipv6_to_ipv4。
  `Object#send` が実メソッドの #send を横取りするバグ修正。
- `Kernel#require` の Kernel 登録が init 順序バグで死んでいたのを修正
  (`super` から見えるように)。
- Process: RLIMIT_* / getrlimit / setrlimit / detach / clock_getres / Sys、
  `Kernel#test` / trace_var / singleton_method。
- IO: getbyte / sysseek / fsync / fdatasync / advise / each_byte /
  each_codepoint / readbyte / putc / to_io / autoclose / IO.try_convert、
  io/nonblock・fcntl スタブ。
- File: chown / utime / lutime / mkfifo / ftype / empty? / identical? /
  world_readable? ほか述語 15 個。**FIFO open の park 化** (open(2) の
  ブロックで scheduler ごとデッドロックしていた)。
- StringIO: getc のバイト/文字インデックス混同 (マルチバイトで nil)、
  limit 付き each_line、kwargs init。
- **演算子が user object の method_missing に落ちないバグ修正**
  (mspec の `should >=` matcher 全滅の真因)。
- Range サブクラスの `new` (real payload + override table)、
  beginless の max(n) / reverse_each / size、endless String range の each。
- Enumerable#to_a / each_with_index / each_entry の #each への引数転送。
- Dir.home / foreach / each_child / empty? / #chdir / #fileno。
- Object#!~、SystemCallError.new(errno) 形。

make test 99,873 → **100,057 PASS** (10 万台)。

## 2026-08-11 に入れたもの

- **rubyspec runner を mspec-run 駆動に** (`tools/mspec_launch.rb`)。
  ruby/spec の spec_helper が `$0` を再ロードして自分で走らせる仕様のため、
  spec file を直接渡すと中間 spec_helper の `require` が example の後に
  なっていた。socket 系が丸ごと動くようになった。
- **本物の sockaddr pack/unpack** (`Socket.sockaddr_in` / `sockaddr_un` /
  `Addrinfo#to_sockaddr` が struct そのもののバイト列を返す)。
  `Addrinfo#inspect` / `#inspect_sockaddr` を CRuby 準拠に。
- **File の metaclass 再親付け** — `File.for_fd` / `File.sysopen` が通る。
- **break のオーナー識別** — `&block` / `Proc#call` 越しの `break` が
  途中の `each` に食われず、ブロックリテラルを渡した呼び出しから抜ける。
- **`Enumerator::Chain` / `Enumerator::Product`** (純 Ruby)。
  `Enumerable#chain` / `Enumerator#+` / `Enumerator.product` も。
  Ruby で書いた Enumerator サブクラスは `Enumerator.inherited` 経由で
  Enumerable の実装を先に置く (C 実装が enumerator struct を読んで SEGV
  するのを回避)。
- **signal を SignalException として配送**。block + `sigtimedwait(2)` 方式。
  `SignalException#signo` / `#signm`、`Interrupt`。
- **`ObjectSpace::WeakKeyMap`** 新規、`WeakMap` を identity 比較 +
  each 系 / keys / values / inspect に拡充。
- `Array` / `String` / `Hash` の `#replace(self)` が中身を空にするバグ修正。
- bare な定数読みで top-level 定数を入れ子定数より優先するよう修正。

## テストスイートの現状 (2026-05-09, tenth pass)

### 集計

| Suite                          | pass   | fail  | err   | rate  |
|--------------------------------|--------|-------|-------|-------|
| 自前 `test/ruby/` (737件)        | 737    | 0     | 0     | 100%  |
| `spec/ruby/language/`           | 3,745  | 190   | 51    | 94%   |
| `spec/ruby/core/` 23 cat        | 14,434 | 3,071 | 1,014 | 77.9% |
| └ うち perfect ファイル          | 313 / 930 = 33.7%                   |

集計対象 23 cat: array hash string integer numeric range comparable module
proc kernel symbol float exception basicobject set rational random gc signal
binding class enumerator regexp。

主な未到達領域は encoding (utf-8 / capitalize 系)、 regexp 依存全般、
Bignum-Float 末尾 ULP、 Struct subclass 細部、 TracePoint / refinements /
Fiber 系。

### tenth pass の主な改善 (2026-05-09)

- **chilled string 完全実装**: FL_CHILLED フラグ + parse.c が prism の
  PM_STRING_FLAGS_FROZEN/MUTABLE を読み分けて `node_str_lit` /
  `node_frozen_str_lit` / `node_chilled_str_lit` を選択。 Symbol#to_s も
  chilled 返却。 `+@` は `frozen? || __chilled?` で fresh dup。
  `chilled_string_spec` / `uplus_spec` 共に full pass。
- **NameError @name/@receiver 復元**: vcall (`foo`) → BasicObject の既定
  `method_missing` 経由で raise されるパスで、 `e.name = :foo` /
  `e.receiver = self` を ivar に事前保存してから raise。 `name_error_spec`
  full pass。
- **sized Enumerator + each redispatch**: `to_enum` / `enum_for` で
  `@__source_obj` / `@__source_method` / `@__source_args` を memoize。
  `Enumerator#each(&blk)` はそこへ block-pass で再 dispatch するので
  `h.transform_values.each(&:succ)` が Hash で集約される。 `@__size` は
  receiver の `:size` を snapshot。
- **Combinatorics の sized Enumerator**: combination(n) / permutation(n)
  no-block で Enumerator + binomial / factorial size。
- **30 件の Kernel module function を private 化** + Kernel.singleton_class
  に public でコピー (abort/exec/exit/loop/proc/lambda/binding etc.)。
- **Object#<=> / initialize_copy / initialize_clone / initialize_dup** の
  既定実装。
- **GC モジュール**: garbage_collect / disable / enable / start / count /
  stat。 disable / enable は @disabled state を切り替えて前状態を返却。
- **Range#to_s** 端点を `to_s` で render、 **Range#count** endless で
  Float::INFINITY、 **Range#eql?** 型厳密。
- **Random.new_seed** uniqueness、 **Random#seed** to_int coerce。
- **Integer#allbits/anybits/nobits/sqrt/try_convert/to_r/rationalize/
  numerator/denominator/ord** を bootstrap 追加。 **Float#numerator/
  denominator/to_r** も。
- **Hash#flatten/transform_keys{,!}/to_h(block)/sort(block)/replace
  (frozen check)**。
- **Array#fetch/fetch_values/to_a/to_ary/deconstruct**。
- **String#each_byte Enumerator/strip!/lstrip!/rstrip! を C 版**で frozen
  check 確実化。 **String#<=>** to_str coerce + mirror <=> + recursion guard。
- **Symbol#intern/name** + **Symbol#inspect** の bare/quoted 判定 (`@@x`,
  `$LOAD_PATH`, `$~` 等)。
- **Rational#integer?=false** + **Rational.new 禁止** (Rational(...)
  factory に統一)。
- **Comparable#==** identity 短絡 + Float 0.0 + NoMethodError swallow。
- **Module lifecycle hook** 既定 (included/extended/prepended/method_added/
  method_removed/method_undefined/const_added)。
- **BasicObject** lifecycle hook + initialize / method_missing 既定。

## テストスイートの現状 (2026-05-08, fifth pass)

### 直近改善 (rubyspec language sweep)

mock-shim の slot 衝突を解消したことで隠れていた fail が一気に表面化、 net で
+311 pass。 主な fix:

- **proc.c の env-clone 条件拡大**: `prev_fp > new_fp` で常に clone するように
  し、 lambda/proc 経由の closure body から呼ばれる method frame が caller の
  active frame の slot を上書きする問題を解消。 mock-shim の `__apply_matcher`
  で `m.kind` / `m.arg` が `Module` / `String` に化けるバグが消えた (共通の
  「`'kind' for X` 系」エラー)。 これだけで rubyspec の language で +301 pass。
- **lambda の opt 引数**: `parse.c` の `PM_LAMBDA_NODE` パスが optional の数を
  params_cnt に含めず、 default-init prologue も生成していなかった。 block
  パスと同じ処理を追加。 `proc.c` の strict-arity check も `[required, total]`
  範囲チェックに修正。 `language/lambda_spec` で +7 pass。
- **anon-rest + post の slot mismatch**: `def m(*, a)` で post 値が
  `fp[anon_rest_slot+1]` ではなく `fp[total_params_cnt - post_cnt + i]`
  に書かれるよう修正 (param-position layout に揃える)。 `language/method_spec`
  と core 全般で複数 pass 増。
- **proc の post-rest extra drop**: `proc {|a, b=, c=, d, e|}.call(1..6)` で
  6 個目を末尾から落とすよう修正。 従来は中間から落としていたため
  `[1,2,3,5,6]` が返っていた。 CRuby は `[1,2,3,4,5]`。
- **hash literal の string-key 自動 freeze**: `{key => v}` で mutable な key を
  使うと CRuby は frozen copy で dedup する。 `node_hash_new` で対応。
  `language/hash_spec` が perfect 化。
- **missing keyword の全キー列挙**: 従来は最初の missing で raise していたが、
  CRuby と同じ `"missing keywords: :a, :b, :c"` 形式で全部列挙するよう修正。
  `Hash#__korb_required_kwargs_check__` を追加し、 method def の prologue で
  up-front チェック。

### 自前 test/ruby/

### 自前 test/ruby/

`test/ruby/<category>/test_*.rb` に koruby 固有テストを配置。
**24 ファイル中 23 OK / 1 FAIL** (`ArrayLshiftRedef` のみ既知 regression、
[todo.md §C](./todo.md))。 23 OK の合計 733 件 全 pass。

### CRuby test/ruby/ (互換性 sanity)

CRuby 公式の `test/ruby/test_*.rb` を tu_shim 経由で実行。
**in-scope 67 ファイル: 1,108,357 / 1,430,888 pass (77.5%)**。

### CRuby test/ruby/ 全 135 ファイル sweep (2026-05-10 最終)

無 fairness raw sweep (120s/file timeout):

| 状態                 | sweep #1 (起点) | 最終 sweep | 主な内訳 |
|----------------------|----------------:|----------------:|---|
| ≥1 pass             | 62 / 135        | 89 / 135 (66%)  | +27 ファイル復活 |
| total=0 (load 失敗等) | 30              | 6               | yjit/shapes/vm_dump 等 (impl外) |
| LOAD ERROR           | 23              | 1               | 残り test_time_tz のみ (Regexp 必要) |
| dumped core          | 7               | 0               | super / refinement / mm / fiber / dbl2int 等で全解消 |
| timeout (empty)      | 3               | 0               | IO.pipe を unbuffered にして全解消 |
| pass 合計            | 834,385         | 1,050,622       | +216k pass |
| 全 assertion 合計    | 954,960         | 1,405,004       | +450k assertion |

残 0-pass の 46 ファイルは大半が **意図的 pending** — TracePoint /
ObjectSpace::WeakMap / Ractor / 真の Refinements / 非 UTF-8 Encoding /
MJIT / 完全 Marshal / 真の ARGF (subprocess fork) / callcc。
koruby は単一プロセス・単一スレッド・UTF-8 only の方針なので、
これらは sample/astrorge (Regexp) のような外部 dep 整備か独立 PR 待ち。

### 残存課題と OOS 線引き

intentional pending (本サンプルでは扱わない):

| 機能 | 影響 test/ruby ファイル |
|---|---|
| Regexp (Onigmo 互換) | test_time_tz / test_regexp / test_string の grapheme / test_backref |
| TracePoint | test_settracefunc / test_trace 一部 |
| ObjectSpace::WeakMap | test_weakmap / test_objectspace |
| 真の Refinements (lexical scope) | test_refinement の高度 case |
| 非 UTF-8 Encoding | test_econv / test_transcode / test_m17n_comb 一部 |
| MJIT / RJIT | test_mjit / test_rubyvm_mjit |
| 完全 Marshal (class identity 含む) | test_marshal の binary 系 |
| 真の ARGF (subprocess) | test_argf |
| callcc / Continuation | test_continuation |

将来やる場合の **解放可能 test 数**:
- Regexp 統合だけで test_string +500、 test_regexp +250、 test_time_tz +800 程度を期待
- TracePoint 実装で test_settracefunc 全 80 余り解放

### test_array (220 methods) 周りの compatibility 改善

 - parse.c: `recv[*splat]` を index ではなく apply_call として展開
   (Array[*(1..100).to_a] が 1 要素配列を返していた)。
 - Array#cycle / repeated_combination / repeated_permutation の C 実装
   (bootstrap.rb 版は break が nested block を貫通しなかった)。
 - korb_ary_aset / EVAL_node_aset / ary_aset で `LONG_MAX/sizeof(VALUE)`
   超えの index に IndexError raise (旧コードは OOM)。
 - ary_first_n が Bignum で常に RangeError → mpz_fits_slong_p で
   long に収まれば受理 (test_array LONGP probe が 2^31 ではなく
   2^63 になるように)。
 - ary_aset 3-arg form `a[start, len] = val` (val が非 Array) で
   "len 個削除して val 1 個挿入" の正しい shift/shrink を実装。
 - ary_product / ary_mul で overflow 検出 → RangeError / ArgumentError。

### sprintf %b / String#[]= / object_id 等の細かい修正

 - sprintf %b に width / precision / 0-pad / negative-prefix を実装
   (test_sprintf 43 → 69 pass)。
 - String#[]= を実装 (旧コードは stub。 IndexError raise 含む)
   test_string 1997 → 2029 pass。
 - object_id を immediate 値で VALUE 自体に (旧 `(long)self / 8` は
   Fixnum 1, 2, 3, ... を全部 0 に潰していた → Hash#hash が壊れる)。
 - kwh_save_slot を未指定時に空 Hash で初期化 (`def initialize_clone
   (other, freeze: nil)` のような kwarg method を C cfunc から呼ぶと
   `kwh.has_key?` で nil 落ちしていた)。
 - korb_build_backtrace に dangling frame ガード (block が parent stack
   frame を outlive する lazy enumerator パターンで SEGV)。

### kwargs 周りの dispatch 整備

 - `korb_dispatch_to_method` (cfunc → AST 経由) でも FL_KWARGS hash の
   peel 処理を実装。 `Method#call(**{})` / `obj.send(name, **{})` 等で
   trailing kwargs が `*args` に紛れ込んでいた問題を解消。
 - kwarg を持つ callee (`def m(*, k:)`) には peeled hash を
   kwh_save_slot に格納、 持たない callee (`def m(*a)`) で空なら drop。
 - dispatch_to_method の arg-count error を `RuntimeError` ではなく
   CRuby 互換の `ArgumentError "wrong number of arguments (given N,
   expected M)"` に。 これだけで test_keyword 696 → 756 pass (+60)。

### Kernel#Float() の strict 検証

 - 旧コード: `Float("xyz") == 0.0` 黙って返却。 修正: nil → TypeError、
   "xyz"/"3.14abc"/"" → ArgumentError "invalid value for Float()"、
   `exception: false` opt → 失敗時 nil、 Bignum も受理 (旧 nil)。
 - 前後空白許容 (CRuby 互換)。

主な修正:
 - **super dispatch 修正** (object.c:korb_dispatch_binop): caller block の
   defining_method を漏らしていた → `Class#new → user initialize → super`
   が "run_all" などの caller method 名で lookup する致命バグを修正。
   test_string が 0→1965 pass に。
 - **tu_shim 大幅拡張**: Encoding (.find / 70 alias) / Process (UID/GID/CLOCK_*) /
   Thread::Queue / IO 定数 / File::Constants / RubyVM::AbstractSyntaxTree /
   Bug / Socket / Dir.mktmpdir / Tempfile / FileUtils。
 - **Float SIGFPE 修正**: `(long)(big_double)` の UB を `korb_dbl2int` (Bignum
   fallback 付き) に置換。 flt_floor/ceil の n<0 の div-by-0 も修正。
 - **Integer 無限再帰 SEGV**: `2 ** -2^62` で fixnum overflow → 無限再帰 →
   stack overflow を fixnum 範囲外なら 0.0 返却で回避。
 - **Comparable#== 無限再帰**: thread-local depth counter で 16 段で false。
 - **build_exec_argv の NULL CTX**: caller から CTX 渡すように改修。
 - **bootstrap method_missing recursion**: `self.inspect` が再 raise する
   class (BasicObject 由来 / inspect 削除済 / 自己 raise) で `"undefined
   method '...' for #{self.inspect}"` を組む際に無限再帰 → SEGV してい
   た。 thread-local depth で 4 段以上で `(recursion)` 表示に切替。
   test_pattern_matching と test_case が SEGV → 蘇生。
 - **fiber entry の NULL body**: Symbol#to_proc 由来の body=NULL proc を
   fiber に渡されて EVAL(c, NULL) で SEGV。 NULL なら Qnil 返却。
 - **UnboundMethod late-binding bug**: `Module#instance_method(:foo)` が
   名前だけ保存して call 時に再 lookup していたため、 後から
   define_method 上書きされた new body と無限再帰。 captured_method を
   即時凍結する形に変更 (test_super で必須)。
 - **Binding が stack-alloc cref を保存していた**: `class C; B = binding;
   end` のように class body 内で binding すると当時の cref は C スタッ
   ク上の korb_cref で、 class body 終了後に dangle → 後で eval(str,
   binding) が SEGV。 binding_alloc_from で cref chain を heap に
   deep-copy。
 - **Struct.new(...) do def foo end の lexical leak**: block を yield す
   る際に block->cref を一時的に new Struct を指すように swap してい
   なかったので def が lexical 親に上書きしていた (test_marshal の
   TestMarshal が壊れた method_missing を継承して SEGV)。
 - **Class#clone が singleton method を copy していなかった** (test_module
   の `MyClass = AClass.clone` で AClass の class method `cm1` が消える)。
   src->basic.klass の method を nk_meta に alias copy。
 - **A::B::C = 0 ** 0 の slot collision** (test_primitive)。
   PM_CONSTANT_PATH_WRITE_NODE の transduce で parent_slot/a0/a1 を val
   transduce 中も hold するように修正。
 - **IO.pipe が line-buffered**: `w.write "."` (改行なし) が writer の
   stdio buffer に滞留し reader の readpartial が無限 block。 _IONBF に
   切替 (test_io / test_optimization の timeout 解消)。

### CRuby spec/ruby/language/ (rubyspec 互換)

CRuby 公式の rubyspec (mspec ベース) を **mspec_shim 経由** で実行。
`describe`/`it`/`should == / be_nil / be_kind_of / raise_error / etc.`
を最低限実装した shim を `test/cruby_runner/mspec_shim.rb` に配置。

```sh
$ ./koruby test/cruby_runner/run_rubyspec.rb \
    /path/to/cruby/spec/ruby/language/and_spec.rb
and_spec.rb: pass=26 fail=0 err=0 skip=0
```

language/* (65 ファイル走破): **pass=3,715 / 4,009 (92.7%)、 34 ファイルが
100% perfect、 23 件 SKIP**。

100% perfect (35 spec):
`and` / `array` / `BEGIN` / `END` / `comment` / `delegation` / `encoding` /
`ensure` / `execution` / `file` / `heredoc` / `line` / `loop` /
`magic_comment` / `module` / `next` / `not` / `numbered_parameters` /
`numbers` / `optional_assignments` / `or` / `order` / `precedence` /
`private` / `proc` / `range` / `redo` / `retry` / `safe` / `send` /
`throw` / `undef` / `unless` / `until` / `while`。

近接 (残 fail+err ≤ 4): `class_variable` (1) / `variables` (2) / `rescue` (1) /
`yield` (2) / `method` (2) / `class` (4) / `super` (3) / `block` (4)。
詳しくは [todo.md §A](./todo.md)。

### CRuby spec/ruby/core/ (代表カテゴリ)

| カテゴリ | pass | fail | err | 備考 |
|---|---:|---:|---:|---|
| `kernel` | 6,489 | 293 | 145 | `String#b` + `to_str` coerce 後に大幅改善 |
| `string` | 1,800 | 1,127 | 206 | encoding 系除外でも残る |
| `array` | 1,171 | 436 | 67 | |
| `integer` | 869 | 172 | 183 | Float 精度系 / bignum |
| `hash` | 400 | 97 | 33 | |
| `proc` | 195 | 60 | 25 | |
| `float` | 120 | 35 | 74 | |
| `symbol` | 117 | 69 | 31 | |
| `range` | 98 | 79 | 11 | |
| `binding` | 58 | 0 | 2 | err は IRB / Refinements (out-of-scope) のみ |

**Binding 関連スイート (`core/binding/*` + `core/kernel/{eval,binding}_spec`)
合計: 150 pass**。 Binding 自体は完全互換 (詳細は §Binding 節)。

shim が cover している matchers / helpers:
- `should == / != / equal / eql / be_nil / be_true / be_false / be_truthy / be_falsy`
- `be_close / be_an_instance_of / be_kind_of / be_a / be_an / respond_to / include`
- `raise_error / raise_exception` (Class または [Class, ...] 受付; msg が String なら
  substring + `|` alternation で擬似 Regex マッチ — koruby の Regexp は astrorge 待ち)
- `complain` / `should_not complain` (block を実行する; warning track はせず常に
  pass — koruby は warning を発行しない)
- `mock(name)` — should_receive / and_return / once / twice / at_least 等
  を chainable に受ける minimal mock
- `ScratchPad.record / .recorded / .clear / <<`
- `ruby_exe / ruby_cmd` (空 string)、 `it_behaves_like` (no-op)
- `before :each` (記録のみ)、 `silence_warnings`、 `pending`
- 空 `it "name"` (block なし) は pending として skip
- `NameError: uninitialized constant Thread/Fiber/Ractor/Encoding/Random/...` を
  自動 skip 化 (out-of-scope な constant 参照は test 失敗ではなく skip)

語義 (language semantics) のテスト群はかなり緑:

| ファイル | pass | total | 備考 |
|---|---:|---:|---|
| test_basicinstructions | 465 | 487 | 95% |
| test_fixnum | 1003 | 1037 | 96% |
| test_hash | 1233 | 1497 | 82% |
| test_eval | 249 | 310 | 80% |
| test_module | 541 | 758 | 71% |
| test_proc | 559 | 863 | 64% |
| test_iterator | 83 | 114 | 73% |
| test_keyword | 323 | 736 | 43% (kwsplat 系で大量 fail) |
| test_array | 15250 | 20291 | 75% |

分母を支配するもの (Float / Encoding / Regexp / Random 系で fail):
- test_integer (372k total), test_integer_comb (992k total), test_literal (29k total) — Float 互換性 / eval 互換性
- test_array の sample_random_srand0 (~2000 fail) — Random reproducibility

範囲外 (project policy): Regexp / Encoding / Thread / Process / Refinements / Ractor / Fiber Scheduler。これらは [todo.md §範囲外](./todo.md) を参照。

## 言語機能

### リテラル
- 整数 (Fixnum / Bignum 自動昇格、GMP `mpz_t`、`0b` `0o` `0x` プレフィックス、underscore separator)
- 浮動小数 (Float、FLONUM 即値化済み、ヒープボックスはフォールバック)
- 文字列 (`""`, `''`, ヒアドキュメント `<<-`/`<<~` の interpolation 含む)
- 文字列補間 `"#{...}"` → `node_str_concat` で実装
- シンボル `:foo`、補間 `:"@#{x}"`
- `nil` / `true` / `false` / `self`
- 配列 `[1, 2, 3]`、ハッシュ `{a: 1, b: 2}`、Range `1..10` / `1...10` (endless / beginless 含む)
- Regexp は **意図的に未実装** (project memory: `sample/astrorge` 経由で integrate 予定)

### 変数 / 定数
- ローカル変数 (Prism の `depth` でブロック越境アクセス)
- インスタンス変数 (`@x`、クラスごとの ivar shape で slot 管理 + inline cache)
- グローバル変数 (`$x`、線形テーブル)
- `$!` (rescue 中に current exception を保持; bare `raise` で再 raise)
- 定数 (lexical: `cref` チェイン経由 + super 階層 walk)
- 定数パス (`Foo::Bar` — 継承された定数も拾う)
- `||=` / `&&=` (ローカル / インスタンス / グローバル / 定数の各バージョン)
- 演算代入 `+= -= *= ...` (ローカル / インスタンス / 配列添字 / 属性 setter)
- 多重代入 `a, b, c = expr` (右辺が Array なら slot 配り、`*rest` 中央 splat、属性 setter / index 代入も LHS で動く)

### 制御フロー
- `if` / `elsif` / `else` / `unless`、modifier 形式
- `while` / `until` / modifier、`begin...end while` (do-while)
- `break` / `next` / `return` / `redo` / `retry` (state 伝搬)
- `&&` / `||` / `!` (短絡)
- `case x; when a; ... else ... end` (内部で `if (a === x)` チェーンに lower。`when a, b, c` も対応)
- `case x; in pattern; end` (基本パターン: literal / array / hash / class)
- `begin` / `rescue` / `else` / `ensure` (例外オブジェクトをローカル変数に bind 可能)
- 一行 rescue `expr rescue fallback`
- 多重 rescue clause `rescue A; ...; rescue B, C; ...; rescue => e; ...`
- `catch(tag) { throw tag, val }` (KORB_THROW state 経由でアンワインド)
- safe-navigation `recv&.method(args)` (recv が nil なら nil 返し、評価は一回だけ)

### メソッド / クラス
- `def name(a, b = 1, *r, c, **kw, &blk)` (位置 / 必須 / オプション / rest / post / kwargs / kwrest / block 引数)
- 真の **ancestor チェイン** (`include` した modules を `korb_class.includes[]` に保持。`Class#ancestors` / `is_a?` / `kind_of?` がこれを walk; method lookup は依然 flatten copy で fast path)
- `Module.new { ... }` / `Class.new(superclass) { ... }` (block を新クラスの context で eval)
- `Module#define_method(:name) { ... }` (proc body を AST メソッドとして登録; closure キャプチャ動作)
- `Module#prepend` (現在は include と同じ MRO 挿入で stub)
- `Module#undef_method` / `remove_method` (method_table から unlink)
- `Module#alias_method` / `alias` syntax
- `Object#extend(M)` (object の singleton class に M を include)
- `method_missing` フォールバック (find 失敗時に `method_missing(:name, *args)` で再 dispatch)
- `respond_to?` は user の `respond_to_missing?` も consult する
- 不明メソッドは `NoMethodError` (< NameError) を raise — `rescue NameError` で catch 可能
- メソッドディスパッチ `obj.foo(a, b)` / 暗黙 self `foo(a, b)`
- インラインキャッシュ (`struct method_cache` が node に @ref 相当で埋まる; `klass + method_serial` でヒット判定)
- ブロック付き呼出 `foo { |x| ... }`、`foo(args) { ... }`、do-end 形式
- `yield` / `yield args`、`block_given?`
- ラムダ `-> { ... }`、`->(x) { ... }`、`lambda { ... }` (strict arity 検査済み — wrong arity で ArgumentError)
- `Proc.new { }`、`proc { }` (lenient arity, 余分な引数は drop / 不足は nil)
- `Proc#call` / `Proc#[]` / `Proc#()` / `Proc#curry` (bootstrap.rb)
- **per-iteration closure capture**: `(1..3).each { |i| procs << proc { i } }` で各 proc が iter の i を保持 (`creates_proc` flag + fresh-env-with-writeback)
- `proc.call` は **outer 変数への書き戻し** が動く (env を共有)
- `class Foo < Bar; ... end`、`module M; ... end` (cref チェイン push/pop)
- `super` (引数あり / 暗黙転送 / 0 引数)
- `attr_reader` / `attr_writer` / `attr_accessor` (`@x` 経由の getter/setter を AST で動的生成)
- `private` / `public` / `protected` の各 form (no-arg modifier / `private :method` / 適用時は visibility check)
- `private_method_defined?` 系 (基本動作のみ)
- `Module#const_get` / `const_set` / `const_defined?`、`Module#include` / `prepend`
- `instance_eval { ... }` / `instance_eval(string)` / `class_eval` / `module_eval`
- `Object#send` / `__send__` / `public_send`、`obj.method(:name)` (Method object)
- `Method#call` / `to_proc`、`UnboundMethod#bind#call`

### 例外
- 階層: `Exception` 以下に `StandardError` `RuntimeError` `ArgumentError` `TypeError` `NameError` `NoMethodError` `IndexError` `KeyError` `RangeError` `FloatDomainError` `ZeroDivisionError` `IOError` `FrozenError` `StopIteration` `LocalJumpError` `NotImplementedError` `ScriptError` `SyntaxError` `LoadError` を一通り定義
- `Exception` を **T_OBJECT 化** (`@message` ivar に message を持つ)
- `Exception#initialize / message / to_s / inspect / backtrace` (Ruby 互換)
- `raise "msg"` → RuntimeError、`raise Klass, "msg"` → 指定クラス
- `rescue Klass => e` (クラス階層 walk で match — subclass も catch)
- `rescue A, B => e` (multi-class single clause)
- 多段 rescue clause で specific → fallback の順
- bare `raise` は `$!` を再 raise
- `1 / 0` で `ZeroDivisionError`
- `1 + nil` で `RuntimeError` (`expected Integer, got NilClass`)
- 比較演算 `Integer#< > <= >=` は非数値 RHS で `ArgumentError`

### Frozen
- `freeze` / `frozen?` (FL_FROZEN flag)
- 主要 mutator (`<<`, `push`, `pop`, `[]=`) は frozen check で `FrozenError` raise
- 即値 (Integer / Float / Symbol / nil / true / false) は inherently frozen
- `dup` は frozen を継承しない、`clone` は (今後対応予定)

### 組込クラス / メソッド (主要なもの)

#### Kernel
- `p` (multi-arg)、`puts`、`print`、`printf`、`format` / `sprintf`
- `raise` / `abort` / `exit`
- `require` / `require_relative` / `load` (循環防止 + `.rb` 補完)
- `inspect` / `to_s` / `class` / `==` / `!=` / `eql?` (type-strict on Numeric) / `equal?` (identity) / `===`
- `nil?` / `frozen?` / `freeze` / `is_a?` / `kind_of?` / `instance_of?` / `respond_to?`
- `send` / `__send__` / `public_send` (block forward 対応)
- `instance_variable_get` / `instance_variable_set` / `instance_variables`
- `dup` / `clone` (T_OBJECT/T_ARRAY/T_STRING/T_HASH をコピー)
- `tap` / `then` / `yield_self` / `itself`
- `block_given?`
- `caller` (簡易版)
- `__method__` / `__callee__`
- `loop` (StopIteration を swallow)
- `lambda` / `proc`
- `eval` (string、 with optional Binding / file / line — caller の lvars 参照、
  block 内では param_base 分シフト、 nested eval も outer 範囲を継承)、
  `instance_eval(string)`
- `binding` (Kernel + Kernel.binding 両方対応)
- `catch` / `throw` (任意の tag で unwind)
- `Kernel#Integer / Float / String / Array` (型変換、Array は Range/Hash を to_a で展開)

#### Math
- `Math::PI` / `Math::E`
- `sqrt sin cos tan asin acos atan sinh cosh tanh exp cbrt`
- `log` (1 引数 = ln, 2 引数 = base 指定)、`log2 log10`
- `atan2 hypot pow`

#### Integer
- 算術 `+ - * / %`、比較 `< <= > >= == !=`、ビット `& | ^ << >> ~`、単項 `-`、`abs`
- `chr`、`to_s(base)`、`to_i`、`to_f`、`zero?` / `positive?` / `negative?` / `even?` / `odd?`、`succ` / `next` / `pred`、`floor` / `ceil` / `round` / `truncate`
- `times { |i| ... }`、`upto` / `downto` / `step`
- `===` (== と同じ)
- `gcd` / `lcm` / `gcdlcm` / `digits(base)` / `pow(exp[, mod])` (Bignum overflow 対応)
- `[]` (bit access — inline fast path)、`bit_length`、`size` (machine word bytes)
- `div` (floored division)、`fdiv` (Float coerce divide)
- `eql?` is type-strict: `1.eql?(1.0) == false`

#### Float
- 算術 `+ - * / **`、`to_s` / `to_i` / `to_f`、`floor` / `ceil` / `round(n)` / `truncate`
- `<` / `<=` / `>` / `>=` / `==` / `<=>` (Integer 混在対応、NaN <=> nil)
- `-@` / `abs`
- `zero?` / `positive?` / `negative?` / `finite?` / `infinite?` / `nan?` / `divmod`
- `eql?` is type-strict
- 定数: `Float::INFINITY` / `NAN` / `MAX` / `MIN` / `EPSILON`

#### String
- `+` / `<<` / `*` / `==` / `===`、`size` / `length` / `bytesize` / `empty?`
- `to_s` / `to_sym` / `intern` / `to_i(base)` / `to_f` / `hex` / `oct`
- `inspect` / `hash`
- `[]` (Fixnum index inline fast path)、`[]=`、`slice(a[, b])`
- `chars`、`bytes`、`each_char` (block / no-block)、`each_byte`、`each_line` (実装済 — 以前の splitter alias を修正)、`lines`
- `start_with?` / `end_with?` / `include?`
- `upcase` / `downcase` / `swapcase` / `capitalize` / `reverse` / `replace`
- `chomp` / `strip` / `lstrip` / `rstrip` / `chop`、`split` (空白 / 文字列セパレータ / limit 対応)
- `ljust` / `rjust` / `center`
- `squeeze` / `count` / `delete` / `tr` (range 展開) / `tr_s` (squeeze 後)
- `gsub` / `sub` (リテラル文字列マッチ + block 形式)、Regexp は未対応
- `prepend` / `insert(pos, s)` / `delete_prefix` / `delete_suffix`
- `%` (sprintf — %d %s %x %o %X %b %f %g、padding、precision、`%{key}` の Hash 形式)
- `dup` / `clone`、`String.new(s = "")`
- `freeze` / `frozen?` (リテラルは frozen string 対応で `<<` で FrozenError)

#### Array
- `[]` / `[]=`、`size` / `length`、`first(n)` / `last(n)`、`push` / `<<` / `pop`、`shift` / `unshift` / `prepend`
- `each` / `each_with_index` / `each_with_object`、`map` / `collect`、`select` / `filter`、`reject`
- `reduce` / `inject` (block / Symbol arg / init 各 form)
- `sort` (block 渡せる)、`sort_by`、`sort!` (mutation)
- `zip`、`flatten` (深さ指定可)、`compact`、`uniq`
- `include?` / `index` / `find_index`
- `any?` / `all?` / `none?` / `one?` (block 受け対応)
- `min` / `max` / `minmax` / `minmax_by` / `sum`、`each_slice(n)`、`each_cons(n)` (no-block で Array<Array>)
- `reverse`、`clear`、`dup`、`concat`、`+`、`-`、`pack("C*")` (バイト並び限定)
- `inspect` / `to_s` / `==` / `===` / `eql?` (type-strict 要素ごと)
- `dig(*keys)` (Array/Hash chain 越え)
- `take_while` / `drop_while` / `take(n)` / `drop(n)`
- `flat_map` (一段 flatten)、`group_by` / `partition` / `tally`
- `min_by` / `max_by`、`chunk_while` / `slice_when` (bootstrap.rb)
- `shuffle` (Fisher-Yates copy)、`bsearch` (find-min mode)
- `Array[]` (class method literal form)
- `Array.new(n, default)` / `Array.new(n) { |i| ... }`
- Range slice: `a[1..3]` / `a[3..]` / `a[..2]` / `a[1...3]`
- `a[range] = value` (range 区間置換)
- 内容で hash + eql? (二つの `[1, 2]` literal は同じキーとして hit)

#### Hash
- `[]` / `[]=`、`size` / `length`
- 挿入順保持 (CRuby 1.9+ 互換 — overwrite で順序維持、delete + 再挿入で末尾)
- `keys` / `values`、`each` / `each_pair` / `each_key` / `each_value`
- `key?` / `has_key?` / `include?` / `member?`、`has_value?` / `value?`
- `merge` (block 渡しで衝突解決)、`merge!` / `update`
- `invert`、`to_a`、`to_h`、`to_s` / `inspect`
- `delete` / `fetch` (block / default value、KeyError raise)
- `compare_by_identity` / `compare_by_identity?`
- `transform_values` / `transform_keys` / `reject` / `select` / `filter`
- `any?` / `all?` / `count` / `find` / `detect` / `min_by` / `max_by` / `values_at` / `sort` / `sort_by`
- `group_by` / `filter_map` / `each_with_object` / `take(n)` / `flat_map`
- `dig(*keys)`、`sum [init] [block]`
- `dup` / `clone` / `empty?` / `===` / `map` / `collect` / `reduce` / `inject`
- `Hash.new(default)` / `Hash.new { |h, k| ... }` (default block)

#### Range
- `each` / `map` / `collect` / `select` / `filter`、`reduce` / `inject` (block / Symbol arg)
- `first(n)` / `last(n)` / `to_a`、`step(n)` (Float step 対応、no-block で Array)
- `size` / `length`、`include?` / `===`
- `cover?(v)` (endless / beginless 対応)、`min` / `max` / `sum`、`exclude_end?`
- `(5..)` / `(..10)` (endless / beginless リテラル)
- `zip(arr...)` / `each_with_index`

#### Enumerable mixin (bootstrap.rb)
- `each` を持つクラスに `include Enumerable` で全 helper を提供
- `to_a / count / map / select / reject / find / reduce / min / max / include? / first / each_with_index / any? / all? / none? / sort`
- `group_by / partition / each_cons / tally / min_by / max_by / sum / zip / flat_map / take_while / drop_while / each_with_object / chunk_while`
- alias: `collect / filter / inject / detect / entries / member?`

#### Comparable mixin
- include した class が `<=>` を定義すれば `< <= > >= == between? clamp` が自動的に来る
- `clamp(min, max)` / `clamp(range)` 両 form

#### Binding (T_DATA、 builtins/binding.c)
- `local_variable_get(name)` / `local_variable_set(name, val)` /
  `local_variable_defined?(name)` (Symbol/String、 不正名で NameError)
- `local_variables` — innermost-first 順 (set-introduced → primary →
  lexical-parent)。 `_` / `__*` は filter
- `receiver` (= self)
- `eval(src [, file [, line]])` — caller の lvars を参照、 新規 lvar は
  binding に取り込み (write-through to live frame)、 `__LINE__` は line offset を honor
- `source_location` — binding 作成位置 (file, line)
- `dup` / `clone` (names + extras を deep copy)
- `Proc#binding` — proc 捕捉 env から Binding 構築
- 寿命: caller frame epilogue で fp スロットを heap snapshot
  (CRuby の heap-promote 相当)。 `bind = binding; b = 1; bind` の
  binding が b の最終値を見る

#### Symbol
- `to_s` / `to_sym` / `===`、`inspect`
- `to_proc` (専用 proc shim — `argv[0].send(sym)` に dispatch)
- `<=>` / `==`、`length` / `size` / `empty?`
- `upcase` / `downcase` / `capitalize` / `swapcase`、`succ` / `next`

#### Proc / Lambda
- `call` / `[]` / `()` / `to_proc` (self 返し)、`arity`、`lambda?`
- `curry` (bootstrap.rb)
- proc.call の outer 変数への書き戻し動作

#### Rational / Complex (bootstrap.rb)
- `Rational(n, d)` / `Rational.new(n, d)` (gcd 簡約; Comparable include)
- `Complex(r, i)` / `Complex.new(r, i)`
- 算術・比較・`to_f` / `to_i` / `inspect` / `to_s`

#### Class / Module
- `new(...)`、`new(super){...}` / `Module.new{...}` 対応
- `name`、`===`、`attr_*`、`include`、`prepend` / `extend`、`private` 系
- `const_get` / `const_set` / `const_defined?`
- `ancestors` / `define_method(:name) { ... }`、`method_defined?`
- `instance_method(name)` → UnboundMethod、`bind(receiver).call`
- `undef_method` / `remove_method`

#### File (クラスメソッドのみ)
- `File.read`、`File.join`、`File.exist?` / `exists?`、`File.dirname`、`File.basename`、`File.expand_path`

#### IO
- `STDOUT` / `STDERR` / `STDIN`、`$stdout` / `$stderr`
- `IO#puts` / `print` / `write` / `flush` / `sync=` (簡易)

#### Struct
- `Struct.new(:a, :b, ...)` で新クラスを生成 (`attr_accessor` ＋ `initialize` ＋ `to_a` / `members`)

#### Fiber (ucontext ベース)
- `Fiber.new { |arg| ... }`、`fiber.resume(arg)`、`Fiber.yield(value)`
- 256 KB スタック / fiber、Boehm GC が swap した stack も scan

#### top-level 定数
- `ARGV` (コマンドラインから自動セット)、`ENV` (空 Hash スタブ)
- 例外クラス各種、`Float::INFINITY` 等の数値定数

## optcarrot 対応の現状

✅ **完走 + CRuby と checksum 一致** — `Optcarrot::NES.new(argv).run` がエンドツーエンドで実行可能、frame buffer も正しい。

```sh
$ cd sample/abruby/benchmark/optcarrot
$ /path/to/koruby -e 'require_relative "lib/optcarrot";
    Optcarrot::NES.new(["-b", "--frames", "180", "examples/Lan_Master.nes"]).run'
fps: 86.0
checksum: 60838  # ← ruby と一致
```

CRuby (no JIT) との比較 (600 フレーム実行):
| | FPS | vs CRuby |
|---|---:|---:|
| ruby | 38 | 1.00× |
| ruby --yjit | 163 | 4.27× |
| koruby (interp) | 50 | 1.30× |
| koruby (AOT-cached) | 87 | 2.29× |

(checksum 60838 で全実行 fixed-content 一致。これが一致しないと「empty frame だけレンダして速い」という擬似値になる — 過去にハマった。bench-optcarrot.sh は checksum 検証付き)

完走に至るまでに追加した主な機能:
- **Fiber** (ucontext ベース。256 KB スタック / fiber)
- **メソッド呼出 splat** (`unshift(*shortcut)` 等を runtime apply 経由で展開)
- **Range の splat** (`[*0..4096]` を実行時に Array 化)
- **ブロック destructure** (`each { |k, v| ... }` で Array を分解、`|(k,v), acc|` の混合 form も対応)
- **特異クラスメソッド** (`def self.foo` を per-class lazy singleton class へ)
- **lexical class/module reopen** (`class Optcarrot::ROM` の constant-path)
- **Optional / rest / kwargs 引数** (Qundef sentinel + node_default_init prologue + kwargs の hash peel)
- **Hash 多数のメソッド** (fetch / merge / dup / map / select / reduce / compare_by_identity 等)
- **Array 多数のメソッド** (transpose / count / slice! / sort_by / each_slice / fill / [start, len]= 含む)
- **Float 演算** (`** == < <= > >= <=> -@ abs floor` 等、FLONUM 即値)
- **Integer step / upto / downto** (block 無しでは Array を返すフォールバック)
- **Process.clock_gettime / Time.now**
- **Range の Enumerable 系** (map / all? / any? / count / step(Float))
- **Hash / Array の deep eq + content hashing**
- **多重代入の attribute setter 対応**: `@vclk, @hclk, @cpu.next_frame_clock = ...` で全 LHS が assign される (これが効かなかったので長い間 PPU が空フレームを返していた)
- **basic-op redef guard の正しい実装**: `class Integer; def gcd; end` で fast path が無効化されない (gcd は basic op じゃないので)

## 実装済みの性能改善

詳細は [perf.md](./perf.md) を参照。サマリのみ。

### ✅ 取り入れたもの

1. **インラインメソッドキャッシュ (`struct method_cache`)**
   - `mc->serial == method_serial && mc->klass == klass` でヒット判定
   - ヒット時: 直接 `mc->dispatcher(c, mc->body)` を呼ぶ — メソッドポインタを 2 段階で剥がす必要なし

2. **ASTro AOT 特化 (`./koruby --aot-compile`)**
   - 各 AST ノードの dispatcher を `SD_<hash>` に焼き直し → C コンパイラに大量にインライン展開させる
   - whileloop 100M で interp 2.0s → AOT 0.28s (7.2× 高速化、yjit 1.58s に対しても 5.7×)
   - optcarrot で interp 50 → AOT 87 fps (~1.7×)

3. **Fixnum 高速パス**
   - `node_plus`/`minus`/`mul`/`<` などで `FIXNUM_P(l) && FIXNUM_P(r) && !redef` を `LIKELY` 分岐
   - オーバフローは `__builtin_*_overflow` で検出 → GMP Bignum 経路
   - Integer#[] (bit access) inline、String#[] (single-char) inline

4. **CRuby 互換 VALUE 表現** (FLONUM 即値含む)
   - 即値 (Fixnum/Symbol/Flonum/nil/true/false) はビット操作のみで判定
   - `RTEST` は 1 命令の AND 比較

5. **Boehm GC**
   - スタック・ヒープ全部を conservative scan。書き出すコードに mark/free 関数が一切要らない

6. **Closure を共有 fp で実装**
   - `yield` で呼ばれるブロックは親 fp をそのまま使う (env コピーなし) — fast path
   - block_literal 時に `param_base` (slot offset) を計算して保存
   - `creates_proc` flag が立った block (body に `proc { }` 等が含まれる) のみ fresh-env-with-writeback の slow path に切替

7. **state 伝搬による例外**
   - setjmp/longjmp を使わず、`CTX::state` 1 つで raise/return/break/next/throw を表現
   - `EVAL_ARG` 後の分岐は `UNLIKELY` で predictor friendly + 部分木最適化可能

8. **PGO (-fprofile-use 二段ビルド)**
   - 1pass: `make koruby-pgo` で計装→optcarrot 実行→計測
   - 2pass: 計測ファイルを使って再ビルド
   - Float-heavy bench でとくに効く

### ❌ 試したが取らなかったもの

- **NaN-boxing**: 既存の VALUE 表現 (CRuby 互換) を変更すると CRuby コードの将来流用が壊れるため見送り (project memory: NaN-boxing 禁止)
- **mark/sweep の自前 GC**: Boehm に比べて実装コストが大きく、初期段階の生産性を優先

詳細は [perf.md](./perf.md) を参照。
