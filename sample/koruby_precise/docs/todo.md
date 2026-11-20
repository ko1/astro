# todo.md — koruby Ruby 互換性ギャップ

[done.md](./done.md) は実装済み機能と、解決した項目の記録。ここは **未実装 / 不完全 / 既知バグ** の作業リスト。

**2026-11-20 に棚卸しした**（trials/2026-11-20-koruby-todo-triage）。それまでの todo.md（7,471 行・225 節、5 月からの作業記録）のうち、
題に「済」とある節と、2026-09-25 以前の節（既知バグ・rubyspec の残りの集計・当時の現状の記録）は done.md の末尾
「todo.md から移した節」へ移した。古い節に書かれていた未解決の主張 101 件を 1 行の試験にして今のバイナリと CRuby で比べ
（src/probes1〜3.rb）、今も差があった 6 件だけを下の「古い節の棚卸しで残ったもの」に書き直してある。
rubyspec 由来の「残り」は、本物の mspec の全体実行が 32,548 例・失敗 0・エラー 1 なので解決済みとして扱った。
この下の「未:」の節（2026-09-26 以降）と末尾の gem / C 拡張の節は、1 つずつは確かめていない。

## 古い節の棚卸しで残ったもの (2026-11-20)

- **`instance_eval(String)` の中のクラス変数**: `K.new.instance_eval("@@c")` は CRuby が RuntimeError
  「class variable access from toplevel」、koruby は K の @@c を返す（元: 2026-08-20「instance_eval(String) の定数・クラス変数スコープ」）。
- **`send(:block_given?)`**: ブロック付きで呼ばれたメソッドの中の `send(:block_given?)` が CRuby は true、koruby は false
  （元: 2026-09-16「Kernel に無いメソッド」。block_given? を本物のメソッドにするには呼び出し規約を触る必要がある、と記録）。
- **IO::Buffer**: koruby にだけ `external?` `free` `internal?` `mapped?` `private?` `resize` `shared?` `transfer` がある
  （CRuby 4.1.0dev の `IO::Buffer.instance_methods(false)` には無い）。4.1 で消えたものか、参照の CRuby のビルドの違いかは未確認。
- **ASCII 非互換のエンコーディングの String の `==` 演算子**: `"a\0".force_encoding("UTF-16LE") == "a\0"` と
  `"ab".force_encoding("UTF-16LE") == "ab".force_encoding("UTF-16BE")` が koruby は true、CRuby は false（`!=`、`[a] == [b]` も同じ）。
  `a.send(:==, b)` と `eql?` は正しい。演算子の近道 korb_value_eq → korb_str_eq_bytes は vm を持たず、「全バイトが 0x80 未満なら等しい」としている。
  エンコーディングが ASCII 互換かを vm なしで知る手（String のヘッダに印を持つ、など）が要る（下の 2026-11-11 の項目と同じもの）。
- 2026-11-20 に直したもの（done.md）: Rational と NaN の比較、Rational と実数の Complex の比較、Complex.polar の軸の上の角度。

## 未: 特異クラスが増え続け、ObjectSpace.each_object(Module) が遅くなる (2026-11-05)

gem の回帰検査で simplecov の spec 5 本が 200 秒の時間切れ（10/28 は 1 本 40〜90 秒）。spec/simple_cov/configuration_spec.rb 単独で
ik2n（92916e48）27 秒、ik2p（317431a1）194 秒、master 1db0bc4b 196 秒。間の 4 commit はクラスの特異クラスを klass 語に置く 2 つと
ピン領域の 2 つ（KORUBY_QUAR を変えても同じ）。時間の 87% は korb_obj_kind_of_p の superclass を辿るループ（__heap_objects__(Module)
が 6,409 回、Module#descendants ほかの each_object）。spec の途中で数えると、モジュールが 62,639 個（ik2n は 4,375）、
`#<Class:#<Class:…` の特異クラスの特異クラスが 80 段まで積み上がっている。小さな例でも each_object(Module) が返す特異クラスは
CRuby 66・ik2n 93・master 634。korb_dispatch_class は作らない（いちばん近い作られたものを返す）ので、どこで作られるかは未確認。
trials/2026-11-05-koruby-call-paths（logs/simplecov.data、wt-gcb-fp の --plain）。

## 未: Redmine（Rails 8.1.4、master 4db2e90）を koruby で動かしたときの残り (2026-10-29)

trials/2026-10-29-koruby-redmine。puma + sqlite3 の production で 31 ページ（匿名・admin、PDF、フォームからのチケット作成）が
CRuby と同じ応答になる（compare.rb で 62 ファイル中 61 一致、残りは下の RUBY_PATCHLEVEL）。そのための回避と、見つけた差:

- **特異メソッドの中の `defined?(@@x)` が、extend したモジュールのクラス変数を見る**: `def g.m = defined?(@@cv)` の後で
  `g.extend(CV)`（CV に @@cv）すると koruby は "class variable"、CRuby は nil（10/29 に見つけた。前からの差、未調査）。
- **`--build`（exe）のリンクも引数の数に上限がある**: Redmine の店は SD 84,020 本で、all.so のリンクが `Argument list too long` で落ちた
  （10/29、応答ファイルで直した）。koruby_do_build（main.c）は objs[] を argv でそのまま cc に渡すので、同じ規模の program を `--build` すると同じく落ちるはず（未確認）。
- **bootsnap を有効にすると koruby 自前の stdlib の .rb が gem の C 拡張に勝つ**: bootsnap の load path cache は全パスの `feature.rb` を
  `feature.kompat.so` より先に引く。koruby は json の C 拡張の代わりに lib/ruby/json/ext/generator.rb を持つので、gem の json-3.1.0 の
  generator.kompat.so より古い Ruby 版が読まれ `rfc8785_number_formatter_proc=` が無い（CRuby には同名の .rb が無いので起きない）。
  trial は DISABLE_BOOTSNAP=1。C 拡張の代わりの .rb を、gem 版が有効になったときに $LOAD_PATH の検索で選ばれない名前にする等が要る。
- **Rust の C 拡張（rb-sys / magnus）が作れない**: commonmarker 2.10 の rb-sys が bindgen で `struct RString` / `RArray` / `RData`
  / `rb_io_internal_buffer` の中身を要求する（koruby の VALUE はハンドルなので構造体を出していない）。Redmine の既定の書式
  CommonMark はこれ。trial は Gemfile で `require: false` にして textile にした（CRuby 側も同じ設定で比べた）。
- strscan 3.1.8 の gem 版が kompat で作れない（`struct re_registers`・`onig_region_*`・`rb_reg_region_copy` = Onigmo の内部）。
  Redmine では koruby 自前の strscan が使われるので止まらない。io-console 0.9.5 の gem 版も extconf が通らない（未調査）。
- `RUBY_PATCHLEVEL` が 0、`RUBY_RELEASE_DATE` が "2026-01-01"（CRuby master は -1 と build の日付）。Redmine の /admin/info に出る。
- prism-1.9.0（lockfile にある）は koruby の拡張の印が無く Bundler が「missing extensions」と言う。root/ の gem dir を GEM_PATH に
  足すと、そちらの 1.9.0 で依存解決が通る（require "prism" は koruby 自前の 2.0.0.rc1 を読む）。
- C 拡張の gem は CRuby の bundle install の後に build_kompat.sh（.kompat.so）と mark_ext_built.sh（4.1.0-static の印）が要る。

## 未: GC backend の比較で見つけた不具合 (2026-10-30、trials/2026-10-30-gc-backend-perf)

- immix_gen が古い→若いへの書き込み 80 万〜100 万（ovf.rb / groupby.rb）で 5/5 abort: `remset hard-cap (131072) hit between alloc safepoints`。
  groupby は毎回確保しているので「確保しないループだけ」という前提が外れている。
- mark_gen_inc の lobsters が 3 巡中 1 巡で HTTP 500（`TypeError (can't convert nil into String)` in `JSON::Ext::Generator::State.generate`）。他 backend は 0/3。未調査。
- 世代別 backend は ovf / groupby で copy の 1.8〜3.1 倍（copy_gen の GC 1.1 s 対 copy 0.13 s）。remset の溢れ → tenured 全走査と見ているが回数は未計測。
- GC 統計の major の数え方が backend で不揃い: 非世代別でも copy / mark_freelist / mark_compact は毎回 major_count++、mark / immix は数えない（minor=0 major=0）。

## 未: code store の版の違いで od/ op/ と loader_only が残り、別のバイナリが古い SD の .o を読む (2026-10-30)

- `astro_cs_check_version`（runtime/astro_code_store.c:666）は版が違うと c/・o/・all.so を消すが、loader-only の od/・op/ と印 `loader_only` を消さない。
- sp4 の ruby-bench/benchmarks/railsbench に 10/21 の焼きの残り（op/ 582 MB）があり、別の版のバイナリで `bundle --version` が
  `undefined method '' for class '#<Class:Marshal>'`（prelude の marshal.rb）で落ちた。店を退避すると通る（trials/2026-10-30-gc-backend-perf）。
- このとき版の検査が走って version を書き直したので、その店に c/ と all.so があったなら消えている（10/21 の run94 の残りで、使っている人は無い見込み・未確認）。
- 直し方の候補: 版が違うときは od/・op/・loader_only も消す。runtime は全サンプル共通なので他サンプルの店でも確かめる。

## 未: Hash の文字列キーの共有が一部だけ (2026-10-26 更新)

- 2026-10-26: 凍っていない String キーは、等しい fstring があればそれ、無ければ 256 件の小さな表（256 bytes までのキー）の凍ったコピーを
  共有する（msgpack の automatic_string_keys_deduplication? が true になった）。CRuby は全部を weak な fstring 表に入れる。
  257 bytes 以上のキーと、表から追い出されたキーは共有されない。koruby の fstring 表（vm->fstr_vals）は根なので、全部を入れると漏れる。
  表を weak にすれば CRuby と同じにできる。

## 未: C 拡張の TracePoint API（rb_tracepoint_new / rb_add_event_hook_with_data / rb_tracearg_*）が無い (2026-10-26)

- ruby-coverage（covered gem の下回り）の Ruby_Coverage.so が kompat でビルドできない（tracer.c が rb_tracepoint_* と
  rb_add_event_hook_with_data を使う）。multipart-post の spec_helper が `require "covered/rspec"` するので、harness は両 ruby とも
  w14shims の空の代役を読む（2026-10-26）。
- kompat に足すなら、builtins/tracepoint.c の event を C の hook にも配る形になる。

## 未: TracePoint の細部（2026-10-25、power_assert で見つけたもの）

- define_method のメソッドの b_call / b_return の method_id が nil（CRuby は :bm）。block の frame から定義したメソッドを引けない。
- `Array(nil)` の中の `nil.to_a`、`1 == :b` の中の `Symbol#==` のように、C メソッドの中から呼ぶメソッドの c_call が出ない。
- `-'a'`（文字列リテラルの -@）は CRuby では opt_str_uminus で何も出ないが、koruby は c_call -@ を出す。
- eval(str) の中で作った Proc の #binding に、その eval の中で初めて代入した局所変数が出ない（外の binding の変数は出る）。
- CRuby で C の method を prelude の Ruby で書いたもの（c_like。Enumerator#next など）の c_call / c_return は 10/28 から
  korb_dispatch_method の ISEQ の枝で出す（:c_call を追う間は KORB_TRACE_C_KIND_P が c_like をキャッシュから外す）。CRuby が
  Enumerator の fiber の中で出す `c_call :each`（path が空）はまだ出ない。
- :script_compiled の #path / #binding が nil（CRuby は String と Binding を返す）。
- メソッドの中の eval(String) の :line で #method_id / #defined_class が nil（CRuby は :m / T）。eval の frame の identity は
  label（"T#m"）しか持たず、korb_frame_home_method が NULL を返す。set_trace_func も同じ（test_settracefunc の
  test_thread_trace）。g1028x の前（71a53c73）から同じ（10/28）。
- test_settracefunc を流すと test_thread_trace の AssertionFailedError が runner の rescue を抜けてファイルごと止まることがある
  （--seed=40134 と 54506。70939952・71a53c73・5fe6a82b。-n test_thread_trace だけなら普通の失敗、ee932f11 の seed 23472 でも
  普通の失敗）。--seed=1〜3 ではファイルが 300 秒で終わらなかった。原因は未確認、10/28。
- test_thread test_vm_machine_stack_size: RUBY_THREAD_VM_STACK_SIZE を読まないので、0 / 既定 / 10 MB で再帰の深さが同じ
  （14309〜14312）。通るかは環境変数の長さで決まる運（058c4f70 は通り、5fe6a82b は落ちた）。10/28。
- CRuby が Ruby で書いている組み込み（Integer#times など、korb_trace_rb_core の表）の :call / :return を、koruby は
  :c_call / :c_return も追っているときだけ出す（C のメソッドの呼び出しを traced な経路に回すのがそのときだけ）。
  `TracePoint.new(:call)` だけだと `3.times { m }` が CRuby [:times, :m, :m, :m]、koruby [:m, :m, :m]（10/28。最初に
  「`n.times { }` で出ない」と書いたのは誤りで、:c_call を足すと出る）。
- rbs の読み込みを :call で数えると、CRuby と回数の違うメソッドがある（TypeParam#unchecked? CRuby 612 / koruby 591、
  Namespace#absolute? 35468 / 35349）。koruby の数は毎回同じだが、hook の割り当てを減らすと 602 / 35411 に動く。原因は未調査（10/28）。
- sorbet-runtime の edge_cases の 6 本は、割り当ての数が 1 であることを見る（10/27 から koruby は数えるが 0）。CRuby の 1 は
  呼び出し位置の初回に作る call cache（imemo）で、同じ位置の 2 回目は 0。合わせない。
  eval の top level の frame は名前の表を持たない（identity が即値）ので、表を持たせる手段が要る。

## 未: RubyVM::InstructionSequence#to_a に命令列が無い (2026-10-25、10/26 更新)

- koruby の ISeq は構文検査と #eval だけ。to_a の命令列には、Method / Proc の ISeq に限って、本体の静的な Regexp リテラルを
  `[:putobject, re]` として入れる（2026-10-26、net-imap の test_regexps の 45 本）。syntax_tree の Index の ISeqBackend は
  defineclass などの命令を辿るので、index_test の 22 本は空のまま。YARV の命令列は作らない方針。
- syntax_tree の node_test の 2 本は 10/27 に直した（括弧の無い def の空の params、rescue の連鎖の位置）。params のある def の
  on_params（`def m(a)` の CRuby は `)` の前の 1:7、`def m a` は改行の後の 1:8）と on_bodystmt の位置はまだ違う。

## 未: ObjectSpace.memsize_of の値が CRuby と違う (2026-10-25)

- rspec-benchmark の perform_allocation(...).bytes が CRuby の大きさ（Object 40、Array 40）を期待する。koruby は Object 32、
  Array 48。実装ごとに違う値なので合わせない。

## 未: 入力の終わりの構文エラーでの Ripper のイベント順 (2026-10-26)

- 2026-10-26 から、入力の終わりで止まる誤りでは回復した木を先に辿り、閉じていないノード（閉じの token が無いか長さ 0）の class / def /
  if / 配列などのイベントと、prism が補った `end` の kw を出さずに、最後に parse_error を出す（actionview の dependency tracker、
  syntax_tree の parser_test）。ブロックは本体を読んでいれば出す。
- CRuby（bison）は ERR の後にも回復の還元（stmts_new / stmts_add / bodystmt / program など）を出すが、koruby は出さない。
  イベントの並びは source 順ではなく翻訳器の順（入力途中の誤りの回復と同じ）。

## 記録: 誰も持っていない一時オブジェクトは、その文の途中でも回収される（precise GC） (2026-10-25)

- `IO.for_fd(File.open(IO::NULL).fileno, autoclose: false)` は、GC がちょうど引数を作る途中に走ると、fileno の後の File が回収されて fd が閉じ、
  EBADF になる（STRESS=2/3/4/6 で再現）。CRuby は保守的なスタック走査のため、文の終わりまで生きているように見える。
  hand test（io_gc_closes_fd_1021）は File を変数に持つ形に直した。実際の gem で問題になったら考える。

## 未: rb_thread_call_without_gvl / rb_nogvl が、その場で関数を呼ぶだけ（CFUNC blop が未実装） (2026-10-25)

- kompat の rb_thread_call_without_gvl は `func(d1)` を直に呼ぶ。そのため、C 拡張の blocking 呼び出し（nio4r の libev が epoll_wait を
  without_gvl で呼ぶ）の間、ほかの green thread が止まる。
  さらにスケジューラの timer signal で EINTR になり、早く戻る。nio4r の selector_spec 2 本（別 thread で `select` → `wakeup`）が、
  `[]` ではなく nil を返す。puma の reactor も同じ経路にいる。
- 設計は docs/io_design.md の「CFUNC (Phase 2)」にある。worker native thread で fn を走らせ、完了を pump の eventfd に post する。
  RUBY_UBF_IO は専用 signal の pthread_kill。fn の中の rb_thread_call_with_gvl は VM の thread に戻して走らせる仕組みが別に要る。
  thread が 1 本のときは今のまま直に呼べば費用はかからない。

## 未: String が持てるエンコーディングは 32 種類まで（それを超えると最後の枠を使い回し、古い文字列が別のエンコーディングになる） (2026-10-25)

- 文字列のエンコーディングは header の 5 bit（KORB_STR_ENC_MASK と HI_MASK、0〜2 は UTF-8 / US-ASCII / BINARY、残り 29 は名前の表）。
  表が埋まると最後の枠（overflow slot）が最新の名前に入れ替わる。その枠にいた古い文字列は別のエンコーディングを名乗る
  （korb_enc_index_for_name の「Registry full」）。
- cgi の test_cgi_escape は Encoding.list の全部で文字列を作り、define_method に持たせる。そのため IBM037 の文字列が後で
  stateless-ISO-2022-JP-KDDI を名乗り、escapeHTML が素通しし、diff の String#size が NotImplementedError になる（2 F + 2 E）。
- String の header の 16 bit は全部使っている。KorbString に 1 byte 足す（今は 32 B で、8 B 境界なので 40 B になる）か、
  capa の上位を使うか。割り当ての大きさが変わるので計測が要る。

## 未: Time の秒が double で表せない範囲 (2026-10-24、10/26 一部)

- 2026-10-26: 2**53 を超える整数秒は Time.at が @__s に正確に持ち、to_i / tv_sec / <=> / eql? はそれを読む（msgpack の timestamp96）。
  年月日（gmtime）・加減算・strftime はまだ double のまま。CRuby は Rational で持つ。

## 未: 2026-10-27 に w19 / w20 の gem のテストで見つけた差（まとめ）

- 無名モジュールへの module_eval(String) の中の定数（jira-ruby の全ファイルが落ちていた根は 10/27 に直した auth-sanitizer の方。この再現の `Ly.q` も今は 1 を返し、Module.nesting の中身だけが違う）: `Module.new.module_eval("module Ly; Q = 1;
  class << self; def q = Q; end; end")` を、モジュールのメソッドの中から呼ぶと `Ly.q` が NameError。`class << self` の中の
  メソッドの cref（Module.nesting）が呼び出し側のモジュール（A）になり、トップレベルから 2 回呼ぶと 2 回目の Ly のメソッドが
  1 回目の無名モジュールの Ly を指す（cref を名前から引き直すため）。再現は ~/ruby/var/kz/w19inv/meval6.rb。
- 定数の字句スコープを名前で引き直す系統: メソッドの中の修飾の無い読みは 10/27 からメソッドのオーナーと enclosing で引く
  （WebMock の差し替え・email_address は直った）。10/27 にクラス本体・eval で定義したメソッド・`class << self`・
  `module X` の入れ先・定数の書きにも広げた（jira-ruby）。残り: トップレベルのブロックと eval のトップレベル（FID_MAIN）の読み、
  defined?（node_defined_const。fb_off のオペランドが無い）、Module.nesting の中身（無名の名前空間で CRuby と違う）。
- `class (expr)::C`（式が基の class）を名前のある本体・メソッドの中に書くと、その本体の Module.nesting から C の段が落ちる
  （`class KzQ; class (Module.new)::C; Module.nesting; end; end` が CRuby `[#<Module>::C, KzQ]`、koruby `[KzQ]`）。メソッドの中の
  eval で同じ形の本体で取った binding も、nesting が `[KzT]`（`@@cvar` を KzT のものとして引くのは 10/28 に直した:
  名前の無い本体で直接取った binding は self を cref にする。repl_type_completor は揃った）。node_nesting / node_binding の nest は段を名前の鎖で引き直していて、その C は名前で
  引けない。トップレベルに書いたものは引ける。フレームのクラス（本体の self）から引けば直る見込み（未着手、10/27）。
- instance_eval(String) の Module.nesting に受け手の特異クラスの段が出ない（CRuby は `[Outer::Ctx, Outer::Proc1]`、koruby は
  `[Outer::Proc1]`。トップレベルで呼ぶと CRuby `[Outer::Proc1]` / koruby `[]`）。定数の探索は 10/27 に直した（sprockets）。
  class_eval(String) は受け手の名前空間（enclosing）も探す（rake の FileUtilsExt のため。CRuby は探さない）。
- eval の文字列の中で作った lambda の binding に、その文字列の局所変数は 10/27 から出る（identity に vm->eval_locals の番号）。
  残り: env の無いトップレベルの binding で eval したとき、その中のブロックの binding に外のトップレベルの変数が出ない
  （`eval("items = [1]\n->() { items }", binding).binding.local_variables` が CRuby は [:items, :b, :l, …]、koruby は [:items]。
  env の無い binding の名前は eval のフレームの自前の局所変数として写すので、外の段へ鎖が続かない）。
- public_send の別名（`alias_method :__ps, :public_send; undef_method :public_send`）は undef の後に呼べない（別名の
  trampoline が :public_send を送り直す。send / __send__ の別名は 10/27 に直した。public_send の可視性の検査は
  korb_send_impl_vis の中にあり、切り出しが要る）。
- `undef __send__` / `undef_method :object_id` / `def __send__` の「may cause serious problems」の警告に「パス:行:」が無い
  （korb_warn_serious が位置を取らない。呼び出し元は 10 か所ほど）。
- BasicObject のサブクラスの instance_methods の並び（CRuby は表の順）。
- `extend self` したモジュールが、特異クラスの祖先から重複除去で消える（mini_portile2。todo の二重 include と同じ根）。
- rspec-given（w19）の natural_assertion_spec の 1 例（CRuby だけ失敗）も同じ根: 複数行の Then ブロックの先頭 2 行
  （`FauxThen {` と `ary = nil`、まだ閉じていない）を CRuby の Ripper は [:program, [:stmts_add, [:stmts_new], nil]] に回復するので
  行の取り出しがそこで止まり "Unexpected code" になる。koruby は nil を返して閉じ括弧まで読み、例が通る（1 行だけなら両方 nil、10/28）。
- rspec-given（w19）の line_extractor_spec: `Ripper::SexpBuilder.new("  for all good men\n").parse` が CRuby は
  [:program, [:stmts_add, [:stmts_new], nil]]（for の `in` が無いエラーをその場で出して回復）、koruby は nil（prism の
  エラーのうち入力の終わりの "unexpected end-of-input" を選ぶので EOF 扱いになり、on_program まで黙る）。CRuby のエラーは
  次のトークンで "unexpected local variable or method, expecting 'do' or '{' or '('"。残りの 3 本（CRuby が落とし koruby が通る）は
  CRuby の parse.y の振る舞い。
- i18n-tasks（w19）の prism_scanner_spec / used_keys_erb_prism_spec は、CRuby 側が gemhome の prism-1.9.0（MissingNode がある）を、
  koruby が自前の prism を読む非対称（harness。CRuby 側の失敗は visit_missing_node が無いこと）。
- Ripper の位置: parser event を一律に「ノードの次のトークンの終わり」に置く版を試した（10/27、~/ruby/var/kz/pending/
  rejected_g1027p_ripper_lookahead.py）。sord の `-1` の unary は合うが、`end` / `)` で閉じるノード（CRuby は先読みせずに還元）と、
  bounds がもうトークンを指しているもの（do ブロックの呼び出し）で行き過ぎ、annotaterb の 3 ファイルが崩れたので採らない。
- Ripper のイベントの順序と lineno / column（sord・annotaterb: parser event の column は CRuby では先読みしたトークンの位置。`require 'x'` の on_command が CRuby 1:23 / koruby 1:22）、構文エラーの "expecting ..." の文言（rspec-given。yard-junk の閉じ括弧は 10/27 に直した）。
- C 拡張の rb_thread_call_without_gvl が他の thread を止める（httpi・savon のハング、既知）。statsd-instrument の UDS sink は
  送信のたびに thread が切り替わらず送信バッファが埋まって止まる（sendmsg の後に Thread.pass を入れると CRuby と同じ回数になる）。
