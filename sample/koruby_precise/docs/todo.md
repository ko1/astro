# todo.md — koruby Ruby 互換性ギャップ

[done.md](./done.md) は実装済み機能と、解決した項目の記録。ここは **未実装 / 不完全 / 既知バグ** の作業リスト。

**user 依頼（2026-11-27）: Cruby 毎回動かすのは嫌だねえ**（user が「やる」と決定（11/27）。gate152 で着手: rubyharness の run_specs.rb に環境変数で有効にする照合先出力のキャッシュを入れる。背景: tools/run_specs.rb は照合先の出力を保存せず gate の 6 段すべてでファイルごとに CRuby を起動する。測定は trials/2026-11-21-koruby-todo-small/gate_time_1127.md）

**書き方**（2026-11-21 に整理した）: 1 項目 = 1 つの差（または 1 つの作業）。`- **題**: 中身（出どころ）`。出どころは見つけた回・日付
（w13〜w20 = gem drop-in の回、test/ruby = CRuby の test/ruby を流した回、Track A = C 拡張互換層）。同じ差の別の記録は、その項目の下の箇条に
まとめる。直したら項目ごと done.md へ移す。合わせないと決めたものは末尾の「合わせないもの」へ。
2026-11-20 の棚卸し（trials/2026-11-20-koruby-todo-triage）と 11/21 の整理（trials/2026-11-21-koruby-todo-reorg、元の版は todo.orig.md）。

## 言語・評価器（構文、eval / binding、cref・定数・クラス変数、可視性、refinement、Proc / ブロック）

- [P1][S][推定] **クラス本体で書いた define_method の本体の NameError で SEGV することがある**: (2026-11-12) **クラス本体で書いた define_method の本体で未定義の名前を呼ぶと、NameError の文を作るところで SEGV することがある**:
  trials/2026-11-07-koruby-pgo の src/f30_fx.rb の初版（`class DA; x = 10; define_method(:d0) { x } ... end` の後で `class DA; define_method(:d1) { |a| a - x }; end`
  を開き直し、`o.d1(100)` を呼ぶ。CRuby は NameError）。korb_call_impl → korb_frame_local_names → korb_scope_outer → korb_scope_at_handle が 0xa8 を読む。
  ブロックの EP が、もう戻った 2 回目のクラス本体のフレームを指している（korb_block_bodied_p の注釈の「depth-0 の Proc が返ったフレームへの生の link を持つ」）と見るが未確認。
  入口（node_dm_entry）を作らない版でも同じく落ちるので F30 の前からある。小さく切り出した形（tmp/f30gate/repro/d.rb・e.rb）では落ちず、スタックの残りの値による。11/21: 今の f30_fx.rb の後ろに開き直した define_method（同名 d1 の再定義・rescue あり / なし・3 回）を足した形、GC STRESS 1 / 3 / 7 / 17 / 64 + PURGE、深さを変えたブロックからの呼び出しの形（trials/2026-11-21-koruby-todo-small/fx/dmne*.rb）は、今の版・直す前の版とも落ちない。初版のファイルは残っていない。11/27: dmne*.rb を素・STRESS 1 / 3 / 7 / 17 / 64 + PURGE で再確認、SEGV なし（rc=1 は未捕捉の NameError で CRuby と同じ）。（Track A 09/29〜）
- [P2][M] **saruby の t/cov に残る差（11/26、CRuby master 基準）**: ~/ruby/rubyharness/t/cov の期待出力は 4.0.10 製なので master で取り直してから比べる（trials/2026-11-21-koruby-todo-small/tmp/cov に取り直した出力）。残り:
  - json_gen_parse（10）: script_safe の出力（master は `\u003c/script>` 形、koruby は `<\/script>` 形）、max_nesting のエラーに出す深さが 1 違う（json の版の差）。
  - range_struct_hash（10）: Struct.new(keyword_init) に文字列キーの Hash、Hash#find / any? / all? / count / sum に lambda を渡したときの引数の渡し方（yield [k, v] の 1 引数が lambda にどう入るか）。
  - strscan_misc（4）: 失敗した scan の後の named_captures（master は `{"a" => nil}`。scan は C 実装で最後の Regexp を覚えていない）、非互換 encoding の文言。 11/27 に見送り: 直すには scan の失敗の道（lib/ruby/strscan.rb と builtins/regexp.c の C の scan）で毎回 Regexp を覚えるか、失敗の道でだけ書く必要があり、strscan の hot path（scan / skip）に触れる。使われ方が稀なので、要望が出るまで保留。
  - zlib_misc（11/27 に 36 → 残り 4 行）: gunzip の encoding・StreamError・Inflate.inflate(nil)・GzipReader の gets/each_line の引数・external/internal_encoding・crc の TypeError・close 後の pos は直した（done.md）。残り: (a) `each_line(chomp: true)` / `each_line("--")` を block 無しで to_a すると CRuby master は引数を捨てて既定の $/ で割る（enumerator 経由で引数が落ちる CRuby 側の癖。照合先がおかしいので合わせない、trials/2026-11-24-cruby-oddities に記録する件）。(b) `Zlib.gzip("a"*100, level: 6, strategy: Zlib::RLE).bytesize` が CRuby 23・koruby 24（deflate の出力 1 バイト差、zlib の版 / 実装差の可能性、未調査）。
- [P2][L] **saruby の t/hand が見つけた koruby と CRuby の差（11/26、gate133 で WHOLE_CRASH 3 件と「出力 0 行」6 本のうち 4 本を直した）**: 335 本の新しい hand test の期待出力は CRuby master（4 本を自分で流して確認済み）。症状別の上位 20 ファイルは trials/2026-11-21-koruby-todo-small/saruby_tests_on_koruby_1126.md、行ごとの基準線は `~/ruby/rubyharness/t/hand/KNOWN_FAIL.koruby`。1 つ直したら `tools/known_fail.rb gen` で基準線を縮める。残りの「出力 0 行」:
  - json_resumable_1122d: `JSON::ResumableParser`（json 3.1.0）が無い。
  - socket_addrinfo_1122d: `Addrinfo.new("")`（空の sockaddr）が ArgumentError で落ちる（CRuby は `#<Addrinfo: empty-sockaddr>`）。Addrinfo が生のバイト列でなく展開した配列を持つ作りのため、空・AF_UNSPEC の inspect（`UNSPEC`）、抽象名前空間の UNIX（`UNIX:00:61:...`）、protocol の名前（`IPPROTO_ICMP`）、`canonname`（`TCP (example)`）の表示が違う。持ち方の設計から。
  - io_console_notty_1124y: 走り切るようにした（`io/console/size` を足し、VERSION を定義）が、ENOTTY の文言（CRuby は path 無しの "Inappropriate ioctl for device"、koruby は "@ tcgetattr - " 付き）、`IO.ancestors` の `IO::platform_tty`、iflush / oflush / ioflush が pipe でも ENOTTY、が残る。io-console 0.9.5 の ENOTTY 周りを移植する作業。
  - bigdecimal 系: CRuby master は bigdecimal 4.1.3、koruby の lib/ruby/bigdecimal.rb は 4.1.2 相当。bigdecimal_arith を直した（quo(value, digits)・save_limit / save_rounding_mode / save_exception_mode・round(n <= 0) は Integer・エラー文言）が、bigdecimal_basic / conv / math_util / modes は版の差が残る。
- [P2][M][推定] **無名モジュールへの module_eval(String) の中の `class << self` のメソッドの cref**: 無名モジュールへの module_eval(String) の中の定数（jira-ruby の全ファイルが落ちていた根は 10/27 に直した auth-sanitizer の方。この再現の `Ly.q` も今は 1 を返し、Module.nesting の中身だけが違う）: `Module.new.module_eval("module Ly; Q = 1;
  class << self; def q = Q; end; end")` を、モジュールのメソッドの中から呼ぶと `Ly.q` が NameError。`class << self` の中の
  メソッドの cref（Module.nesting）が呼び出し側のモジュール（A）になり、トップレベルから 2 回呼ぶと 2 回目の Ly のメソッドが
  1 回目の無名モジュールの Ly を指す（cref を名前から引き直すため）。再現は ~/ruby/var/kz/w19inv/meval6.rb。（w19 / w20 10/27）
- [P2][M][推定] **定数の字句スコープを名前で引き直す系統の残り**: 定数の字句スコープを名前で引き直す系統: メソッドの中の修飾の無い読みは 10/27 からメソッドのオーナーと enclosing で引く
  （WebMock の差し替え・email_address は直った）。10/27 にクラス本体・eval で定義したメソッド・`class << self`・
  `module X` の入れ先・定数の書きにも広げた（jira-ruby）。残り: トップレベルのブロックと eval のトップレベル（FID_MAIN）の読み、
  defined?（node_defined_const。fb_off のオペランドが無い）、Module.nesting の中身（無名の名前空間で CRuby と違う）。（w19 / w20 10/27）
- [P2][M] **Thread#name= が native thread の名前（/proc/self/task/<tid>/comm）に出ない**: test_thread の test_thread_name_native / test_thread_name_after_join / test_thread_name_set_before_start。koruby は green thread で、native_thread_id は走っている thread だけ整数を返し（止まっている thread は nil）、名前も pthread_setname_np へ流していない。M:N の設計の帰結で、直すなら「今 native に載った thread の名前を載った時に設定」になる（要設計）。（11/27）
- [P2][S] **`class (expr)::C` の本体の Module.nesting から C の段が落ちる**: `class (expr)::C`（式が基の class）を名前のある本体・メソッドの中に書くと、その本体の Module.nesting から C の段が落ちる
  （`class KzQ; class (Module.new)::C; Module.nesting; end; end` が CRuby `[#<Module>::C, KzQ]`、koruby `[KzQ]`）。メソッドの中の
  eval で同じ形の本体で取った binding も、nesting が `[KzT]`（`@@cvar` を KzT のものとして引くのは 10/28 に直した:
  名前の無い本体で直接取った binding は self を cref にする。repl_type_completor は揃った）。node_nesting / node_binding の nest は段を名前の鎖で引き直していて、その C は名前で
  引けない。トップレベルに書いたものは引ける。フレームのクラス（本体の self）から引けば直る見込み（未着手、10/27）。（w19 / w20 10/27）
- [P2][S] **instance_eval(String) の Module.nesting に受け手の特異クラスの段が出ない**: instance_eval(String) の Module.nesting に受け手の特異クラスの段が出ない（CRuby は `[Outer::Ctx, Outer::Proc1]`、koruby は
  `[Outer::Proc1]`。トップレベルで呼ぶと CRuby `[Outer::Proc1]` / koruby `[]`）。定数の探索は 10/27 に直した（sprockets）。
  class_eval(String) は受け手の名前空間（enclosing）も探す（rake の FileUtilsExt のため。CRuby は探さない）。（w19 / w20 10/27）
- [P2][M] **`Class.method(:new).owner` が Class（CRuby は特異メソッド）**: CRuby master では Class.new・String.new・Array.new・IO.new ほかが特異メソッド（`Class.method(:new).owner` が `#<Class:Class>`、
  unbind した Class.new を別のクラスに bind すると TypeError）。koruby は Class#new。xmlrpc の test_client は CRuby だけが 18 errors（10/28）。11/22 に確かめると、CRuby master で特異メソッドなのは Class・String・Array・Struct の 4 つ（IO・Hash・Object・Module・Exception は Class#new）。Array.new / String.new は速い経路（Class#new の特殊化）を通るので、特異メソッドを置くなら測ってから（見送り）。（w19 / w20 10/27）
  - xmlrpc: `Class.method(:new)` の owner が Class（CRuby は `#<Class:Class>` の特異メソッドで、別のクラスに bind すると TypeError）。
    Class.singleton_methods(false) も CRuby は [:allocate, :new]。xmlrpc の test_client は CRuby だけ 18 errors。（gem 10/26）
- [P2][S] **自分の `binding` に eval した `using` が、その後の自分のコードに効かない**: `eval("using M", binding)`（top-level で）の後の同じ top-level の `1 + 2` に、CRuby は M を効かせる（binding の cref が
  その scope と同じもの）。koruby は eval の中の using を binding に書き戻すだけで、eval の後で呼び出し元の
  c->refinements を元に戻すので効かない。11/05 まではこの書き換えが eval の外へ漏れていて（関係のないコードにまで効き、
  test_refinement の後の test/unit の集計が "overridden" + 4 で落ちた）、それで偶然合っていた。直すには、binding のフレームが
  eval を呼んだフレーム自身かを判定する（t/hand/eval_binding_using_scope_1105.rb の最後の行）。（11/05）
- [P2][M][推定] **Method#super_method / Kernel#method / instance_method が refinement を見ない**: super 本体（korb_super_find_slow）は 10/20 に CRuby の規則（super を書いたメソッドのスコープで有効な refinement を、
  探索で通る各クラスについて調べる。同じ対象の refinement は using の新しい順に連なり、最後に対象そのもの）に合わせた。
  Method オブジェクトの側（builtins/symbol.c の korb_m_meth_super_method、`o.method(:m)` の owner）は独自の探索のままで、
  refinement の連なりも出現位置（mro_occ）も持たない。test_refinement の super_method 系 13 件
  （Feature #22309 と、その後の 2026-09 の一連の修正で増えたテスト）。
  test_string の test_start_with_timeout_memory_leak。（10/20）
- [P2][L] **include / prepend の組み合わせで MRO が CRuby と違う（二重 include）**: CRuby は include / prepend の時点で iclass の鎖を確定し、既に鎖にあるモジュールは入れない。koruby は毎回 included / prepended
  の一覧から線形化し直すので、(1) prepend したモジュールが include しているモジュールが落ちる
  （`m1.include m0; sc.include m1; sc.prepend m; sc.prepend m1` で m1 の後の m0 が無い）、(2) include 先で prepend を持つ
  モジュールが重複する（test_module の test_include_with_prepend: `[:p, :a, :s, :q, :q, :p, :r, :c]`）。
  test_module の test_prepend_after_include / test_include_with_prepend。
  10/23 の切り分け: (2) の q の 2 つは、どちらも r の prepend の一覧から来た同じ iclass（s の展開と、a の平らな include の一覧の r
  の展開）。korb_mro_dedup は prepend の要素を一律に除外するので落ちない。prepend 元を要素ごとに持てば、同じ元の重複は落とせる
  （`prepend M` と include された M は元が違うので両方残り、`M, B, A, M` は変わらない）。p の 2 つ目は、CRuby では a に s を
  include した時点で p が既に祖先（a の prepend）にあるので入らない、という順番依存で、構造だけからは決まらない。（10/20）
  - extend self、mini_portile2: `extend self` したモジュールが、特異クラスの祖先から重複除去で消える（mini_portile2。todo の二重 include と同じ根）。（w19 / w20 10/27）
  - test_module / test_method: include / prepend の入れ子で祖先列が CRuby と違う（test_module の test_include_with_prepend / test_prepend_after_include、
    test_method の test_super_method_alias_to_prepended_module）: `r` が `prepend q`（q は p を include）、`s` が r を include、
    `a` が `prepend p; include s` → CRuby [p, a, s, q, r, c]、koruby [p, a, s, q, q, p, r, c]。koruby は引くときに include /
    prepend のリストを展開して重複を落とす近似（korb_linearize_seg / korb_mro_dedup）で、CRuby の「挿入の時点で既に祖先に
    ある module は入れない」を再現していない。直すなら include 時の祖先で決める形にする（dry-types の Equalizer の経路に注意）。（test/ruby 10/17〜）
  - test_super の double_include、10/19: 二重 include（test_super の double_include 2 件、10/19）: `B.include M` の後で `A.include M`（A は B の親）すると、CRuby は
    include 時点の判断で両方を残す（ancestors = [B, M, A, M, Base]）。koruby は線形化のたびに重複を消すので B の M が消える。
    include 時に「その時点で上に居ない」を記録する形にすると直るが、MRO キャッシュと railsbench に響くので未着手。（test/ruby 10/17〜）
  11/22: (2) の「include したモジュールの中の prepend が 2 つ目の写しになる」（`r = Module { prepend q }` を include すると q が 2 回）は直した（done.md）。残りは CRuby が履歴で決める形: prepend した時点で既に include していたモジュールは prepend 側にも新しく入る（`sc.include n1; sc.prepend m; sc.prepend n1` で n0 が 2 回）が、prepend の後でそのモジュールに include したものは入らない（t/hand/cruby_test_ruby_fixes_1017.rb の 108 行目）。koruby は included / prepended の一覧から組むので順を持たず、両方は合わせられない。test_include_with_prepend の p の重複、`prepend z（r を include）; include s（r を include）` の q, r の重複も同じ根。
- [P2][M][推定] **Proc#refined の細部（test_proc の test_refined_*）**: Proc#refined のメモ化・警告まわり（test_proc の test_refined_memo_* / chain_warning / first_call_error_in_fiber ほか 6 件）。（10/20）
  - test_proc の 7 件: Proc#refined の細部（CRuby の test_proc の test_refined_* 7 件）: 本体の using の文言（「using is not permitted in a proc with
    refinements」）、copy の memo と Warning[:performance] の警告の回数、ruby2_keywords が兄弟の copy に漏れない、fiber の中の
    初回呼び出しのエラー。CRuby master で入ったばかりの機能の実装詳細に寄った試験。（test/ruby 10/17〜）
- [P2][S] **後から superclass に include したモジュールが 2 回出る形の ancestors（段 2 待ち）**: `base.include q` を、既に q を include した mid の superclass に対して後から行うと、CRuby は q が 2 回（mid の鎖と base の鎖）出るが、koruby の MRO（まだ鎖を読んでいない）は 1 回。段 2 で MRO を鎖に切り替えたら t/hand/method_super_occurrence_1125.rb を回し直し、この形（`leaf.new.go` の super が q → base と辿る）も足す。（11/25）
- [P2][M][推定] **`alias $& $foo` を eval した後も先にコンパイルした `$&` が直前のマッチを読む**: `alias $& $foo` を eval で実行した後も、先にコンパイル済みの `$&` は直前のマッチを読む（gvar の別名をパース時に解決している。
  CRuby の test_parse の test_global_variable）。警告「global variable '$-x' not initialized」に位置（`(eval at f:4):1: `）が無い。（test/ruby 10/17〜） 11/23 調べ: test_global_variable の 925 行目の失敗の根は alias ではなく、assert_warning の `pat === stderr` の $~ が test メソッドに漏れていたこと（`===` が上の名前の一覧に無かった、done.md）。alias の後の `$&` は CRuby も直前のマッチを読む（`"abc" =~ /b/; eval("alias $& $foo"); $&` は両方 "b"）。残りは警告の位置だけ。
- [P2][M][推定] **flip-flop のスレッド別の状態: 外側の変数を 1 つも捕まえない起動 block は home を見つけられない**: スレッド / fiber を起こした block が外側ローカルを 1 つも参照しない（cap_depth 0 で env の連なりを持たない）と、home env が分からずそのスレッドの状態は共有のまま。（CRuby は root_lep で常に分かる。block の中に flip-flop を書くか proc を捕まえれば連なりはできる。11/25）
- [P2][L] **test_refinement の残り（精製メソッドからの super ほか）**: test_refinement の残り（10/18、175 件中 22F。うち 12 件は下の zsuper）: 精製メソッドからの super が次の精製（親クラスの
  精製・後から有効にした精製）を見ない（test_super_to_module、Method#super_method の多段 7 件）。refine(String, &proc) の
  ArgumentError（字面のブロックかが分からない、lambda(&b) と同じ根）、`recv = self; recv.using` の NoMethodError（private の
  判定が値で self を見る、test_method の test_visibility と同じ根）、"1" >= "2" で Comparable の中の <=> に精製が効いてしまう
  （builtin_method_no_local_rebinding）、精製されたモジュールのメソッドからの super の禁止（Bug #22071）。（test/ruby 10/17〜）
- [P2][L] **zsuper（`public :a` の可視性の写し）の再解決**: zsuper（`public :a` で作る可視性の写し）の再解決（test_refinement 9 件・test_method の zsuper_method_removed 系）: 親での再定義は
  korb_vis_clone_refresh で写すが、remove_method・include・prepend で親側が変わったのは追わない。（test/ruby 10/17〜）
  - refine の中の `public :m` が ZSUPER エントリにならない: refine の中の `public :m`（継承した private メソッドの可視性だけを変える）は CRuby では ZSUPER エントリで、呼ぶたびに
    元のクラス側を引き直す。koruby は定義をその時点で写すだけなので、後から親で再定義・prepend・remove した変化に追従しない
    （test_refinement の *_zsuper_refinement_method_* 13 件）。可視性コピー（vis_clone）の refresh も refinement には届かない。（test/ruby 10/17〜）
- [P2][M][推定] **空の `**h` をブロックに渡すときの速い経路**: 空の `**h` をブロックに渡す: 一般の束縛（korb_block_yield_full）は捨てて自動展開もしない（10/19）が、単純な引数のブロックの
  速い経路（korb_block_yield の yield_simple）は空ハッシュを位置引数のまま渡す（`def m(**kw) = yield(**kw); m { |x| x }` が {}、
  CRuby は nil）。速い経路に検査を足すと全 yield が払うので保留。`pr.call(x, **{})` もリテラルの空 ** が呼び出し側で消えて自動展開する。（test/ruby 10/17〜）
- [P2][M][推定] **匿名の `*` / `**` / `&` を持つメソッドからの eval の素の `super`**: (2026-10-16 修正) eval の素の `super` は binding のメソッドの引数並びで `super(a, b: b, &blk)` に書き換えて
  parse、eval の最上位の `return` は binding の鎖の最初の lambda 本体かメソッドへ。匿名の `*` / `**` / `&` を
  持つメソッドからの eval の素の `super` は未対応のまま。（10/16）
- [P2][S] **refined なスコープで定義した特異メソッドの super に refinement が効かない**: **refined なスコープで定義した特異メソッドの super に refinement が効かない（2026-10-02 発見、以前から）**:
  `using R`（R は B#m を refine）の後に `o = B.new; def o.m(x) = "o(" + super + ")"` → CRuby は `o(R(B#m…))`、koruby は R を飛ばして
  `o(B#m…)`。CRuby は super の行き先にも呼び出し地点の refinement を当てる。super キャッシュを refinement 下でも効かせた変更の前の
  binary でも同じ（t/hand/super_cache_under_refinements.rb から外した形）。直すときは super キャッシュの鍵に地点の refinement 集合が要る。（09/27）
- [P2][M][推定] **トップレベルが home のブロックの refinement**: **トップレベルが home のブロックの refinement**: 別ファイルのメソッドが yield するブロックは、書かれたメソッドの
  refinement 集合で走るようにした（`korb_block_home_refinements`、vm->refine_cross 表）。home がファイルの
  トップレベル（メソッドの外）だと集合を引けず、呼び出し先の集合のまま走る。
  `using R; [[1]].each_with_index.map { |x, i| x.refined_m }` が NoMethodError（CRuby は refine が効く）。
  ファイル単位の集合を持つ必要がある。w12min/A/02・02b・B/24 の最小化はどれもこの形（実 gem はメソッド内なので直った）。（09/27）
- [P2][L][推定] **`&b` で受けたブロックの `break` の LocalJumpError の判定の残り**: ~~`&b` で受けたブロックの `break` が、そのメソッドが return した後だと LocalJumpError にならない~~ → Proc に受けたメソッドのフレーム（基底と ID）を記録し、break の時点で呼び出しの鎖を辿って判定（残り: 同じメソッドが同じ番地で呼び直されていると生きている扱いになる。Thread.new のブロックの break）。旧記述: `def get(&b) = b; pr = get { break :done }` の後 `[1].each(&pr)` は :done を返し、`pr.call` は
  toplevel まで伝播して rescue できない LocalJumpError。`proc {}` / Proc.new の Proc には brk_orphan が付くが、メソッドの
  `&b` 引数で Proc 化したものには付かない。block literal で渡された（FWD でない）&b を、そのメソッドの return 時に
  orphan にする形が候補（転送された &pr を印付けしてはいけない: 外側の呼び出しはまだ生きている）。（09/27）
  - 別スレッド / Fiber: ~~別スレッド / Fiber で呼んだ `&b` の Proc の `break`~~ → Proc に作成時の (thread, fiber) を記録して LocalJumpError
    （DRb test_05_break が通った）。残り: **同じスレッドで、そのメソッドが return した後**（下）。（09/27）
  - language/break_spec: **捕まえたブロックの break が LocalJumpError にならない**（language/break_spec 5 例）:
    `b = capture(&blk) { break }` で capture が戻った後に b.call / yield(&b) すると、CRuby は
    LocalJumpError、koruby は BREAK が外まで抜けて <main> で LocalJumpError になる。`proc { }` /
    Proc.new のブロックは brk_orphan で対処済み（`&b` で作った Proc は作ったメソッドが戻った時点で
    孤児になる — 戻りの境界で判定するには、ブロックの node_entry から定義メソッドの本体を引ける必要がある）。（drop-in 09/26）
- [P2][M][推定] **無名クラスの class_eval(String) の中で作ったブロックが外に出ると定数が引けない**: 無名クラスの class_eval(String) の中で作ったブロックが外に出ると定数が引けない:
  `pr = Class.new { self::C = 1 }.class_eval('proc { C }'); Other.class_eval(&pr)` が NameError（CRuby は 1）。
  anon_class_block の定数は実行時の self で cref を引くので、instance_exec / class_eval で self が変わると別の
  cref になる。`proc { def m; C; end }` を他所で評価したときの anon_cref_method も同じ（codex r2 の 5 番）。
  ブロック生成時の cref をブロックフレームから辿れるようにするのが本筋。（drop-in 09/26）
- [P2][M][推定] **module_eval(String) で定義したメソッドの Module.nesting**: **module_eval(String) で定義したメソッドの Module.nesting** に無名だったモジュールが入らない（定数探索は直した）。
  node_nesting にフレームのオペランドが無い。（w14 09/28）
- [P2][M][推定] **instance_eval(String) の中で作ったブロックを後で呼ぶと定数の順が違う**: **instance_eval(String) の中で作ったブロックを後で呼ぶ**と、受け手のクラス（自表）の定数が呼び出し元の lexical より後になる
  （2026-09-28: eval 中の読みは CRuby 順 = 特異クラス → 受け手のクラスの自表 → 呼び出し元の lexical → 祖先。後で呼ぶブロックは
  特異クラス → 呼び出し元の lexical → 祖先。この「クラスの自表」は instance_eval だけの規則で `class << obj` には無いので、
  ブロックが instance_eval 由来だと知る手段が要る）。Module.nesting にも特異クラスが入らない。（w14 09/28）
- [P2][M][推定] **`$~` を C の組み込みが呼び出し元のフレームに書く判定は名前の一覧**: **`$~` を C の組み込みが呼び出し元のフレームに書く判定は名前の一覧**（parse.c kp_note_backref_call）。2026-09-29 に byteindex /
  byterindex を足した（json の Ruby port が `b.byteindex(@re, pos)` で JSON.parse の呼び出し元の `$1` を消していた）。
  残り: `String#[]` / `slice` 以外の Regexp 引数（`str[@re]` は `[]` を一覧に入れると全メソッドが遅くなるので未対応）。11/23 に `===` と、case の `when 変数・式` を足した（done.md）。`when 定数`（`when HEADER_RE`）は残り: `when Integer` まで $~ の退避が付き、手元の試しで 1 呼び出しあたり約 33 命令増える（`$~` を読んで返す分も含む）。（w17 09/29）
- [P2][L][推定] **1 つのクラスの祖先は 1024 個まで（超えた分は黙って切り捨て）**: (2026-11-14) **1 つのクラスの祖先は `KORB_MRO_MAX` = 1024 個まで。超えた分は黙って切り捨てる**（korb_linearize_mro_d の `n < max`）。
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
  テストは rubyharness/t/hand/sstack_rescue_mro.rb、数字は trials/2026-11-15-bonsai-eval-merge-perf。（Track A 09/29〜）
- [P2][S] **組み込みクラスのメソッド名を alias_method で入れ替えると prelude が落ちる**: (2026-11-14) **組み込みクラスのメソッド名を alias_method で入れ替えると、Ruby で書いた prelude が入れ替え後の名前を呼んで落ちる**:
  TRICK 2025 の 12（yhara）は Integer / Float / String / Array / Enumerator / Range / Kernel の全メソッド名を回す。stdout は CRuby と同じだが、
  終了時に `'Kernel#instance_variable_set': wrong number of arguments (given 1, expected 2)`（`'Fiber.scheduler'` から）で status 1。
  CRuby の内部は C の呼び出しなので名前を引かない。prelude の中の呼び出しを名前で引かない形にする手が要る
  （trials/2026-10-28-ast-bonsai/tmp/trick/out/koruby5/12-slide）。11/21: 終了時に通る Fiber.scheduler / set_scheduler を Thread.__current と Thread#__fiber_sched（@ を直接読み書き）にして、この作品は CRuby と同じ stdout・status 0 になった（done.md）。prelude の他の名前での呼び出しは残る。（Track A 09/29〜）
- [P2][M][推定] **TRICK 2013 の nari・2015 の ko1_1 が ObjectSpace.each_object で空になる**: TRICK 2013 の nari・2015 の ko1_1 は ObjectSpace.each_object（上の「0 を返すだけ」）で出力が空になる。（Track A 09/29〜）
- [P3][S] **harness: 終了コード 128 以上を crash と数える誤検出**: p_flush_sigpipe_1125w は SIGPIPE で自分が死ぬのが仕様で、CRuby も exit 141・同じ出力だが、`tools/run_specs.rb` は koruby の exit 128 以上を WHOLE_CRASH にする。CRuby と同じ終了コードなら出力比較へ回す（rubyharness 側の変更、11/26）。


## 組み込みクラス・標準ライブラリ（String / Encoding / Regexp / Hash / Array / Enumerator / Time / IO の変換ほか）

- [P2][M] **test_time の test_new_with_zone_to_str**: `to_str` を持つ zone オブジェクトを `Time.new(…, zone)` / `in:` に渡すと CRuby は "UTC" / "Z" / "-00:00" を UTC として扱い、koruby は zone が nil（TypeError も出る）。手元の CRuby master（4282b7110c）は `Time.new(2000,1,1,0,0,0,zone)` で自身が SEGV するので、照合先が使えず見送り。test_strftime_rational は Time が nsec 精度で、`%29N` が Rational の秒の桁を持たない（Time の保持形式の変更になるので見送り）。
- [P2][L] **test_pack の test_pack_with_buffer**（`pack('p')` のアドレスの同一性）、test_object の shape 関連 2 件（`ObjectSpace.dump` の embedded / shape variation の警告）、test_proc の refined_* 5 件（Proc の refinement のメモ化）、test_method の prepend 絡み 2 件（MRO）、test_exception の `eval` に 14 万引数（SystemStackError）、test_enumerator の test_fiber_yield_in_external_iteration（外部列挙中の Fiber.yield）、test_eval の instance_eval の cvar 2 件（cref）、test_class の `-test-/class`（C 拡張）: 見送り（設計または対象外。test/ruby の回、2026-11-27）。
- [P2][M] Hash の `find` / `detect` に arity 3 の lambda を渡すと、CRuby は呼べて（`{a: 1}.find(&->(a, b, c) { :x })` は `[:a, 1]`）koruby は ArgumentError (given 2, expected 3)。Array の find や Hash の find_all / each_entry 等は両者とも ArgumentError (given 1)。Enumerable#find の yield の仕方（CRuby の enum_yield）を未調査。2026-11-27 発見。 11/27 追記: 同じ系統で Hash の `take_while` / `drop_while` は lambda の arity 2 で CRuby が ArgumentError (given 1, expected 2)、koruby は通る（arity 3 は両方 ArgumentError だが given が 1 と 2 で違う）。arity 1 の find / take_while は一致。CRuby が find の arity 3 を通す機構は未解明（enum_yield の rb_yield_force_blockarg の可能性、未確認）。
- [P2][L] **StringIO#dup / clone が pos・lineno・string を元と共有しない**: CRuby は dup が同じ内部状態を指すので、片方の read / gets / rewind / string= が他方に見える（`d = s.dup; d.read(2)` で `s.pos` も進む）。koruby の prelude/stringio.rb は pos・lineno・buffer を @__pos / @__lineno / @__buf（約 100 箇所）に持つので、共有にするには状態を 1 つの共有オブジェクトに寄せる書き換えになる。closed の状態は CRuby も別々（11/27 に見つけて見送り、小さくない）。
- [P2][M] **String#lines / each_line("")（paragraph モード）が UTF-16 / UTF-32 で効かない**: `"a\n\nb\n\n\nc".encode("UTF-16LE").lines("")` は CRuby が 3 つに分け、koruby は 1 つのまま（`lines("\n".encode("UTF-16LE"))` は両方一致）。builtins/string.c の korb_str_line_span の paragraph 分岐が 1 バイトの `\n` / `\r\n` だけを見る。文字幅と端数のそろえが要る（11/27 に見送り）。
- [P2][L] **String が持てるエンコーディングは 32 種類まで**: 文字列のエンコーディングは header の 5 bit（KORB_STR_ENC_MASK と HI_MASK、0〜2 は UTF-8 / US-ASCII / BINARY、残り 29 は名前の表）。
  表が埋まると最後の枠（overflow slot）が最新の名前に入れ替わる。その枠にいた古い文字列は別のエンコーディングを名乗る
  （korb_enc_index_for_name の「Registry full」）。（10/25）
  - cgi の test_cgi_escape: cgi の test_cgi_escape は Encoding.list の全部で文字列を作り、define_method に持たせる。そのため IBM037 の文字列が後で
    stateless-ISO-2022-JP-KDDI を名乗り、escapeHTML が素通しし、diff の String#size が NotImplementedError になる（2 F + 2 E）。（10/25）
  - 直し方: String の header の 16 bit は全部使っている。KorbString に 1 byte 足す（今は 32 B で、8 B 境界なので 40 B になる）か、
    capa の上位を使うか。割り当ての大きさが変わるので計測が要る。（10/25）
- [P2][S] **ENV が koruby の中ではモジュール（is_a?(Module)・name・ancestors）**: 11/22 に特異クラスの inspect / to_s は「#<Class:#<Object:0x…>>」にした（done.md）。残りは下の根の方: rspec-mocks の `receive(:key?)` のように ENV の singleton を差し替えると、ENV の特異クラスの inspect が中身を出す（CRuby は
  `#<Class:#<Object:0x…>>`）。（w19 / w20 10/27）
  11/21 調べ: 根は ENV が koruby の中ではモジュール（builtins/env.c が korb_class_new + is_module）であること。`ENV.is_a?(Module)` / `Module === ENV` / `ENV.respond_to?(:instance_methods)` が true、`ENV.name` が "ENV"（CRuby はどれも false / NoMethodError）。普通の Object にするには、Ractor の共有の印（KorbClass の ivar_isolated）を別に持たせる要。
- [P2][S] **Ruby::Box（RUBY_BOX=1）が無い**: Ruby::Box（CRuby 4.0 の実験機能、RUBY_BOX=1）が無い。irb の test_irb test_context_mode_ruby_box が koruby だけ落ちる（10/28）。（w19 / w20 10/27）
  - irb: Ruby::Box（RUBY_BOX=1、CRuby 4.0 の実験機能）が無い。irb の test_context_mode_ruby_box（context mode 5）。組み込みクラスのメソッド表を
    box ごとに分ける必要がある。（gem 10/26）
- [P2][S] **小さい Hash の探索で、入っているオブジェクトのキーの #hash を呼ぶ**: CRuby は挿入時の hash を保存していて、探索で入っているキーの #hash は呼ばない。koruby は 16 件未満の Hash（khints が無い）では、
  ユーザ定義の #hash のキーを探すときに、入っている各オブジェクトのキーの #hash を呼んで比べる（副作用の回数だけが違う）。
  入っている組み込みのキー（String など）は 10/24 から C で hash を求めて比べ、hash が違えば #eql? を呼ばない（countries）。（10/24）
- [P2][S] **EUC-JIS-2004 の「1 つのバイト列が 2 文字」の行**: 基底 + 結合文字の 2 文字になる行を表に入れていない（1 文字の行だけ）。UTF8-MAC の合成・分解は 2026-11-21 に入れた（done.md）。
  convert の区切りをまたぐ合成は 2026-11-21 に直した。残る差: UTF8-MAC で読む IO の gets の後の read(n) は、CRuby では変換器が持ち越した
  1 文字のバイトを飛ばした位置から返る（koruby は飛ばさない）。CRuby の内部の作りの結果なので合わせていない。（10/20）
- [P2][L] **Hash#[]= が素の String キーを fstring にしない**: fstring の表は 2026-11-20 に弱参照になった（done.md）。CRuby の Hash#[]= は素の String キーを全部 fstring にする
  （test_hash の test_ASET_fstring_key / NEWHASH_fstring_key）。koruby は等しい fstring か 256 件の小さな表だけ。全部を表に入れると、表の sweep
  （GC ごとに全件）がキーの数に比例するので計測つき（~/ruby/src/ideas/idea/koruby-hash-string-keys-all-fstring.md）。
  スロット番号をノード・シンボルが持つ行（リテラル・Symbol#name）は、ノードが解放されても残る（pin を外す仕組みは無い）。（10/20）
  - Hash の文字列キーの共有が一部だけ: 2026-10-26: 凍っていない String キーは、等しい fstring があればそれ、無ければ 256 件の小さな表（256 bytes までのキー）の凍ったコピーを
    共有する（msgpack の automatic_string_keys_deduplication? が true になった）。CRuby は全部を weak な fstring 表に入れる。
    257 bytes 以上のキーと、表から追い出されたキーは共有されない。koruby の fstring 表（vm->fstr_vals）は根なので、全部を入れると漏れる。
    表を weak にすれば CRuby と同じにできる。（10/26）
  - test_hash: Hash#[]= / `{"k" => v}` の未凍結の String キーを fstring として重複排除しない（CRuby の rb_hash_key_str → rb_fstring。
    test_hash の fstring_key 3 件）。koruby の fstring の表（vm->fstr_vals）は GC の root なので、Hash のキーを全部入れると
    回収されずに増え続ける。弱い表にしてから。（test/ruby 10/17〜）
  - test_hash の残り 10/18: test_hash の残り（10/18、311 件中 11F/1E）: String のキーを fstring で共有しない（`a["abc"] = 1; b["abc"] = 1` で
    a.keys[0] と b.keys[0] が別物。CRuby は rb_fstring で同じオブジェクト）、memsize_of が delete 後に縮まない、
    リテラルの Hash を大量に作ったときの rss の伸び（2.8 倍、test_st_literal_memory_leak）と replace の繰り返しが 10 秒で終わらない。
    小さい Hash（CRuby の ar 表）で keep_if / delete_if のブロックが凍結すると CRuby は黙って反復を止めるが、koruby は大きい Hash
    （st 表）と同じく次の削除で FrozenError。delete_if 中の `h.size` は CRuby では減っていくが koruby は最後に詰めるので減らない。
    Hash#filter の Enumerator が :select と名乗る（cfunc から呼ばれた名前が取れない。select と同じ入口であることは rubyspec が要求）。（test/ruby 10/17〜）
- [P2][S] **`/#{"\u1234"}#{"<SJIS>"}/` が RegexpError（CRuby は Encoding::CompatibilityError）**: CRuby は prism が文字列リテラルの埋め込みを正規表現のソースへ畳み込み、その連結で "incompatible character encodings" になる（test_mixed_unicode_escapes の 26 行目）。koruby は実行時の動的な正規表現として組み、korb_runtime.c の "encoding mismatch in dynamic regexp" を出す（CRuby も実行時の値なら同じ RegexpError）。合わせるには解析の段で同じ畳み込みが要る。（test-all 調べ 11/23） 同じ根: test_m17n の test_regexp_usascii（US-ASCII のソースの `/#{%q"\x80"}/` が US-ASCII、`/a#{%q"\x80"}/` が ASCII-8BIT など、畳み込んだ結果で正規表現の encoding が決まる。11/24）。
- [P2][M][推定] **Time の 1 ns より細かい部分は分母が int64 に収まる範囲だけ**: `Time.utc(1592,3,14,6,53,"58.97932384626433832795028841971".to_r)` の %29N が「…9793238460000…」（CRuby は全桁、test_time の test_strftime_rational）。@__subns は Rational だが、builtins/time.c の korb_time_subns_parts / korb_subns_add / korb_time_set_subns が int64 の分子・分母で計算するので、10**18 を超える分母は切れる。任意精度（Rational の korb の演算）にする。（test-all 調べ 11/24）
- [P2][S] **grep に渡したブロックを each が保存して後で呼ぶと $~ が grep の呼び出し元に入らない**: test_variable の test_svar_with_ifunc: each が `@b = b` で grep の内側のブロック（CRuby は C の ifunc）を持ち、grep が返った後で `@b.call('foo')` すると、CRuby はその === の $~ を grep を呼んだフレーム（test メソッド）に入れる（result も $1 も "foo"）。koruby の grep は prelude の Ruby のブロックで、grep に `__caller_backref()` を付けても、grep が返った後に走るブロックの $~ の行き先は grep の呼び出し元にならない。（test-all 調べ 11/24）
- [P2][M][推定] **文字コードの変換器が入った経路の binmode が先読み分を変換済みのまま返す**: 変換器の無い universal newline の経路は 11/24 に直した（done.md）。`"rt:euc-jp:utf-8"` のように変換器（rep->rconv）が入ると、rbuf は変換後の文字だけを持つので、binmode で元に戻せない（test_io_m17n の test_binmode2）。test_read_mode（1824 行目）は別に調べる。（test-all 調べ 11/24）
- [P2][S] **行の coverage を CRuby のコンパイラの行の決め方に**: 新しい spec（library/coverage/result/lines・line_stub・methods、27 F）は CRuby の iseq の行イベントそのもの: 代入は値の始まる行、Hash リテラルは値の中の最初の呼び出しの行、効果の無い文（リテラル・変数の読み）は数えない、if / unless の条件の行、偽の定数の条件の枝は数えない（最適化で消える）、modifier unless の真の定数、補間の前の文など。koruby は文の並びの先頭行で数える。（11/24）
- [P2][S] **C から出す例外が組み込みの例外クラスの #initialize の上書きを通らない**: CRuby の rb_raise は rb_class_new_instance（= .new → #initialize）で例外を作るので、`class EncodingError; def initialize(...) = ($x = true; super); end` の後の `:"#{不正な UTF-8}"` で上書きが呼ばれる（test_insns_leaf の test_intern_is_not_leaf）。koruby の korb_raise は KorbException を直に作る。組み込みの例外クラス（か Exception）に利用者の initialize が定義された時だけ立つ vm の印を見て、立っていれば .new を送る形にする（全部の raise の経路に関わるので速さと再入に注意）。（11/24）
- [P2][L] **Fiber scheduler の block / unblock（スレッドの同期の待ち）**: non-blocking fiber で Thread#join・Mutex#lock・Queue#pop・SizedQueue#push・ConditionVariable が待つと、CRuby は scheduler.block(blocker, timeout) を呼び、相手が scheduler.unblock(blocker, fiber) で起こす。koruby はその場で眠り「No live threads left. Deadlock?」（core/thread/join・core/mutex/lock・core/queue/pop・core/sizedqueue/push の「with Fiber scheduler」、合わせて 7 E）。Kernel#system / Process.waitall の scheduler.process_wait も同類（core/kernel/system・core/process/waitall）。Addrinfo.getaddrinfo / Socket.getaddrinfo の scheduler.address_resolve（library/socket/addrinfo/getaddrinfo 2F 2E・socket/getaddrinfo 1E）、TCPSocket.new の connect の io_wait（library/socket/tcpsocket/initialize 1F 3E）も。scheduler の無い経路を変えない形で（memory feedback_fiber_scheduler_cold_path）。（11/24）
  - まとめた重複（元の題「Fiber スケジューラの残り（Mutex / Queue / IO 一般 / join ほか）」、元は §6 の項目。2026-11-27 の整理で 6.19 を 1.18 へ）:
    - **Fiber スケジューラの残り（Mutex / Queue / IO 一般 / join ほか）**: **Fiber スケジューラ**（2026-09-28 一部済）: scheduler は thread ごと、差し替え・thread の終わり・at_exit の前に close、
      Fiber.schedule は #fiber、非ブロッキング fiber の Kernel#sleep と `cmd` の pipe 読みは scheduler 経由（graphql
      nonblocking_dataloader の 2 例）。**残り**: Mutex / Queue / ConditionVariable の block・unblock、IO 一般の読み書きの
      io_wait / io_read、Thread#join、process_wait、address_resolve、timeout_after は scheduler を通らない（その fiber の
      thread ごと止まる）。（w14 09/28）
- [P2][L] **Fiber scheduler の io_read / io_write hook**: scheduler が io_read を持てば IO#read はそれを通る（core/io/read_spec の「with a Fiber scheduler that implements io_read」）。koruby は io_wait だけ。scheduler は推奨しない機能なので、入れるなら scheduler の無い経路を変えない形で（memory feedback_fiber_scheduler_cold_path）。（11/24）
- [P2][L] **待っている IO を close したら scheduler.fiber_interrupt**: CRuby は IO ごとに待っている操作を記録し（io->blocking_operations）、close はそれぞれに scheduler.fiber_interrupt（4.1 は interrupt target、IOError「stream closed in another thread」）を送ってから全部が抜けるまで mutex で待つ（thread.c の rb_thread_io_close_interrupt / _wait）。koruby には記録が無い。library/socket/tcpserver/accept_spec の 1 例。（11/24）
- [P2][S] **基準を新しい master に上げて rubyspec が下がったファイル（48 本、baseline は REBASE=1 で取り直し済み）**: 新しい spec の例が増えた所と CRuby の挙動変更。WFAIL 5 は 11/24 に scheduler の io_wait で解消（done.md）。一覧は trials/2026-11-19-koruby-node-arena/logs/rebase88_regressions.txt: c/argf/each_line_spec.rb c/argf/readline_spec.rb c/argf/readlines_spec.rb c/array/find_index_spec.rb c/array/rindex_spec.rb c/class/inherited_spec.rb c/env/replace_spec.rb c/fiber/resume_spec.rb c/io/pread_spec.rb c/io/read_spec.rb c/io/sysread_spec.rb c/io/write_spec.rb c/kernel/system_spec.rb c/marshal/dump_spec.rb c/method/syntax_tree_spec.rb c/module/autoload_spec.rb c/module/set_temporary_name_spec.rb c/mutex/lock_spec.rb c/proc/syntax_tree_spec.rb c/process/exec_spec.rb c/process/waitall_spec.rb c/queue/pop_spec.rb c/sizedqueue/push_spec.rb c/thread/join_spec.rb c/unboundmethod/syntax_tree_spec.rb lang/defined_spec.rb lang/method_spec.rb l/bigdecimal/comparison_spec.rb l/bigdecimal/equal_value_spec.rb l/io-wait/wait_readable_spec.rb l/io-wait/wait_spec.rb l/io-wait/wait_writable_spec.rb l/socket/addrinfo/getaddrinfo_spec.rb l/socket/addrinfo/to_s_spec.rb l/socket/socket/getaddrinfo_spec.rb l/socket/socket/pair_spec.rb l/socket/tcpserver/accept_spec.rb l/socket/tcpserver/sysaccept_spec.rb l/socket/tcpsocket/initialize_spec.rb l/socket/unixserver/accept_spec.rb l/socket/unixserver/sysaccept_spec.rb l/socket/unixsocket/pair_spec.rb l/bigdecimal/precision_scale_spec.rb l/coverage/line_stub_spec.rb l/coverage/result/lines_spec.rb l/coverage/result/methods_spec.rb l/coverage/resume_spec.rb l/coverage/suspend_spec.rb。（11/24）
- [P2][M][推定] **基準を新しい master（868587dd18、11/24）に上げて出た hand test の差（15 本）の残り**: 11/24 に 12 本済（dstr の encoding 4・Method#inspect・定数の再代入・TracePoint の表・正規表現のエラー書式と Ruby::Prism（prism 2.1.0）・nil/true/false の ==・singleton_methods の並びはテスト側で sort）。残り: Ractor の 3 本（ractor_isolation_copy_1020 の文言と IsolationError、ractor_select_port の select の順、gem_w20_fixes_1027d の port の id。Ractor は user「今はまだいいや」）と new_backtrace_frames_1021（String.new のフレーム: 並びは互換対象外）。（11/24）
- [P2][S] **`[str].pack('p')` が同じ文字列でも呼ぶたびに違う値**: koruby の p / P は文字列の写しを側表に入れて 1 始まりの番号を詰める（移動する GC で生ポインタは使えない）ので、同じオブジェクトを 2 回 pack しても番号が違う（test_pack の test_pack_with_buffer 909 行: `addr == [buf].pack('p')`、CRuby はバッファの番地なので同じ）。同じオブジェクトに同じ番号を返すには文字列に印（内部 ivar など）が要るが、pack のループは配列の中身を GC なしで読む前提で、ループ中の ivar 設定は確保（GC）を起こしうる。ループの後でまとめて付けるか、番号を object_id の側表で引くか。（test-all 調べ 11/24）
  - まとめた重複（元の題「`[buf].pack("p")` のアドレスが buffer: への書き込みの後で変わる」、元は §1 の項目。2026-11-27 の整理で 1.26 を 1.23 へ）:
    - **`[buf].pack("p")` のアドレスが buffer: への書き込みの後で変わる**: `[buf].pack("p")` のアドレスが、buffer: への書き込みの後で変わる（test_pack の test_pack_with_buffer）。（test/ruby 10/17〜）
- [P2][S] **TCPSocket.new の fast_fallback: / test_mode_settings:（Happy Eyeballs v2）**: CRuby の test_tcp の 13 件は CRuby の C の Happy Eyeballs の実装の試験用の引数（`test_mode_settings: { delay: …, error: … }`）で、名前解決と接続の順番・時機を差し込む。koruby の TCPSocket.new は getaddrinfo の結果を順に試すだけで、この引数を知らない（ArgumentError: unknown keywords）。（test-all 調べ 11/23）
- [P2][M][推定] **ブロックなしの Array#reverse_each / each_with_index / each_slice がその時点の要素の写しの Enumerator を返す**: 11/23: each_with_index と each_slice も写し（`a.each_with_index` の後の `a << 4` が出ない）。Enumerator の values を読む所は enumerator.c だけで 25 か所（each / to_a / size / next / peek / rewind / with_index / take…）あり、一部だけ作り直すと食い違いが増えるので、作り直す入り口を 1 つに集めてからにする。以前の記述: 11/22 に確かめると Hash#each / each_key / each_pair / each_value は直っていた（後で足したキーが to_a / size に出る）。残りは Array#reverse_each: 後で `<<` した要素が出ない。`__to_enum_sized`（each を呼び直すジェネレータ）にすると正しいが、手元で `a.reverse_each.map { }` 10 万回が 0.57 → 1.09 s（CRuby 0.88）、`.next` が 0.45 → 4.43 s（sys 3.40 s、Fiber のスタック）になったので戻した。C の配列の Enumerator に元の配列と演算を持たせ、反復を始めるたび（each / size / rewind）に作り直す形が要る。StopIteration#cause は 11/21 に直した。（test/ruby 10/17〜）
  RbConfig は prelude（system.rb）で、prelude の中でも使っているので移すなら使う側も見直す。（test/ruby 10/17〜）
- [P2][S] **Hash の探索で hash が等しいとき CRuby は探す側の eql? を呼ぶ**: Hash の探索で `hash` が等しいとき、CRuby は探す側の `eql?` を呼ぶ（`{M[] => 1}.key?([])` は `[].eql?(M[])` で true。M は Array の子で `hash` と `eql?` を定義）。koruby は 2 つの向きとも false で、`M#eql?` も呼ばない（2026-11-17、手で確かめた 1 例だけ）。11/21 調べ: 今は `{[] => 1}.key?(M[])` は CRuby と同じく false、`{M[] => 1}.key?([])` だけが違う。探す側が素の Array なので korb_hash_find_ctx_h は C の探索（korb_hash_find）に行き、入っている M[] の #hash / #eql? を尋ねない。小さい Hash にも「利用者の #hash を持つキーが入っている」印が要る（khints は大きい Hash だけ）。
  hand/builtin_subclass_hash_eql_caseeq の 7 行目（`{M.new([]) => 1}.key?([])`、期待 false）が、統合ブランチを master に merge した試しの STRESS=64+PURGE のゲートで 1 回だけ違った。STRESS ありで直接 90 回・ハーネスで 10 回流しても再現しない。この経路との関係は未確認。（test/ruby 10/17〜）
- [P2][M][推定] **CRuby の test/ruby/enc/ の残り**: CRuby の test/ruby/enc/（22 ファイル、tools/cruby_tests.sh ruby は test/ruby 直下だけで数えていなかった）: CRuby は全部通り、
  koruby は emoji 19・gb18030 1・utf16 1（10/23。iso_8859 / windows_1252 / cp949 / case_mapping / case_options は 0）。
  utf16 の 1 件は gsub の結果のエンコーディング: CRuby は置換を書き足すたびに互換を調べ、`"ab\0\ncd"`（UTF-16BE）の
  `gsub(/./, "xy")` は UTF-8 の "xy" の後に UTF-16BE の "\0\n" を足すところで CompatibilityError。全部置き換わると結果は UTF-8。
  koruby は受け手のエンコーディングのまま。
  gb18030 の 1 件は壊れたバイト列の chop: 不完全な 4 バイト文字 "\x81\x30" を CRuby は 1 文字として消し、koruby は 1 バイトだけ消す
  （CRuby は Onigmo の gb18030 の後ろ向き状態機械 left_adjust_char_head で文字の頭を探す。koruby は前から数える）。
  shift_jis は 10/23 に 0（done）。（test/ruby 10/17〜）
- [P2][M] **test/ruby の残り（10/19）: エンコーディングの細部**: test/ruby の残り（10/19 に見て見送ったもの）:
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
  - `Proc#refined` の入れ子: refined 本体の中で作った Proc を refined すると外側の refinement を引き継がない
  （Proc が作られた時点の字句的な refinement を持っていない）。test_proc の refined 系 9 件もこの機能まわり。
  - `module it::Foo; X; end` を別の外側で 2 回: 定数表が平らなので 2 回目も最初の `Foo::X` を読む（test_class、Bug #20948）。
  - private の判定が「受け手 == self」なので `(self).priv` や `o = self; o.priv` も通ってしまう（CRuby は字句的な `self.` だけ）。
  - `Enumerator#lazy` が元の Enumerator を配列にしてしまう（`"foo".each_char.lazy.inspect`）。
  - NoMethodError#private_call? が `self.foo` で false（CRuby は字句的な `self.` を FCALL として true）。上の `(self).priv` と同じく構文の印が要る。（test/ruby 10/17〜）
- [P2][S] **Rational の残り（大きな指数の上限・派生クラス・coerce）**: 指数が 2^28〜2^32 の `Rational("1e300000000")` は koruby が Integer#** と同じ上限で "exponent is too large"（CRuby は計算する、数秒〜数分）。
  派生クラスは 11/23 に演算・convert・Marshal で保つようにした（done.md）。残り: `2 ** r` と `Rational(r, 2)`（CRuby は Rational#coerce が子クラスで包み、Kernel#Rational は `r / 2` を通すので子クラス）、`Rational#coerce` 周り。（test/ruby 10/17〜）
- [P2][M] **test_m17n / test_m17n_comb の残り（正規表現の EUC-JP / Shift_JIS ほか）**: test_m17n / test_m17n_comb の残り（10/18、13F / 12F+1E）: 大半は正規表現（EUC-JP / Shift_JIS の \xHH、埋め込みの escape 検査、
  Regexp.union の符号化の不一致、/ሴ#{"\x80"}/ の SyntaxError）。それ以外: 不正な UTF-8 の受け手で count / squeeze /
  delete が ArgumentError を出さない（coderange のキャッシュが無いので毎回走査になるため見送り）、UTF-16 の succ と chomp(rs) の
  符号化、ISO-8859-x の casecmp?、EUC-JP の each_line(sep)、split / scan / sub の不正なパターン文字列の RegexpError。
  EUC-JP / Shift_JIS の tr / delete / squeeze / count は prelude の __korb_wide_tr（文字ごとの代用コードポイントで UTF-8 経路）に回す。（test/ruby 10/17〜）
  - EUC-JP / Windows-31J の正規表現の `\xHH` の escape が合わない: EUC-JP / Windows-31J の正規表現を同じ符号化の文字列に照合すると、`/\xc2\xa1/e` のようなバイトの escape が合わない（nil）。
    照合は UTF-8 に寄せて行うが、パターンの \xHH 列を元の符号化の 1 文字として読み替えていない（test_m17n の regexp_euc / sjis）。
    `/#{s1}#{s2}/` の埋め込みごとの escape 検査（"too short escaped multibyte character"）も無い。（test/ruby 10/17〜）
- [P2][M][推定] **Time の残り（memsize・秒の上限・Marshal の壊れた値）**: test_time の残り: ObjectSpace.memsize_of（test_memsize）。秒の上限は 2**126（CRuby は無い）。Marshal の壊れた月・offset は未確認。11/22 に確かめると、Rational の subsec（`Time.at(Rational(2,3)).subsec` が (2/3)）・%N / %15N の 10 桁目以降・iso8601(12)・to_r・round・Marshal の往復は CRuby と同じだった。（test/ruby 10/17〜）
- [P2][M] **Hash を空にしても ObjectSpace.memsize_of が縮まない**: test_hash の test_memory_size_after_delete（1000 件入れて全部 delete すると memsize が 1/10 未満に戻る）。koruby は delete で容量を縮めない（korb_hash_remove_at は len だけ減らす）。縮めるには delete の経路で再確保（GC の点）が要るので見送り。（11/24）
- [P2][M] **Data.new は initialize を remove_method した後も通る**: test_data の test_new_with_all_positional_arguments_without_data_initialize。`Data.send(:remove_method, :initialize)` の後の `klass.new(1, 2)`（`new(foo: 1, bar: 2)` も）は CRuby が BasicObject#initialize へキーワードを渡して ArgumentError「wrong number of arguments (given 1, expected 0)」、koruby は Data の `new` の速い経路（korb_send.c の korb_class_new 周り、is_data）が initialize を引かず直接埋める。ISEQ の上書きだけ見て CFUNC の既定（korb_m_data_initialize）かどうかを見ていない。直すなら duinit の rfn を比べる 1 分岐（Data.new の経路）で、dispatch の速い経路に触れるので見送り。（11/24）
- [P2][L] **test_io_m17n の text mode（"r+t"）の cbuf**: test_cbuf（"r+t" で ungetc した後の readpartial / read / each_byte / getbyte ほか全部が IOError「byte oriented read for character buffered IO」）と test_read_mode / test_binmode2（"rt" の変換済み先読み）、test_read_utf16le_invalid_surrogate_split_across_reads（InvalidByteSequenceError#readagain_bytes が次の fill を待たず "A" で出る）。koruby の IO は文字変換済みの先読み（cbuf）の区別を持たない設計。（11/24 調べ）
- [P2][S] **eval の `__FILE__` の符号化の残り**: eval(src, b, fname) の fname が ASCII だけで UTF-8 でない（`"abc.rb".encode("euc-jp")`）と `__FILE__` は UTF-8（CRuby は EUC-JP）。parse.c の PM_SOURCE_FILE_NODE が非 ASCII の名前だけ符号化を見る（require 側の都合）。名前を渡さない `eval("__FILE__")` は CRuby が ASCII-8BIT（koruby UTF-8）、`[__FILE__, __dir__]` の `__dir__` と eval 内の例外の backtrace の文字列も fname の符号化にならない。（11/25）
- [P2][S] **`[1,2].index` の Enumerator が find_index と名乗る**: CRuby は `#<Enumerator: [1, 2]:index>`、koruby は `…:find_index`（index と find_index が同じ cfunc で、呼ばれた名前を知らない）。別の cfunc にすると Method#== / UnboundMethod#== が false になる（CRuby は alias で true）ので戻した。直すなら alias の同一視（rfn の組）を Method#== に足す。（11/25）
- [P2][S] **`def Array#[]` の性能警告が出ない（警告を作る Ruby コードが定義後の `[]` を使う）**: 11/25 に undef / remove_method は警告を表の変更の前に移して CRuby と一致した。`def` は korb_fire_method_added（定義の後）で警告するので、`class Array; def [](*); end; end` は警告の出力が自分で壊れて何も出ない。CRuby は定義の前。node_def が staged した link を定義の前に使う形（korb_perf_warn_flush の carry）に動かす必要がある。ほかに `Array#freeze` / `Hash#freeze` の remove_method は koruby ではそのクラスの自前のメソッドでなく NameError（CRuby は警告して外す）。（11/25）
- [P2][S] **GB18030 の `chop` が不完全な 4 byte の文字を 1 byte だけ落とす**: `"\x81\x30\x81".b.force_encoding("GB18030").chop` は CRuby が ""、koruby は "\x81\x30"（`"a\x81\x30"` は "a" と "a\x81"）。CRuby は Onigmo の gb18030 の left_adjust_char_head（後ろから状態機械で文字の頭を探す）。test_gb18030 の test_left_adjust_char_head。後方走査の状態表の移植が要る。（11/25）
- [P2][S] **`/\p{Alpha}/.encoding`（US-ASCII のソース）が CRuby は BINARY、koruby は US-ASCII**: 11/25 に \p が US-ASCII / BINARY で parse できるようになった副次の差。CRuby は \p を含む ASCII だけのリテラルを固定の符号化にしない扱い（未確認）。（11/25）
- [P2][M] **組み込みクラス（String / Hash / Array）の `initialize` の上書きを `new` が呼ばない**: `class String; def initialize(foo:) ...; end; end` の後の `String.new(foo: "OK")` が koruby は ""（上書きを無視）、Hash.new も Array.new も同じ（test_optimization の test_opt_new_string_initialize / hash_initialize）。`new` の組み込みの速い経路が上書きを見ない。dispatch の速い経路に 1 分岐足すことになるので見送り。（11/25）
- [P2][M][推定] **test_regexp の残り（11/25 に初めて最後まで走った）**: `\p` の SyntaxError（US-ASCII のソースで 1360 行）と test_match_aref の無限ループを直して、キャッシュ系（test_match_cache_* / linear_performance、マッチキャッシュが無く止まる）を除くと 181 件中 28F 12E（`-n '/\A(?!.*(cache|linear)).*\z/'`）。主な中身: Onigmo の警告・構文エラーを出さない（test_parse・test_unescape・test_posix_bracket・test_dup_warn・test_property_warn・test_initialize・test_parse_look_behind・test_parse_kg・test_too_many_*・test_too_big_compiled_program_length・test_invalid_*_in_utf16 は「RegexpError / 警告が出るはず」）、Regexp.timeout の上限（test_timeout_corner_cases の 18446744073.709553 に丸める）、case fold（ſ・ﬅ の ss / st、test_ss_in_look_behind・test_unicode）、`(?<=\K)` の位置（test_keep_in_lookbehind）、Regexp#to_s の x フラグの中の escape（test_to_s_escape_in_extended_comment・test_to_s_comment_in_char_class）、名前に NUL を含む名前付きキャプチャ（下）、test_once_multithread・test_once_implicit_match（`/o`）、RubyVM::DEFAULT_PARAMS。（11/25）
  - まとめた重複（元の題「test_regexp の残り」、元は §1 の項目。2026-11-27 の整理で 1.47 を 1.42 へ）:
    - **test_regexp の残り**: test_regexp の残り（10/18、打ち切り系を除く 143 件中 24F/2E）: マッチキャッシュ（test_cache_opcodes_* と linear_performance が
      指数時間で止まる）、Regexp.timeout 系（打ち切り）、可変長の後読み（astrogre は are の機能として受け付け、CRuby は
      "invalid pattern in look-behind"）、複数文字の大文字小文字畳み込み（/(?i:ss)/ と ſS、/\u00df/i と "ss"）、ISO-8859-1 などの /i、
      未定義の後方参照・{,n} の解釈・重複した文字クラスの警告などの細かいエラーと警告、/o の多スレッド。
      astrogre の tests/regex_test.rb はバイナリの文字クラス Regexp.new("[\xc3]".b) で CRuby 拡張の compile が失敗して途中で止まる（既存）。（test/ruby 10/17〜）
  - まとめた重複（元の題「test_regexp の残り（11/25 の再確認、cache / linear を除く 181 件中 23F 12E）」、元は §10 の項目。2026-11-27 の整理で 10.36 を 1.42 へ）:
    - **test_regexp の残り（11/25 の再確認、cache / linear を除く 181 件中 23F 12E）**: 小さく直せるものは無かった。内訳は Onigmo の警告（test_dup_warn / test_property_warn / test_posix_bracket / test_raw_hyphen…）、look-behind の検査（test_parse_look_behind / test_parse_kg）、`(?#\x{7FFFFFFF})` を含む文字クラスの扱い（test_to_s_comment_in_char_class）、`to_s` の拡張モードの escape（test_to_s_escape_in_extended_comment）、複数文字の case fold（test_unicode）、プログラムの大きさの上限（test_too_*）、名前に NUL（test_named_capture_with_nul）。
- [P2][S] **名前に NUL を含む名前付きキャプチャ**: `Regexp.new("(?<foo\0bar>.*)").names` が CRuby は ["foo\0bar"]、koruby は ["foo"]（名前が C の文字列で NUL で切れる。astrogre の名前の表と koruby_re_named / korb_md_name_idx が NUL 終端）。`m["a\0foo"]` の IndexError の文言も CRuby は「undefined group name reference: a\0foo」、koruby は「a」。test_regexp の test_named_capture_with_nul。直すなら名前に長さを持たせる（`cstr` の切り詰めの罠）。（11/25）
- [P2][S] **kf-6 の残り（codepoint の範囲外）**: (1) Emacs-Mule の `StringIO#ungetc(int)` / `%c`（stringio_ungetc_mbcput の残り 21 行）。CRuby の binary は enc/emacs_mule.c の code_to_mbclen と違う答え（0x8000-0xFFFF が 2 バイト、0x10FFFF も 2 バイト、0x800000-0xFFFFFF が 3 バイト、0x10000・0x110000・0x1000000 は invalid）で、規則を CRuby から起こす必要がある（korb_cp_mbcput は Emacs-Mule を -2 = Integer#chr にフォールバックしている）。(2) `"".encode("UTF-16")` が BOM（"\xFE\xFF"）を返す。CRuby は空文字列のまま（中身があるときだけ BOM）。(3) IO#ungetc(int) は korb_cp_mbcput を使っていない（io.c の自前の規則）。（11/28）
- [P2][S] **kf-5 の残り（正規表現の警告と UTF-16/32）**: (1) 警告が出ない経路: 補間のある `/#{s}*/`（node_regexp_dyn。位置が行から取れない）、`"aa".match("(?:a+)+")`（文字列のパターン）、UTF-16/32 の Regexp.new（korb_re_emit_warnings は wv==2 のときだけ）、リテラルの本文の規則（parse.c の警告は本文を常に付ける。Regexp.new は WARN_BUFSIZE の規則）。p1 の検証は trials ではなく dev の tmp。(2) UTF-16/32 の Onigmo の escape: `\M-a`・`\M-\C-a`（CRuby は 1 文字に一致）、`\c` 末尾（"end pattern at control"）、8 進 `\101` `\0101` `\08`（"too short multibyte code string"）。regexp_wide_escapes2 の残り 27 行。(3) UTF-16/32 の Regexp#inspect（CRuby は NUL 入りの UTF-8 を返す。koruby は UTF-16 のまま）。regexp_wide_escapes の残り 50 行の大半。（11/28）
- [P2][S] **正規表現の検査と警告（Onigmo）**: (1) look-behind の長さの検査: `(?<=.*)` `(?<=a*)` `(?<=(a|bc))` `(?<=a{2,})` `(?<!a+)` は CRuby が「invalid pattern in look-behind」、koruby は受け付ける（astrogre に固定長の解析が要る）。(2) `(.\g<1>)` `((?<v>))\g<0>` は CRuby が「never ending recursion」、koruby は受け付ける。(3) 警告を出さない: 「character class has duplicated range」（`[aa]` `[a-cb]` `[[:alpha:]a-z]`）、「regular expression has redundant nested repeat operator」（`a**` `(?:a*)*`）、「nested repeat operator '+' and '*' was replaced with '*'」（`a+*`）、「invalid Unicode Property \p」、「Unknown escape \y is ignored」（`\y` `[\y]`）、「character class has ']' without escape」（`[]]`）。（nested repeat の 2 件は 11/28 kf-5 で直した。astrogre_warnmsg は改行区切りで複数持てるようになったが、位置は持たない。）test_regexp の test_dup_warn・test_posix_bracket・test_parse・test_property_warn ほか。（11/25）
- [P2][S] **巨大な値の引数で CRuby と違う所（11/25 の調べ、残り）**: (3) `"a" * 2**62` ほかは CRuby が NoMemoryError、koruby は ArgumentError「argument too big」（割り当ての失敗の種類の違い）。(7) `String.new(capacity: 2**62)` は CRuby が NoMemoryError、koruby は空の String。(8) 巨大な Fixnum 範囲（`(1..2**40)`）で、count / sort_by / each_cons ほかは直した（done.md）。sort { break }・chunk_while / slice_when の巨大な範囲など。直した分は done.md（11/25: Range#last の巨大な個数、pack/unpack の個数、sprintf の N$、Range#sum のブロック）。
- [P2][S] **`\g<-x>` の「invalid group name <-x>>」**: CRuby は `Regexp.new('\g<-x>')` の文言に閉じの `>` が重なる（`<-x>>`）が、`(a\g<-x>)` は `<-x>`、`(a\g<->)` は `<->)>` で、Onigmo が名前を取る範囲が一定でない（パターンの末尾までを含むらしい）。koruby は `<-x>`。（監査 11/25）
- [P2][S] **行き先の無い break の backtrace にブロックの段が無い**: `pr = m { break 1 }; pr.call` の LocalJumpError の backtrace が、CRuby は「block in <main>」（break を書いた行）から、koruby は呼んだ行の <main> から。11/23 調べ: LocalJumpError はブロックが抜けた後、Proc#call の側（korb_send.c の korb_break_orphan_p の後の korb_raise_break_lje）で作るので、ブロックの段は既に無い。break の時点（node_block_break）で行き先の無さを判定するには、ブロックの中から自分の Proc を引く手段が要る。（test_enum の残りから 11/22）
- [P2][M][推定] **変換（test_transcode）の残り**: 変換（2026-10-17、Encoding::Converter を CRuby の econv の写しにした後の残り。11/24 時点の test_transcode は 105 件 0F 0E）:
  GBK・GB2312・GB12345・GB18030・EUC-JIS-2004・eucJP-ms・Big5-HKSCS・Big5-UAO・EUC-KR・CP949 などの変換表が無い
  （ConverterNotFoundError）。UTF8-MAC（NFD の合成）・CESU-8 は UTF-8 の別名扱い。CP51932→CP50220 の符号化器は
  半角カナを保留して濁点と合成する処理が無く CP50221 と同じ（test_to_cp50220_partial_output）。
  Converter は 1 バイトずつ Ruby で回すので CRuby の約 80 倍遅い（400KB で 1 秒）。String#encode は C の経路のままで、
  エラーのときだけ Converter でやり直して例外を作り、stateless-ISO-2022-JP / CP5022x と ASCII 非互換・ISO-2022-JP 側の
  `xml:` だけ Converter に回している。Converter を速くするなら Elem__#run0 の :table 経路を C にする。（test/ruby 10/17〜）
  - まとめた重複（元の題「Big5 / GBK / EUC-KR の transcoder が無い」、元は §1 の項目。2026-11-27 の整理で 1.53 を 1.49 へ）:
    - **Big5 / GBK / EUC-KR の transcoder が無い**: Big5 / GBK / EUC-KR の transcoder が無い（w12 A11、csv test_encoding_with_default_internal）。（09/27）
      - UTF-8 → EUC-KR の変換器が無い: **UTF-8 → EUC-KR の変換器が無い** (erb test_erb_m17n の 2 例、ConverterNotFoundError)。（w13 09/28）
- [P2][S] **挿入後に特異メソッドで #hash を変えたクラスのキーが Hash で引けてしまう**: `h = { K => 1 }; class << K; def hash = 7; end; h[K]` → CRuby は nil（挿入時のバケットと違う）、koruby は 1。挿入時に hint を記録しない経路で入ったキーは、後の #hash を比べずに eql? で見つかる。master でも同じ。（10/06）
- [P2][L][推定] **選択肢の `*` が astrogre の generic rep で 1 反復 1 C フレーム**: 大きな入力で選択肢の `*`（`"(?:[^%&"]|%NAME;|&NAME;)*"` など、class でない body）が astrogre の generic rep で
  1 反復 1 C フレームになり stack overflow（rexml parse/test_entity_declaration・test_attribute_list_declaration の
  linear_performance）。設計検討中。（09/27）
- [P2][M][推定] **JSON::ResumableParser が無い**: JSON::ResumableParser は未移植 (json 3.0.2 の純 Ruby 移植 lib/json/ext/parser.rb に無い)。（drop-in 09/26）
- [P2][S] **JSON.generate の深い入れ子で SystemStackError**: JSON.generate の深い入れ子: koruby 4,000〜8,000 段で SystemStackError（CRuby の C 実装は 50,000 段まで）。
  lib/json/ext/generator.rb の gen ↔ array/object が Ruby 再帰。gen が省略可能引数を持つので汎用の引数束縛経路
  （korb_invoke_method）を通り、その C フレームが大きかった（エラーメッセージ用の配列: 936 → 424 byte に縮めて
  2,000〜4,000 段 → 4,000〜8,000 段）。明示スタックの反復に書き直すのが本筋。parse は反復なので 100,000 段でも通る。（drop-in 09/26）
- [P3][S] **UTF-16/32 の Regexp は UTF-8 に decode して offset を戻す方式**: **UTF-16/32 の Regexp は UTF-8 に decode して offset を戻す方式**（builtins/regexp.c korb_re_exec_wide）。subject の decode は
  VM に 1 entry の cache（中身の memcmp で検証）で、大きな UTF-16 CSV の parse はまだ O(n²)（8000 行 1.36 s、CRuby 0.03 s。
  memcmp が 61%）。O(1) にするには String の変更 epoch か、astrogre の UTF-16 native 対応か、strscan 側の UTF-8 影コピー。
  既知の差: wide な Regexp#inspect が UTF-8（CRuby は US-ASCII）、StringScanner の pos が文字の途中だと CRuby は raise・
  koruby は繰り上げ、gsub の置換文字列の `\k<name>`、Regexp#names が []。（09/27）

## 例外・backtrace・警告

- [P2][M][推定] **C 拡張の代わりの lib/ruby/*.rb の私的なフレームが backtrace に並ぶ**: C 拡張の代わりに Ruby で書いた lib/ruby/*.rb（zlib・date ほか）の中から出た例外の backtrace に、その .rb の私的なフレーム
  （`zlib.rb:169:in 'Zlib::ZStream#__run'`…）が並ぶ。CRuby は C のメソッド 1 段（呼び手の file:line に 'Zlib::Inflate.inflate'）。（w19 / w20 10/27）
- [P2][L] **koruby の標準ライブラリの backtrace のパスが `/lib/ruby/<ver>/` の形にならない**: koruby の標準ライブラリ（lib/erb.rb など）は $LOAD_PATH に木の lib/ そのままで載るので、backtrace のパスが `/lib/ruby/<ver>/` の
  形にならない。rspec の既定の backtrace の除外（`/lib\d*\/ruby\//`）にかからず、ERB#result の段が CRuby より多く出る
  （rspec-core の documentation / progress formatter の spec 2 本）。root/lib/ruby/<ver>/ に lib を載せて $LOAD_PATH をそちらに
  するのが筋だが、AOT の profile の key がパスを含むので要計測（10/22）。（10/20）
- [P2][S] **#to_str が nil を返したとき・変換を遅らせる所の文言**: 11/22 に、String でも nil でもない値を返す #to_str は、to_str を送る 59 か所（送った直後の state 確かめに 1 行）とパスの 3 か所で CRuby の「can't convert X into String (X#to_str gives Y)」にした（done.md）。残り: (1) #to_str が nil を返すとき、StringValue 相当の所（`"s" + x`・count・[1].join・File.join ほか）は CRuby が「(X#to_str gives nil)」、koruby は「no implicit conversion」（所ごとに check 型か strict 型かを分ける必要がある）。(2) each_line / upto のブロック無しは 11/25 に直した（done.md）。(3) encode・require・between?（Comparable の <=> が nil 扱い）は別の経路で「no implicit conversion」/ ArgumentError のまま。（10/20）
- [P2][S] **1 引数の #respond_to? の非推奨の警告に位置が無い（C のメソッドの中の変換）**: Array#concat の to_ary・Kernel#Array・Integer() の中で尋ねた 1 引数の #respond_to? の警告に、CRuby は呼んだ行（Integer() は `<internal:kernel>:279`）を付けるが、koruby は位置なし（korb_user_respond_to は c->carry_base しか見ず、C のメソッドの呼び出し元の印が届かない。届けるには C のメソッドの呼び出しごとに CTX へ書くことになり、それはしない）。Array#first(o) の to_int では koruby は尋ねない（CRuby の Array#first は Ruby、<internal:array>:137）。警告そのものと振る舞いは 11/21 に揃えた。2 行目の「respond_to? is defined here」は 11/23 に category: :deprecated 付きにした（下の訂正）。（10/20）
- [P2][M][推定] **C から出す警告が Warning.warn の raise を捨てる（korb_warn / korb_warn_at の残り）**: 11/22 に korb_warn_caller（C のメソッドの警告、35 か所）と定数の再定義の警告は伝えるようにした（done.md）。11/25 に area 1（BOM・glob・/n・remove_method・Struct 定数・format の 9 か所）は伝えるようにした（done.md、korb_warn_r / korb_warnf_at_r）。残りは void の関数の中の korb_warn / korb_warn_at と korb_warn_caller（alias の prepended / Object への fallback の非推奨 2 か所、korb_warn_serious_link の def / undef の「may cause serious problems」、korb_perf_warn_flush の performance 警告、定数の deprecated、refinement の「not defined at the refinement」）で、いずれも呼び手（method の定義・undef・定数参照）が void か、速くない道だが多数の呼び手を RESULT にする波及がある（area 2）。（10/20）
- [P2][M][推定] **crash report の Control frame / Ruby level backtrace が空**: crash report の Control frame / Ruby level backtrace は空（handler から CTX を引く手段が無い: 大域の current ctx は禁止）。（test/ruby 10/17〜）
- [P2][S] **130000 引数の eval の SystemStackError（test_exception の test_too_many_args_in_eval）**: 11/22 に test/ruby/test_exception.rb を koruby で流すと 99 件中 1F でこれだけ（SyntaxError#detailed_message 経由の表示・$DEBUG の errinfo・NameError の文の NUL は CRuby と同じになっていた）。test_proc の 6F+1E は全部 Proc#refined（別の項目）。koruby は 140000 個の引数が値のスタックに入るので `raise` が ArgumentError（given 140000, expected 0..3）。CRuby の SystemStackError は VM スタックがあふれること由来で、合わせるならわざと上限を設けることになる（要判断）。（test/ruby 10/17〜）
- [P2][M][推定] **END ブロック中の NameError で error_highlight の抜粋が出ない**: END ブロック中の NameError をファイル実行したとき error_highlight の抜粋が出ない。（test/ruby 10/17〜）11/22 調べ: at_exit の中の例外は korb_drain_report → korb_report_uncaught_fp_shown（#detailed_message を通らない）で出る。korb_report_uncaught_detailed_x に切り替え、先に korb_capture_backtrace すると下線は出るが、余計な「from x.rb:0:in <main>」が付き、cause のある形（shown の数え）とシグナル用の memstream の経路は別に要る。戻した。
- [P2][M] **実行中のメソッドを再定義するとそのフレームの file が新しい定義になる**: korb_class_method_slot は再定義でエントリを使い回す（in place）ので、走っている古いフレームの
  backtrace は新しい本体のファイルを名乗る（`def m; require "x"（m を再定義）; m; end` の外側の m が x.rb）。
  prelude 由来のメソッドだけは新しいエントリにした（`core` フラグ、irb の Binding#irb）。一般化すると
  再定義のたびに orphan が増える（20 万回の再定義で +126 MB / 2.4×）ので見送り。直すなら「いまスタックに
  いるか」を安く判定するか、古いエントリを参照数で解放する。（09/28）
- [P2][L] **error_highlight の node id は行からの推定**: **error_highlight の node id は行からの推定**（2026-09-29）: koruby の backtrace は行しか持たない（frame link は 31 ビットの
  即値に行 17 ビット + 距離 12 ビット）ので、`RubyVM::AbstractSyntaxTree.node_id_for_backtrace_location` はファイルを Prism で
  読み直し、例外の name・ブロック・def で 1 つに絞れたときだけ id を返す（絞れなければ下線なし、誤った下線は出さない）。
  残り: 同じ行に同名の呼び出しが 2 つ以上 / 引数の中の呼び出し、eval（module_eval(src, "x.erb", n) の ERB テンプレート）は
  名前のファイルを読むので当たらない（Rails のエラー画面でテンプレートの行に下線が付かない。CRuby は付く）。正確にするには
  呼び出し地点ごとの node id を frame link か側表で持つ設計が要る。（Track A 09/29〜）
- [P2][S] **`Array.new(n, default) { }` の警告: サブクラスの `super(a, b)` から呼ぶと位置が無い**: 11/21 に確かめると、直接の呼び出しは CRuby と同じく呼び出しごとに file:line 付き。Array のサブクラスの initialize の `super(a, b) { }` から呼ぶと、koruby は位置なし（korb_warn_caller の link が super の経路で置かれていない。11/21 調べ: ブロック付きの super（node_super_blk）は引数を Array にまとめて渡すので、組み込みの引数の並びの手前に呼び出し元の印が無い）。11/23 調べ: `super(a, b, &bl)`（node_super_blkproc）も同じ。super から C のメソッドに入る korb_super_cfunc は引数を呼び出し側の slots のまま slice にするので args.p[-3] に link が無い。置くには引数を写し直して link を積む（super で C に入る毎回の書き込み、railsbench の SafeBuffer → String が通る）ので保留。（trials/2026-11-21-koruby-todo-small/fx/w2.rb、Track A 09/29〜）
- [P2][S] **同じ行に raise が 2 つあるときの error_highlight の下線**: (2026-11-20) **同じ行に `raise` が 2 つあるとき、full_message / 捕まえない例外の表示の下線（error_highlight）が 1 つ目の `raise` に付く**
  （`begin; raise "inner"; rescue; raise TypeError, "outer"; end` で CRuby は 2 つ目の `raise TypeError, "outer"` の引数の下、koruby は 1 つ目の `"inner"` の下）。
  位置を行だけで引いているためと見るが未確認。trials/2026-11-20-koruby-unmerged-branches（8/31 の backtrace の枝の意図を確かめた試験 bt_intent.rb の唯一の差）。（Track A 09/29〜）

## 反省（TracePoint・ObjectSpace・RubyVM・Method / Proc の情報）— スコープ表では範囲外、ベストエフォート

> 100% 互換は狙わない（AOT の SD は実行中に解釈系へ戻れない）。rubyspec の core/tracepoint（76 例）は通過率に数えない。
> 実装（builtins/tracepoint.c）: parse がユーザコードの文の先頭（prism の newline フラグ、1 行 1 回）と def / ブロック /
> class の本体を記録し（head.line = 記録番号）、有効化した瞬間にユーザコードの全ノードを解釈系の dispatcher に戻して
> 記録したノードだけ korb_trace_dispatch に差し替える（無効化で戻す、method_serial を上げ AOT の直接呼び出しを外す）。
> 無効時に実行される命令は増えない（fib で ±0）。parse は記録の分 +0.9〜1.3%（net/http の require / 10 万行の -c）。
> ObjectSpace.trace_object_allocations: 実装: 記録中は GC の `stress` を立て間隔を最大にして全割り当てを aro_gc_alloc_raw に通し、そこの alloc_hook
> （共有ランタイム、既定 NULL）が TracePoint の文の記録（いま走っているユーザコードの文とそのフレーム）から位置を取り、
> 弱い表 alloc_tab（GC の移動に追従）に入れる。無効時の速い経路は不変。

- [P2][M][推定] **C メソッドの中から呼ぶメソッドの c_call が出ない**: `Array(nil)` の中の `nil.to_a`、`1 == :b` の中の `Symbol#==` のように、C メソッドの中から呼ぶメソッドの c_call が出ない。（10/25、power_assert）
- [P2][M][推定] **eval の中で作った Proc の #binding に、その eval で初めて代入した局所変数が出ない**: eval(str) の中で作った Proc の #binding に、その eval の中で初めて代入した局所変数が出ない（外の binding の変数は出る）。（10/25、power_assert）
- [P2][M][推定] **c_like のメソッド: Enumerator の fiber の中の c_call :each が出ない**: CRuby で C の method を prelude の Ruby で書いたもの（c_like。Enumerator#next など）の c_call / c_return は 10/28 から
  korb_dispatch_method の ISEQ の枝で出す（:c_call を追う間は KORB_TRACE_C_KIND_P が c_like をキャッシュから外す）。CRuby が
  Enumerator の fiber の中で出す `c_call :each`（path が空）はまだ出ない。（10/25、power_assert）
- [P2][S] **binding.eval の中の例外の backtrace**: `b = binding`（1 行目）… `b.eval("raise")`（3 行目）の backtrace が、CRuby は「(eval at f:3):1」と 'Binding#eval' の 3 段、koruby は「(eval at f:1):1」と 'Kernel#eval'（11/22 までは 'Kernel.eval'）の 4 段。koruby の Binding#eval は prelude の Ruby（__keval = Kernel#eval を自分を受け手に呼ぶ）で、その段と、eval の場所が binding を取った行になる。（11/22）
- [P2][S] **String.new / Class.new の c_call と owner**: CRuby の String.new / Class.new は特異クラスの C のメソッド（owner #<Class:String> / #<Class:Class>）で、c_call :new と中の c_call :initialize が出る。koruby は汎用の Class#new（owner Class）で、TracePoint の c_call / c_return が 1 つも出ない（Object.new と利用者のクラスの .new は出る）。（11/23）
- [P2][M] **rbs の読み込みの :call の回数が CRuby と違うメソッドがある**: rbs の読み込みを :call で数えると、CRuby と回数の違うメソッドがある（TypeParam#unchecked? CRuby 612 / koruby 591、
  Namespace#absolute? 35468 / 35349）。koruby の数は毎回同じだが、hook の割り当てを減らすと 602 / 35411 に動く。原因は未調査（10/28）。（10/25、power_assert）
- [P2][L][推定] **RubyVM::InstructionSequence#to_a に命令列が無い**: koruby の ISeq は構文検査と #eval だけ。to_a の命令列には、Method / Proc の ISeq に限って、本体の静的な Regexp リテラルを
  `[:putobject, re]` として入れる（2026-10-26、net-imap の test_regexps の 45 本）。syntax_tree の Index の ISeqBackend は
  defineclass などの命令を辿るので、index_test の 22 本は空のまま。YARV の命令列は作らない方針。（10/25）
- [P2][S] **env の無いトップレベルの binding で eval したブロックの binding に外の変数が出ない**: eval の文字列の中で作った lambda の binding に、その文字列の局所変数は 10/27 から出る（identity に vm->eval_locals の番号）。
  残り: env の無いトップレベルの binding で eval したとき、その中のブロックの binding に外のトップレベルの変数が出ない
  （`eval("items = [1]\n->() { items }", binding).binding.local_variables` が CRuby は [:items, :b, :l, …]、koruby は [:items]。
  env の無い binding の名前は eval のフレームの自前の局所変数として写すので、外の段へ鎖が続かない）。（w19 / w20 10/27）
- [P2][M][推定] **Kernel#raise の中の c_call**: C のメソッドが投げた例外の :raise の method_id・行と、捕まえられずに終わる C の例外の :raise は 11/23 に直した（done.md）。残り: Kernel#raise の中の c_call :exception / :initialize / :backtrace が出ない。（w19 / w20 10/27）
- [P2][L][推定] **test_settracefunc がシードによってファイルごと止まる**: 11/24 も同じ（868587dd18 の test で、seed 60321 / 1 は HEAD 3544da103・dev とも 240 秒で打ち切り。別の seed で 1 回は最後まで: 103 tests, 30F 5E。一度「TracePoint の表の更新で直った」と書いたのは seed の違いで撤回）。11/22 にも確かめた（master c556436f3 と dev の両方で、--seed=1〜3 は 120 秒で 8〜9 行のまま止まり、--seed=4 は test_target_different_bmethod_same_iseq の失敗が runner の外へ漏れて終わる）。 `tool/test/runner.rb test/ruby/test_settracefunc.rb --seed=N` で、N=1, 2, 4, 63517 は途中で AssertionFailedError（[Bug #18031] のテストの
  `<[:tp2, :tp1]> expected but was <[]>`）が run_test の外に抜けて止まる。N=3 は最後まで走る（39 failures）。整理前の 3f1da1d1 でも同じ。
  test/ruby の一括では、通るシードに当たったときだけ数が出る（38 / 39 の差もシード次第）。（10/24）
  - 10/28: test_settracefunc を流すと test_thread_trace の AssertionFailedError が runner の rescue を抜けてファイルごと止まることがある
    （--seed=40134 と 54506。70939952・71a53c73・5fe6a82b。-n test_thread_trace だけなら普通の失敗、ee932f11 の seed 23472 でも
    普通の失敗）。--seed=1〜3 ではファイルが 300 秒で終わらなかった。原因は未確認、10/28。（10/25、power_assert）
  - test_define_method_on_exception で止まる、10/27: CRuby の test/ruby/test_settracefunc.rb を通しで走らせると test_define_method_on_exception で止まる（master / dev とも、10/27）。
    `-n "/#(test_remove_in_trace|test_define_method_on_exception)$/" --seed=1` の 2 本で再現し、CPU 100% で traced な C 呼び出し
    （korb_dispatch_cfunc_traced → korb_trace_rb_core_p）を回り続ける。test_remove_in_trace は hook の中で set_trace_func(nil) を
    呼ぶ。単体のスクリプトに切り出すと再現しない。（w19 / w20 10/27）
- [P2][M][推定] **外の変数を読まない proc の binding が cref を持たない**: メソッドの中の、外の変数を読まない proc の binding は cref を持たない（定義元の手がかりが proc に残らない）。（10/16）
- [P2][M][推定] **有効化した時点で走っているフレームの残りの兄弟に効かない**: 有効化した時点で走っているフレームの、同じ node_seq の残りの兄弟には効かない（ASTro は子の dispatcher を親の
  dispatch 開始時に読む）。後から dispatch される文（begin の中、呼んだメソッド）には効く。AOT では走っているフレームの
  融合 SD 全体が対象外。（10/16）
- [P2][M][推定] **:a_call / :a_return、:fiber_switch、#instruction_sequence ほか**: :a_call / :a_return、:fiber_switch、:call の parameters（instance_method から取る近似）、TracePoint#instruction_sequence。（10/16）
- [P2][L] **外側の変数を読まないブロックの Proc#binding に引数・局所変数が無い**: `def t(a) = -> {}; eval("a", t(1).binding)` が NameError。cap_depth == 0 のブロックは身元だけの env
  （n = 0）を作り、フレームを escape させない（return 時の局所変数の写しを省く高速化）。Proc#binding のために
  常に写すと proc を作るメソッドの return がすべて遅くなる。rubyspec core/proc/binding_spec 1 例。
  2026-10-16 に実装して測った: 非捕捉ブロックの Proc 生成 1 回 +約 270 命令（+22%）で却下（~/ruby/src/ideas/rejected/koruby-proc-binding-nocapture.md）。（10/16）
  - メソッドの引数: `def o.m(some) = -> {}; eval("some", o.m(1).binding)` が NameError（CRuby は 1）。何も捕まえないブロックは
    環境を作らない（メソッドが戻った後はフレームが無い）。直すとブロックを作るたびに環境を確保することになり遅く
    なるので見送り。spec: core/proc/binding_spec。（10/16）
  - 9/26 の記録: Proc#binding: 外側の local を 1 つも読まない block の Proc は実 env を持たない (identity だけ)。作った
    フレームが呼び出し連鎖上に生きている間は Kernel#binding と同じ経路で見えるが、フレームが返った後は
    見えない (`def m(a) = -> {}; eval("a", m(1).binding)` が NameError、CRuby は 1)。Proc 生成時に実 env を
    作れば直るが、その Proc を作るフレームの return に close のコピーが乗る。rubyspec core/proc/binding_spec 1 例。（drop-in 09/26）
- [P2][M][推定] **trace_object_allocations: 位置が文の粒度、prelude の組み込みの中の割り当て**: 位置は文の粒度（同じ文の中の別の行の割り当ても文の行）。prelude で書いた組み込みメソッドの中の割り当ては
  呼んだユーザの文とメソッドに付く（CRuby は C メソッドに付く）。（10/16）
- [P2][M][推定] **trace_object_allocations: 開始時点で走っているフレームの残り**: 記録の開始時点で走っているフレームの残り（AOT では融合 SD 全体）は記録されない（TracePoint と同じ制限）。（10/16）
- [P2][M][推定] **trace_object_allocations: 記録中は GC の閾値が適応しない**: 記録中は GC の閾値が適応せず、realloc の in-place も使われない（stress の副作用、記録中だけ）。copy GC 以外は未対応。（10/16）
- [P2][M][推定] **`for x in obj` の each に渡るブロックの Proc#source_range / #syntax_tree**: for は obj.each にブロックを渡して回す（korb_for_each）。範囲も 10/21 から、両端が Integer なら配列を作らずに数え、
  それ以外（endless・Float・String）は each で回す（前は to_a で、`for i in 1..` が止まらなかった）。残りは each に渡る
  ブロックの Proc#source_range / #syntax_tree（ForNode）が prelude を指すこと（rubyspec 2 例）。（10/15）
- [P2][L] **Thread::Backtrace::Location#source_range**: **Thread::Backtrace::Location#source_range**（Ruby 4.1、`Ruby::SourceRange`）: 呼び出し位置の
  桁範囲が要る。koruby のフレームは行番号しか持たない（core/thread/backtrace/location/source_range_spec
  113 例が全部 NoMethodError）。Proc/Method#syntax_tree も同系統。（drop-in 09/26）
- [P2][S] **define_method のメソッドから super で入った define_method で :call / :return が出ない**: (2026-11-12) **TracePoint の :call / :return が、define_method のメソッドから `super` で入った define_method のメソッドでは出ない**:
  `class DA; define_method(:d1) { |a| a }; end; class DB < DA; define_method(:d1) { |a| super(a) * 10 }; end` を TracePoint(:call, :return) の下で
  `DB.new.d1(2)` すると CRuby は [:call, :d1] を 2 回、koruby は 1 回（trials/2026-11-07-koruby-pgo src/f30_fx.rb の初版、F30 の前の binary でも同じ）。（Track A 09/29〜）

## Ripper・prism

- [P2][M][推定] **params のある def の on_params / on_bodystmt の位置**: syntax_tree の node_test の 2 本は 10/27 に直した（括弧の無い def の空の params、rescue の連鎖の位置）。params のある def の
  on_params（`def m(a)` の CRuby は `)` の前の 1:7、`def m a` は改行の後の 1:8）と on_bodystmt の位置はまだ違う。（10/25）
- [P2][M][推定] **入力の終わりの構文エラーでの Ripper のイベント**: 2026-10-26 から、入力の終わりで止まる誤りでは回復した木を先に辿り、閉じていないノード（閉じの token が無いか長さ 0）の class / def /
  if / 配列などのイベントと、prism が補った `end` の kw を出さずに、最後に parse_error を出す（actionview の dependency tracker、
  syntax_tree の parser_test）。ブロックは本体を読んでいれば出す。（10/26）
  - 回復の還元: CRuby（bison）は ERR の後にも回復の還元（stmts_new / stmts_add / bodystmt / program など）を出すが、koruby は出さない。
    イベントの並びは source 順ではなく翻訳器の順（入力途中の誤りの回復と同じ）。（10/26）
  - 入力の終わり: 入力の終わりでの構文エラー: CRuby はそれまでに閉じた def などの event を出す（koruby は何も出さない）。（10/23）
- [P2][S] **rspec-given の natural_assertion_spec（Ripper の回復）**: rspec-given（w19）の natural_assertion_spec の 1 例（CRuby だけ失敗）も同じ根: 複数行の Then ブロックの先頭 2 行
  （`FauxThen {` と `ary = nil`、まだ閉じていない）を CRuby の Ripper は [:program, [:stmts_add, [:stmts_new], nil]] に回復するので
  行の取り出しがそこで止まり "Unexpected code" になる。koruby は nil を返して閉じ括弧まで読み、例が通る（1 行だけなら両方 nil、10/28）。（w19 / w20 10/27）
- [P2][S] **rspec-given の line_extractor_spec（for の誤りの回復）**: rspec-given（w19）の line_extractor_spec: `Ripper::SexpBuilder.new("  for all good men\n").parse` が CRuby は
  [:program, [:stmts_add, [:stmts_new], nil]]（for の `in` が無いエラーをその場で出して回復）、koruby は nil（prism の
  エラーのうち入力の終わりの "unexpected end-of-input" を選ぶので EOF 扱いになり、on_program まで黙る）。CRuby のエラーは
  次のトークンで "unexpected local variable or method, expecting 'do' or '{' or '('"。残りの 3 本（CRuby が落とし koruby が通る）は
  CRuby の parse.y の振る舞い。（w19 / w20 10/27）
- [P2][L][推定] **Ripper のイベントの順序と lineno / column、構文エラーの文言**: Ripper のイベントの順序と lineno / column（sord・annotaterb: parser event の column は CRuby では先読みしたトークンの位置。`require 'x'` の on_command が CRuby 1:23 / koruby 1:22）、構文エラーの "expecting ..." の文言（rspec-given。yard-junk の閉じ括弧は 10/27 に直した）。（w19 / w20 10/27）
  - 試して採らなかった版、10/27: Ripper の位置: parser event を一律に「ノードの次のトークンの終わり」に置く版を試した（10/27、~/ruby/var/kz/pending/
    rejected_g1027p_ripper_lookahead.py）。sord の `-1` の unary は合うが、`end` / `)` で閉じるノード（CRuby は先読みせずに還元）と、
    bounds がもうトークンを指しているもの（do ブロックの呼び出し）で行き過ぎ、annotaterb の 3 ファイルが崩れたので採らない。（w19 / w20 10/27）
  - 10/22 の scanner event: Ripper（prism の翻訳器）のイベントの順序と位置: 10/22 に、省かれた scanner event（sp / semicolon / comma / nl / ignored_nl /
    comment / embdoc）を Ripper.lex から CRuby の字句の順（heredoc の本文は開始の直後）で補い、while / until / rescue 修飾の
    キーワードを本文の後に出すようにした（stdlib 401 ファイルで scanner event の列が CRuby と一致）。同日、文字列の閉じ・
    %w() の要素・rescue / ensure / bodystmt を CRuby の還元の順にし、parser event の lineno をノードの終端に（yard 141 / 143、
    done.md）。残り: 一般の先読み 1 個ぶんの遅れ（`x = 1` の var_field が `=` の後、vcall が次のトークンの後、`def x()` の
    params が rparen の後、`A::C ||= 2` の const_path_field が値の後）、stmts_new が先頭で出る、補間で始まる `:"#{x}"` の
    string_content が embexpr_beg の前。stdlib 60 ファイルの (event, lineno) 一致は 83,963 / 89,686。（10/20）
- [P2][M][推定] **CRuby の LALR の先読みで決まるイベントの順**: CRuby の LALR の先読みで決まる順がまだ違う: 多重代入の `,`（CRuby は mlhs_new より前）、`"a": v` の dyna_symbol
  （CRuby は値の後まで遅らせる）、引数の args_new、stmts_new の位置。syntax_tree の formatting の残り 1（`not ()`）と
  node_test 2（コメントの位置・rescue の終わり）、parser_test 1（`foo do 1` で CRuby は誤り回復で on_do_block を先に出す）。（10/23）
- [P2][M][推定] **構文エラーの "expecting" の文言**: 構文エラーの "expecting" は主な形だけ写している: `a = )` / `1 = 2` の expecting end-of-input の有無、`def f` /
  `if x` の "expecting '\n' or ';'" 系は違う。（10/23）
- [P2][L] **Ripper の翻訳器の忠実度（syntax_tree ほか）**: **Ripper の翻訳器の忠実度**（prism 1.4 同梱の Prism::Translation::Ripper）: サブクラスのイベント・既定の _dispatch は 2026-09-28 に対応。
  残り: syntax_tree は本物の ripper の scanner イベント列（on_symbeg 等が parser イベントの前に来る）に依存し、翻訳器は出さない（19 ファイル、
  prism 1.9 の翻訳器でも同じ）。rufo は squiggly heredoc の dedent と `__END__` の sexp / lex の差（11 例）と、構文エラーの文言
  （prism の文言、CRuby は parse.y の "syntax error, unexpected end-of-input"）。（w14 09/28）
  - Ripper のサブクラスのイベント: Ripper のサブクラスのイベント（`class P < Ripper; def on_ident(t)…`）は prism の翻訳器に
    渡っていない（lib/ripper.rb の @impl は素の Prism::Translation::Ripper）。（drop-in 09/26）

## C 拡張（kompat、Track A）

- [P1][L][推定] **pin は gc_copy だけ**: pin は gc_copy だけ（`aro_gc_alloc_byte_pinned_raw`）。他の moving backend では RSTRING_PTR が NotImplementedError。
  large object の登録がソート配列への挿入（O(n)）なので、pin が数万を超えると遅くなる見込み（未計測）。（Track A 09/29〜）
- [P2][L] **Rust の C 拡張（rb-sys / magnus）が作れない**: commonmarker 2.10 の rb-sys が bindgen で `struct RString` / `RArray` / `RData`
  / `rb_io_internal_buffer` の中身を要求する（koruby の VALUE はハンドルなので構造体を出していない）。Redmine の既定の書式
  CommonMark はこれ。trial は Gemfile で `require: false` にして textile にした（CRuby 側も同じ設定で比べた）。（Redmine 10/29、trials/2026-10-29-koruby-redmine）
- [P2][M] **strscan / io-console の gem 版が kompat で作れない**: strscan 3.1.8 の gem 版が kompat で作れない（`struct re_registers`・`onig_region_*`・`rb_reg_region_copy` = Onigmo の内部）。
  Redmine では koruby 自前の strscan が使われるので止まらない。io-console 0.9.5 の gem 版も extconf が通らない（未調査）。（Redmine 10/29、trials/2026-10-29-koruby-redmine）
- [P2][M][推定] **C 拡張の TracePoint API（rb_tracepoint_new ほか）が無い**: ruby-coverage（covered gem の下回り）の Ruby_Coverage.so が kompat でビルドできない（tracer.c が rb_tracepoint_* と
  rb_add_event_hook_with_data を使う）。multipart-post の spec_helper が `require "covered/rspec"` するので、harness は両 ruby とも
  w14shims の空の代役を読む（2026-10-26）。（10/26）
  - 足すなら: kompat に足すなら、builtins/tracepoint.c の event を C の hook にも配る形になる。（10/26）
- [P2][L] **debug gem の debug.so が作れない（設計上の対象外）**: debug gem（CRuby 同梱、1.11.1）の debug.so を koruby 用（kompat）に build できない: rb_debug_inspector_*（open・
  backtrace_locations・frame_{self,binding,class,iseq}_get）と rb_make_backtrace が無く、iseq_collector.c は RBASIC と T_IMEMO で
  iseq を集める（10/28、~/ruby/var/kz/kompat_build/debug-1.11.1）。irb（w14）の test_debugger_integration 27 本と test_history の
  4 本が koruby だけ落ちるのはこれ（10/28 に run_w14.sh が CRuby の gems dir を古い ABI 名 4.1.0+4 で探していたのを直して、
  同梱の debug が見えるようになって出た）。debug gem は Ruby の側でも RubyVM::InstructionSequence を前提にする（breakpoint.rb・
  source_repository.rb、:script_compiled の tp.instruction_sequence）ので、debug.so を作っても動かない。設計上の対象外。（w19 / w20 10/27）
- [P2][M][推定] **client_side_validations（regexp_property_values）・rails_best_practices**: client_side_validations（w20）: regexp_property_values の C 拡張が koruby に無く、Ruby の代替が range_compressor gem を
  require して LoadError（harness）。rails_best_practices（w20）の route_prepare の 2 件は、構文の誤った routes.rb を Ripper に
  渡すときの部分木（Ripper の穴）。（w19 / w20 10/27）
- [P2][S] **C 拡張から見た型（Date / StringIO が T_OBJECT）**: C 拡張から見た型: CRuby で T_DATA の Date / StringIO などが、koruby では T_OBJECT（BigDecimal と Time / Encoding だけ T_DATA に合わせた）。（gem 10/26）
- [P2][M][推定] **テスト用 C 拡張 -test-/string の半分が作れない**: capacity.c cstr.c fstring.c normalize.c は CRuby の内部ヘッダ（internal.h / internal/string.h / internal/file.h）、
  rb_str_dup.c は RString の内部（RSTRING_NOEMBED・RUBY_ELTS_SHARED）を使うので Track A では組めない。test_string の
  capacity / cstr_term 系 4 件はこちら。公開 API で足りないのは NUM2LEN / rb_len_t（ellipsize・modify・new・set_len）、
  rb_str_ellipsize、rb_define_dummy_encoding、rb_str_conv_enc_opts、ruby_qsort で、使うのは test/-ext- のテストだけ
  （実際の gem で見たことはない）。（10/20）
- [P2][M][推定] **未対応 API（rb_define_variable・エンコーディング・IO）**: 未対応 API: `rb_define_variable`、エンコーディング API（`rb_enc_*`・`ruby/encoding.h` は空）、IO API（`ruby/io.h` は空）。
  ext/openssl は動く（CRuby の test/openssl 35 本が CRuby と同じ要約）。IO の rb_io_t は fd と表だけの最小版、
  エンコーディングは UTF-8 / US-ASCII / BINARY の 3 つだけを rb_encoding として渡している。（Track A 09/29〜）
- [P2][L] **gem の拡張で足りない API（2026-09-29）**: gem の拡張で足りない API（2026-09-29、gem install で拡張抜きになったもの）:
  strscan: Onigmo の構造体（`RREGEXP_PTR`・`onig_search`・`onig_region_*`）/
  stringio: `rb_io_enc_t`・`rb_io_extract_modeenc`・`FMODE_*`・`RBASIC`・`FL_USER*`・`rb_io_puts/print/printf`・`rb_rs` ほか /
  io-console: `rb_io_t` の `pathv`・`rb_io_gets/getbyte/write/close`・`rb_stdin/stderr`・`rb_default_rs`・`RB_WAITFD_IN` ほか。
  2026-09-29 の追加の試し（fast_blank・websocket-driver・ed25519・digest-crc・levenshtein-ffi はビルドされる）:
  puma: `rb_cRandom`・`rb_enc_interned_str(_cstr)` / oj: `RARRAY_CONST_PTR`・`RB_ALLOC(_N)`・`rb_apply`・`rb_ivar_foreach/count`・
  `rb_hash_bulk_insert`・`rb_time_timespec(_new)`・`rb_gc_enable/disable`・`rb_method_boundp`・`rb_obj_method_arity` ほか /
  ox: `RARRAY_PTR`・`rb_range_new/values`・`rb_struct_alloc_noinit` ほか / jaro_winkler: `st_hash` / bootsnap: `DLEXT`・
  `FilePathValue`・`rb_syserr_new_str`（10/29: DLEXT・rb_syserr_new_str・rb_syserr_fail_str を足し bootsnap 1.26 がビルドされる）/ ffi: `rb_thread_create` / zlib: `rb_econv_*`・`rb_mutex_*`・rb_io_* / strptime:
  `OBJ_INIT_COPY`・`rb_time_nano_new` / unf_ext: C++（未調査）。**RARRAY_PTR は要素へのポインタを返す**: 拡張側の VALUE は
  ハンドルなので、要素のハンドル配列を作って pin する読み取り専用の写しが要る（書き込みを反映するかは設計が要る）。（Track A 09/29〜）
- [P2][M][推定] **date の C 拡張（KNOWN_BAD を外せるか）**: date の C 拡張: MatchData の写しは 2026-11-21 に入れた（done.md）。gem install が date の拡張を入れない設定（operating_system.rb の KNOWN_BAD）を
  外せるかは未確認（Date._parse の subx が照合範囲を空白で上書きしてから捕獲を読む）。（Track A 09/29〜）
- [P3][M][推定] **代替の lib/digest*.rb・lib/openssl.rb は予備**: 代替の lib/digest*.rb・lib/openssl.rb は、拡張を組めない root（CRUBY_SRC 無し・wasm）用の予備。（Track A 09/29〜）

## スレッド・Fiber・シグナル・IO・プロセス

- [P2][S] **Fiber scheduler の hook が足りず、t/hand/fiber_scheduler_io_1123f.rb が素で hang する**（gate 前半で 120 s の TIMEOUT、KNOWN_TIMEOUT 行き）: 2026-11-27 に dev の koruby で単体を調べた。最初の「pipe」の節から CRuby と違い、`IO#wait_readable(0.01)` が scheduler の `io_wait`（timeout 付き）を呼ばない。次の `IO.select`（Fiber.schedule の中）は scheduler の `io_select` hook を呼ばず止まる（CRuby は `[:io_select, [1, nil, nil, 0.01]]` を記録して返る）。以降の節（io_close・fiber_interrupt・process_wait・address_resolve・timeout_after）は手前で止まるため未確認。Fiber scheduler は「無い時の fast path を遅くしない」対象で、hook の作り込みは優先しない（user 11/24）。
- [P2][M][推定] **CET のシャドウスタックが有効なら Fiber も ucontext**: CET のシャドウスタックが有効な環境では Fiber も ucontext に戻る（arch_prctl ARCH_SHSTK_STATUS を見る）。（11/20）
- [P2][M][推定] **RUBY_THREAD_VM_STACK_SIZE を読まない**: test_thread test_vm_machine_stack_size: RUBY_THREAD_VM_STACK_SIZE を読まないので、0 / 既定 / 10 MB で再帰の深さが同じ
  （14309〜14312）。通るかは環境変数の長さで決まる運（058c4f70 は通り、5fe6a82b は落ちた）。10/28。（10/25、power_assert）
- [P2][L] **rb_thread_call_without_gvl の後で、nio4r / httpi / savon / statsd を流し直していない**: 11/22 にコードを見ると、kcx_nogvl_call はもう別の pthread で関数を走らせ、終わりを pipe で知らせ、VM の側はその pipe を blop で待つ（ほかの green thread は走る。ubf は RUBY_UBF_IO なら SIGVTALRM）。下は、その前（10/25）に書いた症状。nio4r の selector_spec・httpi・savon・statsd-instrument を流し直して、消えたかを確かめる。以前の記述: C 拡張の blocking 呼び出し（nio4r の libev が epoll_wait を
  without_gvl で呼ぶ）の間、ほかの green thread が止まる。
  さらにスケジューラの timer signal で EINTR になり、早く戻る。nio4r の selector_spec 2 本（別 thread で `select` → `wakeup`）が、
  `[]` ではなく nil を返す。puma の reactor も同じ経路にいる。（10/25）
  - 設計: 設計は docs/io_design.md の「CFUNC (Phase 2)」にある。worker native thread で fn を走らせ、完了を pump の eventfd に post する。
    RUBY_UBF_IO は専用 signal の pthread_kill。fn の中の rb_thread_call_with_gvl は VM の thread に戻して走らせる仕組みが別に要る。
    thread が 1 本のときは今のまま直に呼べば費用はかからない。（10/25）
  - httpi・savon・statsd-instrument: C 拡張の rb_thread_call_without_gvl が他の thread を止める（httpi・savon のハング、既知）。statsd-instrument の UDS sink は
    送信のたびに thread が切り替わらず送信バッファが埋まって止まる（sendmsg の後に Thread.pass を入れると CRuby と同じ回数になる）。（w19 / w20 10/27）
- [P2][M][推定] **statsd-instrument の uds_sink_test が koruby だけ止まる（スレッドの切り替えの時機）**: statsd-instrument（w19）の uds_sink_test が koruby だけ止まる（未解決、2026-10-28）: BatchedUdsSinkTest#test_flush は
  容量 50 の SizedQueue に 100 個入れ、あふれた分を呼び手が同期で sendmsg する。CRuby では最初の同期 sendmsg の途中で
  待っていた dispatcher スレッドが動いて buffer を 1 つの packet にまとめて送る。koruby は切り替えず、SO_SNDBUF 8192
  （実 16384）が 22 個の datagram で埋まって両方のスレッドが止まる。sendmsg の後に Thread.pass を入れると test は
  通るが、UNIXSocket.pair / Socket.new + connect の単純な再現（Queue#push の直後の send・sendmsg・write）では CRuby も
  切り替えないので、その手は CRuby と違う順序を作る（入れなかった。~/ruby/var/kz/pending/rejected_g1028h_sock_send_pass.py）。
  socket を push の後に作ると CRuby は socket の生成・connect か直後の sendmsg の途中で切り替わり、どちらになるかは回ごとに
  違う（3 回中 2 回が生成の途中）。GVL を手放す syscall で、起こされたスレッドが GVL を待ち始めていれば渡る、という時機の
  問題に見えるが確かめていない（trials/2026-09-19-gem-dropin/tmp/dbg/sy4.rb・sy5.rb）。（w19 / w20 10/27）
- [P2][S] **finalizer を走らせる点が GC.start・配送点・終了時だけ**: finalizer は 10/27 から GC の後に走る。走らせる点は GC.start・スレッドの配送点・終了時だけで、割り当てで起きた GC の後に
  配送点の無いループを回っている間は走らない（CRuby は postponed job で次の割り込み検査の点）。IO の finalizer（GC で回収された
  IO が fd を閉じる）は 11/22 に確かめると入っていた（test_io の test_autoclose_true_closed_by_finalizer の形で EBADF、trials/2026-11-21-koruby-todo-small の ioft.rb）。（w19 / w20 10/27）
- [P2][M][推定] **subprocess の test_0020（二重所有の fd を GC が閉じる時機）**: subprocess（w20）の test_0020 が koruby だけ "someone closed our self-pipe!"（test_0026 の子の漏れはその巻き添え）。
  test_0006 が Tempfile の fd を `:stdout => tmp.fileno` で渡し、lib が `IO.new(fd)` を作るので同じ fd 4 を 2 つの IO が持つ。
  strace（tmp/dbg/kstrace.sh、10/28）: test_0020 の途中の GC で IO.new の方が close(4)、直後の IO.pipe が [3, 4] を取り、
  あとで走る Tempfile の finalizer（Ruby の proc）が close(4) で self-pipe の書き口を閉じる。テストの側の二重所有で、
  当たるかは GC と finalizer の時機による。CRuby は毎 test 後に GC.start を挟んでも当たらない（GC.start が finalizer まで
  走らせるからか、未確認）。test_0006 と test_0020 の 2 本だけで 3 回とも再現する。（w19 / w20 10/27）
- [P2][M][推定] **reopen(path, autoclose: false) が残す元の fd が test_io の fd 漏れの検査に出る**: test_io の test_reopen_opt で、`reopen(path, autoclose: false)` が残す元の fd をtool/test の fd 漏れの検査が koruby だけ警告する（失敗にはならないが、後続の試験の ObjectSpace 走査を誘発する）。（10/20、11/23 に signalfd の分と分けた）
- [P2][M][推定] **Thread.handle_interrupt の :on_blocking と IO の書き出しの配送点**: Thread.handle_interrupt の :on_blocking と、IO への書き出しを配送点にすること（test_thread 2 件）。（10/20）
- [P2][M] **test_io の残り（10/18）**: test_io の残り（10/18、268 件中 3F/5E。うち 2E は CRuby も落ちる -test-/file 拡張）: IO の finalizer が無い（GC で回収された
  IO が fd を閉じない、test_autoclose_true_closed_by_finalizer）。`$stdout` が 1 引数の #write しか持たないときの
  "write is outdated" 警告（puts は writev 相当で 2 引数を渡す）。popen "r+" は socketpair 1 本なので、dup した側の
  close_write が元の側の書き込みも止める（CRuby はパイプ 2 本、test_dup）。select の rss（test_select_memory_leak）と
  test_cross_thread_close_stdio の打ち切りは未調査。test_set_stdout は EUC-JP のソースを eval したときの定数名の符号化。（test/ruby 10/17〜）
- [P2][M][推定] **test_process の残り**: test_process の残り（10/18 夜、164 件中 12F/3E）: GC.stat / ObjectSpace の内部（warmup 系 5 件・rlimit_nofile の
  Test::Sanitizers）、Process._fork のフック（popen・raise は after_fork）、duplex な popen IO をリダイレクトに渡したときの
  ArgumentError（socketpair 1 本では見分けられない）、setgroups（CRuby 4.1 のこの build には無い）、initgroups の検査は 11/25 に直した（done.md）、wait_and_sigchild の self-pipe、
  popen_fork_ensure（fork した子の ensure の出力）、argv0_keep_alive。（test/ruby 10/17〜）
- [P2][S] **ARGF.dup のストリーム共有**: 11/22 に確かめると、`$.` と ARGF.lineno の連動（`$. =`・ARGF.lineno =・別の IO の gets）、$FILENAME、-i の puts / print / ARGF.puts は CRuby と同じ。残り: ARGF.dup の共有（CRuby は dup が次のファイルへ進むと元の ARGF の今のファイルを閉じ、元の gets / rewind が IOError "closed stream"。koruby は元がそのまま読む）。標準入力のスクリプトの shebang 行の -i（test_inplace_bug_17117）も 11/22 には CRuby と同じ。（test/ruby 10/17〜）
- [P2][M] **IO の m17n・読み出し変換の残り（test_io_m17n）**: test_io_m17n の残り（31F）: "rt" で読んだ途中の binmode（変換済みの先読みを生のバイトに戻せない）、読みの変換での
  InvalidByteSequenceError（getc / gets / read の invalid 系）、ISO-2022-JP など状態を持つ変換の行区切り、ungetc の
  変換後の位置、BOM の検査（Unsupported encoding / BOM のエラー）。（test/ruby 10/17〜）
  - IO の m17n（test_io_m17n）: IO の m17n（test_io_m17n 8 件、xml: の書き出しは 10/21 に直した）: binmode の CRLF（読み先の変換は rbuf を埋めるときに
    済ませるので、途中の #binmode で生のバイトに戻せない）、段落モードの幅広文字、`rt:utf-16be:iso-2022-jp` だけ \r\n が 2 つの改行に
    なる（euc-jp / utf-8 の内部なら正しい。状態つきの先の変換の区切りと nl_skip の関係、未調査）。（10/20）
  - `rt:utf-16be:iso-2022-jp` の read で `\r\n` が `\n\n`: `open(f, "rt:utf-16be:iso-2022-jp")` の read で `\r\n` が `\n\n`（CRuby の test_io_m17n の test_read_mode）: 内部が
    ISO-2022-JP（や UTF-16/32）のときは C の読み取り変換器（rconv）を使わず読むたびに変換する経路で、universal newline を
    変換前の生の UTF-16 のバイト列に掛けている（`\0\r\0\n` の `\r` を単独と見る）。直すならコード単位で（チャンクの切れ目の
    半端なバイトに注意）。（test/ruby 10/17〜）
  - test_io_m17n の 9 件: test_io_m17n の残り 9 件: "rt" で読んだ後の binmode（universal newline をかたまりで変換済みなので \r が残っていない）、
    書き込み側（xml: :attr、w の変換、ASCII 非互換の内部エンコーディングでの binmode 書き込み、UTF-32 の puts）、test_cbuf、
    test_error_nonascii（例外メッセージのエンコーディング）。（test/ruby 10/17〜）
  - IO の読み込みの変換（readconv）の残り（10/18）: 2026-10-18 に test/ruby を回して残したもの（tr7 以降）:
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
    Enumerator::Product の空の要素の size、Chain の each に lambda。（test/ruby 10/17〜）
- [P2][S] **test_fiber の残り（-test-/fatal）**: 11/22 に test/ruby/test_fiber.rb を koruby で流すと 36 件中 1F: test_fatal_in_fiber（-test-/fatal の試験用拡張が無い）。Fiber の中の fork（test_fork_from_fiber）・`Fiber.new(&Module.method(:nesting))` は CRuby と同じ。プールの上限は 11/22 に入れた（done.md）。（test/ruby 10/17〜）
- [P2][M][推定] **autoload 中の定数をノードのキャッシュ経由で見る他スレッド**: const_get / const_source_location は読み込み中のスレッド以外には未定義に見せて require で待たせるようにした
  （vm->ald）。`Foo::Bar` のような定数ノードは探索結果をキャッシュするので、読み込み中のスレッドが先に
  キャッシュを埋めると他スレッドが中身の無いモジュールを掴みうる（rubyspec は const_get だけで確かめる）。（10/16）
- [P2][M][推定] **Fiber#transfer でルート Fiber へ戻る経路が swapcontext の失敗に頼っている**: **Fiber#transfer でルート Fiber へ戻る経路が swapcontext の失敗に頼っている**: ルートの
  KorbFiberRep は uctx が NULL で、`swapcontext(&here, NULL)` は sigprocmask の段で EFAULT になり
  切り替えずに -1 で戻る — その「戻った」ことで transfer が成立している。入れ子の transfer
  （`Fiber.new { f = Fiber.current; Fiber.new { f.transfer(:x) }.transfer }.resume`）は SEGV / stack
  smashing（core/fiber/current_spec の 1 失敗と同じ）。ルートにも本物の ucontext を持たせるべき。（drop-in 09/26）
- [P2][S] **CPU を回している最中の外からのシグナルは OS の既定のまま**: **CPU を回している最中の外からのシグナルは OS の既定のまま**（kill）: 未 trap の INT/TERM などを
  例外にするのは pump で眠っている間だけ（ea797363 の次）。CRuby は割り込みフラグをバックエッジ・
  呼び出しで見るので、CPU ループでも Interrupt になり ensure / at_exit が走る。koruby で同じことを
  するには、シグナルハンドラから VM に届く書き込み先（プロセス大域）か、ループ側の検査が要る。（drop-in 09/26）
- [P2][L] **Ractor は green thread の上の最小実装（分離が無い）**: Ractor は green thread の上の最小実装（prelude/ractor.rb）: 分離が無い（Ractor 間で任意のオブジェクトが見える、
  Ractor.new のブロックが外側のローカルを参照しても IsolationError にならない）、`shareable_proc(self:)` は self を
  差し替えられない（Proc の self のまま freeze）、move: は無視、Ractor 内の例外報告の場所表示が prelude の行になる。
  ライブラリの「Ractor の中でも動く」テスト（ostruct / delegate / matrix / prime / time / csv / rack）はこれで通る。（drop-in 09/26）
  - Ractor が無い（`defined?(Ractor)`）: Ractor が無い（`defined?(Ractor)` で分岐する gem は別経路を通る。concurrent-ruby map_spec の 1 例）。（drop-in 09/26）
- [P3][M][推定] **blop engine の既定と、io_uring の READ / WRITE**: epoll / io_uring の engine は 2026-11-22 に入った（`make BLOP=epoll|uring`、既定は poll）。待つ fd が少ないと poll が速く、多いと epoll / uring が桁違いに速い（trials/2026-11-22-koruby-blop-engines）。残り: 既定をどれにするか（fd の数で切り替える案も）、実行時の probe（uring → epoll → poll）、io_uring の WRITE（READ は 11/22 に入れたが sp4 で速くならなかった。trials の README の r3）。（11/22）

## GC・メモリ

- [P1][M][推定] **Module の漏れの探し方（メモ）**: 探し方: trials/2026-11-19-koruby-node-arena/src/leak/class_features*.rb（形ごとに 300 回作って捨て、GC 後の Module の数の増分を見る）。（11/20）
- [P1][M][推定] **特異クラスが増え続け、ObjectSpace.each_object(Module) が遅くなる**: gem の回帰検査で simplecov の spec 5 本が 200 秒の時間切れ（10/28 は 1 本 40〜90 秒）。spec/simple_cov/configuration_spec.rb 単独で
  ik2n（92916e48）27 秒、ik2p（317431a1）194 秒、master 1db0bc4b 196 秒。間の 4 commit はクラスの特異クラスを klass 語に置く 2 つと
  ピン領域の 2 つ（KORUBY_QUAR を変えても同じ）。時間の 87% は korb_obj_kind_of_p の superclass を辿るループ（__heap_objects__(Module)
  が 6,409 回、Module#descendants ほかの each_object）。spec の途中で数えると、モジュールが 62,639 個（ik2n は 4,375）、
  `#<Class:#<Class:…` の特異クラスの特異クラスが 80 段まで積み上がっている。小さな例でも each_object(Module) が返す特異クラスは
  CRuby 66・ik2n 93・master 634。korb_dispatch_class は作らない（いちばん近い作られたものを返す）ので、どこで作られるかは未確認。
  trials/2026-11-05-koruby-call-paths（logs/simplecov.data、wt-gcb-fp の --plain）。（11/05）
- [P1][M][推定] **immix_gen が remset hard-cap で abort**: immix_gen が古い→若いへの書き込み 80 万〜100 万（ovf.rb / groupby.rb）で 5/5 abort: `remset hard-cap (131072) hit between alloc safepoints`。
  groupby は毎回確保しているので「確保しないループだけ」という前提が外れている。（10/30、trials/2026-10-30-gc-backend-perf）
- [P1][M][推定] **mark_gen_inc の lobsters が 3 巡中 1 巡で HTTP 500**: mark_gen_inc の lobsters が 3 巡中 1 巡で HTTP 500（`TypeError (can't convert nil into String)` in `JSON::Ext::Generator::State.generate`）。他 backend は 0/3。未調査。（10/30、trials/2026-10-30-gc-backend-perf）
- [P1][M][推定] **attr_* の入口ノードがクラスが回収されても残る**: メモリ: attr_reader / attr_writer / attr_accessor（Struct・Data のアクセサも）は 1 メソッドごとに入口ノードを合成して code_repo に
  登録するので、クラスが回収されてもノードが残る（`300_000.times { Class.new { attr_accessor :x } }` で 185MB、CRuby 20MB）。
  (ivar, 読み書き) で共有するとインラインキャッシュが多相になる。クラスの回収時にノードを code_repo から外す方が筋。
  test_module の test_complemented_method_entry_memory_leak（refine + using を繰り返す、1.5GB）も未調査。（test/ruby 10/17〜）
- [P3][L][推定] **世代別 backend が ovf / groupby で copy の 1.8〜3.1 倍**: 世代別 backend は ovf / groupby で copy の 1.8〜3.1 倍（copy_gen の GC 1.1 s 対 copy 0.13 s）。remset の溢れ → tenured 全走査と見ているが回数は未計測。（10/30、trials/2026-10-30-gc-backend-perf）
- [P3][M][推定] **GC 統計の major の数え方が backend で不揃い**: GC 統計の major の数え方が backend で不揃い: 非世代別でも copy / mark_freelist / mark_compact は毎回 major_count++、mark / immix は数えない（minor=0 major=0）。（10/30、trials/2026-10-30-gc-backend-perf）
- [P3][M][推定] **Rails 起動後のメモリが CRuby の 2.6 倍**: **Rails 起動後のメモリが CRuby の 2.6 倍**（2026-09-29、railsbench の config/environment 直後: koruby 262 MiB vs CRuby 99 MiB。
  user 判断で後回し）。smaps: malloc の [heap] 198 MiB（CRuby 59）、GC 領域 47 MiB（22）。massif（ASTRO_GC_STRESS=1e9 で
  領域を小さくして取得）: 生きている malloc 185 MB のうち node_allocate（AST）が 6 割以上、うち node_lit 34 MB・
  node_ary_push 34 MB（巨大な定数配列を要素ごとに lit + push で持つ。mail の Ragel 表と推定、未確認）、korb_class_method_slot
  9 MB、prism の arena 4 MB。案: (1) 全要素が定数の配列リテラルは parse 時に作った凍結配列 1 つのノードに（〜70 MB）、
  (2) NodeHead 64 バイトを削る（line・hash_opt は未使用、dispatcher_name / pool / nholes は特殊化ノードだけ要るか要確認。
  ASTroGen / runtime 共通なので全サンプルに影響）、(3) 呼ばれないメソッドの AST を作らない。（Track A 09/29〜）

## 性能
- [P1][L] **optcarrot の AOT の L1d miss が YJIT の約 3 倍（user 11/23）**: 11/23 に sp4 で裏を取った（1 フレーム koruby 121K〜163K / YJIT 51K〜101K、3 回）。IBS で、ユーザー空間の L1d で外れたロードの 68% が optcarrot 本体の AST ノードの塊（1.6 MB）の中（焼いた SD がノードのオペランド・inline cache を読む）。trials/2026-11-23-koruby-optcarrot-l1d。次はどのフィールドか → 改善案。以下は元の記述: saruby の調査の表（1 フレームあたり、500 フレーム − 200 フレームの差 ÷ 300、bake 済みのコード、ユーザー空間）で koruby AOT は cycles 15641K・instructions 79152K・L1d miss 126K、YJIT は 17631K・74158K・40K（L1i miss は koruby 4K・YJIT 5K）。cycles は koruby が少ないが L1d miss は 3 倍。裏を取る（sp4 で同じ測り方で取り直す、反復とばらつき）→ perf の L1d miss の番地を関数・行に引いて、どのデータ（フレームの slots・IC・オブジェクトのヘッダ・ROM 配列など）か見る → 改善を検討。（user 11/23「ひと段落したら裏を取ってから改善検討」）

> 計算量のサーベイ（11/17）: 280 の操作を N と 4N で CRuby（master）と比べた（trials/2026-11-17-koruby-complexity-survey、`src/cases.rb`・`logs/survey1.tsv`、
> 時間切れの 16 本は N/20 で `logs/survey2-scale20.tsv`、原因の見当は `logs/probe1-*.txt`）。「伸び」は t(4N)/t(N)（線形 ~4、二乗 ~16）。
> 直し方は CRuby に合わせなくてよい（user 11/17「もっと目が覚めるいい方法があればそっちでもいい」）。案は未計測。
- [P3][L][推定] **Hash#delete / Set#delete を末尾・真ん中から**: Hash#delete を末尾から（2 万件で 0.77 s、先頭からは 0.0006 s）と真ん中から（既知、下の節）。Set#delete も同じ（124 倍）。
  削除は詰め直しなので、墓標（pair を回すループが飛ばす印）か、索引の整数を直さずに済む並びにする。
  11/17 調べ: 対の並びに直に触る所が約 370 か所（korb_hash_pairs と h->len）あり、穴を空けると全部に飛ばす確かめが要る
  （速い道に分岐を足すことになる）。末尾を消すと前の対を全部 1 つ後ろへずらし（idx 個）、索引も全部見直す（容量ぶん）。
  案: 末尾の削除だけ（len-1）は対を動かさず、索引の 1 項目を「鍵が UNDEF の位置」を指す墓標にして消す（数を持って作り直しを決める）。（計算量のサーベイ 11/17）11/22: 4 万件を末尾から消すと koruby 6.3 s、CRuby 0.0076 s（2 万件で 1.16 s）。末尾の墓標は、空いた場所を次の挿入が使うと本物の対を指してしまう（前の側は off で二度と使わないので安全）。専用の印は探索の速い道に分岐が要る。
  - Hash の真ん中の #delete が O(n): （10/21 に対処）Hash#shift は O(1)（先頭の off）。残り: 真ん中の #delete は O(n) のまま（前の部分をずらして索引の整数を
    直す。4 万で 89 µs/回、CRuby 0.24 µs）。pair の墓標にすると pair を回す全ループ（321 か所）に触る。key hints を持つ Hash
    （Ruby 定義の #hash の鍵）は shift も従来の詰め直しで O(n)。off の足し算の費用（手元の microbench で命令 +0.72%）は sp4 の ruby-bench 5 本の実時間では見えない（10/22、旧版どうしの差 ~1% の中。
    trials/2026-10-21-hash-shift-off）。同じ木での cycles 比較は未。
    （ObjectSpace の finalizer の表はこの 2 つを避けて identity Hash + まとめて取り出すようにした。test_objectspace の test_finalizer）（10/21）
- [P3][L][推定] **String#[i] などの添字が O(i)（coderange が無い）**: String#[i]（ASCII の文字列でも伸び 15、2.5 万で 20 倍）。`ascii_only?` を先に呼んでも変わらないので、ASCII の印ではなく
  添字までのたどり方（未確認）。String#[]= を添字で回す（16、65 倍）、String#index(pat, pos) を pos を進めて回す（16、101 倍）も
  同じ根と見ている。koruby の文字列は 7bit かどうかを覚えていない（`korb_str_ascii_only_p` は毎回全バイトを見る、11/17 確認）。
  案: CRuby の coderange と同じ 4 状態（未知 / 7bit / VALID / BROKEN）をヘッダの flag に持ち、書き換えで未知に戻す。7bit なら添字は O(1)。
  UTF-8 は CRuby と同じく先頭からたどる（CRuby も伸び 15.5）が、CRuby の UTF-8 専用の道（string.c の `str_utf8_nth` / `enc_strlen`:
  VALID かつ UTF-8 のとき、続きのバイトでない数を 1 語ずつ popcount で数える `count_utf8_lead_bytes_with_word`）を真似る。
  koruby にはこの道が無い（11/17 確認）。VALID の印が前提なので coderange が先。
  文字列ごとに文字→バイトの索引を持つ案は、メモリと書き換えのたびの無効化が重いので採らない（user 11/17「さすがに too much」）。
  11/17 調べ: korb_utf8_step_fwd は既に ASCII の続きを 8 バイトずつ飛ばす（korb_ascii_span / prefix）ので、残りは O(i) そのもの。
  O(1) には coderange が要る。文字列のバイトに触る所が 813 か所、ヘッダの flag は encoding の bit でほぼ埋まっている
  （capa_enc の上位 bit を使うなら capa の上限が下がる）。書き換えの経路を洗い出してから入れる。（計算量のサーベイ 11/17）
- [P3][L][推定] **instance_variable_set で ivar を 1 つずつ増やすと遅い**: instance_variable_set で ivar を 1 つずつ増やす（伸び 13、CRuby 4.7）。読み出しは数に依らない（4000 個で最初も最後も同じ）ので、
  追加のたびに表を作り直していると見ている（未確認）。
  11/17 調べ: 違った。新しい ivar の「まだ無い」の確かめ（korb_shape_index_cached が外れたとき）が shape の鎖を根までたどる
  （korb_shape_index、O(ivar 数)）。値の配列は倍々で伸ばしている。CRuby のように先祖の索引（永続の木）を持つなら直る。
  1 つの object に何千も足すときだけなので後回し（4N で CRuby の 8 倍）。（計算量のサーベイ 11/17）
- [P3][L][推定] **String =~ が照合のたびに全体を検査する**: String =~（短い照合を長い文字列に、28 倍）: 照合のたびに全体を検査（下の「korb_re_run の UTF-8 検査」の節。coderange の
  キャッシュが無い）。（計算量のサーベイ 11/17）
- [P3][L][推定] **実装の定数が大きいもの（min(k)・count・uniq { }・casecmp? ほか）**: Array#min(k)（41 倍）、String#count（42 倍）、Array#uniq { }（39 倍）、String#casecmp?（22 倍）、inject(:+)（16 倍）、
  UTF-8 の String#length（15 倍）、UTF-8 の String#index（13 倍）。算法は同じで実装の定数（Ruby で書いた本体・1 文字ずつ）。（計算量のサーベイ 11/17）
- [P3][L][推定] **Hash の O(n²) の残り（Class のキー・型の混ざったキー・uniq）**: （10/21 に対処）#hash / #eql? が Kernel のままのオブジェクトのキー: 16 件以上の Hash では #hash を hint にして kindex で引く。
  残り: Class のキー（Hash#[] の速い経路が CTX なしの線形探索に直行する。条件を足すと全キーの経路が伸びる）、
  キーの型が混ざった Hash（String と並ぶと kindex が作れない）、Array#uniq（自前の重複除去。2 万で 0.39 s、CRuby 0.003 s）。（10/21）
- [P3][L] **`$_` をフレーム局所にした費用（要計測）**: `$_` を `$~` と同じ退避（korb_bref_push / pop）に載せた。`$_` を使わないメソッドでは bref_base のビットを 1 回見るだけのはず
  だが、未計測。手元の下見（正規表現を使うメソッドを 300 万回呼ぶ、命令数）は wt-rspec と wt-cqgap という別の木どうしで
  比べてしまい、+0.5% と出たものの astrogre / koruby_regex のビルド差が混ざっている（profile の関数の並びが違った）。
  同じ木の前後で、sp4 の ruby-bench（正規表現の多いもの）で確かめる。（10/21）
- [P3][L][推定] **`def m(&b) = b.call` が呼ぶたびに Proc を作る**: `def m(&b) = b.call`（`b[]` / `b.yield` / `b === x` も）が呼ぶたびに Proc を作る。CRuby は &b が受け手にしか
  使われないとき getblockparamproxy で Proc を作らない（test_optimization の test_block_param_proxy_should_not_create_objects:
  1000 回で 4000 個）。parse 時に &b の使われ方を見て yield 相当にする。性能の話なので sp4 で測ってから（10/21）。（10/20）
- [P3][L] **IO の読み出し変換の gets が CRuby の約 2 倍の時間**: IO の読み出し変換（builtins/io.c korb_io_fill_conv_p、2026-10-19）は CRuby と同じく 1 文字ずつ変換するので、変換しながらの gets が
  CRuby の約 2 倍の時間（手元の下見: 4 MB の EUC-JP→UTF-8 で 0.23 s 対 0.11 s、read 一括は 0.073 s 対 0.017 s。sp4 では未計測）。
  内部エンコーディングが UTF-16/32 か ISO-2022-JP、または invalid: / undef: 指定のときは従来の「読んでから String#encode」の経路のまま
  （区切りの検索が ASCII 前提のため）。test_io_m17n の残り 21 件（BOM、xml:、newline と binmode の組み合わせ、書き込み側ほか）。（test/ruby 10/17〜）
- [P3][L][推定] **ruby-bench run 92 で AOT のマイクロ系 9 本が 9/30 より遅い**: 性能: ruby-bench run 92 で AOT のマイクロ系 9 本が 9/30 より遅い（fib 28 → 71 ms、structaref 24 → 57、attr_accessor 26 → 59 ほか）。
  attr_accessor・structaref は 18d5470a（CC_SHARE を既定で切った）で、直接呼び出しの束縛が 1 キャッシュ 1 か所だったのが原因。
  2026-10-17 に 4 か所まで束縛するよう直し、sp4 で 61 → 26 ms・59 → 26 ms（nbody −9%、optcarrot −2%）。fib・send_rubyfunc_inline・
  object-new・30k_variables・sudoku・throw は別の原因。fib は速い（11.7 G 命令）・遅い（24.2 G）の二つの状態が中身と無関係な
  ことで入れ替わる（同じ commit でも相対パスで渡すと遅い、別ディレクトリに置くと速い）。遅い側は korb_call_cached・
  korb_dispatch_class・korb_klass_override_get が上位。速い側の経路は未特定: trials/2026-10-18-micro-aot-regress。
  同じ run で fluentd（yajl の拡張が見つからない）・lobsters（exit 139）・shipit の AOT 焼き（4800 s 打ち切り）が取れず、原因未確認。
  2026-11-05 の run 94（1db0bc4b、sp4）では 3 本とも取れた（lobsters interp 650 / AOT 553 ms、shipit AOT 786 ms・焼き 1,356 s）。直した commit は未特定。（test/ruby 10/17〜）
- [P3][L][推定] **正規表現のメモ化（CRuby 3.2 の ReDoS 対策）が無い**: `'test1-test2-test3-test4-test_5'.match?(/^([0-9a-zA-Z\-\/]*){1,256}$/)` が astrogre では指数時間で止まる（CRuby は
  Regexp のマッチキャッシュで線形）。CRuby の test/ruby/test_regexp.rb の test_cache_opcodes_* がこれで止まる。
  astrogre に (位置, 分岐点) のメモを入れる大きめの作業。（10/17）
- [P3][L][推定] **Kernel#caller / 例外の backtrace が作るたびに全フレームのラベルを組む**: Kernel#caller / 例外のバックトレースは作るたびに全フレームのラベルを組む（CRuby は遅延）。（drop-in 09/26）
- [P3][L] **Marshal.dump のオブジェクトは Ruby の遅い経路**: **Marshal.dump のオブジェクトは Ruby の遅い経路**: C の fast path（__marshal_fast_dump）は nil/true/false/Integer/Float/
  String/Symbol/Array/Hash だけで、ivar を持つ普通のオブジェクトが 1 つでも入ると全体が prelude の _dump に落ちる。
  2 万オブジェクト（ivar 2 つ）×5 回で koruby 1.8 s / CRuby 0.09 s（20 倍）。deep copy（Marshal.load(Marshal.dump(x))）や
  parallel のワーカー間通信で効く。**2026-09-28 一部済**: Ruby の dumper が普通の 'o' として書いたクラス（KorbClass.marshal_plain）
  のインスタンスは C が書く（marshal_dump / _dump / 特異クラス / extend があれば Ruby へ）。同じ計測で 1.8 → 0.43 s
  （初回の 1 回は Ruby 経路でクラスに印を付ける）。load 側も 'o' を C で（3.0 → 0.022 s）。残り: Struct / Set / 例外 /
  ivar 付き String などの入ったグラフは全体が Ruby 経路。（w14 09/28）
- [P3][L] **rb_block_call の catch の固定費（未計測）**: `rb_block_call` はいつも catch で包む（rb_iter_break のため）。その固定費（proc 1 個 + catch）を測る。（Track A 09/29〜）
- [P3][L][推定] **ruby-bench ruby-json が CRuby の 12 倍**: **ruby-bench ruby-json が CRuby の 12 倍（ローカル 1584 ms、修正前 sp4 10791 ms 対 CRuby 133 ms）**（2026-09-30）: 81 倍の
  主因は 2 つで、どちらも直した: (1) 正規表現リテラルが評価のたびに新しい Regexp を作っていた（CRuby は 1 リテラル 1 オブジェクト）
  ので strscan の identity キャッシュが毎回外れ、`\G` 付きの正規表現をコンパイルし直していた（skip 1 回 14 µs → 1.3 µs）、
  (2) String パターンの正規表現をスキャナごとに作っていた（ruby-json は parse ごとに新しいスキャナ）。残りは純 Ruby の
  StringScanner を解釈するコスト（skip 1 回 ~0.9 µs 対 CRuby 0.1 µs、perf は send/dispatch が上位）。詰めるなら
  **StringScanner の scan / skip / match? / check / getch / [] を C で書く**（状態を ivar でなく C 構造体に持つ）。（Track A 09/29〜）
- [P3][L][推定] **ruby-bench shipit が CRuby の 6.4 倍**: **ruby-bench shipit が CRuby の 6.4 倍（sp4 6579 ms 対 1036 ms）**（2026-09-30、ローカル 3303 → 2608 ms まで）: 直したもの:
  (1) `#clone` が特異クラスをコピーするたびに `method_serial++`（全メソッドキャッシュが外れる、~700 回/s）→ その場で作った特異クラスなら
  上げない。定数表全体の走査も、定数を持ったことのあるクラスだけに。(2) `A::B` の private 判定が private 定数の表を線形走査（6.6%）→
  名前のブルームを前段に。(3) 読み込み済みの feature の `require` が `|$LOAD_PATH| x |$LOADED_FEATURES|` の比較 → 末尾一致で候補を先に絞る。
  残り: 新しい特異クラスごとのメソッド探索 miss（korb_mro_seg_find 3.5%、CRuby も同じ miss はするが探索が軽い）、カーネル時間 3.8%（未調査）。
  GC 後に mcache を付け替えて残す案は activerecord / railsbench で差が無く却下（ideas/rejected/mcache-survive-gc.md）。（Track A 09/29〜）
- [P3][L][推定] **30k_ifelse: 定常でも AOT が interp の 2 倍（iTLB）**: ~~**ruby-bench 30k_ifelse の AOT が遅い: 6941 ms（インタプリタ 226 ms の 30 倍）**~~（2026-10-01 主因は済、sp4 の取り直しは未）: 本体を
  初めて呼んだときの実体化（korb_first_dispatch）が毎回 method_serial を上げて全キャッシュを捨て、そのたびにグローバル表を線形に引き直していた
  （本体の数 × 呼び出し地点の数）。上げずに、古い入口から入り直したら転送する形に。3 段 × 1000 形の最初の反復 270〜330 → 70 ms。
  **残り**: 定常でも AOT（22 ms）が interp（11 ms）の 2 倍。命令数は AOT が少ない（11.3 億 vs 12.2 億）が、iTLB ミス 31 倍・L1 命令ミス 9 倍
  （3000 本体の SD が memfd に散らばる）。huge page / 呼び出し順の配置などランタイム側の話。trials/2026-10-01-koruby-30k-ifelse-aot。
  元の記録:（2026-09-30、sp4、master 754eaa48、
  trials/2026-09-29-rubybench/logs/53-sp4-latest）: 反復ごとに 35.8 → 20.2 → 13.6 → 11.4 → … → 8.9 s と縮む。原因は未調査。
  30k_methods の AOT は 141 ms（インタプリタ 118 ms）で、同じ現象は出ていない。（Track A 09/29〜）
- [P3][L][推定] **ruby-bench activerecord: AOT が効かない**: **ruby-bench activerecord: AOT が効かない（sp4: interp 244 ms、AOT 225 ms、CRuby 168、YJIT 61）**（2026-09-30、perf、ローカル interp）:
  send・呼び出しの経路 37%（korb_invoke_method・korb_send_impl_vis・korb_dispatch_method ほか）、ノードの解釈 13%、GC・確保 8%、
  Hash 4%、SQLite + C 拡張層 4〜5%。AOT が消せるのは主に解釈の部分なので効かない。GC は 12 回/s（GC 自体 3.6%）で、そのたびに
  method_serial++ で全インラインキャッシュが外れる（gdb の watch で上げているのは GC だけ）。次: 汎用経路に落ちる呼び出しの種類
  （kwargs / ブロック / super / respond_to? / method_missing）を数えてから直す。（Track A 09/29〜）
- [P3][L][推定] **optcarrot の AOT が sp4 で 737 → 776 ms**: **optcarrot の AOT が sp4 で 737 → 776 ms**（run 54 の 754eaa48 → run 56 の ef7cd0a6、各 1 回）: ローカル A/B では AOT インライン send で
  −5%（ef7cd0a6 の前後）。間の変更か単発の揺れか未確認。sp4 で 754eaa48 と現 HEAD を同じ回に交互に測って切り分ける。（Track A 09/29〜）
- [P3][L][推定] **chunky-png の interp が 318 → 397 ms**: **chunky-png の interp が 318 → 397 ms に戻った**（sp4 run 55 → 56）: getbyte / setbyte の専用ノードを AOT だけのインライン send に
  置き換えたため（ノードの種類を増やさない方針、2026-10-01 user）。interp も速くしたいなら node_send の汎用の早道で拾う必要がある。（Track A 09/29〜）
- [P3][L][推定] **main からの呼び出しの残り**: **main からの呼び出しの残り**（2026-09-30）: 同じ呼び出しを main と普通のオブジェクトから比べた命令数（1 反復、起動込み）で、
  `send(:f0)` が main 1825 / obj 853（korb_call_send の速い道が klass != nil だけ）、ブロック付き `fb { 1 }` が 1096 / 985
  （main + ブロックは korb_responds_to を毎回）。ruby-bench では熱くないので後回し。undef 後の NoMethodError の文言が
  「for an instance of Object」（CRuby は「for main」、前から）。（Track A 09/29〜）
- [P3][L] **C 拡張の呼び出しの固定費（未計測）**: 呼び出しの固定費（トランポリン + ハンドル表 + setjmp）は未計測。sp4 で測る。（Track A 09/29〜）
- [P3][L][推定] **AOT の attr_get が 102 → 105 命令**: **AOT の attr_get（`o.v` を attr_reader で）が e10646b9 → e64a6135 で 1 回 102 → 105 命令**（2026-10-03、trials/2026-10-02-koruby-unit-cost
  の「attr_get の退行の切り分け」）。増分は SD 側。L 経路で記号が引けなかったので、P 経路（ASTRO_CS_LOADER_ONLY=0 で all.so を焼く）で
  どの SD かを特定する。（Track A 09/29〜）
- [P3][M][推定] **`Integer.sqrt` の小さな Fixnum も GMP と malloc を通る**: (2026-11-03) **`Integer.sqrt` の小さな Fixnum も GMP と malloc を通る**: klass_bench3 の scfn が YJIT の 3.8 倍。perf は `__gmpn_sqrtrem` 12%、malloc/free 10%（trials/2026-10-31-method-cache-invalidation 結果 17）。double の sqrt と ±1 の補正で Fixnum を先に返す。（Track A 09/29〜）


## ビルド・AOT・wasm・harness・ツール

> Redmine（Rails 8.1.4）を koruby で動かしたときの状況（10/29）: trials/2026-10-29-koruby-redmine。puma + sqlite3 の production で 31 ページ（匿名・admin、PDF、フォームからのチケット作成）が
> CRuby と同じ応答になる（compare.rb で 62 ファイル中 61 一致、残りは RUBY_PATCHLEVEL の項目）。そのための回避と見つけた差は、各分類の出どころ「Redmine 10/29」の項目。

- [P1][M][推定] **korb_entry_plain_twin の写しがノードの単位の外にある**: #lambda を再定義したときの入口の写し（calloc、元の番地を鍵にした表）は、元の入口が eval のノードの単位にあると、単位の回収後に宙に浮き、表が同じ番地の別の入口に古い写しを返しうる（11/21 に同じ作りの define_method 用の写しが STRESS の p10 で SEGV した。plain_twin 自体での再現は未確認。11/22: #lambda を再定義して eval のブロックを 600 回渡し GC STRESS 64 / 7 + NODE_GC で回しても値の誤りも落ちもしない、trials/2026-11-21-koruby-todo-small/fx/plaintwin.rb）。（11/21）
- [P1][M] **SIGABRT で死んだ子がクラッシュレポートを書かないことがある（crash_report_1022 の 9・10 行目、STRESS の gate で時々）**: gate131・135・136・156・161 で NEW として出た（161 は 64 + MAJOR_EVERY=1 + NODE_GC の構成）。これまで flake として通していたが、gate161 に残った出力では、子（koruby、`STDOUT.sync = true; puts; sleep`）が親の `Process.kill(:ABRT)` で SIGABRT 死（core dumped）し、`RUBY_CRASH_REPORT` のファイルが作られず、stderr（abrt.err）も空。テストの揺れではなく、レポートを書く側が動いていないか途中で落ちている（どちらかは未調査。STRESS の環境変数は子にも継がれる）。次: 子だけを STRESS + NODE_GC で繰り返し、ハンドラに入ったかを stderr への 1 行で見る（11/27 lead）。
  - 11/27（JST 16:00〜17:25、9 本目）再現と切り分け（dev のバイナリ = master と同内容、main.c 同一）。表は「親 koruby → 子 koruby（`puts` 空行 + sleep）に kill(:ABRT)、失敗 = ログ無しで coredump」: 素 0/20（CRuby 親）・0/600（6 並列）、STRESS 7 + PURGE 0/360、STRESS 64 + PURGE + MAJOR_EVERY=1 + NODE_GC は 0/100（直列、CRuby 親）・1/360・8/600（6 並列、load 30〜120）。同じ構成で再現した失敗は全部 termsig 6・coredump・ログ無し・abrt.err は STRESS の banner 1 行（52 bytes）だけで `[BUG]` の行が無い。= ハンドラが報告を書き始めていない（open が最初に走る。stderr 側に書いた形跡も無い）。ただし再現は不安定: 掛かる時間を変える観測を足すと消えた（ kill 前に /proc/<pid>/status を読む 0/600、子が `puts $$` で PID を出す 0/500、ハンドラ入口に write(2) を足した観測ビルドで 0/450）。競合（`puts` の出力直後に kill が届くとき）の疑いが強いが、観測で (a) ハンドラ未登録/既定に戻っている (b) 入口前に落ちた (c) その他 を分けられていない。未確認: 失敗時にハンドラが入ったか。次: 失敗時の子に strace -f -e trace=rt_sigaction,rt_sigprocmask,kill,tgkill を付ける（strace の遅延で消える可能性あり）、または SIGABRT の sigaction を prctl/書き戻しで見張る（abort 時に `/proc/self/status` の SigCgt を書く観測）。道具は trials/2026-11-21-koruby-todo-small/tmp/abrt/（abrt1.rb、par.sh）。11/27 17:30〜18:10 JST の続き: core を取る版（`ulimit -c unlimited`、失敗した子が出たら止める。core_pattern は apport で /var/crash に .crash が出る想定、未検証）を 6 並列 STRESS 64+PURGE+MAJOR+NODE_GC で 0/750（load 22〜50）、8 並列で 0/400（load 28）。失敗が出ず core は取れていない。gdb は未実行。この版の par.sh は失敗で止まる。
  - 11/27 lead: 失敗した子（pid 85578、17:30 JST 頃）の core の siginfo は si_signo 6・si_pid = 自分・si_code = SI_TKILL。親の kill で直接死んだのではなく、自分で自分に SIGABRT を送って死んでいる（ハンドラ末尾の raise か、どこかの abort()）。core は途中で切れていてスタックは読めなかった（trials/2026-11-21-koruby-todo-small/tmp/abrt/core85578.gdb.txt）。**core を有効にして流さない**（126 GB の core で / が満杯になった）。次の観測: ハンドラの入口・open の戻り値・raise の直前に、確保をしない write(2) の 1 バイトを stderr へ。
- [P3][M] **user 依頼（2026-11-27）: Bignum のリテラルを node_lit に置く**。原文: 「node lit で置けるようにするべき / 割り当ては non moving 領域に / AOT はロード時に焼けるように」。経緯: 同日 2e886fd97 で node_bignum が 1 度作った値を once_vals（線形探索の表）に置く形にした。lead が「熱いループで表の大きさに比例して遅くなりうる」と報告したのへの指示。やること: (1) Bignum を動かない領域に割り当てる（node の中の値が GC で動かない）、(2) パース時に作って node_lit のオペランドに置く（node_bignum をやめる）、(3) AOT ではロード時にその値を束縛する（穴 / pool）。調べること: 動かない割り当ての API（pin は gc_copy だけ、という [P1] の項目と重なる）、node が持つヒープの値の根の取り方、node_lit の korb_value オペランドのハッシュ（今は Symbol 以外はビットをそのまま混ぜる = 番地が入る）。
  - user 2026-11-27（同日の追加）: 「Bignum リテラルはあとでもいいよ / 専用ノードでも。 / 性能だから若干優先度低いです」。→ 優先度は性能（P3）。専用ノード（node_bignum のまま、キャッシュの operand を持つ形）でもよい。急がない。
- [P1][M] **メソッド・ブロックの本体が約 20 万文を超えると評価で SEGV する（文の並びが node_seq の連鎖で、1 文につき C のスタックを使う）**: `def f; x = 0; x += 1 …（200,000 回）; x; end` は CRuby・saruby が通り、koruby は SEGV（スタック 8 MB）。gdb: DISPATCH_node_seq → EVAL_node_seq（node_eval.c:525 `return EVAL_ARG(c, b);`）が 306,370 段。末尾呼び出しになっていない（1 文あたり 48 バイト。「27 バイト」は gdb が inline の段を別に数えた分の誤り）。原因は gcc 15.2: 構造体 RESULT を返す always_inline の EVAL を DISPATCH が return する形だと、SRA のせいで末尾の jmp にならない（小さい C で再現、`-fno-tree-sra` で jmp になる、musttail は効かない。trials/2026-11-21-koruby-todo-small/tailcall_1128/）。return EVAL_ARG で終わるノード全部に当てはまるはず（node_seq 以外は未確認）。直し方の候補: 末尾呼び出しを保証する / 文の並びを n 項のノードにする（user 11/28「B ができるならそれでいいけど、できるのかなぁ？」「AOT で性能が落ちないことは絶対に確認してね」→ lead が試作して AOT の実行時間まで測ってから採否を聞く）。記録: trials/2026-11-21-koruby-todo-small/deep_chain_1128.md。
- [P1][S] **`v && v && …` の 1 万連で SEGV**（5,000 は通る。CRuby・saruby は通る）。落ちる場所（パーサの再帰か評価か）は未調査（11/28、同じ記録）。
- [P1][M] **C のスタックが尽きたとき、SystemStackError でなく SEGV になる経路がある**: 上の 2 件と `v + v + …` の 10 万連（CRuby は SystemStackError）。korb_cstack_guard の検査が、ノードの評価の再帰・パース中の再帰では効いていない（11/28）。
- [P1][M] **`-O0` でビルドした koruby_precise が起動直後に SEGV する**: カバレッジの計測（trials/2026-11-27-koruby-coverage、logs/attempt1_O0/）で `-O0 --coverage` のバイナリが起動直後に SEGV し、prelude の生成が止まらなかった（12 本目の報告。lead は未確認）。`-O1` では動く。最適化に依存した不具合（末尾呼び出しが消えない前提の深い再帰・未定義動作・初期化されないローカル）の可能性。次: `-O0`（--coverage なし）で `p 1` を gdb で流し、落ちる場所を見る（core は取らない）。
- [P3][S] **round の不正な `half:` の名前に NUL が入るときのエラー文の表記**: `2.5.round(half: "up\0x")` は CRuby が `invalid rounding mode: up\0x`、koruby は `up\u0000x`（korb_fprint_inspect の表記）。Float・Rational の受け手で出る（Integer の桁指定なしは両方とも検査しない）。以前からある差（11/27、監査 r21）。
- [P2][S] **codeql の全検査を 1 日 1 回の全部を流す回に入れる（手順は出来た、運用に載せるだけ）**: `CODEQL=1 GATE_STRESS=all BACK=1 bash gate_run.sh N …` で sp3 の gate の木に対して全 18 検査が流れ、合否に入る（約 8 分、2026-11-28 に全検査が通る状態にした = done.md）。残り: HANDOFF.md の「全部を流す条件」に CODEQL=1 を書く（lead が 11/28 に追記済みか確かめる）。GC・root・slots・弱参照の掃除・Ruby を呼ぶ変換を触った回にも流すとよい（今回の本物 10 か所はどれもその類）。
  - 11/27 夜: master で全部流すと borrow-after-gc が 1 件で落ちた（MatchData#inspect、直した = done.md）。その後ろの検査は未実行。`codeql_check.sh head` を、手元のメモリに余裕があるときに 1 回流して、全検査が今の基準で通るかを確かめる（約 6 分、ccache なしの全ビルド）。通ったら 1 日 1 回の回に入れる。
- [P3][S] **実行されていない `alias $a $b` の `$a` が global_variables に出ない**: `if false; alias $a $b; end; global_variables.include?(:$a)` は CRuby が true（パーサが名前を登録する）、koruby は false（別名の表は実行時に入る）。値（nil）と defined?（nil）は一致（11/27、監査 r20 の 25 行中この 1 行）。
- [P2][S] **動的シンボル `:"#{x}c"` が String#to_sym の再定義に影響される**: CRuby は intern する（再定義しても `:abc`）、koruby は dstr に to_sym を send する（parse.c）ので再定義した結果になる（11/27、同 row 15、tmp/np1.rb で確認）。
  → 11/27（10 本目）: 既存のノードでは表せない（intern する node も flag も無い。node_dstr_concat の flag は owned / SEEDED だけ）。案: `node_dsym(CTX *c, NODE *n, korb_value *slots, korb_value str@child)`（child の String を korb_intern して Symbol を返す。strict に String でなければ TypeError は不要、dstr の結果は常に String）。parse.c の PM_INTERPOLATED_SYMBOL_NODE は `kp_send0(to_sym)` をやめてこれを ALLOC。冷たい道のノード（呼び出し経路には触れない）。新規ノードなので lead の判断待ち（NP-1 の名前の確認も要る）。
- [P2][M] **`alias $a $b` がパース時に効く**: CRuby はその文を実行したとき（`if false; alias $a $b; end` の後の `$a` は nil、メソッドの中の alias は呼ぶまで効かない）、koruby はパース時に解決するので実行前から別名（11/27、同 row 87、tmp/np1.rb で確認）。
  → 11/27（10 本目）の調査: 別名は parse.c の kp_gvar_aliases（プロセス全体の表）で、gvar の読み書きを transduce するときに kp_gvar_resolve で OLD の名前に置き換える（ノードには OLD の名前しか残らない）。実行時に効かせるには、(a) `alias` 文を実行時ノード（node_gvar_alias 相当、新規）にして VM の別名表に登録し、(b) gvar の read/write ノードが実行時に表を引く（全 gvar アクセスの速い道に分岐か間接が入る）か、(c) まだ別名が実行されていない名前を別のノードで読む必要がある。English.rb の seed（require 前に $ERROR_INFO を使う）も表に先付けする必要があり、(b) の速い道への影響は無視できない。新規ノードと gvar の速い道に触れるので上げる。直していない。
  - user 2026-11-27: 「グローバル変数は遅くなっていいよ / 非推奨でし」。gvar の読み書きが実行時に別名の表を引く形（分岐・間接）で進めてよい。速い道の懸念はこの件では外す。
- [P1][M][推定] **codeql param_after_gc の残り（ラチェット）**: codeql param_after_gc の残り（10/21、ラチェット）: 例外の時だけ GC する検査の後・flink・速い経路の self / caller_self など、
  読んで誤検出と判断したもの。速い経路（korb_call_cached / korb_send_cached_full）の self は、間に GC が入らないことを
  構造で示せていない（libc の表引きだけ、と読んだ）。（10/20）
- [P1][L][推定] **codeql value_param.ql を gate に入れるか（検討）**: korb_puts_one_to が変換の呼び出しの後で引数 `v` を根に戻していた（2cab5fb8 で修正、STRESS+PURGE で SEGV）。
  value_read_after_gc は局所変数だけを見るので検出しない。value_param.ql は README で「gate 外の実験」。
  全体に流すと 20 分以上かかり、件数・誤検出率は未計測。（10/15）
  - 2 件目: 2 件目: korb_fire_method_added の definee が性能警告（ユーザの Warning.warn を呼びうる）をまたいでいた（2026-10-17 修正、STRESS で SEGV）。（10/15）
  - 3 件目: 3 件目: korb_io_rs_check の区切り `sep` が korb_io_read_enc（読み出し変換器の用意で send・割り当て）をまたいでいた（2026-10-19 修正、STRESS+PURGE で SEGV）。
    3 件とも「引数の値 → may-GC 呼び出し → 引数を使う」で、gate 化の費用（全体 20 分超）を測る価値は上がっている。（10/15）
  - 10/21 の parked_param_after_gc.ql: 2026-10-21: 種を「関数自身が slot に置いた引数」に絞った parked_param_after_gc.ql を gate に入れた（30 秒、codeql/README §8）。
    slot に置かない引数（上の 3 件の形）はまだ見えない。（10/15）
- [P2][S][推定] **bootsnap を有効にすると koruby 自前の stdlib の .rb が gem の C 拡張に勝つ**: bootsnap の load path cache は全パスの `feature.rb` を
  `feature.kompat.so` より先に引く。koruby は json の C 拡張の代わりに lib/ruby/json/ext/generator.rb を持つので、gem の json-3.1.0 の
  generator.kompat.so より古い Ruby 版が読まれ `rfc8785_number_formatter_proc=` が無い（CRuby には同名の .rb が無いので起きない）。
  trial は DISABLE_BOOTSNAP=1。C 拡張の代わりの .rb を、gem 版が有効になったときに $LOAD_PATH の検索で選ばれない名前にする等が要る。（Redmine 10/29、trials/2026-10-29-koruby-redmine）
- [P2][M][推定] **test_call の test_call_rb_call_bmethod_large_array_splat_fail がテストの順序で落ちる**: test_call の test_call_rb_call_bmethod_large_array_splat_fail がテストの順序で落ちる（`--seed=26325` で再現、単独では通る）:
  `TypeError: wrong argument type nil (expected koruby/cblock)`。902e2c99 の binary でも同じなので今日の変更による退行ではない（10/19 確認）。（test/ruby 10/17〜）
- [P2][S] **左に自分を呼ぶ部分式 `(?<x>\g<x>?a)` の誤りの出る時点**: CRuby（Onigmo）は Regexp.new の時点で RegexpError "never ending recursion"、koruby（astrogre）は match の時点で "regexp match stack overflow"。astrogre の tests/regex_test.rb の 884 行（"optional self-ref" は match を期待）も Onigmo と合っていない。（11/22）
- [P3][M][推定] **`--build`（exe）のリンクも引数の数に上限がある**: Redmine の店は SD 84,020 本で、all.so のリンクが `Argument list too long` で落ちた
  （10/29、応答ファイルで直した）。koruby_do_build（main.c）は objs[] を argv でそのまま cc に渡すので、同じ規模の program を `--build` すると同じく落ちるはず（未確認）。（Redmine 10/29、trials/2026-10-29-koruby-redmine）
- [P3][M][推定] **prism-1.9.0 に koruby の拡張の印が無く Bundler が missing extensions**: prism-1.9.0（lockfile にある）は koruby の拡張の印が無く Bundler が「missing extensions」と言う。root/ の gem dir を GEM_PATH に
  足すと、そちらの 1.9.0 で依存解決が通る（require "prism" は koruby 自前の 2.0.0.rc1 を読む）。（Redmine 10/29、trials/2026-10-29-koruby-redmine）
- [P3][S] **C 拡張の gem は build_kompat.sh と mark_ext_built.sh が要る**: C 拡張の gem は CRuby の bundle install の後に build_kompat.sh（.kompat.so）と mark_ext_built.sh（4.1.0-static の印）が要る。（Redmine 10/29、trials/2026-10-29-koruby-redmine）
- [P3][S] **i18n-tasks の prism の spec は harness の非対称**: i18n-tasks（w19）の prism_scanner_spec / used_keys_erb_prism_spec は、CRuby 側が gemhome の prism-1.9.0（MissingNode がある）を、
  koruby が自前の prism を読む非対称（harness。CRuby 側の失敗は visit_missing_node が無いこと）。（w19 / w20 10/27）
- [P3][M][推定] **harness: pkg-config / jaro_winkler / racc / gemhome_k の symlink**: harness: pkg-config / mini_portile2 の RbConfig::MAKEFILE_CONFIG は 10/28 から KORUBY_PREFIX の側に無ければ koruby 自身の root の
  ものを読む。jaro_winkler の kompat .so は 10/28 に build（~/ruby/var/kz/kompat_build/jaro_winkler-w19）。racc/cparse.kompat.so は
  build_stdlib_fb.sh が stdlib_fb に張る（brakeman・rkelly-remix）。activesupport の backtrace_cleaner_test・activejob の logging_test は
  gemhome_k/gems が gemhome/gems への symlink なので、koruby の Gem.path（gemhome_k）が minitest の実パスを覆わない（未対処）。
  minitest-retry の子プロセスに w14shims が効かない件は 10/28 に
  w19_gems.tsv の行に -rw14_child_rubyopt を足して揃えた（子は本物の debug gem を読み、koruby は debug.so を読めない）。（w19 / w20 10/27）
- [P3][M][推定] **rkelly-remix / brakeman の racc の cparse（harness）**: rkelly-remix（w19）の 3 件は harness: koruby の GEM_PATH が CRuby の gemhome の racc 1.8.1 を先に取り、その cparse は koruby で
  読めないので pure Ruby の racc で動く。rkelly の文法は pure Ruby の racc の誤り回復で ASI が効かず、CRuby でも
  `Racc_No_Extensions = true` にすると同じく nil を返す（koruby の root/ の racc は cparse.kompat.so を持つ）。
  brakeman（w18）の test/tests/file_parser.rb の test_parse_error_shows_newer_failure も同じ: test の中では gemhome の
  racc 1.8.1 の `require "racc/cparse"` が CRuby 用の cparse.so で LoadError になり pure Ruby の racc が走って、EOF の値が
  CRuby の "$" でなく nil（tmp/dbg/rpdbg.rb で on_error を覗いた、10/28）。単体のスクリプトでは root/ の cparse.kompat.so を
  読んで "$" になる。10/26 の w18 では一致していて、何が変わったかは調べていない。（w19 / w20 10/27）
- [P3][M][推定] **prism の default gem の登録**: prism の default gem: 10/26 に root/ が内蔵の prism（Prism::VERSION = 2.0.0.rc1、files は内蔵の全ファイル）を default gem として登録し、
  `gem "irb"`・rubocop-ast など prism に依存する gem が activate できるようになった。残り: `~> 1.0` で縛る gem（repl_type_completor）は
  2.0.0.rc1 が条件を満たさず activate できない。版を指定しない `gem "prism"` は正式版を優先して root の bundled gem の 1.9.0 を選ぶ
  （読まれるのは内蔵の prism なので動作は同じ）。harness はまだ koruby にだけ prism の gemspec を抜いた gemhome_k を見せている。
  そのため Gem.path の実パスが CRuby と違い、ActiveSupport の BacktraceCleaner の gem silencer が minitest の行を消さない
  （AS の backtrace_cleaner_test 2 本、activejob の logging_test 1 本。harness の非対称）。（gem 10/26）
- [P3][M][推定] **AS の backtrace_cleaner_test（gemhome_k に minitest が入らない）**: AS の backtrace_cleaner_test（2）: ハーネスの koruby 側 GEM_HOME（prism を抜いた gemhome_k）に -I で読む minitest が入らず、
  gem の行として消されない。（w18 / corpus131 10/24）
- [P3][L] **test/ruby の assert_no_memory_leak と GC のしきい値**: test/ruby の assert_no_memory_leak: copy GC の発動しきい値の下限を 16 MiB → 4 MiB にして（Makefile の -DGC_THRESHOLD_MIN、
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
  （eval で足された局所変数を含む）・cref を鍵にコンパイル結果を使い回す（未着手。鍵の漏れが誤動作になるので要設計）。（test/ruby 10/17〜）
- [P3][M] **`--compiled-only` の DOOM が master でも compile-miss**: 合併前の確認で見つけた既存の差。原因未調査。（10/14）
- [P3][S] **simplecov static_coverage_extractor_spec（prism のバージョン差）**: simplecov static_coverage_extractor_spec の 1 失敗は prism のバージョン差（koruby は 1.4.0 の
  Prism::Visitor = compact_child_nodes、CRuby master の prism は each_child_node）。（drop-in 09/26）
- [P3][M][推定] **ruby2ruby（RubyParser、sexp_processor が要る）**: **ruby2ruby**: テストが `Prism::Translation::RubyParser#process` を呼ぶ。同梱 prism 1.4.0 には無い（1.9.0 にはある）。同梱 prism の更新待ち。（11/21: 同梱の prism は 2.0.0.rc1 になった。RubyParser は sexp_processor の gem が要り、手元では未確認）（w17 09/29）
- [P3][M][推定] **typeprof（rbs の C 拡張が要る）**: **typeprof**: C 拡張（rbs）が要る。（w17 09/29）
- [P3][M][推定] **extconf.rb を koruby で走らせると gem の ext/ に code_store/ ができる**: extconf.rb を koruby で走らせると gem の ext/ に code_store/ ができる（AOT のストアが CWD 相対）。（Track A 09/29〜）
- [P3][M][推定] **--pg-compile は M0 では AOT と同じ「全部焼く」**: **--pg-compile は M0 では AOT と同じ「全部焼く」**（実行したかに関係なく parse した全メソッド）。railsbench で C が 8000 個超、
  焼くのに 18 分以上。2026-09-30（f017cfea 相当）にローカル（30 GB）で再試行し、SD 20093 個を書いたところでメモリが尽きて止まった。
  30k 系と同じ記述子の O(N²) が効いていた可能性が高いが、railsbench では未確認（記述子の修正後に取り直す）。実行したものだけを焼く
  PG（PGSD / HOPT、M1）が焼きの量を減らすのは別の話。（Track A 09/29〜）
- [P3][M][推定] **ruby-bench の各ベンチ dir に code_store/version ができる**: **ruby-bench の各ベンチ dir に code_store/version ができる**（2026-09-30）: `--plain` の本体は作らない（確認済み）。
  ハーネスの子（PATH の `ruby` = --plain なしの koruby、bundle など）が作ると推定、未確認。（Track A 09/29〜）
- [P3][M][推定] **30k 系の AOT の焼きでメモリが爆発する**: **30k 系（ruby-bench の 30k_variables / 30k_ifelse / 30k_methods）の AOT の焼きでメモリが爆発する**（2026-09-30）:
  ローカルで `--aot-compile 30k_variables.rb`（300 メソッド × ローカル 100 個）の koruby 本体が anon-rss 26 GB で
  OOM kill（gcc ではなく koruby の SD 生成側）。sp4（59 GB）では `--pg-compile` の 30k_ifelse / 30k_methods が
  signal 9、30k_variables は 53 GB（GNU time の %M）で通った。結果の値は CRuby と一致（2624）。
  **2026-09-30 に大半を解消**（runtime 199176e4）: hole 記述子の 1 命令が path[192] を抱え、子の記述子を丸ごと
  コピーするので深さの 2 乗で増えていた。path をリテラルへのポインタにして 30k_variables 全体が 4.8 GB / 132 s。
  コピーが 2 乗で増える構造そのもの（記述子の平坦化）は残っている。（Track A 09/29〜）
- [P3][M][推定] **ruby-bench を回すと root/bin/bundle の shebang が書き換わる**: **ruby-bench を回すと root/bin/bundle の shebang が `#!/usr/bin/env koruby_precise` に書き換わる**（2026-09-30、発生条件は
  未確認）: make root の直後の最初の gem 付きベンチで起きる。ロックファイルの BUNDLED WITH（4.0.3）に合わせて bundler が
  自分を root に入れ直すときに、rubygems の既定の shebang（env + ruby_install_name）で書くと見ている。PATH に
  koruby_precise が無いと次の `bundle check` が `env: 'koruby_precise': No such file` で落ちる（/tmp/kz/kbin に symlink を
  置いて回避）。（Track A 09/29〜）
- [P3][M][推定] **AOT の焼きが終わらない 4 本（mail・rubocop は未確認）**: ~~**AOT の焼きが 3600 s で終わらない 4 本**~~（2026-10-01 原因 2 つを直した、sp4 での取り直しは未）（sp4、754eaa48、
  trials/2026-09-29-rubybench/logs/54-sp4-aot-gemfile）: addressable-equality・addressable-normalize（SD 6005 個で止まる）、mail（9.1 GB）、
  rubocop（61 GB、子込み）。**原因**: (1) 焼きの実行中、require / 文字列 eval のたびに全 SD を all.so にリンクし直していた（25ed62c2 で終了時 1 回に）。
  (2) 巨大なリテラル表（unicode_normalize/tables.rb の Hash、約 2 万ノード）が 20 MB の SD 1 つになり cc1 が 8 分・8.5 GB、rubocop では cc1 が
  40 GB を超えて make が失敗（sp4 で見張りが cc1 を 40 GB で 2 回止めたのを確認）→ efc58bf6 で 1 SD 4000 ノードまで。addressable-equality の
  焼きはローカルで 396 s に（最大の SD 3.8 MB、最大 RSS 7.1 GB はほぼ cc1）。mail・rubocop は未確認。（Track A 09/29〜）
- [P3][M][推定] **WASI: `/dev/null` が無い**: (2026-11-14) **WASI: `/dev/null` が無い**。TRICK 2025 の 05 は最後に `/dev/null` を load し、02 は入力に使う。wasmtime は空の `null` を置いた
  ディレクトリを `--dir <dir>::/dev` で渡す。盆栽のビューアは worker が `/dev` を preopen して空の `null` を置いている。koruby 側で `/dev/null` を
  特別扱いはしていない。（Track A 09/29〜）
- [P3][L][推定] **wasm: 深い再帰はエンジンの呼び出しスタックが先に尽きる**: (2026-11-14) **wasm: 深い再帰は koruby の SystemStackError より先にエンジンの呼び出しスタックが尽きる**。koruby の番人（`c->cstack_limit`）が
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
  届かせるには node_seq を本当の末尾呼び出しにする（ASTroGen の生成の形か、文の並びを入れ子にしないノード）必要がある。未着手。（Track A 09/29〜）
- [P3][L][推定] **wasm でだけ動かない TRICK の作品**: (2026-11-15) **wasm でだけ動かない TRICK の作品**（native の koruby は CRuby と同じ出力。trials/2026-10-28-ast-bonsai/tmp/trick/page/all1）:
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
  - 2022 の 06-mame: `RangeError: Maximum call stack size exceeded`（上の「深い再帰はエンジンの呼び出しスタックが先に尽きる」）。（Track A 09/29〜）

## カバレッジ（やることが無いときの常時の作業。手順と基準: trials/2026-11-27-koruby-coverage）

user 2026-11-27: 「やることない時の常時 todo としてカバレッジ増やすためのテスト追加」（saruby 側も同じ）。手順は `bash ~/ruby/src/trials/2026-11-27-koruby-coverage/src/cov_run.sh`（sp3、gcov、`-O1`、約 15 分、木は終わると消える）。基準の数字（interp の make test のみ、master e60134d51）は同 README の表。足したテストは `~/ruby/rubyharness/t/hand/cov_<題>_<月日>.rb`（CRuby master と素・STRESS 64 で一致するものだけ。差が出たら直すか、ここに書く）。下の候補は通っていない行の多い関数から選んだもの（未実行の関数は `logs/out/uncovered_functions.tsv`）。

- [P2][S] **cov-1（11/27）で見つかって直さなかった差**: (1) 済み（cov-2、11/28: `Complex("1.5/0")` は korb_cpx_component が korb_str_parse_c_num の -1 を ZeroDivisionError にする）。残り: `Complex("2/0.5")` は CRuby が ZeroDivisionError、koruby は ArgumentError。(2) `[1].pack("C", {buffer: +""})`（位置引数の Hash）は CRuby が arity エラー、koruby は buffer: として受ける。凍結した buffer の FrozenError の文言は直した（cov-2: korb_raise_frozen）。(3) `File.open(path, "r:foo")` / `"r:"` / `"w:-"` の `warning: Unsupported encoding foo ignored`（stderr）を koruby は出さない。(4) `IO#reopen(path, 1.5)` は CRuby が開く（koruby は ArgumentError）、`IO.read(path, mode: 1.5)`（CRuby は mode 1 = 書き込みで IOError）は koruby が読む。IO.new(fd, 1.5) は通る。いずれも小さい（reopen は rep の寿命と to_str の呼び出しを見てから）。
- [P2][S] **cov-2（11/28）で見つかって直さなかった差**: Enumerator::Lazy#zip に each を持たない引数（`lazy.zip(1)`）を渡すと CRuby は呼んだ時点で TypeError `wrong argument type Integer (must respond to :each)`、koruby は消費の時に NotImplementedError `lazy.force on an infinite range`（無限 Range）。lazy の zip の引数検査が無い（enumerator.c）。直したもの: Time.at の NaN / Infinity（FloatDomainError）、Complex 文字列の `N.N/0`、pack の凍結 buffer の文言、Lazy#first(0)（[1] を返した）、Lazy#drop(-1)（ArgumentError）、Zlib の Deflate.deflate の不正 level / Deflate#deflate の不正 flush（StreamError）、Inflate#inflate(nil)（finish）/ inflate(1)（TypeError）。
- [P3][M] **`korb_str_format_at`（string_ext.c、61 行が未実行）**: sprintf / format の分岐（`%a` / `%e` の桁、`%b` の負数と flag、`%c` の多バイト、`%<name>` と `%{name}` の混在、`%s` の precision、`*` の組み合わせ）を CRuby と突き合わせるテスト。
- [P3][M] **`korb_str_gsub_into`（string.c、60 行）**: gsub / sub の Hash 置換・ブロック内の `$~`・`\k<name>` / `\0` / `\\` の置換文字列・空マッチ・マルチバイト。
- [P3][M] **`korb_m_ary_pack`（array_ext.c、46 行）と `parse.c transduce_1`（93 行）/ `pattern_binds_var`（30 行）**: pack の directive（`w` / `U` / `m0` / `u` / `@` / `x` / `X` と count `*`）と、パターンマッチ・multiple assignment・rescue 修飾などの構文の組み合わせ（t/syntax に足す形でもよい）。
- [P3][M] **process.c: `korb_spawn_plan_build_x`（65 行）・`korb_m_kernel_backtick`（42）・`IO.popen`（31）・`korb_redir_value`（21）・`Process.test`（29）**: spawn のオプション（`:in/:out/:err` のリダイレクトの種類、`chdir:`、`unsetenv_others:`、`pgroup:`、`close_others:`、`[:child, :out]`）と popen の配列・env 引数・エラー経路。fork / 子プロセスなので、fixture は CRuby でも最後まで走るか先に確かめる。
- [P3][M] **`korb_lazy_run`（enumerator.c、42 行）**: Enumerator::Lazy の zip / uniq / flat_map / take_while / drop_while / with_index / compact / filter_map / eager / chunk_while を、無限 Range 上で CRuby と突き合わせる。
- [P3][S] **`korb_mro_chain_check`（korb_runtime.c、48 行）と `korb_class_name`（28 行）**: include / prepend の循環・重複・frozen・anonymous module の名前付け（`Module.new.name`、代入で名が付く順序）のエラー経路。
- [P3][S] **`Kernel#Rational` / `Complex`（korb_bi_rational 26 行・korb_bi_complex 19 行）と `abort` / `warn`（23 / 19 行）**: 文字列からの変換（`"1/3"`、`"1e2"`、`exception: false`）、`warn(uplevel:, category:)`、`abort` の引数。
- [P3][S] **`korb_m_zlib_inflate`（33 行）・digest（`korb_dg_run` 49 行）・`korb_m_sock_hostent` / `hostbyaddr`（41 / 35 行）**: Zlib::Inflate の stream 経路（`<<`・`finish`・`set_dictionary`）、Digest の各アルゴリズムと `file` / `base64digest`、Socket の hostent 系（ネットワークに依らない `127.0.0.1` / `localhost` だけを使う）。
- [P3][S] **`korb_deep_hash_d`（hash.c 23 行）・`korb_set_binop`（set.c 22）・`korb_range_step_impl`（range.c 20）・`korb_path_clean`（file.c 20）・`korb_io_mode_coerce`（io.c 22）**: 再帰 Hash の `hash` / `eql?`、Set の `|` `&` `-` `^` の引数の種類（Enumerable / 非 Enumerable）、`Range#step` の Float / 文字列 / 無限、`File.expand_path` / `File.absolute_path?` の `.` `..` `~`、`File.open` の mode 文字列（`"r:bom|utf-8"`、`"rb:iso-8859-1:utf-8"`、不正な文字）。
- [P3][S] **`main.c`（53.5%）**: CLI オプション（`-e` の複数・`-n` / `-p` / `-l` / `-a` / `-F` / `-i` / `-x` / `-s` / `-C` / `-I` / `-r` / `-W`・`--version` / `--help` など）を子プロセスで起動し、CRuby と出力を比べる。`--build` / `--aot-compile` の経路は AOT の gate 側。
- [P3][S] **AOT / code_store 側のカバレッジ**: 今の表は interp だけ（`runtime/astro_code_store.c` などが 0〜8%、生成された node_specialize.c / hopt.c / dump.c が 0%）。`--aot-compile` と PG を回した後の `*.gcda` を足し合わせた値が未計測（`cov_remote.sh` の make test の後ろに足す）。
- [P3][S] **`-O0` の計装ビルドが起動しない原因**: `-O0 --coverage` の binary が `p 1` で起動直後に SEGV し、`--emit-prelude-ast` が止まらない（trials/2026-11-27-koruby-coverage/logs/attempt1_O0）。-O0 でも動く形なら gcov の行の帰属が正確になる。原因は未調査（frame の大きさか、最適化を前提にした構造か）。

## 合わせないもの・CRuby 側の揺れ・記録
- [P2][S] **GC.stat のキーと GC.stat_heap**: CRuby 4.1 の GC.stat にある global_gc_count / global_gc_invocation_count / heap_allocatable_bytes / heap_empty_pages / total_free_bytes / total_malloc_bytes が無く、koruby だけ heap_allocatable_pages / heap_sorted_length / heap_tomb_pages がある。GC.stat_heap は未定義（NoMethodError。CRuby は 12 個の size pool の Hash）。koruby にスロットの size pool は無いので、値は作らない限り形だけの実装になる（test_process の test_warmup_*、test_gc、test_gc_compact）。（11/25） user 11/25: GC 集計まわりは skip
- [P2][M] **Enumerable のメソッドの backtrace の #each の段**: CRuby の Enumerable#group_by などは #each を経るので「Array#each」の段があるが、koruby は Array / Hash / Range にC で直に持つので無い（test_backtrace の cfunc_iseq_no_pc 2 件）。段の並びは合わせない。段の名前（Enumerable#group_by）は 11/23 に CRuby と同じにした（done.md）。（10/20）
- [P2][S] **RubyVM::InstructionSequence.compile_option（specialized_instruction: false）を見ない**: test_settracefunc は setup で specialized_instruction を切るので、`X.new` の c-call :new を期待する（test_thread_trace の 8 行目）。既定の CRuby は opt_new で c-call :new を出さず、koruby の出力は既定の CRuby（e4e11a7147）と 47 行一致（11/23 に runner の下で確かめた）。test_thread_trace は 11/22 に 2 → 29 assertion まで来て、残りはこの差。（11/23）
- [P2][M][推定] **callcc（continuation）が無い**: `require "continuation"` / callcc は入れない（test_array の *_with_callcc 8 件ほか）。（test/ruby 10/17〜）
- [P2][M] **BasicObject のサブクラスの instance_methods の並び**: CRuby は内部の表（id_table）の順で、定義の順でも名前の順でもない（11/21: `def zz; def aa; def mm` が CRuby `[:mm, :zz, :aa]`、koruby は定義の順）。合わせない。（w19 / w20 10/27）
- [P2][M] **IO::Buffer の resize / free ほか 8 つの持ち主**: 11/21 に確かめると CRuby master にもある（`respond_to?` は真）。CRuby は `IO::Buffer::Storage`（祖先に出ない）が持つので `IO::Buffer.instance_methods(false)` に出ない、koruby は IO::Buffer が持つ。呼べることは同じで反省だけの差。合わせない。（11/20 棚卸し）
- [P2][M] **字面の `{ Regexp.allocate => 1 }` で CRuby は #hash を呼ばない**: 11/21 に確かめると逆になっていた。koruby は `[]=` でも字面でも TypeError（uninitialized Regexp）、CRuby master は `h[r] = 1` で TypeError、字面の 1 組の Hash では #hash を呼ばず通る（CRuby の内部の都合）。合わせない。（drop-in 09/26）
- [P2][M] **sorbet-runtime の割り当ての数（CRuby の call cache の分）**: sorbet-runtime の edge_cases の 6 本は、割り当ての数が 1 であることを見る（10/27 から koruby は数えるが 0）。CRuby の 1 は
  呼び出し位置の初回に作る call cache（imemo）で、同じ位置の 2 回目は 0。合わせない。
  eval の top level の frame は名前の表を持たない（identity が即値）ので、表を持たせる手段が要る。（10/25、power_assert）
- [P2][M] **ObjectSpace.memsize_of の値（実装ごとに違う）**: rspec-benchmark の perform_allocation(...).bytes が CRuby の大きさ（Object 40、Array 40）を期待する。koruby は Object 32、
  Array 48。実装ごとに違う値なので合わせない。（10/25）
- [P2][M][推定] **誰も持っていない一時オブジェクトは文の途中でも回収される（precise GC）**: `IO.for_fd(File.open(IO::NULL).fileno, autoclose: false)` は、GC がちょうど引数を作る途中に走ると、fileno の後の File が回収されて fd が閉じ、
  EBADF になる（STRESS=2/3/4/6 で再現）。CRuby は保守的なスタック走査のため、文の終わりまで生きているように見える。
  hand test（io_gc_closes_fd_1021）は File を変数に持つ形に直した。実際の gem で問題になったら考える。（10/25）
- [P2][M] **10/28 の gem の残りの切り分けで合わせないとしたもの**: 合わせないもの（10/28 の gem の残りの切り分け、trials/2026-10-28-gem-residual/NOTES.md）: Module#constants・public_instance_methods の
  並び（CRuby は id_table の順。geocoder の test_order :random、hexapdf）、Ripper の誤り回復と parse.y の先読み位置（koruby の Ripper は
  Prism::Translation::Ripper。rspec-given の line_extractor、sord が YARD の `-1,` を補う）、Onigmo の内部 API を使う C 拡張
  （regexp_property_values → client_side_validations）、捨てた `IO.new(fd)` の GC での close が再利用済みの fd を閉じる時機（subprocess）。（w19 / w20 10/27）
- [P2][L] **割り当ての正確な数・デッドロックの検出など、設計上合わせないもの**: 設計上合わせないもの: 割り当ての正確な数（minitest-gcstats の 0 / 3、dogstatsd-ruby の allocation_spec は 16 までのところ
  27。GC.stat(:total_allocated_objects) は 10/27 から数え、
  10/28 から中身の領域を数えない。dogstatsd-ruby は 10/28 に揃った）。CRuby は $~ の MatchData を、Ruby から触られていない
  間は次の照合で使い回す（`=~` が 0 個、`"a:b".gsub(":", "_")` を 10 回で 11 個）が、koruby は照合ごとに作る（10 回で 20 個）、ObjectSpace.memsize_of（benchmark-malloc）、
  GC の停止が性能比の窓に入る（rack-app）。CRuby が見逃すデッドロック: 主スレッドが Queue#pop / CV#wait で眠ったあとで
  他のスレッドが全部終わると、CRuby（3.1〜4.1 で同じ）は fatal を出さずに止まったままになる（`Thread.new { sleep 0.1 };
  Queue.new.pop`）。koruby は fatal "No live threads left" を出す。sequel の migration_spec は CRuby が timeout で 51 例、koruby は
  91 例を回し切る（10/27 に確かめた）。止まったままに合わせる価値はないので合わせない。（w19 / w20 10/27）
- [P2][M][推定] **生成コーパスの比較にならないもの（getpgid・GC.config）**: master の木の生成コーパスの残り: Process.getpgid（プロセスグループは実行ごとに違う）と GC.config の implementation は
  比較にならない（spec/process_000・gc_000）。Range#bsearch の件は 10/22 に直した。（test/ruby 10/17〜）
- [P2][M] **`[1, "a"].max` のエラーの比べる向き（user 11/17 合わせない）**: （11/17 合わせないことにした（user）。テストは変数を通す形に変更。CRuby でも Enumerable#max と opt_newarray_send は `e <=> best`、Array#max だけが 2020-07 の a63f520971（Optimize Array#max）から `best <=> e` で、仕様は向きを決めていない。koruby は Array#max の向き）動的な要素を含む配列リテラルに直接 `.max` / `.min`（`[1, "a"].max`）: CRuby は opt_newarray_send で `e <=> best` と比べ、
  エラーは (e, best) を名指す（"String with 1"）。koruby は rb_ary_max と同じ (best, e)（"Integer with String"）。
  パーサでその形を別の経路にし、Array#max の再定義と backtrace のフレーム名を合わせる必要がある（hand/comparison_failed_reason の 15・16 行目）。（test/ruby 10/17〜）
- [P2][M] **変数経由の self に private が呼べる（user 11/21 直さない）**: 変数経由の self に private が呼べる（`o = self; o.priv`。CRuby は字句の `self.` だけ）: 直さない（user 2026-11-21「まぁ、これはいいかなぁ」）。
  直すなら送信サイトに「受け手が self ノードか」を持たせる（node_send 系の全サイト）。test_refinement の test_main_using_is_private。（§0）
  - 実行時の同一性: private の判定が実行時の同一性（korb_check_call_vis の `recv != caller_self`）: `recv = self; recv.priv` が通る
    （CRuby は構文上の `self.` / 暗黙の受け手だけ許す。test_module の test_private_top_methods）。直すには node_send 系に
    「受け手が self リテラル」の印が要る（高速経路は visibility != 0 で外れるので、読むのは冷えた側だけにできる）。
    同じ所で `recv.include`（引数なし）は可視性より先に引数の数を見て ArgumentError、`public_send(:public)` が通る。（test/ruby 10/17〜）
  - (self).priv: private の判定が実行時の値比べ（recv == self）: `(self).priv` や `o = self; o.priv` も通る（CRuby は字面が `self.` の
    呼び出しだけ）。直すには構文上の印を send に持たせる要があり、熱い経路なので保留（test_method の test_visibility）。（test/ruby 10/17〜）
  - korb_check_call_vis: private メソッドの呼び出し可否を「受け手の値が self か」で決めている（korb_check_call_vis）。CRuby は字面の `self.` だけを許すので、
    `(self).m` や `o = self; o.m` は NoMethodError（test_method の test_visibility）。呼び出し点に「字面が self」の印が要り、send の本道に触る。（test/ruby 10/17〜）
- [P2][M] **中身を変えた Array のキーが Hash の探索の連なりの上で偶然引ける（user 11/21 直さない）**: 中身を変えた Array のキーが Hash の探索の連なりの上で偶然引ける（CRuby は挿入時のハッシュを先に比べる）: 直さない（user 2026-11-21、
  キーを変えてから引くのは Ruby でも不正な使い方で、直すと Hash#[] の速い道の当たりに検査が 1 つ増える）。索引の作り直しは 11/21 に合わせた。（§0）
- [P2][M] **`/k/i` `/[s]/i` が Kelvin 記号・長い s に当たらない（user 11/21 直さない）**: `/k/i` `/[s]/i` が Kelvin 記号（U+212A）・長い s（U+017F）に当たらない: 直さない（user 2026-11-21。astrogre は ASCII だけのクラス・リテラルを
  バイトの bitmap で持つ。k / s を含む /i（`/[a-z]/i` も）が UTF-8 で多バイトの確認を通るようになる。直すなら astrogre のベンチで /i を測ってから）。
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
  mspec_shim はこの一覧の constant を未定義時に skip 扱いにする。（§0）
- [P2][S] **`IO#each_line("aa", 1)`（CRuby IO 側の癖）**: `IO#each_line("aa", 1)`: CRuby の IO は複数文字 sep + limit 1 で `["ababa"]`（StringIO は 1 バイトずつで
  koruby と同じ）。CRuby IO 側の癖とみて追わない。`String#each_line` / `#lines` に limit を渡すと
  CRuby は ArgumentError（koruby は受けていた → 直した。block 付き each_line が漏れていたのも直した）。（drop-in 09/26）
- [P2][S] **MatchData の「undefined group name reference」の文言の符号化**: CRuby は名前が default_internal（無ければ external）と同じ符号化なら生の byte でその符号化、違う符号化なら inspect の escape（`\x{82A0}` / `\u3042`）で BINARY。ASCII だけの名前も BINARY。koruby は UTF-8 の生の byte（UTF-16 の名前は先頭の 1 文字で切れる）。test_regexp の test_match_without_regexp（ArgumentError invalid byte sequence）。call site が 8 か所（builtins/regexp.c）。（11/25）
- [P2][S] **小さい入力の `min(n)` / `max(n)` { cmp } の同点の順（Enumerable / Array）**: `(1..10).max(3) { |a, b| (a % 3) <=> (b % 3) }` は CRuby が [8, 2, 5]、koruby が [8, 5, 2]（to_a.sort の順。CRuby は nmin_filter の後に ruby_qsort）。巨大な範囲の道は nmin の移植（11/25）だが、小さい入力は 11/25 の依頼で触っていない。揃えるには同じ移植を全 Enumerable / Array に使い、ruby_qsort の同点の順も合わせる要。（11/25）
- [P2][M] **`/.../n` の historical 警告に位置が無い・Dir.glob の警告の位置**: `/a/n.match("\u3042")` の「historical binary regexp match」は CRuby が呼び出し元の位置を付けるが、koruby は korb_re_check_enc（match の深い所）に link が届かず位置無し（`Warning.warn` の raise は伝わる）。Dir.glob の sys_warning の位置は CRuby が `<internal:dir>:241`（Dir.glob が Ruby）、koruby は呼び元で、合わせない。（11/25、監査 124 の続き）
- [P2][M] **`Float::INFINITY.round(half: :even)` の FloatDomainError は CRuby が "NaN"**: koruby は "Infinity"。-Infinity でも CRuby は "NaN"（half: :up と引数なしは "Infinity"）。親が CRuby 4.0.10 と master で確認した CRuby 側の癖で、合わせない（2026-11-27）。
- [P3][M][推定] **builtin_subclass_hash_eql_caseeq の 7 行目（CRuby のハッシュの種）**: builtin_subclass_hash_eql_caseeq（hand test）の 7 行目 `{M.new([]) => 1}.key?([])` は、CRuby でも `[].hash`（プロセスごとの seed）の
  下位 8 bit が 42 と一致した回だけ true になる（ar_table の hint の一致で eql? が呼ばれる）。10/26 の stress3-76 で CRuby 側が true を出して差になった。
  テストの方を seed に依らない形に直す。（gem 10/26）
- [P3][M][推定] **signal_default_raise_while_blocked が STRESS=3 の 8 並列で違う**: signal_default_raise_while_blocked（hand test）が GC STRESS=3 で 8 本同時に走らせると毎回 CRuby と違う（TERM の rescue が出ない）。10/26 時点の版と 24bee0d6 の両方で同じ。単独では一致する。（gem 10/26）
- [P3][S][推定] **hexapdf の test_type（Module#constants の順）**: 対象外: hexapdf の test_type は CRuby の Module#constants の順（id_table の内部順）に依存して CRuby だけ失敗する。koruby は登録順。（gem 10/26）
- [P3][M][推定] **rake-compiler の extensiontask_spec（DLEXT）**: rake-compiler の extensiontask_spec（14）: koruby の `RbConfig::CONFIG["DLEXT"]` は C 拡張を区別するための "kompat.so"。spec は
  DLEXT から名前を作り、lib は linux で "so" を決め打ちする。（w18 / corpus131 10/24）
- [P3][S][推定] **memory_profiler（erb / strscan が Ruby）**: memory_profiler（5 ファイル）: 割り当ての追跡は動くが、koruby の erb / strscan が Ruby で書かれているので集計の行が CRuby と違う。（w18 / corpus131 10/24）
- [P3][M][推定] **covered / ruby-coverage（rb_add_event_hook2 と ISeq）**: covered 0.30（multipart-post の spec_helper）: 連れてくる ruby-coverage は rb_add_event_hook2 の raw 引数と ISeq を直接使う C 拡張。（w18 / corpus131 10/24）
- [P3][L][推定] **CRuby だけが落ちるもの（mocha の ENV.stubs、geocoder ほか）**: CRuby だけが落ちるもの: airbrussh console_test・capistrano の 2 本（mocha の `ENV.stubs` が Ractor::IsolationError）、geocoder の pelias、
  rspec-retry、rspec-mocks の receive_spec の 1 例（`respond_to?` を stub したときの再帰）、oj の test_object の 2 errors、
  irb の test_raise_exception・test_option・test_workspace（子の ruby で `require "prism"` が LoadError。test-unit-ruby-core の
  assert_in_out_err は子を既定で --disable=gems で起こし、この CRuby master の install は lib/ruby/4.1.0+6/ に prism.rb を
  持たない。`ruby --disable-gems -e 'require "prism"'` も LoadError。koruby は自前の prism を読む。ハーネスの非対称、10/28）、
  graphql（w14）の ractor_shareable_spec（CRuby master が context.rb:98 で `[BUG] rb_objspace_reachable_objects_from_local:
  set is owned by another Ractor`、10/28）、actionpack（w18）の render_template_test の
  test_rendering_a_template_with_error_properly_excerts_the_code（CRuby は "500 error fixture" を返す。原因は未確認、10/28）、
  rspec-benchmark の perform_linear_spec の 1 例（時間を測る。10/28 の 1 回だけ CRuby が落ちた）。（w18 / corpus131 10/24）
- [P3][S][推定] **両側で揺れるもの（activerecord の timestamp_test）**: 両側で揺れるもの: activerecord の timestamp_test の assertions の数（85 / 86 が CRuby・koruby のどちらにも出る、10/28）。（w18 / corpus131 10/24）
- [P3][S][推定] **CRuby だけが skip するもの（minitest-power_assert）**: CRuby だけが skip するもの: minitest-power_assert の test_power_assert_failed。ファイルを通しで走らせると CRuby の power_assert の
  メッセージに `.class` の値（String / Array）が出ず、test が `skip if RUBY_VERSION >= '3.4'`（power_assert issue #53）に入る。
  単独で走らせると CRuby も全部出す。koruby はどちらでも全部出すので skip せず、数が 16 / 22 assertions・1 skip で食い違う（10/27）。（w18 / corpus131 10/24）
- [P3][M][推定] **STRESS の gate で一度だけの builtin_subclass_hash_eql_caseeq の不一致**: STRESS の gate（g1021k）で一度だけ: builtin_subclass_hash_eql_caseeq が 7 行違い（同じ binary の STRESS 全体 4 回・単独 20 回・
  パス長を変えた 18 回では再現しない、10/21）。dir_glob_enc_1019 の WHOLE_CRASH は BARUBY_GC_STRESS=1 で毎回再現し、直した（done）。
  間隔の短い STRESS（=1〜8）を hand テストに一通り当てると、64 では隠れる取りこぼしが出る。（10/20）
- [P3][M][推定] **test_time_tz の test_america_managua が不安定（両方で）**: test_time_tz の test_america_managua が不安定（10/19 HEAD で 3 回中 1 回 `Time.local(1993,1,1)` が -0600 になる）。
  以前の binary で出るかは未確認。（test/ruby 10/17〜）
- [P3][M][推定] **crash_report_1022.rb の ABRT の 2 行がまれに落ちる（STRESS の gate）**: t/hand/crash_report_1022.rb の 9・10 行目（ほかのプロセスから送った SIGABRT の crash report の「[BUG] Aborted」と「sent by pid」）が、STRESS 64 の gate で 40 回に 2 回ほど false になる（gate30 は stress 64 MAJOR、gate40 は stress 64）。手で STRESS 64 + PURGE を 8 回流すと 8 回とも通る。gate42（stress 64 MAJOR + NODE_GC）でも 3 回目。単独 12 回・6 本並列 ×4 でも再現しない。harness は試験ごとの出力を残さないので、落ちた回の abrt.log の中身は不明。読んで分かったこと: korb_crash_handler はシグナルの中で fopen（malloc）と fprintf を呼ぶ（async-signal-safe でない。本体が malloc の最中なら止まりうるが、それなら false ではなく時間切れになるはず）。次に落ちたら出力を残すよう、試験を一時的に abrt.log の中身を p する形にして調べる。（11/22） 11/23 の gate76 でも sp3 の stress 17 で 1 回（試験には失敗時に abrt.log の頭を p する行が入ったが、gate の出力に試験ごとの出力が残らないので中身は見られず）。手元の STRESS 17 では 8 回とも通る。 11/24 の gate78 でも sp3 の stress 64 MAJOR + NODE_GC で 1 回（sp3 で続けて 2 回、どちらも pp / warn の変更とは無関係な場所）。 gate の RUN_SPECS_KEEP_FAIL が残した出力（sp3 の ~/ruby/var/kz/gate_sp3/gate76/keep_s17、gate78/keep_s64…）は 2 回とも 8 行で終わっていた: 時間切れ（harness は :timeout として別扱い）ではなく、ABRT の節でスクリプトが例外で終わった（stderr は捨てられている）。sp3 で単独 60 回・8 並列 80 回では再現せず。11/24 に試験を、ABRT の節の例外・io.gets の値・$?・dir の中身を p する形にした（成功時の出力は同じ）。次に落ちたら keep_* の .out を見る。 11/24 gate83（stress 7）で残った出力で ENOENT・子は core dumped と分かり、ハンドラを async-signal-safe にした（done.md）。以後の gate で出ないかを見て、出なければこの項目を消す。 → 11/24 gate102（sp3、素の make test、gate84〜101 の 18 回は出なかった）でまた出た: 子は SIGABRT で core dumped、abrt.log は無い（ENOENT）。async-signal-safe にしても消えないので、ハンドラが走る前に ABRT が届く（puts の後・sleep に入る前に、ハンドラの登録がまだ／別の場所で SIG_DFL に戻している）か、ハンドラの中で再び ABRT が出ている疑い。ハンドラは最後に raise(sig) で既定の動作に戻すので「SIGABRT で core dumped」はハンドラを通った普通の終わり方でもあり、その場合は korb_crash_open の open が失敗して報告が stderr に出た（試験は stderr を捨てていた）ことになる。11/24 に試験の子の stderr を abrt.err に受け、失敗時だけその頭も p するようにした（成功時の出力は同じ）: 次に落ちたら「ハンドラが走らなかった」か「open に失敗した」かが分かる。
- [P3][M][推定] **thread_time_quantum.rb はロード平均 30 以上で落ちる**: t/hand/thread_time_quantum.rb はロード平均 30 以上で落ちる（子スレッドが :main2 より先に走る）。10/16 の binary でも
  同じなので負荷による偽の失敗。make test が落ちたら負荷を見てから単独で再実行する。（test/ruby 10/17〜）
- [P3][M][推定] **dup_bulk_copy の STRESS での食い違いも CRuby 側の揺れ**: （10/29）t/hand/dup_bulk_copy.rb の 16・37 行目（挿入後に変えた配列キーの dup）が mark_gen_inc の STRESS で食い違ったのも
  CRuby 側の 1/256 の揺れ（CRuby 単独 1,024 回中 8 回が [:v, :v, :v]）。64 個のキーで「ほぼ見つからない」を見る形にした。（test/ruby 10/17〜）
- [P3][M][推定] **hash_hints_after_compact の一度だけの不一致**: 一度だけの不一致: 2026-10-18 の make test（gate60、JOBS=12）で t/hand/hash_hints_after_compact.rb の 31 行目
  （delete_if の後の配列キー検索）が CRuby と違った。単独・並列 16 で計 340 回、STRESS+PURGE 2 回は全部一致で再現せず。
  ハッシュのキーヒントか移動 GC のタイミング依存を疑う（未確認）。再発したら出力を保存する。
  → 11/23 撤回: 再発（gate51）で原因は CRuby 側と分かった。31 行目は delete_if ではなく、挿入後に書き換えたキー `h[a]` を
  shift の後に引く値で、CRuby 自身が 2000 回中 10 回 1 を返す（koruby は 300 回中 300 回 nil）。期待値（CRuby の出力）が揺れていた。
  試験からその値を外した（done.md 11/23）。dup_bulk_copy と同じ型。
  同じ型の一度きりの不一致: 2026-10-18 の make test（並列 16）で t/hand/hash_mutated_key.rb の 6 行目（要素を足した配列キーの
  検索は nil のはず）。単独 5 回は一致。どちらも「中身が変わったキー」なので同じ根の可能性（未確認）。（test/ruby 10/17〜）
- [P3][S][推定] **CRuby の zlib が SEGV する（報告候補、未報告）**: **CRuby の zlib が SEGV する（報告候補、未報告）**（2026-09-30）: `z = Zlib::Deflate.new(9); z.deflate("x"); z.params(9, 0)` で
  CRuby 4.1.0dev（910741083c）が ext/zlib/zlib.c:1948 rb_deflate_params の RSTRING_LEN(nil) で落ちる（#deflate が出力
  バッファを手放した後）。level を変えると同じ経路で Zlib::StreamError（koruby はこちらだけ真似た）。（Track A 09/29〜）
- [P3][L][推定] **test/ruby の E（メッセージ無し）の中身（11/25 に単独で流して確認、いずれも Timeout）**: test_alias の test_alias_memory_leak（assert_no_memory_leak の 10 秒）、test_weakkeymap の test_clear_bug_20691（11/25 に WeakKeyMap を C の表にして 0.30 µs / 件になり通る（done.md）。以前は `WeakKeyMap#[]=` が 1 件 11 µs で 100 万件 11 秒、CRuby は 0.15 µs。prelude の Ruby 実装の定数倍で、直すなら C に持つ設計）、test_require の test_loading_fifo_*（FIFO を load して threading で raise / fd 数制限。IO の設計）。




## 既知の失敗の仕分け（11/28）

基準線 `KNOWN_FAIL.koruby`（229 ファイル / 6,177 行）を原因で仕分けた（調査のみ）。方法・表・確かめていないことは `~/ruby/src/trials/2026-11-28-koruby-known-fail-triage/README.md`。失敗は saruby 側が足したテスト（SARUBY_ADDED、327 本）に偏る（224 / 229 ファイル）。戻る行数は推定（実測は注記）で、位置比較なので 1 か所の差で以降がずれる分を含む。上位 25 ファイル（3,574 行）は diff を読み、残り 204 ファイル（2,603 行）は最初の差の 1 行だけ。

- [P2][M] **codepoint 範囲外の RangeError 文言と 1 バイト扱い（約 524 行 → 11/28 kf-1 で文言を直し、int_chr 42 → 0、enc_chr_econv 86 → 35、stringio_ungetc 396 → 271）**: Integer#chr(enc) は rb_enc_uint_chr の 2 種の文言（"invalid codepoint 0x.. in ENC" と "N out of char range"）を Onigmo の code_to_mbclen の上限で使い分ける形に直した（korb_chr_too_big: UTF-8 系は 0x10FFFF 超（0xFFFFFFFE / F は invalid）、EUC-JP 系は 0xFFFFFF 超、SJIS / Big5 / EUC-KR / GBK 系は 0xFFFF 超が "out of char range"、UTF-16 / 32 と単バイト系は invalid）。`65.chr(:x)` の TypeError と `chr(1, 2)` の arity も。StringIO#ungetc(Integer) は int 範囲外の文言と、256 以上を string の encoding で chr する形（UTF-8 の `ungetc(0x3042)` が書けた）に。**残り（M）**: (a) StringIO#ungetc の文字化は encoding ごとの code_to_mbclen（Shift_JIS: 256 未満は EncLen==1 の字だけ 1 バイト、256〜0xFFFF は下位バイトが trail なら 2 バイト書く（chr より緩い）、EUC-JP: `(code & 0xffff8080) == 0x8080` なら 2 バイト 等）で、今は chr の検査（精密な mbclen 一致）が厳しすぎて EUC-JP / SJIS / Big5 / GBK / GB18030 / EUC-TW / Emacs-Mule の 271 行が残る。Onigmo の enc/*.c の code_to_mbclen を encoding ごとに移すのが筋。(b) sprintf `%c` も同じ code_to_mbclen（ArgumentError "invalid character" になるか、バイト列を書くか）。(b2) UTF-8 の StringIO で `ungetc(0xE9)` は CRuby が "é"（2 バイト）、koruby は "\xE9"（256 未満は chr の引数なしの 1 バイト）。(c) UTF-16 / 32 の StringIO は getc が 1 バイトしか読まない（`"xy".encode("UTF-16LE")` で ungetc の位置がずれる）。(d) String#<< の同じ文言（"invalid codepoint 0x100 in ISO-8859-1"、単バイト系の 0x80..0xFF の受理、UTF-8 の 0xD800 / 0xFFFFFFFE、EUC-JP 0x110000 が書けてしまう）と Windows-1252 の Encoding::Converter#inspect の大文字小文字（enc_chr_econv の残り 35 行）。
- [P2][M] **巨大な整数引数の検査（約 487 行）**: array_overflow 317・string_overflow 104・misc_overflow 66。bignum を long / int に変換する所で、koruby は "no implicit conversion of Integer into Integer"（本来 RangeError "bignum too big to convert into 'long'"）や "argument too big"、成功する、CRuby は "integer N too big to convert to 'int'" / "((a..b).%(n)) out of range" / "array size too big"。process_misc（"bignum out of range of unsigned long"、43）・cycle_lazy_size（13）も同族と見たが未確認。変換の共通ヘルパを揃えるのが筋。
- [済 11/28 kf-3] IO::Buffer の 128 bit 型（u128 / s128 / U128 / S128）と 8〜64 bit の変換規則（io_buffer_types_1123b 387 → 0、done.md）。IO::Buffer の残り（slices・dump・map・string 計 86 行）は別件（既存「IO::Buffer の resize / free ほか」）。
- [P2][M] **Onigmo の nested repeat 警告（328 行、実測で 324 行戻る）**: regexp_nested_repeat_warn_1125r。`(?:a?)*` などで CRuby は "regular expression has redundant nested repeat operator" / "nested repeat operator '?' and '*' was replaced with '*'" を warn（CRuby の出力から warning 行を除くと koruby との差は 4 行）。既存「正規表現の検査と警告（Onigmo）」と同じ節に足せる。
- [P2][S] **`--disable=a,b`（カンマ区切り）が効かない（最大 298 行 → 11/28 kf-1 で直し、did_you_mean_uncaught は位置で 298 → 161）**: CRuby の ruby_each_words（空白とカンマで分ける）を koruby_apply_feature に足した（warning も語ごと）。`--disable-did_you_mean` は元から効いていた。**残り（M）**: uncaught の LoadError の backtrace に rubygems の `<internal:.../kernel_require.rb>:139:in 'Kernel#require'` の段が出る（CRuby は `s5.rb:1:in 'Kernel#require'` の 1 段）、`ENV.fetch` の KeyError の label が CRuby は `'fetch'`（koruby は `'ENV.fetch'`）。
- [P2][M] **正規表現の `\x{...}` / `\u{...}` の幅広い escape（212 行）**: regexp_wide_escapes 142・wide_escapes2 70。"invalid hex escape" が全パターン（astrogre 側の字句）。
- [P2][M] **BigDecimal の版の差（203 行）**: bigdecimal_conv 88・math_util 57・basic 47・modes 11（既存「saruby の t/hand が見つけた差」の bigdecimal 系）。BigDecimal(Complex) の TypeError で止まる、sqrt の文言（"Negative precision for sqrt"）、** の引数。lib/ruby/bigdecimal.rb を 4.1.3 に上げる作業。
- [P3][S] **zlib の残り（kf-4、11/28: 197 → 4 行）**: (1) zlib_gzip L60: `$_` が呼び手に入らない（lib/ruby/zlib.rb は prelude でないので `$_ = line` が frame-local。CRuby は GzipReader#gets が呼び手の $_ を設定し、nil では変えない）。(2) zlib_stream L4 / L10: Deflate の avail_out（<< の後 1024）と data_type（SYNC_FLUSH 後 0 = BINARY、C の stat が要る）。(3) zlib_checksum L63: Deflate#deflate の arity が CRuby は -1（C 関数）、koruby は -2。直した内容は done.md「2026-11-28 kf-4」。
- [P2][M] **Hash#map / flat_map / collect / select に lambda / method を渡したときの引数の渡し方（183 行、kf-4 では直さず、規則の表を trials に残した）**: 規則は 5 族に分かれる（S: 必須 2 以上の lambda だけ spread、lam2o / lam1r は [k, v] のまま。F: find の lam3 / lam0。P: one? / take_while / drop_while / cycle は lam2 でも ArgumentError given 1。M: Hash / Array#minmax_by がブロックを 2 回呼ぶ（builtins/array_int_ext.c korb_hash_minmax_by、array_enum.c korb_ary_minmax_by）。R: Hash#reduce の (memo, [k, v])）。表と直す場所: trials/2026-11-28-koruby-hash-lambda-arity/README.md。spread の判定は Hash の block yield の入口（korb_hash_pair_lambda_check / korb_entry_params_cnt / korb_yseq）で速い側に触れるので、lead の判断を待つ。
- [P2][S] **strftime の幅が 2^31 近いと Errno::ERANGE（150 行 → 11/28 kf-1 で直し、compat_shift_strftime は 150 → 4）**: CRuby の書式の文法（幅が INT_MAX 超なら幅ではなく literal、`%%` の後の数字は literal、`%:Nz` の colon は z の直前だけ、`-` の幅は FMT / FILL_PADDING では 0 扱いで %c %x %X %D %F %T %R %r %v %+ と %N %L %z だけが幅を使う）に合わせて、ERANGE の事前検査の走査を書き直した。`%-5000c` は幅まで埋める。**残り 4 行**: `0.pow(b, 0)` が CRuby は 0 を返す（koruby は ZeroDivisionError）、`1 << 2**64` の NoMemoryError（koruby は RangeError "shift width too big"）。
- 続く候補（上の 10 に入らなかった。戻る行数は 116 以下）: Encoding.default_external が LC_ALL=C に従わない（locale_enc 116。実測: LANG 未設定で koruby は UTF-8、CRuby は US-ASCII）[M]、StringIO.new(nil)（stringio_port 75、S）、TracePoint.stat（tracepoint_events 63、S）、`$,` を設定したときの警告（array_1124c 57 行中 27 行は実測で戻る、S）、Enumerator#size の再計算（enum_size 103、既存「ブロックなしの Array#reverse_each…」と同根の可能性）、Addrinfo（socket_addrinfo 103、既存）。設計・対象外に近いもの: backtrace の段（bt_* と opt_aref 計約 270 行）、基本演算の再定義（redef 系 9 本 183 行、速い道に guard を足さない方針との衝突）、Ractor の分離（約 140 行）、GC.stat_heap（79、対象外）。

## カバレッジのテストで見つかった差（2026-11-28）

- [P3][S] cov_builtins_1128.rb:bytesplice_argc（出力 102 行）: `String#bytesplice` の引数個数エラーの文言。CRuby は "expected 2..5"、koruby は "expected 2, 3, or 5"。
- [P3][S] cov_builtins_1128.rb:bitref_err（出力 108 行）: `5["a"]` の TypeError の文言。CRuby は "no implicit conversion of String into Integer"、koruby は "no implicit conversion into Integer"（型名が抜ける）。
- [P3][S] cov_builtins_1128.rb:time_utc_err（出力 188 行）: 引数なしの `Time.utc` が、CRuby は ArgumentError（"wrong number of arguments (given 0, expected 1..8)"）、koruby は 1970-01-01 00:00:00 UTC を返す。
- [P3][S] cov_builtins_1128.rb:str_tr_err（出力 238 行）: `String#tr` の逆順の範囲のエラーの文言。CRuby は "invalid range \"c-a\" in string transliteration"、koruby は範囲を出さない（agent の報告から漏れていた 4 件目、lead が sp3 の出力で確認）。
- [P3][S] cov_builtins3_1128.rb:sysseek_bad（出力 40 行）: `IO#sysseek(-100)` の EINVAL の文言。CRuby は "Invalid argument @ rb_io_sysseek - パス"、koruby は "Invalid argument - sysseek"（pipe_sysseek 270 行も同様に "Illegal seek - sysseek"）。
- [P3][S] cov_builtins3_1128.rb:sysread_neg（出力 46 行）: `IO#sysread(-1)` の ArgumentError の文言。CRuby は "negative length -1 given"、koruby は "negative length"。
- [P3][S] cov_builtins3_1128.rb:foreach_bad（出力 84 行）: `File.foreach(f, 1, 2, 3)` の引数個数エラー。CRuby は "given 4, expected 1..3"、koruby は "given 3, expected 0..2"（path を数えていない）。
- [P3][S] cov_builtins3_1128.rb:realpath_none / stat_none（出力 135・154 行）: ENOENT の `@` 以降の関数名。CRuby は "rb_check_realpath_internal" / "rb_file_s_stat"、koruby は "realpath" / "stat"。
- [P3][S] cov_builtins3_1128.rb:fnmatch5（出力 141 行）: `File.fnmatch("a\\", "a")`（末尾が単独のバックスラッシュ）が CRuby は true、koruby は false。
- [P3][S] cov_builtins3_1128.rb:pipe_pread（出力 271 行）: pipe への `IO#pread` の ESPIPE の文言。CRuby は "Illegal seek"、koruby は "Illegal seek @ pread - "（空のパスが付く）。
- [P3][S] cov_builtins4_1128.rb:enum_feed（出力 122 行）: `[1,2,3].map` の外部列挙で `e.feed(:a)` を next の後に繰り返すと koruby は TypeError "feed value already set"。CRuby は feed した値が map の結果に入り `[:a, :b, :c]`。
- [P3][S] cov_builtins4_1128.rb:enum_with_idx_inspect（出力 129 行）: `[1].each.with_index(1).inspect` が koruby は `#<Enumerator>`、CRuby は `#<Enumerator: #<Enumerator: [1]:each>:with_index(1)>`。
- [P3][S] cov_builtins4_1128.rb:fiber_yield_root（出力 137 行）: root で `Fiber.yield` の FiberError の文言。CRuby "attempt to yield on a not resumed fiber"、koruby "can't yield from root fiber"。
- [P3][S] cov_builtins4_1128.rb:fiber_no_blk（出力 147 行）: `Fiber.new` をブロック無しで呼ぶ ArgumentError の文言。CRuby "tried to create Proc object without a block"、koruby "tried to create a Fiber without a block"。
- [P3][S] cov_builtins4_1128.rb:ie_noblk（出力 258 行）: ブロック無しの `instance_exec` の LocalJumpError の文言。CRuby "no block given"、koruby "no block given (yield)"。
- [P3][S] cov_builtins4_1128.rb:remove_mm（出力 270 行）: 既に undef 済みのメソッドへの `remove_method :x` が koruby は成功して UM を返す。CRuby は NameError "method 'x' not defined in UM"。
- [P3][S] cov_builtins4_1128.rb:const_remove / const_remove_missing（出力 391・392 行）: 無い定数への `remove_const` の NameError の文言。CRuby "constant PC::Y not defined"、koruby "constant Y not defined"（クラス名の接頭辞が無い）。
- [P3][S] cov_builtins5_1128.rb:ib13 / ib14 / ib15（出力 50〜52 行）: 両端 nil の範囲 `5[(nil..nil)]`・`(2**70)[(nil..nil)]`・`0[(nil..nil)]` が、CRuby は ArgumentError "comparison of NilClass with 0 failed: unable to compare with zero"（3 件とも）。koruby は 5・2**70 で "The beginless range for Integer#[] results in infinity"、0 では 0 を返す。
- [P3][S] cov_builtins5_1128.rb:ib27（出力 64 行）: `5["a"]` の TypeError の文言。CRuby "no implicit conversion of String into Integer"、koruby "no implicit conversion into Integer"（型名が無い）。
- [P3][S] cov_builtins5_1128.rb:bs5/bs14/bs21（出力 72・81・88 行）: String#bytesplice の引数検査。個数の文言（"2..5"）、Range でない引数の TypeError "wrong argument type String (expected Range)"（koruby は "no implicit conversion into Integer" / 個数エラー）。
- [P3][S] cov_builtins5_1128.rb:env5〜7（出力 142〜144 行）: ENV.replace(nil) の文言（"of nil"、koruby は "of NilClass"）、setenv の EINVAL の名前の引用（CRuby は引用なし）。
- [P3][S] cov_builtins5_1128.rb:md13（出力 159 行）: MatchData の整数の添字の取り出しに String を渡すと、CRuby は TypeError、koruby は名前付きとして "a" を返す。
- [P3][S] cov_builtins5_1128.rb:an6（出力 177 行）: Array.new(巨大な Bignum) が、CRuby は RangeError "bignum too big to convert into 'long'"、koruby は ArgumentError "array size too big"。
- [P3][S] cov_builtins5_1128.rb:ec2（出力 204 行）: IO#each_char の結果（CRuby 8、koruby 0）。中身は未確認。
- [P3][M] cov_builtins5_1128.rb:ss1〜ss13（出力 208〜220 行）: 読み込みのバッファがある IO への sysseek を、CRuby は IOError "sysseek for buffered IO" にする。koruby は検査せずに seek する。whence に不正な Symbol の文言も違う。
- [P3][S] cov_builtins5_1128.rb:dir5/dir7（出力 229・231 行）: Dir.new(path, encoding: "bogus-enc") を CRuby は ArgumentError にする（koruby は開けて、出力に一時ディレクトリのパスが出る）。Dir.new の引数無しの文言。
- [P3][S] cov_builtins5_1128.rb:tn4/tn35（出力 328・359 行）: Time.new の引数（tn4 は値が違う 30 と 1、tn35 は 8 個の引数を CRuby は ArgumentError、koruby は受けて "+000007" を作る）。
- [P3][S] cov_builtins5_1128.rb:cg24（出力 402 行）: const_get / const_defined? の真偽が違う（CRuby false、koruby true）。どの形かは未確認。
- 注: 上の 9 件は agent の報告から漏れていた（dev_sp3 は「不一致 30」、agent は 4 行だけ拾った）。lead が sp3 の出力の diff で確認して足した（2026-11-28）。
- [P3][S] cov_builtins6_1128.rb:binread_off_neg（出力 195 行）: File.binread(path, 1, -1) の Errno::EINVAL の文言が違う。CRuby は "Invalid argument @ rb_io_seek - <path>"、koruby は末尾の path が空（"... @ rb_io_seek - "）。
- [P3][S] cov_syntax7_1128.rb:g13（出力 180 行）: `$-i = 1` が CRuby は TypeError（no implicit conversion of Integer into String）、koruby は代入が通って 1。
- [P3][S] cov_syntax7_1128.rb:g16, g17（出力 183〜184 行）: `$DEBUG = 1` の読み戻しが CRuby は 1、koruby は true。`$* = 1` が CRuby は NameError（$* is a read-only variable）、koruby は代入が通って 1。
- [P3][S] cov_syntax7_1128.rb:f20（出力 220 行）: `for i in (1..3).each_slice(2); end` の値が CRuby は 1..3（each の戻り）、koruby は Enumerator 自身。
- [P3][S] cov_mixed8_1128.rb:rnd_big, rnd_big2（出力 116〜117 行）: `Random#rand(-(2**70))`（負の Bignum）の ArgumentError の文言が CRuby は "invalid argument - -1180591620717411303424"（値）、koruby は "invalid argument - a negative Integer"。
- [P3][S] cov_mixed9_1128.rb:eo_feed（出力 157 行）: `e = [1,2].map; e.next; e.feed(:a); e.next; e.feed(:b)` の 2 回目の feed が koruby は TypeError "feed value already set"、CRuby は通って結果 [:a, :b]（next が feed 値を消費したのを数えていない）。
- [P3][S] cov_mixed9_1128.rb:eo_inspect（出力 159 行）: `[1].each.with_index(1).inspect` が CRuby は "#<Enumerator: #<Enumerator: [1]:each>:with_index(1)>"、koruby は "#<Enumerator>"。
- [P3][S] cov_mixed9_1128.rb:case_wide_opt4, case_wide_dup（出力 198, 205 行）: `"ß".upcase(:fold)` の ArgumentError の文言が CRuby は "option :fold only allowed for downcasing"、koruby は "invalid option"。`"a".upcase(:turkic, :ascii)` が CRuby は "invalid second option"、koruby は "invalid option"。
- [P3][S] cov_mixed9_1128.rb:k_instance_exec_none（出力 326 行）: `1.instance_exec`（ブロック無し）の LocalJumpError の文言が CRuby は "no block given"、koruby は "no block given (yield)"。
- [P3][S] cov_mixed9_1128.rb:k_remove_const（出力 370 行）: `Class.new{}.send(:remove_const, :Q9)`（無い定数）の NameError の文言が CRuby は "constant #<Class:0x…>::Q9 not defined"、koruby は "constant Q9 not defined"（クラス修飾が無い）。
- [P3][S] cov_mixed10_1128.rb:ia_float, ia_nil（出力 22, 23 行）: `md.integer_at(1.5)` / `md.integer_at(nil)` の IndexError の文言が CRuby は "undefined group name reference: 1.5" / ": "（値そのもの）、koruby は "…: Float" / "…: nil"（クラス名。コードのコメントに既知）。
- [P3][S] cov_mixed10_1128.rb:ia_str（出力 37, 38, 43 行）: `/(.*)/.match("+7").integer_at(1, 2)`（基数 2 で 7 は数字でない）が CRuby は 0、koruby は nil。`" 9"` も同様。`"- 1"` は基数によらず CRuby は 0、koruby は nil（korb_md_int_parsable が「先頭が数字でない」を nil にするが、CRuby は String#to_i の 0 を返す）。
- [P3][S] cov_mixed10_1128.rb:ar_nil_file（出力 72 行）: `autoload_relative(:C, nil)` の TypeError の文言が CRuby は "no implicit conversion of nil into String"、koruby は "…of NilClass into String"。
- [P3][S] cov_mixed10_1128.rb:rp_file_sub_missing, rp_file_x, rp_file_x_dd, rp_missing, rp_realdirpath（出力 130〜132, 136, 138 行）: File.realpath の "file/.." まわり。`realpath(f + "/../nope")` は CRuby が ENOENT（"…@ realpath_rec - <dir>/nope"）、koruby は ENOTDIR（"… @ realpath - <dir>/f.txt/../nope"）。`realpath(f + "/x/..")` は CRuby が ENOTDIR、koruby は成功して f.txt を返す。`realdirpath(f + "/../s/new")` は CRuby が成功、koruby は ENOTDIR。存在しない path のエラー文言の関数名部分も CRuby は rb_check_realpath_internal、koruby は realpath。
- [P3][S] cov_mixed11_1128.rb:tu_year_nil（出力 56 行）: `Time.utc(nil)` の TypeError の文言が CRuby は "no implicit conversion of nil into Integer"、koruby は "no implicit conversion from nil to integer"。
- [P3][S] cov_mixed11_1128.rb:tu_year_too_big（出力 59 行）: `Time.utc(2**200).year` が CRuby は 2**200 をそのまま返す、koruby は RangeError "year too big"（年を __int128 に収めている）。
- [P3][S] cov_mixed11_1128.rb:tu_toint_float（出力 75 行）: `Time.utc(2000, obj)` で `obj.to_int` が Float を返すと、CRuby は TypeError "can't convert ToIntFloat into Integer (ToIntFloat#to_int gives Float)"、koruby は 7 に切り捨てて通す。
- [P3][S] cov_mixed11_1128.rb:ev_noargs（出力 96 行）: `send(:eval)` の ArgumentError が CRuby は "expected 1..4"、koruby は "expected 1..3"。
- [P3][S] cov_mixed11_1128.rb:ev_to_str_nil, ev_file_to_str_nil（出力 99, 109 行）: `to_str` が nil を返す object を eval の source / filename に渡すと、CRuby は "can't convert X into String (X#to_str gives nil)"、koruby は "no implicit conversion of X into String"。
- [P3][S] cov_mixed11_1128.rb:ev_bad_binding, ev_proc_binding（出力 101, 102 行）: `eval("1", 5)` / `eval("1", proc {})` の TypeError が CRuby は "wrong argument type Integer (expected binding)" / "proc (expected binding)"、koruby は "Integer (expected Binding)" / "Proc (expected Binding)"（大文字小文字と型名）。
- [P3][S] cov_mixed11_1128.rb:ev_line_nil（出力 113 行）: `eval("__LINE__", nil, "f.rb", nil)` が CRuby は TypeError "no implicit conversion of nil into Integer"、koruby は nil を既定の 1 として通す。
- [P3][S] cov_mixed11_1128.rb:rp_missing, rp_dirpath_missing_dir（出力 127, 129 行）: File.realpath / realdirpath の ENOENT の文言が CRuby は "@ rb_check_realpath_internal - /nonexistent_cov11/x" / "@ realpath_rec - /nonexistent_cov11"（realdirpath は存在しない最後でなく途中の dir のパス）、koruby は両方 "@ realpath - <渡したパス>"。
- [P3][S] cov_mixed11_1128.rb:new_module（出力 150 行）: `Module.new.new` の NoMethodError の文言が CRuby は "undefined method 'new' for module #<Module:0x…>"、koruby は "for module "（無名 module の名前が空）。
- [P3][S] cov_prelude12_1128.rb:sio pos= nil, e take nil（出力 7, 118 行）: nil を整数に変換する TypeError の文言が CRuby は "no implicit conversion of nil into Integer"、koruby の StringIO#pos= と Enumerable#take は "of NilClass into Integer"。
- [P3][S] cov_prelude12_1128.rb:sio bom pos nonzero（出力 40 行）: pos=1 のとき set_encoding_by_bom の後の pos が CRuby は 3（BOM を読み飛ばす）、koruby は 1（pos が 0 のときだけ飛ばす）。
- [P3][S] cov_prelude12_1128.rb:sio each_line chomp（出力 65 行）: `each_line("", chomp: true)`（段落モード）が CRuby は ["a", "b\n"]、koruby は ["a\n\n", "b\n"]（chomp が効かない）。
- [P3][S] cov_prelude12_1128.rb:e slice_before both, e slice_after both（出力 82, 89 行）: パターンとブロックを両方渡したときの ArgumentError の文言が違う。CRuby は slice_before が "wrong number of arguments (given 1, expected 0)"、slice_after が "both pattern and block are given"。koruby は両方 "(given 1, expected 1)"。
- [P3][S] cov_prelude12_1128.rb:e minmax_by cmp fail（出力 96 行）: Integer と String を比べて失敗したときの文言が CRuby は "comparison of Integer with String failed: comparator returned nil"、koruby は "comparison of String with 1 failed: ..."（引数の順と表記が違う）。
- [P3][S] cov_prelude12_1128.rb:m minmax_by, m reverse_each（出力 98, 110 行）: each が引数なしの `yield` をするとき、CRuby は minmax_by / reverse_each の要素を nil、koruby は minmax_by が [1, 2] を最小に、reverse_each が [] を渡す（0 個の yield を nil でなく空配列として扱う）。
- [P3][S] cov_prelude12_1128.rb:lazy slice_before none, lazy slice_after both（出力 128, 129 行）: Lazy#slice_before / slice_after の引数検査が無く、CRuby は ArgumentError（"given 0, expected 1" / "both pattern and block are given"）、koruby は Lazy を返す。
- [P3][S] cov_prelude12_1128.rb:lazy tap_each size（出力 140 行）: `(1..3).lazy.tap_each { }.size` が CRuby は nil、koruby は 3。
- [P3][S] cov_prelude13_1128.rb:t_floor_f, t_ceil_nil, t_ceil_str（出力 5, 8, 9 行）: Time#floor(2.7) は CRuby が 2 桁（120000000）、koruby は丸めない（123130155）。ceil(nil) は CRuby が TypeError ではなく 0 桁扱い、koruby は NoMethodError「'<' for nil」。ceil("1") は CRuby が TypeError、koruby は ArgumentError。
- [P3][S] cov_prelude13_1128.rb:h_r2k_bad2, mod_autoload_nil（出力 35, 384 行）: TypeError の文言で nil を CRuby は "nil"、koruby は "NilClass"（Hash.ruby2_keywords_hash(nil)、autoload(:X, nil)）。
- [P3][S] cov_prelude13_1128.rb:pc_curry_vl_bad（出力 48 行）: `->(a, b = 1) {}.curry(3)` の文言が CRuby は "expected 1..2"、koruby は "expected 1"。
- [P3][S] cov_prelude13_1128.rb:n_clone_fz_bad, n_to_c（出力 95, 112 行）: Numeric#clone(freeze: 1) は CRuby が ArgumentError「unexpected value for freeze: Integer」、koruby は通る。Numeric#to_c（user 定義 Numeric）が koruby に無い（NoMethodError）。
- [P3][S] cov_prelude13_1128.rb:ex_cause, ex_cause_bottom（出力 217, 218 行）: cause がある例外の full_message の本文が、CRuby は outer / inner の順で「message + backtrace 行」を各 2 回含み（scan で outer 2, inner 2）、koruby は outer 1 回・inner 2 回で形が違う。
- [P3][S] cov_prelude13_1128.rb:ex_exception, ex_exception_argc, ex_exception_cls, ex_new_argc, ex_system_exit_bad（出力 225-227, 236, 239 行）: Exception#exception(e)（引数が自分）は CRuby が self を返し、koruby は別物。Exception#exception(1, 2)・Exception.exception(1, 2)・RuntimeError.new(1, 2)・SystemExit.new(1, 2, 3) の引数個数検査が無く、CRuby は ArgumentError（given 2, expected 0..1）、koruby は例外を返す。
- [P3][S] cov_prelude13_1128.rb:ex_name_lv（出力 264 行）: NameError.new("m").local_variables が CRuby は呼び出し元の局所変数、koruby は []。
- [P3][S] cov_prelude13_1128.rb:ex_syserr_big2, ex_errno_bad（出力 281, 283 行）: SystemCallError.new(2**70) は CRuby が TypeError、koruby は「unknown error」。Errno::ENOENT.new(1, 2, 3) は CRuby が ArgumentError（given 3, expected 0..2）、koruby は TypeError。
- [P3][S] cov_prelude13_1128.rb:mod_refinement_import, mod_refinement_import_bi（出力 360, 363 行）: import_methods の C 定義メソッドの拒否で、どのメソッド名を先に報告するかが CRuby（between? / instance_variables_to_inspect）と koruby（< / require_relative）で違う（メソッドの列挙順）。
- [P3][S] cov_prelude13_1128.rb:mod_autoload_p_bad, mod_autoload_p_lower（出力 376, 377 行）: autoload?(1) は CRuby が TypeError「1 is not a symbol nor a string」、koruby は NoMethodError（to_str）。autoload?(:lower) は CRuby が nil、koruby は NameError。
- [P3][S] cov_prelude13_1128.rb:mod_clone_arg, mod_dup_bi（出力 400, 414 行）: Class#clone(1) は CRuby が ArgumentError、koruby は通る。Integer.dup.new は CRuby が NoMethodError（new が undef）、koruby は new できる。
- [P3][S] cov_prelude13_1128.rb:set_divide2, set_divide_cycle, set_replace_self（出力 445, 452, 454 行）: arity 2 の Set#divide の各部分集合の要素順が CRuby は [1, 2]、koruby は [2, 1]（[3, 2, 1] vs [1, 2, 3]）。（Set#replace(self) は下の [P2] に分けた）
- [P2][S] **`s.replace(s)` で Set が空になる**（データを壊す）: CRuby は [1, 2] のまま、koruby は空（自分を clear してから読む）。cov_prelude13_1128.rb:set_replace_self（出力 454 行）。lead 11/28 に P3 から分けた。
- [P3][S] cov_branch14_1128.rb:f47, f60（出力 47, 60 行）: format の番号混在の文言。`"%d %*2$d"` は CRuby が "numbered(2) after unnumbered(1)"、koruby は "unnumbered(2) mixed with numbered"。`"%1$*2$.*3$4$d"` は CRuby が "value given twice - 4$"、koruby は "malformed format string - %4"。
- [P3][S] cov_branch14_1128.rb:f96（出力 94 行）: `to_s` が String 以外を返すオブジェクトを `format("%s", o)` に渡すと、CRuby は `#<Object:...>`（any_to_s）、koruby は返った値の to_s（"1"）。
- [P3][S] cov_branch14_1128.rb:p66, p77, p78（出力 192, 203, 204 行）: `[1].pack("%")` の文言が違う（CRuby "% is not supported"、koruby "unknown pack directive '%' in '%'"）。`pack(..., buffer: "ab".b)` の `@1` は CRuby が buffer の先頭からの位置（"a\x02"）、koruby は buffer の後ろからの位置（"ab\x01\x02"）。`"C X2"` は CRuby が buffer を削って "a"、koruby は ArgumentError。
- [P3][S] cov_branch14_1128.rb:u84（出力 306 行）: `"abc".unpack("a*", "x")` は CRuby が引数の数の ArgumentError、koruby は第 2 引数を無視して通る。
- [P3][S] cov_branch14_1128.rb:c06（出力 327 行）: `Object#clone(1)`（位置引数）は CRuby が ArgumentError（given 1, expected 0）、koruby は通る（c06 の Class#clone と同じ型の差が、Object#clone にもある）。
- [P3][S] cov_branch14_1128.rb:m43, m44（出力 454, 455 行）: `define_method` / `define_singleton_method` のブロックの Method#inspect は、CRuby が引数 `(a, b)` / `(x, y=...)` を出し、koruby は `(*)`。
- [P3][S] cov_branch14_1128.rb:c81, m38 は差が出たがパス・アドレスが出るのでテストから外した: `Thread.current.dup` は CRuby が TypeError（allocator undefined for Thread）、koruby は Thread を返す。Kernel#then の Method#inspect は CRuby が `<internal:kernel>:111` を付け、koruby は付けない。
- [P3][S] cov_branch15_1128.rb:fiber_noblk, myfib_noblk（出力 13, 138 行）: `Fiber.new`（send 経由）を block なしで呼ぶと、CRuby のメッセージは "tried to create Proc object without a block"、koruby は "tried to create a Fiber without a block"。
- [P3][S] cov_branch15_1128.rb:data_str_kw_bad（出力 62 行）: `D1.new("x" => 1, "q" => 2)`（y が足りず q が余る）は、CRuby が "missing keyword: :y" を先に、koruby は "unknown keyword: \"q\"" を出す。
- [P3][S] cov_branch15_1128.rb:ary_new_big, ary_new_nbig（出力 75, 76 行）: `Array.new(2**70)` / `Array.new(-(2**70))` は CRuby が RangeError（bignum too big to convert into 'long'）、koruby は ArgumentError（array size too big / negative array size）。
- [P3][S] cov_branch15_1128.rb:set_new_to_a, str_new_two（出力 106, 113 行）: `Set.new(obj)`（each も each_entry も無く to_a だけ持つ）は CRuby が ArgumentError（value must be enumerable）、koruby は to_a で作る。`String.new("x", "y")` は CRuby が ArgumentError（given 2, expected 0..1）、koruby は "x" を返す。
- [P3][S] cov_branch15_1128.rb:myfibI, myfibI_bad（出力 139, 140 行）: `class F < Fiber; def initialize(*a, **k, &b) = (@z = a; super(**k, &b))` に `F.new(9, storage: h) { }` を渡すと、CRuby は initialize に引数を渡して動く（storage が hash でなければ TypeError）。koruby は "wrong number of arguments (given 1, expected 0)"（Fiber 派生の new が positional を捨てずに別の所で数えている）。
- [P3][S] cov_branch15_1128.rb:c_inh_sing, c_sing_method, c_sing_method_miss（出力 161, 162, 164 行）: `class << self` の中（または singleton のメソッド）で、継承した定数 / 無い定数を読んだときの NameError の文言が違う。CRuby は "uninitialized constant #<Class:CA::Derived>::BV"、koruby は "uninitialized constant CA::Derived::BV"。
- [P3][S] cov_branch15_1128.rb:ev_inst_eval_miss, ev_nested_inst（出力 197, 200 行）: `obj.instance_eval("NoSuchC1")` の NameError は CRuby が "uninitialized constant EvC::NoSuchC1"（receiver の class 名付き）、koruby は "uninitialized constant NoSuchC1"。
- [P3][S] cov_branch15_1128.rb（テストから外した）: `deprecate_constant` した top-level 定数（Object.deprecate_constant(:X)）を `eval("X")` で読むと、CRuby は読むたびに "constant ::X is deprecated" を警告（Warning.warn 経由）、koruby は警告しない。`Array.new(0) { }` は koruby だけ "given block not used" を警告し、CRuby は警告しない。`Array.new(2**40)` は CRuby が NoMemoryError、koruby が ArgumentError（array size too big）で、環境依存なので外した。
- [P3][S] cov_branch16_1128.rb:rs to_int, rs to_int rais, rs to_int noblk, rs coerce noblk（出力 69, 73, 76, 77 行）: `Range#step` の step が `to_int` だけを持つ object のとき、CRuby は TypeError（"ToI can't be coerced into Integer"）、koruby は #to_int を呼んで走る（to_int が raise すればそれが出る）。`(1..9).step(coerce だけの object)` を block 無しで呼ぶと CRuby は Enumerator、koruby は ArithmeticSequence。
- [P3][S] cov_branch16_1128.rb:sf %10+, sf %-10+（218, 219 行）: strftime の `%10+` / `%-10+` を CRuby は書式のまま返す（"%10+"）、koruby は `+` を展開して幅で詰める。
- [P3][S] cov_branch16_1128.rb:sf nonstr, sf nil（308, 309 行）: `strftime(1)` / `strftime(nil)` の TypeError の文言が違う。CRuby "no implicit conversion of Integer into String"、koruby "no implicit conversion into String"。
- [P3][S] cov_branch16_1128.rb:sf zone u bin, sf zone u asc2（378, 379 行）: zone の #abbr が非 ASCII のとき、結果の encoding が違う（CRuby は format が ISO-8859-1 で非 ASCII なら不正な UTF-8、ASCII のみの format は ISO-8859-1。koruby は逆）。
- [P3][S] cov_branch16_1128.rb:ml str neg len, ml I array, ml array neg, ml hash neg, ml hash huge, ml obj notclass, ml obj badname, ml str noenc, ml bignum badsign（415, 433, 456, 471, 472, 494, 500, 532, 566 行）: 壊れた Marshal データの扱いが違う。CRuby は負の長さを ArgumentError（"negative string size (or size too big)" / "negative length"）、`I` の中身が array なら "[] is not enc_capable"、巨大 hash は NoMemoryError、Kernel を `o` の class にすると "Kernel does not refer to class"、不正な ivar 名で "dump format error for symbol"、未知の encoding 名は無視して BINARY、不正な Bignum 符号は "invalid Bignum sign"。koruby は [] / {} を返す、"marshal data too short"、TypeError、NoMethodError、ArgumentError、0 を返すなど。
- [P3][S] cov_branch16_1128.rb:ml depth deep, ml depth hash, ml dump depth（608, 610, 612 行）: 深さ 5000 の入れ子 Array / Hash の Marshal.load と深さ 20000 の dump は CRuby は通る、koruby は SystemStackError。
- [P3][S] cov_branch16_1128.rb:ml to_str（631 行）: `Marshal.load(obj)` で obj が #to_str だけを持つとき、CRuby は to_str の文字列を読む、koruby は NoMethodError（bytesize）。
- [P3][S] cov_branch16_1128.rb:pm dk nil kw（752 行）: `in {a:, **nil}` で #deconstruct_keys に渡る引数が違う。CRuby は nil、koruby は [:a]。
- [P3][S] cov_branch16_1128.rb:sup mm other, sup undef, sup op +, sup op [], sup op =~（884, 892, 975, 976, 978 行）: メソッドの `super` が無い先に行って method_missing（既定）に落ちるとき、NoMethodError の文言が違う。CRuby は "super: no superclass method 'x' for an instance of C"、koruby は "undefined method 'x' for ..."。
- [P3][S] cov_branch16_1128.rb:sup none name（891 行）: super で出た NoMethodError#args が CRuby は []、koruby は nil。
- [P3][S] cov_branch16_1128.rb:sup send none（898 行）: `def send(*a); super; end` を引数なしで呼ぶと CRuby は ArgumentError "no method name given"、koruby は NoMethodError "super: no superclass method 'send'"。
- [P3][S] cov_branch16_1128.rb:sup toplevel def（957 行）: トップレベルの def の中の super の NoMethodError で receiver が CRuby は "main"、koruby は "an instance of Object"。
- [P3][S] cov_branch16_1128.rb:sup dm mod ieval（972 行）: module の define_method 内で `Object.new.instance_eval { super(*a) }` すると CRuby は TypeError "self has wrong type to call super in this context: Object (expected #<Class:0x…>)"、koruby は NoMethodError。
- [P3][S] cov_branch17_1128.rb:te の eval 文字列の構文エラー・Proc#inspect（出力 43〜56・64・175 行）: `eval(src, binding)` の既定ファイル名 "(eval at FILE:LINE)" の LINE が、CRuby は eval を呼んだ行、koruby は binding を作った行（korb_eval_binding_core の「callsite ≈ binding's site」の近似）。
- [P3][S] cov_branch17_1128.rb:sn ::method upper（104 行）: `n::Foo`（Foo は定数でなくメソッド名の大文字）の TypeError の本文で、CRuby は inspect に ivar が出る（`#<CN:0x @v=8, @w=10>`）、koruby は出ない（`#<CN:0x>`）。
- [P3][S] cov_branch17_1128.rb:ca Hash to_hash bad / to_ary bad / ca sub Hash to_hash bad（254・256・301 行）: `Hash[obj]` で obj.to_hash / to_ary が非 Hash / 非 Array を返すと CRuby は TypeError "can't convert Object into Hash (Object#to_hash gives Integer)"、koruby は ArgumentError "odd number of arguments for Hash"。
- [P3][S] cov_branch17_1128.rb:ev bad binding（326 行）: `eval("1", 5)` の TypeError は CRuby "expected binding"、koruby "expected Binding"。
- [P3][S] cov_branch17_1128.rb:ev line nil / ev fname nil（336・337 行）: `eval(s, binding, "f", nil)` と `eval(s, binding, nil)` は CRuby が TypeError（nil を Integer / String に変換できない）、koruby は受け付ける。
- [P3][S] cov_branch17_1128.rb:ev too many / ev too few（343・344 行）: `eval` の引数の数の検査が CRuby は 1..4（5 個は ArgumentError）、koruby は 5 個を受け付け、0 個のとき期待値を "1..3" と書く。
- [P3][S] cov_branch17_1128.rb:ev const in instance_eval（368 行）: `EvM.instance_eval("EvC")` の NameError の本文が CRuby は "uninitialized constant #<Class:EvM>::EvC"、koruby は "uninitialized constant EvC"。
- [P3][S] cov_branch17_1128.rb:ev binding eval err（388 行）: `binding.eval` を引数なしで呼ぶと期待値の表記が CRuby は "1..3"、koruby は "1+"。
- [P3][S] cov_branch17_1128.rb:ev binding lv get bad name / lv defined bad（398・399・406 行）: `local_variable_get(:A)` / `("a b")` は CRuby が NameError "wrong local variable name 'A' for ..."、koruby は "local variable 'A' is not defined for ..."。`local_variable_defined?(:A)` は CRuby が同じ NameError、koruby は false。
- [P3][S] cov_branch17_1128.rb:ev instance_exec str / module_exec str（460・495 行）: `instance_exec("1")`（ブロックなし）の LocalJumpError の本文が CRuby "no block given"、koruby "no block given (yield)"。
- [P3][S] cov_branch17_1128.rb:Module.nesting を eval 文字列の中で見た結果（469・489・500・507・514〜517 行）: `Class.new.class_eval("Module.nesting.size")` は CRuby 1・koruby 0、`EvN::In.module_eval("Module.nesting")` は CRuby [EvN::In]・koruby [EvN::In, EvN]、`instance_eval("Module.nesting")` は CRuby [#<Class:X>] か [Object]・koruby [] か [EvT]、singleton メソッド内の eval は CRuby [#<Class:EvS>, EvS]・koruby [EvS]。
- [P3][S] cov_branch17_1128.rb:ev eval zsuper blk（539 行）: メソッド内の `eval("super")` で呼び出し側のブロックが super 先へ渡らず、koruby は LocalJumpError "no block given (yield)"（CRuby は :blk を返す）。
- [P2][S] cov_branch17_1128.rb:ev eval proc ret from method（567 行）: `def m = eval("proc { return 3 }").call` は CRuby が 3、koruby は LocalJumpError "unexpected return"。
- [P1][S] **eval の中のブロックからの return で、スクリプト全体が何も言わずに rc=0 で終わる**（lead 11/28 に P2 から上げた: 失敗が成功に化ける。再現 trials/2026-11-27-koruby-coverage/repro_eval_return_1128.rb、CRuby は LocalJumpError を出して続く、koruby は以降の出力が全部消えて rc=0。sp3 の dev_sp3 のビルドで lead が確認）。cov_branch17_1128.rb（除外した件）: トップレベルの block の中で `eval("[1].each { return 9 }; 3")` を呼ぶと CRuby は LocalJumpError "unexpected return"、koruby は例外にならずスクリプトが黙って rc=0 で終了する（以降の出力が全部消える）。
- [P3][S] cov_branch17_1128.rb:ev eval line big / big2（593・594 行）: `eval(s, b, "x", 2**31)` は CRuby が RangeError "too big to convert to 'int'"、koruby は黙って桁あふれ（-2147483648 / 0）。
- [P3][S] cov_branch17_1128.rb:dm method other class / dm method superclass（613・615 行）: define_method に別クラスの UnboundMethod を渡したときの TypeError "bind argument must be a subclass of #<Class:0x...>" で、koruby は無名クラスの名前が空になる。
- [P3][S] cov_branch17_1128.rb:dm private in method（631 行）: `def self.mk = (private; define_method(:a) { 1 })` は CRuby が public（メソッド内の private は効かない）、koruby は private になる。
- [P3][S] cov_branch17_1128.rb:dm inspect（697 行）: define_method で作ったメソッドの Method#inspect が CRuby "#<Method: #<C>#a(x) FILE:LINE>"、koruby "#<Method: #<C>#a(*)>"（引数名と位置が出ない）。
- [P3][S] cov_branch18_1128.rb:g73（出力 73 行）: UTF-32LE の "あい".gsub(//, "-") の結果バイト数が CRuby 20、koruby 44（空マッチで 1 文字ずつ進むときの幅が UTF-32 で違う）。
- [P3][S] cov_branch18_1128.rb:i16・i27（89・100 行）: File#gets(0) を繰り返したあとの lineno が CRuby 0、koruby 6（limit 0 の空文字列で lineno を数えている）。
- [P3][S] cov_branch18_1128.rb:i81（154 行）: File.readlines(path, "", chomp: true) の最後の要素が CRuby "a\n"、koruby "a"（段落モードの chomp で末尾の改行 1 つを残す規則が readlines 経路で効いていない）。
- [P3][S] cov_branch18_1128.rb:n13（177 行）: Integer(Complex(3.0, 0.0)) が CRuby RangeError "can't convert 3.0+0.0i into Integer"、koruby 3。
- [P3][S] cov_branch18_1128.rb:n33・n38・n52・n88（197・202・216・252 行）: Integer("12", -8) が CRuby 10（負の base は絶対値で解釈）・koruby ArgumentError "invalid radix -8"。Integer("12", nil) は CRuby TypeError "no implicit conversion of nil into Integer"・koruby 12。Integer(1, 2, 3) は CRuby が引数個数の ArgumentError "(given 3, expected 1..2)"・koruby は "base specified for non string value"。Integer("12", 8.5) は CRuby 10（to_int で 8）・koruby TypeError。
- [P3][S] cov_branch18_1128.rb:cc 3,1（567 行）: Complex(0,0).fdiv(Complex(1.5,-2)) の実部が CRuby 0.0、koruby -0.0。
- [P3][S] cov_branch18_1128.rb:c59（643 行）: Complex(3.0,4.0) ** -3 の虚部が CRuby -0.002815999999999999、koruby -0.002816（累乗の計算順が違い浮動小数点の末尾が違う）。
- [P3][S] cov_branch18_1128.rb:s19・s75（663・728 行）: "a,b".split(",", nil) の TypeError 文言が CRuby "no implicit conversion of nil into Integer"、koruby "no implicit conversion from nil to integer"。
- [P3][S] cov_branch18_1128.rb:s22〜s24（666〜668 行）: split の limit が 2**70・2**31・-2**31-1 のときの RangeError 文言が CRuby "bignum too big to convert into 'long'" / "integer 2147483648 too big to convert to 'int'" / "integer -2147483649 too small to convert to 'int'"、koruby は全て "integer overflow: limit too big for int"。
- [P3][S] cov_branch18_1128.rb:s27・s31（671・675 行）: "a,b".split(1) / to_str が nil の Object を渡したときの TypeError が CRuby "wrong argument type Integer (expected Regexp)"、koruby "no implicit conversion of Integer into String"。
- [P3][S] cov_branch18_1128.rb:s62（715 行）: "  ".split(" ", -1) が CRuby [""]、koruby []。
- [P3][S] cov_branch18_1128.rb:u16〜u18・u21・u26（745〜747・750・756 行）: String#upto の引数検査と inspect。upto() は CRuby ArgumentError "(given 0, expected 1..2)"・koruby TypeError。upto(nil)・upto(1) は ブロック無しなら CRuby は Enumerator を返し（走らせたときに TypeError）、koruby はその場で TypeError。to_str が nil の Object は CRuby "can't convert Object into String (Object#to_str gives nil)"、koruby "no implicit conversion of Object into String"。Enumerator の inspect は CRuby `upto("c")`、koruby `upto`（引数が出ない）。
- [P3][S] cov_branch18_1128.rb:u45（775 行）: "9"*19 の upto "9"*19 の succ が CRuby ["9999999999999999999", "10000000000000000000"]、koruby []（19 桁の数字文字列を数として扱う分岐の境界）。
- [P3][S] cov_branch18_1128.rb:ri28（814 行）: ("a".."c").include?(o)（o.to_str が nil）が CRuby false、koruby TypeError "can't convert Object into String (Object#to_str gives nil)"。
- [P3][S] cov_branch18_1128.rb:tt6（854 行）: (nil..nil).to_a が CRuby RangeError "cannot convert endless range to an array"、koruby TypeError "can't iterate from NilClass"。
- [P3][S] cov_branch18_1128.rb:st32（939 行）: Struct.new(o, :a)（o.to_str が nil）の TypeError が CRuby "can't convert Object into String (Object#to_str gives nil)"、koruby "no implicit conversion of Object into String"。
- [P3][S] cov_branch19_1128.rb:re28（出力 28 行）: (1.5..).each { } の TypeError が CRuby "can't iterate from Float"、koruby は NoMethodError "undefined method 'succ' for an instance of Float"。
- [P3][S] cov_branch19_1128.rb:st24（130 行）: 1.step(Float::INFINITY, 2) { } は CRuby が Integer のまま [1, 3, 5]（無限の limit は整数ループ）、koruby は Float [1.0, 3.0, 5.0]。
- [P3][S] cov_branch19_1128.rb:st55（161 行）: 1.step(Complex(3, 0), 1) { } が CRuby NoMethodError "undefined method '>' for an instance of Complex"、koruby ArgumentError "comparison of Integer with Complex failed: coercion was not possible"。
- [P3][S] cov_branch19_1128.rb:ar35/ar36（201-202 行）: **【2026-11-29 fix-2 で直した】`korb_float_range_str`（"%-.10g"、Inf / -Inf / NaN）を足して Array の添字・io・time の範囲外 Float の文言を CRuby に。t/hand/fix2_float_range_1129.rb。** 以下は直す前の記録: A[Float::INFINITY, 1] の RangeError が CRuby "float Inf out of range of integer"、koruby "float Infinity out of range of integer"。
- [P3][S] cov_branch19_1128.rb:ar68（234 行）: Array#[] の添字の to_int が 1.5 を返すと CRuby TypeError "can't convert Object into Integer (Object#to_int gives Float)"、koruby は 1 に切り捨てて通す。
- [P3][S] cov_branch19_1128.rb:ar88（254 行）: a[(1..4).step(o)]（o は to_int を持つ非数値 step）が CRuby TypeError "no implicit conversion of Enumerator into Integer"（ArithmeticSequence にならない）、koruby は ArithmeticSequence 扱いで RangeError "((1..4).step(4)) out of range"。
- [P3][S] cov_branch19_1128.rb:ml38（294 行）: [1, 2] * o（o.to_int が 2**70）が CRuby RangeError "bignum too big to convert into 'long'"、koruby ArgumentError "argument too big"。
- [P3][S] cov_branch19_1128.rb:ml67（322 行）: [1, 2] * Rational(3, 2) が CRuby [1, 2]（Numeric#to_int 経由で 1）、koruby TypeError "no implicit conversion of Rational into Integer"。
- [P3][S] cov_branch19_1128.rb:ml69/ml70（324-325 行）: **【2026-11-29 fix-2 で直した】String / Array * Float は korb_mul_slow で範囲外の Float（NaN・Inf・1e30）を RangeError に。** 以下は直す前の記録: "ab" * Float::NAN が CRuby RangeError "float NaN out of range of integer"、koruby FloatDomainError "NaN"。[1] * Float::INFINITY は CRuby RangeError "float Inf out of range of integer"、koruby ArgumentError "negative argument"。
- [P3][S] cov_branch19_1128.rb:rf21（408 行）: Module#refine のブロックは CRuby では引数を受け取らない（|x| が nil で x.equal?(self) は false）、koruby は refinement を引数に渡す（true）。
- [P3][S] cov_branch19_1128.rb:rf28（416 行）: import_methods(Comparable) の ArgumentError が CRuby "…Comparable#between?"、koruby "…Comparable#<"（最初に見つかるメソッドの順が違う）。
- [P3][S] cov_branch19_1128.rb:rf36/rf37（424-425 行）: refinement の inspect が CRuby "#<refinement:String@#<Module:…>>"、koruby "#<Module:…>"（NoMethodError の文言に出る）。Refinement.instance_methods(false) が CRuby [:target]、koruby [:import_methods, :include, :instance_methods, :prepend, :target]。
- [P3][S] cov_branch19_1128.rb:en26（459 行）: Enumerator.new { |y| y << 1; break :brk } の to_a が CRuby LocalJumpError "break from proc-closure"、koruby は [1] を返す。
- [P3][S] cov_branch19_1128.rb:en38（471 行）: ジェネレータの中の raise StopIteration を to_a が、CRuby は StopIteration のまま伝える、koruby は [1] で正常終了として握りつぶす。
- [P3][S] cov_branch19_1128.rb:pm04（506 行）: [].method(:first).parameters が CRuby [[:opt, :n]]（Ruby で書かれた組み込み）、koruby [[:rest]]。
- [P3][S] cov_branch19_1128.rb:pm37（563 行）: Method#to_proc.parameters(lambda: false) が CRuby は必須引数も :opt、koruby は :req のまま。
- [P3][S] cov_branch19_1128.rb:ex31/ex36/ex37/ex79（617, 622, 623, 665 行）: Exception.new("a", "b")・e.exception("a", "b")・SystemExit.new(1, 2, 3) が CRuby ArgumentError "wrong number of arguments (given 2, expected 0..1)"、koruby は受け付ける。e.exception(e).equal?(e) が CRuby true、koruby false。
- [P3][S] cov_branch19_1128.rb:ex81（667 行）: UncaughtThrowError.new(:t, 1, "m %p").message が CRuby "m :t"、koruby "uncaught throw nil"。
- [P3][S] cov_branch19_1128.rb:exc1（707 行）: SignalException.new("NOPE") の ArgumentError が CRuby "unsupported signal 'SIGNOPE'"、koruby "unsupported name 'NOPE'"。
- [P3][S] cov_branch20_1128.rb:tr_bad_rng（9 行）: tr("c-a") の ArgumentError が CRuby `invalid range "c-a" in string transliteration`、koruby は範囲の文字列なし。
- [P3][S] cov_branch20_1128.rb:tr_mb_del（19 行）: "こんにちは".delete("ん-ち") の逆順範囲（ん U+3093 > ち U+3061）が CRuby ArgumentError、koruby は範囲を黙って空にして何も消さない。
- [P3][S] cov_branch20_1128.rb:tr_sym/tr_type/tr_type2（46-48 行）: tr に Symbol/Integer/nil を渡した TypeError が CRuby "no implicit conversion of Symbol into String" 等、koruby は "no implicit conversion into String"（型名なし）。
- [P3][S] cov_branch20_1128.rb:scrub_longrep（104 行）: scrub に 100 バイトの置換文字列を渡すと CRuby は全長を使う（size 102）、koruby は 64 バイトで切る（66）。
- [P3][S] cov_branch20_1128.rb:ie_fn_nil/ie_ln_big/ie_long_fn（119, 128, 129 行）: instance_eval("1", nil) が CRuby は通る（nil のファイル名）、koruby は TypeError。行番号に 2**70 は CRuby RangeError "bignum too big to convert into 'long'"、koruby は TypeError "no implicit conversion of Integer into Integer"。ファイル名が 255 バイトを超えると koruby は切る（CRuby は 300 のまま）。
- [P3][S] cov_branch20_1128.rb:ie_exec_noblk/ce_exec_noblk（160, 165 行）: ブロック無しの instance_exec/class_exec の LocalJumpError が CRuby "no block given"、koruby "no block given (yield)"。
- [P3][S] cov_branch20_1128.rb:alloc_fiber/alloc_module/alloc_modsub/alloc_kernel（179, 182, 194, 223 行）: Fiber.allocate が CRuby FiberError "uninitialized fiber"（koruby TypeError "allocator undefined for Fiber"）、Module.allocate と Class.new(Module).allocate が CRuby は NoMethodError "undefined method 'allocate' for class Module"（koruby は Module を返す）、Kernel.allocate の文言が CRuby "for module Kernel"、koruby "for Kernel"。
- [P3][S] cov_branch20_1128.rb:alloc_method/alloc_umethod/alloc_binding/alloc_encoding（217-219 行、alloc_encoding はテストから外した）: Method/UnboundMethod/Binding/Encoding.allocate が CRuby TypeError "allocator undefined for X"、koruby は未初期化の object を返す（Encoding のそれは inspect が TypeError "no implicit conversion of nil into String"）。
- [P3][S] cov_branch20_1128.rb:iv_utf8name（301 行）: "@ü" の ivar の instance_variables が CRuby [:@ü]、koruby [:"@ü"]（Symbol#inspect が非 ASCII の識別子を引用する）。
- [P3][S] cov_branch20_1128.rb:fill_rng_len（336 行）: [1,2,3].fill(0, 1..2, 1) が CRuby TypeError "no implicit conversion of Range into Integer"、koruby "length invalid with range"。
- [P3][S] cov_branch20_1128.rb:fill_4args（361 行）: fill(0,1,1,1) の ArgumentError が CRuby "expected 1..3"、koruby "expected 0..3"。
- [P3][S] cov_branch20_1128.rb:fill_blk_shrink（377 行）: fill のブロック内で配列を clear すると CRuby は [] で終わる、koruby は [0, 1, 2]（縮んだ後に書き戻して伸ばす）。
- [P3][S] cov_branch20_1128.rb:send_to_str_bad/ps_to_str_bad（406, 409 行）: send/public_send の名前の #to_str が Integer を返すと CRuby "can't convert Object into String (Object#to_str gives Integer)"、koruby "#<Object:0x…> is not a symbol nor a string"。
- [P3][S] cov_branch20_1128.rb:send_mm_sym（460 行）: private メソッドを持つ method_missing 無しのオブジェクトで method_missing(:abc) を send した NoMethodError が CRuby "private method 'abc' called for…"、koruby "undefined method 'abc' for…"。
- [P3][S] cov_branch20_1128.rb:send_mod_priv2（509 行）: Module.new.public_send(:module_function) が CRuby NoMethodError（private）、koruby は nil を返す（module_function が public）。
- [P3][S] cov_branch20_1128.rb:join_empty_badsep（516 行）: [].join(1) が CRuby TypeError "no implicit conversion of Integer into String"、koruby は "" を返す（空配列で区切りを検査しない）。
- [P3][S] cov_branch20_1128.rb:join_sep_to_str_nil（530 行）: join の区切りの #to_str が nil を返すと CRuby "can't convert Object into String (Object#to_str gives nil)"、koruby "no implicit conversion of Object into String"。
- [P3][S] cov_branch20_1128.rb:join_to_ary_bad（535 行）: 要素の #to_ary が Integer を返すと CRuby TypeError "can't convert Object into Array (Object#to_ary gives Integer)"、koruby は例外にせず #<Object> を連結する。
- [P3][S] cov_branch21_1128.rb:tn nul（111 行）: Time.new("2000-01-02 03:04:05\0") が CRuby ArgumentError "string contains null byte"、koruby は utc_offset の文言の ArgumentError。
- [P3][S] cov_branch21_1128.rb:{upcase,swapcase,capitalize} fold・{upcase,downcase,swapcase,capitalize} bad opt2/opt3（126〜204 行 14 行）: upcase(:fold) 等が CRuby "option :fold only allowed for downcasing"、koruby "invalid option"。オプション 3 個以上（:ascii,:turkic,:turkic 等）は CRuby "too many options"、:turkic と :ascii 等の組は "invalid second option"、koruby はどれも "invalid option"。
- [P3][S] cov_branch21_1128.rb:partition broken（318 行）: "a\xffb".partition(/b/) が CRuby ArgumentError "invalid byte sequence in UTF-8"、koruby は ["a\xFF","b",""] を返す。
- [P3][S] cov_branch21_1128.rb:cvars singleton singleton（336 行）: CV.singleton_class.singleton_class.class_variables が CRuby []、koruby は元クラスの [:@@c,:@@a,:@@b]。
- [P3][S] cov_branch21_1128.rb:zip lambda many2（409 行）: 10 個の配列を zip して arity 2 の lambda を渡すと CRuby "given 10, expected 2"、koruby "given 1, expected 2"（行を spread しない場合の個数）。
- [P3][S] cov_branch21_1128.rb:zip to_ary bad / zip obj class（425, 439 行）: #to_ary が Integer を返す引数は CRuby TypeError "can't convert Object into Array (Object#to_ary gives Integer)"、koruby "wrong argument type Object (must respond to :each)"。each の無い無名クラスのインスタンスは CRuby "wrong argument type #<Class:0x…> (must respond to :each)"、koruby はクラス名 "Object" と出す。
- [P3][S] cov_branch21_1128.rb:zip modify（445 行）: zip のブロック内で self を clear すると CRuby は残りの行を作らず [[1,4]]、koruby は最初の長さで [[1,4],[nil,5],[nil,6]] まで回る。
- [P3][S] cov_branch21_1128.rb:dump other enc names（461 行）: "a".encode("UTF-16LE").dump.encoding が CRuby ASCII-8BIT、koruby US-ASCII（コメントでは CRuby が US-ASCII と書いてあるが実測は ASCII-8BIT。実装側のコメントも直す）。
- [P3][S] cov_branch21_1128.rb:undump no quote / undump bad esc 2 / undump enc bad（479, 481, 488 行）: '"'.undump が CRuby "invalid dumped string; not wrapped…"、koruby "unterminated dumped string"。`"\` が CRuby "invalid escape"、koruby "unterminated dumped string"。'"a".dup.force_encoding("")' が CRuby "dumped string has unknown encoding name"、koruby "invalid dumped string; not wrapped…"。
- [P3][S] cov_branch22_1128.rb:cg lower inner / cg to_str bad（11, 39 行）: const_get("CB::y") の NameError が CRuby "wrong constant name y"（その成分だけ）、koruby "wrong constant name CB::y"（全体）。to_str が Integer を返すと CRuby "can't convert Object into String (Object#to_str gives Integer)"、koruby は括弧の部分が無い。
- [P3][S] cov_branch22_1128.rb:pcm missing / pubcm missing（87, 91 行）: 無い名前の private_class_method / public_class_method の NameError が CRuby "undefined method 'nope' for class '#<Class:V3>'"、koruby "... for class 'Object'"。
- [P3][S] cov_branch22_1128.rb:prod 17 / prod too big（157, 158 行）: Array#product に 17 個の配列を渡すと CRuby は積を返し、koruby は NotImplementedError。1000 要素 4 つ（積 1e12）は CRuby が NoMemoryError、koruby は RangeError "too big to product"（CRuby は long 溢れの時だけ RangeError なので、koruby の上限 INT32_MAX は実装上の制限）。
- [P3][S] cov_branch22_1128.rb:dk bignum key（232 行）: Struct#deconstruct_keys([2**64]) が CRuby RangeError "bignum too big to convert into 'long'"、koruby TypeError "no implicit conversion of Integer into Integer"。
- [P3][S] cov_branch22_1128.rb:ddk float / ddk nil key / ddk obj / ddk to_str nil（239-241, 244 行）: Data#deconstruct_keys の非 Symbol キーの TypeError が CRuby "1.5 is not a symbol nor a string"（inspect）、koruby "Float is not a symbol nor a string"（型名。Integer は両方 inspect）。to_str が nil を返すオブジェクトは CRuby が同形式（inspect）、koruby "can't convert Object into String (Object#to_str gives nil)"。
- [P3][S] cov_branch22_1128.rb:dup exc raise（294 行）: ArgumentError.dup は匿名クラスで name が nil。koruby は "ArgumentError" を返す（dup した組み込みクラスの name が元の名前になる）。
- [P3][S] cov_branch22_1128.rb:dup method_added（303 行）: 特異クラスに method_added を持つクラスを dup すると、CRuby は dup 側にコピーされたメソッド（:method_added、:a）に対しても dup 側の hook が呼ばれて [:a, :method_added, :a]、koruby は呼ばれず [:a]。
- [P3][S] cov_branch22_1128.rb:ss scan lookbehind（324 行）: StringScanner#scan(/(?<=a)bc/) を pos 1 で呼ぶと CRuby は nil（既定は pos から切り出して照合）、koruby は "bc"（前の文字が見える）。
- [P3][S] cov_branch22_1128.rb:ss frozen（349 行）: freeze した StringScanner の scan が CRuby は通る（"a"）、koruby は FrozenError。
- [P3][S] cov_branch22_1128.rb:ss $~（354 行）: StringScanner#scan のあとの $~ が CRuby は nil（設定しない）、koruby は MatchData。
- [P3][S] cov_branch23_1128.rb:g4/g32/g54〜g58（4・32・54〜58 行）: Dir.glob の flags に String・nil・Integer 以外が来る形（`flags: "x"`、パターン列に 7、第 2 引数 nil / String / TS / TP）を CRuby は TypeError（no implicit conversion of X into Integer）、koruby は黙って無視するか通る。`Dir.glob()` は CRuby が ArgumentError（given 0, expected 1..2）、koruby は []。第 2 引数に String を渡すと CRuby は TypeError、koruby は第 2 パターンとして扱う（g56 は結果が 2 回出る）。
- [P3][S] cov_branch23_1128.rb:g10（10 行）: Dir.glob("*", "x" => 1) の unknown keyword の文言。CRuby は `"x"`（inspect）、koruby は型名 `String`。
- [P3][S] cov_branch23_1128.rb:g15/g16/g27・o66・r22・r60・r84（15・16・27・123・343・381・405 行）: to_path / to_str が Integer を返したときや nil・非 String の TypeError の文言。CRuby は "no implicit conversion of Integer into String"（to_str の場合は "can't convert BadTS into String (BadTS#to_str gives Integer)"）、koruby は "no implicit conversion into String" または型名が BadTP / NilClass / Object になる。
- [P3][S] cov_branch23_1128.rb:g35（35 行）: Dir.glob("up.*", File::FNM_CASEFOLD, base: D) が CRuby は []（Linux では FNM_CASEFOLD は glob に効かない）、koruby は ["UP.TXT"]。
- [P3][S] cov_branch23_1128.rb:o43・o48・o90（100・105・147 行）: File.open の perm: "x"、flags: "x"、第 3 位置引数 "r"（File.open(P, "r", "r")）は CRuby が TypeError（no implicit conversion of String into Integer）、koruby は黙って通る。
- [P3][S] cov_branch23_1128.rb:o70・o74・o99（127・131・156 行）: File.open(P, "r:utf-8", encoding: "euc-jp") は CRuby が ArgumentError（encoding specified twice）、koruby は通る。autoclose: false の File#autoclose? は CRuby が true（File.open のブロック内）、koruby は false。"r:bom|utf-16le" は CRuby が ArgumentError（ASCII incompatible encoding needs binmode）、koruby は通って UTF-16LE。
- [P3][S] cov_branch23_1128.rb:t33・t34・t37・t38（196・197・200・201 行）: Time.at の引数が to_r を "x" 返しにした Numeric。CRuby は TypeError（can't convert X into an exact number）、koruby は内部で to_i を呼んで NameError（t33・t37）か、to_int にフォールバックして通る（t34・t38）。
- [P3][S] cov_branch23_1128.rb:t44・t45・t52（207・208・215 行）: Time.at(1, 2**70) / (1, -2**70) / (1, 10**30)（微秒の巨大な値）。CRuby は巨大な年（37413429 年など）、koruby は 1677-09-21 に丸まる（64 bit ns に飽和）。
- [P3][S] cov_branch23_1128.rb:t92（255 行）: Time.at(Complex(1, 1)) の RangeError の文言。CRuby は "can't convert 1+1i into Rational"、koruby は "... into Integer"。
- [P3][S] cov_branch23_1128.rb:c41・c42（304・305 行）: `autoload :X, path` した名前を同じ eval の中で `class X < String` / `module X` で開くと、CRuby は先に autoload の定義を読んでから開く（hi / x が見える）。koruby は読み込まない（NoMethodError）。同じ eval 内だと autoload 登録の判定が通らない可能性（別 eval の c44 は一致）。
- [P3][S] cov_branch23_1128.rb:r28（349 行）: require("fiber.rb") は CRuby が LoadError（fiber.rb は無い）、koruby は false。
- [P3][S] cov_branch23_1128.rb:r49（370 行）: $LOADED_FEATURES に絶対パスの "<L>/ghost8.rb" を足したあと require("<L>/ghost8")（拡張子なし）は CRuby が false、koruby は LoadError（絶対パスは feature の一致だけでは答えない設計コメントあり）。
- [P3][S] cov_branch23_1128.rb:r55・r56（376・377 行）: require("~")、require("~x/rq3") は CRuby が LoadError（~）/ ArgumentError（user x doesn't exist）、koruby は "~" を HOME に展開して探す / 展開せず LoadError。
- [P3][S] cov_branch23_1128.rb:r67〜r69（388〜390 行）: $LOAD_PATH 上の壊れた bad.so（ELF でない）を require すると CRuby は LoadError "<path>: file too short - <path>"、koruby は "cannot load such file -- bad"（.so を探さない）。
- [P3][S] cov_branch23_1128.rb:r71（392 行）: EUC-JP の名前で LoadError を出したとき、CRuby は message が ASCII-8BIT・path が EUC-JP、koruby は両方 UTF-8。
- [P3][S] cov_branch23_1128.rb:r73・r74（394・395 行）: 4096 文字を超える名前の require の LoadError の message が、CRuby は名前の全文、koruby は 4095 文字で切る（namebuf の上限）。
- [P3][S] cov_branch23_1128.rb:r88（409・412 行）: load(path, 1, 2) は CRuby が ArgumentError（given 3, expected 1..2）、koruby は余った引数を無視して読み込む。
- [P3][S] cov_branch24_1128.rb:[:fiber_noblk, *]・[:subfib_noblk, *]（229〜234・469〜474 行）: ブロック無しの Fiber.new / Fiber サブクラスの new を CRuby は "tried to create Proc object without a block" で拒否し、koruby は "tried to create a Fiber without a block"。
- [P3][S] cov_branch24_1128.rb:[:*, :meth]（304〜352・526 行）: new を持たないクラス（Integer・Symbol・Float・Rational・Method・Binding・MatchData・undef した class・Comparable）の `k.method(:new)` の NameError の message が、CRuby は "#<Class:Integer>"（Comparable は 'Module'）、koruby は無名の "#<Class:0x…>"。
- [P3][S] cov_branch24_1128.rb:[:io, *]（367〜372 行）: IO.new(99999) の EBADF の message が CRuby は "Bad file descriptor"、koruby は "Bad file descriptor @  - " （空の位置と名前が付く）。
- [P3][S] cov_branch24_1128.rb:g02・g05（533・536 行）: to_s が String 以外（5）を返すオブジェクトを %{a} / %s に渡すと、CRuby は "#<ToSBad:0x…>"（any_to_s）、koruby は "5"。
- [P3][S] cov_branch24_1128.rb:g18（549 行）: format("%<a>1$d", {a: 5}) は CRuby が "value given twice - 1$"、koruby が "malformed format string - %$"。
- [P3][S] cov_branch24_1128.rb:g28（559 行）: format("%<a>", {a: 1}) は CRuby が "malformed format string"、koruby が "incomplete format specifier; use %% (double %) instead"。
- [P3][S] cov_branch24_1128.rb:h03・h05（568・570 行）: `*` / `.*` に to_int が String を返すオブジェクトを渡すと、CRuby は "can't convert WBad into Integer (WBad#to_int gives String)"、koruby は "no implicit conversion of String into Integer"。
- [P3][S] cov_branch24_1128.rb:n14（611 行）: format("%f", Complex(1, 1)) の RangeError の message が CRuby は "can't convert 1+1i into Float"、koruby は "can't convert Complex into Float"。
- [P3][S] cov_branch24_1128.rb:n44（641 行）: to_int が raise するオブジェクトを %d に渡すと、CRuby は raise を握って TypeError "can't convert Object into Integer"、koruby は元の RuntimeError を伝える。
- [P3][S] cov_branch24_1128.rb:c10・c14（657・661 行）: %c に to_ary が [66, 1] を返す / to_str が 5 を返すオブジェクトを渡すと、CRuby は TypeError、koruby は "B" / "\u0005" を返す。
- [P3][S] cov_branch24_1128.rb:c34（681 行）: format("%c", "é".b) は CRuby が先頭 1 バイト "\xC3"、koruby は文字 2 バイト "\xC3\xA9"。
- [P3][S] cov_branch24_1128.rb:m32・m33（733・734 行）: format("%1$%|", 1) と format("%<a>%", {a: 1}) は CRuby が "%|" / "%"、koruby が ArgumentError "invalid format character - %"。
- [P3][S] 参考（cov_branch24 の初版で外した）: Class.instance_method(:new).bind(k).call は Data・Proc・Thread・Class・Integer・Regexp 等で CRuby とほぼ全て違う（CRuby は allocator undefined の TypeError 等、koruby は通常の new と同じ動き）。
- [P3][S] cov_branch25_1128.rb:pk tostrnil a/A/Z/B/b/H/h（167〜209 行）: to_str が nil を返す要素の pack は CRuby が "can't convert ToStrNil into String (ToStrNil#to_str gives nil)"、koruby が "no implicit conversion into String"。同様に unpack(to_str が nil のテンプレート)（up toStrNil）は CRuby が "can't convert ... gives nil"、koruby が "no implicit conversion of ToStrNil into String"。
- [P3][S] cov_branch25_1128.rb:pk x! at end・up x!end・pk x! big・pk @ buffer nonum・pk buffer extra・pk fmt nonascii・up offset other・up offset many: `x!` を末尾に書くと CRuby は "missing alignment"、koruby は "unknown alignment directive ' '"。`x!99999999999999999999` は CRuby が RangeError "invalid alignment"、koruby は空文字列。`@ ` の数なしは buffer の先頭 1 バイトを残す（CRuby "a\x01"、koruby "\x00\x01"）。`pack("C", 2)`（余分な位置引数）は CRuby が ArgumentError、koruby は通す。非 ASCII の指示子のメッセージは CRuby が "\\xe3"（エスケープ）、koruby は生バイト。unpack の `foo: 1`（未知のキーワード）と余分な位置引数は CRuby が ArgumentError、koruby は無視して返す。
- [P3][S] cov_branch25_1128.rb:pk fmt changed w/U/n/r/a/M: 要素の to_int・to_str・to_s の中でテンプレートを書き換えると、CRuby は書き換え後も最後まで処理して値を返す（w/U/n/r/a/M は "\x01" など）が、koruby は RuntimeError "format string modified"（C・M などでは CRuby も同じエラー）。
- [P3][S] cov_branch25_1128.rb:sf u %-10+・sf %::::・sf %:::::z・sf yr* %10F %-10F %_10F: `%-10+` は CRuby が literal、koruby が幅付き（"     %_10+"）。`%::::`（z なし）は CRuby が ArgumentError "invalid format"、koruby が literal。`%:::::z` は CRuby が "+00:00"、koruby が literal。年が負・0・99・2^40 の %10F は CRuby が全体で 10 桁幅（-0005-01-01、1099511627776-07-04）、koruby が年を切り詰め・桁あふれ（"  -5-01-01"、"2576-07-04"）。
- [P3][S] cov_branch25_1128.rb:sf tz *（Time の zone オブジェクトの abbr が非 ASCII / UTF-16 / Integer / Symbol / Array を返すとき、フォーマットの符号化との組み合わせ）: abbr が Integer・Symbol・Array を返すとき CRuby は to_s 相当を %Z に出す（"5"・"sy"・"[1]"）が koruby は空。UTF-16 の String は CRuby が UTF-8 の "A"、koruby は UTF-16LE のまま。非 ASCII の zone 名と別符号化のフォーマットを組むときの変換・置換（"?"・U+FFFD・符号化の付き方）が CRuby と違う（utf8/latin/bin/sjis の é%Z・%Zé の行）。zone 名が 64 バイト以上のとき CRuby は全部、koruby は 63 バイトで切る（sf zone 64）。
- [P3][S] cov_branch25_1128.rb:sf enc *（zone 名と、別の符号化のフォーマットの組）: CRuby は変換できない文字を "?"・U+FFFD で置換して返すが、koruby は Encoding::UndefinedConversionError を上げる（utf8/e/eucjp/ascii8 × latin/usascii/bin/sjis/eucjp の 14 行）。
- [P3][S] cov_branch25_1128.rb:sf int・sf nil・sf tostr・sf sym・sf nul3: strftime の引数が String でないとき CRuby は "no implicit conversion of Integer into String" など型名付き（to_str を持つ物は受ける）、koruby は型名なしで to_str も呼ばない。`"%\0"` は CRuby が "%\0" を返し、koruby が ArgumentError "invalid format: %"。
- [P3][S] cov_branch25_1128.rb:sf range19・sf range23・sf big rat off: `%5000000n`・`%9999999:z` は CRuby が Errno::ERANGE、koruby は通して返す（上限の勘定が違う）。utc_offset が巨大な有理数 Rational(2**70+1, 2**68) のとき、%s が CRuby 946684795、koruby 946684796（秒未満の端数の丸め）。
- [P3][S] cov_branch25_1128.rb:sf tz mutate2: zone#abbr が strftime の引数のフォーマット文字列を書き換えるとき、呼び出し元の変数は CRuby が元の "%Y" のまま、koruby は書き換え後の "%Yx"（コピーを渡す手前でなく書き換えが元に及ぶ）。
- [P2][S] cov_branch26_1128.rb:x.range_step_str_big・sym_big・ary_big（出力 424〜427 行）: `("a".."e").step(2**33) { }`・`(:a..:e).step(2**33)`・`("a".."c").step(4294967297)` が、CRuby は最初の 1 つだけなのに、koruby は stride を uint32 に切り詰めて 0 になり同じ要素を繰り返す（上限なしなら終わらない）。bignum step（`step(2**70)`）は CRuby の TypeError に対し RangeError
- [P3][S] cov_branch26_1128.rb:x.regexp_sub_hook（出力 449 行）: Regexp のサブクラスが定義した initialize_copy が dup で呼ばれない（CRuby は呼ぶ）
- [P3][S] cov_branch26_1128.rb:m.mm・x.mj_sub・x.mj_cm・x.mj_cm_un・x.mod_recv・m.attr・m.define・x.m_destructure（出力 53・64・65・412・415・417〜419 行）: Method#inspect の細部。method_missing 経由は CRuby が `#<MI:0x..>.mm_x(*)`（koruby は `MI#mm_x`）、レシーバ/所有クラスに自前の inspect があるとき CRuby はサブクラスも `MJi` で表す（koruby は MJS・MJ）、attr_accessor・define_method の位置と引数（CRuby は `z() file:line`・`dm(a) file:line`、koruby は位置なし・`dm(*)`）、destructure 引数を持つ define_method は `(x, _)`（koruby `(*)`）、Module のクラスメソッドは `Module#instance_method`（koruby `#<Class:Comparable>(Module)#...`）
- [P3][S] cov_branch26_1128.rb:p.range_time_miss・p.ary_dc_len・p.const_ary_miss・p.rest_const_miss・p.find_const_miss・p.hash_dk_nilx・p.hash_dk_miss・p.hash_const_miss・p.data_miss（出力 81・95・98・109・119・137〜139・142・150 行）: NoMatchingPatternError のメッセージに入れる値が違う（CRuby は Time は時刻・user object は ivar つき inspect・Data は `#<data x=1, y=2>`、koruby は `#<Time:0x..>`・ivar なしの `#<DC:0x..>`・`#<#<Class:..>:..>`）
- [P3][S] cov_branch26_1128.rb:p.hash_dk_nil（出力 137 行）: `in {a:, **nil}` のとき deconstruct_keys に渡す引数が CRuby は nil、koruby は [:a]
- [P3][S] cov_branch26_1128.rb:d.toint・d.toint_str_range（出力 284・286 行）: Range#step の引数が to_int だけを持つ object のとき、CRuby は TypeError、koruby は to_int で変換して刻む
- [P3][S] cov_branch26_1128.rb:e.hand_float_nul・e.hand_str_Ex・e.hand_str_enc_bad・e.hand_str_enc_nonstr・e.hand_I_int・e.hand_I_ary・e.hand_ary_neg・e.hand_hash_neg・e.hand_hash_huge・e.hand_obj_nosym（出力 337・344・346・348・353・354・367・371・372・384 行）: 手で作った壊れた Marshal の読み込みの差。NUL 以降の仮数バイトを CRuby は読む（1.500000000014548）、`:E` の値が不正なら CRuby は BINARY、`encoding` の名前不明・値が文字列でないときの例外が違う、`I` の対象が整数・配列のとき CRuby は enc_capable の ArgumentError、負の長さは CRuby が ArgumentError(negative length)、巨大な Hash 長は NoMemoryError
- [P3][S] cov_branch26_1128.rb:x.cls_ext_join（出力 410 行）: `[Class].join` で to_s が String 以外を返す class は CRuby が `#<Class:0x..>`、koruby は class 名
- [P3][S] cov_branch27_1128.rb:u6a（出力 6 行）: `using Class.new` の TypeError の型名。CRuby は "Class"、koruby は "Object"（匿名 class の korb_type_name）
- [P3][S] cov_branch27_1128.rb:u21（出力 21 行）: `Module.new { using R2; using R1; ... "q".both }` で R2 の refine 内の super を、CRuby は R1 の `both` に届けず NoMethodError、koruby は先に使った R1 の "r1" を返す（後の using が勝つ順の差）
- [P3][S] cov_branch27_1128.rb:u27b（出力 29 行）: class 本体の中のブロックで `TOPLEVEL_BINDING.receiver.send(:using, M)` を呼ぶと CRuby は RuntimeError "main.using is permitted only at toplevel"、koruby は通る
- [P3][S] cov_branch27_1128.rb:sr2・sr3（出力 33・34 行）: `IO#sysread` の引数なし・nil で、CRuby は ArgumentError / TypeError、koruby は全部読む（長さ必須）
- [P3][S] cov_branch27_1128.rb:sr6・sr20・sr24・sr28（出力 37・51・55・59 行）: sysread の負の長さのメッセージ（CRuby は "negative length -1 given"）・to_str が nil を返すときのメッセージ・引数 3 個の ArgumentError（koruby は TypeError）・書き込み専用 IO（CRuby は IOError "not opened for reading"、koruby は EBADF）
- [P3][S] cov_branch27_1128.rb:p17（出力 78 行）: `IO.pipe(1, 2, 3)` は CRuby が ArgumentError(given 3, expected 0..2)、koruby は引数の個数を検査しない
- [P3][S] cov_branch27_1128.rb:p22（出力 81 行）: `IO.pipe(autoclose: false)` の読み端の `autoclose?` は CRuby が true（pipe のキーワードは別の意味）、koruby は false
- [P3][S] cov_branch27_1128.rb:p23・p24（出力 82・83 行）: IO のサブクラスの `pipe` が呼ぶ `initialize(fd, mode)` の mode が、CRuby は整数（0・1）、koruby は文字列 "r"・"w"
- [P3][S] cov_branch27_1128.rb:gw23（出力 151 行）: `Dir.glob("f*", File::FNM_CASEFOLD)` は CRuby が ["f1.rb"] だけ（glob は大文字小文字を畳まない）、koruby は "F1.RB" も返す
- [P3][S] cov_branch27_1128.rb:gw52（出力 180 行）: `Dir.glob("a///**///f3.rb")` の区切りの数。CRuby は "a///b/f3.rb"、koruby は "a///b///f3.rb"
- [P3][S] cov_branch27_1128.rb:gw73・gw74（出力 201・202 行）: `Dir.glob("/")`・`Dir.glob("//")` は CRuby が ["/"]・["//"]、koruby は []
- [P3][S] cov_branch27_1128.rb:gw82・gw86（出力 210・214 行）: 長すぎる名前（300 文字）の glob は CRuby が Errno::ENAMETOOLONG、koruby は []。`Dir.glob("a\\/f2.rb")` は CRuby が ["a/f2.rb"]、koruby は []
- [P3][S] cov_branch27_1128.rb:s51〜s55（出力 269〜273 行）: self の MRO に無い module のメソッドを bind して呼んだとき、そこから先の super。CRuby は module が include した module（Inc1）や無関係なオブジェクトの class を探さず NoMethodError になる場合と SBase に届く場合があり、koruby は module の included をたどる（s51 は CRuby が NoMethodError・koruby が [:Mod1, :Inc1]、s53・s54 は CRuby が NoMethodError と [:Mod3, :SBase]・koruby が [:Mod3, :Mod2, :Inc1]、s55 は singleton に define_method した場合のメッセージ）
- [P3][S] cov_branch27_1128.rb:m40（出力 393 行）: `[1, 2] * obj`（to_int が 2**70 を返す）は CRuby が RangeError "bignum too big to convert into 'long'"、koruby は ArgumentError "argument too big"
- [P3][S] cov_branch27_1128.rb:m53（出力 406 行）: **【2026-11-29 fix-2 で直した】同上。** 以下は直す前の記録: `[1] * Float::NAN` は CRuby が RangeError "float NaN out of range of integer"、koruby は ArgumentError "negative argument"
- [P3][S] cov_branch27_1128.rb:m83・m85・m86（出力 436・438・439 行）: `"a" * Complex(2, 0)`・`[1] * Rational(5, 2)`・`[1] * Complex(2, 0)` は CRuby が to_int で畳んで繰り返す（"aa"・[1, 1]・[1, 1]）、koruby は TypeError
- [P3][S] cov_branch28_1128.rb:rm27（出力 26 行）: `(1.0...3).max` は CRuby が TypeError "cannot exclude end value with non Integer begin value"、koruby は "can't iterate from Float"
- [P3][S] cov_branch28_1128.rb:cs11（出力 46 行）: `Object.const_source_location("Nope::X")`（途中の定数が無い）は CRuby が NameError "uninitialized constant Nope"、koruby は nil
- [P3][S] cov_branch28_1128.rb:cs21・st9・wi23（出力 56・228・367 行）: to_str が nil / to_int が String を返すときの TypeError の文言。CRuby は "can't convert Object into String (Object#to_str gives nil)" / "... Integer (Object#to_int gives String)"、koruby は "no implicit conversion of Object into ..."
- [P2][S] **ISO-8859-1 の文字列の upcase! などで中身が壊れる**（lead 11/28 に P3 から上げた: データを壊す）。cov_branch28_1128.rb:l1bang（出力 84・108・132・156 行）: ISO-8859-1 の "\xB5\xDF" に upcase!/downcase!/capitalize!/swapcase!。CRuby は自分の encoding のまま（upcase! は "AB\xB5SS"、downcase!/capitalize! は変化なし）、koruby は UTF-8 の多バイト（"\xC2\xB5" など）になって壊れる
- [P3][S] cov_branch28_1128.rb:w16fold（出力 88・136・160 行）: UTF-16LE の文字列に upcase/capitalize/swapcase(:fold)。CRuby は ArgumentError "option :fold only allowed for downcasing"、koruby は "invalid option"
- [P3][S] cov_branch28_1128.rb:g22（出力 195 行）: `Enumerator.new { |y| y << 1; raise StopIteration }.to_a` は CRuby が StopIteration を伝える、koruby は [1] を返して握る
- [P3][S] cov_branch28_1128.rb:st23〜st26（出力 242〜245 行）: `Struct.new(:==)` / `:<=` / `:!=` は CRuby が NameError "cannot make operator ID :== attrset"、`Struct.new(:[]=)` は通って [:[]=]。koruby は前三者を通し、後者を ArgumentError "invalid struct member: []=" にする
- [P2][S] **`v != v` が `==` を呼ばずに false を返す**（lead 11/28 に P3 から上げた: 同一物の近道が `==` の再定義を無視する、意味の違い）。cov_branch28_1128.rb:eq18（出力 286 行）: `v = V28.new; v != v`（V28#== が常に false）は CRuby が true（!= は == の否定を呼ぶ）、koruby は false（同一物の shortcut）
- [P3][S] cov_branch28_1128.rb:wi36（出力 384 行）: `[3,4].each.with_index.with_index(10) { |(a, i), j| p [a, i, j] }` は CRuby が [3, 4] を返すだけでブロックの出力が出ない（p が出ない）、koruby は [[3,0,10],[4,1,11]] を返す。※CRuby 側が妙なので要確認
- [P3][S] cov_branch28_1128.rb:gb3（出力 421 行）: `Enumerator.new { |y| y << 1; break 9; y << 2 }.to_a` は CRuby が LocalJumpError "break from proc-closure"、koruby は [1]
- [P3][S] cov_branch29_1128.rb:bs16・bs18（出力 36・38 行）: bytesplice の引数の数のエラーが CRuby は "expected 2..5"、koruby は "expected 2, 3, or 5"。
- [P3][S] cov_branch29_1128.rb:bs26・bs27・bs42・ib29・ib30（出力 46・47・62・154・155 行）: bytesplice / Integer#[] の型エラーのメッセージ。CRuby は "wrong argument type String (expected Range)" や "no implicit conversion of String into Integer"（nil も "of nil"）、koruby は "no implicit conversion into Integer"（型名なし）。
- [P3][S] cov_branch29_1128.rb:bs56（出力 76 行）: UTF-16LE の文字列に UTF-8 の "a" を bytesplice すると CRuby は Encoding::CompatibilityError、koruby は通って "\x61"。
- [P3][S] cov_branch29_1128.rb:dg37（出力 125 行）: `5.digits(2, 3)` は CRuby が ArgumentError (given 2, expected 0..1)、koruby は [1,0,1]（余計な引数を見ない）。ib63（188 行）の `3[]` も CRuby は ArgumentError (given 0, expected 1..2)、koruby は TypeError。
- [P3][S] cov_branch29_1128.rb:ib7・ib8・ib13（出力 132・133・138 行）: `5[nil..nil]` 系（beginless かつ endless）は CRuby が ArgumentError "comparison of NilClass with 0 failed"、koruby は "The beginless range ... results in infinity"（ib8 の `0[nil..nil]` は 0 を返す）。
- [P3][S] cov_branch29_1128.rb:ib37（出力 162 行）: `5[..-Float::INFINITY]` は CRuby が 0、koruby は FloatDomainError。
- [P3][S] cov_branch29_1128.rb:ib56〜ib59（出力 181〜184 行）: `3[(2**70)..]`・`3[1..(2**70)]`・`3["a".."b"]`・`3[0, 2**70]`。CRuby は 0 / RangeError "shift width too big" / TypeError "String can't be coerced into String" / RangeError "shift width too big"、koruby は 3 / 1 / 3 / RangeError "bignum too big to convert into 'long'"。Bignum や非整数の範囲端を見ていない。
- [P3][S] cov_branch29_1128.rb:af23（出力 211 行）: `(1..10).step(3).first(-1)` は CRuby が ArgumentError "attempt to take negative size"、koruby は []。
- [P3][S] cov_branch29_1128.rb:tr10・tr11・in13（出力 245・246・265 行）: to_ary が Array 以外（Integer・nil）を返したときのメッセージ。CRuby は "can't convert Object into Array (Object#to_ary gives Integer)"、koruby は "no implicit conversion of Object into Array"。
- [P3][S] cov_branch29_1128.rb:su24・su28（出力 339・343 行）: ISO-8859-1 の "\xFF".succ と UTF-16LE の "￿".succ。CRuby は [248,248]・[255,255,255,255]（元のバイトのまま繰り上がりなし）、koruby は [1,0]・[1,0,0,8]。
- [P2][S] cov_branch29_1128.rb:va2（出力 415 行）: `/(?<a>x)(?<b>y)(z)?/.match("xy").values_at(-3)` は CRuby が全体 "xy"、koruby は nil（名前付きだと無名は捕まえないので組は 3 つ、-3 は 0 番）。負の添字が 1 つずれている。
- [P3][S] cov_branch29_1128.rb:va43（出力 456 行）: `/(?<é>é)/.match("é").values_at("é".encode("ISO-8859-1"))` の IndexError の message で、CRuby は無効なバイトを `\xE9` と書き、koruby は生のバイトを出す。lead 11/28 に確認（trials/2026-11-27-koruby-coverage/repro_va43_raw_byte_1128.rb）: koruby が行を出さずに終わったように見えたのは、比較スクリプト dev_sp3.sh の `grep -v` が無効なバイトを含む行を落としていたため（`grep -a` に直した）。koruby は落ちていない。
- [P3][S] cov_branch30_1128.rb:w24（出力 57 行）: `File.write(path, obj)` で `obj.to_s` が String 以外を返すとき、CRuby は既定の `#<Object:0x…>` を書く（28 バイト）。koruby は TypeError。
- [P3][S] cov_branch30_1128.rb:r9（出力 67 行）: `File.read(f, 1, 2, 3)` の ArgumentError の message。CRuby は `given 3, expected 0..2`（path を数えない）、koruby は `given 4, expected 1..3`。
- [P2][S] cov_branch30_1128.rb:r10b（出力 69 行）: `File.read(f, mode: "w")` は CRuby が open で file を 0 バイトに切ってから IOError、koruby は IOError を先に出して file が元のまま（サイズ 3）。
- [P3][S] cov_branch30_1128.rb:r24（出力 83 行）: `File.read(f, mode: "r:UTF-8:UTF-16BE", universal_newline: true)` の長さ。CRuby は 32、koruby は 36（改行変換が効いていない）。
- [P3][S] cov_branch30_1128.rb:d25（出力 113 行）: `7.divmod(Complex(1, 0))` は CRuby が NoMethodError（Complex に divmod が無い）、koruby は TypeError "Complex can't be coerced into Integer"。
- [P2][S] cov_branch30_1128.rb:e33・e35・e39（出力 150・152・156 行）: `force_encoding` の引数。@name を持つだけの Object を koruby は Encoding として受け入れる（CRuby は TypeError）。e35 は message のクラス名（CRuby は引数の class 名、koruby は "Object"）。NUL を含む名前 "UTF-8\0" は CRuby が ArgumentError "invalid encoding name (NUL byte)"、koruby は NUL で切って成功。
- [P3][S] cov_branch30_1128.rb:u13（出力 170 行）: `Regexp.union("q", obj)` で `obj.to_regexp` が Integer を返すとき、CRuby の TypeError の message は末尾に ` (Object#to_regexp gives Integer)` が付く。koruby は付かない。
- [P3][S] cov_branch30_1128.rb:tc20（出力 333 行）: `"1e+".to_c` は CRuby が (1.0+0i)、koruby が (1+0i)（指数部が空でも Float と見なすか）。
- [P2][S] cov_branch31_1128.rb:cdv8（出力 152 行）: **【2026-11-29 fix-2 で直した】商が Fixnum を超えるときは Bignum に。** 以下は直す前の記録: `(2**70).ceildiv(3.0)` は CRuby が 393530540239137079296、koruby が 0（Float の商を long にキャストして溢れる。Integer 範囲を超える結果は Bignum にする）。
- [P3][S] cov_branch31_1128.rb:cdv20・cdv21（出力 164・165 行）: `7.ceildiv(Complex(2,0))` は CRuby が NoMethodError（undefined method 'div' for Complex）、koruby は TypeError（Complex can't be coerced into Integer）。
- [P3][S] cov_branch31_1128.rb:cdv25（出力 169 行）: **【2026-11-29 fix-2 で直した】Integer#ceildiv(Float) の商が NaN / Inf なら FloatDomainError。** 以下は直す前の記録: `7.ceildiv(Float::NAN)` は CRuby が FloatDomainError "NaN"、koruby は 0 を返す。
- [P2][S] cov_branch31_1128.rb:chrs4（出力 216 行）: `$/ = ""` のとき `"abc\r\n\r\n\n".chomp` は CRuby が "abc"、koruby は "abc\r\n\r"（段落モードで末尾の改行の並びを \n 単位で落とし、\r\n を対で落とす順が違う）。
- [P3][S] cov_branch31_1128.rb:sv29（出力 282 行）: `Struct#values_at(obj)`（obj が to_int を持つ）は CRuby が [3]、koruby は TypeError（#to_int を呼ばない）。
- [P3][S] cov_branch31_1128.rb:cm55（出力 341 行）: `Rational(1,2) < obj`（obj の coerce が [Cmpy, self] を返し Cmpy#< が定義済み）は CRuby が ArgumentError（comparator returned nil）、koruby は Cmpy#< の結果（Array）を返す。
- [P1][S] cov_branch32_1128.rb:rl26（テストから外した）: `(1..2**70).take(2**70)` が koruby で終わらない（10 秒で打ち切り。CRuby は RangeError "bignum too big to convert into 'long'"）。`(1..2**70).take(2**40)` なども同じ形のはず（未確認）。
- [P3][S] cov_branch32_1128.rb:fe19,fe20（出力 2 行）: 300 文字の `~user` 名で CRuby は「user aaa… doesn't exist」、koruby は「user name too long」。
- [P3][S] cov_branch32_1128.rb:fe22,fe23（出力 2 行）: `File.expand_path("a".force_encoding("ASCII-8BIT"), "/x").encoding` が CRuby は UTF-8、koruby は BINARY。1100 段のパスの長さが CRuby は 2202、koruby は 2048 で打ち切り（starts[1024] / out の上限）。
- [P3][S] cov_branch32_1128.rb:ip32（出力 1 行）: `5.pow(3, 4, 5)` が koruby は 1 を返す。CRuby は ArgumentError（given 3, expected 1..2）。
- [P3][S] cov_branch32_1128.rb:ip36（出力 1 行）: `(2**64).pow(Rational(1, 1))` が koruby は Integer、CRuby は Rational (…/1)。fixnum の底では Rational を返している。
- [P3][S] cov_branch32_1128.rb:fl16（出力 1 行）: `Float("1.5\0")` のメッセージが CRuby「string for Float contains null byte」、koruby「string contains null byte」。
- [P3][S] cov_branch32_1128.rb:fl35,fl36（出力 2 行）: `Float(Complex(3, 0.0))` は CRuby が RangeError「can't convert 3+0.0i into Float」、koruby は 3.0。`Float(Complex(3, 1))` のメッセージは CRuby「can't convert 3+1i into Float」、koruby「can't convert Complex into Float」。
- [P3][S] cov_branch32_1128.rb:fl43（出力 1 行）: to_f が Integer を返すとき、メッセージのクラス名が CRuby は元のクラス（FtoFbad）、koruby は Object。
- [P3][S] cov_branch32_1128.rb:fl57（出力 1 行）: `Float(1, 2)` が koruby は 1.0、CRuby は ArgumentError（given 2, expected 1）。
- [P3][S] cov_branch32_1128.rb:pp16（出力 1 行）: `proc { |x| }.parameters(foo: 1)` が koruby は黙って受け取る。CRuby は ArgumentError「unknown keyword: :foo」。
- [P3][S] cov_branch32_1128.rb:pp23（出力 1 行）: `method(:m).to_proc.parameters(lambda: false)` で CRuby は req を全部 opt にする、koruby は req のまま（proc / lambda の parameters では効くが Method#to_proc 由来では効かない）。
- [P3][S] cov_branch32_1128.rb:ai10,ai11（出力 2 行）: `[].send(:initialize, 2**70)` / `-(2**70)` が CRuby は RangeError「bignum too big to convert into 'long'」、koruby は ArgumentError「array size too big」/「negative array size」。
- [P3][S] cov_branch32_1128.rb:tz14（出力 1 行）: `Time.new(2000,1,1,0,0,0,"+09:00".encode("UTF-16LE"))` が CRuby は「string contains null byte」、koruby は「string should have ASCII compatible encoding」。
- [P3][S] cov_branch32_1128.rb:tz16（出力 1 行）: to_r だけを持つオブジェクトを utc_offset に渡すと、CRuby は TypeError「can't convert Object into an exact number」、koruby は 3600 として受ける。
- [P3][S] cov_branch33_1128.rb:ap7（出力 1 行）: to_ary が Integer を返す Array#product の引数が、CRuby は「can't convert Object into Array (Object#to_ary gives Integer)」、koruby は「no implicit conversion of Object into Array」。
- [P3][S] cov_branch33_1128.rb:ap11（出力 1 行）: `[1].product(*16 個の配列)`（17 個）が CRuby は結果を返し、koruby は NotImplementedError「>16 arrays」。
- [P3][S] cov_branch33_1128.rb:rb27（出力 1 行）: `(nil..nil).bsearch { }` が CRuby は TypeError「can't do binary search for NilClass」、koruby は NoMethodError「undefined method '+' for nil」。
- [P3][S] cov_branch33_1128.rb:sl13,sl29（出力 2 行）: String#slice! の引数 0 個は CRuby が「(given 0, expected 1..2)」付きの ArgumentError で koruby は付かない。3 個は CRuby が ArgumentError、koruby は 2 個として受ける。
- [P3][S] cov_branch33_1128.rb:he26,he27（出力 2 行）: `{a: 1}.compare_by_identity.eql?({a: 1})`（と逆）が CRuby は false、koruby は true。
- [P3][S] cov_branch33_1128.rb:fn27,fn29,fn36（出力 3 行）: File.fnmatch の第 3 引数で nil は「of nil」でなく「of NilClass」、2**70 は RangeError でなく TypeError「Integer into Integer」、to_int が String を返す場合は「can't convert Object into Integer (Object#to_int gives String)」でなく単純な文言。
- [P3][S] cov_branch33_1128.rb:fn37（出力 1 行）: `File.fnmatch("*", "a" * 5000)` が CRuby は true、koruby は false（4096 バイトを超える文字列を黙って false にする）。
- [P3][S] cov_branch33_1128.rb:fn41（出力 1 行）: `File.fnmatch("[]a]", "]")` が CRuby は false、koruby は true（cruby_suspects の fnmatch と同じ件）。
- [P3][S] cov_branch33_1128.rb:gc5（出力 1 行）: Shift_JIS の getc で不正な先頭バイト 0xF0 0x9F の続きを、CRuby は 2 バイトで返し、koruby は 1 バイトで返す。
- [P3][S] cov_branch33_1128.rb:ug23,ug30（出力 2 行）: US-ASCII の IO#ungetc(200) が CRuby は RangeError、koruby は 200 を戻す。UTF-8→UTF-16LE の stream に ungetc("a") して getc すると CRuby は [97]、koruby は [97, 0]。
- [P3][S] cov_branch33_1128.rb:ud22,ud31（出力 2 行）: String#undump の末尾が `\` は CRuby が「invalid escape」、koruby が「unterminated dumped string」。`.force_encoding("")` は CRuby が「unknown encoding name」、koruby が「invalid dumped string; not wrapped…」。
- [P3][S] cov_branch33_1128.rb:at34（出力 1 行）: `attr_accessor :Ä` の writer 名が CRuby は `:Ä=`、koruby は `:"Ä="` と inspect される（シンボルの inspect の差）。
- [P3][S] cov_branch33_1128.rb:ch5-ch8,ch13-ch15,ch20（出力 8 行）: Array#chunk_while / slice_when が、CRuby はブロックなしで「tried to create Proc object without a block」、ブロック付きは遅延（Enumerator::Generator を返し、size は nil、inspect は Generator）。koruby は ブロック無しで「no block given」、ブロック付きでその場で走らせ（ブロックの例外や break が呼んだ時点で出る）、size は 3、inspect は `[1, 2, 3]:chunk_while`。
- [P3][S] cov_branch33_1128.rb:ei10,ei11（出力 2 行）: to_s が nil / Integer を返す Exception の inspect が CRuby は「#<EiN: #<EiN:0x…>>」、koruby は「EiN」。
- [P3][S] cov_branch33_1128.rb:ei24,ei27（出力 2 行）: UTF-16LE のメッセージの Exception#inspect は CRuby が CompatibilityError、koruby は "UTF-8" の文字列。クラスの singleton の to_s を差し替えた匿名クラスで CRuby は「#<#<Class:0x…>: m>」、koruby は差し替えた名前を使う。
- [P3][S] cov_branch33_1128.rb:tr10-tr13,tr21,tr26,tr27（出力 7 行）: String#tr の例外の文言が違う: 範囲エラーは CRuby が `invalid range "z-a" in string transliteration`（koruby は範囲を出さない）、型エラーは CRuby が「no implicit conversion of Integer/Hash into String」・「can't convert Object into String (Object#to_str gives nil)」、koruby は「no implicit conversion into String」。
- [P3][S] cov_branch33_1128.rb:tr54,tr55（出力 2 行）: `"hello".b.tr("l", "é")` / US-ASCII の tr で非 ASCII の置換文字を、CRuby は UTF-8 の "heééo" にし、koruby は先頭バイトだけの "he\xC3\xC3o"。
- [P3][S] cov_branch34_1128.rb:vis13,mp15（出力 2 行）: メソッド本体（`def self.k; private; def m; end; end`）の中の引数なし `private` の効く先が違う。CRuby は呼んだクラスの既定を変えず、koruby は変えて `m` が private になる（CRuby は m を public にする）。
- [P3][S] cov_branch34_1128.rb:vis32,md12,md13,md23,md24（出力 5 行）: `public_method_defined?(:x, 1, 2)` / `method_defined?(:x, true, true)` の 3 引数目を、CRuby master は ArgumentError（given 3, expected 1..2）にするが koruby は「どの可視性でも」の意味で受け付ける。引数 0・4 個のときの文言と例外も違う（CRuby は 1..3 の ArgumentError、koruby は TypeError と false）。
- [P3][S] cov_branch34_1128.rb:ra3（出力 1 行）: `3r % 1i` は CRuby が NoMethodError（Complex の floor）、koruby は Complex を返す。
- [P3][S] cov_branch34_1128.rb:al25（出力 1 行）: `Class.new { alias new2 new }` は CRuby が NameError（インスタンス側に new が無い）、koruby は通す。
- [P3][S] cov_branch34_1128.rb:rn13,rn17,rn29,rn32（出力 4 行）: read_nonblock: 引数 0 個の文言（CRuby 1..2、koruby 1..3）、バッファに Integer を渡したときの文言、9000 バイト書いた pipe から 9000 を要求すると CRuby は 9000 バイト返し koruby は 8192（上限 stackbuf）で止まる、書き込み専用 File の read_nonblock は CRuby が IOError「not opened for reading」、koruby は Errno::EBADF。
- [P3][S] cov_branch34_1128.rb:as15-as17,as41（出力 4 行）: Complex の端点の等差数列の to_a は CRuby が `div` の NoMethodError、koruby は `<=`/`>` の NoMethodError や ArgumentError。`(1..3).step(1) + [9]` は CRuby が Enumerator::Chain、koruby は NoMethodError（ArithmeticSequence#+ 無し）。
- [P3][S] cov_branch34_1128.rb:sb7-sb9（出力 3 行）: `upcase!(:ascii, :fold)` などの不正な option の文言: CRuby は "too many options" / "option :fold only allowed for downcasing"、koruby は全部 "invalid option"。
- [P3][S] cov_branch34_1128.rb:sb21,sb24（出力 2 行）: `(+"\xe9abc").force_encoding("ISO-8859-1")` / Windows-1251 の upcase!/downcase!/swapcase!/capitalize! が、CRuby は 1 バイトのまま大文字小文字を変え、koruby は UTF-8 の 2 バイトに化けた結果を返す（force_encoding で付いた単バイト encoding のバイト列を再解釈していない可能性、未確認）。
- [P3][S] cov_branch34_1128.rb:rb18,rb22,rb23（出力 3 行）: sysread(-1) / pread(-1, 0) の文言（CRuby "negative length -1 given"、koruby "negative length" / "negative string size (or size too big)"）、pread(1, -1) の Errno::EINVAL の文言（CRuby "@ rb_io_pread - path"、koruby "@ pread - "）。
- [P3][S] cov_branch34_1128.rb:ic8,ic10,ic20（出力 3 行）: `File.open(p, "w+").close_read` は CRuby が IOError「closing non-duplex IO for reading」、koruby は黙って成功。`IO.popen("cat", "r").close_write` は CRuby が nil、koruby が IOError。
- [P3][S] cov_branch34_1128.rb:fo10,fo12,fo14,fo19,fo23,fo32,fo33（出力 7 行）: File.open の引数: `"w:UTF-8", encoding:` の「encoding specified twice」・未知の external_encoding・perm/flags に文字列・位置引数の Hash を渡したときのエラーを koruby は出さずに通す。`autoclose: false` の autoclose? は CRuby が true、koruby が false。
- [P3][S] cov_branch34_1128.rb:sw14,sw23,sx1（出力 3 行）: StringScanner: 名前付きキャプチャが 2 回目に失敗した後の named_captures は CRuby が {"a"=>nil,"n"=>nil}、koruby が {}。(?<=b)c の lookbehind は CRuby が scan の始点より前を見ず nil、koruby は前を見て一致。freeze 済みの scanner の scan は CRuby が通し、koruby は FrozenError。
- [P3][S] cov_branch34_1128.rb:cn3,cn4,cn7（出力 3 行）: `Complex(1.5, 0) == Nm.new(1.5)`（Numeric の子で real? が true、coerce あり）は CRuby が TypeError「can't convert Nm into Float」、koruby は true。real? を undef した Numeric の子は CRuby が NoMethodError、koruby は true。他の == が raise するとき虚部が非 0 の Complex は CRuby が比較を呼んで例外、koruby は false。
- [P3][S] cov_branch34_1128.rb:oa8,oa17,oa19,oa22,oa26,oa29-oa31,oa33（出力 9 行）: File.read/write の option の検査が緩い: encoding: "bogus" 未知名は CRuby が警告のみで読み（出力が "é\n" と "\xC3\xA9\n" で違う）、open_args: "r"（文字列）は CRuby が TypeError、mode: と open_args の mode の二重指定・textmode+binmode 同時指定・crlf_newline+lf_newline 同時指定は CRuby が ArgumentError / ConverterNotFoundError、write の mode: 5 は CRuby が ENOENT、flags: File::EXCL は既存ファイルで EEXIST（koruby は検査しない）。
- [P3][S] cov_branch34_1128.rb:oa44,oa45（出力 2 行）: `IO.read(p, encoding: "UTF-8:UTF-16LE", invalid: :replace)` は CRuby が不正バイトを U+FFFD に変換して UTF-16LE にし、koruby は変換せず 1 バイトのまま。invalid: 無しは CRuby が InvalidByteSequenceError、koruby は元のバイト列を返す。
- [P3][S] cov_branch34_1128.rb:mp10（出力 1 行）: load(file, true) 内の `protected`（引数なし）の NameError で、レシーバを CRuby は `#<Object:0x…>`、koruby は `main` と表示する。
- [P3][S] cov_branch34_1128.rb:cl4,cl12（出力 2 行）: `File.open(p, "w:UTF-16") { write "a" }` は CRuby が BOM（254,255）付きで [254,255,0,97]、koruby は BOM 無しの [97]（UTF-16 への変換自体をしていない）。popen "r+" を dup して片方 close_write した後の `$?` は、CRuby では close 後も nil で、koruby は成功の status。
- [P3][S] cov_branch35_1128.rb:ri14,ri15,ri16（出力 3 行）: String#rindex に to_str が nil を返すオブジェクト・nil・Integer を渡すと、CRuby は `can't convert TSnil into String (TSnil#to_str gives nil)` / `no implicit conversion of nil into String`、koruby は `type mismatch: Object given` 系（文字列版の rindex が TypeError の文言を自前で作っている）。
- [P3][S] cov_branch35_1128.rb:in6,in13,pp7（出力 3 行）: `"abc".insert(-5, "X")` の IndexError の添字が CRuby は -4、koruby は -5（元の添字）。insert / prepend に to_str が nil を返すオブジェクトを渡すと、CRuby は `can't convert TSnil into String (TSnil#to_str gives nil)`、koruby は `no implicit conversion of TSnil into String`。
- [P3][S] cov_branch35_1128.rb:el13（出力 1 行）: `"a\r\nb".each_line("\n", chomp: true)` は CRuby が ["a", "b"]（\r\n を 1 組で落とす）、koruby は ["a\r", "b"]。
- [P3][S] cov_branch35_1128.rb:rl27,rl30,rl34,rp9（出力 4 行）: `(..-2**62).last(2)` と `(..2**64).last(2)` は CRuby が末尾 2 値（整数の範囲を FIXNUM の外まで数える）、koruby は [] と TypeError。`(1..10).last(1, 2)` は CRuby が引数の数の ArgumentError、koruby は [10] を返す。`(1..).partition { break }` は CRuby が先頭から回して break で 4 を返し、koruby は to_a で RangeError。
- [P3][S] cov_branch35_1128.rb:rs22（出力 1 行）: `(1..4).sum(1, 2)` は CRuby が ArgumentError（given 2, expected 0..1）、koruby は 11。
- [P3][S] cov_branch35_1128.rb:ta10,ta11,ta12,ta13,ta22,ta23（出力 6 行）: `tally(hash)` の既存の値が Integer 以外（String・Float・nil）や FIXNUM 上限・負数のとき CRuby は TypeError `wrong argument type X (expected Integer)`、koruby は型を見ず、壊れた数値を返す（2**70 は CRuby が 2**70+2 の bignum、koruby は壊れた値。"x" → 63576501674450、2.5 → 4503599627370499、nil → 2）。
- [P3][S] cov_branch35_1128.rb:fc36,fc37,fc38,fc48,fc49,fc50（出力 6 行）: Float#clamp の境界が NaN・Complex・String・Object のとき、CRuby は `comparison of Float with 2 failed: comparator returned nil` 形式の ArgumentError（NaN の境界でも比較して失敗する）、koruby は 1.5 を返す（NaN）か `comparison failed` の文言（String）、Object は `comparison of Float with Object` と CRuby の `Object with 2` で向きが違う。
- [P3][S] cov_branch36_1128.rb:chr bad enc（出力 1 行）: `65.chr("NOPE")` は CRuby が ArgumentError `unknown encoding name - NOPE`、koruby は RangeError `invalid codepoint 0x41 in NOPE`（未知の名前を encoding として引く前に使う）。
- [P3][S] cov_branch36_1128.rb:assoc to_ary bad elem（出力 1 行）: 要素の to_ary が Integer を返すとき、`assoc` は CRuby が TypeError `can't convert Ary into Array (Ary#to_ary gives Integer)`、koruby は無視して次へ進む（[6]）。
- [P3][S] cov_branch36_1128.rb:tr_s bad range / bad range to / nil to_str / int / nil（出力 5 行）: `tr_s` のエラー文言が違う。CRuby は `invalid range "c-a" in string transliteration`（範囲の文字列つき）と `no implicit conversion of Integer into String` / `can't convert NilSep into String (NilSep#to_str gives nil)`、koruby は範囲なし・`no implicit conversion into String`（型名なし）。
- [P3][S] cov_branch36_1128.rb:chomp! nil to_str（出力 1 行）: `chomp!(obj)` で to_str が nil を返すとき CRuby は `can't convert NilSep into String (NilSep#to_str gives nil)`、koruby は `no implicit conversion of NilSep into String`。
- [P3][S] cov_branch36_1128.rb:polar complex 2, polar arity0, polar arity3（出力 3 行）: `Complex.polar(Complex(3, 0), 0)` は CRuby が (3+0.0i)、koruby は (3.0+0.0i)。`Complex.polar()` は CRuby が ArgumentError (given 0, expected 1..2)、koruby は TypeError not a real。`Complex.polar(1, 2, 3)` は CRuby が ArgumentError (given 3, expected 1..2)、koruby は引数 3 つ目を無視して値を返す。
- [P3][S] cov_branch36_1128.rb:minmax blk eq, minmax blk mod（出力 2 行）: ブロック付き `minmax` で最大が同値のとき CRuby は最初の要素（[[1,:a],[1,:a]]）、koruby は最後（[1,:b]）。ブロック内で `a.clear` したとき CRuby は [1, 3]（開始時の要素で比較を続ける）、koruby は [nil, nil]。
- [P3][S] cov_branch36_1128.rb:foreach sep int, File.readlines too many（出力 2 行）: `File.foreach(f, 1, 2, 3)` / `File.readlines(f, "a", 1, 2)` の引数過多は CRuby が `given 4, expected 1..3`、koruby は `given 3, expected 0..2`（パス引数を数えない）。
- [P3][S] cov_branch36_1128.rb:foreach ext enc（出力 1 行）: `File.foreach(f, external_encoding: "UTF-16LE") { }` は CRuby が ArgumentError `ASCII incompatible encoding needs binmode`、koruby は読んで行の encoding を返す。
- [P3][S] cov_branch37_1128.rb:dk22, dk27, st7, st12（出力 4 行）: Data#deconstruct_keys の非 Symbol キーのエラーが CRuby は `#<NoInt:0x…> is not a symbol nor a string` / `1.5 is not …`（inspect）、koruby は `Object is not …` / `Float is not …`（クラス名）。`File::Stat.new(nil)` は CRuby が `of nil into String`、koruby が `of NilClass`。`File::Stat.new(BadStr.new)` の to_str が Integer を返したとき、CRuby は `can't convert BadStr into String (BadStr#to_str gives Integer)`、koruby は `Object` と出す（クラス名が Object になる）。
- [P3][S] cov_branch37_1128.rb:en6, en7, en14, en15, en16（出力 5 行）: `Enumerator.new`（ブロック無し）は CRuby が `tried to create Proc object without a block`、koruby は `…Enumerator object…`。`Enumerator.new(1, :upto, 3)` は CRuby が同じ Proc のメッセージ、koruby は `wrong number of arguments (given 3, expected 0)`。`Enumerator.allocate.send(:initialize, 1)` も同様。未初期化の enumerator の `each { }` は CRuby が ArgumentError `uninitialized enumerator`、koruby は `#<Enumerator: uninitialized>` を返す。
- [P3][S] cov_branch37_1128.rb:en38, en42, en45（出力 3 行）: `[1,2].each.with_index(1).each { }` の戻り値は CRuby が [1, 2]、koruby が `#<Enumerator>`。`(1..3).each_cons(2).each { }` は CRuby が 1..3、koruby が [1, 2, 3]。`[1,2,3].lazy.flat_map { }.each { }` は CRuby が nil、koruby が [1, 2, 3]。
- [P3][S] cov_branch37_1128.rb:pr10, pr13, pr19（出力 3 行）: `IO#pread(-1, 0)` は CRuby が `negative length -1 given`、koruby が `negative string size (or size too big)`。引数 4 個の `pread(1, 2, 3, 4)` は CRuby が `given 4, expected 2..3`、koruby は TypeError。`pread(2, -1)` の EINVAL は CRuby が `@ rb_io_pread - <path>`、koruby が `@ pread - `（関数名とパスが違う）。
- [P3][S] cov_branch37_1128.rb:ad14, ad15, ad23, ad24（出力 4 行）: **【2026-11-29 fix-2 で直した】同上（`korb_float_range_str`）。** 以下は直す前の記録: `IO#advise` の範囲外 Float のメッセージで、CRuby は `float 1e+30`・`float Inf`、koruby は `float 1.0e+30`・`float Infinity`。
- [P3][S] cov_branch37_1128.rb:w19, p14, w22, p16（出力 4 行）: 読み取り専用 IO の `write`（引数なし）は CRuby が IOError `not opened for writing`、koruby は 0。読み取り専用の `print`（引数なし）は CRuby が nil、koruby が IOError。閉じた IO の `write("")` は CRuby が 0、koruby が IOError `closed stream`。閉じた IO の `print`（引数なし）は CRuby が nil、koruby が IOError。
- [P3][S] cov_branch37_1128.rb:w25, w26（出力 2 行）: `"\xE9".b` を iso-8859-1 の IO へ write したとき、UndefinedConversionError のメッセージが CRuby は `"\xE9" to UTF-8 in conversion from ASCII-8BIT to UTF-8 to ISO-8859-1`、koruby は `"\xE9" from ASCII-8BIT to UTF-8`。
- [P3][S] cov_branch37_1128.rb:w51（出力 1 行）: `write` を再定義した IO への `print("a", "b")` と引数なし `print` は、CRuby が write を 1 つずつ（"a"、"b"、空）呼んで `[a][b][]`、koruby は 1 回にまとめて `[ab]`、引数なし print は呼ばない。
- [P3][S] cov_branch38_1128.rb:v13, v26（出力 2 行）: 空の Module / Class で `private :send`（`public :public_send` の後）をしたあと `private_instance_methods(false)` は、CRuby が `[:send]`（Kernel の send を private で複製）、koruby は `[]`（send は dispatch の特例で表に無く、no-op にしている）。
- [P3][S] cov_branch38_1128.rb:v19（出力 1 行）: 特異クラスの特異クラスで未定義メソッドに `private :bogus_x` したときの NameError のメッセージが、CRuby は `for class '#<Class:#<Class:0x…>>'`、koruby は `'#<Class:0x…>'`（`#<Class:...>` が 1 段足りない）。
- [P3][S] cov_branch38_1128.rb:f7, f8, f9（出力 3 行）: 凍結オブジェクトへの ivar 代入の FrozenError で、`#inspect` が例外を投げると CRuby はその RuntimeError がそのまま出る（koruby は FrozenError に差し替えて `#<FRaise:0x…>`）。`#inspect` が String 以外を返すと CRuby は `5` のように to_s した値、koruby は既定の `#<FNonStr:0x…>`。`#inspect` が自分を変更しようとして再入すると CRuby は `FRe:  ...`、koruby は `#<FRe:0x…>`。
- [P3][S] cov_branch38_1128.rb:u12（出力 1 行）: `1.upto(Float::INFINITY).class` は CRuby が Enumerator、koruby が Enumerator::ArithmeticSequence（korb_int_iter のコメントに既知の差として書いてある。`first` / `zip` が値を作らず遅延させるための選択）。
- [P3][S] cov_branch38_1128.rb:c34, c35（出力 2 行）: `Complex("1." + "0" * 70)` は CRuby が `(1.0+0i)`、koruby が nil（`exception: false`）。`Complex("0." + "1" * 70)` は CRuby が `(0.1111111111111111+0i)`、koruby が ArgumentError。korb_cpx_component の Float 成分が 64 バイトのバッファ（`hi - lo >= sizeof buf`）で打ち切るため、70 桁の小数が通らない。
- [P3][S] cov_branch38_1128.rb:st6（出力 1 行）: 存在しないパスの `File.stat` の Errno::ENOENT メッセージが、CRuby は `@ rb_file_s_stat - <path>`、koruby は `@ stat - <path>`（`File::Stat.new` の `@ rb_stat_init` は一致）。
- [P3][S] cov_branch39_1128.rb:bc11（出力 1 行）: `"\xFF\x0F\xF0\x01".b.bit_count(1.5, 2.5)` は CRuby が 2（#to_int で切り捨て）、koruby が TypeError（Float を Integer に暗黙変換できない）
- [P3][S] cov_branch39_1128.rb:dp15（出力 1 行）: `"hello".delete_prefix(o)`（`o.to_str` が nil）の TypeError が、CRuby は `can't convert Object into String (Object#to_str gives nil)`、koruby は `no implicit conversion of Object into String`
- [P3][S] cov_branch39_1128.rb:rn9, rn20, rn26（出力 3 行）: `Random#rand(-2**70)` のメッセージが CRuby は数値、koruby は `a negative Integer`。`rand(:a..:c)` は CRuby が TypeError（Range into Integer）、koruby が Symbol の `-` の NoMethodError。`Random.new.rand(1, 2)` は CRuby が ArgumentError（given 2, expected 0..1）、koruby が 0 を返す
- [P3][S] cov_branch39_1128.rb:cm8（出力 1 行）: `[2**70, Float::NAN].max` の ArgumentError のメッセージの並び（CRuby は `Float with Integer`、koruby は `Integer with NaN`）
- [P3][S] cov_branch39_1128.rb:st16, st21, st24, st25, st27（出力 5 行）: `String(1, 2)` は CRuby が ArgumentError、koruby が "1"。`respond_to?` が例外を投げるオブジェクトを `String()` に渡すと CRuby はその RuntimeError、koruby は TypeError。無名クラスのインスタンスの `String()` の TypeError に出るクラス名が、CRuby は `#<Class:0x…>`、koruby は `Object`
- [P3][S] cov_branch39_1128.rb:hz18（出力 1 行）: `{a: 1, b: 2, c: 3}.zip([1, 2, 3], 4..6, 7.step(9))` の最後の列が、CRuby は 9、koruby は nil（`7.step(9)` の 3 つ目の要素が落ちる）
- [P3][S] cov_branch39_1128.rb:io34（出力 1 行）: UTF-16LE の外部エンコーディング付きの IO に、UTF-16LE の不完全なバイト列（`"x".force_encoding("UTF-16LE")`）を `puts` すると、CRuby は InvalidByteSequenceError、koruby は何も起こさず nil
- [P3][S] cov_branch39_1128.rb:yd17, yd40（出力 2 行）: `Enumerator.new { |y| y.yield(1, ..., 10) }`（引数 10 個以上）の `lazy.map { |*a| a.size }` と `each { |*a| a.size }` が、CRuby は 10（11 個なら 11）、koruby は 1（引数が 8 個を超えると 1 つの配列に畳まれる）
- [P3][S] cov_branch39_1128.rb:yd19（出力 1 行）: `Enumerator.new(3) { }.lazy.size` が CRuby は 3、koruby は nil
- [P3][S] cov_branch39_1128.rb:yd37（出力 1 行）: `Enumerator.new { |y| y.yield(1, 2); ... }.each { |a| raise StopIteration }` が CRuby は StopIteration を投げ、koruby は握りつぶして [] を返す
- [P3][S] cov_branch39_1128.rb:pc15（出力 1 行・末尾に移した）: home の無い `proc { return 1 }` を `[3].map(&pr)` に渡すと、CRuby は LocalJumpError（unexpected return）、koruby は出力の行が丸ごと消える（`t` の中で return が通り抜ける）
- [P1][S] cov_branch40_1128.rb:ch_break（テストから外した）: `(1..20).lazy.map { |x| break :stopped if x == 2; x }.first(3)` を `begin/rescue Exception` で包んでも、koruby は LocalJumpError（break from proc-closure）を rescue できず main まで抜けて終了する（CRuby は rescue できる）
- [P3][S] cov_branch40_1128.rb:cx_to_c_part（出力 1 行）: `"1e+".to_c` が CRuby は (1.0+0i)、koruby は (1+0i)（不完全な指数部のとき実数を Float にしない）
- [P3][S] cov_branch40_1128.rb:fc_cpx_lt / fc_cpx_lt_bad（出力 2 行）: `1.0 < Complex(2, 0)` が CRuby は NoMethodError（undefined method '<' for Complex）、koruby は ArgumentError（comparison of Float with Complex failed）
- [P3][S] cov_branch40_1128.rb:fcoerce_cpx / fcoerce_cpx2 / icoerce_cpx / icoerce_cpx0（出力 4 行）: `1.5.coerce(Complex(1, 0))` は CRuby が [1.0, 1.5]、虚部が 0 でない Complex は RangeError（can't convert 1+2i into Float）。koruby は常に TypeError（can't convert Complex into Float）。`1.coerce(Complex(3, 0))` も CRuby は [3.0, 1.0]
- [P3][S] cov_branch40_1128.rb:fcoerce_tof_bad / fcoerce_tof_nil / icoerce_tof_bad（出力 3 行）: `#to_f` が Float 以外を返したときの TypeError のメッセージが、CRuby は末尾に「 (ToF#to_f gives Integer)」を付け、koruby は付けない
- [P3][S] cov_branch40_1128.rb:sb_incomparable2（出力 1 行）: `[1, 2, 3].sort_by { |x| x == 2 ? :a : 1 }` の ArgumentError のメッセージが、CRuby は「comparison of Symbol with 1 failed」、koruby は「comparison of Integer with :a failed」（比べる順が逆）
- [P3][S] cov_branch40_1128.rb:hd_to_int（出力 1 行）: `{a: 1, b: 2, c: 3}.drop(obj)`（obj は #to_int が 2 を返す）が CRuby は [[:c, 3]]、koruby は TypeError（no implicit conversion of Object into Integer）
- [P3][S] cov_branch40_1128.rb:lg_cycle_uniq / lg_cycle_grep（出力 2 行）: `[1, 2, 1].cycle.lazy.uniq.first(2)` / `[1, 2, 3].cycle.lazy.grep(2..3).first(3)` が CRuby は [1, 2] / [2, 3, 2]、koruby は NotImplementedError（cycle without a count）
- [P1][M] cov_branch41_1128.rb:ac24（テストから外した）: 別々の自己参照配列 `x = [1]; y = [1]; x << x; y << y; x <=> y` が koruby で SEGV（CRuby は 0 を返す。同じ配列どうしの `x <=> x` は通る）。Array#<=> の再帰検出が、別々の循環に効いていないらしい（未確認）
- [P3][S] cov_branch41_1128.rb:sm_toint_big（出力 1 行）: `[..].sample(obj)`（#to_int が 2**70）が CRuby は RangeError（bignum too big to convert into 'long'）、koruby は TypeError（no implicit conversion of ToIntBig into Integer）
- [P3][S] cov_branch41_1128.rb:ac9（出力 1 行）: `[1, 2] <=> obj`（#to_ary が Integer を返す）が CRuby は TypeError（can't convert BadToAry into Array (BadToAry#to_ary gives Integer)）、koruby は nil
- [P3][S] cov_branch41_1128.rb:bn37 / ex17（出力 2 行）: 長いパスの File.basename（9000 バイト）が 8191、File.extname（600 バイトの拡張子）が 511 に切れる（CRuby は 9000 / 601）
- [P3][S] cov_branch41_1128.rb:bi27 / bi28 / br25（出力 3 行）: String#byteindex / byterindex の引数の個数検査が無い。byteindex("l", 1, 2) は CRuby が ArgumentError（given 3, expected 1..2）、koruby は 3 を返す。byteindex()（引数 0 個）も同様に 3、byterindex("l", 1, 2) は nil
- [P3][S] cov_branch41_1128.rb:dv24 / dv25 / rm24（出力 3 行）: `7.div(Complex(1, 0))` と `7.remainder(Complex(2, 0))` が CRuby は NoMethodError（undefined method 'div' / '%' for an instance of Complex）、koruby は TypeError（Complex can't be coerced into Integer）
- [P3][S] cov_branch41_1128.rb:rm8 / rm9（出力 2 行）: `7.remainder(Float::INFINITY)` が CRuby は 7.0（Float）、koruby は 7（Integer。コメントは CRuby が x 自身を返すとしているが master では Float）
- [P3][S] cov_branch41_1128.rb:fr8 / fr9 / fr35（出力 3 行）: `3.14.rationalize("a")` / `rationalize(nil)` / `Rational(7,3).rationalize("a")` が CRuby は NoMethodError（undefined method 'abs' for ...）、koruby は TypeError（not a real）
- [P3][S] cov_branch41_1128.rb:fr18 / fr20（出力 2 行）: `1e-20.rationalize` と `1e-20.rationalize(1e-25)` が CRuby は (1/99999999999999997962) / (1/99999000009999908864)、koruby は両方 (6646139978924579/664613997892457936451903530140172288)（int64 に収まらない分母の扱い）
- [P3][S] cov_branch41_1128.rb:fr28 / fr29 / fr30（出力 3 行）: `3.14.rationalize(Complex(1, 0))` が CRuby は (3/1)、koruby は TypeError（not a real）。`rationalize(Float::NAN)` は CRuby が FloatDomainError（NaN）、`rationalize(Float::INFINITY)` は FloatDomainError（-Infinity）、koruby は両方 (7070651414971679/2251799813685248)
- [P3][S] cov_branch41_1128.rb:as24 / as25（出力 2 行）: `{ Float::NAN => 1 }.assoc(Float::NAN)` が CRuby は [NaN, 1]、koruby は nil（as25 は同じ NaN オブジェクトでも nil。未確認: koruby の assoc の比較が == でなく値の比較になっていないか）
- [P3][S] cov_branch42_1128.rb:hr8 / hr16（出力 2 行）: `{}.replace(obj)` で `to_hash` が Integer を返すと、CRuby は "can't convert ToH into Hash (ToH#to_hash gives Integer)"、koruby は "no implicit conversion of ToH into Hash"（Hash#replace の変換失敗の文面）
- [P3][S] cov_branch42_1128.rb:cy19 / cy25（出力 2 行）: `[1,2].cycle(2**70).size` が CRuby は RangeError（bignum too big）、koruby は 2361183241434822606848。`[1].cycle(obj_with_to_int).size` は CRuby が 2、koruby は NoMethodError（ToI に `<=` が無い。サイズ計算が to_int を通さず直接比較している）
- [P3][S] cov_branch42_1128.rb:cy23（出力 1 行）: `[1,2].cycle.inspect` が CRuby は "#<Enumerator: [1, 2]:cycle>"、koruby は "#<Enumerator: [1, 2]>"（引数なしの cycle の enumerator の inspect にメソッド名が出ない）
- [P3][S] cov_branch42_1128.rb:rm9 / rm25（出力 2 行）: `(nil..nil).minmax` が CRuby は RangeError "cannot get the maximum of endless range"、koruby は "cannot get the minimum of beginless range"（どちらを先に検査するか）。`(1.0...1.0).minmax` は CRuby が TypeError（cannot exclude non Integer end value）、koruby は [nil, nil]
- [P3][S] cov_branch42_1128.rb:rn21（出力 1 行）: `("a"..).min(2)` が CRuby は ["a","b"]、koruby は TypeError "can't iterate from String"（begin が Integer 以外の endless range の min(n)）
- [P3][S] cov_branch42_1128.rb:es14（出力 1 行）: `x=[1,2,3,4]; x.each_slice(2) { |s| r << s; x.clear }` の r が CRuby は [[1, 2]]、koruby は [[1, 2], [3, 4]]（each_slice が先に全スライスを作るため、ブロック内で self を変えても続く）
- [P3][S] cov_branch43_1128.rb:cp31（出力 1 行）: UTF-16LE の String を UTF-16LE の String パターンで `scan(".".encode("UTF-16LE"))` すると、CRuby は 1 件（リテラルに一致）、koruby は 3 件（パターンの '.' が正規表現のメタ文字のまま働く）
- [P3][S] cov_branch43_1128.rb:hx35〜hx37（出力 3 行）: UTF-16LE の Regexp で `Regexp.new('\x41\x00'.encode("UTF-16LE"))` が "A".encode("UTF-16LE") に CRuby は一致、koruby は nil。`'\x{}'` の inspect は CRuby が `/\ x { } /`、koruby は NUL 付きの `/\ x\x00{\x00}\x00/`。`'\x{zz}'` は CRuby が "x{zz}" に一致、koruby は NUL 入りの文字列に一致
- [P3][S] cov_branch43_1128.rb:lp27（出力 1 行）: `require "a" * 5000` の LoadError の文面が CRuby は 5000 文字全部、koruby は約 4096 文字で切れる
- [P3][S] cov_branch43_1128.rb:pv9（出力 1 行）: `Class.new { private_class_method :nosuch }` の NameError が CRuby は "undefined method 'nosuch' for class '#<Class:#<Class:0x…>>'"（singleton class の名前）、koruby は "for class 'Object'"
- [P3][S] cov_branch43_1128.rb:pv20（出力 1 行）: frozen のクラスへ引数なしの `private_class_method` を送ると、CRuby は FrozenError、koruby は何も起きずクラスを返す
- [P3][S] cov_branch43_1128.rb:pv28（出力 1 行）: `Class.new(Pcm) { public_class_method :c, :b }.singleton_methods(false)` が CRuby は []、koruby は [:b, :c]（継承した private なクラスメソッドを public にしたときの写しを singleton_methods(false) に出す）
- [P3][S] cov_branch44_1129.rb:tf14,lr3,rm3,lr8,gs3（出力 5 行）: to_int/to_str が型違い・nil を返したときの TypeError の文面が違う（CRuby "can't convert BadInt into Integer (BadInt#to_int gives String)" / "wrong argument type NilStr (expected Regexp)"、koruby は "no implicit conversion of …" や "…#to_str gives nil"）。`f.gets(BadInt.new)` は koruby が RangeError（bignum too big）、`f.gets(NilStr.new)` は "into String"（CRuby は "into Integer"）
- [P3][S] cov_branch44_1129.rb:tf17（出力 1 行）: `Time.utc(nil, 1, 1)` の TypeError が CRuby "no implicit conversion of nil into Integer"、koruby "no implicit conversion from nil to integer"
- [P3][S] cov_branch44_1129.rb:sc15（出力 1 行）: `"é" <=> "é".b`（同じバイト列で非 ASCII の UTF-8 と ASCII-8BIT）が CRuby 1、koruby -1（エンコーディング番号で決める向きが逆）
- [P3][S] cov_branch44_1129.rb:rm11,rm12,rm16,rm17（出力 4 行）: Regexp#match? の引数検査: `match?("cat", nil)` と `match?("cat","x")` は CRuby が TypeError、koruby は true。`match?()` は CRuby ArgumentError（given 0）、koruby TypeError。`match?("a",0,1)` は CRuby ArgumentError（given 3）、koruby true（引数の個数を見ていない）
- [P3][S] cov_branch44_1129.rb:cd9,cd24,cd25,cd26（出力 4 行）: const_defined? — `"CD1::::X"` は CRuby NameError、koruby false。`const_defined?("X", true, 1)` と引数なしは CRuby ArgumentError、koruby は引数の個数を見ない（cd24 は true、cd26 は前の出力の配列を名前として NameError）。`CD1.const_defined?("::X")` は CRuby false、koruby true
- [P3][S] cov_branch44_1129.rb:sm4,sm20,sm21（出力 3 行）: singleton_methods — `singleton_methods(nil)` は CRuby が false 扱い（[:sub_cm]）、koruby は継承分も返す。引数 2 個は CRuby ArgumentError、koruby は無視して []。`SM1.singleton_class.singleton_methods` が CRuby は Class の特異メソッド（:allocate, :new …）を返し、koruby は []
- [P3][S] cov_branch44_1129.rb:cv14（出力 1 行）: `Object.new.singleton_class.class_variable_get(:@@x)` の NameError の文面が CRuby "in #<Class:#<Object:0x…>>"、koruby "in #<Class:0x…>"
- [P3][S] cov_branch45_1129.rb:aseq-rat-endless,rgb-endless-break（出力 2 行）: `(1r..).step(1/3r).each { break }` が koruby は RangeError "cannot convert endless arithmetic sequence to an array"（Rational の無限 aseq を配列化しようとする）、`(1..).group_by { |x| break x if x > 3; x }` も RangeError "cannot convert endless range to an array"。CRuby はどちらも streaming で break まで走る（(1/1),(4/3),(5/3) と 4）。
- [P3][S] cov_branch45_1129.rb:uniqb-grow2（出力 1 行）: `uniq! { }` の最初の block 呼び出しで self に 50 要素を追加すると、CRuby は追加前の要素だけで判定して変化なし（nil、a.size 54）、koruby は追加分も走査して self を書き換えて配列を返す（hset の cap を超えた分を線形走査する側）。
- [P1][S] **`File.readlines` を引数なしで呼ぶと、引数の数を検査せずに、置かれていない slot の古い値をパスとして読む**（lead 11/29 に P3 から上げた: 渡していない値を読む。再現 trials/2026-11-27-koruby-coverage/repro_readlines_noarg_1129.rb で、CRuby は ArgumentError、koruby は TypeError "no implicit conversion of Integer into String"、つまり前に置かれた Integer を読んでいる。sp3 の dev_sp3 のビルドで確認）。cov_branch45_1129.rb:rl-args,rl-args4（出力 2 行）: `File.readlines`（引数 0）が koruby は引数検査をせず前の呼び出しの値（slot の残り）をパスとして ENOENT、CRuby は ArgumentError "given 0, expected 1..3"。引数 4 個も koruby は "given 3, expected 0..2"（CRuby "given 4, expected 1..3"）。引数 0 のとき slot の古い値を読んでいる疑いがあり、P2 の可能性。
- [P3][S] cov_branch45_1129.rb:rassoc-nul（出力 1 行）: `ENV.rassoc("a\0b")` は CRuby nil、koruby は ArgumentError "bad environment variable name: contains null byte"（CRuby は ENV.key("a\0b") も nil）。
- [P3][S] cov_branch45_1129.rb:sa-len-nil,sa-range-len,sa-str-len,sa-re-nil（出力 4 行）: `s[1, nil] = "Z"`・`s[1..2, 1] = x`・`s["ell", 1] = x`・`s[/l/, nil] = x` は CRuby が TypeError（Integer への変換不可。Range/String/nil）、koruby は第 2 引数を見ずに成功する。
- [P3][S] cov_branch45_1129.rb:sa-frozen-bad-idx（出力 1 行）: `"hello".freeze[10] = "J"` は CRuby が先に範囲を見て IndexError "index 10 out of string"、koruby は FrozenError。
- [P3][S] cov_branch45_1129.rb:si-cap-str,si-cap-big,si-enc-bad,si-enc-bad2,si-enc-nil,si-enc-int,si-kw-bad,si-kw-bad2,si-args2,si-args-hash,si-hash-str,si-empty-kw（出力 12 行）: String.new の引数検査が甘い。capacity: "x" / 2**70 は CRuby が TypeError / RangeError、koruby は無視。encoding: に不明な名前は ArgumentError "unknown encoding name - bogus-enc"、nil / 1 は TypeError、koruby は無視（1 は NoMethodError 'name'）。未知のキーワード foo: 1 は CRuby ArgumentError "unknown keyword: :foo"、koruby は無視。String.new("a","b") は CRuby ArgumentError、`String.new({})` / `String.new({a: 1})` は TypeError で koruby は成功、`String.new(**{})` は CRuby で TypeError（"nil into Hash"）、koruby は "" を返す。
- [P3][S] cov_branch45_1129.rb:tr-args（出力 1 行）: `Time#round(1, 2)` は CRuby ArgumentError "given 2, expected 0..1"、koruby は 2 個目を無視して丸める。
- [P3][S] cov_branch45_1129.rb:nc-utf8（出力 1 行）: `/(?<あ>x)(?<é>y)/.named_captures` の名前の key が CRuby は ASCII-8BIT 相当の "\xE3\x81\x82"（inspect）、koruby は UTF-8 の "あ"・"é"（CRuby は名前の文字列がバイナリで返る形。Regexp#names との整合は未確認）。
- [P1][S] cov_branch46_1129.rb:sidx-argc0（出力 1 行）: `"a".index`（引数 0 個）が ArgumentError にならず「古い slot を読んで」TypeError "no implicit conversion of Integer into String" を出す（CRuby は "given 0, expected 1..2"）。置かれていない値を読む形（File.readlines の引数なしと同じ型）。
- [P3][S] cov_branch46_1129.rb:sidx-argc3,ri-argc2,hsum-argc（出力 3 行）: 引数の個数の検査が無い。`"a".index("a", 0, 0)` は 0、`[1].rindex(1, 2)` は 0（CRuby は "given 3, expected 1..2" / "given 2, expected 0..1"）、`{a: 1}.sum(1, 2)` は 2 個目を無視して TypeError "Array can't be coerced into Integer"（CRuby は "given 2, expected 0..1"）。
- [P3][S] cov_branch46_1129.rb:fdm-cpx,fdm-cpx2（出力 2 行）: `7.5.divmod(Complex(1, 0))` が CRuby は NoMethodError "undefined method 'divmod' for an instance of Complex"（coerce 後に Complex#divmod を呼ぶ）、koruby は TypeError "Complex can't be coerced into Float"。
- [P3][S] cov_branch46_1129.rb:merge-self-lk（出力 1 行）: 受け手の key の #hash が（作った後で）raise するようになった Hash に `merge` すると、CRuby は保存してあるハッシュ値のまま写して成功し、koruby は key を再ハッシュして RuntimeError を伝える。

- [P1][M] **族: 可変長引数の組み込みが引数の数を見ずに、渡していない slot の古い値を読む**（lead 11/29）: `File.readlines`（引数なし）、`"a".index`（引数なし）が ArgumentError にならず、前に置かれた値（Integer）を引数として読んで TypeError になる（cov_branch45 / cov_branch46、再現 trials/2026-11-27-koruby-coverage/repro_readlines_noarg_1129.rb）。同じ形は他にもあるはず: 組み込みを全部、引数 0 個と多すぎで呼んで CRuby と比べる網（cov_argc47）で洗い出す。直すときは、個々に足すより登録側（arity の宣言と argc の検査）で塞げないかを先に見る。
- [P1][M] cov_argc47_1129.rb（**fix-2（2026-11-29）で Time.utc / gm / local / mktime（0・9・11 個以上）、File.expand_path / absolute_path / realpath / realdirpath / dirname / binread、ENV.fetch にも `KORB_ARGC_CHECK` を足した（69 → 62 行）。残りは Integer#[] / pow（速い道なので見送り）・Dir.glob / File.new（キーワードが位置引数に数えられるので見送り）・String の split / scrub / unpack 等ほか。** **2026-11-29 fix-1 で String#index / rindex / byteindex / byterindex / match?・Regexp#match / match?・MatchData#[]・Module の const_get / const_defined? / const_source_location / method_defined? 系 4 種に argc 検査（`KORB_ARGC_CHECK`）を足して 92 → 69 行。登録の arity は `int32_t params_cnt` 1 つ（-1 = 検査なし、それ以外は argc == arity）で、korb_send.c の呼び出し 10 か所が `params_cnt < 0 || == argc` を見るため、範囲（min..max）を登録に持たせるには struct korb_method と呼び出しの道の変更が要る（lead の判断）。当面は関数ごとの `KORB_ARGC_CHECK`**）（47 本目の網。23 receiver・計 916 メソッドを引数 0 個と nil 9 個で呼んだ。不一致 92 行）: 引数の数を検査しない組み込み（上の族）。**引数 0 個で CRuby は ArgumentError、koruby は別の例外（35 件）**: String#byteindex / byterindex / index / rindex（TypeError）、String#match? / Symbol#match?（:ok で返る）、Integer#[] / pow（TypeError）、Regexp#match / match?（TypeError）、MatchData#[]（TypeError）、Object#respond_to?（TypeError）、Class と Module の const_defined? / const_get / const_source_location / method_defined? / private_method_defined? / protected_method_defined? / public_method_defined?（TypeError）、File.absolute_path / binread / dirname / expand_path / new / realdirpath / realpath（TypeError）、Dir.glob（:ok）、ENV.fetch（TypeError）。**引数 9 個（nil）で CRuby は ArgumentError、koruby は :ok か TypeError（多すぎる引数を検査しない。88 件）**: 上の全部に加え String#scrub / split / sum / to_i / unpack / unpack1、Array#fetch / find_index / index / join / max / min / pack / rindex、Hash#default / transform_keys、Range#count / first / last / max / min、Integer#digits / inspect / to_s、Time#getlocal / localtime / round、Complex#rationalize（9 個で koruby も RangeError）、MatchData#named_captures、Object#methods / private_methods / protected_methods / public_methods / singleton_methods、Class と Module の class_variables / constants / instance_methods / private_instance_methods / protected_instance_methods / public_instance_methods、File#pread、ENV.count、Kernel.Array / Float / Hash / Integer / String / eval。9 個だと nil を型変換して TypeError になるものと、無視して :ok になるものがある。直し方の案: 可変長の組み込みの入口で argc の範囲を検査する共通の表（名前 → 最小・最大）を引くか、各関数に argc 検査を足す。
- [P3][S] cov_argc47_1129.rb: koruby に無いメソッド（NoMethodError）は `File#pathconf`（1 件。他の 22 receiver・915 メソッドは CRuby の名前が全部ある）。
- [P3][S] cov_argc47_1129.rb: 引数の検査の族以外の差: `Dir.each_child`（ブロックなしで CRuby は引数 0 個・nil 9 個とも :ok = Enumerator、koruby は ArgumentError）、`ENV.each_with_index`（nil 9 個で CRuby は :ok、koruby は ArgumentError）。
- [P1][M] cov_argc48_1129.rb（48 本目の網。34 receiver・計 408 メソッドを引数 0 個と nil 9 個で呼んだ。不一致 23 行。47 本目が扱わなかった Set・クラスそのもの・Math・Marshal・Comparable・Enumerable・Proc/Method・Encoding・例外・Lazy・ArithmeticSequence・StringIO・File::Stat・Dir など）: 引数の数を検査しない組み込み（上の族）。**引数 0 個で CRuby は ArgumentError、koruby は別の結果（8 件）**: Time.gm / Time.local / Time.mktime / Time.utc（:ok で返る）、例外の set_backtrace（:ok）、Enumerator::Lazy#slice_after / slice_before（:ok）、例外の respond_to?（TypeError）。**引数 nil 9 個で CRuby は ArgumentError、koruby は検査しない（上の 8 件を含め 22 件）**: Set#join（:ok）、String.new（TypeError）、Regexp.compile（TypeError）、Regexp.last_match（:ok）、Time.gm / local / mktime / utc（TypeError）、Proc#parameters（:ok）、Method#[] / call（TypeError）、Method#curry（:ok）、Exception#exception（:ok）、Exception#respond_to?（TypeError）、Exception#set_backtrace（:ok）、Lazy#force（:ok）、Lazy#slice_after / slice_before（:ok）、ArithmeticSequence#first（TypeError）、ArithmeticSequence#last（NoMethodError）。
- [P3][S] cov_argc48_1129.rb: koruby に無いメソッド（NoMethodError）は `Method#box`（1 件。他の 33 receiver・407 メソッドは CRuby の名前が全部ある）。
- [P3][S] cov_argc48_1129.rb: 引数の検査の族以外の差: `Encoding#_dump`（引数 0 個で CRuby は :ok、koruby は ArgumentError。引数 nil 9 個は両方 ArgumentError）。
- [P2][S] cov_argty49_1129.rb: 引数の型を検査せずに通る（引数 1 個 = nil / Object.new / BasicObject.new で CRuby は TypeError か ArgumentError、koruby は :ok）。型の検査が無いと、後で別の所で壊れうる。String#encode(nil)、Array#combination(nil)・repeated_combination(nil)、Array#max / min(Object, BasicObject)、Range#max / min(nil)、MatchData#named_captures（3 通りとも。ArgumentError）、File#set_encoding / StringIO#set_encoding（Object）、File.grpowned?（3 通りとも）、ENV.first(nil)、Regexp.linear_time?(Object, nil)、Proc#parameters / lambda の parameters（3 通りとも。ArgumentError）、Lazy#force（3 通りとも。ArgumentError）。これとは別に、CRuby が引数に対しメソッドを呼んで NoMethodError になる所を koruby は :ok で通すもの（BasicObject）: String#<=>、Hash#dig / except / slice、Time#<=>、ENV.except、Rational#rationalize(nil)。
- [P3][S] cov_argty49_1129.rb: 例外クラスの違い（P2 以外）。koruby が TypeError / ArgumentError / NoMethodError を出す側: String#gsub（3 通りとも CRuby は :ok、koruby は TypeError）、Array#permutation・repeated_permutation(Object, BasicObject)（CRuby :ok、koruby TypeError）、Enumerator#with_index / Lazy#with_index(Object)（CRuby :ok、koruby TypeError）、Encoding._load(Object, nil)（CRuby :ok、koruby TypeError）、ENV の all? / any? / none? / find / each_with_index / max_by / min_by（CRuby :ok か NoMethodError、koruby は ArgumentError）、ENV#inject / reduce(BasicObject)（NoMethodError → TypeError）、File#<<（nil で CRuby :ok、koruby IOError。BasicObject も IOError）、Integer#remainder(Object)（TypeError → NoMethodError）、Time#ceil / floor（Object で TypeError、nil で :ok のところ koruby は NoMethodError）、Time#iso8601 / xmlschema（TypeError → NoMethodError）、Object#singleton_method(Object, nil)（TypeError → NoMethodError）、Class / Module#const_missing(Object, nil)（NameError → NoMethodError）、File#pathconf・Dir.for_fd（TypeError → NoMethodError）、Dir.home(Object)（TypeError → ArgumentError）、Encoding::Converter#putback(Object)（TypeError → NoMethodError）、ArithmeticSequence#last(Object, nil)（TypeError → NoMethodError）、Float#rationalize（3 通りとも NoMethodError → TypeError）、Rational#rationalize(Object, BasicObject)（NoMethodError → TypeError）、Hash#fetch_values(BasicObject)（NoMethodError → KeyError）、MatchData#integer_at(BasicObject)（NoMethodError → IndexError）。
- [P3][S] cov_argty49_1129.rb: BasicObject.new を引数に渡すと koruby だけ NoMethodError になる（81 メソッド。CRuby は別の結果。内部で引数に inspect / respond_to? などを呼んでいる）: String#encode、Range#clamp、Integer#remainder、Float#eql?、Rational#coerce / fdiv、Complex#<=> / coerce / fdiv、Time#ceil / deconstruct_keys / floor / iso8601 / xmlschema、Enumerator#with_index、Class・Module#const_missing、File#pathconf / set_encoding、File.blockdev? / chardev? / empty? / executable_real? / ftype / owned? / path / pipe? / readable_real? / setgid? / setuid? / socket? / sticky? / world_readable? / world_writable? / writable_real? / zero?、Dir.empty? / for_fd / home / scan、ENV の drop / each_cons / each_slice / first / has_value? / take / value?、Kernel.Pathname、Set#subtract、Hash.ruby2_keywords_hash / ruby2_keywords_hash?、Regexp.linear_time? / try_convert、Encoding._load / find、Marshal.restore、Comparable#clamp、Enumerable の drop / each_cons / each_slice / first / take / zip、Proc・lambda・Method の <<・>>・curry、Encoding::Converter#convert / insert_output / putback、Lazy#take / with_index / zip、ArithmeticSequence#eql? / last、StringIO#set_encoding。
- [P2][S] cov_kw50_1129.rb: 知らないキーワード `zzz: 1` を付けると CRuby は例外なのに koruby は :ok（キーワードを黙って捨てる、または位置引数の Hash として読む）。Array#max / min（CRuby TypeError）、MatchData#named_captures・String.new・Time.now・Proc#parameters / lambda の parameters（CRuby ArgumentError: unknown keyword）、Lazy#force（ArgumentError）の 8 件。`**{}`（空のキーワードの展開）は、この 8 件に差は無い。
- [P3][S] cov_kw50_1129.rb: キーワードを付けると koruby だけ例外（CRuby は :ok）。Array#permutation（TypeError）、Enumerator#with_index・Lazy#with_index（TypeError。キーワードを位置引数の offset として読む）、Dir.each_child（ArgumentError。`zzz: 1` と `**{}` の両方）、ENV の all? / any? / each_with_index / find / max_by / min_by / none?（ArgumentError。Enumerable を ENV が引数付きで受けない）、Encoding#_dump（`**{}` とブロックで ArgumentError）。`**{}` が koruby で「引数 1 個」になる族は Dir.each_child と Encoding#_dump（空のキーワードの展開を空の Hash の位置引数として渡している疑い、未確認）。
- [P3][S] cov_kw50_1129.rb: Method#box が koruby に無い（CRuby は引数なし・`**{}`・空ブロックのいずれも :ok、`zzz: 1` だけ ArgumentError。koruby は 3 通りとも NoMethodError）。
- [P3][S] cov_kw50_1129.rb: 例外クラスの違い（どちらも例外）。Float#rationalize / Rational#rationalize（CRuby NoMethodError、koruby TypeError）、Time#iso8601 / xmlschema（CRuby TypeError、koruby NoMethodError）、Dir.home（TypeError / ArgumentError）、Kernel#caller / caller_locations（ArgumentError / TypeError）、Encoding::Converter#putback（TypeError / NoMethodError）、ArithmeticSequence#last（TypeError / NoMethodError）。
- [P3][S] cov_kw50_1129.rb: (c) 空ブロックを渡すと、CRuby で C 実装かつブロックを受けない 775 メソッドのうち、差があったのは Method#box と Encoding の `_dump` だけ（koruby は NoMethodError / ArgumentError）。他は一致（koruby が不要なブロックを黙って捨てる側は CRuby と同じ。なお koruby は stderr に warning: given block not used を出す、stdout の比較には出ない）。
- [P3][S] cov_frz51_1129.rb: 網の範囲。String・Array・Hash・Set・Struct・Data・StringIO・Object・Class・Module の書き換え 207 組（CRuby で凍結なしなら成功・凍結なら FrozenError と確かめた組）。上の P1 以外の 198 件は一致（FrozenError・中身不変）。koruby が落ちた件はなし。
- [P2][S] cov_sub52_1129.rb: 組み込みのメソッドの中から、利用者がサブクラスで上書きしたメソッドを呼ぶかが違う（CRuby と比べて 約 43 行）。(1) **Range のサブクラスが `each` を上書きしても、koruby の Enumerable（first(2) / last(2) / map / select / sort / each_slice / each_cons / each_with_index / zip / to_set / entries / inject / reduce / sort_by / group_by / partition / flat_map / tally / take / drop / find / lazy / filter_map / min(2) / uniq / each_entry）は呼ばない**（CRuby は 25 件で `each` が呼ばれる。koruby は Range の内部の走査に直行、出力 626〜653 行）。Range#to_a は `each` を呼ばず to_a だけ。(2) Range / Regexp のサブクラスの `dup` / `clone` が `initialize_copy` を呼ばない（4 件）。(3) Hash / Struct / Set の `sum` は CRuby で `each` と `respond_to_missing?` が呼ばれるが koruby は `each` のみ（4 件）。(4) koruby だけ呼ぶ: String#encode("UTF-16") が `initialize_copy`、Set#replace・Set#divide が `each`、Exception#== が `to_s`。(5) koruby が呼ばない: Array#delete(x) の `==`、Set#to_set の `each`。
- [P3][S] cov_sub52_1129.rb: 戻り値のクラスが違う（引数 0 個の網、8 receiver・約 760 回。4 件。他は一致）。Hash のサブクラスの `compact` が CRuby は H52、koruby は Hash。`Hash#minmax_by` / `Range#minmax_by` をブロックなしで呼ぶと CRuby は Enumerator、koruby は Array。`Hash#drop_while` をブロックなしで呼ぶと CRuby は Enumerator、koruby は ArgumentError。koruby が落ちた件はなし（出力 180・188・225・305 行）。
- [P2][S] cov_num53_1129.rb: 数値の二項演算の総当たり（13 値 × 26 演算子 × 13 値 = 出力 4536 行、不一致 377 行）。**値が違う 15 件**（CRuby master と 4.0 は同じ）: (1) `0 ** Float::NAN` と `0.pow(Float::NAN)` が CRuby は 0.0、koruby は NaN。(2) `0.remainder(Float::INFINITY)` が CRuby は 0.0、koruby は 0（Integer）。`1.remainder(Float::INFINITY)` が CRuby は 1.0、koruby は 1。(3) `-7.divmod(Float::INFINITY)` と `(-(2**70)).divmod(Float::INFINITY)` が CRuby は [-1, Infinity]、koruby は [0, Infinity]。(4) `Rational(-3,4) % Float::INFINITY`・`.modulo(Float::INFINITY)` が CRuby は NaN、koruby は Infinity。`Rational(-3,4).divmod(Float::INFINITY)` が CRuby は [0, NaN]、koruby は [0, Infinity]。(5) `0.fdiv(Rational(-3,4))` が CRuby は 0.0、koruby は -0.0。`Rational(-3,4).fdiv(-0.0)` が CRuby は -Infinity、koruby は Infinity。(6) `0.0 * Complex(1,-2)` が CRuby は (0.0-0.0i)、koruby は (0.0+0.0i)。`-0.0 * Complex(2,0)` が CRuby は (-0.0-0.0i)、koruby は (-0.0+0.0i)。`Complex(2,0).fdiv(Rational(-3,4))` が CRuby は 虚部 +0.0、koruby は -0.0。(7) `Float::INFINITY <=> Complex(1,-2)` が CRuby は 1、koruby は nil。
- [P2][S] cov_num53_1129.rb: **CRuby は例外なのに koruby は値を返す 120 件**。(1) `Float#pow`・`Rational#pow`（Integer 以外に `pow` は無く CRuby は NoMethodError）を koruby は `**` と同じ値で返す: Float / Rational を receiver にした `a.pow(b)` 76 件（例 `2.5.pow(2)`→6.25、`0.0.pow(0)`→1.0、`Rational(-3,4).pow(-7)`→(-16384/2187)、`Float::NAN.pow(Float::NAN)`→NaN、`Rational(-3,4).pow(Complex(1,-2))`）。(2) Integer の `%`・`modulo` を `0.0` / `-0.0` で割ると CRuby は ZeroDivisionError、koruby は NaN（10 組 × 2 メソッド = 20 件: `0 % 0.0`、`1 % -0.0`、`(2**64) % 0.0` など）。(3) Float の `remainder` を `0` / `0.0` / `-0.0` で呼ぶと CRuby は ZeroDivisionError、koruby は NaN（15 件: `2.5.remainder(0)`、`Float::NAN.remainder(0.0)` など）。(4) `Rational(-3,4) % Float::NAN`・`.modulo`・`.remainder(Float::NAN)` が CRuby は FloatDomainError、koruby は NaN。(5) `Rational(-3,4) % Complex(1,-2)`・`.modulo`・`.remainder`（と Complex(2,0)）が CRuby は NoMethodError、koruby は ((0/1)+(0/1)*i) を返す（6 件）。
- [P2][S] cov_num53_1129.rb: **CRuby は値を返すのに koruby は TypeError 30 件**。Integer の `<<` / `>>` の右辺が Rational(-3,4) か Complex(2,0) のとき、CRuby は Integer に直して計算する（`1 << Complex(2,0)`→4、`-7 >> Complex(2,0)`→-2、`2**64 << Rational(-3,4)`→2**64）が、koruby は TypeError（計 20 件）。`Integer / Float の coerce(Complex(2,0))` が CRuby は [2.0, x.to_f]（例 `0.coerce(Complex(2,0))`→[2.0, 0.0]）、koruby は TypeError（Integer 5 値 + Float 5 値 = 10 件、例 `2.5.coerce(Complex(2,0))`）。
- [P3][S] cov_num53_1129.rb: **例外クラスだけ違う 212 件**（`a.send(op, b)`）。(1) Integer / Float の `<` `<=` `>` `>=` を Complex（Complex(1,-2)・Complex(2,0)）と比べると CRuby は NoMethodError（Complex が比較子を持たないため）、koruby は ArgumentError（receiver Integer 5 + Float 5 値 × 2 値 × 4 演算子 = 80 件）。(2) `divmod`・`div`・`remainder` を Complex に: CRuby は NoMethodError、koruby は TypeError（各 20 件）。Float の `%`・`modulo` を Complex に: 同じ（各 10 件）。(3) Integer の `<<` / `>>` を Float::INFINITY・Float::NAN に: CRuby は FloatDomainError、koruby は TypeError（各 10 件）。Integer の `<<` / `>>` を Complex(1,-2) に: CRuby は RangeError、koruby は TypeError（各 5 件）。(4) Integer の `fdiv` を Complex に: CRuby は RangeError、koruby は TypeError（10 件）。Integer / Float の `coerce(Complex(1,-2))` が CRuby は RangeError、koruby は TypeError（10 件）。(5) `Rational(-3,4).pow(2**64)` と `.pow(-(2**70))`: CRuby は NoMethodError（pow が無い）、koruby は ArgumentError（(P2) の pow の件と同根）。koruby が落ちた件（SEGV・ハング）はなし。CRuby の不具合候補もなし（master と 4.0 は全行同じ。ただし `Float#%` / Integer#% を 0.0 で割る式が ZeroDivisionError になる点は、文書の記述（`10.0 % 0.0 # => NaN`）と違うように見えるが未確認、ここでは両者 4.0 と同じなので候補にはしていない）。
- [P2][S] cov_enc54_1129.rb:succ / dump（出力 107・201・304・398・483 行）: 値か encoding が黙って違う。(1) ISO-8859-1 / Windows-1252 の `"aBc é".succ`: CRuby は `"aBc \xEA"`（末尾の 1 バイトを繰り上げ）、koruby は `"aBd \xE9"`（英数字を優先して繰り上げ）。(2) Shift_JIS `"aBcア".succ`: CRuby `"aBd\x{8341}"`、koruby `"aBc\x{8342}"`（同じ原因、末尾の英数字の扱い）。(3) UTF-16LE / UTF-32BE の `dump`: 中身は同じで encoding が CRuby は ASCII-8BIT、koruby は US-ASCII。
- cov_enc54_1129.rb の注記: 9 組の受け手 × 94 メソッド = 出力 846 行、不一致 8（行 107, 201, 304, 374, 398, 468, 483, 804）。例外クラスだけの違いと koruby が落ちた件はなし。CRuby の不具合候補もなし。
- [P2][S] cov_blk55_1129.rb:ブロックが受け取る値（出力は `cov_blk55_1129.rb` の 255〜1529 行付近）: 6 receiver × メソッド約 56 × 8 形のブロックの総当たり（gen_blk55.rb、出力 2696 行、不一致 73）。(1)（2026-11-29 fix-1 で直した: Set の count / sum、Hash の to_set { }、Hash#inject の |*a|）Set の `count` / `sum` / `to_set` にブロックを渡しても koruby は**ブロックを 1 回も呼ばない**（CRuby は要素ごとに呼ぶ。値は一致して見えるが `count{false}` 等で変わる）。Hash の `to_set { }` も同じ。(2) Hash の `inject(0) { |*a| }` / `reduce`: CRuby は `[0, [:a, 1]]` を渡すが koruby は `[0]` だけ（要素が落ちる）。(3) Hash の `minmax_by`: koruby は 3 回呼ぶ（CRuby は 2 回）。(4) Hash の `sum { |x| x }`: CRuby は最初の 1 回で TypeError だが koruby は全要素にブロックを呼んでから TypeError。(5) Array / Range の `sort { |x| }`: 比較の組の呼ばれる順が違う（CRuby は `2 1 1` / `[2,3] [1,3] [1,2]` の順、koruby は先頭から `1 2` / `[1,2] [2,3]`。ソートのアルゴリズムの違いなので合わせる価値は低い）。
- [P2][S] cov_blk55_1129.rb:戻り値: (1) lambda（2 引数）を渡したとき、CRuby は ArgumentError なのに koruby は値を返す: Hash の `one?` / `take_while` / `drop_while` / `reverse_each` / `minmax_by` / `to_set`、**Struct の `map` / `collect`**（`Struct#each` 系の lambda は「Hash の each 系に lambda」の既知の件 `trials/2026-11-28-koruby-hash-lambda-arity/README.md` の Hash 分と重なる。Struct の map/collect の分は新規）。(2) Hash の `to_set { |x, y| }` は CRuby が `Set[:a, :b]`（ブロックの値）、koruby はブロックを無視して `Set[[:a, 1], [:b, 2]]`。(3) Set の `divide { |x, y| }`（arity 2）の結果: CRuby `Set[Set[1, 2]]`、koruby `Set[Set[2, 1]]`（要素の並びが違う）。
- [P2][S] cov_blk55_1129.rb:break / next の扱い: (1) `chunk_while { break :b }` / `slice_when { break :b }`（Array / Range / Enumerator の 3 receiver × 2 = 6 件）: CRuby はメソッドが返った後に呼ばれたブロックなので LocalJumpError、koruby は `:b` を返す（break を成立させてしまう）。(2) Hash の `inject(0)` / `reduce(0)` の `break :b` / `next :n`: 受け取る値が違う（上の (2) と同じ原因で、`next :n` の 2 回目の引数が CRuby は `[:n, [:b, 2]]`、koruby は `[:n]`）。(3) Set の `count` / `sum` / `to_set` の `break :b`: CRuby は `:b`、koruby はブロックを呼ばないので普通の値（上の「ブロックが呼ばれない」と同じ原因）。
- [P3][S] cov_blk55_1129.rb:例外: Array の `to_h(&->(x, y) {})`（行 `arr to_h l2`）: CRuby は TypeError（要素が配列でない）、koruby は ArgumentError（lambda の arity 検査が先）。他に例外の有無・クラスが違う組はこの 2 件以外なし。
- cov_blk55_1129.rb の注記: 6 receiver（`[1,[2,3],nil]`・Hash・Range・Set・each_slice の Enumerator・Struct）× メソッド（receiver が持つものだけ、約 56 種）× 8 形（`|x|`・`|x,y|`・`|*a|`・`|x,(y,z)|`・lambda 1/2・break・next）= 出力 2696 行、不一致 73（CRuby 2 回で同じ出力を確認）。koruby が落ちた・抜けて終わった件はなし。CRuby の不具合候補もなし。
- [P3][S] cov_eq56_1129.rb:NAN（出力 254・280 行）: 別々に作った NaN 2 つで `a.hash == b.hash` が CRuby は true、koruby は false（eql? は両方 false なので Hash の挙動は変わらない）。CRuby は値で hash を取り、koruby はオブジェクトの同一性で取るらしい。
- cov_eq56_1129.rb の注記: 26 値（1・1.0・-0.0・0.0・0・2**64・(2**64).to_f・Rational・Complex・NaN 2 つ・"a" 4 種・:a・[1]・[1.0]・{a: 1}・nil・true・Struct 2 つ・1..2・1..2.0・Object）の 26×26 組 × 6 演算（`==`・eql?・equal?・hash 比較・`<=>`・`===`）+ Hash（通常・identity）・uniq・`-`・`&`・`|`・include?・tally・Set・group_by など = 出力 808 行、不一致 10 行（CRuby 2 回で同じ出力を確認）。`==` / `<=>` / `===` の差、eql? が真で hash が違う組、koruby が落ちた件はなし。CRuby の不具合候補もなし。
- [P2][S] cov_fmt57_1129.rb:802（出力 1328 行、不一致 1）: `(0.1+0.2).rationalize`（引数なし）が値違い。CRuby `(415716888680356/1385722962267853)`、koruby `(1125899906842624/3752999689475413)`。どちらも to_f が元の Float に戻るが、CRuby のほうが分母が小さい（区間内で最も単純な有理数）。koruby は最も単純でない値を返している。他の 17 値 × (round/floor/ceil/truncate × 桁 7・round half: 4 通り × 桁 7・to_s・to_s(2/16/36)・digits・inspect・to_i・to_r・to_f・format 10 種) は全て一致（例外クラスも含む）。CRuby 2 回で同じ出力を確認、koruby が落ちた件なし、CRuby 候補なし。値が黙って違う 1 件のみ。CRuby が例外で koruby が値の件・例外クラスだけ違う件は 0。
- [P1][S] cov_lazy59_1129.rb（gen_lazy59.rb の skip_k 20 組を外した）: koruby だけが止まる（1 秒の Timeout に掛かる。CRuby は即座に返す）: `[1, 2].cycle.lazy.take_while { _1 < 3 }.flat_map { [_1, _1] }.first(3)`・`.size`・`.inspect`、同 `.uniq.size`・`.uniq.inspect`、同 `.chunk_while { _2 == _1 + 1 }.first(3)`・`.size`・`.inspect`、`[1, 2].cycle.lazy.with_index.flat_map { [_1, _1] }`・`.with_index.uniq`・`.with_index.chunk_while {…}` の first(3)/first/size/inspect。無限（cycle）の入力の Lazy に flat_map / uniq / chunk_while をつなぐと、size や inspect まで先頭から全部評価しにいくらしい（未確認、同じ型の `[1, 2].cycle.lazy.flat_map…first(3)` は NotImplementedError、下記）。
- [P2][S] cov_lazy59_1129.rb:値が違う（出力 12 行）: `X.lazy.with_index.flat_map { [_1, _1] }` と `Enumerator.new {…}.with_index.flat_map { [_1, _1] }` で、CRuby はブロックに要素だけ（`_1` = 要素。`[1,1,2]`）、koruby は `[要素, index]` の組を渡す（`[[1, 0], [1, 0], [2, 1]]`）。(1..)・(1..INF)・[3,1,2,1]・{a: 1, b: 2}・Enumerator.new の first(3) / first / to_a で同じ（`_1` だけ使うブロックで、`with_index` の戻りが 1 引数 [x, i] として渡る側の違い。`with_index.map { _1 * 2 }` は一致している）。
- [P2][S] cov_lazy59_1129.rb:CRuby は値を返すのに koruby は例外（212 行）: (a) `[1, 2].cycle.lazy` に map・select・filter_map・flat_map・zip・each_slice・chunk_while・slice_when・grep・uniq・compact・drop_while をつなぐと koruby は NotImplementedError（156 行、`[1, 2].cycle.lazy.uniq.first` など。`(e = [1, 2].cycle.lazy.uniq; [e.next, e.next])` も）、(b) `[1, 2].cycle.lazy.eager` / `.take(3)` の `.first(3)`・`next` は NoMethodError（34 行）、(c) 非 lazy の `(1..Float::INFINITY).take_while { _1 < 3 }`・`.each_slice(2)` は TypeError（22 行。CRuby は `[1, 2]`、`[[1, 2], [3, 4], [5, 6]]`）、`[1, 2].cycle.each_slice(2).first(3)` は NotImplementedError、(d) `…chunk_while {…}.with_index` の size / inspect が TypeError、`X.slice_when {…}.size` / `.inspect`（slice_when を 2 回つなぐ・zip の後など）が NoMethodError（CRuby は nil と `#<Enumerator: #<Enumerator::Generator:0xX>:each>`）。例外同士でクラスが違うもの 14 行（`(1..INF).take_while{…}.peek` は CRuby が NoMethodError・koruby が TypeError、`cycle.lazy.zip(1..).slice_when{…}.first(3)` は NoMethodError と NotImplementedError、など）もここ。
- [P3][S] cov_lazy59_1129.rb:size と inspect の差（113 行）: (a) `(1..INF).lazy.each_slice(2).size` と `.zip(1..).map {…}.size`・`.zip(1..).take(3).size` は CRuby が Infinity / 3、koruby は nil、(b) `X.lazy.eager.inspect`（filter_map・drop_while・compact を挟むものも）は CRuby が `#<Enumerator: #<Enumerator::Lazy: 1..Infinity>:each>`、koruby は `#<Enumerator: #<Enumerator::Generator:0xX>:each>`、(c) `.slice_when {…}.size` が CRuby は nil、koruby は 1、`.inspect` は CRuby が `#<Enumerator: #<Enumerator::Generator:0xX>:each>`、koruby が `#<Enumerator: [1, 2, 3]:slice_when>`。
- [P1][S] cov_io60_1129.rb:File.open の "w:UTF-16"（出力 9 行: 追加の option が `-`・binmode・textmode・newline: :universal・universal_newline・crlf_newline・invalid/undef・flags: APPEND・perm）: CRuby は BOM（FE FF）を書き UTF-16BE に変換して `"\xFE\xFF\x00x\x00\xE9\x00\n"`、koruby は変換も BOM も無く UTF-8 のまま `"x\xC3\xA9\n"`（crlf_newline では `\r\n` のまま）。書いたデータが黙って違う。
- [P1][S] cov_io60_1129.rb:`File.open(p, "wb", newline: :universal / universal_newline: true / crlf_newline: true)`（出力 3 行）: 両方とも ArgumentError だが、koruby は例外の前にファイルを truncate して中身が空になる（CRuby は元の中身 `"a\xC3\xA9\nb\r\n"` のまま）。open が失敗してもファイルを壊す。
- [P2][S] cov_io60_1129.rb:`File.open(p, "rt", flags: File::APPEND)`（出力 1 行）: CRuby は読んだ中身が `"aé\nb\r\n"`（\r\n のまま）、koruby は `"aé\nb\n"`（textmode の変換が効く。他の "rt" + option の組は両者とも変換）。
- [P2][S] cov_io60_1129.rb:mode 文字列に encoding を含む（"w:UTF-8" "w:UTF-16LE" "w:UTF-16" "w:ISO-8859-1" "w:UTF-8:EUC-JP" "r:UTF-8" "r:ISO-8859-1:UTF-8" "r:bom|utf-8"）+ キーワードの encoding:/external_encoding:/internal_encoding:（出力 24 行）: CRuby は ArgumentError（encoding の二重指定）、koruby は open が通り、キーワードの encoding で読み書きする（例 `"r:UTF-8", encoding: "EUC-JP"` は EUC-JP で読める、`"w:UTF-8", external_encoding: "ISO-8859-1"` は `x\xE9\n` を書く）。
- [P2][S] cov_re62_1129.rb（62 本目、正規表現 79 パターン × 10 文字列 = 790 行、不一致 30）: **CRuby は Regexp.new で RegexpError なのに koruby は通って照合する**: P37 `(?<=a+)b`（371-380）・P77 `(?<=a*)b`（771-780）。CRuby は look-behind の可変長（`+` `*`）を "invalid pattern in look-behind" で拒む。koruby は受け付け、`"aab ab\nAB" =~` は pos=2 などを返す（`(?<=a|bc)b` のような選択の可変は CRuby も通るので一致）。既出: 「正規表現の検査と警告（Onigmo）(1) look-behind の長さの検査」と同じ。
- [P2][S] cov_re62_1129.rb:P43 `(?<a>\g<a>)`（431-440）: CRuby は Regexp.new の時点で RegexpError（never ending recursion）、koruby は Regexp.new が通り、=~ / scan / gsub のたびに RegexpError。既出: 「左に自分を呼ぶ部分式 `(?<x>\g<x>?a)` の誤りの出る時点」と同じ。
- 62 本目の他の 760 行（文字クラス・量指定・アンカー・先読み・後読み（固定長・選択）・名前付き・再帰 `\g`・原子的・条件・不在演算子・オプション・後方参照・Unicode の `/i`・`ß`/`ss`・合成文字・不正パターン 7 種）は一致。位置・捕獲・置換の値の差は 0、koruby が落ちた・止まった組は 0、Regexp::TimeoutError は CRuby・koruby とも 0 件。
- [P2][S] cov_marshal63_1129.rb（63 本目、Marshal の dump / load の総当たり: 76 値 + 不正な入力 15 本 = 出力 305 行、不一致 3）: **dump のバイト列の差は 0 件**（76 値のうち dump できる 69 値の全てで、koruby の dump が CRuby と同じバイト列。Integer の境界・Bignum・Float・Rational/Complex・文字列の encoding 各種・Symbol のリンク・Hash の default/compare_by_identity・Range・Struct/Data・ivar 付き・marshal_dump/_dump・サブクラス・extend・Time・Encoding・Class/Module・Regexp・例外を含む）。dump できない 7 値（Proc・無名クラス・無名クラスのインスタンス・IO・singleton メソッド付きオブジェクト・Method・Binding）の例外クラスも一致。
- [P3][S] （lead 11/29 に P1 から下げた: Encoding オブジェクトが凍結されていないだけで、読んだ値は同じ Encoding）cov_marshal63_1129.rb:63 enc-utf8（行 254-255）: **`Marshal.load` が返した `Encoding::UTF_8` が frozen? false**（CRuby は true）。koruby の dump → load も CRuby のバイト列の load も同じ。load は Encoding の実体を返す（eq は true）が凍結されていない。他の値の frozen? は一致。
- [P3][S] cov_marshal63_1129.rb:68 exception（行 276）: CRuby のバイト列（RuntimeError.new("boom")）を load して、もう一度 dump したバイト列が元のバイト列と **CRuby は一致しない（false）、koruby は一致する（true）**。load した例外の中身（bt など）の持ち方が違う。何が違うかは未調査（dump の差は元の値では 0 なので、load 後の内部状態の差）。
- 63 本目の他の 302 行（往復の結果・CRuby のバイト列の load・リンク・自己参照・不正入力 15 本の例外クラス）は一致。koruby が落ちた・止まった組は 0。往復の結果が違うのは Encoding の frozen? の 1 件のみ（上の P1 と同じ原因）。
- [P1][M] cov_sig64_1129.rb（出力 1848 行 = 仮引数 80 形 × 実引数 22 形 + attr_writer 22。不一致 176。koruby が落ちた・止まった組は 0。**通常の `def` は 22 形すべて一致**、差は `define_method`（lambda と proc の両方、同じ 58 組ずつ）と `(a, ...)` の転送だけ）: **CRuby は ArgumentError なのに koruby が通し、足りない引数を黙って nil / 別の位置に束縛する 58 件**（値が違うのではなく、片方が例外）。`define_method` の仮引数が **後ろの必須引数を持つ形** のとき、必須数を後ろの分だけ数え損ねている。組: `(a = 1, b)` に `()`・`(*[])`・`(**{})` → koruby は `[1, nil]`（CRuby は expected 1..2）、`(*r, z)` に `()` → `[[], nil]`、`(a, *r, z)` と `(a, b = 2, *r, z)` に `(1)` → `[1, [], nil]` / `[1, 2, [], nil]`（expected 2+）、同 `(k: 9)` / `({k: 9})` / `("k" => 9)` → `a` にその Hash が入る、`(a, b = 2, *r, z, k:, l: 3, **kw, &blk)` に `(1, k: 9)` → koruby は `[1, 2, [], nil, 9, 3, {}, nil]`（CRuby は given 1 expected 2+; required keyword: k）。`(a, ...)` を転送する `def fwd2(a, ...) = n(a, ...)` に `(k: 9)`・`(**{k: 9})`・`("k" => 9)` → koruby は a にキーワードの Hash を取って通す（`[[], {k: 9}, nil]`）、CRuby は given 0, expected 1+。通常の `def (a, *r, z)` では起きないので、define_method 側の arity 検査（と転送の a の検査）が別経路。
- [P1][M] cov_defm66_1129.rb（出力 4945 行 = メソッドを作る 15 経路 × 仮引数 14 形 × 実引数 22 形 + meta（arity / parameters）。不一致 316。koruby が落ちた・止まった組は 0）: **CRuby は ArgumentError なのに koruby が通す 105 件**。64 本目と同じ原因（define_method の後置必須引数の数え損ね、`(a, ...)` の kw を位置引数にする）が、`define_method` のどの形でも出る。経路ごと（一致 = 差 0）:

  | 経路 | 差 | 代表 |
  |---|---|---|
  | 1 `define_method(:m) { }` | 15 | `(a = 1, b)` に `()` → `[1, nil]`、`(a, *r, z)` に `(1)` → `[1, [], nil]` |
  | 2 `define_method(:m, &lambda)` | 15 | 1 と同じ 15 組 |
  | 3 `define_method(:m, proc)` | 15 | 同じ |
  | 7 `define_singleton_method` | 15 | 同じ |
  | 8 `Module.new { define_method }` を include | 15 | 同じ |
  | 15 `def m(a, ...) = orig(a, ...)` | 30 | `(a)` / `(a, &blk)` 等 14 形に `(k: 9)`・`(**{k: 9})`・`("k" => 9)`・`(:s => 1, k: 9)` → koruby は a に Hash を取って通す（CRuby は given 0, expected 1+）。うち 30 組は値で通る、残り 26 は例外同士（P3 の文言） |
  | 4 UnboundMethod / 5 Method を define_method / 6 alias_method / 9a・9b super / 10 bind_call / 11 to_proc / 12 curry / 13 `(*, **, &)` / 14 `(...)` | 0 | 全 22 形一致（`def` 由来の引数検査が効く経路は全て一致） |

  つまり **ブロック / lambda / proc を本体にする define_method（経路 1・2・3・7・8）と `(a, ...)` の転送だけ**が差で、`def` を経由する経路（4〜6・9〜14）は一致。1・2・3・7・8 は同じ 15 組: `(a = 1, b)` 3（`()`・`(*[])`・`(**{})`）、`(a, *r, z)` 9、`(a, b = 2, *r, z, k:, l: 3, **kw, &blk)` 3。
- [P1][M] cov_defm66_1129.rb: **束縛された値の差は 0 件**（CRuby も値を返した組は全て同じ値）。差 316 は全て「片方が ArgumentError」か文言違い。
- [P3][S] cov_defm66_1129.rb: `arity` / `parameters` の差 0 件（14 形 × 全経路の meta 行が一致。curry は arity 確定の 5 形のみ）。
- [P3][S] cov_defm66_1129.rb（文言のみ 211 件）: 経路 1・2・3・7・8 が各 37、経路 15 が 26。64 本目と同じ: `(a = 1, b)` は koruby `expected 0..2`（CRuby `1..2`）、`(a, *r, z)` 系は `expected 1+`（CRuby `2+`）、必須キーワードの `; required keyword: k` 欠落、`(**nil)` の `no keywords accepted`。経路 15 は `(a, ...)` に kw だけを渡したとき koruby が `given 1, expected 0`（CRuby は `given 0, expected 1+`）。
- [P3][S] cov_sig64_1129.rb（118 件）: ArgumentError の文言だけ違う。(1) define_method の `(a = 1, b)`: koruby は `expected 0..2`（CRuby は `1..2`）、`(a, *r, z)` 系は `expected 1+`（CRuby は `2+`）。(2) 必須キーワードがあるとき CRuby は `expected 0; required keyword: k` を付けるが koruby は付けない（`(k:)`・`(a, k:)` に位置引数を渡した 88 行）。(3) `(**nil)`・`(a, **nil)` にキーワードを渡すと CRuby は `no keywords accepted`、koruby は `given 1, expected 0` / `given 0, expected 1`（18 行、どちらも define_method 側）。
- 64 本目の他の 1672 行は一致（`def` の全形・`ruby2_keywords`・`(...)`・`(*, **, &)`・attr_writer・`*r` へのキーワード→Hash 化・フラグ）。通常の `def` と define_method で挙動が分かれるのが要点。
- [P1][M] cov_flow67_1129.rb（出力 1803 行 = 制御 6 種 `break 1`/`next 2`/`return 3`/`raise`/`throw :t, 4`/`retry` × 構造 17 種の 1 段 102 + 2 段 1701（`return` の 2 段で eval を含む組 33 は下の P1 のため除外）、不一致 332。gen_flow67.rb）**行き先・戻り値が違う（68 行）**: Enumerator のジェネレータ（`Enumerator.new { |y| ... }.next`）と Fiber の中の `break` / `throw`。(1) `break` が Enumerator のブロックに直接ある組（`break > enum` と、これを 1〜2 段に重ねた 17 組）: CRuby は `LocalJumpError`（reason `:break`）、koruby は `StopIteration`。(2) `break` が Fiber の中（`break > fiber` 系 17 組）: どちらも `LocalJumpError` だが koruby は `reason` が nil（CRuby は `:break`）。(3) `throw :t, 4` が Enumerator の中（`throw > enum` と重ね 17 組）: CRuby は `UncaughtThrowError`（別 fiber から外側の catch は見えない）、koruby は `StopIteration`。(4) `throw > fiber > loop` / `throw > fiber > while`: CRuby は UncaughtThrowError、koruby は `RuntimeError "LIMIT"`（Fiber 内の throw が外へ抜けず loop が回り続ける）。既知の件（eval の return・lazy の break・chunk_while の break）とは別。他の `break` / `next` / `return` / `raise` の 1 段・2 段の組（ensure・rescue・while・loop・each・proc・lambda・define_method・Method#to_proc・instance_exec・catch・eval を通り抜ける形）は戻り値・行き先が全て一致
- [P1][S] cov_flow67_1129.rb: **`rescue` の実行が違う（6 行）**: CRuby は `break` / `throw` を proc・Fiber・Enumerator の中の `begin; 制御; rescue; 記録; end` の rescue で受ける（`break` は break 時点で LocalJumpError が起き、`throw` は UncaughtThrowError が起きるので rescue が走り記録が `[:resc]`）が、koruby は rescue が走らず記録が `[]`（`break > rescue > proc`・`break > rescue > enum`・`break > rescue > fiber`・`throw > rescue > enum`・`throw > rescue > fiber`・`throw > fiber > rescue`）。`ensure` の実行の差は 0（ensure を通り抜ける全 4 種 × 全構造で一致。`retry` 側の記録の差 25 行は下の P2 の SyntaxError の組）
- [P2][S] cov_flow67_1129.rb: **CRuby は例外なのに koruby は通す（`throw` 30 行 + `retry` 228 行）**: (1) `throw :t, 4` を Fiber の中で（`throw > fiber` と重ね 29 組）: CRuby は `UncaughtThrowError`、koruby は例外を出さず `:ok, nil`（戻り値は 4 でなく nil。外側の catch に届いたかは未確認）。(2) `break > enum > loop`: CRuby は LocalJumpError、koruby は `:ok, []`。(3) **`retry` を rescue 節の中のブロック（`[1].each { retry }` など）や、その中の `ensure` 節・Enumerator・Fiber の中に置く**: CRuby は `eval` 内で `SyntaxError`（Invalid retry）、koruby は構文として受け付けて実行する（1 段 12 組 = each・loop・lambda・proc・dm・iexec・fiber・ewo・then・catch・map・enum と、2 段 216 組。結果は `:ok, nil` が 81、Enumerator / Fiber を含む 30 は `StopIteration` / `LIMIT`）。`retry` が直接の rescue 節にあるときだけ CRuby と一致
- [P2][S] cov_syn68_1129.rb（出力 791 行 = 制御キーワード 18 種 × 置く場所 25 種 450 + 個別断片 341（番号付き引数と `it`・代入できない名前・重複名・匿名引数 / `...`・`BEGIN`/`END`・alias/undef・def/class の置き場所・`defined?`・パターンの変数重複など）、gen_syn68.rb。不一致 9）**CRuby は SyntaxError なのに koruby は受け付ける（2 行: 751, 752）**: `begin; 1; rescue; [1].each { retry }; end`（値 1）と `begin; raise 'x'; rescue; -> { retry }; end`（Proc を返す）。rescue 節の中でも、ブロック・lambda を挟んだ `retry` は CRuby が SyntaxError にする（67 本目の retry の件と同じ族。重なる）。同じ族の他の断片（`retry` を `def` / block / ensure / else / 括弧 / `x = 1 rescue retry` など）は全て一致。
- [P2][S] cov_syn68_1129.rb: **例外のクラスが違う（7 行: 152, 153, 169, 170, 171, 172, 297）**: (1) `class Zx; super; end` / `module Zx; super; end` / `class << self; super; end`（3 行）CRuby は NoMethodError、koruby は NameError。(2) `eval("super")` と `Object.new.instance_eval("super")`（2 行）CRuby は NoMethodError、koruby は NotImplementedError。(3) `Class.new { define_method(:zz) { super } }.new.zz` CRuby は RuntimeError（implicit argument passing of super from method defined by define_method()）、koruby は NoMethodError。(4) define_method のブロック内の `undef zz_none` CRuby は NameError、koruby は TypeError。他の組（`BEGIN`・`END`・`redo`・`next`・`break`・`return`・`yield`・`alias`・`undef`・`def`/`class`/`module` の入れ子・`it`/`_1`）はどの場所でも SyntaxError か値・例外が一致。
- 68 本目の他の 782 行は一致: 番号付き引数と `it` の混在・入れ子、`self = 1` / `nil = 1` / `$1 = 1` / `@1 = 1` / `_1 = 1`、重複した引数名・キーワード、匿名の `*` `**` `&` `...` の置き場所、BEGIN/END の位置は全て一致。CRuby は受け付けるのに koruby が SyntaxError にする（P1 相当）組は 0 件、koruby が落ちた組も 0 件。
- [P3][S] cov_struct69_1129.rb（69 本目、Struct / Data の定義 12 形 × 作り方 11 形 × 操作 約 30 = 出力 2382 行、不一致 10 = 全て文言のみ。値の差 0・CRuby と通る / 例外が逆になる組 0・koruby が落ちた組 0）: (1) **`case v; in [x, y]` / `in {a:}` が外れたときの NoMatchingPatternError の message**（出力 782, 813, 846, 879, 1636, 1637, 1677, 1711, 1744 行）: CRuby は `#<struct Struct::Named69 a=1>: [1] length mismatch ...` / `#<data a=1>: ...`（receiver の inspect）、koruby は `#<Struct::Named69:0x…>` / `#<#<Class:0x…>:0x…>`（既定の Object#to_s、Struct / Data の inspect を使わない）。対象は `Struct.new("Named69", :a)`（メンバ 1 個で `[x, y]`）と Data（`D()` の `in {a:}`、メンバ 1 個の `in [x, y]`）。(2) `Struct.new(:a, :b, keyword_init: true).new(1, 2, 3)`（出力 315 行）: ArgumentError の message が CRuby "wrong number of arguments (given 3, expected 0)"、koruby "struct size differs"（keyword_init: true で位置引数 3 個。位置引数 1〜2 個の組は一致）。既存の項目との重複は無い（`grep Struct\|Data` で確認、deconstruct_keys の非 Symbol キー等は別件）。
- 69 本目の他 2372 行は一致: Struct の keyword_init 3 形・Named・block・initialize を上書きするサブクラス、Data の通常 / メンバ無し / block / initialize 上書き 2 形 / サブクラスの全定義 × `new` の位置・キーワード・Hash を位置で・`[]`・無いメンバ・個数違いの値と例外（`[5]` の IndexError・`[:z]` の NameError・with・凍結・dup・each・dk・dig・values_at・to_h ブロックを含む）。
- [P1][S] cov_vis70_1129.rb（70 本目の網。(A) 可視性 18 定義 × 呼び方 約 85 形（public/private/protected の def・節・後付け・配列・define_method・attr_accessor・alias・setter だけ private など）、(A2) トップレベル・module_function・private_class_method・private_constant・自動 private、(B) include/prepend/継承/特異メソッド 7 層の 128 組 + refinement 64 組 + 個別 70 組、(C) method_missing / respond_to_missing? 4 クラス × 約 40 呼び。出力 3262 行、不一致 38。koruby が落ちた組は 0）: **呼べてはいけないのに呼べる（private / protected の抜け）= 出力 1562, 1565 行**: `Class.new.private(:to_s)`・`Module.new.module_function`・`Class.new.public` が public で通る（CRuby は private のため NoMethodError）。`respond_to?(:private)` / `respond_to?(:module_function)` が true（CRuby は false）。todo の cov_branch20_1128.rb:send_mod_priv2（Module.new.public_send(:module_function)）と同根（既出）。ユーザ定義の private / protected（A の 18 定義 × `o.m`・`self.m`・`m`・send・public_send・&.・method・instance_eval・別インスタンス・サブクラス・super・setter・Symbol#to_proc・defined?）は全 1,500 行ほど一致で、抜けは 0。
- [P1][S] cov_vis70_1129.rb: **ancestors の差 = 出力 2603 行（B2「parent includes after child」）**: `class S5b < S5a; include T1; end` の後で `S5a` に `include T1` すると、CRuby の S5b.ancestors は [S5b, T1, S5a, T1]・`who` は [:T1, :T1]、koruby は [S5b, S5a, T1]・[:T1]（重複を消す）。todo の「後から superclass に include したモジュールが 2 回出る形の ancestors（段 2 待ち）」と同一（既出）。探索の順の他（include/prepend/特異メソッドの 7 層 128 組 × who・ancestors・owner・super_method、refinement 64 組 × who・send・public_send・method・&:who・respond_to?、super の連鎖・暗黙 super の引数・define_method の super・remove/undef_method・フック順・循環 include の例外）は全て一致。呼ばれる定義が違う組は 0。
- [P1][S] cov_vis70_1129.rb: **呼べるはずが呼べない = 出力 3248 行**: `to_str` を method_missing + respond_to_missing? だけで持つ値を `File.join("x", c)` に渡すと、koruby は TypeError "no implicit conversion of Object into String"（CRuby は "x/str"）。`"a" + c` と `"q".include?(c)` は一致（File.join の変換だけ method_missing を通る respond_to_missing? を見ていない）。
- [P2][S] cov_vis70_1129.rb: **反射の差 = 出力 3060, 3136, 3174 行**: `respond_to_missing?` が true を返すだけのオブジェクト（MM1 / MM3 / MM4）の `singleton_method(:zz)` が、CRuby は NameError "undefined singleton method 'zz' for '#<MM1:0x…>'"、koruby は `#<Method: MM1#zz(*)>` を返す（`method(:zz)` / `public_method(:zz)` は一致）。respond_to? / instance_methods / method_defined? / owner / instance_method の反射は A の 18 定義 × 約 25 形で全て一致。
- [P3][S] cov_vis70_1129.rb: **文言だけの差 = 出力 31 行**: (1) method_missing / respond_to_missing? を定義したクラス（MM1・MM2・MM3）の NoMethodError / NameError の message が、CRuby は "… for an instance of MM1"、koruby は "… for #<MM1:0x…>"（受け手を inspect する。3063, 3066, 3070, 3071, 3073, 3101, 3104, 3105, 3107, 3108, 3109, 3111, 3138〜3150, 3153, 3154 行 = 28 行。MM4（method_missing が常に値を返す）と、定義の無い普通のクラスは一致。条件は未確認で、method_missing を持つクラスの組だけに出た）。(2) 3230 行: 直前に `Object.new.method_missing(:x)`（private 呼び）をした後の `Object.new.send(:method_missing, :x)` が、CRuby は "private method 'x' called for an instance of Object"（直前の呼びの可視性が残る）、koruby は "undefined method 'x' for an instance of Object"。(3) 1511 行: 無い名前の `private_class_method` の NameError が CRuby "for class '#<Class:PC70>'"、koruby "for class 'Object'"（既出 cov_branch22_1128.rb:pcm missing と同族）。(4) 1578, 1579 行: 特異クラスの未定義メソッドの NameError で、CRuby は `'#<Class:#<BZ0:0x…>>'`、koruby は `'#<Class:0x…>'`（既出 cov_branch38_1128.rb:v19 と同族）。
- 70 本目の他の 3224 行は一致: private / protected / public の 18 種の定義 × `o.m`・`o&.m`・send・`__send__`・public_send・`method.call`・`public_method`・instance_eval / exec（ブロックと文字列）・同じクラスの別インスタンス・サブクラス・別クラス・super 経由・private / public / protected の付け替え（`private :m` / `public :m` を継承側で）・setter（`o.m = 1`・`self.m = 1`・`&.m =`・send）・`defined?`・`respond_to?(, true)`・`instance_methods(false)` 系・`method_defined?` 系・`o.methods` 系、トップレベル def の private、module_function（引数あり・なし・後からの再定義）、private_class_method（配列・def self・`class << self; private`）、private_constant（`PK::A`・const_get・`class_eval` 文字列 / ブロック・サブクラス・モジュール経由）、initialize 系の自動 private、method_missing の 4 形 × 約 40 呼び（BasicObject 継承・クラスメソッド・kwargs・ブロック付き・暗黙変換 to_ary / to_proc・singleton / prepend / module 内）。CRuby の不具合候補は 0 件。
- [P2][S] cov_thr71_1129.rb: **Thread / Mutex / Queue の値・例外の差 = 出力 85, 116, 117, 121, 165, 172, 195, 201, 202, 265, 305, 361, 472 行**: （2026-11-29 fix-1 で直した: (1) Thread#dup / clone、(3) Queue#pop(timeout: 負)、(8) Thread.exclusive。Mutex.new(1) / CV.new(1) は korb_send の `.new` 特例（引数を渡さない 3 か所）なので見送り）(1) `Thread.current.dup` / `clone` が CRuby は TypeError（201, 202）、koruby は同じ Thread を返す。(2) `Mutex.new(1)` / `ConditionVariable.new(1)` が CRuby は ArgumentError、koruby は通す（265, 472）。(3) `Queue#pop(timeout: -1)` / `SizedQueue#pop(timeout: -1)` が CRuby は nil、koruby は ArgumentError（305, 361）。(4) `Thread.handle_interrupt(Object.new => :never) {}` は CRuby が通して 1、`handle_interrupt({}) {}` も CRuby は 7、koruby は TypeError / ArgumentError（116, 117）。`Thread.pending_interrupt?(1)` は CRuby が false、koruby は TypeError（121）。(5) `th.join(-1)` が CRuby は nil、koruby は th（85）。(6) `Thread#name` の戻りが CRuby は frozen、koruby は frozen でない（165）。(7) `Thread.current.priority = 1` の後に作った Thread の priority が CRuby は 1（継承）、koruby は 0（172）。(8) `Thread.respond_to?(:exclusive)` が CRuby は false、koruby は true（195）。
- 71 本目（Thread / Mutex / ConditionVariable / Queue / SizedQueue / ローカル変数・477 組）の他の 464 行は一致: koruby が落ちる・止まる（:timeout）組は 0（P1 無し）、koruby の 3 回の走行で結果が変わる組は 0。
- [P1][S] cov_hash72_1129.rb:arrkey:118（出力 1323 行、Hash 1892 行中 4 件）: キーの Array を後から変えた（rehash 前の）Hash で `h.each { |k, v| h.shift }` を呼ぶと、CRuby は中身が `{[1, 2] => 1, b: 2}` のまま（戻り値も同じ）、koruby は先頭から shift して空 `{}` になる。中身が呼んだ後で違う。rehash 前のキーの扱いの既知の差（上の「中身を変えた Array のキーが ... 偶然引ける」と同族、直さない方針）と重なる。arrkey_rh（rehash 後）と他の kind は一致。
- cov-72（cov_hash72_1129.rb、11 種 × 172 操作 = 1892 行、不一致 4）: 戻り値だけが違う [P2] 件・結果の inspect の差 [P3] 0 件・koruby が落ちた件 0。default / default_proc / compare_by_identity の dup・clone・Marshal・freeze・反復中の変更は全て一致。
- [P1][S] cov_fn73_1129.rb:r2i4（出力 rg: "r2i4"）: **【2026-11-29 fix-2 で直した】`korb_io_wr_p` が universal newline の stream で読み込み済みの先読みを戻さなかった。生の bytes に戻してから lseek する（`korb_io_unconvert_rest`）。t/hand/fix2_misc_1129.rb（CRLF のファイルも）。** 以下は直す前の記録: `File.open(f, "r+t") { |f| f.gets; f.write("Z"); f.rewind; f.read }` で、CRuby は読んだ位置（先頭行の次）に書いて `"line1\nZine2\nline3\n"`、koruby は書き込みがファイルの末尾に付いて `"line1\nline2\nline3\nZ"`（データが違う）。"r+"（t なし）の同じ手順（r2i1・r2i3）は一致するので、テキストモード（`t` / univ）のときの io_unread（korb_io_wr_p の `!rep->univ` の条件）が効かない形。
- [P1][S] cov_fn73_1129.rb:rp34: **【2026-11-29 fix-2 で直した】dironly の枝で `tail = slash + 1` を `head[1] = '\0'` の前に取っていて、NUL に切られた（`cur + 1` から取る）。** 以下は直す前の記録: `File.realdirpath("/nonexistent_zz")` が CRuby は `"/nonexistent_zz"`、koruby は `"/"`（最後の要素が消える）。`/` 直下の存在しない 1 要素のときだけ（realdirpath("newfile") のような相対や、`/nonexistent_dir_zz/x` の ENOENT は別）。korb_file_realpath の dironly の手作業の解決（`slash == head` の枝）の疑い。
- [P2][M] cov_fn73_1129.rb:pu18〜pu22（出力 1 行ずつ）: `puts "あ".encode("utf-16le")`・`puts "a\n".encode("utf-16le")`・`puts "a\n".encode("utf-32be")` などを `$stdout = StringIO.new` に書くと、CRuby は文字列のバイトをそのまま書く（末尾が改行の判定は文字単位）が、koruby は `Encoding::CompatibilityError (UTF-16LE and UTF-8)`。StringIO の write が encoding を合わせにいく（IO の write 側ではなく StringIO のほう）。pu60（File への書き込み）は一致。
- [P2][S] cov_fn73_1129.rb:pu4・pu5・pu11・pu8: **【2026-11-29 fix-2 で直した】(1)(2)(3) は StringIO#puts の話（IO#puts の C は元から一致）: 空の配列は何も書かない・to_ary が Array でない値を返すと TypeError・to_s が文字列でないときの `>` の重複を直した（`__obj_info`）。StringIO#write も同じ形。t/hand/fix2_puts_1129.rb。** 以下は直す前の記録: (1) `puts []` が CRuby は何も書かない（""）、koruby は "\n"。`puts [[], []]` も同じ（CRuby ""、koruby "\n\n"）。(2) `to_ary` が Integer を返すオブジェクトを puts すると、CRuby は TypeError "can't convert PtsAryBad into Array (PtsAryBad#to_ary gives Integer)"、koruby は NoMethodError `empty?` for Integer。(3) `to_s` が文字列でないオブジェクトの puts が、koruby は "#<PtsBad:0x…>>"（`>` が 1 つ多い）。
- [P2][S] cov_fn73_1129.rb:io36・io42・io29・r2i64・r2i66: (1) `File.open(f, "r:iso-8859-1:utf-8") { |f| f.getc; f.pos }` が CRuby は 1、koruby は 11（変換して読むとき先読みの分を pos から引かない）。(2) `"r:utf-8:utf-16le"` が CRuby は読むとき InvalidByteSequenceError、koruby は何も読まず "UTF-16LE" を返す（ASCII 非互換の内部エンコーディングを黙って受ける）。(3) `"r:bom|utf-16le:utf-8"` の read が CRuby は "ab\n"、koruby は ArgumentError "ASCII incompatible encoding needs binmode"。(4) `set_encoding("iso-8859-1", "iso-2022-jp")` の read が CRuby は UndefinedConversionError、koruby は読めてしまう。(5) `set_encoding("iso-8859-1", "bogus-enc")` で CRuby は "café…"（無視して外部を使う）、koruby は変換せず "caf\xE9…" のバイトのまま。
- [P2][M] cov_fn73_1129.rb:r2e41〜r2e49: `Module.nesting` を class_eval / instance_eval の文字列の中で呼んだとき: `Outer73::Inner73.class_eval("Module.nesting")` が CRuby は `[Outer73::Inner73]`、koruby は `[Outer73::Inner73, Outer73]`（外側まで入る）。`Outer73::Inner73.instance_eval("Module.nesting")` は CRuby `[#<Class:Outer73::Inner73>]`、koruby `[]`。`new.instance_eval("Module.nesting")` は CRuby `[Outer73::Inner73]`、koruby `[]`。`Class.new.class_eval("Module.nesting.size")`・`instance_eval` が CRuby 1、koruby 0（無名クラスも入る）。
- [P2][S] cov_fn73_1129.rb:r2p4: `case PD.new(p: 1, q: 2); in PD(p:, **nil) then :pnil; in PD[p, q] then [p, q]; end` が CRuby は `[1, 2]`、koruby は `:pnil`。`**nil`（余分なキーを禁じる）が Data の deconstruct_keys の結果（要求した [:p] だけ返す）で判定されていて、q が余分と見なされない（CRuby は `**nil` のとき deconstruct_keys(nil) を呼ぶ）。
- [P2][S] cov_fn73_1129.rb:ev66・r2e10・sh45・rp31・hk54・hk55・hk13・fd9: (1) `def evm9(*) = eval("super")` が CRuby は NoMethodError（super 先なし）、koruby は SyntaxError（匿名の `*` を eval の中の super が見ない）。(2) `eval("__LINE__", nil, "f.rb", nil)` が CRuby は TypeError、koruby は 1。(3) `1 << 2r` が CRuby は 4、koruby は TypeError。(4) `File.realpath("sub", 1)` が CRuby は TypeError、koruby は通る。(5) `[HBad.new, HBad.new].uniq`（#hash が文字列を返す）が CRuby は TypeError、koruby は通る。`[HRaise.new].uniq`（#hash が例外）は CRuby が通して koruby が RuntimeError。(6) `h[HFloat.new] = 1`（#hash が 1.5）が CRuby は通る、koruby は TypeError。(7) `IO.new(fd, binmode: true)`（mode なし）の `binmode?` が CRuby は false、koruby は true。
- [P3][S] cov_fn73_1129.rb（文言・戻り値の細部）: ro1・ro24（`f.reopen(io)` 後の `f.path == 元のパス` が CRuby ro1 true、ro24 false、koruby は逆。CRuby は donor の path を取るが pipe は path が無いので元のまま）、ro3（閉じた File を `reopen(path)` すると CRuby は IOError "not opened for reading"、koruby は読める）、ro28（`File.open(c, "w").reopen(b, mode: "r")` を CRuby は読める、koruby は IOError）、ro12（"invalid access mode bogus" の bogus が無い）、ro17・yq22・rr11（"no implicit conversion of nil into String" が koruby は "NilClass"）、ro25（ENAMETOOLONG のところ koruby は ArgumentError "path too long"）、fd3・fd4・fd12・fd13（Errno の message に " @  - " が付く）、rp5〜rp27（realpath の失敗の message の "@ rb_check_realpath_internal - " / "@ realpath_rec - <絶対パス>" が koruby は "@ realpath - 相対パス"）、tc56（"to UTF-8" が koruby は "to utf-8"）、eo20（UTF-16LE の Stream の YAML が CRuby は 14 バイト、koruby は 6）、eo25（不正な style の emitter error の message "(null)" と "emitter error"）、rr13（eval の中の `require_relative` が CRuby は LoadError "cannot infer basepath"、koruby は cwd を基準に探す）、ev46・ev48（"no block given" に koruby は " (yield)" が付く）、ev65（super の message の "for main" と "for an instance of Object"）、io46〜io50（InvalidByteSequenceError の message に koruby は `followed by "\xA0"` が付く）、ow13（UndefinedConversionError の変換経路の文言）、pu26・pu27（BasicObject の puts の NoMethodError が CRuby は to_s、koruby は is_a?）、r2e2・r2e5（to_str が nil のときの message）、r2e11・r2e12（"expected binding" が koruby は "Binding"、"proc" が "Proc"）、r2e13（"expected 1..4" が koruby は 1..3）、r2i45・r2i49・r2i51（EISDIR の "@ io_fread" などの部分）。
- cov-73（cov_fn73_1129.rb、関数 20 個・出力 1920 行、不一致 79）: [P1] 2 件（r2i4、rp34）・[P2] 約 30 組・[P3] 約 40 組・koruby が落ちた件 0（lazy の中の break は既知の P1 なのでテストから外した）。KNOWN_FAIL は 79 行。pm（パターンの NoMatchingPatternError の message の `#<struct …>` は 69 本目で既出）は class だけ比べた。
- [P2][S] cov_fn75_1129.rb（例外・label・Time・Proc・Method・Regexp・Hash・Range・Set・ENV・Dir・fnmatch・Fiber・Marshal、出力 1589 行、不一致 42）: (1) `Exception#exception(e)` を e 自身に渡したときの equal?（ex22）、`exception(1, 2)` が CRuby は ArgumentError、koruby は通る（ex23）、`exception` メソッドが例外でない値を返すとき CRuby は TypeError "exception object expected"、koruby は通す（ex27）、`UncaughtThrowError.new(:t, 1, "m").tag` が CRuby :t、koruby nil（ex82）。(2) `Time.utc(2020, 1, 2) + 2**70` が CRuby は遠い未来の Time、koruby は TypeError（tm15）。(3) `Regexp.new("(?<=a*)b")` の可変長後読みを koruby が受け付ける（sr104、既出の 62 本目）、`/(a)(b)?/.match("a").values_at(0, 1, -1)` の -1 が CRuby は nil（sr145、最後の要素が未参加）、koruby は "a"。(4) `(1..3).sum("")` の例外（rg57）、`(1..3).each.with_index("a")` が CRuby は Enumerator を返し koruby は TypeError（rg65）、`(1.0...3).max` の例外の文言（rg90）。(5) `Dir.glob("*.RB", File::FNM_CASEFOLD)` が CRuby は Linux で大文字小文字を区別して `["A.RB"]`、koruby は `["A.RB", "a.rb", "b.rb"]`（dr10）、`Dir.glob("[]a].rb")` が CRuby は []、koruby は ["a.rb"]（dr50）、`Dir.children(".", encoding: "bogus")` が CRuby は ArgumentError、koruby は無視（dc13）。(6) `File.fnmatch("a\\", "a\\")` が CRuby false・`("a\\", "a")` が true、koruby は逆（fm14・fm15）。(7) `Fiber.new(storage: nil) { Fiber[:k] }` が CRuby は nil（storage を継承しない）、koruby は 1（fb15）、Fiber の中の `throw :x` を外の `catch(:x)` で受けるとき CRuby は UncaughtThrowError、koruby は通す（fb38、67 本目と同族）、`Fiber#backtrace` / `backtrace_locations` が無い（fb45〜fb47）。(8) `JSON.generate("a".encode("utf-16le"))` が CRuby は "a"、koruby は "a\u0000"（js89）。(9) `Set#divide` の中の Set の要素の順（sb49）、`"abc".crypt("ab".encode("utf-16le"))` の例外（sr10）、`Math.sqrt("a")` ほか Float 変換の例外クラス（sr85）、`Comparable#clamp(1..3, 4)` の message（ip95）、Marshal.dump の無名 Struct の message（md73）。
- [P3][S] cov_fn75_1129.rb（文言）: pc102（`1.method(:nonexistent)` の NameError の "for class '#<Class:#<Object:0x…>>'" が koruby は '#<Class:0x…>'）、pc108（`1.singleton_method(:+)` が CRuby は NameError "undefined singleton method"、koruby は TypeError "can't define singleton"）、sr163（Regexp の構文エラーの message の末尾に CRuby は ": /(/" が付く）、en11・en12（ENV の setenv の message）、dc3・dc16・dc17・dc50（"@ dir_initialize" が koruby は "@ opendir"）、dc20（"@ rb_dir_s_empty_p"）、dc34・dc37（"@ chdir_path" が "@ chdir"）、fb5・fb6・fb13・fb31（Fiber の例外の message）。
- cov-75（cov_fn75_1129.rb、関数 36 個を狙った出力 1589 行、不一致 42）: [P1] 0・[P2] 約 20 組・[P3] 約 20 組・koruby が落ちた件 0。
- [P2][M] cov_enum74_1129.rb（ユーザ定義クラスに Enumerable / Comparable を include、出力 4181 行、不一致 181 = 約 30 の形）: (1) `e.min(1) { |a, b| 0 }`（比較が全て 0）の戻り値が CRuby は先頭に近い要素 `[1]`（int の [3, 1, 2]）、koruby は `[3]`（8 つの受け手・CmpS も同じ。min(n) の n=1 で全部同値のときの選び方が違う、293 行目付近）。(2) `e.max(2)` / `e.min(2) { |a, b| b <=> a }` で `[2, 2.0]` の順（同値の Integer と Float の並び）が CRuby と逆。(3) `e.grep(//)` が数値の要素を CRuby は黙って除く（[]）、koruby は TypeError "no implicit conversion of Integer into String"（8 受け手）。(4) `e.max(0)` / `e.min(0)` / `max('a')` が混在の要素（1, 'a', nil, :s）で CRuby は [] / TypeError（引数の検査が先）、koruby は比較に入って ArgumentError。(5) 複数値を yield する each（yields 受け手）の `reverse_each.to_a` が CRuby は `[[3, 4], [1, 2], nil, nil, 1]`、koruby は 4 つ目が `[]`。`uniq { |x| x.class }` が CRuby は `[1, nil, [3, 4]]`、koruby は `[1, nil, [1, 2]]`（同じ class の最初を取るか最後を取るか、複数値の yield のとき）。(6) 比べられない Comparable の `[x, y].max` / `min` の例外の message の順（"comparison of NilClass with CmpS failed" の左右が逆。cs3〜cs6・cnil1・cbad1）と、`CmpRaise` の `<=>` が例外のとき CRuby は ArgumentError に包み koruby は RuntimeError のまま。`CmpSelf` の `[x, nil].max` が CRuby は ArgumentError、koruby は値を返す。(7) `(x..y).include?(x)` / `(x...y).size` の x が iterate できない Comparable（succ なし）のとき、CRuby は TypeError "can't iterate from CmpF"、koruby は include? が false、size が TypeError "can't iterate from Object"。(8) `Enumerable#sum([])` が CRuby は TypeError、koruby は NoMethodError（float 受け手）。`tally({1 => 'a'})` の例外クラス・message（int:245）。
- [P3][S] cov_enum74_1129.rb（文言）: `e.slice_before(1) { }` の "given 1, expected 0" が koruby は "expected 1"、`e.collect`・`e.find_all` の Enumerator の inspect が CRuby は `:collect` / `:find_all`、koruby は `:map` / `:select`、`e.find` の inspect が koruby は `:find(nil)`、`e.count(1, 2)` の "expected 1" が koruby は "0..1"、`e.take(nil)`・`e.to_h`（nil 要素）の "nil" が koruby は "NilClass"、`e.max(-1)` / `min(-1)` / `max_by(-1)` の "negative size (-1)" が koruby は "negative array size"、`e.sort { nil }` の "with 2" が koruby は "with 1"。
- cov-74（cov_enum74_1129.rb、12 種の受け手 × 295 形 + Comparable 8 種 × 30 形 = 出力 4181 行、不一致 181）: [P1] 0・[P2] 約 20 形・[P3] 約 10 形・koruby が落ちた件 0。Enumerable の大半（all?/any?/chunk/each_slice/inject/zip/sum/tally/lazy など）と Comparable の == < <= > >= between? clamp は一致。
- [P2][S] cov_pack76_1129.rb:p:*:floats（22 組）: **【2026-11-29 fix-2 で直した】`korb_pack_int_val` の Float 枝が非有限を long にキャストしていた。FloatDomainError にし、int64 を超える有限の Float は Bignum の下位 64 bit に、U は "bignum too big to convert into 'long'"、w は Bignum として BER に。t/hand/fix2_misc_1129.rb。** 以下は直す前の記録: 整数の指示子（C c S s L l Q q J j N n V v U w）に NaN / Infinity の Float を渡すと、CRuby は FloatDomainError "NaN"、koruby はエラーなしで 0 のバイト列にする（`[Float::NAN].pack("C")` など。U は RangeError、w は ArgumentError "can't compress negative numbers" と例外のクラスも違う）。
- [P3][S] cov_pack76_1129.rb:p:%:*・p:C%:*・pfmt9: (1) `[1].pack("% ")` / `pack("C%")` が CRuby は ArgumentError "% is not supported"、koruby は "unknown pack directive '%' in …"。(2) `b = +"abcdef"; [1].pack("X2C", buffer: b)`（buffer に X で戻る）が CRuby は `[97, 98, 99, 100, 1]`、koruby は ArgumentError "X outside of string"（buffer の既存の長さを X が数えない）。
- cov-76（cov_pack76_1129.rb、pack 237 指示子 × 10 値 + unpack 242 指示子 × 6 入力 + unpack1 / offset など = 出力 4140 行、不一致 39）: [P1] 0・[P2] 22 組（NaN / Infinity）・[P3] 17 組・koruby が落ちた件 0。unpack / unpack1 の差は 0。修飾子（_ ! < >）・個数・m / M / u / w / U / a A Z / B b H h の値の差は 0。
- [P2][M] cov_sio78_1129.rb（StringIO の網: 初期状態 14 種 × 操作 218 = 出力 3052 行、不一致 852。ただし結果の値の差は約 33 形・残りは操作の後の状態 `[string, pos, lineno, eof?, closed_read?, closed_write?]` の差）: (1) 書き込み専用（'w' / 'a'）や close_read 済みの StringIO で `eof?` / `eof` / `each_line.size` / `string` 参照後の状態取得が、CRuby は IOError "not opened for reading"（`s.eof?` の中で）、koruby は true / nil を返す（読み取り不可でも eof? を許す）。close 後の `s.string` を使った後の状態も同様に CRuby は例外の組が多い。(2) **【fix-1 / fix-2 で直した。freeze は本当の freeze、pos / lineno は共有の別の配列 `@__st`】** `StringIO.new(+'abc').freeze.read` が CRuby は読める（pos が進む）、koruby は FrozenError。`s.freeze.pos`・`each_line` 系も同族の疑い（未確認）。(3) `StringIO.new(nil)` が CRuby は通る（空の StringIO 相当）、koruby は TypeError。(4) **【fix-2 で直した】** `s.lineno = 'a'` が CRuby は TypeError、koruby は "a" を入れてしまう。(5) `s.puts([])` / `s.write`（引数なし）が読み取り専用 StringIO で CRuby は成功（nil / 0）、koruby は IOError "not opened for writing"。(6) **【fix-2 で直した】** `s.gets(0)` が CRuby は ""（lineno は増えない）、koruby は lineno が 1 増える。空の StringIO の `gets(0)` は CRuby "" ・koruby nil。(7) `s.string = 'new'.freeze; s.write('x')` が CRuby は IOError "not opened for writing"（frozen を渡すと書き込み不可になる）、koruby は FrozenError。frozen な文字列の StringIO の `ungetc` / `ungetbyte` は CRuby が IOError "not modifiable string"、koruby は FrozenError（`ungetc(nil)` は CRuby 例外、koruby 通る）。(8) `s.readpartial(-1)`（空）が CRuby は ArgumentError "negative length -1 given"、koruby は EOFError。`gets(1, 2, 3)` / `each_line(0)` の検査の順（読み取り不可のときの IOError が先）、`readline` のときの IOError か EOFError か（'w'）。(9) `s.truncate(2); s.string`（UTF-8 / Shift_JIS）が CRuby はバイト単位（"\xE3\x81"）、koruby は文字単位（"あい"）。(10) 'sjis' の StringIO に ISO-8859-1 の文字を write すると CRuby は CompatibilityError、koruby は通る。`s.print`（引数なし）の後の pos が koruby は 10（$_ を書く、CRuby は 0）。
- cov-78（cov_sio78_1129.rb、出力 3052 行、不一致 852）: [P1] 0・[P2] 約 10 件（上）・koruby が落ちた件 0。read / gets / readlines / each_line の基本（chomp・limit・paragraph・nil）、seek / pos / rewind / truncate（バイト）、write / print / puts / putc / <<、reopen、set_encoding、close 系の大半は一致。
- [P2][S] cov_fn77_1129.rb（respond_to?・ivar / const 削除・補間・Module の名前・グローバル変数・grapheme・delete・tr・upcase の option・Regexp の前処理・IO.read / readlines / foreach の引数・close_read / close_write・undef・module_function・lazy、出力 742 行、不一致 30）: (1) `o.respond_to?`（引数 0 個）が CRuby は ArgumentError、koruby は false。`respond_to?(:pub, 1, 2)` が CRuby は ArgumentError、koruby は true（rt6・rt7、47・48 本目の「引数の数を検査しない」族）。(2) `$* = 1` が CRuby は NameError "read-only"、koruby は代入できる（gv23）。(3) `"abc".split(/b/); $~` が CRuby は nil、koruby は "b"（split・`each_char.grep` の後の `$~`、gv78〜gv80。split が `$~` を書き換える）。(4) `IO.read(f, open_args: "r")`・`open_args: ["r", "x"]` を CRuby は TypeError、koruby は通すか IOError（ir25・ir26）、`IO.read` の引数 0 個（ir18）が koruby は "ArgumentError" という名前のファイルを開こうとして ENOENT、`IO.readlines(f, "", chomp: true)` の最後の段落の末尾の改行（ir35）が koruby は付かない。(5) `File.open(f, "r+") { |f| f.close_read }` が CRuby は IOError "closing non-duplex IO for reading"、koruby は nil（ic4）、`IO.pipe("a", "b", "c")` が CRuby は ArgumentError、koruby は通る（ic37）、`IO.pipe(external_encoding: "iso-8859-1")` の読み側の encoding が CRuby は UTF-8、koruby は ISO-8859-1（ic39）。(6) `remove_method(:a)` を二重に呼ぶと…（ud14）CRuby は NameError "method 'a' not defined in UD77"、koruby は通る（クラスが返る）。`undef_method :initialize` したクラスの `.new` が CRuby は NoMethodError、koruby は通る（ud32）。(7) `Regexp.new("a".encode("utf-16le"))` の inspect が CRuby は "/a /"（utf-16 の source をそのまま）、koruby は "/a\x00/"。`Regexp.new("a".encode("iso-2022-jp"))` が CRuby は RegexpError "dummy encoding"、koruby は通る（rp97〜rp99）。(8) `"a".upcase(:ascii, :turkic)`・`upcase(:fold)`・`downcase(:ascii, :fold)` の ArgumentError の message が CRuby は "too many options" / "option :fold only allowed for downcasing"、koruby は "invalid option"（st21・st23・st24）。
- [P3][S] cov_fn77_1129.rb（文言）: iv19・iv21（remove_const の NameError に CRuby は "Object::" が付く）、iv22（`Object.send(:remove_const, :lower)` の message "is not allowed as a constant variable name"）、iv25（"wrong class variable name a"）、sd48（"invalid range \"c-a\" in string transliteration" の範囲が koruby は付かない）、ir17（`IO.read(f, 1, 2, 3)` の "given 3, expected 0..2" が koruby は 4 / 1..3）、ir31（EINVAL の message のパス）、ir68（`each_line("a", "b", "c")` が CRuby は Enumerator を返して遅延で例外）、ir74（`gets(3, "x")` の TypeError の向き）。
- cov-77（cov_fn77_1129.rb、関数 36 個を狙った出力 742 行、不一致 30）: [P1] 0・[P2] 約 10 件・[P3] 約 20 件・koruby が落ちた件 0。`IO.read(f, mode: "w")` が CRuby は f を truncate する（koruby は例外のみで truncate しない。ir22 は最後に移した）。
- [P2][S] cov_fn79_1129.rb:al10・al11（autoload）: `Object.autoload(:AL79c, raising_file)` の読み込みに失敗（RuntimeError）した後、同じファイルを別の定数 `AL79d` が autoload していなくても…ではなく、al3.rb が例外で終わった後の `AL79d`（別ファイル al4.rb）の参照が、CRuby は RuntimeError "al3 boom"（前の失敗が残る）、koruby は NameError "uninitialized constant AL79d"（al4.rb を読まない）。`Object.const_defined?(:AL79d)` が CRuby true・koruby false。CRuby 側の挙動が autoload の失敗の後始末の癖の可能性があり、確度は低い（cruby_suspects には入れない）。
- cov-79（cov_fn79_1129.rb、for・多重代入 70 形・定数の探索 50 形・autoload・home が戻った proc / return / break・zsuper 40 形・refinement、出力 292 行、不一致 2）: [P1] 0・[P2] 1 件（上）・koruby が落ちた件 0。for / 多重代入 / zsuper / refinement の組は全て一致。
- [P2][M] cov_ratc80_1129.rb（Rational / Complex のメソッドの網: 受け手 13 種 × メソッド 約 70 形 + Kernel の変換 + 文字列からの変換 + 数値側のメソッド + 比較 100 組 = 出力 4408 行、不一致 114）: (1) `Rational#pow` が koruby に存在する（CRuby は NoMethodError、r*:pow:* 36 行。53 本目で既出の「Float/Rational#pow が存在」）。(2) `Rational#rationalize(nil | "a" | :s)` が CRuby は NoMethodError（abs が無い）、koruby は通すか TypeError "not a real"。`rationalize(Float::NAN)` が CRuby は FloatDomainError、koruby は元の値を返す。(3) `Rational(2**70, 3).rationalize(1)`（などの Integer / Rational の許容誤差）が CRuby は許容誤差内の最も単純な有理数 `(393530540239137101141/1)`、koruby は元の値のまま（Bignum の分子のときだけ。小さい Rational の rationalize は一致）。(4) `Rational % Complex` / `remainder(Complex)` が CRuby は NoMethodError `floor` for Complex、koruby は `((0/1)+(0/1)*i)` を返す。`Rational(0) ** Complex(1, 1)` が CRuby は ArgumentError "unable to compare with zero"、koruby は (0.0+0.0i)。`remainder(nil)` の例外クラス（CRuby TypeError、koruby NoMethodError coerce）。(5) `Complex(Float::NAN, 1).numerator` が CRuby は (NaN+1i)、koruby は (0+1i)（Infinity も 0 になる）。`Complex(-0.0, -0.0) + 0` が CRuby は (-0.0-0.0i)、koruby は (0.0-0.0i)（実部の符号つきゼロ）。(6) 整数・Float 側の `n.coerce(Complex(1, 2))`・`n.fdiv(Complex)`・`n.divmod(Complex)` の例外が CRuby は RangeError "can't convert 1+2i into Float" / NoMethodError divmod、koruby は TypeError。`Float#rationalize(Complex)` / `Integer#rationalize(Complex)` が CRuby は (0/1) などの値を返し、koruby は TypeError "not a real"（CRuby 側が変なので cruby_suspects に候補として 1 件）。(7) `Rational(1, 2, 3)` ではなく `Rational("x", :sym)` の第 2 引数の例外の message（"not an integer" と "can't convert Symbol into Rational"、KRational2_12・13）。
- cov-80（cov_ratc80_1129.rb、出力 4408 行、不一致 114）: [P1] 0・[P2] 約 8 件（上）・[P3] 少数・koruby が落ちた件 0。Rational / Complex の述語・分解（real / imag / abs / arg / polar / rect）・to_s / inspect・to_i / to_f / to_r / to_c・丸め（half 付き）・Kernel#Rational / Complex の文字列変換・比較・eql? / hash の大半は一致。
- [P2][S] cov_conv81_1129.rb:i:*:digits（出力 3897 行、不一致 29）: **【2026-11-29 fix-2 で直した】`Integer#digits` は受け手の符号を先に見る。t/hand/fix2_conv_1129.rb。** 以下は直す前の記録: 負の整数への `digits(1)` / `digits(0)` / `digits(-3)` / `digits(nil)` が CRuby は Math::DomainError "out of domain"（受け手の符号を先に検査）、koruby は基数の検査が先で ArgumentError "invalid radix 1" / "negative radix" / TypeError（受け手が -1・-255・-(2**64) の各 4 行）。正の受け手の基数エラーは一致。
- [P2][S] cov_conv81_1129.rb:s12:to_f・s20:Complex・s58:Complex・s25:to_i-1: `"-0x1f".to_f` が CRuby は -31.0、koruby は -0.0（`"0x1f".to_f` は一致、符号つきの 16 進だけ）。`Complex("0d12")` と `Complex("0x1.8p1")` が CRuby は ArgumentError、koruby は (12+0i) / (3.0+0i) を返す（Complex の文字列解析が基数接頭辞を受け付ける）。`" ".to_i(-1)` が CRuby は ArgumentError "invalid radix -1"、koruby は 0（空白だけの文字列だと基数の検査が飛ぶ）。
- [P2][S] cov_conv81_1129.rb:k6:Complex: `Complex({a: 1})` が CRuby は TypeError "can't convert Hash into Complex"、koruby は ArgumentError "unknown keyword: :a"（最後の Hash 引数を keyword として扱う）。
- [P3][S] cov_conv81_1129.rb:f:5e-324:rationalize・f:-Float::INFINITY:rationalize: `5e-324.rationalize` の分母が CRuby と末尾の桁で違う（(1/2024022533073105958…) と (1/2024022533073106183…)、最も単純な有理数の選び方の差で 57・80 本目の rationalize の族）。`(-Float::INFINITY).rationalize` の message が CRuby は "Infinity"、koruby は "-Infinity"。
- [P3][S] cov_conv81_1129.rb:s37:Float・s38:Float・k11:*・k12:Float・k12:Complex・conv:ToFBad:Float: `Float("1\0")` の message が CRuby は "string for Float contains null byte"、koruby は "string contains null byte"。無名 Struct のインスタンスを Integer() / Float() / Hash() 等に渡した TypeError が CRuby は "can't convert #<Class:0x…> into Integer"、koruby は "can't convert Object into Integer"（無名クラスを Object と書く）。`Float(Object)` の to_f が String を返したときの message も koruby は元のクラス名（ToFBad）でなく Object と書く（"can't convert Object into Float (Object#to_f gives String)"）。`Float("a\nb")` の ArgumentError message が CRuby は改行を `\n` に escape（`"a\nb"`）、koruby は escape せず実際の改行を出す。
- cov-81（cov_conv81_1129.rb、網: Integer / Float / String の変換、出力 3897 行、不一致 29）: [P1] 0・[P2] 3 件・[P3] 2 件・koruby が落ちた件 0。Integer#to_s(base)・digits（正の受け手）・Integer() / Float() / Rational() の文字列（約 80 形 × 基数 / exception:）・String#to_i / to_f / to_r / to_c / hex / oct・Float の丸め / 変換 / format・Kernel#String / Array / Hash の型変換（to_s / to_a / to_ary / to_hash / to_int / to_i が不正な値を返す場合を含む）の大半は一致。
- [P2][M] cov_time83_1129.rb:*:plus11 / rat:to_f / end:to_f（出力 4143 行、不一致 81）: Time が 1 ns より細かい部分を持たない。`Time.at(0).utc + 10.0**-9`（Float 1e-9 は正確な有理数 4835703278458517/4835703278458516698824704）の inspect が CRuby は `1970-01-01 00:00:00 4835703278458517/4835703278458516698824704 UTC`、koruby は `….000000001 UTC`（丸めた）。同じ型の差が epoch / y2k / leap / neg / frac / usec / off の 7 値 × 各 6 行。`Time.at(Rational(1, 3)).utc.to_f` が CRuby は 0.3333333333333333、koruby は 0.333333333。`Time.utc(1999, 12, 31, 23, 59, 59.999r).to_f` が CRuby は 946684799.9990001、koruby は 946684799.999（`Time#to_f` の丸めが ns 止まり。end:to_f・end:minus17 の 2 行。end 系の他の 4 行は plus11 / minus11 / plus18 / minus18 の有理数の差）。`Time.utc(1999, 12, 31, 23, 59, 59.999r) + 2**70`（と `- 2**70`、end:plus19 / minus19）が CRuby は `37411459154246-09-30 16:17:03.999 UTC` を返し、koruby は TypeError "can't convert Integer into an exact number"（P2、epoch / y2k / leap / neg / frac / usec / off の全値で同じ。`Time + 2**70` が通らない）。既出の「Time の 1 ns より細かい部分」（206 行）と同じ族。
- [P2][S] cov_time83_1129.rb:*:to_r・new22・new_z22: `Time#to_r` が整数秒のとき koruby は Integer（`327416976550`）、CRuby は Rational `(327416976550/1)`（to_r が 5 値）。`Time.new(nil, 1, in: '+03:00')` が CRuby は TypeError、koruby は 1970 年の値を返す（new_z22・5 行）。`Time.utc(nil, 1)` 系の TypeError の message が CRuby は "no implicit conversion of nil into Integer"、koruby は "no implicit conversion from nil to integer"（P3、gm / mktime / local / utc / new の各 22）。
- [P2][S] cov_time83_1129.rb:str_new31・str_newin17: `Time.new("-001-01-02 03:04:05")` が CRuby は `-0001-01-02 03:04:05 +0000`、koruby は ArgumentError "year must be 4 or more digits: -001"（str_new31・str_newprec31）。`Time.new("2000-01-02 03:04:60", in: "Z")` が CRuby は秒 60 のまま `2000-01-02 03:04:60 UTC`、koruby は `03:05:00` に繰り上げる（str_newin17、3 行）。
- [P3][S] cov_time83_1129.rb:zoneutc:ctime: CRuby の `Time.new(2020, 6, 15, 12, 30, 45, 'Z').ctime` が曜日の位置を "?" にする（cruby_suspects.md に候補として書いた）ため koruby と 2 行違う。koruby は CRuby 側が変なので合わせない。
- cov-83（cov_time83_1129.rb、網: Time 24 値 × strftime 110 指示子（8 値）・算術 21 値・変換 30 形・Time.utc/new/local の引数 42 形 × 5 経路・Time.new の文字列 37 形、出力 4143 行、TZ=UTC 固定、不一致 81）: [P1] 0・[P2] 3 件・[P3] 少数・koruby が落ちた件 0。strftime の全指示子（フラグ・幅・%N・%z 系・%G/%V/%U/%W・%c/%x/%X など）・to_a・各アクセサ・round / floor / ceil・getlocal / localtime / Time.at(in:) の 30 形のゾーン指定・Time.utc / mktime / local / Time.new の位置引数 42 形の大半は一致。
- [P1][M] cov_fn84_1129.rb:sio_gets:utf16le / utf32le / utf16be・sio_each:*（出力 2174 行、不一致 404）: 非 ASCII 互換 encoding（UTF-16LE / UTF-32LE）の StringIO の gets / each_line が、行の区切りを 1 バイトの "\n" で探して文字の途中で切る。`StringIO.new("a\nb".encode("UTF-32LE")).gets` が CRuby は `[97,0,0,0,10,0,0,0]`（区切りは 4 バイトの文字）、koruby は `[97,0,0,0,10]`、次の gets が `[0,0,0,98,0,0,0]`（先頭に区切りの残りが付いた壊れた文字）。UTF-16LE も同じ（sio_gets:utf16le 9 行・utf32le 11 行・sio_each 各 9〜11 行）。さらに UTF-16BE / ASCII-8BIT / Shift_JIS / EUC-JP の StringIO に UTF-8 の区切り文字列を渡すと、CRuby は ArgumentError "encoding mismatch: UTF-16BE IO with UTF-8 RS"、koruby は黙って切る（sio_gets:*:16・17 の各 2〜3 行）。`$/ = "b"` のもとの `each_line` が UTF-16LE / UTF-32LE の文字列で CRuby は Encoding::CompatibilityError、koruby は切って返す（dollar_slash:utf16le / utf32le / utf16be 3 行）。`String#each_line("")`（段落モード）が UTF-16LE で CRuby は "\n\n" 単位に分けるが koruby は 1 つにまとめる（eachline:utf16le:2 など 14 行）。
- [P2][S] cov_fn84_1129.rb:eachline:*:10・lines:*:10（各 6 形 × 10 encoding、計 約 60 行）: `str.each_line("\n", {chomp: true})`（Hash を位置引数で渡す）が CRuby は ArgumentError "wrong number of arguments (given 2, expected 0..1)"、koruby は末尾の Hash を keyword とみなして通す（each_line / lines。UTF-16 系では CompatibilityError になる）。
- [P2][S] cov_fn84_1129.rb:sioread:*（18 行）: `StringIO#read(nil, buf)` の後の buf の encoding が、buf が ASCII-8BIT の文字列のとき CRuby は元の StringIO の encoding（UTF-8）に直るが、koruby は ASCII-8BIT のまま（"あいう" は koruby の戻り値自体が "\xE3\x81…" の binary 表示になる）。
- [P2][S] cov_fn84_1129.rb:out:putc・out:print:11（計 7 行）: `$stdout` を `write` だけを持つ Object に差し替えて `putc("ab")` / `putc(65)` を呼ぶと、CRuby は `$stdout.write("a")` を呼ぶが、koruby は `$stdout.putc` を呼んで NoMethodError "private method 'putc' called for an instance of Sink"。`to_s` が Integer を返す Object を StringIO へ `print` すると、CRuby は `#<Object:0x…>` を書き、koruby は NoMethodError "undefined method 'empty?' for an instance of Integer"（P3）。
- [P3][S] cov_fn84_1129.rb:out:p・out:puts（84 + 73 行）: `$stdout` を `write` だけを持つ Object に差し替えたとき、`p nil` の書き込みが CRuby は `write("nil", "\n")` の 1 回（引数 2 個）、koruby は `write("nil\n")`（puts も同じ族）。`puts []` が CRuby は何も書かず koruby は "\n"（73 行、既出の cov_fn73 pu4 と同じ）。
- [P3][S] cov_fn84_1129.rb:dir_each・dir_s_missing・dir_s_file・jsono:57・json:57: `Dir#each` の後の `Dir#pos` が CRuby は 9223372036854775807（末尾）、koruby は 7（エントリ数）。`Dir.each_child("存在しない")` の ENOENT の message の `@ dir_initialize` が koruby は `@ opendir`（dir_s_missing・dir_s_file）。`JSON.parse("٣")` の ParserError の message が CRuby は `unexpected character: '٣'`、koruby は `''`（非 ASCII の 1 文字目が空になる）。JSON の数の文字列（約 70 形 × 7 経路）は上の 1 件を除き全て一致。
- cov-84（cov_fn84_1129.rb、分岐（probe）: puts / print / p の出力先の差し替え・JSON の数・Dir#each・行の区切り・StringIO#read、出力 2174 行、不一致 404）: [P1] 1 件（StringIO の UTF-16 / UTF-32 の gets）・[P2] 3 件・[P3] 少数・koruby が落ちた件 0。JSON.parse の数 70 形、StringIO#pread / readpartial / read_nonblock、Dir.foreach / children / entries / each_child の結果、warn の category 引数は一致。
- [P2][S] cov_pm85_1129.rb:*:125・form:paren_pat・form:paren_alt（出力 3655 行、不一致 31）: 括弧で囲んだパターンが koruby は NotImplementedError "M0 unsupported: syntax (prism node 3)"。`in (Integer | Float) => n` が 24 値の全部（125 の 24 行）、`case 5; in (Integer | String)`（paren_pat）と `in [(1 | 2), (3 | 2)]`（paren_alt）も同じ。CRuby は受け付けて照合する。括弧なしの `in Integer | Float => n` は一致。
- [P2][S] cov_pm85_1129.rb:form:regex_str・form:hash_rest_default: `case 'hello'; in /ell/ then $~[0]` が CRuby は "ell"、koruby は `$~` が nil（パターンの正規表現が `$~` を設定しない）で NoMethodError。`h = Hash.new(5); h[:a] = 1; case h; in {a:, **r} then [r, r.default]` が CRuby は `[{}, 5]`（rest の Hash が default を引き継ぐ）、koruby は `[{}, nil]`。
- [P1][S] cov_pm85_1129.rb:s3:77・s3:96・form:deconstruct_keys_nil: キーを列挙した上で `**nil` を付けたハッシュパターンの照合が、koruby は余分なキーを検査しない。`case S3.new(1, 2); in {a: 1, **nil}` が CRuby は不一致（S3 は :b も持つため）、koruby は一致して `[:m, nil]` を返す（`in {a:, **nil}` も同じ、Struct の s3:77・s3:96 の 2 形 × 2 行）。`deconstruct_keys` の引数が、`{a: 1, **nil}` のとき CRuby は nil（全キーが要る）、koruby は `[:a]`（form:deconstruct_keys_nil、PtLog の log が [[:dk, nil]] でなく [[:dk, [:a]]]）。通常の `{a: 1, **rest}` は nil を渡す点まで一致。
- cov-85（cov_pm85_1129.rb、網: パターンマッチ 24 値 × 約 150 形（配列・find・ハッシュ・Const()・Const[]・選択・pin・ガード）+ 個別 170 形、出力 3655 行、不一致 31）: [P1] 1 件・[P2] 2 件・koruby が落ちた件 0。配列 / find / ハッシュの束縛・pin（^x / ^(式) / ^@iv / ^$g）・ガード・deconstruct / deconstruct_keys の呼ばれ方（キャッシュ・引数）・NoMatchingPatternError / NoMatchingPatternKeyError の message・key・matchee、`=>` と `in` 単体は一致。
- [P1][M] cov_fn82_1129.rb:aseqf_a:22・aseqf_b:5 / 22・rcount:17（分岐（probe）、出力 3081 行）: (1) 数が大きい ArithmeticSequence の `size` が黙って違う値: `1.step(2**70, 1.5).size` が CRuby は 787061080478274158592、koruby は 9223372036854775807（int64 の最大に頭打ち。`((1..2**70) % 1.5).size`・`(1...2**70).step(1.5).size`・`1.step(by: 1.5, to: 2**70).size` も同じ。repro: ~/ruby/src/trials/2026-11-27-koruby-coverage/repro_aseq_size_big_1129.rb を流すと 3 行とも違う）。(2) 止まる（koruby 側が 300 秒の timeout で kill、直前の出力行から特定）: `((1.0..Float::INFINITY) % 2).last(2)` が CRuby は FloatDomainError "Infinity"、koruby は止まる（repro は ~/ruby/src/trials/2026-11-27-koruby-coverage/hang_aseq_last.rb、`size` と `first(3)` は返る）。`((1..2**70) % 1.5).last(2)` も止まる（CRuby は 1.1805916207174113e+21 を即座に返す。出力の止まった位置から推定、単独の repro は未取得）。(3) `(2**70..2.5e21).count`（Bignum の始点と Float の終点の Range）が CRuby は size から 1319408379282588696576 を即座に返し、koruby は止まる（同じく止まった位置から推定。`(2**70..2.5e21).size` が koruby は nil、CRuby は 1319408379282588696576。builtins/range.c の korb_m_range_size のコメントに「Bignum begin, Float end: not computed (gap)」とある）。
- [P1][S] cov_fn82_1129.rb:rnd:4・rnd_kernel:4・flt:*:clear_in_block: (1) `Random.new(2**64)` の乱数列が CRuby と違う（seed の表示は同じ 18446744073709551616。`rand(1000)` が CRuby は 757、koruby は 675。`rand` / `bytes(3)` / `rand(1.5)` / `rand(3..9)` も全部違う。`srand(2**64); [rand(100), Random.rand(10)]` も CRuby `[5, 8]`、koruby `[35, 5]`）。seed が 0 / 1 / -1 / 42 / -(2**70) / 1e20 などは一致するので、CRuby の rand_init が「最上位の 32 bit 語が 1 のとき 1 語削る」処理（seed の符号つき表現の保護語の除去）を koruby は持たないらしい（推定。2**32 などの他の seed は未確認）。silently 違う値になる。(2) ブロックの中で配列を空にする `a = (1..6).to_a; a.select! { |x| a.clear if x == 2; true }` が CRuby は `[]`、koruby は `[nil, nil]`（中身が nil で埋まる。select! / keep_if / filter! の 3 形。reject! / delete_if は一致）。
- [P2][M] cov_fn82_1129.rb:mode:*（出力 3078 行、不一致 306）: `IO.read(path, 3, mode: m)` / `File.foreach(path, mode: m)` / `File.readlines(path, mode: m)` / `File.write(path, "z", mode: m)` の `mode:` キーワードが検査も反映もされない。`mode: "zz"`（不正）が CRuby は ArgumentError "invalid access mode zz"、koruby は読めてしまう（read / foreach / readlines / write の 4 経路 × 不正な値 18 通り）。`File.write(path + ".w", "z", mode: "r")`（存在しないファイルを読み取りで開く）が CRuby は Errno::ENOENT、koruby は書き込みに成功して 1 を返す（24 行、"r" 以外の読み取り専用 mode も同じ）。`IO.sysopen(path, obj)` で `to_str` が nil を返す obj が CRuby は TypeError、koruby は ArgumentError "invalid access mode"。`StringIO.new("abc", obj)`（to_str が nil / 整数 / Float / Bignum の mode）が CRuby は例外（TypeError / IOError / RangeError）、koruby は "abc" を読んで通す（11 行）。`File.open(path, mode)` と `IO.sysopen` の mode は to_str / to_int の組み合わせまで一致。
- [P2][S] cov_fn82_1129.rb:cpx:*:9・cpxl:*:9・cpxi:*:9・rat5:7・rat4:8・bits_shift_o:*:4・rnd_srand:12・rnd_args2・rminmax:3: (1) 虚部が `Rational(0, 1)` の Complex（`Complex(Rational(1, 3), Rational(0, 1))`）を、Rational / Integer / Float と比べると CRuby は実部で比べる（`Rational(1, 2) <=> c` が 1、`1 <=> c` が 1）、koruby は nil（`<` は ArgumentError、12 行）。korb_cpx_real_part が虚部を Integer 0 と 0.0 しか認めていない（korb_runtime.c:1160）。(2) `Rational(Complex(1, 0), exception: false)` が CRuby は (1/1)、koruby は nil。`Rational(Complex(1, 1), Complex(1, 1))` が CRuby は (1+0i)、koruby は (1/1)。(3) `0 << Rational(3, 1)` / `>> Rational(3, 1)` が CRuby は通って [0, 0]、koruby は TypeError "no implicit conversion of Rational into Integer"（5 行。Rational(3,1) は to_int を持たない値でなく、CRuby は Rational を整数に直す）。(4) `srand(Rational(7, 2))` / `Random.srand(Rational(7, 2))` が CRuby は通る、koruby は TypeError（`Random.new(Rational(7, 2))` は通る）。`Random.new(1, 2)` が CRuby は ArgumentError、koruby は通る。(5) `(1..3.5).max` が CRuby は 3.5、koruby は 3（`min` は一致）。
- [P2][S] cov_fn82_1129.rb:aseqf_a:13・aseqf_c:13・aseqf_d:13・aseqf_b:*・lazy:range_ninf:*・lazy:range_float:select_size・lazy:cycle:*: `1.step(10, Float::NAN)` の size が CRuby は FloatDomainError "NaN"、koruby は 0（`(1..10) % NaN` も、`step(by: NaN, to: 10)` も、5 行）。`((1.0..2.0) % 0.1).last(2)` が CRuby は `[1.9000000000000001, 2.0]`、koruby は `[1.9, 2.0]`（Float の step の末尾の計算の違い、aseqf_b 10 行）。`(1..-Float::INFINITY).lazy` の size が CRuby は 0、koruby は nil、`first(2)` が CRuby は []、koruby は [1, 2]（要素が出る。`map` / `select` / `take` / `drop` / `zip` の size も koruby は nil、lazy:range_ninf:* 約 40 行）。`(1.0..3.0).lazy.select { }.size` が CRuby は TypeError "can't iterate from Float"、koruby は nil（3 行）。`[1, 2].cycle.lazy` が koruby は Lazy でなく普通の Enumerator を返す（`.eager` が NoMethodError、`inspect` が `#<Enumerator: [1, 2]>`、59 本目既出の cycle.lazy の族）。
- [P3][S] cov_fn82_1129.rb:bind:*・bindc:*・rat2〜4・appo:3:*・ch*: `UnboundMethod#bind` のクラスメソッド / singleton メソッドの例外 message が CRuby は TypeError "singleton method called for a different object"、koruby は "bind argument must be an instance of #<Class:BA>"（bind:sing:* と bind:cm:* と bindc:cm:* で計 約 90 行）。通常のインスタンスメソッドの bind（inst_own / inh / モジュール / Kernel / Comparable / Enumerable / Integer#+ / Class#new / BasicObject など 19 形 × 20 対象）は全て一致。`Rational(1, :a)` の message が CRuby は "not an integer"、koruby は "can't convert Symbol into Rational"（rat2〜4:1 と :10 で 6 行 + 6 行）。`"ab" << obj`（to_str が nil を返す）の message。ancestors の重複（ch3 / ch5 / ch6 / ch7 / ch15 / ch16 / ch18 / ch19、module を後から include / prepend したときの重複や並び。70 本目既出の「ancestors の重複」と同じ族）。
- cov-82（cov_fn82_1129.rb、分岐（probe）: arg_rational_ok・cpx_real_part・chain_propagate・io_mode_coerce・random_init・case_eq・int_bits・ary_filter_bang・aseq_size・range_size・str_append_one・meth_bind_ok・lazy_new、出力 3078 行、不一致 306）: [P1] 2 件（Random の Bignum seed の乱数列・select! でブロック内 clear が nil 詰め）+ 上の ArithmeticSequence の P1・[P2] 4 件・[P3] 少数・koruby が落ちた件 0（止まる件は上の P1）。case / when の各形（Range・Module・Regexp・Symbol / UTF-16 / 任意の ===）24 値 × 約 40 形・Integer の & | ^ ~ []（Bignum・Float・to_int・method_missing の to_int 含む 22 型 × 5 値）・String#<< に Integer（11 encoding × 24 値）・select! 系の 5 メソッド × 25 形は一致。
- [P1][M] cov_fn86_1129.rb:redef_init_copy / redef_init_dup / redef_str_init_copy / redef_ary_init_copy / redef_hash_init_copy（出力 4189 行、不一致 186）: `Class.class_eval { alias_method :__orig_cnew, :new; def new(*a, &b) … end }` で Class#new を差し替える（中で `__orig_cnew(*a, &b)` を呼ぶだけ）と、その直後から `Class.new { … }` が全て TypeError "allocator undefined for Class" になり、`alias_method :new, :__orig_cnew; remove_method :__orig_cnew` で戻しても直らない（CRuby は差し替え中も戻した後も動く。最小の再現は ~/ruby/src/trials/2026-11-27-koruby-coverage/repro_class_new_redef_1129.rb: 差し替えの前は `Class.new { def a; 1; end }.new.a` が 1、後は TypeError。直後の redef_*_init_copy の 5 つが全部この TypeError。`Class.new` の経路が、再定義された Class#new の元メソッド（alias した C 実装）を allocator なしで呼んでいると推測、未確認）。同じ手順で Integer#+ / Array#[] / Hash#[]= などを戻した場合は一致。
- [P2][M] cov_fn86_1129.rb:redef_bang・redef_bang_basic: `Object#!` / `BasicObject#!` を再定義しても `!1`・`!nil`・`(not 1)` が再定義を呼ばない（CRuby は `[:bang, :bang, :bang]`、koruby は `[false, true, false]`。BasicObject#! 版も同じ）。bang_redefined のフラグは立つはずなので、Integer / nil への `!` の最適化経路が見ていない。`redef_neq`（`!=` の再定義）は一致。
- [P2][S] cov_fn86_1129.rb:sing:*:*（rat・cpx・big・flo・int・sym の singleton_class まわり、計 約 70 行）: 凍結済みの値（Rational / Complex / Bignum）の singleton への操作の例外が違う。`Rational(1, 2).define_singleton_method` / `def o.zz` / `extend` などが CRuby は FrozenError "can't modify frozen Rational: (1/2)"、koruby は TypeError "can't define singleton method \"zz\" for Rational"（P3）。`Rational(1, 2).singleton_class` に対する `const_set` / `instance_variable_set` / `class_variable_set` が CRuby は FrozenError、koruby は成功して 1 を返す（sing:rat:const・ivar・class_var 計 12 行、cpx・big も同じ族）。`extend(Comparable)` / `singleton_class.include` / `prepend` が Rational で CRuby は FrozenError、koruby は通る（sing:rat:extend・include_in_sc・prepend_in_sc）。Bignum の凍結後の `def o.late` が CRuby は TypeError "can't define singleton"、koruby は FrozenError（sing:*:after_freeze_def 3 行）。`String` の `singleton_class.new` が CRuby は "" を返す（CRuby 側が不自然、cruby_suspects の候補ではなく参考）、koruby は TypeError（sing:str:new 等 10 行）。
- [P2][S] cov_fn86_1129.rb:iv_add・iv_sub（25 行）: `@x += r` / `@x -= r` の組。`Complex(0, 1)` を足した結果の符号つきゼロ（`@x = -0.0; @x += Complex(0, 1)` が CRuby は `(-0.0+1i)`、koruby は `(0.0+1i)`、12 行）。`@x = Rational(...)` から `"b"` を引く TypeError の例外クラスが CRuby は NoMethodError "undefined method '-' for an instance of String"、koruby は TypeError "String can't be coerced into Rational"（13 行、`Rational - String` の族）。
- [P2][S] cov_fn86_1129.rb:imp_noargs・imp_with_attr・imp_with_alias・imp_c_method・imp_kernel・imp_builtin_module: `refine(X) { import_methods }`（引数なし）が CRuby は ArgumentError "wrong number of arguments (given 0, expected 1+)"、koruby は通る。`attr_accessor` / `alias` で作ったメソッドの import が CRuby は ArgumentError "Can't import method which is not defined with Ruby code"、koruby は通る。Enumerable / Kernel / Comparable を import するときの message の中のメソッド名が違う（CRuby は max_by / instance_variable… / between?、koruby は __each_el / require_relative / <、P3）。
- [P2][S] cov_fn86_1129.rb:ui:7:*・set_with_inspect_raise・ui_inspect_calls_inspect・warn_redef_define_method: `inspect` が例外を投げるオブジェクトを Struct / Data / Set の要素にして inspect すると、CRuby は例外が出るが koruby は `#<UI8:0x…>` に置き換えて続ける（ui:7:struct・set・data、set_with_inspect_raise の 4 行）。`def o.inspect; [self].inspect; end` の無限再帰が CRuby は SystemStackError、koruby は大きな入れ子の文字列を返す。`define_method(:a, instance_method(:a))` を `$VERBOSE = true` で呼ぶと koruby は "method redefined" の警告を 2 回余分に出す。
- [P3][S] cov_fn86_1129.rb:ui:*:key_err・ui:*:frozen_err・ui:2:format・set_divide・date_civil_jul:10・tcf:5:CP51932・tc_hex:5:ISO-2022-JP・dsf:attrs: `{}.fetch(obj)` の KeyError の message が CRuby は inspect を呼んだ結果（"key not found: UI1!"、13 行）、koruby は `#<UI1:0x…>`（既定の inspect）。FrozenError の message の inspect も同じ族（4 行）。`format("%p", obj)` で inspect が nil を返す obj が CRuby は空、koruby は "nil"（3 行）。`Set#divide` の結果の各 Set の要素の並びが違う（CRuby `Set[1, 2]`、koruby `Set[2, 1]`）。`Date.new(Float::INFINITY, 1, 1, Date::JULIAN)` の例外クラス（CRuby RangeError、koruby FloatDomainError）。`"\x8F\xB0\xA1"` を CP51932 から変換したときの例外クラス（CRuby InvalidByteSequenceError、koruby UndefinedConversionError）。ISO-2022-JP への `fallback:` の結果のバイト列が 1 つ違う。`Date#day_fraction` が CRuby は 0（Integer）、koruby は (0/1)（dsf:attrs 4 行）。`home:define_method_eval`（`define_method` の中の `eval("__method__")` が CRuby は :d、koruby は nil）・`home:alias_chain`（alias 経由の `__method__` が CRuby は元の名前 :x、koruby は :z）・`redef_exc_backtrace`（backtrace を上書きした例外の `backtrace_locations` が CRuby は nil、koruby は Array）。
- cov-86（cov_fn86_1129.rb、分岐（probe）: ivar への += / -=・method redefined 警告・Set#inspect・コンテナ内の inspect・Warning[:deprecated] と chilled string・日本語の文字コード変換・Date の strftime・singleton_class・import_methods・eval 越しの __method__・基本演算の再定義、出力 4189 行、不一致 186）: [P1] 1 件（Class#new の差し替えを戻すと Class.new が壊れる）・[P2] 5 件・[P3] 少数・koruby が落ちた件 0（CRuby の方が master で SEGV する値が 1 件、cruby_suspects に書いた）。日本語の文字コード（EUC-JP / Shift_JIS / Windows-31J / ISO-2022-JP / UTF-16/32 など 25 encoding × 40 文字、undef / invalid / xml / fallback）・Date の strftime 85 指示子 × 6 値・method redefined 警告 25 形・chilled string の警告 25 形・`@x += …` 22 × 14 の組の大半は一致。
- [P2][S] cov_fn88_1129.rb:es:*:new・lazy_size・lazy_take・with_index・each_slice・each_cons・es_to_lazy_enum_sized・es_lazy_each_slice（出力 1432 行、不一致 137）: `Enumerator.new(5) { }`（size に値を渡す）の `lazy` / `lazy.map` / `lazy.take(3)` の size が CRuby は 5 / 5 / 3、koruby は nil（es:1:new・lazy_size・lazy_take 各 10 行、サイズが Integer・Bignum・Float・lambda の全型）。size が nil の Enumerator の `with_index.size` が CRuby は nil、koruby は 1。`each_slice(2).size` が CRuby は nil、koruby は 1。`each_cons(2).size` が CRuby は nil、koruby は 0（es:0:with_index 12・each_slice 11・each_cons 9 行）。`(1..6).lazy.each_slice(2).size` が CRuby は 3、koruby は nil（`each_cons` / `each_with_object` も nil）。`[1, 2].cycle.size` 系: `[1].cycle(2**70).size` が CRuby は RangeError "bignum too big to convert into 'long'"、koruby は 2361183241434822606848。`[1].cycle("a").size` の例外クラスが CRuby は TypeError、koruby は ArgumentError。
- [P2][S] cov_fn88_1129.rb:pad:*:12・trb_to_str・trb_dup_to・ord_utf16_*・ord_utf32_invalid: **【2026-11-29 fix-2 で直した】`center` / `ljust` / `rjust` の明示の nil は TypeError（第 2 引数の有無で見分ける）。残りの tr! / ord は未着手。** 以下は直す前の記録: `"abc".center(5, nil)`（第 2 引数 nil）が CRuby は TypeError "no implicit conversion of nil into String"、koruby は空白で埋めて通す（center / ljust / rjust × 5 encoding の 15 行）。`str.tr!(obj, "z")`（from が to_str を持つ Object）が CRuby は ["zbc", "zbc"]、koruby は戻り値 nil（置換はしている、trb_to_str）。`"abca".tr!("aa", "xy")`（from に同じ文字が 2 回）が CRuby は後勝ち "ybcy"、koruby は先勝ち "xbcx"。`"\xD8\x00".force_encoding("UTF-16BE").ord`・奇数長の UTF-16BE・範囲外の UTF-32BE の `ord` が CRuby は ArgumentError "invalid byte sequence in UTF-16BE"、koruby は 55296 / 0 / 1114112 を返す（3 行）。
- [P2][S] cov_fn88_1129.rb:io_lineno_zero_limit・io_lineno_stringio_*・io_gets_sep_sjis_*・clone_singleton_bad2・data_init_super_bad・mod_constants_bad・sh:*: `f.gets(0)` が lineno を進める（CRuby は 0 のまま、koruby は 1。既出の cov_sio78 の gets(0) の lineno と同じ族）。**【fix-2 で直した】** `StringIO#lineno = 2**64` が CRuby は RangeError、koruby は 18446744073709551616 を保持。`StringIO#lineno = "x"` が CRuby は TypeError、koruby は "x" を保持。`= 2.5` が CRuby は 2、koruby は 2.5。Shift_JIS の File で、第 2 バイトが 0x5C の文字（"\x82\x5C"）の直後の "\n" で行を切る gets が koruby は nil を返す（io_gets_sep_sjis_trail）。`gets("\x5C")` が CRuby は `[130, 92, 92]`（"\x82\x5C" の後で切らず、次の 0x5C まで）、koruby は `[130, 92, 92, 10]`。`Object.new.clone(1)` が CRuby は ArgumentError、koruby は通る。`Data.define(:a) { def initialize(*); super(1); end }.new(1)` が CRuby は ArgumentError、koruby は通る。`Module.new.constants(1, 2)` が CRuby は ArgumentError、koruby は [] を返す。整数の `<<` / `>>` に Float::NAN を渡すと CRuby は FloatDomainError "NaN"、koruby は TypeError "no implicit conversion of Float into Integer"（sh:16:*、35 行の大半）。
- [P3][S] cov_fn88_1129.rb:trb_rev_range・trb_nil・trb_int・temp_name_int・es_array_enums・es_range_enums・es_enum_inspect_size: `"hello".tr!("z-a", "x")` の message が CRuby は `invalid range "z-a" in string transliteration`、koruby は引用なし。`tr!(nil, "b")` / `tr!(1, "b")` の message が CRuby は "no implicit conversion of nil into String"、koruby は "no implicit conversion into String"。`set_temporary_name(1)` の例外 message。`[1, 2, 3].chunk_while { true }.size` が koruby は 1、`slice_when { true }.size` が 3（CRuby は nil、es_array_enums）、`("a".."c").map.size` が CRuby は nil、koruby は 3。`[1, 2].each.with_index(1).inspect` が CRuby は `#<Enumerator: #<Enumerator: [1, 2]:each>:with_index(1)>`、koruby は `#<Enumerator>`。
- [P1][S] cov_fn88_1129.rb:rep_to_str_freeze_self: **【2026-11-29 fix-2 で直した】String#replace は #to_str が返った後にもう一度凍結を見る。`to_str` が nil を返すときの文言は未着手。** 以下は直す前の記録: `s.replace(obj)` の `obj.to_str` の中で `s` を freeze すると、CRuby は FrozenError "can't modify frozen String: \"abc\""、koruby は凍結した文字列の中身を "q" に書き換えて返す（凍結後の書き換え、51 本目の「凍結した値が書き換わる」と同じ族。`to_str` が nil を返すときの message が CRuby は "can't convert RepStr into String (RepStr#to_str gives nil)"、koruby は "no implicit conversion of RepStr into String"、`center(8, obj)` 系も同じ 3 行）。
- [P2][S] cov_fn88_1129.rb:esz_str_enum・esz_lazy_inf_equal: `s = +"abc"; e = s.each_char; s << "d"; e.size` が CRuby は 4（size は呼ぶたびに計算）、koruby は作った時点の 3。`(1..Float::INFINITY).each.size.equal?(Float::INFINITY)` が CRuby は false（Float は heap でも equal? は別物）、koruby は true（P3）。
- cov-88（cov_fn88_1129.rb、分岐（probe）: Hash の select! 系・pack/unpack の b/B/h/H・Integer の << >>・String の tr! / squeeze / center / replace / ord / chr・IO の lineno / gets の区切り・Enumerator の size・Struct / Data の ==・Module の constants / const_set / set_temporary_name / clone / prepend、出力 1659 行、不一致 144）: [P1] 1 件（凍結した String の replace）・[P2] 5 件・[P3] 少数・koruby が落ちた件 0。Hash#select! / keep_if / reject! / delete_if / filter! の 25 形 × 5、unpack / pack の b / B / h / H、squeeze、`center` の通常の引数、`replace`、Struct / Data の ==・eql?・hash（再帰を含む）、const_set の名前検査、set_temporary_name、clone / dup の singleton、prepend の 30 形は一致。
- [P2][S] cov_exc87_1129.rb:h:*:detail_hl_bad・h:*:exception・h:*:new_2・h:Interrupt:new_int・h:Errno::*:new_int（出力 1551 行、不一致 188）: `Exception` 系 46 クラスに共通の差。(1) `e.detailed_message(highlight: nil)` が CRuby は通って "x (Exception)"、koruby は ArgumentError "expected true or false as highlight: nil"（39 行。`full_message(highlight: 1)` は両方 ArgumentError）。(2) `e.exception(e)`（自分自身を引数に）が CRuby は self を返し、koruby は別の複製（`equal?` が false、39 行）。(3) `Exception.new("a", "b")` が CRuby は ArgumentError "wrong number of arguments (given 2, expected 0..1)"、koruby は "a" として通す（28 クラス）。(4) `Interrupt.new(5).message` が CRuby は "5"（String）、koruby は Integer の 5（message が String でない）。`Errno::EACCES.new(5)` 等が CRuby は TypeError "no implicit conversion of Integer into String"、koruby は errno と解釈して "Input/output error"（4 クラス）。
- [P2][S] cov_exc87_1129.rb:sysexit_bad・h:SyntaxError:new: `SystemExit.new(1, 2, 3)` が CRuby は ArgumentError、koruby は通って `#<SystemExit: 2>`。`SyntaxError.new.message` が CRuby は "compile error"、koruby は "SyntaxError"（P3）。
- [P3][S] cov_exc87_1129.rb:signal_bad・h:SignalException:*（30 行）: `SignalException.new("NOPE")` / `SignalException.new(:sym)` の ArgumentError の message が CRuby は "unsupported signal 'SIGNOPE'"（"SIG" を補う）、koruby は "unsupported name 'NOPE'"。
- cov-87（cov_exc87_1129.rb、網: 例外 46 クラス × 36 操作 + 個別の属性（NameError・NoMethodError・KeyError・StopIteration・FrozenError・SystemExit・SignalException・UncaughtThrowError・LocalJumpError・Errno・Encoding 系・RegexpError・NoMatchingPattern 系）+ raise の引数形・rescue の形・ensure / retry の順・cause・Timeout・Thread / Fiber / Enumerator 内の例外 約 190 形、出力 1551 行、不一致 188）: [P1] 0・[P2] 4 件・[P3] 少数・koruby が落ちた件 0。raise の形 約 190（引数・cause・retry・ensure の順・`$!` / `$@`・rescue の形・Timeout・thread / fiber の中の例外）は全て一致。個別の属性（name / receiver / key / status / reason / error_char / signo など）は一致。stack overflow（SystemStackError）は koruby が落ちる恐れがあるためテストから外した（未確認）。
- [P1][S] cov_mp89_1129.rb（repro_proc_map_1129.rb）: `p [1, [2, 3]].map(&proc { |a, b| [a, b] })` が SEGV（master の木、rc=139。backtrace は korb_send_blk_ic → korb_block_yield）。テストでは p#:map / each_with_index / each_pair を外した。原因は未調査。
- [P2][S] cov_mp89_1129.rb:sym18:*・m34:call0/call3・m14:call2/call3: `:+.to_proc` 系ではなく `:method.to_proc` 等の 0 引数呼びで CRuby は ArgumentError、koruby は別の TypeError / false。`Class.method(:new).call(1, 2)` が CRuby は ArgumentError、koruby は Class.new(1) の TypeError。`a.method(:method).call` が CRuby は ArgumentError、koruby は true。
- [P2][S] cov_mp89_1129.rb:m9:super・m25:super・m29:super・um12:super: C メソッドの `Method#super_method` が、Array#each_slice の Enumerable 版などを返す（CRuby は nil）。Class.method(:new).super_method は逆に koruby が nil（CRuby は [Class, :new]）。
- [P2][M] cov_mp89_1129.rb:um12:bind_*・um10:bind_call_b・um14/15:define: Enumerable 由来の `Array.instance_method(:each_slice)` を A / Object / 整数に bind すると koruby は TypeError "bind argument must be an instance of Array"（CRuby は Enumerable の版なので通る）。Comparable#clamp の bind_call(B, 1) が koruby は `__clamp_slow` の NoMethodError。BasicObject#__send__ / Class#new を define_method すると koruby は NoMethodError（CRuby は ArgumentError / TypeError）。
- [P2][S] cov_mp89_1129.rb:p*:def2・p4:def・p14:def: define_method に lambda を渡したあとの `parameters` が CRuby は元の仮引数、koruby は `[[:rest, :more], [:block, :blk]]` や `[]`（`:upcase.to_proc` の arity も -2 / []）。p4:def（`lambda { |a, b = 2, *c, d, ...| }` 後置必須引数）は 64・66 本目と同族で CRuby は ArgumentError・koruby は通す。
- [P2][S] cov_mp89_1129.rb:p*:frozen・p0:ruby2: `proc.clone(freeze: true)` で CRuby 4.1 は ArgumentError（given 1, expected 0）、koruby は clone して frozen 扱い。`proc.freeze` 後の `ruby2_keywords` が koruby は FrozenError、CRuby は通る。Proc.new(1) { } が CRuby は ArgumentError、koruby は通す。
- [P2][S] cov_mp89_1129.rb:m8/m9/m19/m25/m26/m30:eq: C メソッドの Method で `x.hash == x.dup.hash`（7 要素の 4 番目）が CRuby は false、koruby は true。`(1..2).method(:step).call(2, 3)` が CRuby は ArgumentError、koruby は ArithmeticSequence を返す。`(1..2).method(:step) >> 1` が koruby は NoMethodError。
- [P3][S] cov_mp89_1129.rb:m*:curry_neg・m*:curry0・p4:curry1・p15:curry5・um*:bind_call_none: ArgumentError の message が CRuby は "expected 2+" / "expected 1..2" / "(given 0, expected 1+)"、koruby は "expected 2" / "expected 1" / 数なし。Method#inspect が CRuby は `<internal:numeric>:255` や `(*)` を付ける（koruby は付けない）、`:"a b".to_proc.inspect` の引用符、`m*:recv` の source_location（prelude 定義の Integer#times / Kernel#then は CRuby が Array）、Class.method(:new) の owner / inspect（`#<Class:Class>`）、`p*:compose_arity` の合成 Proc の parameters（koruby は [:rest, :a] [:keyrest, :kw] [:block, :b]）。
- cov-89（cov_mp89_1129.rb、網: Symbol#to_proc 22 形 × 19 操作・Method 36 形 × 28 操作・UnboundMethod 18 形 × 22 操作・Proc 34 形 × 約 50 操作（合成 >> <<・curry・parameters・凍結・define_method・instance_exec・Fiber / Thread / Enumerator に渡す）+ 個別 約 130（gen_mp89.rb）。出力 3634 行、不一致 209。P1 1 件（Proc を map に渡して SEGV、テストから外した）、P2 6 件、P3 1 件）