- メソッドが返った後に外へ出た binding の `eval("yield")` / `block_given?`（`def m = binding; b = m { 5 }; b.eval("yield")`）は
  LocalJumpError / false（CRuby は 5 / true）。binding を取るときにメソッドのブロックを Proc にして env に持たせていない
  （korb_outer_trio は閉じた env では e->blk を見るが、binding の経路では入らない）。メソッドが生きている間の eval の yield は 10/27 に直した。
- `*rest` と分割代入（`|(a, b), c = …, *r|`）を伴うブロックの既定値は、まだ staged 引数の上で評価している（前の引数を読めない）。
- rspec-mocks の `receive(:key?)` のように ENV の singleton を差し替えると、ENV の特異クラスの inspect が中身を出す（CRuby は
  `#<Class:#<Object:0x…>>`）。
- statsd-instrument（w19）の uds_sink_test が koruby だけ止まる（未解決、2026-10-28）: BatchedUdsSinkTest#test_flush は
  容量 50 の SizedQueue に 100 個入れ、あふれた分を呼び手が同期で sendmsg する。CRuby では最初の同期 sendmsg の途中で
  待っていた dispatcher スレッドが動いて buffer を 1 つの packet にまとめて送る。koruby は切り替えず、SO_SNDBUF 8192
  （実 16384）が 22 個の datagram で埋まって両方のスレッドが止まる。sendmsg の後に Thread.pass を入れると test は
  通るが、UNIXSocket.pair / Socket.new + connect の単純な再現（Queue#push の直後の send・sendmsg・write）では CRuby も
  切り替えないので、その手は CRuby と違う順序を作る（入れなかった。~/ruby/var/kz/pending/rejected_g1028h_sock_send_pass.py）。
  socket を push の後に作ると CRuby は socket の生成・connect か直後の sendmsg の途中で切り替わり、どちらになるかは回ごとに
  違う（3 回中 2 回が生成の途中）。GVL を手放す syscall で、起こされたスレッドが GVL を待ち始めていれば渡る、という時機の
  問題に見えるが確かめていない（trials/2026-09-19-gem-dropin/tmp/dbg/sy4.rb・sy5.rb）。
- harness: pkg-config / mini_portile2 の RbConfig::MAKEFILE_CONFIG は 10/28 から KORUBY_PREFIX の側に無ければ koruby 自身の root の
  ものを読む。jaro_winkler の kompat .so は 10/28 に build（~/ruby/var/kz/kompat_build/jaro_winkler-w19）。racc/cparse.kompat.so は
  build_stdlib_fb.sh が stdlib_fb に張る（brakeman・rkelly-remix）。activesupport の backtrace_cleaner_test・activejob の logging_test は
  gemhome_k/gems が gemhome/gems への symlink なので、koruby の Gem.path（gemhome_k）が minitest の実パスを覆わない（未対処）。
  minitest-retry の子プロセスに w14shims が効かない件は 10/28 に
  w19_gems.tsv の行に -rw14_child_rubyopt を足して揃えた（子は本物の debug gem を読み、koruby は debug.so を読めない）。
- debug gem（CRuby 同梱、1.11.1）の debug.so を koruby 用（kompat）に build できない: rb_debug_inspector_*（open・
  backtrace_locations・frame_{self,binding,class,iseq}_get）と rb_make_backtrace が無く、iseq_collector.c は RBASIC と T_IMEMO で
  iseq を集める（10/28、~/ruby/var/kz/kompat_build/debug-1.11.1）。irb（w14）の test_debugger_integration 27 本と test_history の
  4 本が koruby だけ落ちるのはこれ（10/28 に run_w14.sh が CRuby の gems dir を古い ABI 名 4.1.0+4 で探していたのを直して、
  同梱の debug が見えるようになって出た）。debug gem は Ruby の側でも RubyVM::InstructionSequence を前提にする（breakpoint.rb・
  source_repository.rb、:script_compiled の tp.instruction_sequence）ので、debug.so を作っても動かない。設計上の対象外。
- Ruby::Box（CRuby 4.0 の実験機能、RUBY_BOX=1）が無い。irb の test_irb test_context_mode_ruby_box が koruby だけ落ちる（10/28）。
- CRuby master では Class.new・String.new・Array.new・IO.new ほかが特異メソッド（`Class.method(:new).owner` が `#<Class:Class>`、
  unbind した Class.new を別のクラスに bind すると TypeError）。koruby は Class#new。xmlrpc の test_client は CRuby だけが 18 errors（10/28）。
- 合わせないもの（10/28 の gem の残りの切り分け、trials/2026-10-28-gem-residual/NOTES.md）: Module#constants・public_instance_methods の
  並び（CRuby は id_table の順。geocoder の test_order :random、hexapdf）、Ripper の誤り回復と parse.y の先読み位置（koruby の Ripper は
  Prism::Translation::Ripper。rspec-given の line_extractor、sord が YARD の `-1,` を補う）、Onigmo の内部 API を使う C 拡張
  （regexp_property_values → client_side_validations）、捨てた `IO.new(fd)` の GC での close が再利用済みの fd を閉じる時機（subprocess）。
- 設計上合わせないもの: 割り当ての正確な数（minitest-gcstats の 0 / 3、dogstatsd-ruby の allocation_spec は 16 までのところ
  27。GC.stat(:total_allocated_objects) は 10/27 から数え、
  10/28 から中身の領域を数えない。dogstatsd-ruby は 10/28 に揃った）。CRuby は $~ の MatchData を、Ruby から触られていない
  間は次の照合で使い回す（`=~` が 0 個、`"a:b".gsub(":", "_")` を 10 回で 11 個）が、koruby は照合ごとに作る（10 回で 20 個）、ObjectSpace.memsize_of（benchmark-malloc）、
  GC の停止が性能比の窓に入る（rack-app）。CRuby が見逃すデッドロック: 主スレッドが Queue#pop / CV#wait で眠ったあとで
  他のスレッドが全部終わると、CRuby（3.1〜4.1 で同じ）は fatal を出さずに止まったままになる（`Thread.new { sleep 0.1 };
  Queue.new.pop`）。koruby は fatal "No live threads left" を出す。sequel の migration_spec は CRuby が timeout で 51 例、koruby は
  91 例を回し切る（10/27 に確かめた）。止まったままに合わせる価値はないので合わせない。
- C から出す警告で呼ばれる Warning.warn の中の `caller` が空（warning gem の :backtrace、test_warning の 2 件）。`def` の再定義と
  未初期化の gvar の読みは 10/27 に直した。残り: parse 時に node_attr になる `attr_accessor :a` の再定義（`Module#attr_accessor` の
  フレームがそもそも無いので、method_added の caller にも出ない）。
- finalizer は 10/27 から GC の後に走る。走らせる点は GC.start・スレッドの配送点・終了時だけで、割り当てで起きた GC の後に
  配送点の無いループを回っている間は走らない（CRuby は postponed job で次の割り込み検査の点）。IO の finalizer（GC で回収された
  IO が fd を閉じる。test_io の test_autoclose_true_closed_by_finalizer）は別の経路でまだ無い。
- ruby-hl7（w20）: instance_exec の中で作ったブロックが外へ出ると definee を失う。`eval("def m…", blk.binding)` が特異クラスに
  入らない（`o.instance_exec { binding }` の束縛も同じ）、`pr = o.instance_exec { proc { def zz; end } }; pr.call` の def が
  どこにも入らない。Proc / Binding が作られたときの definee を持っていない（eval_cref は eval の中だけ）。
- TracePoint の :raise: C のメソッドが投げた例外は :c_call / :c_return を追っているときだけ出す（:raise だけを追うときは出ない。
  korb_raise から Ruby の hook を呼べないため）。その :raise の method_id は呼んだ側（CRuby は C のメソッド名 :fetch など）。
  Kernel#raise の中の c_call :exception / :initialize / :backtrace も出ない。
- CRuby の test/ruby/test_settracefunc.rb を通しで走らせると test_define_method_on_exception で止まる（master / dev とも、10/27）。
  `-n "/#(test_remove_in_trace|test_define_method_on_exception)$/" --seed=1` の 2 本で再現し、CPU 100% で traced な C 呼び出し
  （korb_dispatch_cfunc_traced → korb_trace_rb_core_p）を回り続ける。test_remove_in_trace は hook の中で set_trace_func(nil) を
  呼ぶ。単体のスクリプトに切り出すと再現しない。
- Thread の report_on_exception の表示に prelude のフレームが利用者のファイル名・大きな行番号で出る
  （`ra.rb:13119:in 'BasicObject#instance_exec'`。CRuby はブロックの行だけ）。
- `Zlib::Inflate.inflate("xx")` の文言が "data error"（CRuby は zlib の msg: "incorrect header check"）。
- C 拡張の代わりに Ruby で書いた lib/ruby/*.rb（zlib・date ほか）の中から出た例外の backtrace に、その .rb の私的なフレーム
  （`zlib.rb:169:in 'Zlib::ZStream#__run'`…）が並ぶ。CRuby は C のメソッド 1 段（呼び手の file:line に 'Zlib::Inflate.inflate'）。
- client_side_validations（w20）: regexp_property_values の C 拡張が koruby に無く、Ruby の代替が range_compressor gem を
  require して LoadError（harness）。rails_best_practices（w20）の route_prepare の 2 件は、構文の誤った routes.rb を Ripper に
  渡すときの部分木（Ripper の穴）。
- method_missing で答える Method を #unbind すると missing が落ち、#inspect に `(*)` が付かない。
- Enumerator::Lazy#inspect の残り（backports の test_inspect は 10/28 に揃った）: `[1].lazy.each_with_index` が CRuby
  `…:each_with_index(0)>`、koruby `…:with_index(0)>`。`[1].lazy.eager` が CRuby `#<Enumerator: #<Enumerator::Lazy: [1]>:each>`。
  独自の Enumerable の `each_slice(1)`（ブロック無し）が CRuby `#<Enumerator: FOO:each_slice(1)>`、koruby は generator の形。
- savon（w19）の number_conversion_example_spec の `uninitialized constant HTTPClient::WWWAuth::BasicAuth` は、スレッドではなく
  WebMock の HTTPClient の差し替え（10/27 に直した）。
- rkelly-remix（w19）の 3 件は harness: koruby の GEM_PATH が CRuby の gemhome の racc 1.8.1 を先に取り、その cparse は koruby で
  読めないので pure Ruby の racc で動く。rkelly の文法は pure Ruby の racc の誤り回復で ASI が効かず、CRuby でも
  `Racc_No_Extensions = true` にすると同じく nil を返す（koruby の root/ の racc は cparse.kompat.so を持つ）。
  brakeman（w18）の test/tests/file_parser.rb の test_parse_error_shows_newer_failure も同じ: test の中では gemhome の
  racc 1.8.1 の `require "racc/cparse"` が CRuby 用の cparse.so で LoadError になり pure Ruby の racc が走って、EOF の値が
  CRuby の "$" でなく nil（tmp/dbg/rpdbg.rb で on_error を覗いた、10/28）。単体のスクリプトでは root/ の cparse.kompat.so を
  読んで "$" になる。10/26 の w18 では一致していて、何が変わったかは調べていない。
- subprocess（w20）の test_0020 が koruby だけ "someone closed our self-pipe!"（test_0026 の子の漏れはその巻き添え）。
  test_0006 が Tempfile の fd を `:stdout => tmp.fileno` で渡し、lib が `IO.new(fd)` を作るので同じ fd 4 を 2 つの IO が持つ。
  strace（tmp/dbg/kstrace.sh、10/28）: test_0020 の途中の GC で IO.new の方が close(4)、直後の IO.pipe が [3, 4] を取り、
  あとで走る Tempfile の finalizer（Ruby の proc）が close(4) で self-pipe の書き口を閉じる。テストの側の二重所有で、
  当たるかは GC と finalizer の時機による。CRuby は毎 test 後に GC.start を挟んでも当たらない（GC.start が finalizer まで
  走らせるからか、未確認）。test_0006 と test_0020 の 2 本だけで 3 回とも再現する。
- StringIO#read_nonblock / IO#read_nonblock の後、spawn で O_NONBLOCK を外したパイプに CRuby はまた O_NONBLOCK を付ける
  （koruby は付けない。表に出る差は fcntl で読んだときだけ）。

## 未: 2026-10-26 に gem のテストで見つけた差（まとめ）

- Ruby::Box（RUBY_BOX=1、CRuby 4.0 の実験機能）が無い。irb の test_context_mode_ruby_box（context mode 5）。組み込みクラスのメソッド表を
  box ごとに分ける必要がある。
- ivar の代入で例外になったとき（FrozenError、ENV の Ractor::IsolationError）、backtrace のそのフレームに行番号が無い。node_ivar_set が
  行を持たない。
- `Class.method(:new)` の owner が Class（CRuby は `#<Class:Class>` の特異メソッドで、別のクラスに bind すると TypeError）。
  Class.singleton_methods(false) も CRuby は [:allocate, :new]。xmlrpc の test_client は CRuby だけ 18 errors。
- main 以外のオブジェクトのメソッドの中の `private`（引数なし）が警告だけで通る（CRuby は NameError）。Object.new.respond_to?(:private, true)
  も true（CRuby は false）。2026-10-26 に一覧（instance_methods など）からは外した。
- module_exec / class_exec の中で作ったブロックを後で instance_exec すると、@@ が作ったときの self のクラスで引ける（CRuby は
  字句的にトップレベルなので RuntimeError）。rspec の after(:all) の @@（rspec-retry の retry_spec は CRuby だけ 3 F + 1 error）。
  Proc に作ったときの cvar の cref を持たせる必要がある。
- C 拡張から見た型: CRuby で T_DATA の Date / StringIO などが、koruby では T_OBJECT（BigDecimal と Time / Encoding だけ T_DATA に合わせた）。
- prism の default gem: 10/26 に root/ が内蔵の prism（Prism::VERSION = 2.0.0.rc1、files は内蔵の全ファイル）を default gem として登録し、
  `gem "irb"`・rubocop-ast など prism に依存する gem が activate できるようになった。残り: `~> 1.0` で縛る gem（repl_type_completor）は
  2.0.0.rc1 が条件を満たさず activate できない。版を指定しない `gem "prism"` は正式版を優先して root の bundled gem の 1.9.0 を選ぶ
  （読まれるのは内蔵の prism なので動作は同じ）。harness はまだ koruby にだけ prism の gemspec を抜いた gemhome_k を見せている。
  そのため Gem.path の実パスが CRuby と違い、ActiveSupport の BacktraceCleaner の gem silencer が minitest の行を消さない
  （AS の backtrace_cleaner_test 2 本、activejob の logging_test 1 本。harness の非対称）。
- builtin_subclass_hash_eql_caseeq（hand test）の 7 行目 `{M.new([]) => 1}.key?([])` は、CRuby でも `[].hash`（プロセスごとの seed）の
  下位 8 bit が 42 と一致した回だけ true になる（ar_table の hint の一致で eql? が呼ばれる）。10/26 の stress3-76 で CRuby 側が true を出して差になった。
  テストの方を seed に依らない形に直す。
- signal_default_raise_while_blocked（hand test）が GC STRESS=3 で 8 本同時に走らせると毎回 CRuby と違う（TERM の rescue が出ない）。10/26 時点の版と 24bee0d6 の両方で同じ。単独では一致する。
- 対象外: hexapdf の test_type は CRuby の Module#constants の順（id_table の内部順）に依存して CRuby だけ失敗する。koruby は登録順。

## 対象外として記録 (2026-10-24、w18 / corpus131)

- rake-compiler の extensiontask_spec（14）: koruby の `RbConfig::CONFIG["DLEXT"]` は C 拡張を区別するための "kompat.so"。spec は
  DLEXT から名前を作り、lib は linux で "so" を決め打ちする。
- memory_profiler（5 ファイル）: 割り当ての追跡は動くが、koruby の erb / strscan が Ruby で書かれているので集計の行が CRuby と違う。
- covered 0.30（multipart-post の spec_helper）: 連れてくる ruby-coverage は rb_add_event_hook2 の raw 引数と ISeq を直接使う C 拡張。
- AS の backtrace_cleaner_test（2）: ハーネスの koruby 側 GEM_HOME（prism を抜いた gemhome_k）に -I で読む minitest が入らず、
  gem の行として消されない。
- CRuby だけが落ちるもの: airbrussh console_test・capistrano の 2 本（mocha の `ENV.stubs` が Ractor::IsolationError）、geocoder の pelias、
  rspec-retry、rspec-mocks の receive_spec の 1 例（`respond_to?` を stub したときの再帰）、oj の test_object の 2 errors、
  irb の test_raise_exception・test_option・test_workspace（子の ruby で `require "prism"` が LoadError。test-unit-ruby-core の
  assert_in_out_err は子を既定で --disable=gems で起こし、この CRuby master の install は lib/ruby/4.1.0+6/ に prism.rb を
  持たない。`ruby --disable-gems -e 'require "prism"'` も LoadError。koruby は自前の prism を読む。ハーネスの非対称、10/28）、
  graphql（w14）の ractor_shareable_spec（CRuby master が context.rb:98 で `[BUG] rb_objspace_reachable_objects_from_local:
  set is owned by another Ractor`、10/28）、actionpack（w18）の render_template_test の
  test_rendering_a_template_with_error_properly_excerts_the_code（CRuby は "500 error fixture" を返す。原因は未確認、10/28）、
  rspec-benchmark の perform_linear_spec の 1 例（時間を測る。10/28 の 1 回だけ CRuby が落ちた）。
- 両側で揺れるもの: activerecord の timestamp_test の assertions の数（85 / 86 が CRuby・koruby のどちらにも出る、10/28）。
- CRuby だけが skip するもの: minitest-power_assert の test_power_assert_failed。ファイルを通しで走らせると CRuby の power_assert の
  メッセージに `.class` の値（String / Array）が出ず、test が `skip if RUBY_VERSION >= '3.4'`（power_assert issue #53）に入る。
  単独で走らせると CRuby も全部出す。koruby はどちらでも全部出すので skip せず、数が 16 / 22 assertions・1 skip で食い違う（10/27）。

## 未: test_settracefunc がシードによってファイルごと止まる (2026-10-24)

- `tool/test/runner.rb test/ruby/test_settracefunc.rb --seed=N` で、N=1, 2, 4, 63517 は途中で AssertionFailedError（[Bug #18031] のテストの
  `<[:tp2, :tp1]> expected but was <[]>`）が run_test の外に抜けて止まる。N=3 は最後まで走る（39 failures）。整理前の 3f1da1d1 でも同じ。
  test/ruby の一括では、通るシードに当たったときだけ数が出る（38 / 39 の差もシード次第）。

## 未: 小さい Hash の探索で、入っているオブジェクトのキーの #hash を呼ぶ (2026-10-24)

- CRuby は挿入時の hash を保存していて、探索で入っているキーの #hash は呼ばない。koruby は 16 件未満の Hash（khints が無い）では、
  ユーザ定義の #hash のキーを探すときに、入っている各オブジェクトのキーの #hash を呼んで比べる（副作用の回数だけが違う）。
  入っている組み込みのキー（String など）は 10/24 から C で hash を求めて比べ、hash が違えば #eql? を呼ばない（countries）。

## 未: for のループに割り込み点が無い (2026-10-24)

- node_while は `korb_loop_yield` で green thread に譲るが、node_for（Range / Array の両方のループ）には無い。for の中で回り続けると
  他の Thread が動かない。足すと速い経路に検査が 1 つ増えるので、計測してから（trials/2026-10-24-nodedef-cleanup）。

## 未: Ripper の event 順と構文エラーの残り (2026-10-23)

- CRuby の LALR の先読みで決まる順がまだ違う: 多重代入の `,`（CRuby は mlhs_new より前）、`"a": v` の dyna_symbol
  （CRuby は値の後まで遅らせる）、引数の args_new、stmts_new の位置。syntax_tree の formatting の残り 1（`not ()`）と
  node_test 2（コメントの位置・rescue の終わり）、parser_test 1（`foo do 1` で CRuby は誤り回復で on_do_block を先に出す）。
- 入力の終わりでの構文エラー: CRuby はそれまでに閉じた def などの event を出す（koruby は何も出さない）。
- 構文エラーの "expecting" は主な形だけ写している: `a = )` / `1 = 2` の expecting end-of-input の有無、`def f` /
  `if x` の "expecting '\n' or ';'" 系は違う。

## 未: $~ 以外の MatchData と、<< の後の MatchData#string (2026-10-23)

- 書き換えの前に複製を持たせるのは $~ だけ（KORB_STR_MODIFY）。変数に取っておいた古い MatchData（後で別の照合が $~ を
  置き換えた）は書き換えた後の文字列を読む（切り出しは長さで抑えるので壊れはしない）。<< / concat / append_as_bytes は
  速い経路なので見ていない: キャプチャは変わらないが #string / #post_match に足した分が出る。CRuby は共有の凍った複製。

## 未（性能）: アルゴリズムの穴（計算量のサーベイ、2026-11-17、手元）
280 の操作を N と 4N で CRuby（master）と比べた（trials/2026-11-17-koruby-complexity-survey、`src/cases.rb`・`logs/survey1.tsv`、
時間切れの 16 本は N/20 で `logs/survey2-scale20.tsv`、原因の見当は `logs/probe1-*.txt`）。「伸び」は t(4N)/t(N)（線形 ~4、二乗 ~16）。
直し方は CRuby に合わせなくてよい（user 11/17「もっと目が覚めるいい方法があればそっちでもいい」）。案は未計測。

**A. koruby だけ二乗（CRuby は線形）— 普通のプログラムが踏む**
- （11/17 に対処、5e8b60943 ARYDEQUE、sp4 の時間は未計測）Array#shift / shift(n)（伸び 16、1 万で CRuby の 230〜340 倍）、unshift（16、107 倍）、それを使う Queue（Thread::Queue の
  fill → drain 81 倍）。毎回残りを詰め直している。9/28 に「items ヘッダに先頭のずれ」で O(1) にしたが全配列アクセスに税が乗って
  却下（ideas/rejected/koruby-array-shift-items-offset）。今は ARYSHARE の VIEW（`items_priv` が payload の途中を指し、payload は
  最初のインライン語、GC がずれを保って付け替える）があるので、持ち主のままの VIEW で shift は `items_priv` を進めて capa を 1 減らす
  だけにできる（読み出しに税なし、COW 印は付けない）。前に空きを持てば unshift も O(1) の両端キュー（CRuby より良い:
  CRuby の unshift は共有を作り直すことがある）。容量が尽きたら今の伸ばす処理が詰め直すので、ならして O(1)。
- （11/17 に対処、c6b0f2419: 開番地の表 / korb_hset）Array#uniq（Integer の要素でも 16、116 倍）・uniq の String（17.5、4N で 514 倍）。自前の重複除去。Hash（kindex）で数えれば線形。
- （11/17 に対処、37e6134d3: korb_key_indexable に Float / Bignum、値の hash。h[Float::NAN] が nil だった前からの不具合も）Hash の Float の鍵・Bignum の鍵（伸び 16、2 万件を引くのに 1.86 s / 6.79 s、CRuby 0.001 s）。#hash の値は散っているので、
  Class の鍵と同じく索引を使わず線形探索に回っていると見ている（未確認）。Float は flonum なので値の bit で索引に載せられるはず。
- Hash#delete を末尾から（2 万件で 0.77 s、先頭からは 0.0006 s）と真ん中から（既知、下の節）。Set#delete も同じ（124 倍）。
  削除は詰め直しなので、墓標（pair を回すループが飛ばす印）か、索引の整数を直さずに済む並びにする。
  11/17 調べ: 対の並びに直に触る所が約 370 か所（korb_hash_pairs と h->len）あり、穴を空けると全部に飛ばす確かめが要る
  （速い道に分岐を足すことになる）。末尾を消すと前の対を全部 1 つ後ろへずらし（idx 個）、索引も全部見直す（容量ぶん）。
  案: 末尾の削除だけ（len-1）は対を動かさず、索引の 1 項目を「鍵が UNDEF の位置」を指す墓標にして消す（数を持って作り直しを決める）。
- String#[i]（ASCII の文字列でも伸び 15、2.5 万で 20 倍）。`ascii_only?` を先に呼んでも変わらないので、ASCII の印ではなく
  添字までのたどり方（未確認）。String#[]= を添字で回す（16、65 倍）、String#index(pat, pos) を pos を進めて回す（16、101 倍）も
  同じ根と見ている。koruby の文字列は 7bit かどうかを覚えていない（`korb_str_ascii_only_p` は毎回全バイトを見る、11/17 確認）。
  案: CRuby の coderange と同じ 4 状態（未知 / 7bit / VALID / BROKEN）をヘッダの flag に持ち、書き換えで未知に戻す。7bit なら添字は O(1)。
  UTF-8 は CRuby と同じく先頭からたどる（CRuby も伸び 15.5）が、CRuby の UTF-8 専用の道（string.c の `str_utf8_nth` / `enc_strlen`:
  VALID かつ UTF-8 のとき、続きのバイトでない数を 1 語ずつ popcount で数える `count_utf8_lead_bytes_with_word`）を真似る。
  koruby にはこの道が無い（11/17 確認）。VALID の印が前提なので coderange が先。
  文字列ごとに文字→バイトの索引を持つ案は、メモリと書き換えのたびの無効化が重いので採らない（user 11/17「さすがに too much」）。
  11/17 調べ: korb_utf8_step_fwd は既に ASCII の続きを 8 バイトずつ飛ばす（korb_ascii_span / prefix）ので、残りは O(i) そのもの。
  O(1) には coderange が要る。文字列のバイトに触る所が 813 か所、ヘッダの flag は encoding の bit でほぼ埋まっている
  （capa_enc の上位 bit を使うなら capa の上限が下がる）。書き換えの経路を洗い出してから入れる。
- （11/17 に対処、3b70d04c7: 先頭の非 /m `.*` は開始を c->pos と改行の直後だけ。5 万字で 8.37 s → 0.0008 s）Regexp `/.*x/` が x の無い長い行で二乗（2 万で 0.75 s、CRuby 0）。astrogre に「必ず含む文字列」の事前検査が無い
  （`/x/` は速い）。Onigmo の exact / map 最適化に当たるもの。
- （11/17 に対処、cc8106f19: 道の確かめを長さが 2 の冪のときだけ）Array#flatten の深い入れ子（深さ 2 万で 14 倍、伸び 15）。再帰の検査が深さに比例していると見ている（未確認）。
- （11/17 に対処、58ba633d1: Knuth の形、2 万項 15.48 s → 0.62 s、CRuby 1.38 s）Rational の和（伸び 26、CRuby 10.8）: Bignum の乗算・gcd の算法の差と見ている（未確認。CRuby は GMP / Karatsuba）。
- instance_variable_set で ivar を 1 つずつ増やす（伸び 13、CRuby 4.7）。読み出しは数に依らない（4000 個で最初も最後も同じ）ので、
  追加のたびに表を作り直していると見ている（未確認）。
  11/17 調べ: 違った。新しい ivar の「まだ無い」の確かめ（korb_shape_index_cached が外れたとき）が shape の鎖を根までたどる
  （korb_shape_index、O(ivar 数)）。値の配列は倍々で伸ばしている。CRuby のように先祖の索引（永続の木）を持つなら直る。
  1 つの object に何千も足すときだけなので後回し（4N で CRuby の 8 倍）。
- （11/17 に対処、c6b0f2419: 写さずに mpz_sizeinbase）Bignum#bit_length が大きさに比例（64k bit と 256k bit で 4 倍、CRuby は一定）。

**B. 線形どうしだが桁が違う（10 倍以上、4N で）**
- Array#dup（10 万要素で 430 倍）: CRuby は共有（O(1)）、koruby は写す。ARYSHARE の切り出しは共有するので dup も同じ道に乗せられる。
- String =~（短い照合を長い文字列に、28 倍）: 照合のたびに全体を検査（下の「korb_re_run の UTF-8 検査」の節。coderange の
  キャッシュが無い）。
- Array#min(k)（41 倍）、String#count（42 倍）、Array#uniq { }（39 倍）、String#casecmp?（22 倍）、inject(:+)（16 倍）、
  UTF-8 の String#length（15 倍）、UTF-8 の String#index（13 倍）。算法は同じで実装の定数（Ruby で書いた本体・1 文字ずつ）。

**C. 互換の不具合（サーベイで見つけた）**
- （11/17 に対処、a40728fd3: 固定の 48 段をやめ C のスタックとスロットの残りで止める）入れ子が 50 段を超える配列の to_s / inspect が途中を `[...]` にする（CRuby は全部出す。`[...]` は自分を含むときだけ）。

- `=~` と `\K`: `"abc" =~ /b\Kc/` が CRuby 1（\K の前の開始位置）、koruby 2（$~.begin(0) と同じ）。11/17 に regex_dotstar_check.rb で見つけた。
- Array#delete_at(0) も 1 つずつ詰めていた（サーベイで打ち切り）→ 11/17 に ARYDEQUE で O(1)（c6b0f2419）。

**koruby のほうが良いもの（参考）**: Array#delete（CRuby は 8 万で 20 s を超える二乗、koruby は線形）、$LOADED_FEATURES の
include?（同じ）、深い再帰（CRuby は 2 万段で SystemStackError）。

関係する既知の節: 「Hash の O(n²)」（Class の鍵・型の混ざった鍵・真ん中の delete）、UTF-16 の Regexp の decode キャッシュ（O(n²) の CSV）、
korb_re_run の UTF-8 検査（coderange が無い）、MatchData の共有（gsub が二乗になりうる）、pin の登録がソート配列への挿入。

## 未（性能）: Hash の O(n²) (2026-10-21 計測、手元・参考)
- （10/21 に対処）#hash / #eql? が Kernel のままのオブジェクトのキー: 16 件以上の Hash では #hash を hint にして kindex で引く。
  残り: Class のキー（Hash#[] の速い経路が CTX なしの線形探索に直行する。条件を足すと全キーの経路が伸びる）、
  キーの型が混ざった Hash（String と並ぶと kindex が作れない）、Array#uniq（自前の重複除去。2 万で 0.39 s、CRuby 0.003 s）。
- （10/21 に対処）Hash#shift は O(1)（先頭の off）。残り: 真ん中の #delete は O(n) のまま（前の部分をずらして索引の整数を
  直す。4 万で 89 µs/回、CRuby 0.24 µs）。pair の墓標にすると pair を回す全ループ（321 か所）に触る。key hints を持つ Hash
  （Ruby 定義の #hash の鍵）は shift も従来の詰め直しで O(n)。off の足し算の費用（手元の microbench で命令 +0.72%）は sp4 の ruby-bench 5 本の実時間では見えない（10/22、旧版どうしの差 ~1% の中。
  trials/2026-10-21-hash-shift-off）。同じ木での cycles 比較は未。
  （ObjectSpace の finalizer の表はこの 2 つを避けて identity Hash + まとめて取り出すようにした。test_objectspace の test_finalizer）

## 要計測: `$_` をフレーム局所にした費用 (2026-10-21)
`$_` を `$~` と同じ退避（korb_bref_push / pop）に載せた。`$_` を使わないメソッドでは bref_base のビットを 1 回見るだけのはず
だが、未計測。手元の下見（正規表現を使うメソッドを 300 万回呼ぶ、命令数）は wt-rspec と wt-cqgap という別の木どうしで
比べてしまい、+0.5% と出たものの astrogre / koruby_regex のビルド差が混ざっている（profile の関数の並びが違った）。
同じ木の前後で、sp4 の ruby-bench（正規表現の多いもの）で確かめる。

## 未: 外側の変数を読まないブロックの Proc 同士が == にならない (2026-10-20)
`def m(&b) = [m0(&b), m0(&b)]` に `{}` を渡すと、CRuby では別オブジェクトだが == は真（同じブロック・同じ呼び出しの env）。
koruby は cap_depth 0 のブロックを Proc にするたびに識別用の KorbEnv を新しく作るので、env のポインタが違い偽になる。
env の (loc, id) で比べる案は試して取り下げた: 同じメソッドを 2 回呼ぶと frame の番地が同じになり、
core/proc/equal_value_spec の「別の呼び出しなら偽」を落とす。呼び出しごとの一意な印が frame に要る。test_proc の test_eq。
逆向きの差も同じ根（10/21 確認）: `Array.new(1000) { capture { :foo } }` の Proc が全部 == で hash も 1 種類（CRuby は 1000）。
外のブロックのフレームが毎回同じ番地なので、&block で受けた Proc の env（生のフレーム）が揃う。test_proc の test_hash_uniqueness。
印は呼び出しごとに 1 store 増えるので sp4 で測ってから。

## 未: 変数経由の self に private が呼べる (2026-10-20)
`o = self; o.priv` / `recv = self; recv.using M` が通る（CRuby は文法上の `self.` だけ許す）。
送信サイトは呼び手の self を渡し、可視性検査は `recv != caller_self` で見ているので、値が同じなら通ってしまう。
直すには受け手が `self` ノードかどうかをサイトに持たせる（node_send 系の全サイト。SD のホットパスに触るので計測つき）。
test_refinement の test_main_using_is_private。

## 未: 自分の `binding` に eval した `using` が、その後の自分のコードに効かない (2026-11-05)
`eval("using M", binding)`（top-level で）の後の同じ top-level の `1 + 2` に、CRuby は M を効かせる（binding の cref が
その scope と同じもの）。koruby は eval の中の using を binding に書き戻すだけで、eval の後で呼び出し元の
c->refinements を元に戻すので効かない。11/05 まではこの書き換えが eval の外へ漏れていて（関係のないコードにまで効き、
test_refinement の後の test/unit の集計が "overridden" + 4 で落ちた）、それで偶然合っていた。直すには、binding のフレームが
eval を呼んだフレーム自身かを判定する（t/hand/eval_binding_using_scope_1105.rb の最後の行）。

## 未: Method#super_method / Kernel#method / instance_method が refinement を見ない (2026-10-20)
super 本体（korb_super_find_slow）は 10/20 に CRuby の規則（super を書いたメソッドのスコープで有効な refinement を、
探索で通る各クラスについて調べる。同じ対象の refinement は using の新しい順に連なり、最後に対象そのもの）に合わせた。
Method オブジェクトの側（builtins/symbol.c の korb_m_meth_super_method、`o.method(:m)` の owner）は独自の探索のままで、
refinement の連なりも出現位置（mro_occ）も持たない。test_refinement の super_method 系 13 件
（Feature #22309 と、その後の 2026-09 の一連の修正で増えたテスト）。

## 未: astrogre のキャプチャ数の上限が 256 (2026-10-20)
`Regexp.new("(a*)" * 10_000)` が RegexpError（Onigmo は 32767）。context.h / parse.h の固定長配列
（starts / ends / valid / open_cnt / cap_lvl）なので、可変長にするには一致の状態の持ち方から変える。
test_string の test_start_with_timeout_memory_leak。

## 未: 子プロセスを待つ signalfd が test の「漏れた fd」に出る (2026-10-20)
最初の子プロセスを待つときに signalfd を作るので、tool/test の fd 漏れ検査がその test で `[signalfd]` を報告する
（失敗にはならない）。起動時に作るか、CRuby の timer thread の fd と同じく検査対象から外れる番号に置く。

## 未: テスト用 C 拡張 -test-/string の半分が作れない (2026-10-20、10/21 に中身を確認)
capacity.c cstr.c fstring.c normalize.c は CRuby の内部ヘッダ（internal.h / internal/string.h / internal/file.h）、
rb_str_dup.c は RString の内部（RSTRING_NOEMBED・RUBY_ELTS_SHARED）を使うので Track A では組めない。test_string の
capacity / cstr_term 系 4 件はこちら。公開 API で足りないのは NUM2LEN / rb_len_t（ellipsize・modify・new・set_len）、
rb_str_ellipsize、rb_define_dummy_encoding、rb_str_conv_enc_opts、ruby_qsort で、使うのは test/-ext- のテストだけ
（実際の gem で見たことはない）。

## 未: UTF8-MAC の合成・分解 (2026-10-20、10/22 に他は対処)
UTF8-MAC は UTF-8 の別名で、NFD との合成・分解の表が無い（test_transcode の残り 1 件）。unicode_normalize では代えられない:
CRuby の UTF8-MAC は HFS+ の除外と古い表で、NFD と違うコードポイントが 1,128（U+0390・U+1F71・U+2000〜 など）、NFC と違う合成が 92。
CRuby に全コードポイントを変換させて、分解の表（cp → 列）と 2 つずつの合成の表（(a, b) → c）を作る必要がある。EUC-JIS-2004 の「1 つのバイト列が
2 文字（基底 + 結合文字）」の行も表に入れていない（1 文字の行だけ）。

## 未: include / prepend の組み合わせで MRO が CRuby と違う (2026-10-20)
CRuby は include / prepend の時点で iclass の鎖を確定し、既に鎖にあるモジュールは入れない。koruby は毎回 included / prepended
の一覧から線形化し直すので、(1) prepend したモジュールが include しているモジュールが落ちる
（`m1.include m0; sc.include m1; sc.prepend m; sc.prepend m1` で m1 の後の m0 が無い）、(2) include 先で prepend を持つ
モジュールが重複する（test_module の test_include_with_prepend: `[:p, :a, :s, :q, :q, :p, :r, :c]`）。
test_module の test_prepend_after_include / test_include_with_prepend。
10/23 の切り分け: (2) の q の 2 つは、どちらも r の prepend の一覧から来た同じ iclass（s の展開と、a の平らな include の一覧の r
の展開）。korb_mro_dedup は prepend の要素を一律に除外するので落ちない。prepend 元を要素ごとに持てば、同じ元の重複は落とせる
（`prepend M` と include された M は元が違うので両方残り、`M, B, A, M` は変わらない）。p の 2 つ目は、CRuby では a に s を
include した時点で p が既に祖先（a の prepend）にあるので入らない、という順番依存で、構造だけからは決まらない。

## 未: fstring プールが弱参照でない (2026-10-20)
vm->fstr_vals は増える一方（GC で消えない）。CRuby の Hash#[]= は素の String キーを fstring にする
（test_hash の test_ASET_fstring_key / NEWHASH_fstring_key）が、koruby で同じことをするとキーの数だけプールが育つ。
プールを弱参照にしてからキーを入れる。

## 未: 2026-10-20 に見つけた小さな差（まとめ）
- koruby の標準ライブラリ（lib/erb.rb など）は $LOAD_PATH に木の lib/ そのままで載るので、backtrace のパスが `/lib/ruby/<ver>/` の
  形にならない。rspec の既定の backtrace の除外（`/lib\d*\/ruby\//`）にかからず、ERB#result の段が CRuby より多く出る
  （rspec-core の documentation / progress formatter の spec 2 本）。root/lib/ruby/<ver>/ に lib を載せて $LOAD_PATH をそちらに
  するのが筋だが、AOT の profile の key がパスを含むので要計測（10/22）。
- Ripper（prism の翻訳器）のイベントの順序と位置: 10/22 に、省かれた scanner event（sp / semicolon / comma / nl / ignored_nl /
  comment / embdoc）を Ripper.lex から CRuby の字句の順（heredoc の本文は開始の直後）で補い、while / until / rescue 修飾の
  キーワードを本文の後に出すようにした（stdlib 401 ファイルで scanner event の列が CRuby と一致）。同日、文字列の閉じ・
  %w() の要素・rescue / ensure / bodystmt を CRuby の還元の順にし、parser event の lineno をノードの終端に（yard 141 / 143、
  done.md）。残り: 一般の先読み 1 個ぶんの遅れ（`x = 1` の var_field が `=` の後、vcall が次のトークンの後、`def x()` の
  params が rparen の後、`A::C ||= 2` の const_path_field が値の後）、stmts_new が先頭で出る、補間で始まる `:"#{x}"` の
  string_content が embexpr_beg の前。stdlib 60 ファイルの (event, lineno) 一致は 83,963 / 89,686。
- #to_str が String 以外を返したときの文言: 手書きの変換が多く、「no implicit conversion of X into String」と出す所が残る
  （string.c だけで 20 か所余り。10/21 に Regexp のパターン・String#index・force_encoding・Regexp.union は
  korb_raise_conv_mismatch に直した）。共通の korb_coerce_to_str に寄せると揃う。
- codeql param_after_gc の残り（10/21、ラチェット）: 例外の時だけ GC する検査の後・flink・速い経路の self / caller_self など、
  読んで誤検出と判断したもの。速い経路（korb_call_cached / korb_send_cached_full）の self は、間に GC が入らないことを
  構造で示せていない（libc の表引きだけ、と読んだ）。
- `def m(&b) = b.call`（`b[]` / `b.yield` / `b === x` も）が呼ぶたびに Proc を作る。CRuby は &b が受け手にしか
  使われないとき getblockparamproxy で Proc を作らない（test_optimization の test_block_param_proxy_should_not_create_objects:
  1000 回で 4000 個）。parse 時に &b の使われ方を見て yield 相当にする。性能の話なので sp4 で測ってから（10/21）。
- （解決 10/22）gate の make test で crash_report_1022 の 9・10 行目が 3 回落ちた。koruby の問題ではなかった: CRuby は
  クラッシュレポートに C の backtrace を書くので単独でも 10.65 秒（koruby 5.4 秒）かかり、負荷の下でハーネスの 15 秒を超えて
  CRuby 側の出力が最後の 2 行で切れ、run_specs.rb がそれを koruby の FAIL 行に数えていた（参照側の timeout を見ていなかった）。
  参照側は 3 倍の時間を取り、それでも切れたら REF_TIMEOUT として別に数える（done.md）。
  当初の記録: gate の make test（g1022h）で一度だけ: crash_report_1022 の 7〜10 行目（SIGBUS の `| /bin/cat` と、他プロセスからの
  SIGABRT）。単独 5 回・ハーネス経由 3 回・16 並列 16 回（CRuby / koruby とも）・make test 全体 2 回で再現しない。その時刻は
  別の木の -j16 ビルドと spec を同時に流していた（負荷の下の揺れの候補。CRuby 側か koruby 側かも未確認）。
  10/22 に wt-cqgap の make test で 2 回目（9・10 行目、gate と並走中）。単独 5 回は一致。
- （10/22 に解決）hash_mutated_key の一度きりの失敗（g1021o・g1022g）は **CRuby 側の揺れ**だった: CRuby の小さい Hash は
  1 バイトのハッシュの手がかりで比べるので、変更後のキーが実行ごとの種によって約 1/256 で古いエントリに当たる（CRuby 単独で
  600 回中 4 回、1 プロセス 2,000 回の繰り返しで 4 回。koruby は 0 回）。g1022g で立てた「koruby の khints が無い経路で当たる」
  という仮説は撤回。テストは 64 回ずつ別のキーで繰り返して「ほぼ必ず見つからない」を見る形にした（CRuby 200 回で揺れ 0）。
- STRESS の gate（g1021k）で一度だけ: builtin_subclass_hash_eql_caseeq が 7 行違い（同じ binary の STRESS 全体 4 回・単独 20 回・
  パス長を変えた 18 回では再現しない、10/21）。dir_glob_enc_1019 の WHOLE_CRASH は BARUBY_GC_STRESS=1 で毎回再現し、直した（done）。
  間隔の短い STRESS（=1〜8）を hand テストに一通り当てると、64 では隠れる取りこぼしが出る。
- korb_fprint_* の系統（inspect / to_s を FILE に書く）は slots を持たず、#inspect を呼んだ後に C ローカルの値や
  VAL2* のポインタを使い続ける（arithseq の kv など）。codeql の objptr / local_value_array のラチェットに入っている分。
- `obj.send(:foo)` / `__send__` で外れた NoMethodError の private_call? が偽（CRuby は真、send は FCALL）。send の再送は
  caller_self を持たない（KORB_UNDEF = 可視性を見ない）ので public_send と区別できない。印を CTX に置くと、見つかったメソッドの
  中の同名の外れに残る。再送に「send 経由」を渡す口が要る（10/21）。
- 1 引数の #respond_to? への非推奨の警告（10/21）: 1 行目に呼んだ位置が付かない（c->carry_base が無い経路）。暗黙の変換
  のうち korb_check_funcall を通らないもの（Array#concat の to_ary など）では警告が出ない。
- ファイル名のエンコーディング: パスが UTF-8 以外（EUC-JP の "\xA4\xA2"）でも、システム呼び出しにはそのバイトを渡す
  （CRuby は rb_str_encode_ospath でファイルシステムの符号化へ直す）。`-EUTF-8:EUC-JP` の Dir.entries も名前を
  default_internal へ直さない。パスの入口（korb_file_pathbuf / korb_path_coerce / String の近道）が多いので一括で要る
  （test_dir_m17n の extutf8_inteucjp 2 件、test_require の nonascii_path_shift_jis / load_ospath）。
- C から出す警告（korb_warn / korb_warn_at、void）は Warning.warn が raise した例外を捨てる（CRuby の rb_warn は伝える）。
  10/21 に String#== を undef した後の性能警告が黙って消えたのはこれが隠していた。呼び手が多いので RESULT 化は別途。
- （済 2026-10-29）特異クラスが持ち主（attached object）を生かさない: `sc = Obj.new.singleton_class; GC.start` の後 sc.to_s が "#<Class:>"、
  attached_object が TypeError だった。vm->sklass と vm->objivar を ephemeron にし（全 backend の aro_gc_ephemeron_fixpoint、
  korb_ephemeron_walk）、特異クラスから持ち主へ強い辺（KorbClass.attached）を張った。値が根でなくなったので、自分を指す
  generic ivar を持つ String や特異メソッドを持つオブジェクトも回収される（前は持ち主が死ぬまで値が根で、循環すると漏れた）。
  hand/cruby_test_ruby_fixes_1017.rb の 88 行目が make test の負荷で違ったのはこれ（10/29 に「flaky」と書いたのは誤り）。
- Enumerator::Lazy#with_index（ブロック無し）の値: CRuby は [v, i] を 1 つにまとめて渡し、後の lazy 演算のブロックが lambda なら (v, i) に展開する
  （`lazy.with_index.map(&->(v, i) { })`、test_lazy_enumerator の test_with_index）。koruby はまとめたまま渡して lambda が ArgumentError。
  2 値で渡すと rubyspec の lazy/with_index_spec（each { |*a| } が [[v, i]]）が落ちる。
- Lazy#with_index が詰めた [v, i] に印を付けられないので、後の `map(&->(i, j) {})` のようなラムダに展開されない
  （CRuby は印付きの値だけ rb_yield_values で展開する。test_lazy_enumerator の test_with_index）。
  Array のサブクラスで印を付けると to_a の要素の class が変わって見えるので未着手。
- `"foo".each_char` などブロック無しの C の列挙が値を並べた配列を持つので、Lazy#inspect が
  `#<Enumerator::Lazy: ["f", "o", "o"]>` になる（CRuby は `#<Enumerator: "foo":each_char>`）。
- Proc#refined のメモ化・警告まわり（test_proc の test_refined_memo_* / chain_warning / first_call_error_in_fiber ほか 6 件）。
- caller_locations の C メソッドの段: CRuby の Enumerable#group_by は #each を経るので "each" の段があるが、
  koruby の Array#group_by は C で直接回すので無い（test_backtrace の cfunc_iseq_no_pc 2 件）。
- IO の m17n（test_io_m17n 8 件、xml: の書き出しは 10/21 に直した）: binmode の CRLF（読み先の変換は rbuf を埋めるときに
  済ませるので、途中の #binmode で生のバイトに戻せない）、段落モードの幅広文字、`rt:utf-16be:iso-2022-jp` だけ \r\n が 2 つの改行に
  なる（euc-jp / utf-8 の内部なら正しい。状態つきの先の変換の区切りと nl_skip の関係、未調査）。
- Thread.handle_interrupt の :on_blocking と、IO への書き出しを配送点にすること（test_thread 2 件）。
- Enumerator::Lazy#inspect: C の演算の連なり（map / select / take(n) / grep …）は 10/21 に CRuby の入れ子の形にした。残り:
  `"foo".each_char.lazy` が `#<Enumerator::Lazy: ["f", "o", "o"]>`（korb_lazy_new が受け手を写した配列だけを持つ）、
  prelude の Lazy.new で作る with_index / zip / flat_map.uniq は source が Proc に見える、別名（collect / filter）は元の名前で出る。
  lazy.to_enum(:take_while / :drop_while) のブロック無しの細部も違う（test_lazy_enumerator）。
- 継承順に 2 回出るモジュール（C と SC の両方に prepend した M）の 2 回目の Method を #call すると、中の super が 1 回目の位置から辿る
  （`SC.new.method(:m).super_method.super_method.call` が CRuby は [:M, :C]、koruby は [:M, :SC, :M, :C]）。#super_method の連なり自体は
  10/20 に KorbMethod#mro_pos で直した。呼び出しの super 解決に位置を渡す口が要る。
- 最上位の `class << C` の本体に書いた `@@y = 2` が C に入る（CRuby は cref から特異クラスを飛ばして最上位に着き
  "class variable access from toplevel"。`class C; class << self; @@y = 2; end; end` なら C）。korb_cvar_scope が特異クラスを
  持ち主に読み替えるので、字面の外側（特異クラスの本体を開いた場所）を cref に持たせる必要がある。リフレクション
  （`sc.class_variable_set/get/defined?/class_variables`）は 10/21 に CRuby の cvar_front_klass に合わせた。

## 未: test/ruby の残り（2026-10-17 に見送ったもの）
- `open(f, "rt:utf-16be:iso-2022-jp")` の read で `\r\n` が `\n\n`（CRuby の test_io_m17n の test_read_mode）: 内部が
  ISO-2022-JP（や UTF-16/32）のときは C の読み取り変換器（rconv）を使わず読むたびに変換する経路で、universal newline を
  変換前の生の UTF-16 のバイト列に掛けている（`\0\r\0\n` の `\r` を単独と見る）。直すならコード単位で（チャンクの切れ目の
  半端なバイトに注意）。
- Proc#refined の細部（CRuby の test_proc の test_refined_* 7 件）: 本体の using の文言（「using is not permitted in a proc with
  refinements」）、copy の memo と Warning[:performance] の警告の回数、ruby2_keywords が兄弟の copy に漏れない、fiber の中の
  初回呼び出しのエラー。CRuby master で入ったばかりの機能の実装詳細に寄った試験。
- `alias $& $foo` を eval で実行した後も、先にコンパイル済みの `$&` は直前のマッチを読む（gvar の別名をパース時に解決している。
  CRuby の test_parse の test_global_variable）。警告「global variable '$-x' not initialized」に位置（`(eval at f:4):1: `）が無い。
- MatchData がマッチ後の文字列の変更を見てしまう: `m = /^(\s+).*$/.match(line); line.lstrip!; m[1]` が "[s"（CRuby は "  "）。
  koruby の MatchData は元の String（subject）とオフセットを持つ。CRuby はマッチ時の凍結した写し（バッファ共有で安い）。
  koruby で毎回写すと、大きな未凍結の文字列への =~ の繰り返しが長さに比例して遅くなる。変更の検査点で写すか、共有バッファを
  入れるか（iniparse gem の line_parsing_spec / fixture_spec）。
- Hash#[]= / `{"k" => v}` の未凍結の String キーを fstring として重複排除しない（CRuby の rb_hash_key_str → rb_fstring。
  test_hash の fstring_key 3 件）。koruby の fstring の表（vm->fstr_vals）は GC の root なので、Hash のキーを全部入れると
  回収されずに増え続ける。弱い表にしてから。
- パスの符号化（CRuby の rb_str_encode_ospath）: `-EUTF-8:EUC-JP` で EUC-JP の名前を open すると、ファイルシステムの
  符号化（UTF-8）に変換せずに開いて ENOENT。Dir.glob の結果が内部符号化にならない（Dir.entries / children はなる）。
  パスの取り出しが file.c の korb_file_pathbuf 10 か所と io.c の open ほかに散っているので、共通の取り出しに変換を足す形で
  （test_dir_m17n の extutf8_inteucjp 2 件）。
- 非 UTF-8 の定数名（ISO-8859-15 の `Þ`、cp932 / EUC-JP の `Α`）: const_defined? / const_get が「wrong constant name」
  （korb_valid_const_name が UTF-8 前提で先頭の大文字を見る）。CRuby の test_parse の test_nonascii_constant / const_set。
  直すには名前の符号化での大文字判定、符号化つきの Symbol、その符号化の文字列を eval するときのソースの扱いまで要る。
- 非 ASCII の Shift_JIS 名で require したファイルの `__FILE__` が UTF-8（CRuby は require に渡した名前の符号化:
  test_require の test_require_nonascii_path_shift_jis）。koruby はファイル名を UTF-8 の Symbol で持つ。
- include / prepend の入れ子で祖先列が CRuby と違う（test_module の test_include_with_prepend / test_prepend_after_include、
  test_method の test_super_method_alias_to_prepended_module）: `r` が `prepend q`（q は p を include）、`s` が r を include、
  `a` が `prepend p; include s` → CRuby [p, a, s, q, r, c]、koruby [p, a, s, q, q, p, r, c]。koruby は引くときに include /
  prepend のリストを展開して重複を落とす近似（korb_linearize_seg / korb_mro_dedup）で、CRuby の「挿入の時点で既に祖先に
  ある module は入れない」を再現していない。直すなら include 時の祖先で決める形にする（dry-types の Equalizer の経路に注意）。
- private の判定が実行時の同一性（korb_check_call_vis の `recv != caller_self`）: `recv = self; recv.priv` が通る
  （CRuby は構文上の `self.` / 暗黙の受け手だけ許す。test_module の test_private_top_methods）。直すには node_send 系に
  「受け手が self リテラル」の印が要る（高速経路は visibility != 0 で外れるので、読むのは冷えた側だけにできる）。
  同じ所で `recv.include`（引数なし）は可視性より先に引数の数を見て ArgumentError、`public_send(:public)` が通る。
- （10/22 に対処、done.md）ブロックへの yield とキーワード。残り: `pr.call([1, 2], **{})` を `|a, b, **kw|` の Proc で受けると
  autosplat する（CRuby はしない）: Proc#call の呼び出し側で空の `**{}` を先に落としている。
- `trap(:ABRT) { }` のブロックが呼ばれない（無視になる）: SIGABRT が korb_sig_deliverable に無い。CRuby は handler を呼ぶ。
  足すなら abort() との兼ね合い（glibc は SIGABRT を外して raise し直す）と、DEFAULT で bug report の handler に戻すこと。
- crash report の Control frame / Ruby level backtrace は空（handler から CTX を引く手段が無い: 大域の current ctx は禁止）。
- Time: 年が Bignum（`Time.new(2**64, 1)`）は TypeError。CRuby は 400 年周期で外挿する（test_time_tz 2 件、test_time の past/future/2038）。
  `%s` の Bignum 秒、Rational の秒の 10 桁目以降（`Time.utc(…, "58.979…".to_r)` の `%N` が 0 埋め）、Marshal の壊れた月・offset。
- Proc#hash の一意性は上の「Proc 同士が == にならない」の節にまとめた。
- `method(:putc).parameters` が `[[:req, :obj]]`（CRuby は C 定義なので `[[:req]]`）。prelude の Ruby 定義に名前無し引数の印が無い。
- `yielder([[:a, :b], Hash.ruby2_keywords_hash({})]) {|a, b, **| }` の自動 splat（bug 19759）。
  同じ根: `yield arg, **kw`（kw が空）は CRuby では引数 1 個 + kw_splat 印で、印があるとブロックの自動 splat をしない
  （`|a, b = 0|` で [arg, 0]）。koruby は {} を位置引数で渡す。配列を組む経路に回すと空は消えるが自動 splat が起きるので、
  yield ノードに「自動 splat しない」印が要る（test_proc の test_proc_autosplat）。
- `def h(&b) = lambda(&b)` に字面のブロックを渡すと CRuby は ArgumentError（the lambda method requires a literal block）。koruby は
  ブロック引数の転送で元のブロックをそのまま渡すので lambda から区別がつかず、lambda を作る（test_lambda_warning_pass_block）。
- `module TM::Priv::X`（Priv が private_constant）が NameError にならない。cpath は字面の外側の入れ子を前に付けた 1 本の名前で
  焼かれる（kp_qualify_owner）ので、どの区切りが書かれた `::` かが実行時に分からない。parse.c で書かれた段数を持たせる要。
- attr_reader / attr_writer の Method#source_location が nil（CRuby は attr_* を呼んだ行）。合成ノードに srcloc を登録すれば出るが、
  上のノード残留と同じくクラスごとに表が伸びる。
- test_proc の Proc#refined 系（master の新機能）、test_exception の SyntaxError#detailed_message 経由の表示・$DEBUG の errinfo、
  NameError メッセージ中の NUL、130000 引数の eval の SystemStackError。
- END ブロック中の NameError をファイル実行したとき error_highlight の抜粋が出ない。
- refine の中の `public :m`（継承した private メソッドの可視性だけを変える）は CRuby では ZSUPER エントリで、呼ぶたびに
  元のクラス側を引き直す。koruby は定義をその時点で写すだけなので、後から親で再定義・prepend・remove した変化に追従しない
  （test_refinement の *_zsuper_refinement_method_* 13 件）。可視性コピー（vis_clone）の refresh も refinement には届かない。
- ブロックなしの Hash#each / each_key / each_pair / each_value や Array#reverse_each は、その時点の要素を写した Array の
  Enumerator を返す。後から元を変えても size・to_a・inspect が古い（test_enumerator の size_for_enum_created_from_hash、
  `(0..10).each_cons(2)` の inspect が Array になる）。源を持って each を呼び直す Enumerator にすると直るが、外部反復の
  速さとの兼ね合いを測ってから。同じ組で StopIteration#cause（peek の後の next で前の例外を cause にする）も無い。
- Lazy#with_index（ブロックなし）の `[v, i]` は CRuby では「詰めた値」の印付きで、後段の lazy の map / select などの proc には
  展開して 2 引数で渡る（`with_index(2).map(&->(i, j) {})`）。koruby の生成器は印を持たないので lambda が 1 引数で落ちる
  （test_lazy_enumerator の test_with_index。rubyspec の lazy/with_index_spec は 1 個の配列で渡すことを要求）。
- clone したクラスに写したメソッドの @@x が clone 側を引く（CRuby は元のクラス、test_variable の test_cloned_allows_setting_cvar）。
  korb_class_dup で def_cref に元の owner を入れれば cvar は直るが、def_cref は eval の cref として定数の探索にも使うので、
  cvar 専用の欄を足すかを決めてから。extend したモジュールの @@x が特異クラスの class_variables に出る件も同じ組。
- IO の読み出し変換（builtins/io.c korb_io_fill_conv_p、2026-10-19）は CRuby と同じく 1 文字ずつ変換するので、変換しながらの gets が
  CRuby の約 2 倍の時間（手元の下見: 4 MB の EUC-JP→UTF-8 で 0.23 s 対 0.11 s、read 一括は 0.073 s 対 0.017 s。sp4 では未計測）。
  内部エンコーディングが UTF-16/32 か ISO-2022-JP、または invalid: / undef: 指定のときは従来の「読んでから String#encode」の経路のまま
  （区切りの検索が ASCII 前提のため）。test_io_m17n の残り 21 件（BOM、xml:、newline と binmode の組み合わせ、書き込み側ほか）。
- test_io のリーク検査が koruby だけ警告する fd: 遅延で作る signalfd（fd 100、test_sysread_with_not_empty_buffer の後）と、
  `reopen(path, autoclose: false)` が残す元の fd（test_reopen_opt）。失敗にはならないが、後続テストの ObjectSpace 走査を誘発する
  （その走査で `closed?` を undef した IO の inspect が落ちていた。2026-10-19 に inspect / autoclose? を C の closed? に固定して修正）。
- test_io_m17n の残り 9 件: "rt" で読んだ後の binmode（universal newline をかたまりで変換済みなので \r が残っていない）、
  書き込み側（xml: :attr、w の変換、ASCII 非互換の内部エンコーディングでの binmode 書き込み、UTF-32 の puts）、test_cbuf、
  test_error_nonascii（例外メッセージのエンコーディング）。
- IO.popen("r+") は 1 本の fd で双方向にするため socketpair を使う。子が入力を読まずに閉じると read が ECONNRESET になるので、
  その IO（popen_duplex）では EOF と読み替えている（2026-10-19）。CRuby は 2 本のパイプ（tied_io_for_writing）。
  close_write / 半分だけ閉じる挙動まで揃えるなら KorbIORep に書き込み用の fd を持たせる。
- `1.step(10, {by: "1"})`（波括弧の Hash を位置引数で渡す）を koruby はキーワードとして読む。default_internal が US-ASCII のときの
  Symbol#inspect（`:"\u3042"`）も未対応（test_numeric）。
- test/ruby の assert_no_memory_leak: copy GC の発動しきい値の下限を 16 MiB → 4 MiB にして（Makefile の -DGC_THRESHOLD_MIN、
  2026-10-19、trials/2026-10-19-koruby-gc-threshold-min）、半空間 2 つの常駐で比 2.0 を超えていた分は通るようになった。
  残りは本当に伸びるもの: eval を 10 万回まわすと 19 → 100 MB（eval したコードのノードが残る。test_eval の
  test_syntax_error_no_memory_leak、test_method の test_kwarg_eval_memory_leak）、test_string の start_with の timeout
  （捕獲グループ数の上限で子が落ちる）、test_module の refine + using（下の項目）。
  10/21: test_syntax_error_no_memory_leak の `eval("/[/=~s")` は 1 回 540 B 伸びていた。うち astrogre の parse が
  エラーの手前で作った節を捨てていた分（parse_concat、`[[:alpha:]` で 1 回 8 KB）は直した。残り約 200 B は prism を通った後に
  koruby の正規表現の検査で SyntaxError になる経路で、それまでに作ったノード（不死の設計、node.c）と vm->srcrecs の 1 件が残る。
  ノードを解放するなら、ノードの番地を鍵にする表（srcloc など）から同時に消す必要がある。
  10/23: 1 回あたり lit 150 B・メソッド呼び出し 450 B・ブロック 1 KB（eval 2 万回の RSS の差）。同じソースを繰り返す eval
  （ERB#result を毎回呼ぶ使い方）で際限なく伸びる。案: ソース・ファイル名・行・エンコーディング・バインディングの名前表
  （eval で足された局所変数を含む）・cref を鍵にコンパイル結果を使い回す（未着手。鍵の漏れが誤動作になるので要設計）。
- Kernel#inspect の結果のエンコーディング: 非 ASCII の ivar 名が UTF-8 以外だけのとき、CRuby はその名前のエンコーディング（EUC-JP 等）で返すが
  koruby は UTF-8（名前は UTF-8 に変換して書く）。
- test_call の test_call_rb_call_bmethod_large_array_splat_fail がテストの順序で落ちる（`--seed=26325` で再現、単独では通る）:
  `TypeError: wrong argument type nil (expected koruby/cblock)`。902e2c99 の binary でも同じなので今日の変更による退行ではない（10/19 確認）。
- --disable-gems の起動で RbConfig・CROSS_COMPILING・MonitorMixin が定義されている（CRuby は require するまで無い）。
  RbConfig は prelude（system.rb）で、prelude の中でも使っているので移すなら使う側も見直す。
- master の木の生成コーパスの残り: Process.getpgid（プロセスグループは実行ごとに違う）と GC.config の implementation は
  比較にならない（spec/process_000・gc_000）。Range#bsearch の件は 10/22 に直した。
- Complex の子クラス: `ComplexSub.__send__(:convert, 1)` が Complex を返し、演算も子クラスを保たない（test_complex の test_compsub）。
- flip-flop の状態を node に持つので、同じ proc を 2 つのスレッドで回すと状態を共有する（CRuby はスレッドごと、test_flip の test_shared_thread）。
- `[buf].pack("p")` のアドレスが、buffer: への書き込みの後で変わる（test_pack の test_pack_with_buffer）。
- Hash の探索で `hash` が等しいとき、CRuby は探す側の `eql?` を呼ぶ（`{M[] => 1}.key?([])` は `[].eql?(M[])` で true。M は Array の子で `hash` と `eql?` を定義）。koruby は 2 つの向きとも false で、`M#eql?` も呼ばない（2026-11-17、手で確かめた 1 例だけ）。
  hand/builtin_subclass_hash_eql_caseeq の 7 行目（`{M.new([]) => 1}.key?([])`、期待 false）が、統合ブランチを master に merge した試しの STRESS=64+PURGE のゲートで 1 回だけ違った。STRESS ありで直接 90 回・ハーネスで 10 回流しても再現しない。この経路との関係は未確認。
- （11/17 合わせないことにした（user）。テストは変数を通す形に変更。CRuby でも Enumerable#max と opt_newarray_send は `e <=> best`、Array#max だけが 2020-07 の a63f520971（Optimize Array#max）から `best <=> e` で、仕様は向きを決めていない。koruby は Array#max の向き）動的な要素を含む配列リテラルに直接 `.max` / `.min`（`[1, "a"].max`）: CRuby は opt_newarray_send で `e <=> best` と比べ、
  エラーは (e, best) を名指す（"String with 1"）。koruby は rb_ary_max と同じ (best, e)（"Integer with String"）。
  パーサでその形を別の経路にし、Array#max の再定義と backtrace のフレーム名を合わせる必要がある（hand/comparison_failed_reason の 15・16 行目）。
- （11/17 に 2 つともテストの側で解決: フレームの並びは互換の対象外（user 10/28）、Module#constants の順は CRuby では id_table のハッシュ順で定義順でない。e37dc0bf）2026-11-11 の `make test`（RUBY=master 4.1.0dev、10/19 build）で、上の件のほかに 2 つ FAIL。~/ruby/astro の binary（11/10 build）でも同じ差なので bonsai の変更とは無関係。未調査。
  hand/const_path_owner_shadow 4 行目: koruby `[:Scanner, :S2]`、CRuby `[:S2, :Scanner]`（定数一覧の順）。
  hand/hook_caller_frames 14 行目: koruby `["Object#mk", "block in <main>"]`、CRuby `["Class.new", "Object#mk"]`（hook の呼び出し元に Class.new のフレームが無い）。
- CRuby の test/ruby/enc/（22 ファイル、tools/cruby_tests.sh ruby は test/ruby 直下だけで数えていなかった）: CRuby は全部通り、
  koruby は emoji 19・gb18030 1・utf16 1（10/23。iso_8859 / windows_1252 / cp949 / case_mapping / case_options は 0）。
  utf16 の 1 件は gsub の結果のエンコーディング: CRuby は置換を書き足すたびに互換を調べ、`"ab\0\ncd"`（UTF-16BE）の
  `gsub(/./, "xy")` は UTF-8 の "xy" の後に UTF-16BE の "\0\n" を足すところで CompatibilityError。全部置き換わると結果は UTF-8。
  koruby は受け手のエンコーディングのまま。
  gb18030 の 1 件は壊れたバイト列の chop: 不完全な 4 バイト文字 "\x81\x30" を CRuby は 1 文字として消し、koruby は 1 バイトだけ消す
  （CRuby は Onigmo の gb18030 の後ろ向き状態機械 left_adjust_char_head で文字の頭を探す。koruby は前から数える）。
  shift_jis は 10/23 に 0（done）。
- test/ruby の残り（10/19 に見て見送ったもの）:
  - 文字列のエンコーディングの番号は header の 5 ビット（KORB_STR_ENC_MAX 32）で、それを超えると最後の枠を使い回すので、先に作った
    文字列が後から登録したエンコーディングに見える（gem cgi の test_cgi_escape が Encoding.list の約 100 種の文字列を持ち、
    IBM037 が stateless-ISO-2022-JP-KDDI になる）。広げるには、あふれた分を外の表で持つなど header の外が要る。
  - private の検査がレシーバの値で決まる: `o = self; o.priv` が通る（CRuby は構文上の `self.` だけ許す、prism の
    PM_CALL_NODE_FLAGS_IGNORE_VISIBILITY）。korb_check_call_vis の `recv != caller_self`。main の `recv.include` も同じ
    （test_module の test_private_top_methods。main の特異クラスには public / private / define_method / using も無い）。
  - "rt"（universal newline）で読んでいる途中の binmode: 読んだ塊を丸ごと先に変換するので、切り替えた時に残りの生のバイト
    （"\r\n" の "\r"）が無い（test_io_m17n の test_binmode / binmode2。CRuby は 1 文字ずつ変換する）。test_read_mode・test_cbuf・
    test_error_nonascii も残り（10/23 未調査）。
  - Proc#== で、外の変数を捕まえないブロックを `&blk` の素通し（kp_blk_passthru）で 2 回受け取った Proc どうしが等しくない
    （test_proc の test_eq、Feature #14627: `def m(&b) = [n(&b), n(&b)]` が CRuby は ==）。深さ 0 の Proc は作るたびに
    識別用の env（korb_make_proc、backtrace のため）を新しく作るので env が違う。frame の番地で比べると別の呼び出しの Proc
    まで等しくなるので、直すならフレームごとに識別用の env を使い回す（EP セルとの関係を要検討）。
  - Hash の String キーを fstring にしない（test_hash の fstring キー 3 件）。プールが強い根なので、キーを全部入れると消えなくなる
    （CRuby の fstring 表は弱参照）。`String#-@` の受け手を入れない件は 10/22 に直した（done.md）。
  - astrogre の捕獲グループは 256 個まで（CRuby は 32767）。配列が固定長（context.h ASTROGRE_MAX_GROUPS）。
  - `Proc#refined` の入れ子: refined 本体の中で作った Proc を refined すると外側の refinement を引き継がない
    （Proc が作られた時点の字句的な refinement を持っていない）。test_proc の refined 系 9 件もこの機能まわり。
  - `module it::Foo; X; end` を別の外側で 2 回: 定数表が平らなので 2 回目も最初の `Foo::X` を読む（test_class、Bug #20948）。
  - private の判定が「受け手 == self」なので `(self).priv` や `o = self; o.priv` も通ってしまう（CRuby は字句的な `self.` だけ）。
  - `Enumerator#lazy` が元の Enumerator を配列にしてしまう（`"foo".each_char.lazy.inspect`）。
  - NoMethodError#private_call? が `self.foo` で false（CRuby は字句的な `self.` を FCALL として true）。上の `(self).priv` と同じく構文の印が要る。
- 10/20 03:07 JST に ~/ruby/src/master が d568c61094（9/14）→ e4e11a7147 に更新され、~/ruby/install/master も入れ直された。
  新しい基準で 49f64e95（作業前）を測り直すと rubyspec は 3,752 ファイル pass 32,436 / fail 49 / err 51、
  make test は CRuby と違う行 60（syntax_tree_nodes・uncaught_detailed_message・io_buffer_slices ほか、新しい CRuby の変化への追従待ち）。
  gate の基準は /tmp/kz/b49.sweep.tsv と gems_b49.tsv に切り替える。
- test_time_tz の test_america_managua が不安定（10/19 HEAD で 3 回中 1 回 `Time.local(1993,1,1)` が -0600 になる）。
  以前の binary で出るかは未確認。
- ARGF: dup した ARGF とのストリーム共有、rewind / `$.=` と lineno の相互作用、ARGF への puts / print（inplace）。
- Rational: `Rational(2, "1e-99999999999999999999")` は CRuby では文字列側が Float 0.0 になり `2 / 0.0` で Infinity（koruby は ZeroDivisionError）。
  指数が 2^28〜2^32 の `Rational("1e300000000")` は koruby が Integer#** と同じ上限で "exponent is too large"（CRuby は計算する、数秒〜数分）。
  `RationalSub.convert(1)` と派生クラスを保つ演算（test_ratsub）、`Rational#coerce` 周りは未着手。
- メモリ: attr_reader / attr_writer / attr_accessor（Struct・Data のアクセサも）は 1 メソッドごとに入口ノードを合成して code_repo に
  登録するので、クラスが回収されてもノードが残る（`300_000.times { Class.new { attr_accessor :x } }` で 185MB、CRuby 20MB）。
  (ivar, 読み書き) で共有するとインラインキャッシュが多相になる。クラスの回収時にノードを code_repo から外す方が筋。
  test_module の test_complemented_method_entry_memory_leak（refine + using を繰り返す、1.5GB）も未調査。
- t/hand/thread_time_quantum.rb はロード平均 30 以上で落ちる（子スレッドが :main2 より先に走る）。10/16 の binary でも
  同じなので負荷による偽の失敗。make test が落ちたら負荷を見てから単独で再実行する。
- （10/29）t/hand/dup_bulk_copy.rb の 16・37 行目（挿入後に変えた配列キーの dup）が mark_gen_inc の STRESS で食い違ったのも
  CRuby 側の 1/256 の揺れ（CRuby 単独 1,024 回中 8 回が [:v, :v, :v]）。64 個のキーで「ほぼ見つからない」を見る形にした。
- 一度だけの不一致: 2026-10-18 の make test（gate60、JOBS=12）で t/hand/hash_hints_after_compact.rb の 31 行目
  （delete_if の後の配列キー検索）が CRuby と違った。単独・並列 16 で計 340 回、STRESS+PURGE 2 回は全部一致で再現せず。
  ハッシュのキーヒントか移動 GC のタイミング依存を疑う（未確認）。再発したら出力を保存する。
  同じ型の一度きりの不一致: 2026-10-18 の make test（並列 16）で t/hand/hash_mutated_key.rb の 6 行目（要素を足した配列キーの
  検索は nil のはず）。単独 5 回は一致。どちらも「中身が変わったキー」なので同じ根の可能性（未確認）。
- EUC-JP / Windows-31J の正規表現を同じ符号化の文字列に照合すると、`/\xc2\xa1/e` のようなバイトの escape が合わない（nil）。
  照合は UTF-8 に寄せて行うが、パターンの \xHH 列を元の符号化の 1 文字として読み替えていない（test_m17n の regexp_euc / sjis）。
  `/#{s1}#{s2}/` の埋め込みごとの escape 検査（"too short escaped multibyte character"）も無い。
- 2026-10-18 に test/ruby を回して残したもの（tr7 以降）:
  - IO の読み込みの変換（readconv）: CRuby は IO ごとに econv と文字バッファを持ち、gets / getc / read で不正なバイトに当たると
    InvalidByteSequenceError を出して続きから読める。koruby は塊ごとに String#encode するので出ない（test_io_m17n の
    gets_invalid / getc_invalid / read_all_invalid、ungetc_stateful_conversion ほか）。書き込みの ISO-2022-JP の状態は 10/18 に対応済み。
  - Marshal（10/18 に 16F/4E → 11F/1E）: 構造体の大きさの違いの TypeError（'C' で付け替えた Struct）、_dump の再帰の検出
    （Time.utc(0) は年 0 を dump できず手前で落ちる）、名前が非 ASCII のクラス・モジュール（Symbol が UTF-8 で作れない）、
    UTF-16 の Symbol の不正バイト、bad link の検出、_dump 中の ivar 削除、Data の dump / load の TypeError、--debug=frozen-string-literal。
  - Proc: 同じブロックを 1 回の呼び出しの中で 2 度 Proc にしたものが == にならない（ローカルを捕まえないブロックは
    Proc にするたびに身元だけの env を作るので。構造で比べると別の呼び出しの Proc まで等しくなり rubyspec の
    equal_value_spec が落ちる。フレームごとに env を使い回す必要あり、test_proc の test_eq）。Proc#refined の中で作った
    lambda がメソッドの中だと外側の精製を引き継がない（test_refined_nested_proc）、memo の警告まわり。
  - Module: include と prepend を組み合わせた祖先の並び（test_module の include_with_prepend / prepend_after_include）。
  - Enumerator: delete_if などの Enumerator に with_object を付けたとき元のメソッドの意味で動かない（値を先に集めるため）。
    Enumerator::Product の空の要素の size、Chain の each に lambda。
- test_io の残り（10/18、268 件中 3F/5E。うち 2E は CRuby も落ちる -test-/file 拡張）: IO の finalizer が無い（GC で回収された
  IO が fd を閉じない、test_autoclose_true_closed_by_finalizer）。`$stdout` が 1 引数の #write しか持たないときの
  "write is outdated" 警告（puts は writev 相当で 2 引数を渡す）。popen "r+" は socketpair 1 本なので、dup した側の
  close_write が元の側の書き込みも止める（CRuby はパイプ 2 本、test_dup）。select の rss（test_select_memory_leak）と
  test_cross_thread_close_stdio の打ち切りは未調査。test_set_stdout は EUC-JP のソースを eval したときの定数名の符号化。
- test_refinement の残り（10/18、175 件中 22F。うち 12 件は下の zsuper）: 精製メソッドからの super が次の精製（親クラスの
  精製・後から有効にした精製）を見ない（test_super_to_module、Method#super_method の多段 7 件）。refine(String, &proc) の
  ArgumentError（字面のブロックかが分からない、lambda(&b) と同じ根）、`recv = self; recv.using` の NoMethodError（private の
  判定が値で self を見る、test_method の test_visibility と同じ根）、"1" >= "2" で Comparable の中の <=> に精製が効いてしまう
  （builtin_method_no_local_rebinding）、精製されたモジュールのメソッドからの super の禁止（Bug #22071）。
- test_m17n / test_m17n_comb の残り（10/18、13F / 12F+1E）: 大半は正規表現（EUC-JP / Shift_JIS の \xHH、埋め込みの escape 検査、
  Regexp.union の符号化の不一致、/ሴ#{"\x80"}/ の SyntaxError）。それ以外: 不正な UTF-8 の受け手で count / squeeze /
  delete が ArgumentError を出さない（coderange のキャッシュが無いので毎回走査になるため見送り）、UTF-16 の succ と chomp(rs) の
  符号化、ISO-8859-x の casecmp?、EUC-JP の each_line(sep)、split / scan / sub の不正なパターン文字列の RegexpError。
  EUC-JP / Shift_JIS の tr / delete / squeeze / count は prelude の __korb_wide_tr（文字ごとの代用コードポイントで UTF-8 経路）に回す。
- test_process の残り（10/18 夜、164 件中 12F/3E）: GC.stat / ObjectSpace の内部（warmup 系 5 件・rlimit_nofile の
  Test::Sanitizers）、Process._fork のフック（popen・raise は after_fork）、duplex な popen IO をリダイレクトに渡したときの
  ArgumentError（socketpair 1 本では見分けられない）、setgroups / initgroups の ArgumentError、wait_and_sigchild の self-pipe、
  popen_fork_ensure（fork した子の ensure の出力）、argv0_keep_alive。
- test_argf の残り（10/18 夜、4F）: `$.` と ARGF.lineno の連動（CRuby は IO#gets が大域 ARGF の last_lineno を書き、
  `$. =` が ARGF.lineno も変える。dup した ARGF の gets では `$.` がファイルごとの行番号）、$FILENAME の参照で次のファイルを
  開く（CRuby の getter は next_argv を呼ぶ）、標準入力のスクリプトの shebang 行の -i（test_inplace_bug_17117）。
- test_pattern_matching の残り（1E）: パターンの #=== に精製が効かない（C から korb_send した先は呼び出し側の精製を見ない）。
- test_time（16）: Time が double の秒なので年が Bignum の時刻（test_future / test_past / test_2038 / strftime の年 /
  marshal の遠い年）は表せない。表現の作り直しが要る。小さいもの: Inexact のメッセージ、utc_or_local の RangeError、
  marshal した offset の復元。
- Lazy の残り: Enumerator::Lazy.new(…, size).with_index.size が nil、"foo".each_char.lazy.inspect が値の Array を見せる
  （C の lazy は元の Enumerator を覚えていない）、lazy.each(4) の引数が元の #each に渡らない。
- test_io_m17n の残り（31F）: "rt" で読んだ途中の binmode（変換済みの先読みを生のバイトに戻せない）、読みの変換での
  InvalidByteSequenceError（getc / gets / read の invalid 系）、ISO-2022-JP など状態を持つ変換の行区切り、ungetc の
  変換後の位置、BOM の検査（Unsupported encoding / BOM のエラー）。
- 二重 include（test_super の double_include 2 件、10/19）: `B.include M` の後で `A.include M`（A は B の親）すると、CRuby は
  include 時点の判断で両方を残す（ancestors = [B, M, A, M, Base]）。koruby は線形化のたびに重複を消すので B の M が消える。
  include 時に「その時点で上に居ない」を記録する形にすると直るが、MRO キャッシュと railsbench に響くので未着手。
- eval した文字列の裸の `super`（`binding.eval("super")`、test_super の from_eval）: Kernel#eval は通るが Binding#eval は
  "super outside a method body"。束縛のメソッドの引数情報（param_info）を eval の transduce に渡せば組める。
- zsuper（`public :a` で作る可視性の写し）の再解決（test_refinement 9 件・test_method の zsuper_method_removed 系）: 親での再定義は
  korb_vis_clone_refresh で写すが、remove_method・include・prepend で親側が変わったのは追わない。
- `Method#inspect` が受け手のクラスの #inspect を呼ばない（EnvUtil.labeled_class の名前が出ない、test_method 2 件）。
  C の fprint 経路なので Ruby を呼べない。
- String / Array / Hash / Integer の `.try_convert` が `singleton_methods` / `respond_to?` に出ない（C の特別扱いで、表に無い）。
- test_enumerator の残り（10/19、5F/1E）: 尽きた後の 2 回目の StopIteration が 1 回目を #cause に持たない（CRuby は
  stop_exc を覚えて新しい例外の cause にする）、next した後の Enumerator#dup が TypeError にならない、
  `(0..10).each_cons(2).inspect` が値の Array を見せる（C の enumerator は元の Range を覚えていない）、
  Hash から作った Enumerator の size、chain の each に lambda を渡したときの lambda?。
- private の判定が実行時の値比べ（recv == self）: `(self).priv` や `o = self; o.priv` も通る（CRuby は字面が `self.` の
  呼び出しだけ）。直すには構文上の印を send に持たせる要があり、熱い経路なので保留（test_method の test_visibility）。
- `ruby -n -e 'sub(/x/, "z"); p $~'` が nil（CRuby は MatchData）。-n の sub / gsub は prelude の Ruby メソッドで、
  自分の `$~` を持つ（2026-10-21 に `$_` 側は呼び手に書くよう直した。`$~` が前から nil だったかは未確認）。
- 空の `**h` をブロックに渡す: 一般の束縛（korb_block_yield_full）は捨てて自動展開もしない（10/19）が、単純な引数のブロックの
  速い経路（korb_block_yield の yield_simple）は空ハッシュを位置引数のまま渡す（`def m(**kw) = yield(**kw); m { |x| x }` が {}、
  CRuby は nil）。速い経路に検査を足すと全 yield が払うので保留。`pr.call(x, **{})` もリテラルの空 ** が呼び出し側で消えて自動展開する。
- test_regexp の残り（10/18、打ち切り系を除く 143 件中 24F/2E）: マッチキャッシュ（test_cache_opcodes_* と linear_performance が
  指数時間で止まる）、Regexp.timeout 系（打ち切り）、可変長の後読み（astrogre は are の機能として受け付け、CRuby は
  "invalid pattern in look-behind"）、複数文字の大文字小文字畳み込み（/(?i:ss)/ と ſS、/\u00df/i と "ss"）、ISO-8859-1 などの /i、
  未定義の後方参照・{,n} の解釈・重複した文字クラスの警告などの細かいエラーと警告、/o の多スレッド。
  astrogre の tests/regex_test.rb はバイナリの文字クラス Regexp.new("[\xc3]".b) で CRuby 拡張の compile が失敗して途中で止まる（既存）。
- test_fiber の残り（10/18、36 件中 4F/1E）: Fiber の中で fork した子で、CRuby は今の Fiber を根にする（rb_fiber_atfork）。
  koruby の根は running_fiber == NULL で表すので、子で転送した Fiber が終わると fork 前の main に戻ってしまう
  （test_fork_from_fiber、子が ECHILD）。他は -test-/fatal 拡張、Fiber の stack pool の上限、`method(:nesting)`。
- at_exit の handler の中で `raise 'x' rescue nil` の後の `$!` は CRuby では nil、koruby は handler に入ったときの $!（SystemExit）。
- test_enum の残り（10/18、84 件中 1F）: `empty.first` の後で each に渡ったブロックを呼ぶと CRuby は C の rb_iter_break 由来の
  "unexpected break"、koruby は prelude の Ruby の break なので "break from proc-closure"（行番号も 0 になる）。
  組の印（ENUM_MULTI）は Enumerator#to_a では外れたが、find / sort_by / select などの結果に入った組は印付きのまま。その配列から
  また Enumerator を作ると（`e.each_with_index.sort_by { }.each.map { |x| }`）組が広がって x が先頭の要素になる。
  `->(x, *a)` のような可変長の lambda には C の経路では組を広げない（CRuby は広げる）。
- test_hash の残り（10/18、311 件中 11F/1E）: String のキーを fstring で共有しない（`a["abc"] = 1; b["abc"] = 1` で
  a.keys[0] と b.keys[0] が別物。CRuby は rb_fstring で同じオブジェクト）、memsize_of が delete 後に縮まない、
  リテラルの Hash を大量に作ったときの rss の伸び（2.8 倍、test_st_literal_memory_leak）と replace の繰り返しが 10 秒で終わらない。
  小さい Hash（CRuby の ar 表）で keep_if / delete_if のブロックが凍結すると CRuby は黙って反復を止めるが、koruby は大きい Hash
  （st 表）と同じく次の削除で FrozenError。delete_if 中の `h.size` は CRuby では減っていくが koruby は最後に詰めるので減らない。
  Hash#filter の Enumerator が :select と名乗る（cfunc から呼ばれた名前が取れない。select と同じ入口であることは rubyspec が要求）。
- Hash の反復中の新キー（iter_lev）は 10/18 に入れた。残り: `e = h.each; e.next` で止めている間は CRuby では反復中のままで
  `h[:new] = 1` が RuntimeError（koruby の Enumerator は先に配列に取るので通る）。Hash#select / #reject は CRuby では開始時の複製を
  回るのでブロック中に足したキーは結果に入らないが、koruby は元の Hash を回るので入る。
- Array#join は CRuby の rb_ary_join と違い、長さを数える最初の走査で to_str を呼ばない。to_str の中で配列を書き換える
  場合に CRuby はその内容で続ける（test_array の join_recheck_array_length / elements_type）。Array#pack の書式文字列を
  処理中に書き換えると CRuby は RuntimeError（test_pack_format_mutation）。callcc（continuation）は無い（*_with_callcc 8 件）。
- 変換（2026-10-17、Encoding::Converter を CRuby の econv の写しにした後の残り、test_transcode 5F/22E）:
  GBK・GB2312・GB12345・GB18030・EUC-JIS-2004・eucJP-ms・Big5-HKSCS・Big5-UAO・EUC-KR・CP949 などの変換表が無い
  （ConverterNotFoundError）。UTF8-MAC（NFD の合成）・CESU-8 は UTF-8 の別名扱い。CP51932→CP50220 の符号化器は
  半角カナを保留して濁点と合成する処理が無く CP50221 と同じ（test_to_cp50220_partial_output）。
  Converter は 1 バイトずつ Ruby で回すので CRuby の約 80 倍遅い（400KB で 1 秒）。String#encode は C の経路のままで、
  エラーのときだけ Converter でやり直して例外を作り、stateless-ISO-2022-JP / CP5022x と ASCII 非互換・ISO-2022-JP 側の
  `xml:` だけ Converter に回している。Converter を速くするなら Elem__#run0 の :table 経路を C にする。
- 性能: ruby-bench run 92 で AOT のマイクロ系 9 本が 9/30 より遅い（fib 28 → 71 ms、structaref 24 → 57、attr_accessor 26 → 59 ほか）。
  attr_accessor・structaref は 18d5470a（CC_SHARE を既定で切った）で、直接呼び出しの束縛が 1 キャッシュ 1 か所だったのが原因。
  2026-10-17 に 4 か所まで束縛するよう直し、sp4 で 61 → 26 ms・59 → 26 ms（nbody −9%、optcarrot −2%）。fib・send_rubyfunc_inline・
  object-new・30k_variables・sudoku・throw は別の原因。fib は速い（11.7 G 命令）・遅い（24.2 G）の二つの状態が中身と無関係な
  ことで入れ替わる（同じ commit でも相対パスで渡すと遅い、別ディレクトリに置くと速い）。遅い側は korb_call_cached・
  korb_dispatch_class・korb_klass_override_get が上位。速い側の経路は未特定: trials/2026-10-18-micro-aot-regress。
  同じ run で fluentd（yajl の拡張が見つからない）・lobsters（exit 139）・shipit の AOT 焼き（4800 s 打ち切り）が取れず、原因未確認。
  2026-11-05 の run 94（1db0bc4b、sp4）では 3 本とも取れた（lobsters interp 650 / AOT 553 ms、shipit AOT 786 ms・焼き 1,356 s）。直した commit は未特定。
- （済 2026-10-29）世代別 backend の STRESS が壊れていた件は、WB の holder の取り違えだった（下の「copy 以外の GC backend」）。
  korb_m_ary_rotate_bang の -Wstringop-overflow も、holder を配列にしてから出ない。
- private メソッドの呼び出し可否を「受け手の値が self か」で決めている（korb_check_call_vis）。CRuby は字面の `self.` だけを許すので、
  `(self).m` や `o = self; o.m` は NoMethodError（test_method の test_visibility）。呼び出し点に「字面が self」の印が要り、send の本道に触る。

## 未: define_method のブロックから外に出た Proc の super / eval の class 本体の __method__ (2026-10-17)
- `define_method(:m) { Proc.new { super() } }` の Proc を m が戻った後に呼ぶと "super called outside of method"
  （CRuby は親の m を呼ぶ、Bug #4881）。define_method の super は実行中の入口 c->dm_entry で探すので、戻った後は NULL。
  Proc に入口を持たせると Proc 1 つ 8 バイトと呼び出しごとの分岐 1 つが増えるので見送り中。test_method の 1 件。
- メソッドの中の `eval("class X; __method__; end")` が外側のメソッド名を返す（CRuby は nil）。test_method の test_callee。

## 未: 正規表現のメモ化（CRuby 3.2 の ReDoS 対策）が無い (2026-10-17)
`'test1-test2-test3-test4-test_5'.match?(/^([0-9a-zA-Z\-\/]*){1,256}$/)` が astrogre では指数時間で止まる（CRuby は
Regexp のマッチキャッシュで線形）。CRuby の test/ruby/test_regexp.rb の test_cache_opcodes_* がこれで止まる。
astrogre に (位置, 分岐点) のメモを入れる大きめの作業。

## 未: TracePoint の残り (2026-10-16) — スコープ表では範囲外、ベストエフォート
100% 互換は狙わない（AOT の SD は実行中に解釈系へ戻れない）。rubyspec の core/tracepoint（76 例）は通過率に数えない。
実装（builtins/tracepoint.c）: parse がユーザコードの文の先頭（prism の newline フラグ、1 行 1 回）と def / ブロック /
class の本体を記録し（head.line = 記録番号）、有効化した瞬間にユーザコードの全ノードを解釈系の dispatcher に戻して
記録したノードだけ korb_trace_dispatch に差し替える（無効化で戻す、method_serial を上げ AOT の直接呼び出しを外す）。
無効時に実行される命令は増えない（fib で ±0）。parse は記録の分 +0.9〜1.3%（net/http の require / 10 万行の -c）。
- :c_call / :c_return は 10/23 に入れた（done.md）。残り: 大域の組み込み（puts・p・require など KORB_METHOD_BUILTIN）と
  特殊化された組み込みの直呼び（Class#new の KORB_IC_NEW、演算子の node）には出ない。CRuby が Ruby で書く組み込みの中の
  呼び出し（Integer#times の < / succ）は koruby では C なので出ない。:call / :return だけを有効にしたときは、CRuby が Ruby で
  書く組み込みの :call が出ない（IC を外すのは C のトレースのときだけ）。power_assert の block_test は失敗 10（値の拾い漏れ）。
- define_method に渡したブロックの入口に lambda の印を付けるので（10/23 から定義の時点で）、同じ proc を普通に call したときの
  `return` も lambda のように止まる（CRuby は define_method が lambda 化した写しを作り、元の proc は proc のまま）。
- メソッドの中の、外の変数を読まない proc の binding は cref を持たない（定義元の手がかりが proc に残らない）。
- （旧）:c_call / :c_return は発火しない（C メソッドの呼び出し口が多数あり、無効時ゼロのまま全部に置く手がない）。rubyspec 1 例。
  10/23: power_assert（test-unit の assert { } の値の表示）が読み込み時に `TracePoint.new(:return, :c_return) { … }.enable { __id__ }`
  で c_return を確かめ、取れなければ LoadError（w15 の power_assert 5 ファイル）。案: C の呼び出しのトレースが有効な間は
  method_serial を進めて IC を外し、C の entry を IC に入れない（遅い経路の korb_dispatch_method だけで発火）。特殊化された
  組み込み（SDI）の直呼びは trace_swap と同じく node の dispatcher を差し替える必要がある。
  10/23 に読んだ呼び出し口（korb_send.c）: IC の inline CFUNC 呼び出し 4 か所（146・184・248・289）、ブロック付きの
  korb_blk_cfunc_call（always_inline、dispatch_method を通らない）、super の CFUNC（4209）、korb_dispatch_method の CFUNC 枝（3155）。
  IC に入れないだけでは korb_blk_cfunc_call と super が残る。korb_cframe_enter は framed の呼び出しだけで、無条件の入口にならない。
- 有効化した時点で走っているフレームの、同じ node_seq の残りの兄弟には効かない（ASTro は子の dispatcher を親の
  dispatch 開始時に読む）。後から dispatch される文（begin の中、呼んだメソッド）には効く。AOT では走っているフレームの
  融合 SD 全体が対象外。
- :a_call / :a_return、:fiber_switch、:call の parameters（instance_method から取る近似）、TracePoint#instruction_sequence。
- :raise は Kernel#raise だけ（C の korb_raise からは出ない）。:line の 1 行 1 回は文の並びの中だけで見る。

## 未: 外側の変数を読まないブロックの Proc#binding に引数・局所変数が無い (2026-10-16)
`def t(a) = -> {}; eval("a", t(1).binding)` が NameError。cap_depth == 0 のブロックは身元だけの env
（n = 0）を作り、フレームを escape させない（return 時の局所変数の写しを省く高速化）。Proc#binding のために
常に写すと proc を作るメソッドの return がすべて遅くなる。rubyspec core/proc/binding_spec 1 例。
2026-10-16 に実装して測った: 非捕捉ブロックの Proc 生成 1 回 +約 270 命令（+22%）で却下（~/ruby/src/ideas/rejected/koruby-proc-binding-nocapture.md）。

## 既存: WASI ビルドが execinfo.h で止まる (2026-10-16 確認)
korb_runtime.c の `#include <execinfo.h>`（EXPERIMENT acct45、2026-10-09 master）が wasm32-wasip1 に無い。
正規表現部分（build/libkoruby-regex-wasm.a）だけは今回の変更後もビルドできることを確認。
2026-10-28（branch astro-bonsai）: execinfo・dladdr・F_DUPFD・syscall・`__builtin_return_address`（acct48 の束縛は WASI では
しない）を外し、`astro_ld_call_reset` / `korb_cext_dsize` を wasi_missing.c に足してリンクまで通した。wasmtime で `-e` 実行を確認。
残り: wasm32 の `long` が 32 bit であることによる警告が 8 か所（korb_runtime.c:556-575・24989、arithseq.c:137、enumerator.c:1392、
string_ext.c:617・925、time.c:1545。`-Wshift-count-overflow` / `-Winteger-overflow` / 常に真の比較）。2^31 を超える整数で誤動作しうる。未調査。
2026-11-11 観測（bonsai の trace 版 koruby.wasm・wasmtime）: fixnum の範囲内でも `2**31` → `-2147483648`、`2**32` → `0`、`2**40` → `0`、
`10 * (2**31)` → `-21474836480`（`1 << 40` と `+` は正しい）。wasi/README の「fixnum に収まる限り CRuby と一致」に反する。`**` の経路のどこかで
`long` に落ちていると思われるが未確認。円周率の栓抜き算法（多倍長が要る）は wrap 契約の外なので、それとは別件。
同日、wasm だけで落ちるもの: rubykon（ruby-bench の lib を 1 ファイルに展開、`srand(42)`・9 路・MCTS 300 回）が
`Rubykon::GroupTracker#join_group_of_friendly_stones` で `undefined method 'connect' for nil`（native は CRuby と一致）。上の整数の件と同根かは未確認。
再現: `~/ruby/src/trials/2026-10-28-ast-bonsai/tmp/rk/run.rb` を `wasmtime run --dir . koruby.wasm --plain run.rb`。
2026-11-11（master 6d69b3f1 に載せ替え）: 上の WASI 修正を master に入れた。master の wasm は起動時に
`aro_gc: pinned space: Invalid argument` で落ちていた（fe8808ed のピン領域。8 GiB が 32bit で 0、wasi-libc の mmap が
MAP_NORESERVE を断る）ので gc_pinspace.h で 32bit は 64 MiB・NORESERVE なしにした（wasi/README「32bit で踏むもの」）。
同日、bonsai の optcarrot bundle（trials/2026-10-28-ast-bonsai/data/optcarrot_run.rb、生成 PPU 埋め込み・30 フレーム）を
`--aot-compile` してから `--compiled-only` で走らせると、body 'run'（DISPATCH_node_seq）で compile-miss（rc 7）。~/ruby/astro の
binary（11/10 build）でも同じなので既存。`--compiled-only` なしの AOT 実行は checksum 60838 で plain と一致。未調査（焼き順か hash か）。

## 既存: astrogre の tests/regex_test.rb が `[\xNN]` の compile で止まる (2026-10-16 確認)
`ASTrogre.compile` が "failed to parse pattern: [\xNN]" で ArgumentError。HEAD の astrogre を別ディレクトリに
展開しても同じなので今回の変更とは無関係。

## 未: ObjectSpace.trace_object_allocations の残り (2026-10-16)
実装: 記録中は GC の `stress` を立て間隔を最大にして全割り当てを aro_gc_alloc_raw に通し、そこの alloc_hook
（共有ランタイム、既定 NULL）が TracePoint の文の記録（いま走っているユーザコードの文とそのフレーム）から位置を取り、
弱い表 alloc_tab（GC の移動に追従）に入れる。無効時の速い経路は不変。
- 位置は文の粒度（同じ文の中の別の行の割り当ても文の行）。prelude で書いた組み込みメソッドの中の割り当ては
  呼んだユーザの文とメソッドに付く（CRuby は C メソッドに付く）。
- 記録の開始時点で走っているフレームの残り（AOT では融合 SD 全体）は記録されない（TracePoint と同じ制限）。
- 記録中は GC の閾値が適応せず、realloc の in-place も使われない（stress の副作用、記録中だけ）。copy GC 以外は未対応。

## 未: autoload 中の定数をノードのキャッシュ経由で見る他スレッド (2026-10-16)
const_get / const_source_location は読み込み中のスレッド以外には未定義に見せて require で待たせるようにした
（vm->ald）。`Foo::Bar` のような定数ノードは探索結果をキャッシュするので、読み込み中のスレッドが先に
キャッシュを埋めると他スレッドが中身の無いモジュールを掴みうる（rubyspec は const_get だけで確かめる）。
## 未: 外の変数を使わないブロックの binding がメソッドの引数を見ない (2026-10-16)
`def o.m(some) = -> {}; eval("some", o.m(1).binding)` が NameError（CRuby は 1）。何も捕まえないブロックは
環境を作らない（メソッドが戻った後はフレームが無い）。直すとブロックを作るたびに環境を確保することになり遅く
なるので見送り。spec: core/proc/binding_spec。

## 未: eval(str) の中の yield / block_given? / bare super / return が binding のメソッドに届かない (2026-10-16)
- (2026-10-27 修正) `def m; eval("yield"); end; m { }` が LocalJumpError（`block_given?` も false）だった。eval / binding を
  呼ぶメソッドはブロックの 3 つ組を確保し、eval の yield / block_given? / defined?(yield) は binding の段を通ってその組を読む。
  メソッドが返った後の binding からは未（上の 10/27 のまとめ）。
- (2026-10-16 修正) eval の素の `super` は binding のメソッドの引数並びで `super(a, b: b, &blk)` に書き換えて
  parse、eval の最上位の `return` は binding の鎖の最初の lambda 本体かメソッドへ。匿名の `*` / `**` / `&` を
  持つメソッドからの eval の素の `super` は未対応のまま。

## 検討: codeql の value_param.ql（引数の korb_value を may-GC 呼び出しの後に使う）を gate に入れるか (2026-10-15)
- korb_puts_one_to が変換の呼び出しの後で引数 `v` を根に戻していた（2cab5fb8 で修正、STRESS+PURGE で SEGV）。
  value_read_after_gc は局所変数だけを見るので検出しない。value_param.ql は README で「gate 外の実験」。
  全体に流すと 20 分以上かかり、件数・誤検出率は未計測。
- 2 件目: korb_fire_method_added の definee が性能警告（ユーザの Warning.warn を呼びうる）をまたいでいた（2026-10-17 修正、STRESS で SEGV）。
- 3 件目: korb_io_rs_check の区切り `sep` が korb_io_read_enc（読み出し変換器の用意で send・割り当て）をまたいでいた（2026-10-19 修正、STRESS+PURGE で SEGV）。
  3 件とも「引数の値 → may-GC 呼び出し → 引数を使う」で、gate 化の費用（全体 20 分超）を測る価値は上がっている。
- 2026-10-21: 種を「関数自身が slot に置いた引数」に絞った parked_param_after_gc.ql を gate に入れた（30 秒、codeql/README §8）。
  slot に置かない引数（上の 3 件の形）はまだ見えない。

## 未: `for x in obj` の each に渡るブロックの Proc#source_range / #syntax_tree (2026-10-15、10/21 に残りを整理)
for は obj.each にブロックを渡して回す（korb_for_each）。範囲も 10/21 から、両端が Integer なら配列を作らずに数え、
それ以外（endless・Float・String）は each で回す（前は to_a で、`for i in 1..` が止まらなかった）。残りは each に渡る
ブロックの Proc#source_range / #syntax_tree（ForNode）が prelude を指すこと（rubyspec 2 例）。

## 未: `--compiled-only` の DOOM が master でも compile-miss (2026-10-14)
- 合併前の確認で見つけた既存の差。原因未調査。

## 未: 挿入後に特異メソッドで #hash を変えたクラスのキーが Hash で引けてしまう (2026-10-06)
- `h = { K => 1 }; class << K; def hash = 7; end; h[K]` → CRuby は nil（挿入時のバケットと違う）、koruby は 1。挿入時に hint を記録しない経路で入ったキーは、後の #hash を比べずに eql? で見つかる。master でも同じ。

## 未: prelude の Ruby 実装が backtrace / 警告の位置に出る (2026-10-06)
- Monitor#mon_exit を所有者以外が呼ぶと、CRuby は 'Thread::Monitor#exit' 1 段、koruby は 'Monitor#mon_check_owner' と '#exit' の 2 段。

## 未: `[]` まわりの小さな互換差 (2026-10-04)
- Hash の既定値ブロックが `h[:x]` の中で raise したとき、backtrace_locations に CRuby に無い `Hash#[]` の C フレームが 1 段多い（[1, 3, 3] vs [1, 3]）。
  （行番号 0 になっていた不具合は ea2307d7 の次の commit で修正: korb_cfunc_ic_call が flink 用の関数に生の行番号を渡していた）

## 未: t/hand/hash_mutated_key.rb がまれに CRuby と食い違う (2026-10-04 記録、2026-10-05 に 4 回目)
- 2026-10-20 の make test（s95、並列 16）でも 1, 3, 4 行目が食い違った。単独 5 回は一致。
- 挿入後に変更したキーで引くと、CRuby は（挿入時の #hash のバケットなので）見つからないが、まれに koruby は見つける
  （出力の 1・3・4 行目）。make test の全体（並列・負荷下）で g6c43・gf8ce・2026-10-04 の 3 回。単独では 200 回・40 回とも再現しない。
- 4 回目: gemb4（koruby-embhash a382ce46、負荷 20 超）で 6 行目。同じ binary と 9783214a を単独で 40 回ずつ流して 0 回。
- 5 回目: gdup1（koruby-dup、2026-10-06）で 1・3・4 行目。同じ binary で単独 40 回・GC STRESS 1/7/64・12 並列 400 回とも 0 回。
  #hash はプロセスごとに種が変わる（{a: 1, only: ["x"]}.hash が毎回違う）ので、種に依存する稀な衝突も候補（未確認）。
- 挿入時の hash を覚える khints が、何かの拍子に捨てられて（構造変更で落ちる）線形の eql? 探索になると見つかってしまう、と推測（未確認）。
  GC の時機か並列実行の何かで khints の状態が変わる経路を探す。
- **決定的に再現する近縁（2026-10-06）**: Array キーも O(1) 索引（idx_mask）に入り、索引は挿入時の中身のハッシュで振られる。
  ところが索引の作り直し（`korb_hash_index_build`：負荷率超え・削除後の再挿入など）は**今の中身**で振り直すので、挿入後に変えたキーが
  また引ける。`s = {}; ks = (0...20).map { [_1] }; ks.each { s[_1] = 1 }; ks[3] << 9; 30.times { s[[_1, _1]] = _1 }; p s[[3, 9]]`
  が CRuby nil・koruby 1。CRuby は各エントリの hash を持っていて rehash 以外では振り直さない。直すなら khints（あれば）で振る。
  Hash#dup は 2026-10-06 から索引をそのまま写すので dup 経由では起きない（t/hand/dup_bulk_copy.rb）。
- 同系統の疑い: t/hand/builtin_subclass_hash_eql_caseeq.rb（独自 #hash / #eql? の Array サブクラスをキーにする）が
  gate gsmall14（2026-10-04、wt-flat ea2307d7、全体 make test・並列）で出力 7 行目だけ 1 回食い違った。
  同じ木で全体 make test 2 回・単独並列 200 回とも再現しない。
  g1023d（10/22、master 06ae74cf + 1 バイト系 regexp）では make test で出力 7 行目・STRESS で 9 行目と同じ gate の中で 2 回出た
  （どちらも全体を並列で流す中）。直後に hand/ 全体 3 回・単独 200 回超・STRESS=64 単独 40 回では再現しない。
- 2026-10-23（e486f390 + Range の Bignum 端）: 全体の make test で t/hand/dup_bulk_copy.rb の出力 16・37 行目（`hk[[1, 2]]`：挿入後に
  変えた Array キー、CRuby nil）が 2 回とも食い違った。同じプロセスの 2 周で揃って出るので、プロセスごとの種で決まる衝突と見る
  （単独 6 回は一致）。g1023u の同じ回では dm_super_escaped_proc_1019 の 12 行目も 1 回だけ違ったが、こちらは別件（BINARY の定数名で
  名前の先を読んでいた、e486f390 の後に修正）。
  g1023p（10/23、master 13d9943a + Time の usec）の STRESS でも出力 7 行目が 1 回（make test は通常どおり）。

## 未: gem drop-in (w13) で見つかった残り (2026-09-28)

- **thread の rep が解放されない**: 終わった thread の stack は解放・再利用するようになった
  (b888cfe9) が、`struct korb_thread` は `vm->thread_list` に残り、Thread handle も GC root
  のまま。作った thread の数だけ ~700 B と root scan が増える。解放するには handle を弱参照に
  して (korb_weak_walk)、rep を指す所 (Mutex#owner、joiners、Queue/CV の待ち行列、blop) を先に
  外す必要がある。計測: `trials/2026-09-19-gem-dropin/bench/thread_reap`。
- ~~**正規表現が UTF-8 以外の多バイト符号化を知らない**~~ (2026-09-28 済): ASCII 互換の多バイト符号化
  (Shift_JIS / EUC-JP ...) の subject は UTF-8 に写して照合し、位置を元のバイトに戻す（UTF-16/32 と同じ
  `korb_re_exec_wide` の経路、Unicode に無い文字は私用領域の符号点）。残り: `\w` などの文字クラスは
  Unicode 基準なので Onigmo の SJIS 表と細部が違いうる（未確認）。
- **捕獲グループ 256 個以上は RegexpError**: CRuby (Onigmo) は 32767 まで。以前は 32 個超で
  メモリ破壊 (ipaddress で SEGV)。
- **UTF-8 → EUC-KR の変換器が無い** (erb test_erb_m17n の 2 例、ConverterNotFoundError)。
- ~~**ブロックの `$~` が定義元メソッドのものにならない**~~ (2026-09-29 済): `$~` を触るブロックの本体を
  node_bref_block で包み、定義元フレームより上で最初に積まれた bref エントリ（= 定義元の値）をセルに入れて走らせ、戻りで書き戻す。
  残り: 定義元メソッドが返った後の Proc は今のセルを読む（CRuby はメソッドの env に残った `$~`。
  `def m = ("pp" =~ /(p)/; proc { $1 })` の後に別の match をして `m.call` → CRuby "p"、koruby は後の match）。
  入れ子のブロックが両方 match すると内側は外側の変更前の値を見る（近似）。
- ~~**BREAK が initialize から漏れる**~~ (2026-09-28 済): 元は生成器の sink が Fiber を跨いでいたこと（0f884fb4 で修正）。
  ブロック無しの `.new` も BREAK を捨てずに伝播するようにして biz 全一致を確認。
- **main の特異メソッドが一部しか無い** (w16 ruby2_keywords 1 行は 2026-09-28 に `to_s` / `inspect` / `ruby2_keywords` を特異メソッドにして済): CRuby の main は `include` / `public` /
  `private` / `define_method` / `using` / `ruby2_keywords` / `to_s` / `inspect` を特異メソッドで持つ
  (`main.method(:include).owner` が main の特異クラス、`singleton_methods` が `[:inspect, :to_s]`)。
  koruby は Kernel の global と `klass == KORB_NIL` 判定の特別扱いなので、`method(:include)` /
  `method(:ruby2_keywords)` が NameError、`respond_to?(:ruby2_keywords, true)` が false だった。残り: include / public / private /
  define_method / using は C の特別扱いのままで、`main.method(:include)` は NameError（引数無しの `private` は呼び出し側の既定可視性に
  効く必要があり、委譲する特異メソッドでは置けない）。

## 未: make test（rubyharness）に残る CRuby との違い (2026-09-29)

- ~~**prism が古い**~~: koruby_precise だけ CRuby master と同じ prism (13325f5c3 = 1.9.0) に移した
  （docs/v2_spec.md §5.1）。`syntax/pattern_000.rb` は両者とも SyntaxError で一致。naruby/prism を共有する他 sample は 1.4.0 のまま。
- **`p` が Array サブクラスの #inspect を呼ばない**: `class A < Array; def inspect = "x"; end; p A[1]` が
  CRuby "x"、koruby "[1]"（Sexp が `[:lasgn, …]` と出る。ruby2ruby 系の出力比較に効く）。
- **SyntaxError になるべきでないもの**: `# encoding: bogus` の eval は CRuby では ArgumentError（prism の
  `pm_errors_format` が返す level が ARGUMENT）、koruby は SyntaxError。
- **String#succ の英数字判定が ASCII だけ**: CRuby は符号化の ctype（Unicode の英数字）で右端の英数字を決める
  （`"a\u00e9".succ` は CRuby "aê"、koruby "bé"）。壊れた UTF-8 を含む文字列だけ文字単位の規則にしてある。
- **rindex / byterindex の `\G`**: CRuby は後ろ向き探索で `\G` = 開始位置（stop）。astrogre の scan_start を
  探索位置と別に渡す口が要る（`spec/string_003.rb` 4、`string_014.rb` 38）。
- **小数の utc_offset**: `Time.new(..., 7245.5).utc_offset` は CRuby (14491/2)、koruby は 7245（`time_001.rb` 62）。
- **Float の端無し Range#bsearch**: 二分の順が CRuby と違い値がずれる（`range_000.rb` 63）。
- **トップレベル定数**: koruby は ARGFClass / ArithmeticSequence / StringIO が見え、CRuby は ErrorHighlight /
  MonitorMixin / SyntaxSuggest / UnicodeNormalize / RUBYGEMS_ACTIVATION_MONITOR がある（`module_000.rb` 10）。

## 未: refinement と Enumerator の残り (2026-09-27)

- **省略可能引数の既定値の中で raise したときの backtrace の先頭（2026-10-02 発見、以前から）**: `def raising(a, b = raise(...))` を
  `o.raising(7)` で呼ぶと、CRuby は `backtrace_locations.first.label` が `"C#raising"`（既定値はメソッドの枠の中で評価）、koruby は `"<main>"`。
  korb_invoke_method でも korb_invoke_opt でも同じ（既定値の評価が識別子の設定後でも、フレームのリンクがまだ呼び出し元を指す）。
- **refined なスコープで定義した特異メソッドの super に refinement が効かない（2026-10-02 発見、以前から）**:
  `using R`（R は B#m を refine）の後に `o = B.new; def o.m(x) = "o(" + super + ")"` → CRuby は `o(R(B#m…))`、koruby は R を飛ばして
  `o(B#m…)`。CRuby は super の行き先にも呼び出し地点の refinement を当てる。super キャッシュを refinement 下でも効かせた変更の前の
  binary でも同じ（t/hand/super_cache_under_refinements.rb から外した形）。直すときは super キャッシュの鍵に地点の refinement 集合が要る。
- **トップレベルが home のブロックの refinement**: 別ファイルのメソッドが yield するブロックは、書かれたメソッドの
  refinement 集合で走るようにした（`korb_block_home_refinements`、vm->refine_cross 表）。home がファイルの
  トップレベル（メソッドの外）だと集合を引けず、呼び出し先の集合のまま走る。
  `using R; [[1]].each_with_index.map { |x, i| x.refined_m }` が NoMethodError（CRuby は refine が効く）。
  ファイル単位の集合を持つ必要がある。w12min/A/02・02b・B/24 の最小化はどれもこの形（実 gem はメソッド内なので直った）。
- **Regexp リテラルが評価のたびに新しい Regexp を作る**: `3.times.map { /a/.object_id }.uniq.size` が 3（CRuby は 1、
  `/o` 付きも 1）。identity の違いに加え、毎回 source String のコピーと Regexp の alloc。node は VALUE を持てない（AOT）ので
  fstring 表のような vm 側の表が要る（ただし CRuby はサイトごとに別物: 同じ文字列の別リテラルは equal? でない）。
  UTF-8 固定の判定（KORB_RE_U8FIX）はこのためリテラルだけ parse 時に node の flags へ焼いている。
- Regexp の encoding 検査の残り（w12min/A/05b・05c）: `Regexp.new("\\u00C0", Regexp::NOENCODING)` / `/\u00C0/n` を拒否しない、
  `\u`≥0x80 と UTF-8 でない生バイトの混在（`Regexp.new("\\u00C0\xFF".b)` 等 4 形）を拒否しない、リテラル `/\xFF/` が
  SyntaxError にならない、`Regexp.new("\\p{Alpha}".b)` が BINARY 固定にならず astrogre が `\p needs UTF-8 mode`。
  `/i` が非 ASCII を case fold しない（`/À/i =~ "à"` が nil）。
- ~~別スレッド / Fiber で呼んだ `&b` の Proc の `break`~~ → Proc に作成時の (thread, fiber) を記録して LocalJumpError
  （DRb test_05_break が通った）。残り: **同じスレッドで、そのメソッドが return した後**（下）。
- ~~`&b` で受けたブロックの `break` が、そのメソッドが return した後だと LocalJumpError にならない~~ → Proc に受けたメソッドのフレーム（基底と ID）を記録し、break の時点で呼び出しの鎖を辿って判定（残り: 同じメソッドが同じ番地で呼び直されていると生きている扱いになる。Thread.new のブロックの break）。旧記述: `def get(&b) = b; pr = get { break :done }` の後 `[1].each(&pr)` は :done を返し、`pr.call` は
  toplevel まで伝播して rescue できない LocalJumpError。`proc {}` / Proc.new の Proc には brk_orphan が付くが、メソッドの
  `&b` 引数で Proc 化したものには付かない。block literal で渡された（FWD でない）&b を、そのメソッドの return 時に
  orphan にする形が候補（転送された &pr を印付けしてはいけない: 外側の呼び出しはまだ生きている）。
- 大きな入力で選択肢の `*`（`"(?:[^%&"]|%NAME;|&NAME;)*"` など、class でない body）が astrogre の generic rep で
  1 反復 1 C フレームになり stack overflow（rexml parse/test_entity_declaration・test_attribute_list_declaration の
  linear_performance）。設計検討中。
- **UTF-16/32 の Regexp は UTF-8 に decode して offset を戻す方式**（builtins/regexp.c korb_re_exec_wide）。subject の decode は
  VM に 1 entry の cache（中身の memcmp で検証）で、大きな UTF-16 CSV の parse はまだ O(n²)（8000 行 1.36 s、CRuby 0.03 s。
  memcmp が 61%）。O(1) にするには String の変更 epoch か、astrogre の UTF-16 native 対応か、strscan 側の UTF-8 影コピー。
  既知の差: wide な Regexp#inspect が UTF-8（CRuby は US-ASCII）、StringScanner の pos が文字の途中だと CRuby は raise・
  koruby は繰り上げ、gsub の置換文字列の `\k<name>`、Regexp#names が []。
- Time は subsec を整数 ns（@__ns）で持つ: `Time.at(Rational(2,3)).subsec` が CRuby は (2/3)、koruby は 666666667/1e9。
  iso8601(10) / %N の桁・Time#to_r が違う（time gem test_time の 4 failures）。
- Big5 / GBK / EUC-KR の transcoder が無い（w12 A11、csv test_encoding_with_default_internal）。
- `Enumerator#dup` / `clone` は `next` で外部イテレーションを始めた後なら CRuby は TypeError
  (`can't copy execution context`)。koruby は複製する。

## §0 範囲外 (project policy / user 指定)

これらは TODO ではなく **scope の外**。 触らない。

| 項目 | 理由 |
|---|---|
| Regexp (`=~` / `/.../` / `match` / `scan`) | astrorge 経由で integrate する方針 |
| Encoding-aware String (`String#encoding`, `force_encoding`, multi-byte succ, m17n) | **この行は古い。** 実トランスコーダ (`builtins/transcode.c` + CRuby 生成表) が入り、`encode` / `Encoding::Converter` / ISO-2022-JP / encoding 対応の `inspect` まで動く。残るのは変換表の無い encoding (Big5 / GBK / EUC-KR) と `/s` の SJIS マッチ。2026-09-13 時点で `core/encoding` `core/string/inspect` `core/symbol/inspect` は CRuby と同点 |
| Thread / Mutex / Queue / ConditionVariable / SizedQueue | single-threaded only |
| Fiber Scheduler / Async I/O | 範囲外 |
| ObjectSpace 走査 / 詳細 | excluded |
| GC.* (start / stress 以外の細部) | runtime 内部依存 |
| TracePoint | 範囲外（2026-10-16 にベストエフォートで実装: 無効時ゼロの差し替え方式。AOT の実行中フレーム・c_call/c_return は対象外。rubyspec の数には入れない） |
| RubyVM | 範囲外 |
| NaN-boxing | 値表現変更禁止 (project memory) |
| Refinements (`refine` / `using`) | 言語拡張、 範囲外 |
| Ractor | 並列拡張、 範囲外 |
| ruby2_keywords | 互換性 marker、 範囲外 |
| DidYouMean (NoMethodError 提案) | 別途 |
| Random reproducibility (`srand` で seed 一致) | 範囲外 |
| Process / spawn / fork / `ruby_exe` 子プロセス起動 | 範囲外 (子プロセスを介する spec は skip / 0 pass で許容) |
| IRB (`Binding#irb`) | 対話的 IRB は対象外 |

mspec_shim はこの一覧の constant を未定義時に skip 扱いにする。

## 2026-09-26 gem drop-in キャンペーンで出た残り（未着手）

- **eval の中の引数なし `super`**（zsuper）: `def m(a, b:) = eval("super")` が NotImplementedError。
  eval のパーサはメソッドの引数並び（method_params / rest / kw_info）を知らない。binding 表に
  持たせるか、実行時に binding のメソッド entry から組む（rubyspec core/kernel/eval_spec 1 例）。
  匿名 `*` / `**` / `&` / `...` の転送と `super(args)` は対応済み（binding 表の KORB_BIND_ANON）。
- **Thread::Backtrace::Location#source_range**（Ruby 4.1、`Ruby::SourceRange`）: 呼び出し位置の
  桁範囲が要る。koruby のフレームは行番号しか持たない（core/thread/backtrace/location/source_range_spec
  113 例が全部 NoMethodError）。Proc/Method#syntax_tree も同系統。
- `:s.to_s.freeze` を CRuby は fstring として扱う（singleton_class / def が TypeError）。koruby は
  FrozenError。62aa8337 でプールに入る fstring だけ TypeError にした残り。
- Ripper のサブクラスのイベント（`class P < Ripper; def on_ident(t)…`）は prism の翻訳器に
  渡っていない（lib/ripper.rb の @impl は素の Prism::Translation::Ripper）。
- Ractor が無い（`defined?(Ractor)` で分岐する gem は別経路を通る。concurrent-ruby map_spec の 1 例）。
- **捕まえたブロックの break が LocalJumpError にならない**（language/break_spec 5 例）:
  `b = capture(&blk) { break }` で capture が戻った後に b.call / yield(&b) すると、CRuby は
  LocalJumpError、koruby は BREAK が外まで抜けて <main> で LocalJumpError になる。`proc { }` /
  Proc.new のブロックは brk_orphan で対処済み（`&b` で作った Proc は作ったメソッドが戻った時点で
  孤児になる — 戻りの境界で判定するには、ブロックの node_entry から定義メソッドの本体を引ける必要がある）。
- **Fiber#transfer でルート Fiber へ戻る経路が swapcontext の失敗に頼っている**: ルートの
  KorbFiberRep は uctx が NULL で、`swapcontext(&here, NULL)` は sigprocmask の段で EFAULT になり
  切り替えずに -1 で戻る — その「戻った」ことで transfer が成立している。入れ子の transfer
  （`Fiber.new { f = Fiber.current; Fiber.new { f.transfer(:x) }.transfer }.resume`）は SEGV / stack
  smashing（core/fiber/current_spec の 1 失敗と同じ）。ルートにも本物の ucontext を持たせるべき。
- **CPU を回している最中の外からのシグナルは OS の既定のまま**（kill）: 未 trap の INT/TERM などを
  例外にするのは pump で眠っている間だけ（ea797363 の次）。CRuby は割り込みフラグをバックエッジ・
  呼び出しで見るので、CPU ループでも Interrupt になり ensure / at_exit が走る。koruby で同じことを
  するには、シグナルハンドラから VM に届く書き込み先（プロセス大域）か、ループ側の検査が要る。
- `$stdout.reopen(w)` 後の STDOUT の EPIPE: CRuby は reopen で「EPIPE で SIGPIPE」の印を落とす
  （捕まらなければ Errno::EPIPE を表示して exit 1）、koruby は fd 1 の rep で判定するので無言で 141。
- 捕まらなかった例外の報告は Ruby を呼ばないので、`#message` / `#detailed_message` の上書きを
  見ない（`def message = ""` の例外で CRuby は "E"、koruby は "E (E)"）。
- simplecov static_coverage_extractor_spec の 1 失敗は prism のバージョン差（koruby は 1.4.0 の
  Prism::Visitor = compact_child_nodes、CRuby master の prism は each_child_node）。
- ~~blocking fd を別の reader が先に空にすると VM 全体が read で止まる~~ → d4fd9f14 で FIONREAD の在庫分だけ読む。
- ~~デッドロックの fatal を C の exit(1) で出している~~ → main thread に `fatal` を raise（ensure / at_exit が
  走る）。ダンプは CRuby の外形だけ（各スレッドの backtrace は出さない）。handle_interrupt で fatal が
  マスクされたままなら従来どおり C から exit（CRuby はそのまま永久に止まる）。CRuby は rescue した後の
  2 回目のデッドロックで止まる（検出が 1 回きり）が、koruby は再度 fatal を出す。
- ~~`Class#subclasses` が組み込みクラスの子を返さない~~ → ad5e2286 で初回に heap を走査して登録。
  走査後に Struct.new / Data.define / Class#dup で作ったクラスが漏れていた（登録しない factory）→ 作る場所で登録。
- `IO#each_line("aa", 1)`: CRuby の IO は複数文字 sep + limit 1 で `["ababa"]`（StringIO は 1 バイトずつで
  koruby と同じ）。CRuby IO 側の癖とみて追わない。`String#each_line` / `#lines` に limit を渡すと
  CRuby は ArgumentError（koruby は受けていた → 直した。block 付き each_line が漏れていたのも直した）。
- Kernel#caller / 例外のバックトレースは作るたびに全フレームのラベルを組む（CRuby は遅延）。
- Proc#binding: 外側の local を 1 つも読まない block の Proc は実 env を持たない (identity だけ)。作った
  フレームが呼び出し連鎖上に生きている間は Kernel#binding と同じ経路で見えるが、フレームが返った後は
  見えない (`def m(a) = -> {}; eval("a", m(1).binding)` が NameError、CRuby は 1)。Proc 生成時に実 env を
  作れば直るが、その Proc を作るフレームの return に close のコピーが乗る。rubyspec core/proc/binding_spec 1 例。
- ~~tool/lib のテスト runner がテストごとに "Leaked file descriptor" (ディレクトリ)~~ → Dir#fileno が開いた fd を
  Dir#close / Dir.open のブロック終わりで閉じていなかった (直した)。残り 1 件: test_gc で fd 100 (anon inode、
  mode 0600) が初出として報告される。koruby が GC / シグナルの初回に遅延で作るもの (未確認)。
- JSON::ResumableParser は未移植 (json 3.0.2 の純 Ruby 移植 lib/json/ext/parser.rb に無い)。
- `{ Regexp.allocate => 1 }` が TypeError にならない（CRuby は #hash の rb_reg_check）。Hash のキーの hash は C
  （korb_value_hash_d）で dispatch の口が無い。未初期化 Regexp をキーにするためだけに hot path は触らない。
- Marshal.dump(例外) の ivar の並びが CRuby と違う（CRuby: mesg, bt, 先に積んだ user ivar, cause, bt_locations。
  raise していない例外も cause: nil を持つ）。load は CRuby の bytes で proc の呼び順まで一致するので相互運用は可。
- Set#merge がサブクラスの #add を呼ばない（CRuby 4.1 は呼ぶ）。
- JSON.generate の深い入れ子: koruby 4,000〜8,000 段で SystemStackError（CRuby の C 実装は 50,000 段まで）。
  lib/json/ext/generator.rb の gen ↔ array/object が Ruby 再帰。gen が省略可能引数を持つので汎用の引数束縛経路
  （korb_invoke_method）を通り、その C フレームが大きかった（エラーメッセージ用の配列: 936 → 424 byte に縮めて
  2,000〜4,000 段 → 4,000〜8,000 段）。明示スタックの反復に書き直すのが本筋。parse は反復なので 100,000 段でも通る。
- 無名クラスの class_eval(String) の中で作ったブロックが外に出ると定数が引けない:
  `pr = Class.new { self::C = 1 }.class_eval('proc { C }'); Other.class_eval(&pr)` が NameError（CRuby は 1）。
  anon_class_block の定数は実行時の self で cref を引くので、instance_exec / class_eval で self が変わると別の
  cref になる。`proc { def m; C; end }` を他所で評価したときの anon_cref_method も同じ（codex r2 の 5 番）。
  ブロック生成時の cref をブロックフレームから辿れるようにするのが本筋。
- Ractor は green thread の上の最小実装（prelude/ractor.rb）: 分離が無い（Ractor 間で任意のオブジェクトが見える、
  Ractor.new のブロックが外側のローカルを参照しても IsolationError にならない）、`shareable_proc(self:)` は self を
  差し替えられない（Proc の self のまま freeze）、move: は無視、Ractor 内の例外報告の場所表示が prelude の行になる。
  ライブラリの「Ractor の中でも動く」テスト（ostruct / delegate / matrix / prime / time / csv / rack）はこれで通る。
- ~~did_you_mean を起動時に require~~ → CRuby 4.1 と同じく autoload、最初の detailed_message で読み込む。
  残り: 未捕捉例外の表示に "Did you mean?" が付かない（C の表示経路は Ruby を呼ばない）。ErrorHighlight は無い。

## 実行中のメソッドを再定義するとそのフレームの file が新しい定義になる（2026-09-28）
korb_class_method_slot は再定義でエントリを使い回す（in place）ので、走っている古いフレームの
backtrace は新しい本体のファイルを名乗る（`def m; require "x"（m を再定義）; m; end` の外側の m が x.rb）。
prelude 由来のメソッドだけは新しいエントリにした（`core` フラグ、irb の Binding#irb）。一般化すると
再定義のたびに orphan が増える（20 万回の再定義で +126 MB / 2.4×）ので見送り。直すなら「いまスタックに
いるか」を安く判定するか、古いエントリを参照数で解放する。

## w14 で見つけた残り（2026-09-28）
- **Marshal.dump のオブジェクトは Ruby の遅い経路**: C の fast path（__marshal_fast_dump）は nil/true/false/Integer/Float/
  String/Symbol/Array/Hash だけで、ivar を持つ普通のオブジェクトが 1 つでも入ると全体が prelude の _dump に落ちる。
  2 万オブジェクト（ivar 2 つ）×5 回で koruby 1.8 s / CRuby 0.09 s（20 倍）。deep copy（Marshal.load(Marshal.dump(x))）や
  parallel のワーカー間通信で効く。**2026-09-28 一部済**: Ruby の dumper が普通の 'o' として書いたクラス（KorbClass.marshal_plain）
  のインスタンスは C が書く（marshal_dump / _dump / 特異クラス / extend があれば Ruby へ）。同じ計測で 1.8 → 0.43 s
  （初回の 1 回は Ruby 経路でクラスに印を付ける）。load 側も 'o' を C で（3.0 → 0.022 s）。残り: Struct / Set / 例外 /
  ivar 付き String などの入ったグラフは全体が Ruby 経路。
- **Fiber スケジューラ**（2026-09-28 一部済）: scheduler は thread ごと、差し替え・thread の終わり・at_exit の前に close、
  Fiber.schedule は #fiber、非ブロッキング fiber の Kernel#sleep と `cmd` の pipe 読みは scheduler 経由（graphql
  nonblocking_dataloader の 2 例）。**残り**: Mutex / Queue / ConditionVariable の block・unblock、IO 一般の読み書きの
  io_wait / io_read、Thread#join、process_wait、address_resolve、timeout_after は scheduler を通らない（その fiber の
  thread ごと止まる）。
- **ObjectSpace.trace_object_allocations**（rspec-benchmark perform_allocation_spec 15 例）。今は NotImplementedError。
  アロケータに hook が無く、moving GC なので obj→位置の表は識別子で持つ必要がある。
- **module_eval(String) で定義したメソッドの Module.nesting** に無名だったモジュールが入らない（定数探索は直した）。
  node_nesting にフレームのオペランドが無い。
- **instance_eval(String) の中で作ったブロックを後で呼ぶ**と、受け手のクラス（自表）の定数が呼び出し元の lexical より後になる
  （2026-09-28: eval 中の読みは CRuby 順 = 特異クラス → 受け手のクラスの自表 → 呼び出し元の lexical → 祖先。後で呼ぶブロックは
  特異クラス → 呼び出し元の lexical → 祖先。この「クラスの自表」は instance_eval だけの規則で `class << obj` には無いので、
  ブロックが instance_eval 由来だと知る手段が要る）。Module.nesting にも特異クラスが入らない。
- **Ripper の翻訳器の忠実度**（prism 1.4 同梱の Prism::Translation::Ripper）: サブクラスのイベント・既定の _dispatch は 2026-09-28 に対応。
  残り: syntax_tree は本物の ripper の scanner イベント列（on_symbeg 等が parser イベントの前に来る）に依存し、翻訳器は出さない（19 ファイル、
  prism 1.9 の翻訳器でも同じ）。rufo は squiggly heredoc の dedent と `__END__` の sexp / lex の差（11 例）と、構文エラーの文言
  （prism の文言、CRuby は parse.y の "syntax error, unexpected end-of-input"）。
- ObjectSpace::WeakMap は 2026-09-28 に弱い表（korb_wmap: map / 鍵 / 値のどれかが死んだ行を korb_weak_walk で落とす）。残り: WeakKeyMap は強参照のまま。
  weakref の test_recycled は GC がスロットスタックを最深点まで走査するため make_weakref(10) の再帰で積んだ死んだ参照が残り、100 回回しても回収されない。
- `class << self` の本体で定義したクラスのメソッドの Module.nesting が `[A]` だけ（CRuby は `[W, #<Class:A>, A]`）。定数は 2026-09-28 に
  特異クラスまで引くようにした（Ascii85::Wrapper の START_MARKER）が、名前で焼いた nesting 自体は特異クラスを表せない。
- **MatchData が対象文字列の写しを持たない**: `m = re.match(line); line.lstrip!` の後で m[1] が変わる（CRuby は凍結した写しを共有で持つ。
  iniparse line_parsing / fixture の 3 例）。2026-09-28 に korb_re_build_md で 4 KiB 以下を写す版を試し、正しく直ったが
  `=~` と match を 200 万回回す micro bench が 1.20〜1.27 s → 1.37〜1.38 s（+10%、ローカルの粗い計測。コストは写しの確保）で取り下げた。
  案: 照合時は文字列に印（String では bit 11 が実質空き）＋ MatchData を弱い表に登録し、印の付いた文字列の変更（KORB_CHECK_FROZEN の遅い経路）で
  表から引いて MatchData の subject を変更前の写しに差し替える。
- 正規表現 /i の Unicode 折り畳み（2026-09-28 に単純折り畳み、10/23 に複数文字への折り畳みを実装: astrogre の unicode_fold.h。
  残りの細部は sample/astrogre/docs/todo.md）の残り: ASCII だけのクラス・リテラルが非 ASCII の相手を持たない（`"\u212A" =~ /k/i`・`"ſ" =~ /[s]/i`。
  バイト bitmap を保つため。クラスに非 ASCII があれば入る）。
- 正規表現の RegexpError の文言でパターン中の不正バイトをエスケープしない（CRuby は `/\c\xFF/`、koruby は生のバイト）。
- UTF-8 の正規表現で `\M-a` / `\xFF` を受け付ける（CRuby は invalid multibyte escape / too short escaped multibyte character）。

## w17 で見つけた残り（2026-09-29）

- **Hash#each / each_key / each_value / each_pair の block なし Enumerator の #size が作った時点の値**（CRuby は受け手に聞き直す）。
  hash.c の korb_hash_each_kv が要素を配列に写して Enumerator を作るため。Array / Set は `to_enum(meth) { size }` で追従する。
- **ruby2ruby**: テストが `Prism::Translation::RubyParser#process` を呼ぶ。同梱 prism 1.4.0 には無い（1.9.0 にはある）。同梱 prism の更新待ち。
- **typeprof**: C 拡張（rbs）が要る。
- **cgi/escape.so**（CGI::EscapeExt: escapeHTML / unescapeHTML / escapeURIComponent / unescapeURIComponent / escape / unescape）が無い。
  cgi gem は純 Ruby に落ちて動くが、test_cgi_escape の 2 テストが omit / 未定義。ERB / Rack の escape は hot path なので C で持つ価値がある
  （CRuby ext/cgi/escape/escape.c 相当、EscapeExt を Escape に prepend・CGI を extend）。
- **ローカル時刻の Time が自分の utc_offset / zone を持たない**（2026-09-29）: 表示のたびに localtime_r を引き、TZ はプロセスの状態頼み。
  新しい local Time を作るとき（korb_time_make_ns）だけ tzset し、派生（ceil / + など）は作られたときの状態のまま描く、という
  近似で rubyspec の time 系は揃えた。CRuby は作成時に vtm に offset と zone を焼き込むので、ENV["TZ"] を変えた後に古い Time と
  新しい Time を混ぜて表示すると koruby だけずれる（新しい方の tzset が古い方の表示も変える）。
- **`$~` を C の組み込みが呼び出し元のフレームに書く判定は名前の一覧**（parse.c kp_note_backref_call）。2026-09-29 に byteindex /
  byterindex を足した（json の Ruby port が `b.byteindex(@re, pos)` で JSON.parse の呼び出し元の `$1` を消していた）。
  残り: `String#[]` / `slice` 以外の Regexp 引数（`str[@re]` は `[]` を一覧に入れると全メソッドが遅くなるので未対応）。

## C 拡張互換層（Track A、2026-09-29〜、docs/c_ext_api_design.md §9）
- 未対応 API: `rb_define_variable`、エンコーディング API（`rb_enc_*`・`ruby/encoding.h` は空）、IO API（`ruby/io.h` は空）。
  ext/openssl は動く（CRuby の test/openssl 35 本が CRuby と同じ要約）。IO の rb_io_t は fd と表だけの最小版、
  エンコーディングは UTF-8 / US-ASCII / BINARY の 3 つだけを rb_encoding として渡している。
- Fiber の切り替えで `c->cext_top` / `c->cext_jmp` を退避していない（green thread はした）。拡張の中から Ruby を呼び、
  そこで Fiber.yield（Enumerator#next など）するとフレームの鎖が混ざる。
- gem の拡張で足りない API（2026-09-29、gem install で拡張抜きになったもの）:
  strscan: Onigmo の構造体（`RREGEXP_PTR`・`onig_search`・`onig_region_*`）/
  stringio: `rb_io_enc_t`・`rb_io_extract_modeenc`・`FMODE_*`・`RBASIC`・`FL_USER*`・`rb_io_puts/print/printf`・`rb_rs` ほか /
  io-console: `rb_io_t` の `pathv`・`rb_io_gets/getbyte/write/close`・`rb_stdin/stderr`・`rb_default_rs`・`RB_WAITFD_IN` ほか。
  2026-09-29 の追加の試し（fast_blank・websocket-driver・ed25519・digest-crc・levenshtein-ffi はビルドされる）:
  puma: `rb_cRandom`・`rb_enc_interned_str(_cstr)` / oj: `RARRAY_CONST_PTR`・`RB_ALLOC(_N)`・`rb_apply`・`rb_ivar_foreach/count`・
  `rb_hash_bulk_insert`・`rb_time_timespec(_new)`・`rb_gc_enable/disable`・`rb_method_boundp`・`rb_obj_method_arity` ほか /
  ox: `RARRAY_PTR`・`rb_range_new/values`・`rb_struct_alloc_noinit` ほか / jaro_winkler: `st_hash` / bootsnap: `DLEXT`・
  `FilePathValue`・`rb_syserr_new_str`（10/29: DLEXT・rb_syserr_new_str・rb_syserr_fail_str を足し bootsnap 1.26 がビルドされる）/ ffi: `rb_thread_create` / zlib: `rb_econv_*`・`rb_mutex_*`・rb_io_* / strptime:
  `OBJ_INIT_COPY`・`rb_time_nano_new` / unf_ext: C++（未調査）。**RARRAY_PTR は要素へのポインタを返す**: 拡張側の VALUE は
  ハンドルなので、要素のハンドル配列を作って pin する読み取り専用の写しが要る（書き込みを反映するかは設計が要る）。
- extconf.rb を koruby で走らせると gem の ext/ に code_store/ ができる（AOT のストアが CWD 相対）。
- `rb_block_call` はいつも catch で包む（rb_iter_break のため）。その固定費（proc 1 個 + catch）を測る。
- **Rails 起動後のメモリが CRuby の 2.6 倍**（2026-09-29、railsbench の config/environment 直後: koruby 262 MiB vs CRuby 99 MiB。
  user 判断で後回し）。smaps: malloc の [heap] 198 MiB（CRuby 59）、GC 領域 47 MiB（22）。massif（ASTRO_GC_STRESS=1e9 で
  領域を小さくして取得）: 生きている malloc 185 MB のうち node_allocate（AST）が 6 割以上、うち node_lit 34 MB・
  node_ary_push 34 MB（巨大な定数配列を要素ごとに lit + push で持つ。mail の Ragel 表と推定、未確認）、korb_class_method_slot
  9 MB、prism の arena 4 MB。案: (1) 全要素が定数の配列リテラルは parse 時に作った凍結配列 1 つのノードに（〜70 MB）、
  (2) NodeHead 64 バイトを削る（line・hash_opt は未使用、dispatcher_name / pool / nholes は特殊化ノードだけ要るか要確認。
  ASTroGen / runtime 共通なので全サンプルに影響）、(3) 呼ばれないメソッドの AST を作らない。
- **--pg-compile は M0 では AOT と同じ「全部焼く」**（実行したかに関係なく parse した全メソッド）。railsbench で C が 8000 個超、
  焼くのに 18 分以上。2026-09-30（f017cfea 相当）にローカル（30 GB）で再試行し、SD 20093 個を書いたところでメモリが尽きて止まった。
  30k 系と同じ記述子の O(N²) が効いていた可能性が高いが、railsbench では未確認（記述子の修正後に取り直す）。実行したものだけを焼く
  PG（PGSD / HOPT、M1）が焼きの量を減らすのは別の話。
- **prelude のフレームの場所がユーザのファイル名で出る**（2026-09-30）: `def test` の前は Kernel#test（prelude/system.rb）が
  `t.rb:8910:in 'Kernel#test'` と出ていた（行番号は prelude のもの、パスは実行中のスクリプト）。error_highlight の
  `callee:` も同じ。CRuby は `<internal:...>`。
- **ruby-bench の各ベンチ dir に code_store/version ができる**（2026-09-30）: `--plain` の本体は作らない（確認済み）。
  ハーネスの子（PATH の `ruby` = --plain なしの koruby、bundle など）が作ると推定、未確認。
- **CRuby の zlib が SEGV する（報告候補、未報告）**（2026-09-30）: `z = Zlib::Deflate.new(9); z.deflate("x"); z.params(9, 0)` で
  CRuby 4.1.0dev（910741083c）が ext/zlib/zlib.c:1948 rb_deflate_params の RSTRING_LEN(nil) で落ちる（#deflate が出力
  バッファを手放した後）。level を変えると同じ経路で Zlib::StreamError（koruby はこちらだけ真似た）。
- **30k 系（ruby-bench の 30k_variables / 30k_ifelse / 30k_methods）の AOT の焼きでメモリが爆発する**（2026-09-30）:
  ローカルで `--aot-compile 30k_variables.rb`（300 メソッド × ローカル 100 個）の koruby 本体が anon-rss 26 GB で
  OOM kill（gcc ではなく koruby の SD 生成側）。sp4（59 GB）では `--pg-compile` の 30k_ifelse / 30k_methods が
  signal 9、30k_variables は 53 GB（GNU time の %M）で通った。結果の値は CRuby と一致（2624）。
  **2026-09-30 に大半を解消**（runtime 199176e4）: hole 記述子の 1 命令が path[192] を抱え、子の記述子を丸ごと
  コピーするので深さの 2 乗で増えていた。path をリテラルへのポインタにして 30k_variables 全体が 4.8 GB / 132 s。
  コピーが 2 乗で増える構造そのもの（記述子の平坦化）は残っている。
- **ruby-bench を回すと root/bin/bundle の shebang が `#!/usr/bin/env koruby_precise` に書き換わる**（2026-09-30、発生条件は
  未確認）: make root の直後の最初の gem 付きベンチで起きる。ロックファイルの BUNDLED WITH（4.0.3）に合わせて bundler が
  自分を root に入れ直すときに、rubygems の既定の shebang（env + ruby_install_name）で書くと見ている。PATH に
  koruby_precise が無いと次の `bundle check` が `env: 'koruby_precise': No such file` で落ちる（/tmp/kz/kbin に symlink を
  置いて回避）。
- ~~**ruby-bench graphql が CRuby の 12 倍（484 ms 対 39 ms、sp4）**~~（2026-09-30 大半済、ローカル 155 ms）: **訂正**: 最初の記録では
  「字句解析が `Regexp#match(str, pos)` を位置を変えて何千回も呼ぶ」と書いたが、呼んでいたのは strscan の遅い経路だった。パターンに
  `$` があると「アンカー付き」とみなして毎回 `rest`（残り全体のコピー、0 埋め付き）に対して照合し、そのたびに UTF-8 検査もしていた。
  `$` `\Z` `\z` は残りに対しても全体に対しても同じ位置に当たるので、遅い経路は `^` `\A` `\G` だけにした（tinygql 5500 → 1385 ms も同じ原因）。
  残る一般論: 部分文字列のバッファ共有（COW）と文字列の coderange キャッシュが無いので、`rest` や大きな `byteslice` を繰り返すコードは
  CRuby より遅い。0 埋めを省く確保（edge の無い型用）は precise_gc の全バックエンドに要る。
- **ruby-bench ruby-json が CRuby の 12 倍（ローカル 1584 ms、修正前 sp4 10791 ms 対 CRuby 133 ms）**（2026-09-30）: 81 倍の
  主因は 2 つで、どちらも直した: (1) 正規表現リテラルが評価のたびに新しい Regexp を作っていた（CRuby は 1 リテラル 1 オブジェクト）
  ので strscan の identity キャッシュが毎回外れ、`\G` 付きの正規表現をコンパイルし直していた（skip 1 回 14 µs → 1.3 µs）、
  (2) String パターンの正規表現をスキャナごとに作っていた（ruby-json は parse ごとに新しいスキャナ）。残りは純 Ruby の
  StringScanner を解釈するコスト（skip 1 回 ~0.9 µs 対 CRuby 0.1 µs、perf は send/dispatch が上位）。詰めるなら
  **StringScanner の scan / skip / match? / check / getch / [] を C で書く**（状態を ivar でなく C 構造体に持つ）。
- **ruby-bench shipit が CRuby の 6.4 倍（sp4 6579 ms 対 1036 ms）**（2026-09-30、ローカル 3303 → 2608 ms まで）: 直したもの:
  (1) `#clone` が特異クラスをコピーするたびに `method_serial++`（全メソッドキャッシュが外れる、~700 回/s）→ その場で作った特異クラスなら
  上げない。定数表全体の走査も、定数を持ったことのあるクラスだけに。(2) `A::B` の private 判定が private 定数の表を線形走査（6.6%）→
  名前のブルームを前段に。(3) 読み込み済みの feature の `require` が `|$LOAD_PATH| x |$LOADED_FEATURES|` の比較 → 末尾一致で候補を先に絞る。
  残り: 新しい特異クラスごとのメソッド探索 miss（korb_mro_seg_find 3.5%、CRuby も同じ miss はするが探索が軽い）、カーネル時間 3.8%（未調査）。
  GC 後に mcache を付け替えて残す案は activerecord / railsbench で差が無く却下（ideas/rejected/mcache-survive-gc.md）。
- ~~**ruby-bench 30k_ifelse / 30k_methods の AOT 焼きが 28 GB を食って終わらない**~~（2026-09-30 済）: sp4 で koruby 本体の RSS 28.7 GB
  （30k_ifelse 1446 s・SD 18237 個、30k_methods 905 s・SD 34121 個で打ち切り）。**原因**（計測で確認）: 穴の記述子（runtime/astro_node.c）が
  子の記述子を丸ごと写し込む平坦なコピーで、しかも全 SD 分を焼きの間ずっと保持していた。クラス本体の `node_seq` は定義の数だけ左に入れ子に
  なるので O(N²)。N=4000 メソッドの焼きを gdb で止めて数えると保存された op が 4517 万個 = 723 MB（本体 RSS 758 MB）。**修正**: 子は参照
  （SPLICE）で持ち、ファイルに書くときだけ展開する。出力の C は 1 バイトも変わらない（preload 2402 SD + 4 本で diff 一致）。
  本体の最大 RSS: N=4000 758 MB → 35 MB、N=16000 8.4 GB → 81 MB。残り: クラス本体の SD は 1 ファイルに N 段の関数が入り、cc1 が
  N=16000 で 6.8 GB（ccache が無いとき）。trials/2026-09-30-koruby-bake-memory。
  最初「全部焼く --pg-compile の限界」と説明したが、確かめていない推測で誤り（--aot-compile でも同じに増える）。
- ~~**ruby-bench 30k_ifelse の AOT が遅い: 6941 ms（インタプリタ 226 ms の 30 倍）**~~（2026-10-01 主因は済、sp4 の取り直しは未）: 本体を
  初めて呼んだときの実体化（korb_first_dispatch）が毎回 method_serial を上げて全キャッシュを捨て、そのたびにグローバル表を線形に引き直していた
  （本体の数 × 呼び出し地点の数）。上げずに、古い入口から入り直したら転送する形に。3 段 × 1000 形の最初の反復 270〜330 → 70 ms。
  **残り**: 定常でも AOT（22 ms）が interp（11 ms）の 2 倍。命令数は AOT が少ない（11.3 億 vs 12.2 億）が、iTLB ミス 31 倍・L1 命令ミス 9 倍
  （3000 本体の SD が memfd に散らばる）。huge page / 呼び出し順の配置などランタイム側の話。trials/2026-10-01-koruby-30k-ifelse-aot。
  元の記録:（2026-09-30、sp4、master 754eaa48、
  trials/2026-09-29-rubybench/logs/53-sp4-latest）: 反復ごとに 35.8 → 20.2 → 13.6 → 11.4 → … → 8.9 s と縮む。原因は未調査。
  30k_methods の AOT は 141 ms（インタプリタ 118 ms）で、同じ現象は出ていない。
- **String.new(capacity:) が容量を確保しない**（2026-09-30）: ruby-bench string_malloc_pressure（64 KB × 10 万本）で CRuby RSS 6.3 GB に対し
  koruby 64 MB、時間も 0.04 倍で比較にならない。意味は変わらないが、malloc の負荷試験としては別物を測っている。
- **ruby-bench activerecord: AOT が効かない（sp4: interp 244 ms、AOT 225 ms、CRuby 168、YJIT 61）**（2026-09-30、perf、ローカル interp）:
  send・呼び出しの経路 37%（korb_invoke_method・korb_send_impl_vis・korb_dispatch_method ほか）、ノードの解釈 13%、GC・確保 8%、
  Hash 4%、SQLite + C 拡張層 4〜5%。AOT が消せるのは主に解釈の部分なので効かない。GC は 12 回/s（GC 自体 3.6%）で、そのたびに
  method_serial++ で全インラインキャッシュが外れる（gdb の watch で上げているのは GC だけ）。次: 汎用経路に落ちる呼び出しの種類
  （kwargs / ブロック / super / respond_to? / method_missing）を数えてから直す。
- ~~**AOT の焼きが 3600 s で終わらない 4 本**~~（2026-10-01 原因 2 つを直した、sp4 での取り直しは未）（sp4、754eaa48、
  trials/2026-09-29-rubybench/logs/54-sp4-aot-gemfile）: addressable-equality・addressable-normalize（SD 6005 個で止まる）、mail（9.1 GB）、
  rubocop（61 GB、子込み）。**原因**: (1) 焼きの実行中、require / 文字列 eval のたびに全 SD を all.so にリンクし直していた（25ed62c2 で終了時 1 回に）。
  (2) 巨大なリテラル表（unicode_normalize/tables.rb の Hash、約 2 万ノード）が 20 MB の SD 1 つになり cc1 が 8 分・8.5 GB、rubocop では cc1 が
  40 GB を超えて make が失敗（sp4 で見張りが cc1 を 40 GB で 2 回止めたのを確認）→ efc58bf6 で 1 SD 4000 ノードまで。addressable-equality の
  焼きはローカルで 396 s に（最大の SD 3.8 MB、最大 RSS 7.1 GB はほぼ cc1）。mail・rubocop は未確認。
- ~~**ruby-bench protoboeuf-encode の AOT が実行時に SEGV**~~（2026-10-02 JST 修正、3c8bde3a）: 親の穴の記述子が、同じ名前の子 SD の
  別ファイルの版（最初に保存された版）を展開し、ヘッダの穴の数を超えて pool を書き越していた。記述子を書くときに照合して焼きを止める検査も入れた。
  経緯と再現は trials/2026-10-02-koruby-aot-desc-overrun。
- **optcarrot の AOT が sp4 で 737 → 776 ms**（run 54 の 754eaa48 → run 56 の ef7cd0a6、各 1 回）: ローカル A/B では AOT インライン send で
  −5%（ef7cd0a6 の前後）。間の変更か単発の揺れか未確認。sp4 で 754eaa48 と現 HEAD を同じ回に交互に測って切り分ける。
- **chunky-png の interp が 318 → 397 ms に戻った**（sp4 run 55 → 56）: getbyte / setbyte の専用ノードを AOT だけのインライン send に
  置き換えたため（ノードの種類を増やさない方針、2026-10-01 user）。interp も速くしたいなら node_send の汎用の早道で拾う必要がある。
- **main からの呼び出しの残り**（2026-09-30）: 同じ呼び出しを main と普通のオブジェクトから比べた命令数（1 反復、起動込み）で、
  `send(:f0)` が main 1825 / obj 853（korb_call_send の速い道が klass != nil だけ）、ブロック付き `fb { 1 }` が 1096 / 985
  （main + ブロックは korb_responds_to を毎回）。ruby-bench では熱くないので後回し。undef 後の NoMethodError の文言が
  「for an instance of Object」（CRuby は「for main」、前から）。
- **Module.constants が CRuby と 5 つ違う**（2026-09-29）: koruby に余分 ARGFClass・ArithmeticSequence（内部名が top-level に
  出ている）・StringIO（prelude で起動時に定義。CRuby は require してから）、足りない SyntaxSuggest（CRuby は autoload）・
  UnicodeNormalize（CRuby は起動時にモジュールだけある）。ErrorHighlight の autoload を足すまでは数が偶然 120 で一致していて、
  t/spec/module_000.rb の `Module.constants.size` が 121 になった（make test 13 → 14、fail_base に入れた）。
- **error_highlight の node id は行からの推定**（2026-09-29）: koruby の backtrace は行しか持たない（frame link は 31 ビットの
  即値に行 17 ビット + 距離 12 ビット）ので、`RubyVM::AbstractSyntaxTree.node_id_for_backtrace_location` はファイルを Prism で
  読み直し、例外の name・ブロック・def で 1 つに絞れたときだけ id を返す（絞れなければ下線なし、誤った下線は出さない）。
  残り: 同じ行に同名の呼び出しが 2 つ以上 / 引数の中の呼び出し、eval（module_eval(src, "x.erb", n) の ERB テンプレート）は
  名前のファイルを読むので当たらない（Rails のエラー画面でテンプレートの行に下線が付かない。CRuby は付く）。正確にするには
  呼び出し地点ごとの node id を frame link か側表で持つ設計が要る。
- **MatchData が照合元の String を共有している**（CRuby は照合時の内容の凍結コピー = COW）。`m = re.match(s); s[0, 6] = " " * 6;
  m[1]` が変わった後の文字列から読む。date の C 拡張（date_parse の subx: 照合 → 照合範囲を空白で上書き → m から捕獲を読む）
  が Date.parse で誤った値を返す（Sep → mon 13）。korb_re_build_md で凍結していない subject を複製すると Date._parse が
  CRuby と一致するのは確認済み（2026-09-29、実験は戻した）。単純な複製は照合ごとに O(n) で、ブロック付き gsub が大きな
  文字列で二乗になりうるので、KorbStrBuf の共有 + 書き込み時複製（CHILLED と同じく凍結ビットで関所を通す）を設計する。
  それまで gem install は date の拡張を入れない（operating_system.rb の KNOWN_BAD）。
- `rb_backref_get` / `rb_backref_set` は何もしない。拡張から Regexp#match を呼んだとき呼び出し元の $~ が変わるかは未確認（date を動かすときに見る）。
- pin は gc_copy だけ（`aro_gc_alloc_byte_pinned_raw`）。他の moving backend では RSTRING_PTR が NotImplementedError。
  large object の登録がソート配列への挿入（O(n)）なので、pin が数万を超えると遅くなる見込み（未計測）。
- 代替の lib/digest*.rb・lib/openssl.rb は、拡張を組めない root（CRUBY_SRC 無し・wasm）用の予備。
- 呼び出しの固定費（トランポリン + ハンドル表 + setjmp）は未計測。sp4 で測る。

- **deprecate_constant の警告が CRuby と違う**（2026-10-03 に発覚、未修正）: koruby は `M::Y` を読むたびに位置なしで警告する。
  CRuby は `file:line:` 付きで、同じ地点は 1 回だけ（ループで 3 回読んでも 1 行）。`remove_const` した定数を `const_set` し直すと
  CRuby は remove_const の行で 1 回出して以後は deprecated でなくなるが、koruby は deprecated のまま 2 回出す。
- **AOT の attr_get（`o.v` を attr_reader で）が e10646b9 → e64a6135 で 1 回 102 → 105 命令**（2026-10-03、trials/2026-10-02-koruby-unit-cost
  の「attr_get の退行の切り分け」）。増分は SD 側。L 経路で記号が引けなかったので、P 経路（ASTRO_CS_LOADER_ONLY=0 で all.so を焼く）で
  どの SD かを特定する。
- (2026-11-03) **`Integer.sqrt` の小さな Fixnum も GMP と malloc を通る**: klass_bench3 の scfn が YJIT の 3.8 倍。perf は `__gmpn_sqrtrem` 12%、malloc/free 10%（trials/2026-10-31-method-cache-invalidation 結果 17）。double の sqrt と ±1 の補正で Fixnum を先に返す。
- (2026-11-07) **識別子だけの env（捕獲も `return` も無いブロックの proc）の生存判定が、home が呼び出し点の cursor より深いと破れる**:
  `def mk3 = proc { $~ && $~[0] }; def mk_outer = mk3; def run3(x) = ("zzz" =~ /z/; x.call); "abc" =~ /b/; pr = mk_outer; p run3(pr)` は CRuby が nil、koruby は "b"
  （trials/2026-11-05-koruby-call-paths tmp/hdr/bref_home5.rb）。korb_ep_home_base は `korb_id_get(loc) != env->id` で死んだフレームを見分けるが、識別子は m|FID でフレームごとではなく、
  呼び出し点の 0 書き（base[-4] = 0）は cursor の位置しか消さない。→ 直した: 識別子だけの env も korb_ep_set でフレームに持たせ、出口の korb_close_ret が閉じる
  （n = 0 なら vals なしで closed だけ）。既存の env を共有するときは n を広げる。
- (2026-11-07) `eval("return 1", b)` の b が返ったメソッドの binding のとき、CRuby は LocalJumpError、koruby はトップレベルの return として静かに終了していた
  （korb_eval_return_target が閉じた env で NULL = 最寄りのメソッド）。→ 直した: 返った home（メソッド / lambda）は KORB_RETURN_LAMBDA_GONE で LocalJumpError、
  返ったブロックは home まで辿る、MAIN の binding はトップレベルの return（TOPLEVEL_BINDING をメソッドの中で使っても script が終わる）、ブロック経由で MAIN に着いたら LocalJumpError。
  t/hand/eval_return_binding_home_1107.rb / eval_return_toplevel_binding_1107.rb。
- (2026-11-11) **`"a\0".force_encoding("UTF-16LE") == "a\0"`（UTF-8）が koruby で true、CRuby は false**（trials/2026-11-07-koruby-pgo
  src/streq_fx.rb の pair 25。koruby-rbgap c9c95bc5 の前の木でも同じ）。korb_value_eq の korb_str_eq_bytes は encoding が違っても全バイトが
  0x80 未満なら等しいとするが、CRuby の rb_str_comparable は ASCII 互換でない encoding（UTF-16/32）の文字列を 7bit と見ない。
  korb_value_eq は vm を持たない（Hash のキーの経路）ので、ASCII 互換かを表引きせずに分かる形（encoding の番号の範囲など）で直す。
- (2026-11-11) **`Array.new(n, default) { }`（Array のサブクラスの `super(a, b)` からも）の「warning: block supersedes default value argument」が、CRuby は呼び出しごとに
  ファイルと行付き、koruby は位置なしで、回数も少ない**（trials/2026-11-07-koruby-pgo src/bisubinit_fx.rb、5 回呼んで CRuby 5 行・koruby 3 行。
  koruby-rbgap 37816ca0 の木でも同じ）。koruby の警告がどこで間引かれているか（一度きりの印か）は確かめていない。
- (2026-11-12) **クラス本体で書いた define_method の本体で未定義の名前を呼ぶと、NameError の文を作るところで SEGV することがある**:
  trials/2026-11-07-koruby-pgo の src/f30_fx.rb の初版（`class DA; x = 10; define_method(:d0) { x } ... end` の後で `class DA; define_method(:d1) { |a| a - x }; end`
  を開き直し、`o.d1(100)` を呼ぶ。CRuby は NameError）。korb_call_impl → korb_frame_local_names → korb_scope_outer → korb_scope_at_handle が 0xa8 を読む。
  ブロックの EP が、もう戻った 2 回目のクラス本体のフレームを指している（korb_block_bodied_p の注釈の「depth-0 の Proc が返ったフレームへの生の link を持つ」）と見るが未確認。
  入口（node_dm_entry）を作らない版でも同じく落ちるので F30 の前からある。小さく切り出した形（tmp/f30gate/repro/d.rb・e.rb）では落ちず、スタックの残りの値による。
- (2026-11-12) **TracePoint の :call / :return が、define_method のメソッドから `super` で入った define_method のメソッドでは出ない**:
  `class DA; define_method(:d1) { |a| a }; end; class DB < DA; define_method(:d1) { |a| super(a) * 10 }; end` を TracePoint(:call, :return) の下で
  `DB.new.d1(2)` すると CRuby は [:call, :d1] を 2 回、koruby は 1 回（trials/2026-11-07-koruby-pgo src/f30_fx.rb の初版、F30 の前の binary でも同じ）。
- (2026-11-12) **`Thread.current` を消した後のトップレベルの `Thread.current` の NoMethodError で、バックトレースの先頭が `'Fiber.scheduler'` になる**（CRuby は `'<main>'`）。
  `class << Thread; remove_method :current; end; Thread.current`（trials/2026-11-07-koruby-pgo src/f31_fx.rb の初版、F30 の前の binary でも同じ）。prelude の枠の名前が漏れている。
- (2026-11-14) **1 つのクラスの祖先は `KORB_MRO_MAX` = 1024 個まで。超えた分は黙って切り捨てる**（korb_linearize_mro_d の `n < max`）。
  256 だったのを、TRICK 2025 の 05（自分を 255 回 load して Object の祖先が 260 個になる）のために上げた。CRuby に上限はない。
  超えたら例外にするか、バッファを伸ばす。korb_warn_alias_prepended だけは 64 個のまま（警告を出すかどうかの判定）。
  - (2026-11-15) 祖先のバッファ（`korb_value [KORB_MRO_MAX]` = 8KB）は C スタックに置かない。スタックに置いた版は、Fiber / Thread の上で
    SystemStackError を rescue した中のクラス操作（`Object.new` だけでも）が必ず SEGV した: rescue は番人のページの下の 48KB で走り、
    korb_linearize_mro_d は superclass ごとに再帰して 1 段 9.3KB を使った。256 の頃（1 段 2.4KB）も階層が 20 段を超えると同じ形で落ちていた。
    今の形: 読むだけで Ruby もアロケーションも走らない所（korb_vis_clone_source・korb_super_new_skip_p・korb_class_find_dedup・
    Module#include?）は `KORB_MRO_PEEK` = クラスの平坦な MRO のキャッシュをそのまま読む（写さない）。ほかの読む所は `KORB_MRO_OF`
    （korb_runtime.c `korb_mro_copy`）= キャッシュをその個数ぶんだけ malloc に写して出口で free。キャッシュが外れたときの並べ直しは
    VM に 1 本の 8KB（`vm->mro_scratch`。linearizer は Ruby を呼ばず thread は green なので入れ子にならない）。
    バッファに書き足す 2 か所（Class#ancestors・Method#super_method）だけ毎回 8KB の `KORB_MRO_BUF`（context.h）。
    8KB の malloc は tcache に乗らず 1 組 ≈ 500 命令: 全部 8KB を借りる版は extend +12% / Class.new + include +32%、個数ぶんの写しだけの版でも
    railsbench の起動が +0.9%（korb_vis_clone_source が起動中に 50 万回写した）だった。今の形は railsbench の 1 反復 −0.05%・起動 −0.09%。
    korb_linearize_mro_d は 2 本目のバッファを持たない: 先に superclass のキャッシュを埋め（そのとき buf を下書きに使う）、キャッシュから写す。
    テストは rubyharness/t/hand/sstack_rescue_mro.rb、数字は trials/2026-11-15-bonsai-eval-merge-perf。
- (2026-11-14) **組み込みクラスのメソッド名を alias_method で入れ替えると、Ruby で書いた prelude が入れ替え後の名前を呼んで落ちる**:
  TRICK 2025 の 12（yhara）は Integer / Float / String / Array / Enumerator / Range / Kernel の全メソッド名を回す。stdout は CRuby と同じだが、
  終了時に `'Kernel#instance_variable_set': wrong number of arguments (given 1, expected 2)`（`'Fiber.scheduler'` から）で status 1。
  CRuby の内部は C の呼び出しなので名前を引かない。prelude の中の呼び出しを名前で引かない形にする手が要る
  （trials/2026-10-28-ast-bonsai/tmp/trick/out/koruby5/12-slide）。
- (2026-11-14) **WASI: `/dev/null` が無い**。TRICK 2025 の 05 は最後に `/dev/null` を load し、02 は入力に使う。wasmtime は空の `null` を置いた
  ディレクトリを `--dir <dir>::/dev` で渡す。盆栽のビューアは worker が `/dev` を preopen して空の `null` を置いている。koruby 側で `/dev/null` を
  特別扱いはしていない。
- (2026-11-14) **wasm: 深い再帰は koruby の SystemStackError より先にエンジンの呼び出しスタックが尽きる**。koruby の番人（`c->cstack_limit`）が
  見ているのは線形メモリ上の shadow stack（16 MiB）で、wasm の関数呼び出しのフレームはエンジン側の別のスタックに積まれ、koruby からは見えない。
  - `def f(n) = f(n + 1)` は wasmtime で `wasm trap: call stack exhausted`（既定でも `-W max-wasm-stack=33554432` でも）、Chrome では
    `RangeError: Maximum call stack size exceeded`。今回の変更の前の wasm でも同じ。
  - TRICK 2025 の 05（load の入れ子 255 段）: Chrome は 233 行で RangeError。1 段あたりエンジンのフレームが 18 枚で、うち 8 枚が
    DISPATCH_node_seq（文の並びが右に入れ子の node_seq になる、parse.c）。尽きる場所はその上で動く prism の構文解析。
    wasmtime は既定のスタックだと trap、`-W max-wasm-stack=4194304` と `/dev` を渡すと CRuby と同じ 256 行。
  - WASI の `cstack_limit` の予備値を「今の位置の 6 MiB 下」から `__stack_low + 2 MiB`（shadow stack の本当の底から）に変えた。
    前の値だと 05 は wasmtime で 249 行出たところで SystemStackError になった（trials/2026-10-28-ast-bonsai/tmp/trick/out/wasm/05-fizzbuzz）。
  - 却下した手: `-mtail-call`。EVAL / DISPATCH_node_entry などのフレームは消えて 1 段 15 枚になり、Chrome で 233 → 251 行まで進んだが、
    256 には届かない。DISPATCH_node_seq の末尾呼び出しが `return_call_indirect` にならない（RESULT が wasm32 では sret で、IR は
    `tail call` の後に共通の `ret void` へ `br` する形になり、LLVM の wasm backend は ret を複製しない。clang 22.1.0-wasi-sdk、
    trials/2026-10-28-ast-bonsai/tmp/trick/tc/t.c）。tail call の無いブラウザで動かなくなる分の見返りが無いので戻した。
    届かせるには node_seq を本当の末尾呼び出しにする（ASTroGen の生成の形か、文の並びを入れ子にしないノード）必要がある。未着手。
- (2026-11-15) **main thread で SystemStackError を 2 回 rescue すると 2 回目で SEGV**（未修正、master 8f994d48 でも同じ）。
  `def r(n); r(n + 1); rescue SystemStackError; n; end; 2.times { r(0) }` で再現する。CRuby は 2 回とも戻る。
  - 番人のページ（soft guard）は 1 回目の fault で開く（korb_cstack_guard_hit）。閉じ直すのは node_begin の rescue だけで
    （node.def、korb_cstack_guard_rearm）、その rescue がまだ番人の 64KB 以内にいると「後の rescue に任せる」として何もしない。
    いちばん深い枠で rescue して普通に戻る（または throw で抜ける）と後の rescue が無く、ページは開いたまま残る。
    2 回目の再帰は番人に当たらずにスタックの本当の底まで進む。
  - Fiber / Thread は作るたびに自分のスタックの番人を閉じる（korb_cstack_guard_arm）ので、新しい Fiber / Thread では起きない。
    同じ Fiber の中で 2 回やる形は未確認。
  - 閉じ直す場所をもう 1 つ要る（開いている間だけ通る遅い道で。メソッドの出口には置かない）。未着手。
    再現: trials/2026-11-15-bonsai-eval-merge-perf/src/sstack_twice_main.rb。
- (2026-11-15) **Symbol#to_proc 経由で呼んだ Kernel#eval が、呼んだ側のローカル変数を見ない**（未修正）。
  `d = 5; p :send.to_proc.call(self, :eval, "d")` は CRuby が 5、koruby は NameError（`'Proc#call'` から）。`send(:eval, "d")` は通る。
  TRICK 2015 の shinh（`->(&_){ _[_, "eval", …] }[&:send]` の形）がこれで落ちる（trials/2026-10-28-ast-bonsai/tmp/trick/repro/symproc_eval.rb）。
  TRICK 2013 の nari・2015 の ko1_1 は ObjectSpace.each_object（上の「0 を返すだけ」）で出力が空になる。
- (2026-11-15) **wasm でだけ動かない TRICK の作品**（native の koruby は CRuby と同じ出力。trials/2026-10-28-ast-bonsai/tmp/trick/page/all1）:
  - (2026-11-16 直した) 2018 の 10-tompng と 2022 の 01-tompng（金魚鉢）: 本体を組み立てる計算が 2**63 を超える整数を使い、
    wasm の多倍長 backend（KORB_BIGNUM=wrap、64 bit で wrap する）では答えが変わって、組み立てた文字列が壊れ SyntaxError だった。
    native を BIGNUM=wrap で作っても同じ所で同じように落ちた（trials/2026-10-28-ast-bonsai/tmp/trick/wt10・fish）。
    interpreter の wasm を BIGNUM=minigmp（vendor/mini-gmp = GMP 6.3.0 の mini-gmp・mini-mpq、builtins/bignum_minigmp.h）にして直った。
    wasm32 の long は 32 bit なので _si / _ui は 64 bit を分けて渡す包みを通す（native で試すには -DKORB_MINIGMP_NARROW）。
    金魚鉢はさらに `trap(:INT)` が WASI で ArgumentError だったので、WASI でも Signal.trap の登録は受け付けて何もしないようにした
    （シグナルは届かない。名前と番号は builtins/signame.c に出して process.c と共有）。AOT の wasm（`make aot`）はまだ wrap。
  - (2026-11-15 直した) それとは別に、wasm32 では `long` / `uintptr_t` / `size_t` が 32 bit なので、2**31 以上の Integer が途中で切れていた:
    `2**40` が 0、`(2**40).to_s` が "0"、`2**31 - 1` が -2147483649。wrap backend の API が GMP にならって `long` を取り・返していたのと、
    Integer#to_s（korb_fmt_int の uintptr_t）、sprintf の `%ld` に long long を渡していた所、Float の step 数、strftime の幅の合計など。
    backend に値の型 `korb_mp_si_t` / `korb_mp_ui_t`（GMP は long、wrap は int64_t）を足して呼び出し側もそれで受けた。wasm のビルドの警告 17 個は 0 個に。
    整数の probe（trials/2026-10-28-ast-bonsai/tmp/trick/probe32/wide.rb）は wasm と native の wrap で全部同じ。CRuby と違うのは 2**63 を跨ぐ所だけ。
    エラーメッセージの `%ld` + `(long)` は wasm で値が切れたまま（表示だけ）。
  - 2015 の eregon: Fiber を作ると `mmap fiber vslots: Invalid argument`（WASI の mmap エミュレーション）。
  - 2022 の 06-mame: `RangeError: Maximum call stack size exceeded`（上の「深い再帰はエンジンの呼び出しスタックが先に尽きる」）。
- (2026-11-20) **同じ行に `raise` が 2 つあるとき、full_message / 捕まえない例外の表示の下線（error_highlight）が 1 つ目の `raise` に付く**
  （`begin; raise "inner"; rescue; raise TypeError, "outer"; end` で CRuby は 2 つ目の `raise TypeError, "outer"` の引数の下、koruby は 1 つ目の `"inner"` の下）。
  位置を行だけで引いているためと見るが未確認。trials/2026-11-20-koruby-unmerged-branches（8/31 の backtrace の枝の意図を確かめた試験 bt_intent.rb の唯一の差）。
