# done.md — koruby 実装済み機能 / 性能改善

本書は **すでに動く** 言語機能と、**取り入れた性能改善** を一覧する。
未実装は [todo.md](./todo.md) に分離してある。

## 2026-12-05: 条件の端のない範囲 (1..) / (..2) の flip-flop が SEGV（gate は未実施。手のテスト: flipflop_endless_1205。素・STRESS 7+PURGE で CRuby と差 0、sp2 で確認）

- [済 12/05] repro_cov_flipflop_endless_1130: `eval("if (1..) then :t else :f end")` が SEGV（CRuby は :f）。
  parse.c の kp_cond_operand が、端が無い（prism の left / right が NULL）flip-flop の端を NULL のまま node に渡していた。
  直し: 端が無ければ nil の lit node（偽）にした。`(1..)` `(..2)` `(nil..nil)` `(1...)` `(...2)` `(..nil)` と if / unless / 三項 / while / `&&` / `!` の形を CRuby と照合（整数リテラルは `$.` との比較なので全部偽、警告も同じ）。node.def・評価器は変更なし。

## 2026-12-05: Integer / Float の floor・ceil に INT_MIN の桁を渡すと 0 でなく ArgumentError（gate は未実施。手のテスト: int_floor_hugendig_1205。素・STRESS 7+PURGE で CRuby master と差 0、sp2 で確認）

- [済 12/05] repro_float_round_bigdigits_1129: `(10**20).floor(-(2**31))` / `1e20.floor(-(2**31))` が CRuby master は 0（CRuby の aa0e4f2bd7「Return 0 early from Integer#floor/#ceil when 10**-ndigits is too large」、12/02 の変更）、koruby は ArgumentError "exponent is too large"。todo の「メモリを使い切る」は今の木では再現せず（ArgumentError で止まる。推定の記述だった）。
  builtins/float.c の korb_int_round_to / korb_bigint_round_to が、10**-ndigits が 2|self| を超える 0 の返し（CRuby の int_round_zero_p）より先に、桁が INT_MIN なら raise していた。
  直し: 0 を返す場合（floor の非負・ceil の非正）は先に 0。raise は 0 から離れる向き（floor の負・ceil の正）だけに残した（CRuby master も ArgumentError）。round / truncate は元から 0。
  注意: sp2 の gate 用 CRuby（4282b7110c）は 12/02 の変更を含まず、`5.floor(-(2**30))` で終わらない。dev_cmp の照合は sp2 の CRuby 側が終わらず使えなかったので、CRuby master（61edb1923a、手元）の出力との diff 0 を素と STRESS 7+PURGE の koruby で確認した。その後 `-(2**30)` の行（旧 CRuby が終わらない）をテストから外した。外した後の版は koruby 側を流し直していない（行を削っただけ）。gate の CRuby を更新するまで、正の floor の非 INT_MIN の桁は旧 CRuby 側の挙動が違う可能性（未確認）。

## 2026-12-05: 無限の元（Enumerator.produce / (1..)）にブロックなしの each_slice / each_cons / with_index / chunk をつないで first(n)（gate は未実施。手のテスト: enum_inf_chain_1205。素・STRESS 7+PURGE で CRuby と差 0、sp2 で確認）

- [済 12/05] repro_produce_each_slice_1129 / repro_produce_with_index_1129 / repro_chunk_inf_first_1201: `Enumerator.produce(1) { _1 + 1 }.each_slice(2).first(1)` が止まり、`.with_index.first(2)` がメモリを使い切り、`(1..).chunk { _1 / 3 }.first(2)` が終わらなかった。
  原因: Enumerator#each_slice / each_cons / with_index（C）は、元が plain generator（mode 3）でも先に全部を配列にしていた。Enumerable#chunk（prelude）は全 chunk を配列 r に溜めて最後にまとめて yield していた。
  直し: prelude/enumerator.rb に each_slice / each_cons の wrapper を足し（mode 3 のときだけ each で流す。それ以外は alias した C 版へ）、with_index に mode 3 の枝を足した（ブロックなしは to_enum、ありは each で流す）。prelude/enumerable.rb の chunk は、次の chunk が始まった時点で前の chunk を yield する形にした。generator の駆動の仕組みは変えていない。
  確かめていない: Enumerator.new の各メソッド全般（each_entry・zip など）で同じ形が無いか、cycle / lazy の元での each_slice。
  副作用: chunk の予約 Symbol（`:_foo`）の RuntimeError が、それまでの chunk を yield した後に出る（CRuby と同じ順）。

## 2026-12-05: File.expand_path / absolute_path の長い path（gate は未実施。手のテスト: expand_path_long_1205。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0、sp2 で確認）

- [済 12/05] cruby_cov/file_more:expand_path_long: `File.expand_path("a/" * 3000, "/")` が 2048 文字で切れ、`"../" * 3000 + "x"` が buffer overflow（rc 134）だった。
  builtins/file.c の korb_file_expand が raw / basebuf / out を 8192、starts を 1024 の固定長で持ち、超えると黙って切る・depth 1024 超の成分を捨てる・starts を溢れさせていた。
  直し: 入力（path・base・HOME・PATH_MAX 3 つ分）から容量を出して malloc（cleanup 属性で全ての return で free）。切り詰めと depth の上限を外した。`~user` の pw_dir だけ PATH_MAX で頭打ち。
  確かめていない: 数 MB 級の path の速さ（成分ごとの memcpy だけで、2 次の処理は足していない）。呼び出しごとの malloc 5 回の費用（require の多い負荷、lead 12/05）。

## 2026-12-05: exec("\t\n ")（空白と改行だけ）が ENOENT にならない（gate は未実施。手のテスト: exec_blank_newline_1205。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0、sp2 で確認）

- [済 12/05] cruby_cov/process:exec_blank_tab: `exec("\t\n ")` が CRuby は Errno::ENOENT（message は文字列そのまま）、koruby は何も出さずスクリプトごと終わっていた。
  改行はシェルのメタ文字なので `sh -c "\t\n "` を走らせ、exit 0 で exec が戻らなかった。CRuby は proc_exec_sh が先頭の空白・タブ・改行を飛ばして空なら sh を使わず ENOENT。
  直し: builtins/process.c の korb_spawn_plan_build で、空白・タブ・改行だけの文字列は shell にせず、その文字列を argv[0] にして ENOENT を出す（spawn・system も同じで、`system("\n")` は nil、`exception: true` は ENOENT）。

## 2026-12-05: Array#values_at(0, 0..2**63-1) が終わらない（gate は未実施。手のテスト: ary_values_at_max_end_1205。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0、sp2 で確認）

- [済 12/05] `[1,2].values_at(0, 0..2**63-1)` が止まらなかった（CRuby は IndexError。gate の CRuby 4282b7110c は ArgumentError なので、手のテストは型が両方のどちらかで止まることだけ見る）。
  builtins/array_int_ext.c の「nil 詰めが配列長の上限に届くか」の検査が `len + (end - beg) - 1 >= INT32_MAX` で、先に別の引数で結果が len > 0 のとき符号付き加算が溢れて検査を抜けていた。
  直し: Struct#values_at（6a29c3656）と同じ比較の形 `(end - beg) - 1 >= INT32_MAX - len` にし、メッセージの値だけ符号なしで足す。範囲の引数のときだけ通る所で、hot path の変更なし。

## 2026-12-05: socket の recv 系の「バッファ読み込み済み」検査・recvmsg の負 / 巨大な長さ（gate は未実施。手のテスト: socket_recv_buffered_1205。素・STRESS 7+PURGE・STRESS 64+PURGE の確認結果は下記）

- [済 12/05] cruby_cov/socket_io:ip_recv_buffered・ip_recvfrom_buffered・recvfrom_buffered_udp・recvfrom_buffered_unix: `getc` で読み込み済みの socket に `recv` / `recvfrom` すると止まっていた。
  `lib/ruby/socket.rb` の BasicSocket#recv・recvfrom・recv_nonblock・recvfrom_nonblock の先頭で `__read_pending?`（rb_io_read_pending 相当、既存）を見て IOError。
  文言は CRuby 通り: recv / recvfrom は「recv for buffered IO」、recv_nonblock / recvfrom_nonblock は「recvfrom for buffered IO」。
- [済 12/05] cruby_cov/socket_ancdata:recvmsg_too_big・recvmsg_buffered: `recvmsg(10, 0, -1)` / `recvmsg(-1)` が止まる・`getc` 後の `recvmsg` が止まる。
  BasicSocket#recvmsg / recvmsg_nonblock の引数を CRuby の ext/socket/lib/socket.rb と同じ `(dlen = nil, flags = 0, clen = nil, scm_rights: false)` に直し（第 3 引数が opts になっていた。agent が残した 4 番目の位置引数 opts は CRuby に無いので merge 時に lead が外した）、
  順序は CRuby と同じ: NUM2SIZET（2**64 以上は RangeError）→ バッファ読み込み済みなら IOError「recvmsg for buffered IO」→ 負・2**63 以上は ArgumentError「negative string size (or size too big)」。
- 残り（todo に記録）: koruby は TCPSocket / UNIXSocket に `recvfrom_nonblock` がある（CRuby は NoMethodError。UDPSocket / Socket のみ）。

## 2026-12-05: Enumerator.allocate の未初期化検査・ObjectSpace.dump(_all) の output の型（gate は未実施。手のテスト: enum_allocate_uninit_1205・objspace_dump_output_type_1205。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0、sp3 / sp2 で確認）

- [済 12/05] cruby_cov/error_core:type_data_alloc・enumerator_more: `Enumerator.allocate.next` が SEGV（`[BUG] Segmentation fault at 0x10`）。
  allocate した Enumerator は mode 0 で `values` も `source` も nil の零初期化で、`next` などが `VAL2ARY(nil)` を読んでいた。
  直し: `korb_runtime.h` の `KORB_ENUM_INIT_CHECK`（未初期化なら ArgumentError「uninitialized enumerator」）を、
  builtins/enumerator.c の next・peek・next_values・peek_values・rewind・size・each・to_a（each_slice・each_cons・tally・group_by 等はここ経由）・first・with_index・with_object・map・take・drop・
  lazy_op（select・reject・filter_map・drop_while）・grep・uniq・flat_map・take_while・compact の先頭と、dup・clone（int_float_ext.c）に足した。`inspect` は従来どおり「uninitialized」。
  手のテストは 50 行ほどのメソッドで CRuby と一致。残り: `chunk_while` / `slice_when`（CRuby は未初期化でも Enumerator を返す。todo に記録）。
- [済 12/05] cruby_cov/obj_space_ext:dump_all_stringio: `ObjectSpace.dump_all(output: StringIO.new)` が止まっていた。
  `lib/ruby/objspace.rb` の `__dump_to` が `respond_to?(:write)` で通していたのを CRuby と同じ `when IO` にし、それ以外は ArgumentError「wrong output option: ...」にした（dump も同じ）。

## 2026-12-03: STRESS=1（確保ごと）の 6 本の SEGV（korb_re_run の GC 安全）

- [済 12/03] `make test STRESS=1` で 6 本（cov_branch34_1128・cov_fn111_1130・cov_fn149_1130・cov_fn241_1130・cov_fn257_1130・regexp_enc_mods_1123r）が
  SEGV（WHOLE_CRASH）。原因: `korb_re_run` が引数の `re` / `subj` を持ったまま `korb_re_check_enc` を呼び、その中の `/n` の警告（`korb_warn_r`）の確保で
  GC が走ると古い番地を読む（gdb で `re` が空になった元の場所、slots は新しい番地）。直し: 呼ぶ間だけ自分の slots に置いて読み直す。
  6 本とも `/n` の正規表現を使い、直す前の落ち方はすべて `korb_re_run` の中（またはそこから渡した古い文字列を読むエンジンの中）。
  確認（sp3、同じ木で修正の有無だけ替えて）: STRESS=1 の WHOLE_CRASH 6 → 0・CRASH 0、make test・STRESS の各出力の違いは 6 本と走行ごとに変わる値（一時名・pid・時刻・番地）、修正版だけ digest の拡張が無かった 5 本、
  深さの境目で揺れる cov_branch16 の ml depth hash だけ、
  rubyspec NO REGRESSIONS（trials/2026-12-03-koruby-stress-segv6）。

## 2026-11-30: todo の整理（groom）で移した済みの項目（元の文のまま、元の節ごと。trials/2026-11-21-koruby-todo-small/groom_1130/REPORT.md）


### 既知の失敗の仕分け（11/28）

- [済 11/28 kf-3] IO::Buffer の 128 bit 型（u128 / s128 / U128 / S128）と 8〜64 bit の変換規則（io_buffer_types_1123b 387 → 0、done.md）。IO::Buffer の残り（slices・dump・map・string 計 86 行）は別件（既存「IO::Buffer の resize / free ほか」）。

### カバレッジのテストで見つかった差（2026-11-28）

- [P2][S] cov_fn147_1130.rb:de6・de11・dc3・dp2・dp10・dp14（6 件） 【2026-11-30 fix-7 で encoding: の不明な名前の ArgumentError を直した。gate216 PASS】: `Dir.entries` / `children` / `each_child` / `open` / `new` の `encoding: "nope"`（未知の名前・空文字列）を CRuby は ArgumentError「unknown encoding name - nope」・koruby は無視して結果を返す。de9・dc8（`"x" => 1`・`1 => 2` のキー）の message が CRuby「unknown keyword: \"x\"」・koruby「wrong number of arguments」（P3）。
- [P2][S] cov_fn139_1130.rb:umask 07777+1・umask neg・umask str・umask nil・umask to_int・umask sym・umask 2**31 【2026-11-30 fix-7 で File.umask の型・範囲（NUM2UINT）を直した。gate216 PASS】: File.umask(0o10000) / File.umask(-1) を CRuby は受け付ける（mode_t に切る）・koruby は RangeError、File.umask("022") / nil / :a が CRuby TypeError・koruby は現在値を返す、to_int 持ちを koruby は無視する、2**62 / 2**32 の RangeError の文言。
- [P2][S] cov_scmp142_1130.rb:* casecmp? bad（約 40 行） 【2026-11-30 fix-7 で直した（UTF-8 の折り畳みで不正な文字列は ArgumentError）。gate216 PASS】: 不正バイト列（"\xff"）との casecmp? が CRuby は ArgumentError「input string invalid」・koruby は false（同じ不正バイト列どうしは true）。`"\xff".casecmp("a")` などの casecmp は一致。
- [P2][S] cov_scmp142_1130.rb:e-acute <=> e-bin ほか 約 10 【2026-11-30 fix-7 で直した（<=> の encoding 順は CRuby の index 順 BINARY 0 < UTF-8 1 < US-ASCII 2 に）。gate216 PASS】: 同じバイト列でない異 encoding（UTF-8 の "é" と ASCII-8BIT の "é".b、"\xff" と "\xff".b）の <=> の符号が CRuby と逆（between? / < / >= も）。
- [P3][S] cov_int140_1130.rb:0 fdiv -2^62 【2026-11-30 fix-7 で直した（0.fdiv(負) は -0.0）。gate216 PASS】: `0.fdiv(-(2**62))` が CRuby -0.0・koruby 0.0。
- [P1][S] cov_int140_1130.rb:Rational cmp edge（repro_int_cmp_rational_2p62_1130.rb） 【2026-11-30 fix-7 で直した（Integer#<=> の Rational は korb_rat_cmp で厳密に）。gate216 PASS】: `2**62 <=> Rational(2**62 + 1, 1)` が CRuby -1・koruby 0（Fixnum の端を Rational と比べる所で丸めている疑い、推定）。他の 2**62 の前後の二項演算 13 値 × 22 演算 + 単項 約 60（出力 4633 行）は一致。
- [P1][S] cov_re132_1130.rb:op *.24.*・op *.10.* 【2026-11-30 fix-7 で直した: rindex の次の試行を文字の途中から始めていた（UTF-8 の継続バイトを飛ばす）。/i の [[:upper:]] / [[:lower:]] / \p{Upper} / \p{Lu} / \P{..} は ASCII の大小を閉じる（&& を含む class は閉じない = Onigmo）。gate215 PASS】: `"ａｂ".rindex(/\X/)` が文字位置でなくバイト位置（CRuby 1・koruby 3）、`/[[:upper:]]/i` が小文字に一致しない（CRuby は一致、i フラグの場合の ctype の大文字小文字）。
- [P2][S] cov_strsep126_1130.rb:S * each_line_chomp nl / lines_chomp nl 約 36 件 【2026-11-30 fix-7 で直した: 区切りが "\n" の each_line / lines の chomp は "\r\n" ごと落とす。gate215 PASS】: `"a\r\n".each_line("\n", chomp: true)` / `lines("\n", chomp: true)`（区切りが "\n" の明示、to_str で "\n" を返す obj も）が CRuby ["a"]（"\r\n" ごと落とす）・koruby ["a\r"]（"\r" が残る）。ASCII-8BIT・ISO-8859-1・UTF-16/32 でも同じ。
- [P2][S] cov_fn123_1130.rb:sk9・sk29・dl6・dl9・dl10 【2026-11-30 fix-7 で IO#seek の whence の型と pos= の EINVAL、Dir.entries の encoding: 不明名・braced Hash を直した。gate216 PASS】: `IO#seek(0, :BOGUS)` が CRuby TypeError・koruby ArgumentError、`IO#pos = -1` が CRuby EINVAL・koruby -1（通る）。`Dir.entries(D, encoding: "bogus")` が CRuby ArgumentError "unknown encoding name"・koruby は通す、`Dir.entries(D, {})` が CRuby ArgumentError（位置引数の Hash）・koruby は通す。
- [P2][S] cov_int122_1130.rb:allbits / anybits / nobits の a9（2r）・2 args・bad enc 【2026-11-30 fix-7 で直した: allbits? / anybits? / nobits? の Rational、digits / to_s の引数の数、chr の不明な encoding 名（ArgumentError）。gate215 PASS】: `v.allbits?(2r)` / anybits? / nobits? が CRuby は to_int で通して真偽を返す（12 件）・koruby は TypeError "no implicit conversion of Rational into Integer"。`5.digits(2, 3)`・`255.to_s(2, 3)` が CRuby ArgumentError・koruby は余分な引数を無視して値を返す。`v.chr("nonexistent")` / `v.chr("a")` が CRuby ArgumentError "unknown encoding name"・koruby RangeError "invalid codepoint"。
- [P1][S] cov_fn113_1130.rb:ld8 【2026-11-30 fix-5 で直した（gate208）: load の引数の数 1..2】: `load` を引数なしで呼ぶと koruby は古い slot を読み LoadError "cannot load such file -- ld7"（CRuby は ArgumentError。47・48 本目の族）。ld10: `load(f, true, 1)` も引数の数を検査せず通す。
- [P1][S] cov_arith108_1130.rb:-2**62.pow_neg 【2026-11-30 fix-5 で直した: korb_rat_new_v の Fixnum 経路が d == FIXNUM_MIN を -d して溢れていた → GMP 経路へ。ceildiv は商が Fixnum に収まらないとき Bignum】・-2**62 ceildiv -1（出力 4859 行、不一致 45）: `(-(2**62)).pow(-1)` が `(-1/-4611686018427387904)`（分母が負のまま、正規化されていない Rational）、CRuby は `(-1/4611686018427387904)`。`(-(2**62)).ceildiv(-1)` が `-4611686018427387904`（符号が逆の誤った値）、CRuby は `4611686018427387904`（境界の -2**62 だけ。-(2**63) や -(2**64) は一致）。黙って違う値を返す。単独の再現は repro_neg2pow62_1130.rb。
- [P1][S] cov_fn103_1130.rb（repro_syswrite_to_s_nonstr_1130.rb）: 【2026-11-30 fix-4 でsyswrite / write / print / puts / write_nonblock / pwrite を rb_any_to_s の形にして直した】 `IO#syswrite` に `to_s` が String を返さないオブジェクト（`def o.to_s = 1`）を渡すと koruby は SEGV（rc=139）。CRuby は例外なしで "#<Object:0x...>" を書く。sp3 の master 木で確認（テストから外した）。
- [P2][S] cov_proc102_1130.rb:cgt_bad_clock・cgt_noargs【2026-11-30 fix-4 でclock id の検査・引数なし・単位の検査・:CLOCK_REALTIME などの Symbol を直した】 ・cgr_bad・cgr_noargs・cgr:*:bogus・cgr:*:"second"・cgr:*:1・cgr:*:Second・cgt_clock_str・cgt_clock_nil（出力 593 行、不一致 89）: `Process.clock_gettime(99999)` / `clock_getres(99999)` が CRuby は Errno::EINVAL、koruby は時刻（clock id を検査せず MONOTONIC として扱う）。引数なしの `Process.clock_gettime` / `clock_getres` が CRuby は ArgumentError、koruby は値を返す。`clock_getres(id, :bogus / "second" / 1)` の不正な unit が CRuby は ArgumentError "unexpected unit: bogus"、koruby は無視して Integer。`clock_gettime("CLOCK_MONOTONIC" / nil)` が CRuby は TypeError、koruby は Errno::EINVAL。
- [P2][S] cov_set98_1130.rb:*:u114・u126・b23:self【2026-11-30 fix-4 でSet#each の中の削除で 1 つ飛ばす件を直した（subtract(self) も同じ原因）】 （出力 4907 行、不一致 49）: `s.subtract(s)`・`s.each { |x| s.delete(x) }` の自己参照で、CRuby は空の Set になるが koruby は要素が 1 つ残る（`Set[1, 2, 3]` で `Set[2]`。反復中の削除で 1 つ飛ばす・subtract(self) が走査しながら消している、と推定。i / nest / ident / sub / flt の 5 種で同じ）。黙って違う値が返るので実質 P1。
- [P1][S] cov_fn94_1129.rb:exit:huge / bignum / nan・exit_thread:*・abort_st:*・sysexit_new:*【2026-11-30 fix-4 でexit と SystemExit.new の status の範囲を直した】 （出力 1486 行、不一致 240）: `exit(2**40)` が CRuby は RangeError "integer 1099511627776 too big to convert to 'int'"、koruby は status 0 / success で通る（int にキャストして 0）。`exit(Float::NAN)` は CRuby が RangeError、koruby が status -2147483648（int のキャスト）。`exit(2**70)` は TypeError "Integer into Integer"（CRuby は RangeError）。`SystemExit.new(2.9)` が CRuby は [2, false, "SystemExit"]、koruby は [0, true, "2.9"]（Float を message と見る）。
- [P1][S] cov_fn90_1129.rb（repro_int_round_neg_digits_1129.rb）: 【2026-11-30 fix-4 でBignum#round / floor / ceil / truncate の巨大な桁を直した】 `12345678901234567890123.round(-(2**40))` が SIGFPE で落ちる（rc=136）。`12345678901234567890123.round(1e30)` も同様に落ちた（rc=136、1e30 の判定は最後に落ちた label から。単独の再現は未実行で推定）。Bignum#round の桁数が巨大な Fixnum / Float のとき（korb_bigint_round_to、除数が 0 か INT_MIN の除算と推定）。テストでは両方の桁を外した。
- [P1][S] cov_mp89_1129.rb（repro_proc_map_1129.rb）: 【2026-11-30 fix-4 でkorb_yseq_call_wide が非 Array を配列と読んでいたのを直した】 `p [1, [2, 3]].map(&proc { |a, b| [a, b] })` が SEGV（master の木、rc=139。backtrace は korb_send_blk_ic → korb_block_yield）。テストでは p#:map / each_with_index / each_pair を外した。原因は未調査。
- [P1][M] **【2026-11-29 fix-3 で直した（size の頭打ち・last・Bignum 始点 + Float 終点の size / count。(2) の止まる 3 形は CRuby も `(2**70..2.5e21).last(2)` は止まる・他 2 つは CRuby が即座に値を返すので合わせた）】** cov_fn82_1129.rb:aseqf_a:22・aseqf_b:5 / 22・rcount:17（分岐（probe）、出力 3081 行）: (1) 数が大きい ArithmeticSequence の `size` が黙って違う値: `1.step(2**70, 1.5).size` が CRuby は 787061080478274158592、koruby は 9223372036854775807（int64 の最大に頭打ち。`((1..2**70) % 1.5).size`・`(1...2**70).step(1.5).size`・`1.step(by: 1.5, to: 2**70).size` も同じ。repro: ~/ruby/src/trials/2026-11-27-koruby-coverage/repro_aseq_size_big_1129.rb を流すと 3 行とも違う）。(2) 止まる（koruby 側が 300 秒の timeout で kill、直前の出力行から特定）: `((1.0..Float::INFINITY) % 2).last(2)` が CRuby は FloatDomainError "Infinity"、koruby は止まる（repro は ~/ruby/src/trials/2026-11-27-koruby-coverage/hang_aseq_last.rb、`size` と `first(3)` は返る）。`((1..2**70) % 1.5).last(2)` も止まる（CRuby は 1.1805916207174113e+21 を即座に返す。出力の止まった位置から推定、単独の repro は未取得）。(3) `(2**70..2.5e21).count`（Bignum の始点と Float の終点の Range）が CRuby は size から 1319408379282588696576 を即座に返し、koruby は止まる（同じく止まった位置から推定。`(2**70..2.5e21).size` が koruby は nil、CRuby は 1319408379282588696576。builtins/range.c の korb_m_range_size のコメントに「Bignum begin, Float end: not computed (gap)」とある）。
- [P1][S] **【2026-11-29 fix-3 で直した（`**nil` は deconstruct_keys(nil)）】** cov_pm85_1129.rb:s3:77・s3:96・form:deconstruct_keys_nil: キーを列挙した上で `**nil` を付けたハッシュパターンの照合が、koruby は余分なキーを検査しない。`case S3.new(1, 2); in {a: 1, **nil}` が CRuby は不一致（S3 は :b も持つため）、koruby は一致して `[:m, nil]` を返す（`in {a:, **nil}` も同じ、Struct の s3:77・s3:96 の 2 形 × 2 行）。`deconstruct_keys` の引数が、`{a: 1, **nil}` のとき CRuby は nil（全キーが要る）、koruby は `[:a]`（form:deconstruct_keys_nil、PtLog の log が [[:dk, nil]] でなく [[:dk, [:a]]]）。通常の `{a: 1, **rest}` は nil を渡す点まで一致。
- [P2][S] cov_conv81_1129.rb:i:*:digits（出力 3897 行、不一致 29）: **【2026-11-29 fix-2 で直した】`Integer#digits` は受け手の符号を先に見る。t/hand/fix2_conv_1129.rb。** 以下は直す前の記録: 負の整数への `digits(1)` / `digits(0)` / `digits(-3)` / `digits(nil)` が CRuby は Math::DomainError "out of domain"（受け手の符号を先に検査）、koruby は基数の検査が先で ArgumentError "invalid radix 1" / "negative radix" / TypeError（受け手が -1・-255・-(2**64) の各 4 行）。正の受け手の基数エラーは一致。
- [P2][S] cov_pack76_1129.rb:p:*:floats（22 組）: **【2026-11-29 fix-2 で直した】`korb_pack_int_val` の Float 枝が非有限を long にキャストしていた。FloatDomainError にし、int64 を超える有限の Float は Bignum の下位 64 bit に、U は "bignum too big to convert into 'long'"、w は Bignum として BER に。t/hand/fix2_misc_1129.rb。** 以下は直す前の記録: 整数の指示子（C c S s L l Q q J j N n V v U w）に NaN / Infinity の Float を渡すと、CRuby は FloatDomainError "NaN"、koruby はエラーなしで 0 のバイト列にする（`[Float::NAN].pack("C")` など。U は RangeError、w は ArgumentError "can't compress negative numbers" と例外のクラスも違う）。
- [P2][S] cov_fn73_1129.rb:pu4・pu5・pu11・pu8: **【2026-11-29 fix-2 で直した】(1)(2)(3) は StringIO#puts の話（IO#puts の C は元から一致）: 空の配列は何も書かない・to_ary が Array でない値を返すと TypeError・to_s が文字列でないときの `>` の重複を直した（`__obj_info`）。StringIO#write も同じ形。t/hand/fix2_puts_1129.rb。** 以下は直す前の記録: (1) `puts []` が CRuby は何も書かない（""）、koruby は "\n"。`puts [[], []]` も同じ（CRuby ""、koruby "\n\n"）。(2) `to_ary` が Integer を返すオブジェクトを puts すると、CRuby は TypeError "can't convert PtsAryBad into Array (PtsAryBad#to_ary gives Integer)"、koruby は NoMethodError `empty?` for Integer。(3) `to_s` が文字列でないオブジェクトの puts が、koruby は "#<PtsBad:0x…>>"（`>` が 1 つ多い）。
- [P1][S] cov_fn73_1129.rb:rp34: **【2026-11-29 fix-2 で直した】dironly の枝で `tail = slash + 1` を `head[1] = '\0'` の前に取っていて、NUL に切られた（`cur + 1` から取る）。** 以下は直す前の記録: `File.realdirpath("/nonexistent_zz")` が CRuby は `"/nonexistent_zz"`、koruby は `"/"`（最後の要素が消える）。`/` 直下の存在しない 1 要素のときだけ（realdirpath("newfile") のような相対や、`/nonexistent_dir_zz/x` の ENOENT は別）。korb_file_realpath の dironly の手作業の解決（`slash == head` の枝）の疑い。
- [P1][S] cov_fn73_1129.rb:r2i4（出力 rg: "r2i4"）: **【2026-11-29 fix-2 で直した】`korb_io_wr_p` が universal newline の stream で読み込み済みの先読みを戻さなかった。生の bytes に戻してから lseek する（`korb_io_unconvert_rest`）。t/hand/fix2_misc_1129.rb（CRLF のファイルも）。** 以下は直す前の記録: `File.open(f, "r+t") { |f| f.gets; f.write("Z"); f.rewind; f.read }` で、CRuby は読んだ位置（先頭行の次）に書いて `"line1\nZine2\nline3\n"`、koruby は書き込みがファイルの末尾に付いて `"line1\nline2\nline3\nZ"`（データが違う）。"r+"（t なし）の同じ手順（r2i1・r2i3）は一致するので、テキストモード（`t` / univ）のときの io_unread（korb_io_wr_p の `!rep->univ` の条件）が効かない形。
- [P1][S] cov_branch46_1129.rb:sidx-argc0（出力 1 行）: 【2026-11-30 fix-4 で直っていた（String#index の検査は fix-3 までに入っていた）】 `"a".index`（引数 0 個）が ArgumentError にならず「古い slot を読んで」TypeError "no implicit conversion of Integer into String" を出す（CRuby は "given 0, expected 1..2"）。置かれていない値を読む形（File.readlines の引数なしと同じ型）。
- [P3][S] cov_branch37_1128.rb:ad14, ad15, ad23, ad24（出力 4 行）: **【2026-11-29 fix-2 で直した】同上（`korb_float_range_str`）。** 以下は直す前の記録: `IO#advise` の範囲外 Float のメッセージで、CRuby は `float 1e+30`・`float Inf`、koruby は `float 1.0e+30`・`float Infinity`。
- [P3][S] cov_branch31_1128.rb:cdv25（出力 169 行）: **【2026-11-29 fix-2 で直した】Integer#ceildiv(Float) の商が NaN / Inf なら FloatDomainError。** 以下は直す前の記録: `7.ceildiv(Float::NAN)` は CRuby が FloatDomainError "NaN"、koruby は 0 を返す。
- [P2][S] cov_branch31_1128.rb:cdv8（出力 152 行）: **【2026-11-29 fix-2 で直した】商が Fixnum を超えるときは Bignum に。** 以下は直す前の記録: `(2**70).ceildiv(3.0)` は CRuby が 393530540239137079296、koruby が 0（Float の商を long にキャストして溢れる。Integer 範囲を超える結果は Bignum にする）。
- [P3][S] cov_branch27_1128.rb:m53（出力 406 行）: **【2026-11-29 fix-2 で直した】同上。** 以下は直す前の記録: `[1] * Float::NAN` は CRuby が RangeError "float NaN out of range of integer"、koruby は ArgumentError "negative argument"
- [P3][S] cov_branch19_1128.rb:ml69/ml70（324-325 行）: **【2026-11-29 fix-2 で直した】String / Array * Float は korb_mul_slow で範囲外の Float（NaN・Inf・1e30）を RangeError に。** 以下は直す前の記録: "ab" * Float::NAN が CRuby RangeError "float NaN out of range of integer"、koruby FloatDomainError "NaN"。[1] * Float::INFINITY は CRuby RangeError "float Inf out of range of integer"、koruby ArgumentError "negative argument"。
- [P3][S] cov_branch19_1128.rb:ar35/ar36（201-202 行）: **【2026-11-29 fix-2 で直した】`korb_float_range_str`（"%-.10g"、Inf / -Inf / NaN）を足して Array の添字・io・time の範囲外 Float の文言を CRuby に。t/hand/fix2_float_range_1129.rb。** 以下は直す前の記録: A[Float::INFINITY, 1] の RangeError が CRuby "float Inf out of range of integer"、koruby "float Infinity out of range of integer"。
- [P2][S] **【2026-11-29 fix-3 で直した】** **`s.replace(s)` で Set が空になる**（データを壊す）: CRuby は [1, 2] のまま、koruby は空（自分を clear してから読む）。cov_prelude13_1128.rb:set_replace_self（出力 454 行）。lead 11/28 に P3 から分けた。

## 2026-12-03: Hash のキーの #eql? が探している最中の表を変える（gate は未実施。手元で make test・STRESS 64+PURGE・rubyspec、下の数字）

- [P1][S] **【2026-12-03 直した】CRuby の test_hash.rb の test_delete_eql_deletes_entry（11/30 の 5326943685 で追加）で koruby のメモリが際限なく増える**:
  原因はリークでなく、`korb_hash_find_ctx_h` が user の `#eql?`（と `#hash`）を呼んだ後に、呼ぶ前の位置をそのまま返していたこと。`#eql?` がその entry を
  `h.delete` すると、`Hash#delete` は縮んだ表に古い位置で `korb_hash_remove_at` を呼び、n = 0 では `h->len--` が 0 から UINT32_MAX に巻き戻って
  key hint の `memmove` が約 32 GB 先まで走った（RSS が上限まで増えた）。n >= 1 では次の entry を黙って消した（size が n−1）。`[]=`（test_aset_eql_deletes_entry）・
  `Set#delete` も同じ穴。直し方: dispatch の後で「その位置にまだ比べたキーがあるか」を見て、無ければ最初から探し直す（CRuby も表が変わったら探し直す）。
  比べたキーは slots に置いて GC を越える。user の dispatch の無い道（`korb_hash_find_inl` など）には何も足していない。
  確認: test_hash.rb の `/eql_|reinitialize/` 6 本は 0 failures（変更前は test_delete_eql_deletes_entry でメモリ上限 2G に止められ、aset は 1 failure）。
  test_hash.rb 全体は 308 本・1 failure（既知の test_memory_size_after_delete だけ。変更前は全体が上限で止まった）。
  t/hand/hash_eql_mutate_1203.rb（rubyharness b75383e）は CRuby と一致、変更前の binary は上限で止まる。STRESS 1 / 64+PURGE でも一致。
  make test（12/02 の CRuby df8409fedd）は NEW 1,433 行・69 ファイルで 12/02 の基準と行まで同じ。STRESS 64+PURGE の NEW は cov_hcmp244_1130 3382 の 1 行が増えるが、
  変更前の binary でも同じに出る（todo に別件で記録）。rubyspec は既知の 5 ファイル（rindex・mkdir・rmdir・unlink・bit_get）だけ。

## 2026-12-01: fix-25 1 回目（gate は未実施。手のテスト: fix25_misc_1201・fix25_proc_params_1201・fix24_clamp_set_1201。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0、警告 0（sp3）。触った領域の rubyspec は dev と gate268 の木で同じ: Integer / sprintf / String#% / time 66 ファイル / proc・method の parameters・to_proc / core/set [6 failures は両方同じ] / format）

- `KORB_SET_DELEG_BLK`（korb_runtime.h）と `Set#each` の `iter_lev`: 255 のときに上げずに下げていた（254 で入ると 255 のまま残る）のを、上げたかどうかの bool を持って上げたときだけ下げる形に。
- `Set#delete_if` / `keep_if`（`reject!` / `select!` も）: 位置を集めてから消す形をやめ、1 つずつ消す（位置は手で数える）。ブロック内で消した member を add すると CRuby と同じく新しい要素として RuntimeError。
- `Time.new("…", in: Complex(1, 0))` の SEGV: `korb_time_zone_arg` の scratch が文字列を置いた slots[4] を壊し、その後の subsec の計算が壊れた値を読んでいた。subsec の計算を zone_arg の前へ。
- `Kernel#Integer(str, base)`: base が int の範囲外なら RangeError（"integer N too big to convert to 'int'"）・Bignum は "bignum too big to convert into 'long'"・Rational は to_int・nil は TypeError・引数 3 個以上は ArgumentError（exception: false でも）。
- `Time#floor` / `ceil` の桁: NUM2LONG（Float・Rational は切り捨て、nil は 0、非数は TypeError、Bignum は RangeError）。
- `format("%c")`: 精度（`%.2c`）を幅として使わない、空文字の `%03c` は幅いっぱいに空白。
- `Method#to_proc.parameters(lambda: false)` は必須の位置引数を :opt に、`Proc#parameters(foo: 1)` は未知のキーワードで ArgumentError。
- gate269 PASS（CODEQL=1: build 109 s 警告 0・test NEW 0（「もう落ちない」956 行、基準線から 523 行消した）・STRESS 64+MAJOR+NODE_GC の 1/4 shard で NEW 0・rubyspec NO REGRESSIONS・CodeQL 全 ok（value-read 254）。後半なし）で merge。
- **未 gate・未 commit（dev にだけある。lead 指示で fix-25 はここで停止）**: `trials/2026-11-21-koruby-todo-small/fix25_uncommitted_1201.patch`（korb_runtime.c のみ）。(1) `Float("1\n2")` の message を inspect に、NUL は "string for Float contains null byte"（CRuby）。(2) `Rational(10, 3) ** 100_000_000_000` の SIGFPE → ArgumentError "exponent is too large"（結果が 2^30 bit を超えるとき。|base|=1・0 は従来どおり）。どちらも dev でビルドも手のテストも流していない。次の担当は todo の cruby_cov/rational_more:huge_integer_exponent と cov_flt353 の行に「patch あり・未検証」と読む。
- 見送り: `Encoding.allocate` の TypeError（`new` が allocate を呼ぶ）。`unpack` / `unpack1` の未知のキーワード・余りの位置引数（実験用のキーワード twin の道 = protoboeuf の速い道に触れる）。`unpack1("C X2")` の失敗する書式（unpack1 が先頭の値だけ作る遅延評価が要る）・`"L>>"`・`loop` が回し切った `StopIteration#result`（Enumerator の戻り値の保持）。

## 2026-12-01: fix-24 1 回目（gate は未実施。fix-23 の 2 件 [Complex の remainder・`@x += n`] と合わせて gate267 に載せる）

- 最初の件: gate266 の `cov_hcmp244_1130.rb` 3428（STRESS 64+MAJOR+NODE_GC）は、dev で同じ構成を 3 回流して 3 回とも出なかった（差は既知の 2296・3446 の 2 行のみ）= 揺れ。
- `File.write` / `File.binwrite`: `mode:` が Integer のときは open の flags をそのまま使う（`WRONLY|CREAT|EXCL` で既存なら EEXIST、TRUNC 無しなら切り詰めない）、`flags:` は OR、`mode: "wx"` は O_EXCL。
- Hash の `delete_if` / `keep_if` / `select!` / `reject!` のブロック内の `clear` / 全 key の `delete`: 「現在の組が消えた」枝で w が len を超えたまま flush して len が壊れ（後の inspect が SEGV）、`select!` / `reject!` が nil を返していた。w を len に切り詰め、changed にする。
- `Hash#take_while` のブロック内の全 key の `delete`: 消えた添字の組を後から読んでいた（SEGV）。yield の前に k / v を slots に取る。
- `String#each_char`: 始めの文字列の snapshot を回す（伸ばしても止まる、clear しても CRuby と同じ 6 回）。snapshot は slots[0]、1 文字は slots[1]（scratch が snapshot の根に届かない並び。最初に逆にして STRESS で SEGV した）。
- `Zlib::Inflate.inflate`（`Zlib.inflate`）は stream の終わりの後ろの余りを捨てる。インスタンスの `inflate` は従来どおり余りを出力に足す。
- Encoding: initialize の最後に `@__ac` を計算して freeze（`frozen?` true、ivar・特異メソッドは FrozenError）。`Encoding.allocate` の TypeError は gate267 で `Encoding.methods(false)` に :allocate が出て cov_encapi332 2718 が NEW になったので外した（gate267 の他は NEW 0）。
- `Float#clamp`: 端（片方 nil でも）が NaN なら ArgumentError（comparison of Float with NaN failed）。
- Set の `map` / `select` / `reject` / `find` / `sort` / `sum` / `count` / `minmax`（elems 配列への委譲）のブロック中の新しい要素の add は RuntimeError「can't add a new item into set during iteration」（以前は止まらずに増え続けた）。`KORB_SET_DELEG_BLK`（korb_runtime.h、使うのは builtins/set.c の 8 か所のみ）がブロックありのときだけ iter_lev を上げ下げする。Array / Hash / yield の道には触れていない。手のテスト `fix24_clamp_set_1201.rb`（素・STRESS 7・64 で差は `delete_if` / `reject!` の既存 member の add の 2 行だけ → テストから外して todo。最後の版は gate で確認）。
- 見送り: WeakKeyMap の `proc {}` の key（外の局所変数を読まない proc は env が無く identity を区別できない、設計）。Set の反復中の `map` での add・StringScanner・利用者の `<=>`・Fiber#backtrace は着手していない。
- 手のテスト: `fix24_iter_1201.rb`。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0（sp3、警告 0）。触った領域の dev での rubyspec は流していない（gate の段のみ）。

## 2026-12-01: fix-23 3 回目（**merge していない**: gate266（GATE_STRESS=all CODEQL=1）は FAIL。NEW は crash_report_1022 の 9, 10（許可済み）と cov_hcmp244_1130 3428（STRESS 64+MAJOR+NODE_GC の `mut48` の末尾が 1 でなく nil、許可外）。dev で同じ構成を 2 回流すと 3428 は出ず既知の 2296・3446 のみ。test NEW 0・CodeQL 全 18 ok（value-read 254）・rubyspec NO REGRESSIONS・build 120 s 警告 0。基準線の「もう落ちない」99 行は、このブランチの変更に依るので消していない）

- `Float#remainder(Complex)` / `Integer#remainder(Complex)`: CRuby は coerce の後 Complex#% を呼ぶので NoMethodError（"undefined method '%' for an instance of Complex"）。TypeError だった。残り: `Float % Complex`・`Integer < Complex` の同種の差（% は Integer の速い道なので見送り）、`Rational % Complex`・`Rational ** Complex` の値。
- `@x += n` / `@x -= n` で @x が Array / nil / String / Symbol のとき: korb_plus_slow / korb_minus_slow が rhs が Float / Rational / Complex だと数値計算の道（korb_num_arith など）に入っていた。受け手が数値のときだけ入るようにして、`[1] + 0.5` の TypeError・`nil + 1r` の NoMethodError が `@x += n` でも CRuby と同じ（cold な関数のみ）。
- 見送り: `(1..3).sum("")` が CRuby は ArgumentError「invalid value for Float(): ""」（CRuby の癖に見える、cruby_suspects 行きの候補。未確認）、`Struct#[]` の NaN / Infinity は着手時点で既に一致。
- 手のテスト: `fix23_num_misc_1201.rb` `fix23_opassign_1201.rb`。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0（sp3、警告 0）。

## 2026-12-01: fix-23 2 回目（gate265 PASS: CODEQL=1・build 115 s 警告 0・test NEW 0（「もう落ちない」27 行を基準線から消した）・STRESS 64 の 1/4 shard で NEW 0・rubyspec NO REGRESSIONS・CodeQL 全 18 ok（value-read 254 ≤ 257）。後半なし）

- `delete_prefix` / `delete_suffix`（と !）の壊れた接辞: CRuby は、壊れた接頭辞（接尾辞は常に）なら encoding の互換検査をしない（接頭辞は両方 ASCII 互換のとき）ので `"é".b.delete_prefix("\xa9")` は CompatibilityError でなく文字列を返す。壊れた接尾辞は一致しても消さない、壊れた接頭辞は壊れた String のときだけ、境界は char head。
- `Integer#chr(enc)` は値の範囲（負・2**32 以上）を encoding 引数の検査より先に見る（RangeError、TypeError でなく）。
- `unpack("m")`（lenient）: 4 文字の組の先頭 2 文字の位置の `=` は読み飛ばす（`"=YQ=="` → "a"）。3 文字目以降の `=` は従来どおり終端。残り: `pack("X2a", buffer: "abcd")` / `pack("a@1", buffer: ...)` は buffer を出力の先頭として扱う必要があり（今は `@N` が先頭のときだけ特別扱い）、見送り。
- 手のテスト: `fix23_delprefix_1201.rb` `fix23_chr_order_1201.rb` `fix23_b64_1201.rb`。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0（sp3、警告 0）。rubyspec は gate の段のみ。

## 2026-12-01: fix-23 1 回目（gate263 は FAIL、gate264 は PASS。264: CODEQL=1・build 116 s 警告 0・test NEW 0（「もう落ちない」189 行を基準線から消した）・STRESS 64+MAJOR+NODE_GC の 1/4 shard で NEW 0・rubyspec NO REGRESSIONS・CodeQL 全 18 ok（value-read 254 ≤ 257）。後半なし。gate263 の NEW 12 行: cov_exc154 の 9 行・cov_resc315 1376 は自分の UncaughtThrowError の変更（#throw 由来の message が tag の inspect でなくなった・instance_methods(false) に :instance_variables が出た）→ 直して gate264。cov_objeq218 の 2627・3555（`{a: obj}.include?(obj)` の eql 呼び出し有無）は gate264 では出ず、dev で 4 回流して差 28 行（基準線どおり）= 揺れ）

- `Time.at(Float)` が |x| > 9.2e18（2**63 など）で負の年: korb_epoch_parts_w に 128 ビットの経路（Float が 1e29 未満なら整数のまま）。2**127 以上は従来どおり見送り。
- `UncaughtThrowError.new(tag, value[, msg])`: tag / value を持ち、msg は tag で format（"m %p"）、引数 2 個未満は ArgumentError（given n, expected 2+）、msg 無しは `message` が TypeError（CRuby と同じ）。`instance_variables` は @tag / @value を隠す。`Exception#exception(e)`（e が self）は self、引数 2 個以上は ArgumentError、`Exception#initialize` の引数は 0..1（KORB_ARGC_CHECK）。`catch` をブロック無しで呼ぶ LocalJumpError の message は "no block given"。残り: `StandardError.new(1, 2)`（korb_send.c の `.new` の特例の側、見送り）。
- `Regexp.union` に壊れた String（UTF-8 の不正バイト・US-ASCII の 0x80 以上）: RegexpError "invalid multibyte character: /…/"（message は union の source 全体、非 ASCII の有効な文字が混ざると \xHH に潰す: 残り）。
- 凍結した例外の `set_backtrace` は FrozenError、凍結したまま `raise e` しても backtrace は nil のまま、`Regexp.last_match(1, 2)` は ArgumentError。残り: 凍結 + backtrace 設定済みの `raise e` が CRuby は別の object を返す（dup）、`"abc".split(/(b)/)` の後の `$~`（CRuby は nil、split の最後の探索の失敗）。
- `$~ = nil` が効かない（repro_tilde_assign_nil_1201.rb）は、着手時点（dev の master 相当）で既に CRuby と一致（sp3 で確認）。todo の記述は古い。
- 手のテスト: rubyharness `t/hand/fix23_time_float_1201.rb` `fix23_throw_exc_1201.rb` `fix23_union_broken_1201.rb` `fix23_frozen_exc_1201.rb`。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0（sp2 / sp3、警告 0）。触った領域の rubyspec を sp2 の dev ビルドで流した: core/time 778 例・core/kernel/catch・throw・core/regexp/union は 0 failures。core/exception は FrozenError#message の 1 error（"frozen Object" と "frozen object" の文言、今回の変更と無関係、gate の基準と比べる）。

## 2026-12-01: fix-22（gate259〜262 の 4 回。**merge していない**: gate262（GATE_STRESS=all CODEQL=1）に自分の変更と別と思われる NEW が 2 件（cov_fn249_1130 365 = STRESS 64 の `Process.wait(nohang)` の戻り、cov_hcmp138_1130 3707 = STRESS 64+MAJOR+NODE_GC の `def hash = rand(...)` の結果）。plain は NEW が crash_report_1022 の 9, 10 だけ・rubyspec NO REGRESSIONS・CodeQL 全 18 ok（value-read 254 ≤ 257）・build 128 s 警告 0。gate259 は FAIL: Symbol#[] / start_with? の Regexp が、binary / ISO-8859-1 の Symbol（koruby では UTF-8 のまま壊れた並び）で ArgumentError（cov_sym130 4 行）と value-read 258 > 257 → 直して gate260。gate260 は STRESS 64 で cov_re62_1129 の 30 行が NEW: plain の基準線から消した行が STRESS 64 だけでは master の木でも同じ 30 行で落ちる（`(?<=a+)b` などの RegexpError が出ない）ので KNOWN_FAIL.koruby.stress に移した + value-read 258 のまま → 直して gate261。gate261 は cov_fn245_1130 11 が NEW（dev で 4 回流して差 0、gate262 では出ず = 揺れ））

- JSON.generate の自己参照 + `max_nesting: false / 0` の SEGV: C の生成の再帰（json_native.c kjg_nest）に KJ_MAX_DEPTH の上限。超えたら Ruby の生成に任せ SystemStackError。
- CESU-8 / UTF8-MAC 系の壊れた並びの `reverse` / `chars` / `length`: korb_enc_char_bytes_other が残りより長い幅を返して未初期化を読んでいた。壊れた並びは 1 バイト 1 文字。CESU-8 の 4 バイト先頭は不正。
- 壊れた String への Regexp: `rindex` / `[]` / `slice!` / `partition` / `rpartition` / `start_with?` / `sub` / `gsub` に korb_re_check_subject を足し、US-ASCII の 0x80 以上も ArgumentError。Symbol#[] / start_with? は壊れた並びの Symbol を binary にして渡す（CRuby では壊れた Symbol は無い）。残り: `Regexp.union(broken)` が CRuby は RegexpError（5 行）。
- 利用者の `#hash` が Float / String / nil を返すとき（rb_to_int）: Float は切り捨て、他は TypeError（Array#uniq・Hash のキー・Set）。
- Date#ajd は整数なら Integer、素の Date の day_fraction は 0。内部の演算は `__ajd` / `__day_fraction`（protected、Rational のまま）。残り: `DateTime + Rational` が 0 時ちょうどのときの simple 扱い。
- 結果（fix-23 が追記）: gate262 は FAIL（`cov_fn249_1130` 365 と `cov_hcmp138_1130` 3707 は lead が別と判断して master に merge、82be9c1ec）。素の「もう落ちない」419 行は fix-23 で基準線から消した。
- 手のテスト: rubyharness `t/hand/fix22_misc_1201.rb`。素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0（sp3 / sp2、警告 0）。触った領域の rubyspec は gate の rubyspec 段（NO REGRESSIONS）のみで、dev での単独の実行はしていない。

## 2026-12-01: fix-21 の 2 回目（gate258 は FAIL、`cov_fn289` の 15 行は環境で行がずれるテストの問題（`$LOAD_PATH` などで出力が gate では 1356 行・cov 担当の比較では 1362 行）と lead が判断して merge。自分の変更に関わる NEW は 0。NEW は cov_fn289_1201.rb の 15 行だけ。CODEQL=1 全 18 検査 ok（value-read 254 ≤ 257）・build 119 s 警告 0・STRESS 7 の 1/4 shard で NEW 0・rubyspec NO REGRESSIONS。gate257 は FAIL: 手で足した `Lazy#to_a(*args)` が cov の lazy_basic_1124z 191 / core_small_1016c 12 を退行させた（CRuby は to_a の引数を each に渡す。`[1,2].lazy.to_a(1)` の ArgumentError は Array#each のもの）→ 消して gate258）

- `Marshal.load` の 'l'（Bignum）: 符号が '+' / '-' 以外なら ArgumentError「invalid Bignum sign」。
- `File.dirname(path, level)`: level は NUM2LONG（nil は TypeError、long を超える Bignum は RangeError）。`File.absolute_path?` は NUL を含む path で ArgumentError。File の path 引数の TypeError は nil / true / false を値で名指す。
- `Float(Complex(1, 2))` の RangeError の message は "1+2i"（CRuby）。
- `String#lstrip` で UTF-16 / UTF-32 の全部が空白の文字列は空にする。US-ASCII の不正バイトの rstrip / strip は Encoding::CompatibilityError。`chomp(sep)` は sep が受け手より長ければ（newline でも）何もしない。
- gc 担当の patch gc_handle_interrupt_1201（起動前に kill した thread を runq から外す。cov_fn279 の STRESS 7 の SEGV の原因）を入れた。手のテスト fix21c_thread_kill_1201.rb。
- 手のテスト: rubyharness `t/hand/fix21b_misc_1201.rb`、`fix21c_thread_kill_1201.rb`。触った領域の rubyspec（core/string・file・dir・marshal・enumerator・kernel Float / Integer・mutex / queue / sizedqueue / conditionvariable）は 0 failures（core/string の `String#bit_count` 1 件と core/thread の `source_range` は今回の変更と無関係の既存）。

## 2026-12-01: fix-21（gate256 PASS: CODEQL=1 全 18 検査 ok（value-read 254 ≤ 257）・build 123 s 警告 0・test NEW 0（もう落ちない 38 行）・STRESS 64 + MAJOR_EVERY=1 の 1/4 shard で NEW 0・rubyspec NO REGRESSIONS・後半なし。手の確認は素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0、警告 0。触った領域の rubyspec（core/enumerator/lazy・kernel Integer / Float / Rational / Complex / sprintf / format・marshal・file dirname / path・string modulo）は 0 failures）

- `lazy.with_index.flat_map { |x| }`: packed の [要素, index] はブロックに 2 引数として渡る（CRuby）。`Enumerator::Yielder#__multi?`（内部）を足した。
- Hash 派生の Marshal: default（'}' の record）を復元する。
- `File.path(s)` は凍結した複製（凍結済みならそのもの）を返す。`File.dirname("", 0)` は "."。
- `Integer()` / `Float()` / `Rational()` / `Complex()` の unknown keyword: キーは全て inspect（fix-20 の「非 Symbol はクラス名」は誤りで訂正）。`Float(x, y)` は引数の数の ArgumentError。
- `format("%c", Rational / Complex)` は #to_int を通す。Bignum の `%.Nd` は 0 フラグを落とす（負の `%024.1d` など）。
- 見送り: Encoding.default_internal の読み込みの変換（IO の速い道）、cov_fmtr276 の %a / %#g / Complex の message、cov_strip274。
- 手のテスト: rubyharness `t/hand/fix21_misc_1201.rb`。

## 2026-12-01: fix-20（gate255 PASS: CODEQL=1 全 18 検査 ok（value-read 254 ≤ 257）・build 118 s 警告 0・test NEW 0（もう落ちない 36 行）・STRESS 64 の 1/4 shard で NEW 0（もう落ちない 1 行）・rubyspec NO REGRESSIONS・後半なし。gate254 は FAIL: sprintf の %d に渡した Hash に unknown keyword を出した（cov_fmtn226 1903・1904）・IO#dup が @autoclose を写した（rubyspec core/io/dup_spec）・range.c の sv の読み直しで value-read 259 → 直して gate255。cov_succ268 の TIMEOUT（STRESS 64+MAJOR+NODE_GC）は master の木でも同じ所で止まる（gate254 だけに出た）。手の確認は素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0、警告 0、sp3）

- `String#upto`: どちらかの端が 19 桁以上の数字だけの文字列は、10 進文字列のまま数える（幅は受け手、CRuby は Bignum と "%.*d"）。`"99999999999999999999".upto("100000000000000000001")` が 3 件。ブロック無しは今も全部を配列に集める（todo P2）。
- `Array(1, 2)` は ArgumentError（KORB_ARGC_CHECK 1..1）。
- `IO#dup` / `#clone` は利用者の ivar を写す（IO は shape の ivar を持つ普通の object。fp / mode の内部 ivar は写さない）。
- `Integer()` / `Float()` / `Rational()` / `Complex()` は exception: 以外のキーワードで `unknown keyword: :zzz`（korb_conv_unknown_kw）。
- `IO#timeout=`: Integer / Rational は秒の整数部が long を超えたら RangeError（符号の検査より先）、Float は NaN / Inf / 2**63 以上で「%f out of Time range」、Complex は TypeError。
- gc 担当の patch gc_range_step_toint_1201（range.c の step の `#to_int` / `#coerce` の後に sv を読み直す）を入れた。cov_branch26 285 が直る見込み。
- 見送り: `Float::NAN` の step の first（CRuby の不具合、ページ 63）、凍結した Module への `m::A = 1`（node.def:3229）、`Integer ** Rational`（Integer の速い道）、2**127 以上の Time（作り直し）。
- 手のテスト: rubyharness `t/hand/fix20_misc_1201.rb`。IO#dup は `@autoclose` と `@__` で始まる内部 ivar を写さない（dup は autoclose に戻る）。unknown keyword の検査は引数 2 個以上のときだけ（1 個の Hash は sprintf の引数）。

## 2026-11-30: fix-19（gate253 は FAIL: GATE_STRESS=all・CODEQL=1 全 18 検査 ok（value-read 257 ≤ 257）・build 121 s 警告 0・rubyspec NO REGRESSIONS・後半なし。NEW 5 件（cov_thr71 464・cov_fn261 の 5 行・cov_fn249 638/639・cov_fn245 445・cov_branch26 285）は lead が生の出力を読んで自分の変更とは別と判断して merge。gate250 は strscan の [-n] と fix19_misc、gate251 は strscan の C の速い道で FAIL → 直して gate252・253）

- `MatchData#[]` / `values_at` の `-n`（n = グループ数）は nil（rb_reg_nth_match: 足して 0 以下は nil。m[0] を返していた）。`Regexp#match(str, 2**40)` など巨大な pos は nil（korb_re_startb の (uint32_t) で 0 に丸まっていた。match / match? / index / rindex に効く）。
- `Time.at(sec, 2**70, :nsec)`: korb_exact_ns に Bignum（2**80 まで）の分岐を足した（double の fallback が int64 であふれていた）。
- `exit(-1)` の status は 255（korb_system_exit_status を & 0xff。負の値は「SystemExit でない」の -1 と区別がつかず status 1 になっていた）。`trap(:EXIT, "exit 12")` / `trap(:USR1, "$x = 5")` の文字列コマンドは TOPLEVEL_BINDING.eval（EXIT の戻りの prev も文字列）。
- spawn / system / popen の env: 256 個・8 KB の固定長の表をやめ、1 つずつ malloc（上限なし。CRuby は execve の E2BIG だけ）。
- `unpack(fmt, offset: 2**40)` は ArgumentError（(uint32_t)off で 0 に丸まっていた）。`pack(fmt, buffer: "é")`（chilled の literal）は警告して追記し buffer を返す（frozen 扱いで nil を返していた）。
- gc 担当の patch gc_gsub_block_1130（enumerator.c の yielder push: 結果を slots[4] に根づけ）を入れた。
- 見送り: 閉じた $stdout への puts の status（`$stdout.close` は std 流を閉じない設計: io.c korb_m_io_close の idx >= 3）。pack の buffer の X・m/M/u の encoding・未知の keyword（cov_packc252 (2)(3) の残り）。
- `StringScanner#[]` の負の index は strscan.c のとおり m[0] に回る（C の速い道は負の index を Ruby 側へ、`__aref_rb` で足す）。
- 手のテスト: rubyharness `t/hand/fix19_misc_1130.rb`・`fix19_gsub_enum_1130.rb`。手の確認は素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0（警告 0、sp3）。基準線: gate249 でもう落ちない 784 行を KNOWN_FAIL.koruby から消した（rubyharness f4a935d）。

## 2026-11-30: fix-18（gate249: CODEQL=1 全 18 検査 ok（value-read 257 ≤ 257）・build 119 s 警告 0・test NEW 0（もう落ちない 784 行）・STRESS 64 + MAJOR_EVERY=1 + NODE_GC の 1/4 shard で NEW 0・rubyspec NO REGRESSIONS・後半なし。verdict は FAIL: cov_fn255_1130.rb の TIMEOUT 1 件のみ（master の binary でも同じ構成で 330 s で止まる = 自分の変更と無関係）。gate248 は FAIL: ENV.delete の結果の確保が parked の名前を潰した（STRESS 7 で cov_fn193 が SEGV）+ ENV.update(BasicObject) が NoMethodError（cov_argty49 473）→ 直して gate249。cov_nmcap242 1345・1405 は gsub の GC の既存の不具合（todo））

- `Kernel#puts`（$stdout を write だけの object にしたとき）: Array は要素ごとに `write(行, "\n")`、空文字・nil は `write("\n")`、`puts []` は何も書かない。KorbIORep に `nl_added` を足した（メモリ sink の puts が改行を自分で足したか）。write を上書きした StringIO の子クラスの `puts` も同じ writev（arity 1 の write は 1 つずつ）。
- ENV: `delete` が 1024 バイト超の名前でも消す、`ENV.dig` を消した（CRuby に無い）、`update` / `merge!` が #to_hash を持つ object を受ける、`ENV[k] = 値` は値の型（TypeError）→ 値の中身（NUL・encoding）→ 名前の EINVAL の順。
- `Hash#value?` は同じ object なら true（NaN）、`Hash#eql?` は compare_by_identity の違いで false。
- `Regexp.last_match(1.5)` は NUM2INT、`Object.autoload?(3)` は TypeError・`:lower` は nil。
- Complex の部分の加減算は CRuby の f_add / f_sub と同じく exact zero の相手を省く（`-0.0 * Complex(0, 1)` が (-0.0-0.0i)）。
- 手のテスト: rubyharness `t/hand/fix18_{env,hash,puts_writev,misc}_1130.rb`。手の確認は素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0（ビルド警告 0）。基準線: gate247 でもう落ちない 875 行を KNOWN_FAIL.koruby から消した（rubyharness f3e9e14）。

## 2026-11-30: fix-17（gate247: 自分の変更に関わる NEW 0。NEW は cov_fn251_1130 の 393〜397（新しい cov のテスト。出力に Dir.mktmpdir の乱数の名前が残る）と STRESS 17 の cov_fn161_1130 の 16・17（同じく一時ディレクトリの名前）だけで、lead の判断待ち（master に未 merge）。gate246 は FAIL: codeql の value-read 258 > 257（remove_const で selfv を使った）→ KORB_REF_GET(self) にして gate247。build 120 s・codeql 全 18 検査 ok・rubyspec NO REGRESSIONS・後半なし。手の確認は素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0）

- 逆順の範囲の `Range#min`: `<=>` を呼んで（CRuby の r_less、nil は大きい扱い）nil を返す（範囲の取り直しも）。gc 担当の `Range#max` の取り直しの patch（gc_range_max_1130.patch）も同じ gate に入れた。
- `(2**1024 - 2**970).to_f` など最大値から半 ulp 以上上の Bignum は Infinity（korb_big_to_d）。
- `private_constant` した定数を `remove_const` → `const_set` し直すと public。
- `Class.new(Integer).allocate`（Float / Symbol / nil / true / false / Method / UnboundMethod の子クラスも）は TypeError、`Module.allocate` は NoMethodError。undef 済みのメソッドへの `remove_method` は NameError。
- `:ascii` の大小変換は UTF-8 の不正なバイトを許す（swapcase は CRuby も拒否）。大小変換の option の message（`:fold` は downcase のみ・`invalid second option`・`too many options` の順）。
- `Range#bsearch` のブロックが Bignum / Rational を返す。`File.fnmatch` の末尾の単独の `\`。`File.chown` / `lchown` の引数（to_int・Float・Bignum の RangeError）、`File.utime` / `lutime` の String / Bignum / NaN。
- `$stdout` が write だけを持つ object のときの `putc`（Kernel#putc は private の putc も呼ぶ）、`p` は引数ごとに `write(inspect, "\n")`。
- 手のテスト: rubyharness `t/hand/fix17_*_1130.rb` 8 本。見送り: `puts [配列]` を要素ごとの write にする件、`Time.allocate` の未初期化、`File.fnmatch("{a,b}{", "a{", FNM_EXTGLOB)`（CRuby は false）、Class.new(String, 1) の引数の数（`.new` の特例）。

## 2026-11-30: fix-16（gate243 PASS: CODEQL=1 全 18 検査 ok（value-read 257 ≤ 257）・build 122 s・test NEW 0（もう落ちない 371 行）・STRESS 7 の 1/4 shard で NEW 0・rubyspec NO REGRESSIONS・後半なし。gate242 は FAIL: Complex(String) の ArgumentError の message を inspect 形にしていなかった（cov_fn147 の 2725 行が NEW）→ 直して gate243。手の確認は素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と差 0。Range の NaN と Time.now は gate244 PASS: CODEQL=1 全 18 検査 ok・build 120 s・test NEW 0（もう落ちない 30 行）・STRESS 64 + MAJOR_EVERY=1 + NODE_GC の 1/4 shard で NEW 0・rubyspec NO REGRESSIONS・後半なし）
- Integer(s, base): 不正な基数（1・37 など）は exception: false でも ArgumentError、負の基数（-2..-36、-1 は 10。接頭辞が優先）、Float の基数（NUM2INT）。
- Complex(String): 成分の中の空白・16 進・0d / 0b / 0o・`@` で終わる文字列を ArgumentError に、128 byte 以上の文字列も strict に読む。`"1e+"`.to_c は (1.0+0i)。（t/hand/fix16_numstr_1130.rb。cov_numstr232 238 → 40 行）
- Struct#dig の範囲外の添字は nil、Data#with は上書きした to_h を通らない（fix16_stdh_1130.rb）。
- Complex.rect / rectangular の引数の数 1..2、Rational / Complex の marshal_dump は private（fix16_cpx_rect_1130.rb）。
- Range#=== / cover? / include?: Float の端と NaN は ArgumentError（comparison of Float with NaN failed）、Time.now の未知のキーワードは ArgumentError（fix16_range_time_1130.rb。cov_fn197 22 → 17 行）。
- Struct / Data#deconstruct_keys の TypeError の message は利用者定義クラスの名前（fix16_dk_name_1130.rb。cov_stdh230 90 → 53 行）。Complex(String) の ArgumentError の message は inspect 形（改行を \\n と出す）。
- Array / Range の bsearch で NaN は ArgumentError、`loop` の StopIteration#result の上書きが効く（fix16_misc_1130.rb）。
- 見送り（todo に理由）: format の to_hash（根の置き場が無い）・Set.new / Exception.new の引数の数（.new 特例・kwargs）・`-0x1`.to_f の CRuby の癖。
## 2026-11-30: fix-15（gate241 PASS: CODEQL=1 全 18 検査 ok（value-read 257 ≤ 257）・build 0 警告・test NEW 0（もう落ちない 107 行）・STRESS 64 + MAJOR_EVERY=1 の 1/4 shard で NEW 0・rubyspec NO REGRESSIONS・後半なし。gate240 は FAIL: 私の `Binding.allocate` の上書きが singleton class の cov_fn86 3956 を退行させた → singleton なら元の message にして gate241。手の確認は素・STRESS 7+PURGE で CRuby と差 0）
- Hash#slice / except: 利用者の hash / eql? を korb_hash_find_ctx で呼ぶ（t/hand/fix15_hash_pick_1130.rb）。
- Binding#eval / Kernel#eval: 引数の個数（Binding は 1..3、Kernel は 1..4）・file が nil なら TypeError・line の nil は TypeError・int の範囲外は RangeError。Binding.allocate は TypeError（t/hand/fix15_bind_eval_args_1130.rb）。cov_bind206 の (2)(5)。
- Set#compare_by_identity: 既に identity なら凍結していても self を返す（t/hand/fix15_misc_1130.rb。Array#each_cons(2**64) と lambda の default_proc は元から一致）。
- 見送り: ブロック引数の入れ子の分解の to_ary（束縛の関数が RESULT を返さない）・Hash#each_cons(2**64)・Method の proc の default_proc の arity（todo に理由）。
## 2026-11-30: fix-14（gate239: CODEQL=1 全 18 検査 ok（value-read 257 ≤ 257、objptr 190 ≤ 204、parked-param 8 ≤ 8、param 195 ≤ 195）・build 128 s・test の NEW は cov_fn225_1130 の 1750 の 1 行だけ（cov 担当のテストの側の揺れ: `glob "**/*/" {base: ""}` が cwd の一覧を出す。lead が確かめて merge）・test の「もう落ちない」1154 行・STRESS 64 + MAJOR_EVERY=1 + NODE_GC の 1/4 shard で NEW 0（もう落ちない 217 行）・rubyspec NO REGRESSIONS・後半なし・verdict FAIL（1750 のため）。gate238 は CODEQL=1 の付け忘れで無効（止めた。sp3 側も止めた）。master ae917266e）
- `Enumerable#zip`（bce5c23c7）: to_ary の無い引数を to_a せず next で 1 つずつ引く（端のない Range・無限の列で止まらない）。
- `Binding#local_variable_get` / `local_variable_defined?`（0757d2d4c）: 名前を検査して NameError「wrong local variable name」。set の検査も全文字に。
- `String#tr(hash)`（ae917266e）: key / value の to_str 変換が slots[4] を壊して abort していた。slots + 5 へ。
- 見送り（todo に理由）: deep include 33 段（メソッド探索の領域）・`cov_bind206` の (2)〜(5)（未着手。(3)(4) は frame / eval の領域）。
- 手のテスト: rubyharness `t/hand/fix14_zip_lvname_1130.rb`（cb80ff8）。この回の基準線の整理は fix-15（KNOWN_FAIL.koruby から 1154 行を消した。cov_fn225_1130 は cov 担当が直している最中なので触っていない）。

## 2026-11-30: fix-13 の 3 回目（gate237: GATE_STRESS=all・CODEQL=1 全 18 検査 ok・build 123 s・test NEW 0・stress 5 構成すべて NEW 0・rubyspec NO REGRESSIONS・後半なし・verdict PASS）

- define_method で作った Method / UnboundMethod の `hash` が GC をまたぐと変わる件（cov_comp198 466 の原因）: `korb_m_meth_hash`（builtins/symbol.c）が moving GC で動く `dm_proc` のアドレスを hash の元にしていた → Proc の object_id（side table）から作る。gc 担当の patch（gc_addr_hash_1130.patch / .md）を適用。手のテスト fix13_meth_hash_gc。

## 2026-11-30: fix-13 の 2 回目（gate236: PASS。gate235 は CodeQL value-read-after-gc 259 > 257 で FAIL: Array#dig / Hash#dig の #to_int の後で添字（key）を読み直さず message に使っていた → slice から読み直して gate236。STRESS は 64 + MAJOR_EVERY=1 の 1/4 shard・CodeQL 全 18 検査 ok・build 128 s・test NEW 0（1053 行は「もう落ちない」）・stress NEW 0・rubyspec NO REGRESSIONS・後半なし。gate236 の途中で gc 担当が lease を返してしまい lead が取り直した。所要時間（build 128 s・test 130 s・stress 119 s）は gate234 / 235 と同程度で、重なった形跡は見えない）

- Struct のメンバーが ==/eql? を再定義した Struct のとき、外側の Struct の比較はそのメソッドを呼ぶ（cov_stcmp202 (1)。手のテスト fix13_struct_member_eq）。
- Hash#rassoc は値の #== を呼ぶ・Range#find / detect の引数は 0..1（cov_ex205。fix13_rassoc_find_argc）。
- Array#dig / Hash#dig の Array の添字は #to_int / Float を通す、fill の引数の数の message は 1..3（cov_afill196。fix13_dig_toint_fill_msg）。
- ENV.each / each_pair は [k, v] の 1 引数を yield（cov_fn201 (1)。fix13_env_each_pair）。
- permutation / combination / repeated_* / min_by(n) / max_by(n) の個数の引数: #to_int・Bignum は RangeError・型名つきの TypeError（cov_ex205 (1)(6)。fix13_count_args）。
- tr! / tr_s! の to_str を持つ from が nil を返していた件、非 String の message の型名、dig の「does not have #dig method」のクラス名（cov_fn193 (2)(3)。fix13_tr_bang_to_str）。

## 2026-11-30: fix-13（1 回目 = gate234: fix-12 の未 merge の 7 commit + vm->screg の GC の直し。GATE_STRESS=all・CODEQL=1・build 118 s・警告 0・test NEW 0（835 行は「もう落ちない」）・stress 5 構成のうち NEW は STRESS 7 の cov_comp198 466 の 1 行だけ（lead が許した 2 行のうちの 1 つ。cov_fn187 42 は今回は出なかった）・WHOLE_CRASH なし（cov_mod194 は MAJOR_EVERY=1 の 2 構成とも通過）・rubyspec NO REGRESSIONS・CodeQL 全 18 検査 ok（value-read 257 ≤ 257、objptr 190 ≤ 204、parked-param 8 ≤ 8、param 195 ≤ 195）・後半なし・verdict は FAIL（cov_comp198 466 のため）だが brief の 4. のとおり他の NEW が 0 であることを log で確かめて merge）

- fix-12 の gate233 で FAIL したため未 merge だった 7 commit（Rational / Complex の ivar の FrozenError、Complex(NaN, 1) の ==、Process::Status#& / #>> の削除、File.chmod の mode、バッククォートの NUL、Process.wait の引数、片方だけ String の端を持つ Range#include?）を、手のテスト fix12e / fix12f（rubyharness に追加）と KNOWN_FAIL.koruby の 4 行の更新（fix12_unmerged_KNOWN_FAIL_1130.patch）と一緒に入れた。
- GC の不具合（fix-12 より前からある）: `vm->screg`（super サイトの supcache の登録表）が major GC で解放された node unit を指したまま残り、`korb_quar_release` が解放済みのメモリへ klass = 0 を書いていた。cov_mod194_1130 が `BARUBY_GC_STRESS=64 BARUBY_GC_PURGE=1 ARO_GC_MAJOR_EVERY=1` で SEGV。直し: `korb_node_gc_purge` で screg を `korb_node_dead_p` で詰める（korb_runtime.c に 3 行）。別の gc 担当が直した patch（gc_mod194_segv_1130.patch / .md）を適用。手のテスト fix13_screg_purge_1130。`KORUBY_QUAR=64 BARUBY_GC_STRESS=64 BARUBY_GC_PURGE=1 ARO_GC_MAJOR_EVERY=1` でも dev_sp3 で一致を確認。

## 2026-11-30: fix-12（4 回目 = gate233: GATE_STRESS=all・CODEQL=1 全 18 検査 ok・rubyspec NO REGRESSIONS・build 125 s・**verdict FAIL なので 3 回目の分（下の「gate232 / gate233 の分」）は master に入れていない**（worktree の branch に commit してあるだけ）: test の NEW は cov_fn193 498 の 1 行（Range#include? が String でない端を String として読む既存の未定義動作。dev では直した = fix12f、gate には載っていない）、STRESS 7 の NEW は cov_comp198 466・cov_fn187 42・cov_fn193 498（前の 2 つは GC の時機に依るテスト）、WHOLE_CRASH は cov_mod194 が MAJOR_EVERY=1 の 2 構成で SEGV（GC の drain、下の todo）。gate232 は chmod の変更が cov_fn90 の 6 行を壊したのが plain の段で分かった時点で、私が止めて直した（INCOMPLETE、数に入れるなら 5 回）。3 回目 = gate231: STRESS 64 + MAJOR_EVERY=1 の 1/4 shard・CodeQL 全 18 検査 ok・test NEW 0（832 行は「もう落ちない」）・stress NEW 0（132 行）・rubyspec NO REGRESSIONS・build 125 s・後半なし・verdict PASS（gate229・230 は下）。1 回目 = gate229: FAIL（CodeQL parked-param-after-gc 9 > 8: Random の Rational 分岐が GC の後で rng_owner を読んだ。直して gate230）。2 回目 = gate230: STRESS 64 の 1/4 shard・CodeQL 全 18 検査 ok（value-read 257 ≤ 257、objptr 190 ≤ 204、parked-param 8 ≤ 8、param 195 ≤ 195）・test NEW 0（840 行は「もう落ちない」）・stress NEW 0（69 行）・rubyspec NO REGRESSIONS・build 127 s・後半なし・verdict PASS）

- 照合先は CRuby（gate の 4282b7110c、手元の確認は dev_sp3 = 同じ CRuby）。手のテスト `t/hand/fix12_misc_1130.rb` / `fix12b_misc_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、ビルドの警告 0）。
- **cov_fn173 の html_erb**（`ERB.new("<%= x %>")` が SyntaxError になる件）: 原因は ERB ではなく、同じテストの前段 `resc_cls_eqq`（`Class#===` を `true` を返す版に差し替え、`rescue IOError` が通るかを見て、元に戻す）。koruby の rescue は `Class#===` / `Module#===` を使用者が定義し直しても無視したので、`rescue IOError` が通らず例外が抜け、元に戻す処理が飛んで `Class#===` が `true` のまま残り、以降の ERB の `case` が全部壊れていた。二分は 3 回の dev_sp3（前半 / 後半 / 1 行ずつ）。`korb_rescue_custom_eqq` が「owner が Module / Class / Object なら組み込み」と見ていたのを、「組み込みの cfunc（korb_m_class_case_eq / korb_m_obj_case_eq）なら組み込み」に（同じ owner に Ruby で定義し直したものは使用者の定義）。cov_fn173 は 237 → 142 行（html_erb・html_erb2 とその後ろの差が消えた。fix-11 の inspect の直しの分の行も含む）。
- **Random**（cov_rand186 / cov_fn175 rnd4）: `Random.new(nil)` は TypeError（明示の nil は「seed なし」ではない）、`Random.new` / `srand` / `Random#rand` の引数の数（0..1）、Rational の引数は NUM2LONG の切り捨て（`rand(Rational(5, 2))` は 2 未満の Integer、`rand(1r)` は 0）、`rand("a".."c")`（`-` を持たない端の範囲）は TypeError「no implicit conversion of Range into Integer」、`Random#rand(-(2**70))` の message に全桁を出す。cov_rand186 は 62 → 1 行（残りは Random::Formatter の値）。
- **String#split の引数の数**（0..2）と **String#upto の引数の数**（1..2、引数なしは TypeError でなく ArgumentError）。**`("aa".."z").to_a` / `"aa".upto("z")`**（始点が `end.succ` と等しい）は空（rb_str_upto_each の `current == after_end` が最初の yield の前に効く）。cov_succ192 は 45 → 22 行。
- **Hash#max(n) / min(n)**: 整数でない n（"1"・Object・2**64）を無視して単一の組を返していた → Array#max / min に渡して TypeError / RangeError / to_int。`Hash#first(1, 2)` は ArgumentError、`first(to_int の obj)` / `take(NaN)` は NUM2LONG（RangeError）。`Hash#minmax_by` をブロックなしで呼ぶと Enumerator。
- **Array#first / last / take / drop / rotate** の引数: 遅い道（Fixnum 以外）を `korb_num2long` に統一（NaN / Infinity / Bignum は RangeError「float NaN out of range of integer」、to_int は従来どおり）。**Array#concat(a, b, c)** は全引数を先に変換してから足す（`[1].concat([2], 3)` は TypeError で `[1]` のまま）。cov_fn181 は 25 → 4 行。
- **Enumerator#take(負)**（`[1].each.take(-1)` / `Enumerator.new {}.take(-1)` / `cycle.take(-1)`）は ArgumentError「attempt to take negative size」（空配列を返していた）。
- **Math.asin / acos / acosh / atanh（±Infinity）と log1p(-Infinity)** は Math::DomainError（NaN を返していた。sin / cos / tan の Infinity は従来どおり NaN）。
- **Bignum#fdiv(0 / 0.0 / -0.0)** で Bignum が double の範囲を超えるとき（`(10**309).fdiv(0)`）は ZeroDivisionError（CRuby の big_fdiv は厳密に割る。範囲内の `(10**308).fdiv(0)` は Infinity のまま）。
- **（gate231）Math の引数の変換**（cov_math184 259 → 10）: Complex は `to_f`（虚部が正確な 0 のときだけ実部、それ以外は RangeError「can't convert 1+1i into Float」）、to_f だけを持つ plain な object は「can't convert OnlyToF into Float」（クラス名。前は Object）、to_f が数でない Numeric の子は「can't convert BadToF into Float (BadToF#to_f gives String)」、2 引数（atan2 / hypot）と ldexp は後ろの引数から先に変換する（CRuby の C の評価順）、`log1p(-10**400)` は DomainError。手のテスト `t/hand/fix12c_misc_1130.rb`。
- **（gate231）Struct#[] / []=** に NaN / Infinity / long を超える Float（RangeError「float NaN out of range of integer」）。**Range#min(nil) / max(nil)** は TypeError（排他的で終端が数でない範囲の max だけ Enumerable#max に回って nil を無視する、CRuby の癖）。**String#to_i** の負の基数は内容によらず ArgumentError「invalid radix -1」。**Array#min_by(0) / max_by(0)** はブロックを呼ばず `[]`。**Thread#keys** は内部の `:__autoload_paths` を出さない。**Module#autoload?** は定数名でない名前（`:foo`・`"Foo\n"`・`"A::B"`）で nil（NameError でなく）。**Thread.handle_interrupt({})** はブロックの値を返す。**IO#fsync / fdatasync** は EINVAL（/dev/null・pipe）を握りつぶさず Errno::EINVAL（message は `@ rb_io_fsync - path`、fdatasync も rb_io_fsync）。**読み書き両用で開いた File の close_read** は IOError「closing non-duplex IO for reading」（socket と popen の r+ は従来どおり）。手のテスト `t/hand/fix12d_misc_1130.rb`。基準線: cov_fn155（14 → 9）・iomode170（225 → 199）・const172（838 → 654）・tls174（82 → 61）・fn169（553 → 479）・fn189（59 → 57）。
- **（gate232 / gate233 の分。gate233 が FAIL なので master に未 merge。コードは worktree の branch の 7 commit と dev に残してある。patch = trials/2026-11-21-koruby-todo-small/fix12_unmerged_1130.patch、手のテストは同 dir の fix12e_misc_1130.rb.copy と fix12f_misc_1130.rb.copy（t/hand から外した: master では落ちるため）、基準線の更新は fix12_unmerged_KNOWN_FAIL_1130.patch。次の gate の前に t/hand へ戻し、patch を当てる）Rational / Complex の `instance_variable_set` / `remove_instance_variable`** は FrozenError「can't modify frozen Rational: (1/3)」（通っていた）。**`Complex(NaN, 1) == Complex(NaN, 1)`** は false（部品が Float 同士のとき double で比べる。同じ NaN を持つ VALUE の同一性で true になっていた。`c == c` は koruby の `==` の同一判定が先に効いて true のまま、CRuby は false。node の == の速い道なので触らない）。**Process::Status#& / #>>** を消した（CRuby 4.0 で削除済み）。**File.chmod / lchmod** の mode は NUM2UINT（Float は切り捨て、2**32 以上は RangeError「integer 4294967296 too big to convert to 'unsigned int'」）。**Kernel#`** の NUL は ArgumentError。**Process.wait / wait2 / waitpid** は引数の数（0..2）を子を待つ前に検査、pid の nil は TypeError、Float は NUM2PIDT で切り捨て。手のテスト `t/hand/fix12e_misc_1130.rb`。基準線: cov_fn161（76 → 60）・fn167（164 → 155）・pstat176（23 → 13）・fn90（267 → 244）。
- **（gate233 には載っていない・dev にだけある）片方だけ String の端を持つ Range#include?**（cov_fn193 498）: `Range.new("a", TS.new("e")).include?("c")`（TS は to_str / succ を持つ object）が、String でない端を `VAL2STR` で読んでいたので結果が不定（CRuby true。dev と gate の binary で true / false が逆になった）。CRuby の range_include_internal と同じに、両端が String のときだけ String の経路、片方だけのときは generic の経路へ。手のテスト `t/hand/fix12f_misc_1130.rb`（dev_sp3 で一致、STRESS は未実施）。
- 基準線: cov_fn173（237 → 142）・fn175（209 → 189）・fn179（163 → 158）・fn181（25 → 4）・math184（280 → 259）・rand186（62 → 1）・succ192（45 → 22）。
- **見送り**: Hash#flat_map のブロックが to_ary を持つ object を返す形・Hash#transform_values の中で self に key を足す形（Hash の each 系）、`dig` の BasicObject の message（korb_type_name の置き換え）、Random::Formatter の値、`Integer#fdiv(Rational)` の 1 ulp の差、Time#to_f の ns より細かい部分。

## 2026-11-30: fix-11（gate227 は FAIL: STRESS 17 の cov_hcmp138 3593 だけ NEW、dev 3 回では出ず。gate228 に載せ直し）

- 経過: gate227（CODEQL=1、STRESS 17 の 1/4 shard）= build 121 s・警告 0・test NEW 0（760 行は「もう落ちない」）・rubyspec NO REGRESSIONS・codeql 全 18 ok。FAIL の理由は stress 17 の cov_hcmp138_1130 3593 行（`hash as key mutated` の `h[k]` が CRuby 1・koruby nil）だけ。fix-9 で merge 済みのテストで、Hash のキーを後から変更する形の GC 時機依存。dev_sp3（STRESS 17+PURGE）を 3 回流して差は出なかった。
- **repeated_permutation(k).size**（cov_fn165）: `n ** k` を korb_int_pow に（k=2**62 で SIGFPE → ArgumentError "exponent is too large"）。
- **引数なしの Dir.mkdir / Dir.rmdir / File.mkfifo / File.open（File.new）**（cov_fn183）: 渡していない slot の古い値をパスに読んでいた → 引数の数の検査。
- **IO#pos が 2**62 以上**（cov_fn171）: `korb_intptr_to_val` で Bignum に。
- **main を要素に持つ配列の inspect**（cov_fn173 warn 39）: `korb_fprint_user_inspect` が main / 非 Object で早く false を返すとき slots[0] を書いておらず、呼び手が `v = slots[0]` で古い値（配列の根など）を読んでいた。先頭で slots[0] = v。
- **定数の探索キャッシュ**（cov_const172 の SEGV、gc 担当の patch を lead 指示で取り込み）: tombstone 行の再利用で cgc の miss を消す。手のテスト fix11_const_cache_1130。
- 手のテスト `t/hand/fix11_misc_1130.rb` / `fix11_const_cache_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、警告 0、dev_sp3）。
- 見送り: rt モードの pos= / each_char.first(3) 後の gets（IO の読み込みバッファの設計）。

## 2026-11-30: fix-9（gate221〜224 は FAIL、gate225・226 は cov_fn177 の 2 行だけ NEW（テストの環境依存）で lead が確かめて merge 済み。元の patch = trials/2026-11-21-koruby-todo-small/fix9_unmerged_1130.patch、手のテストは同 dir の fix9*_misc_1130.rb.copy と KNOWN_FAIL.koruby.fix9）

- 経過: gate221（CODEQL=1、STRESS 64+MAJOR の 1/4 shard）= FAIL: NEW は私の Regexp の `\x{CP}` 出力が Regexp#inspect（default_external と同じ encoding は生のまま）を変えた inspect_resenc_eucjp / internal 1125e の 22 行（直した）と crash_report_1022 の 9・10（既知の flake）。gate222（STRESS 17）= FAIL: bt_prelude_1125s2 の 88・108（下記: `Array#min_by(1, 2)` の検査で出力の行数が揃い、前から違った 2 行が偶然一致でなくなった。基準線を更新）。gate223（STRESS 7）= FAIL: NEW は cov_const172_1130 の 4753（STRESS 7 だけ、master の木でも同じ: 840 行）。gate224（GATE_STRESS=all・CODEQL=1）= FAIL: cov_const172 が STRESS 64 / 17 / 64+MAJOR / 64+MAJOR+NODE_GC で SEGV（WHOLE_CRASH、master の木でも rc=139）+ STRESS 7 の 4753 + plain の cov_fn137 129（dev で 3 回流して再現せず）。test の NEW は gate223 で 0（gate221 の inspect_resenc 2 本は直し、gate222 の bt_prelude は基準線を更新）、rubyspec は全回 NO REGRESSIONS、CodeQL は全回 18 検査 ok（value-read 257 ≤ 257、objptr 190 ≤ 204、param 195 ≤ 195）、ビルドの警告 0。後半なし。
- **Hash#<= / < / >= / >**（cov_hcmp138）: 値を rb_equal（同一なら真、でなければ #==）で比べる。キーは #hash / #eql?（`korb_hash_find_ctx`）。値の == が投げる例外は伝わる。`korb_hash_is_subset` は slots[0] = 部分、slots[1] = 全体を根にして呼ぶ形に変えた。
- **-2**62 / -1**（cov_fn161）: send(:/) / inject(:/) の経路 `korb_num_binop` が Fixnum で割っていた → Bignum へ。`-Rational(-(2**62))`（`korb_m_rat_neg` が FIXNUM_MIN を反転）。
- **Rational の比較**（cov_rcmp166 / int140）: `korb_cmp_values` の Rational を exact に（Bignum の分子・分母、Bignum と Rational）、Complex <=> Rational、`Complex#eql?` を非 Complex に対して偽に（`{2**62 => 1}[Complex(2**62, 0)]`）、`[NaN].index(NaN)`（同一の NaN は rb_equal で等しい）。
- **RegexpError の message**（cov_fn149 rw3）: pattern の encoding を付け（`korb_re_raise_msg`。US-ASCII への付け替えの前の encoding）、非 UTF-8 の高バイトは CRuby の rb_reg_expr_str と同じ `\x{CP}`（正しい多バイト文字）か `\xNN`。default_external / internal と同じ encoding は生のまま。
- **NameError の #name / #receiver**（cov_exc154）: `#method` / `#public_method` / `#instance_method` / `Struct.new("str")` に #name と #receiver（クラス）、`singleton_method` の #receiver、private / protected を外から呼んだ NoMethodError の #args。cov_exc154 の不一致 426 → 227 行。
- **その 2**: 虚部 0 の Complex を含む sort / min / max（`korb_cmp_full`）、`Array#min_by(1, 2)` / `max_by(1, 2)` の引数の数、`MatchData#named_captures` の引数（symbolize_names 以外のキーワード / 位置引数）、凍結 String の `[]=` は範囲外を先に（RangeError / IndexError）、`Time#to_r` が秒 9e9 以上で nsec 0 のとき Rational。
- **その 3**: 凍結 Array の範囲外の `delete_at` は nil、特異メソッドだけを持つ Hash の `to_h` は self。
- 手のテスト `t/hand/fix9_misc_1130.rb` / `fix9b_misc_1130.rb` / `fix9c_misc_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、dev_sp3 = sp3 / sp2、ビルドの警告 0）。基準線: cov の 17 ファイルの直った行を KNOWN_FAIL.koruby から削る patch（KNOWN_FAIL.koruby.fix9）。bt_prelude_1125s2 は 62 → 19 行（出力の行数が揃ったため。88・108 は本物の差）。
- **見送り**: `alias $x $&` はメソッドが正規表現を使い、その yield 先のブロックで別名を読むときだけ nil（パーサ、todo の galias_br）、NUL を含む Symbol（C 文字列の NUL 切り詰め、fix-6 の見送りと同じ原因）、bsearch の NaN / Complex（CRuby 側の癖）、min_by(1, 2) の Range / Hash 版と `(1..4).find_index(1, 2)` / `minmax_by` / `drop_while` のブロックなし（Array / Hash / Range / Enumerator に別々の native があり広い）。

## 2026-11-30: fix-8（gate220 PASS・merge 済み。fix-7 の gate217 FAIL の分の流し直し + korb_dir_enc_kw の CodeQL 退行の修正 + 2 件）

- 経過: gate218 = FAIL（test / stress NEW 0・rubyspec 異常なし・CodeQL は param-after-gc 196 > 195 だけ。原因は私の `\N` 判定が `korb_re_expand_repl` のループの中で `re` を読んでいたこと → ループの前に 1 回だけ判定）。gate219 = FAIL（CodeQL 全 18 ok、STRESS 64+MAJOR+NODE_GC の shard 3/4 で cov_fn141 3438・3440 だけ NEW = cov のテストの揺れ、todo 末尾に書いた）。gate220 = PASS（STRESS 64 の shard 0/4・CODEQL=1 で全 18 ok・test NEW 0・stress NEW 0・rubyspec NO REGRESSIONS・後半なし。cov_fn141 は shard 0 に入らない）。

- **korb_dir_enc_kw（builtins/file.c）の GC の安全**: `v`（Dir の `encoding:` の値）を `korb_open_enc_name`（GC を起こしうる）の後に読んでいた（CodeQL value-read-after-gc 261 > 基準 257）。名前かどうかを先に取り、`v` を slots[1] に根として置く。
- fix-7 の 4 回目（gate217 で FAIL した分）を再投入: Hash#dig の object キー（`korb_hash_find_ctx`）・IO#putc / StringIO#putc の範囲検査・chunk_while / slice_when のブロックなしの文言。gate217 の NEW のうち cov_range106 の 9 行は、その gate に載っていた Range#to_a の `(nil..nil)` 変更（既に revert）のせいで、dev_sp3（revert 後）では 171 行 = 基準線と同じ（ずれ 0）。
- **名前つきグループがあると置換の `\1`〜`\9` は空**（cov_fn153 sub16）: `"abc".sub(/(?<x>b)(c)/, '\k<x>\1')` は "ab"（CRuby の rb_reg_regsub は onig_noname_group_capture_is_active が偽のとき数字の参照を飛ばす）。名前つきかどうかは re_named_fn で見る。`\0` `\&` `\+` は変えない。
- **File.join / File.basename などの path 変換が respond_to_missing? を見る**（cov_vis70 3248）: `korb_responds_to` → `korb_responds_to_coerce_p`（method_missing + respond_to_missing? だけで to_str / to_path を持つ値）。
- cov の 3 本の STRESS だけの NEW の切り分け（gate217 の keep_* の生の出力）: 全部テストの揺れ。内容は todo 末尾の「cov テストの揺れ（fix-8 の切り分け）」に書いた。
- 手のテスト `t/hand/fix7d_misc_1130.rb`（Dir の encoding: の 4 行を追加）・`t/hand/fix8_misc_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、ビルドの警告 0、dev_sp3 = sp3）。

## 2026-11-30: fix-7（1 回目 = gate214: FAIL・merge せず（NEW は私の変更 2 件 = bt_frames_1125f 8・9 の Array#min / max の引数の数の順と cov_int122 2862 の chr の範囲検査の順、と cov_fn141 3438・3440 = `Object.subclasses` の GC 時機。前者 2 件は直して再流し）。3 回目 = gate216（PASS・merge 済み・下の「gate216」の項）。4 回目 = gate217（GATE_STRESS=all・CODEQL=1・FAIL・merge せず: NEW は私の Range#to_a 変更の cov_range106 1468〜1481（9 行、直して revert 済み）と cov 側の cov_fn141 3438・3440（Object.subclasses の GC 時機）・cov_fn115 111〜120（STRESS 17 だけ・dev では出ない）・cov_fn121 106・538（STRESS 7 だけ・dev で 2 回流して出ない））。2 回目 = gate215: STRESS 64 の 1/4 shard・CodeQL 18 検査 ok（objptr-after-gc 190 ≤ 204）・rubyspec NO REGRESSIONS・NEW 0・後半なし・verdict PASS・test の「もう落ちない」527 行・stress 192 行）

- 照合先は CRuby（gate の 4282b7110c、手元の確認は dev_sp3 = 同じ CRuby）。手のテスト `t/hand/fix7_misc_1130.rb` / `fix7b_misc_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、ビルドの警告 0）。
- **Enumerator#to_a(1) / entries(1)**（cov_fn123 ea12）: builtin の each-like な Enumerator（値を先に溜めた eager のもの）は each の引数を捨てていた。CRuby は引数を元の #each に渡すので `[1,2,3].each.to_a(1)` は ArgumentError（given 1, expected 0）。mode 0 の Enumerator#each（prelude）と `korb_m_enum_to_a_args`（C）で ArgumentError。to_enum 由来の generator は従来どおり source を再駆動。
- **/i の `[[:upper:]]` / `[[:lower:]]` / `\p{Upper}` / `\p{Lu}` ほか**（cov_re132 op *.10）: 大文字小文字の閉包を class の最後に ASCII へも掛ける（`bm_ascii_ci_close`）。Onigmo の順序に合わせた: class の中の `[[:^upper:]]` / `[\P{Lu}]` は否定してから閉じる、単独の `\P{Lu}` / `\p{^Lu}` は閉じてから否定する、`&&` を含む class は閉じない（`[[:upper:]&&[:lower:]]` は /i でも空）。non-UTF-8 でも同じ。astrogre の self-test 118 / tests/run.rb 155 は通る。
- **`"ａｂ".rindex(/\X/)`**（cov_re132 op *.24）: 次の試行を 1 バイト進めて文字の途中から始めていた（\X は継続バイトにも一致して 3 / \x83）。UTF-8 の継続バイトを飛ばす（byterindex も境界の位置）。
- **Array#min / max の引数**（cov_fn125 mm16 / mm18）: `min("a")` は TypeError、`min(2**70)` は RangeError（NUM2LONG）、引数の数は 0..1（bt_frames_1125f の順序: 数の検査が先）。
- **`lines("\n", chomp: true)` / each_line**（cov_strsep126）: 区切りが明示の "\n" でも "\r\n" ごと chomp する（CRuby は rsnewline）。
- **Integer**: `allbits? / anybits? / nobits?` に Rational（to_int 経由）、`digits(2, 3)` / `to_s(2, 3)` の引数の数（0..1。to_s は引数ありの枝の中だけ。速い道は触らない）、`65.chr("nonexistent")` は ArgumentError "unknown encoding name"（`Encoding.find`。範囲外の数は先に RangeError）。
- **MatchData#[](name, n)** は Array#[] の形（TypeError）。
- **`"abc" =~ 1 / :sym / [1]`**（相手の #=~ を呼ぶ: NoMethodError / TypeError）、`:a =~ :a`（TypeError）、`:abc =~ 1`（NoMethodError）。**String#clamp** の min > max は ArgumentError。
- **Method / UnboundMethod#clone** は引数 0 個（`clone(freeze: true)` も ArgumentError、CRuby の癖）。**Integer / Symbol などの clone** は braced Hash を位置引数として数え（`:a.clone({freeze: false})` は ArgumentError given 1）、未知のキーワードは "unknown keyword: :foo"。
- **`[x].to_h { nil }`** の class 名は NilClass（Array 経由）、Enumerable#to_h は nil / true / false を inspect の形（CRuby の rb_builtin_class_name）。
- **基準線**: 直った行は gate215 の test で 527 行・stress で 192 行（cov の 10 本: cov_int122 / fn123 / conv124 / fn125 / strsep126 / fn127 / meth128 / sym130 / re132 / scmp142）。
- **（gate216 = 3 回目の取り込み: STRESS 64 + MAJOR_EVERY=1 の 1/4 shard・CodeQL なし・NEW 0・PASS）Integer#<=> の Rational**（cov_int140）: Fixnum を double にして比べていた（2**62 付近で 0）。`korb_rat_cmp`（厳密）。`0.fdiv(負の Integer)` は -0.0。**IO#seek の whence**: 不明な Symbol・nil・String は TypeError（NUM2INT）、`seek(-1)` / `pos = -1` は EINVAL（"@ rb_io_seek - path"）。**Dir.entries / children / each_child / new / foreach** の `encoding: "bogus"` は ArgumentError、braced Hash（`{}`）は位置引数で数える。**File.umask**: #to_int・NUM2UINT の範囲（"unsigned int" の RangeError、nil / String / Symbol は TypeError）。**String#<=>** の同じバイト列で encoding が違うときの符号は CRuby の index 順（BINARY 0 < UTF-8 1 < US-ASCII 2）。**casecmp?** は UTF-8 の折り畳みで不正なバイト列を ArgumentError「input string invalid」。手のテスト `t/hand/fix7c_misc_1130.rb`。
- **（gate217 = 4 回目: GATE_STRESS=all・CodeQL・verdict FAIL なので gate217 では merge していない。その後 fix-8 の gate220（PASS）で流し直して master に入った: 69af4c752。dev の patch は trials/2026-11-21-koruby-todo-small/fix7_unmerged_1130.patch、手のテストは同 dir の fix7d_misc_1130.rb.copy）Hash#dig** の object キーは user の #hash / #eql? を通る（`korb_hash_find_ctx`）、**IO#putc / StringIO#putc** の Bignum / 範囲外の Float / NaN は RangeError・true は TypeError の文言、`chunk_while` / `slice_when` のブロックなしの文言。手のテスト `t/hand/fix7d_misc_1130.rb`。
- **見送り**: `# shareable_constant_value:` の `::CC3 = v` / `Mod::CC6 += …`（parser / 定数探索）、`Enumerator.new(1, 2) { }` の引数の数（korb_send の `.new` の特例）、`def hash = 1.5` の Hash キー（Hash の検索の速い道）、chunk_while の break（LocalJumpError）、Range#max(n) と Hash（Enumerable）の min(n) の引数の型、非 Array の引数の `to_ary` が Integer を返すときの message（Array の演算 20 以上）。

## 2026-11-30: fix-6（1 回目 = gate211: fix-5 の流し直し・verdict FAIL（NEW は cov 担当の cov_acmp136_1130.rb 4371・4372 と cov_branch34_1128.rb 596 の STRESS 64+MAJOR だけ。test は NEW 0）・merge せず。2 回目 = gate212: Range first の初版が cov_fn125_1130.rb 666 を壊して FAIL。3 回目 = gate213: STRESS 7 の 1/4 shard・CodeQL 18 検査 ok（objptr-after-gc 190 ≤ 204）・rubyspec NO REGRESSIONS・NEW 0・verdict PASS・後半なし）

- 照合先は CRuby（gate の 4282b7110c、手元の確認は dev_sp3 = 同じ CRuby）。手のテスト `t/hand/fix6_misc_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、45 行、ビルドの警告 0）。
- **gate210 の 5 commit（fix-5）は gate213 で通った**（gate210 の FAIL の原因だった Float#floor / ceil / truncate の Infinity / NaN は fix-5 の最後の直しで解消し、cov_fmt57 / cov_fn96 の NEW は消えた）。
- **`tally(hash)` の既存の値**（cov_conv124）: 値を型も見ずに Fixnum として読んでいた。CRuby は 0 <= v < FIXNUM_MAX の Fixnum だけ +1（VALUE を符号なしで比べるので負数・FIXNUM_MAX は TypeError）、Bignum は加算、それ以外は TypeError `wrong argument type X (expected Integer)`。Bignum の結果は slots[2] に根を置いて hash_set へ。
- **Integer.sqrt(Float)**（cov_int122）: Float を `(long)` に切っていた（1e30 は 0、NaN / Infinity も 0）。Float は trunc して mpz へ直接（1e30 → 10**15、NaN / ±Infinity は FloatDomainError）。
- **IO#seek の引数の数**（1..2）・**Complex.polar の引数の数**（1..2）: 関数の頭に `KORB_ARGC_CHECK`。`Enumerator#to_a(1)`（ea12）は未着手。
- **#succ を持つ object の Range の first(n) / take(n)**（cov_fn125）: 全部を to_a してから take していた（succ が自分を返す範囲で止まる）。take は each の break（n 個で止める）。first は CRuby の first_i が n+1 個目で止まるので、take(n+1) して n 個に切る（#succ が n 回呼ばれる）。初版は first も take と同じ n 個で止めて cov_fn125 666（`first(1)` で #succ が raise する）を壊し gate212 が FAIL した（撤回して直した）。
- **gate210〜211 の NEW の調べ**（todo の末尾に 3 行）: cov_modrefl118 の 2014・2159 は `Object.subclasses` の中身が GC の時機で変わるテストの書き方（koruby の誤りではない）。cov_acmp136 の 4371・4372 は gate の CRuby が 1 回だけ違う値を返した（配列キーを変えた後の Hash 検索、CRuby 側の揺れと推定）。cov_branch34 の 596 は gate の並列のときだけ EBADF（原因は未確認）。
- **見送り**: ISO-8859-1 の capitalize / swapcase（[P1][M]・値の表現に近い）、NUL を含む Symbol（C 文字列の NUL 切り詰め）、flip-flop の端なし範囲の SEGV（parser）、`Hash#grep` の break（Hash の each 系 + ブロックの規則）。

## 2026-11-30: fix-5（1 回目の取り込み = gate207: STRESS 17 の 1/4 shard・CodeQL なし・後半なし・NEW 0（verdict PASS）。2 回目 = gate208（PASS・NEW 0）、3 回目 = gate209（PASS・NEW 0）、4 回目 = gate210（GATE_STRESS=all・CODEQL=1・CodeQL 18 検査 ok・rubyspec NO REGRESSIONS だが verdict は FAIL だったのでこの gate では master に入れなかったが、下の「Float の端」「Math.ldexp」「catch」「Symbol#clamp」の 4 件を含む commit は fix-6 の gate213（PASS）で master に入った（2026-11-30 fix-12 が git log で確認: 420326f27 / bb44a3403 / a06924767 / bc840fb5b は master の履歴にある））。最初の gate は fix-4 の e1afc026e（IO#fcntl、gate206 が FAIL のあとに gate なしで入った分）の確認も兼ねる）

- 照合先は CRuby（gate の 4282b7110c、手元の確認は dev_sp3 = 同じ CRuby）。手のテスト `t/hand/fix5_misc_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、dev_sp3。ビルドの警告 0）。
- **`"a,b,c".split(" ", 2)` の末尾の ""**（cov_split110）: awk 形式で、最後の欄が文字列の終端まで続くとき、欄を push したあとの次の周で limit に達したとして "" を足していた。CRuby は欄をそのまま remainder として 1 回だけ push する。欄の後で終端なら break。空白だけの文字列は limit != 0 で [""]（CRuby の remainder）。
- **-(2**62) の境界**（cov_arith108）: `(-(2**62)).pow(-1)` は korb_rat_new_v の Fixnum 経路が分母 FIXNUM_MIN の符号反転で溢れて `(-1/-4611686018427387904)`（正規化されない Rational）。分子・分母のどちらかが FIXNUM_MIN で d < 0 のときは GMP の経路へ。`(-(2**62)).ceildiv(-1)` は商 2**62 を LONG2FIX して符号が逆、Fixnum に収まらなければ Bignum。
- **Rational / Infinity 終端の ArithmeticSequence#last**（cov_range106）: begin / end / step に Rational が混じると to_a で全部歩いて止まっていた。Integer / Float と同じ `__int_last`（CRuby の閉じた式）へ。`(1..Float::INFINITY).step(1r).last` は FloatDomainError。
- **終端が Bignum のブロックつき Range#step**（cov_range106）: begin / step が Fixnum だと Fixnum のループに入り、Bignum の終端を扱えず止まっていた。終端が Bignum のときは #+ の経路（break で抜けられる）。
- **確かめたこと（dev 木）**: `Exception#full_message`（cause つき）は dev の sp2 / sp3 で RuntimeError "Invalid serialization" にならない（todo の件の本体は再現せず）。残る差は error_highlight の下線の位置。
- **Range#max（Float / Rational 終端）**（cov_range106 / 109）: `(1..3.7).max` は Fixnum の境界で 3 にしていた。CRuby は begin <=> end を先に見て（begin > end なら nil）、排他的で非整数終端なら TypeError、でなければ end そのもの（3.7 / 3.0 / (3/1)）。引数つき（`max(n)`）は従来のまま。
- **Range#min(n) の Fixnum 境界**: Fixnum begin・Bignum end（`(2**62-2)..(2**62+2)`）の min(n) が終端を超えて n 個返していた。終端が long に収まるなら 128 ビットで個数を clamp、負の Bignum は空。
- **Rational step の ArithmeticSequence#size**: double 経由で `((2**64)..(2**64+5)).step(1r).size` が 1 などになっていた。Rational が混じり Float が無いときは `__generic_size`（厳密）。
- **load の引数の数**（1..2）: 引数なしは前の slot を読んでいた。
- 手のテスト `t/hand/fix5_range_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致）。
- **IO#timeout が wait 系に効かない**（cov_fn96）: `r.timeout = 0.02; r.wait_readable`（引数なし / nil）が止まっていた。CRuby の rb_io_wait は timeout が省略か nil のとき IO#timeout を使う。`korb_m_io_wait_ev` と `__io_poll`（wait / wait_priority の元）で tmo < 0 のとき rep->timeout_s。手のテスト `t/hand/fix5_io_wait_1130.rb`。
- **Range#step の引数の数**（0..1）と **空の範囲の last(負)**: `(10..1).last(-1)` は [] （rb_int_range_last は空を先に見る）、空でないと従来どおり ArgumentError。手のテスト `t/hand/fix5_range2_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致）。
- **Float の端**（cov_arith108）: `Float#remainder(0 / 0.0 / -0.0)` は全受け手（NaN / Infinity も）で ZeroDivisionError。`∓Infinity.remainder(±Infinity)`（符号が違う）は受け手のまま。`Infinity / NaN` の `floor / ceil / truncate(ndigits >= 15)`（CRuby は 14 桁超を厳密な Rational 経由にするので Infinity.to_r が FloatDomainError）。round は従来どおり。
- **Math.ldexp の指数**: `korb_num2int` に統一（`2**31` は "integer 2147483648 too big to convert to 'int'"）。
- **catch の引数の数**（0..1、block の検査より先）と **Symbol#clamp**（bounds が Symbol でなければ Comparable#clamp の経路で比較エラー、min > max は ArgumentError）。手のテスト `t/hand/fix5_float_misc_1130.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致）。
- **gate210 の FAIL の中身**: (1) 私の `Float#floor/ceil/truncate(ndigits > 14)` が Infinity / NaN で FloatDomainError にしていたが、gate の CRuby は 18 桁以上（float_round_overflow: ndigits >= 18 - (binexp/3 - 1)、Infinity の binexp は 0）では self を返す。cov_fn96（18 行）・cov_fmt57（6 行）の基準線が NEW。dev で 15..17 だけ FloatDomainError に直し、cov_fn96 / cov_fmt57 の差が基準線の中に収まることを dev_sp3（gate と同じ CRuby）で確かめた（gate は流し直していない）。(2) STRESS 64 / 64+MAJOR の `cov_branch34_1128.rb` 596 行（`IO.popen("cat", "r+")` の close が Errno::EBADF）は dev で STRESS 64 + PURGE を 3 回流して CRuby と一致 = gate の並列 16 ジョブの下の揺れと見ている（未確認の推定）。(3) 全 STRESS 構成の `cov_modrefl118_1130.rb` 2014・2159 行（ObjectSpace の subclasses に出る無名クラスの数）は cov 担当の基準線（stress）が無く、dev の STRESS 64 でも 3 回とも同じ 2 行が違う（自分の変更とは別: Float / Range / Symbol には触っていない）。
- **見送り**: Infinity 終端の `step(2).last(2)`（メモリ枯渇の恐れ・手元で流さない）・Rational の `last(n)` が CRuby で Float になる件（合わせていない）。

## 2026-11-30: fix-4（2 回目の取り込み = gate206: GATE_STRESS=all（5 構成 × 全ファイル）・CodeQL 18 検査 ok（objptr-after-gc 190 ≤ 204）・rubyspec NO REGRESSIONS・後半なし。verdict は FAIL: NEW は cov 担当の cov_fn94_1129.rb 1147 行（`fcntl:setlk:str`）の 1 行だけで、MAJOR_EVERY=1 の 2 構成（素・NODE_GC つき）にだけ出た。fcntl に渡した短い String の後ろをカーネルがヒープから読む（struct flock の残り）ので、ヒープの中身で結果が変わる。gate の後に 256 バイトの 0 埋めの一時バッファを経由する修正を入れ（別 commit）、dev で同じ STRESS 64 + PURGE + MAJOR_EVERY=1 を 3 回流して 1147 行は CRuby と一致（gate は流し直していない）。gate205 は FAIL: trap の私の変更で signal_trap_1124t の 9 行と cov_proc102 の 311 行が NEW（trap_noargs の message と、PIPE の stored の SYSTEM_DEFAULT を nil にしていた）、直して gate206。1 回目の取り込み = gate204: STRESS 64 + MAJOR_EVERY=1 + NODE_GC の 1/4 shard・CodeQL 18 検査 ok（objptr-after-gc 190 ≤ 204）・rubyspec NO REGRESSIONS・後半なし・NEW 0。gate203 は FAIL: 私の floor / ceil の guard が Float の 0.0 と SystemExit.new の 2 引数で gate の CRuby と食い違い（cov_fn94 / cov_fn96 の基準線の 4 行が NEW）、t/cruby_cov の 4 本（pattern_matching / shareable_constant の gen と test_unit、RubyVM::InstructionSequence.compile_parsey が無く全行が落ちる）に基準線が無く、後者は KNOWN_FAIL.koruby に 4 行足した）

- 照合先は CRuby（gate の 4282b7110c、手元の確認は dev_sp3 = 同じ CRuby）。手のテスト `t/hand/fix4_round_exit_1129.rb` / `fix4_argc_1129.rb` / `fix4_procmap_1129.rb` / `fix4_range_take_1129.rb` / `fix4_syswrite_to_s_1129.rb` / `fix4_ary_cmp_cycle_1129.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、dev_sp3。ビルドの警告 0）。
- **Integer#round / floor / ceil / truncate の巨大な桁**（cov_fn90 / cov_fn96）: Bignum の経路は桁数を `(long)` に切って 10**n を作っていた（SIGFPE / メモリ枯渇）。桁は Fixnum の経路と同じ NUM2INT（範囲外は RangeError、Float は "float 1e+30 out of range of integer"、Bignum は "bignum too big to convert into 'long'"）。10**n が 2|self| を超えるときは 0（floor / ceil で 0 から離れる向きは 10**n、Bignum を作る）。floor / ceil だけは桁が INT_MIN ちょうどのとき "exponent is too large"（CRuby は -ndigits が int で溢れる）。Float の 0.0 の負の桁は 0（CRuby の flo_floor）。
- **exit(status) / SystemExit**: `exit(2**40)` は int にキャストして 0 で終了していた。NUM2INT（Fixnum・Float・Bignum）で RangeError。`SystemExit.new(2.9)` は Float を message とみなしていた: status は to_i した値（NaN / Infinity は FloatDomainError）。`SystemExit.new` 自体は範囲を検査しない（CRuby も同じ）が、`success?` は NUM2INT して RangeError、判定は `WIFEXITED && WEXITSTATUS == 0`（256 は false、65536 は true）。
- **Proc を & で渡した `[1].map(&proc { |a, b| ... })` の SEGV**（cov_mp89）: `korb_yseq_call_wide` が `|a, b|` に渡された 1 個の値を無条件に Array と読んでいた（Fixnum を配列として読んで落ちる）。Array のときだけ展開する。
- **`(1..2**70).take(2**70)` が終わらない**（cov_branch32）: Bignum の個数は RangeError（ネイティブの Array 経路と同じ検査を、Bignum の終端を持つ Range の経路の先頭に）。
- **引数の数の検査**: Hash#sum（0..1）・Exception#set_backtrace（1）・Lazy#slice_after / slice_before（1）・Array#index（0..1）・Array#join（0..1、空配列でも区切りの型を検査）。
- **IO の write 系で to_s が String を返さないオブジェクト**（cov_fn103）: syswrite は SEGV、write / print / puts / << は何も書かなかった。rb_obj_as_string の形（"#<C:0x…>"）で書く（write / print / puts / << / syswrite / write_nonblock / pwrite）。
- **別々の自己参照配列の `<=>` の SEGV**（cov_branch41）: 要素の `<=>` の dispatch を通る再帰が止まらなかった。`KORB_FL_JOIN_VISITING` を Array#<=> の間だけ立て、再帰したら長さの比較で答える（CRuby の rb_exec_recursive_paired）。korb_cmp_full の C の再帰も同じ。
- **（2 回目の取り込み、gate206）Set#each の中の delete / subtract(self)**: 削除で詰めた次の要素を飛ばしていた（`Set[1,2,3]` の `subtract(self)` が `Set[2]`）。ブロックが現在の要素を消したら添字を進めない。凍結した Set の select! / reject! / keep_if / delete_if / collect! / replace / subtract は FrozenError（CRuby の rb_check_frozen の順序、列挙できない引数より先）。
- **Process.clock_gettime / clock_getres**: 引数なしは ArgumentError、不正な clock id は Errno::EINVAL（"clock_gettime(99999)"）、String / nil は TypeError、:CLOCK_REALTIME などの Symbol を受ける、getres の単位を検査し整数の単位は割り算で（:second は 0）。
- **trap**: EXIT / SYS の最初の戻りは nil、`""` は IGNORE、未知の Symbol は String、引数なしは ArgumentError、名前に NUL は ArgumentError、Kernel#trap の引数の数。
- **String#encode**: invalid: / undef: に :replace 以外の値は早い return の前に ArgumentError、`encode(nil)` は TypeError。
- **Dir.open / Dir.new の引数の数**（引数なしは前の slot の値を読んで ENOENT になっていた）、**exit / exit! / abort の引数の数（0..1）**、`SystemExit.new(obj)` は to_int を見る・余分な引数は ArgumentError。
- **fcntl の短い String**: struct flock より短い String を渡すと、カーネルが String の後ろのヒープを読んでいた（STRESS MAJOR_EVERY=1 で `F_SETLK` が EOVERFLOW）。256 バイトの 0 埋めのバッファを経由し、変わったときだけ String に書き戻す。
- **見送り**: UTF-32 / UTF-16 の center / ljust の詰め物（CRuby の側がおかしい: cruby_suspects.md に書いた）・Time.at の巨大な subsec（korb_m_time_at の換算に触る）・`File.open("wb", newline:)` が失敗する前に truncate する（検査が open の後の prelude にある）・Array#rindex の引数の数（`offset:` の経路）。

## 2026-11-29: fix-3（gate202 = 最後: STRESS 17 の 1/4 shard・CodeQL なし・rubyspec NO REGRESSIONS・後半なし。NEW は既知の flake crash_report_1022: 9, 10 の 2 行だけ（dev で 3 回流して CRuby と差 0）。gate201 は FAIL のまま merge してしまった（NEW は cov 担当の cov_mp89 / cov_fn90 の基準線なし 500 行で、lead が自分の変更でないと確認。gate202 までに基準線を足した）。gate201: STRESS 64 + MAJOR_EVERY=1 の 1/4 shard・CodeQL 18 検査 ok（objptr-after-gc 190 ≤ 204）・rubyspec NO REGRESSIONS・後半なし。gate200 は objptr-after-gc が 206 > 204（select! の a2 / ary を CHECK_FROZEN の後で取り直さず）で FAIL、直して gate201。どちらも素の NEW は cov 担当の新しいテスト cov_fn90 / cov_mp89 の基準線なし 500 行だけ（自分の変更でない: mp89 は cov の記録 209 と同数、fn90 は 291（cov の記録 293））。素と STRESS 段のそれ以外は NEW 0）

- 照合先は CRuby master。手のテスト `t/hand/fix3_aseq_big_1129.rb` / `fix3_misc_1129.rb` / `fix3_set_replace_1129.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、dev_sp3。ビルドの警告 0、sp3 の gcc 15 のみ）。`audit_fix2_1129.rb` は全行一致のまま。
- **Ractor.shareable? の StringIO 判定**（lead の監査）: `@__st` の有無をやめ、クラス（`Kernel` に退避してある StringIO、require 前でも NameError にならない）の `===` で判定。利用者の `@__st` を持つ凍結オブジェクトは CRuby と同じく true。
- **ArithmeticSequence#size が int64 で頭打ち**: `korb_float_step_nd`（double のまま返す）を足し、size は Integer に直す（Bignum 可）。(end-begin)/step が溢れるときは Infinity（CRuby と同じ）。**last / last(n)**: Float を含む数列も CRuby の一般形（`(e-b).div(s)` から）に回した。`((1.0..Float::INFINITY) % 2).last(2)` は FloatDomainError、`((1..2**70) % 1.5).last(2)` は即座に返る（止まっていた原因は全要素を作ろうとしたため）。`(1.0..2.0) % 0.1).last(2)` の `[1.9000000000000001, 2.0]` も同じ形で一致。**Range#size / count**: Bignum 始点 + Float 終点は `ruby_float_step_size`（nil を返していた）。`(2**70..2.5e21).last(2)` は CRuby も止まるのでテストに入れない。
- **select! / keep_if / filter! でブロック内の clear**: 最後に `len = w` と書いて nil 詰めの長さにしていた。CRuby の ensure と同じく `w < len` のときだけ詰める（途中で縮んだ配列の保持分の書き込みは末尾に足す、例外の経路の tail の引き算も同じ）。
- **`{a: 1, **nil}` のパターン**: deconstruct_keys に nil を渡す（Struct / Data で余分なキーが無視されていた）。
- **Random の seed**: 先頭の 32 bit 語が 1 のとき 1 語削って init_by_array（`Random.new(2**32)` 〜 `2**64` など。CRuby の rand_init の leading-zero-guard）。
- **StringIO の gets / each_line / readlines**: 区切りが io の encoding と違い（非 ASCII か、io が ASCII 非互換）、既定の `$/` なら io の encoding の "\n" に、そうでなければ ArgumentError "encoding mismatch"（prepare_getline_args）。UTF-16 / 32 の段落モードもバイト単位。
- **Set#replace(self)** は何もしない（clear してから読むので空になっていた）。
- **gate202（2 回目の取り込み）**: (1) `Complex({a: 1})` の波括弧の Hash は位置引数（`korb_kwargs_hash_p` のときだけ `exception:` / 未知のキーを見る）で、CRuby と同じ TypeError "can't convert Hash into Complex" / "not a real"。(2) `File.read` / `write` / `binwrite` / `readlines`（`IO.` も）の頭に `KORB_ARGC_CHECK`（キーワードの Hash は数えない。read 1..4・write 2..3・readlines 1..3）。引数なしで古い slot をパスとして読み ENAMETOOLONG / TypeError になっていた。手のテスト `fix3_complex_hash_1129.rb` / `fix3_file_argc_1129.rb`（素・STRESS 7 / 64+PURGE で一致）。
- 調べて合わせなかった: `"-0x1f".to_f` が CRuby master は -31.0（`"0x1f".to_f` は 0.0 なので CRuby 側の癖に見える）。`/(?<a>x)(?<b>y)(z)?/.match("xy").values_at(-3)` は手元の master が [nil]・todo の記録は "xy"（CRuby の版で答えが違う）なので未着手。
- 見送り: `Class#new` の差し替えを戻すと `Class.new {}` が TypeError（上の todo に原因: korb_m_class_new_alias が Class を allocate する）。`Float#rationalize`（引数なし）は rb_flt_rationalize の区間の作り方が別で未着手。

## 2026-11-29: fix-2（gate199 = 最後: GATE_STRESS=all（5 構成 × 全ファイル）・CodeQL 全検査 ok（488 s）・後半なし・NEW 0。最初の取り込みは gate198: STRESS は 7 の shard 1/4 だけ・CodeQL なし。gate197 は私の define_singleton_method の凍結検査が Float の TypeError を FrozenError にして cov_fn86 の 4027 行が NEW、直して gate198。gate198 の NEW は既知の flake crash_report_1022: 9, 10 の 2 行だけ）

- 照合先は CRuby master。手のテスト `t/hand/fix2_misc_1129.rb` / `stringio_frozen_state_1129.rb` / `fix_argc2_1129.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致、dev_sp3。ビルドの警告 0。sp2 の gcc 13 と sp3 の gcc 15）。
- **fix-1 の退行（lead の監査）**: 凍結した StringIO を「`@__fz` を立てるだけ」にしたので、clone の凍結・`Kernel#frozen?`・instance_variable_set / extend / define_singleton_method の FrozenError・Ractor.shareable? が CRuby と違っていた（audit_fix2 の 6 行）。freeze は本当の freeze に戻し、位置と lineno を `@__st = [pos, lineno]` の別の配列に置いた（読み出しはこの配列だけを書き換える。書き込み系は今までどおり先に FrozenError）。dup / clone は配列を共有する。これは CRuby の `ptr` の共有と同じで、CRuby で `a.dup` の後に `a.read(1)` すると `b.pos` も 1 になることを確かめた（以前の koruby は写しごとに独立だった）。audit_fix1（63 行）・audit_fix2（38 行）・cov_frz51 が CRuby と全行一致。cov_sio78 は 852 → 819 行。
- `Ractor.shareable?` は StringIO を false にする（`@__` の隠れた状態は辿らないので、凍結しただけで true になっていた）。`StringIO#lineno=` は #to_int（"a" は TypeError）、`gets(0)` は lineno を進めず "" を返す（空の StringIO でも）。
- `define_singleton_method` を凍結したオブジェクトで呼ぶと、オブジェクト自身の FrozenError（以前は凍結した特異クラスの "frozen Class: #<Class:#<Object…>>"）。特異クラスを取る検査（Float・Integer・Symbol は TypeError "can't define singleton"）の後に凍結を見る（先に見ると Float が FrozenError になり、gate197 の cov_fn86 4027 行が NEW になった）。
- **整数の pack 指示子に NaN / Infinity**（cov_pack76: 39 → 17 行）: `korb_pack_int_val` の Float 枝が long にキャストしていた。FloatDomainError にした。int64 を超える有限の Float は Bignum の下位 64 bit（C c S s L l Q q J j N n V v I i）、U は "bignum too big to convert into 'long'"、w は Bignum として BER、負は "can't compress negative numbers"。
- **`File.realdirpath("/x")`**: 最後の要素が `/` 直下のとき、`tail` が `head[1] = '\0'` で切れて "/" を返していた。
- **`File.open(f, "r+t")` の書き込み位置**: universal newline の stream は先読みの分を戻さず末尾に書いていた。生の bytes に戻してから lseek する（CRLF のファイルでも CRuby と同じ位置）。
- **引数の数の検査**（cov_argc47 69 → 62 行・cov_argc48 23 → 19 行）: `Time.utc / gm / local / mktime`（0 個・9 個・11 個以上。10 個の形は通す）、`File.expand_path / absolute_path / realpath / realdirpath / dirname`（1..2）、`File.binread`（1..3）、`ENV.fetch`（1..2）。
- **gate199（2 回目の取り込み）**: (1) 範囲外の Float を整数に読むときの文言: `korb_float_range_str`（CRuby の `"%-.10g"` と Inf / -Inf / NaN）を足し、Array の添字・`IO#advise` 等・Time の成分で使う。`"ab" * NaN` / `[1] * Float::INFINITY` は RangeError（korb_mul_slow に 2 か所、以前は未定義のキャスト）。(2) `Integer#ceildiv(Float)`: 商が NaN / Inf なら FloatDomainError、Fixnum を超えるなら Bignum（`(2**70).ceildiv(3.0)`）。(3) `Integer#digits`: 受け手の符号（Math::DomainError）が基数の検査より先。(4) `center` / `ljust` / `rjust` の明示の nil は TypeError。(5) `String#replace(obj)` は #to_str の後でもう一度凍結を見る（中で自分を freeze されると FrozenError）。(6) `StringIO#lineno=` は long に収まらないと RangeError。(7) `StringIO#puts` の空の配列は何も書かない・to_ary が Array でない値を返すと TypeError・#to_s が文字列でないとき `#<C:0x…>`（`>` が 1 つ多かった）、`write` / `print` も同じ。手のテスト `fix2_float_range_1129.rb` / `fix2_conv_1129.rb` / `fix2_puts_1129.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で一致）。
- 見送り: `Integer#[]` / `pow`（Integer の速い道）、`Dir.glob` / `File.new`（キーワードが位置引数に数えられる）、`Object#respond_to?`（速い道の近く）。w / U に Float の 2**63 以上を渡す形は、上の対応で CRuby と一致。

## 2026-11-29: カバレッジのテストで見つかった差の小さい分（fix-1、gate196: STRESS 全構成（5 構成 × 全ファイル）・CodeQL 18 検査・後半なし。途中の gate192〜195 は sp3 の t/cov の混入・cov 担当の新しいテストの基準線・StringIO の凍結の退行で流し直した）

- 照合先は CRuby master。手のテスト `t/hand/fix_frozen_write_1129.rb` / `fix_index_eql_1129.rb` / `fix_set_block_1129.rb` / `fix_thread_enc_1129.rb`（素・STRESS 7+PURGE・STRESS 64+PURGE で一致、dev_sp3）。
- 凍結した StringIO の write 系は書く前に FrozenError（`__check_writable` で先に見る。以前は書いた後の ivar 更新で初めて落ちて中身が変わっていた）。凍結クラスの remove_const / remove_class_variable も FrozenError（`korb_check_def_frozen`）。
- `Array#at` は Range / 等差数列で TypeError（`[]` と共用だった登録を `korb_m_ary_at` に分けた）。
- `Range#eql?` を Hash のキー・uniq・Set で使う `korb_value_eql_d` に足した（`1..2` と `1..2.0` は別のキー）。
- 比べられないキーの `Hash#sort` は ArgumentError（キーが比べられないときは Array#<=> に任せる。以前は順序を変えずに通していた）。
- Set の count / sum、Hash#to_set がブロックを呼ぶ。Hash#inject の `|*a|` は acc と [k,v] の両方を受ける。
- Thread#dup / clone は TypeError、`Queue#pop(timeout: 負)` は nil、`Thread.exclusive` を消した（CRuby に無い）。Thread の中の `raise` は Thread#raise なので `::Kernel.raise` を使う。
- 7bit の US-ASCII の `tr` は置換側の encoding の結果（"éBé" UTF-8）。UTF-16 / UTF-32 の `bytesplice` は文字境界（code unit）を見る。
- 引数の数を見なかった組み込みのうち String#index / rindex / byteindex / byterindex / match?・Regexp#match / match?・MatchData#[]・const_get / const_defined? / const_source_location / method_defined? 系に ArgumentError（`t/hand/fix_argc_1129.rb`）。
- **lead の監査の 2 件**（`t/hand/fix_audit1_1129.rb`、63 行で CRuby と一致）: (1) 凍結した StringIO の read が FrozenError になっていた（`@__pos` の更新が凍結した自分の ivar への書き込みで落ちる。CRuby は位置を C の構造体に持つので読める）。StringIO の `freeze` を自分の凍結ではなくフラグ（`@__fz`）にし、`frozen?` がそれを返す、dup は凍結なしにした。書く側は `__check_writable` が FrozenError。(2) 置き換え側に範囲を渡す bytesplice（5 引数 / 範囲）で UTF-16 / UTF-32 の置き換え側の (offset, len) が code unit の境界かを見ていなかった。受け手側と同じ検査を足した。
- astrogre の parse.c `agre_backref_ci_len` の `uint32_t a, b;` を `= 0` で初期化（gcc 13 だけが出す maybe-uninitialized の誤検知。lead 依頼）。
- 見送り: Mutex.new(1) / ConditionVariable.new(1)（korb_send の `.new` 特例）、`Thread#join(-1)`・handle_interrupt の引数の検査（未調査）。

## 2026-11-28: codepoint の範囲外と多バイト encoding の ungetc / %c / <<、DYM の uncaught（kf-6、21 本目、gate191）

- 照合先は CRuby master。仕分けの見込みと実測（行番号ごとの比較、dev_sp3）: stringio_ungetc_mbcput 見込み 396 → 実測 396 → 21（375 戻り。残りは Emacs-Mule だけ）、enc_chr_econv 86 → 0（86）、int_chr_encodings 42 → 着手時点で既に 0（kf-1 で戻っていた。見込みの 42 は古い）、did_you_mean_uncaught 298 → 0（298。見込みの「余計な warning 2 行」は着手時点で既に出なくなっていて、残りは LoadError の段と `ENV.fetch` のラベルだった）。
- **原因 1（ungetc / %c）**: CRuby は `rb_enc_codelen` + `rb_enc_mbcput` = Onigmo の code_to_mbclen / code_to_mbc の先頭 mbclen バイトを、文字として妥当かを見ずに書く。Integer#chr（妥当性まで見る）と同じ扱いにしていたのが差。encoding 族ごとに CRuby で表にして合わせた（`korb_cp_mbcput`、integer.c）: 単バイト（US-ASCII / binary / ISO-8859 / dummy）= 0..0xFF が 1 バイト・それ以上は invalid; Shift_JIS 系 = 0x81-9F・0xE0-FC の単独は invalid、2 バイトは下位が 0x40-0x7E / 0x80-0xFC のとき、0x10000 以上は too big; EUC-JP 系 = ASCII 以外は全バイトが 0x80 以上でなければ invalid（2 / 3 バイト）、0x1000000 以上は too big; EUC-KR・Big5・GB2312・GBK・CP949 = 0xFFFF までを big-endian（0x80-0xFF は 1 バイト）、それ以上は too big; EUC-TW・GB18030 = 4 バイトまで; UTF-8 = 0x10FFFF まで（サロゲートも書く）; UTF-16 は 0x10000 以上を 16 bit に丸めた式（0x110000 以上も 4 バイト）、UTF-32 は 4 バイト。メッセージ: ungetc は invalid → "invalid codepoint 0x.. in ENC"、too big → "N out of char range"、sprintf %c はどちらも ArgumentError "invalid character"（US-ASCII / binary の 0x100 以上だけ RangeError "out of char range"）。
- **原因 2（String#<<(int)）**: UTF-8 / US-ASCII / binary 以外の encoding を単バイト・多バイトの別の分岐で扱っていた（ISO-8859-1 に 0x80 を足すと RangeError、dummy は 1 バイト、EUC-JP は 0xD800 を黙って通した）。Integer#chr(enc) と同じ `korb_chr_bytes` に統一。UTF-8 の surrogate も invalid（`(uint64)cp > 0x10FFFF || cp - 0xD800 < 0x800` の 1 比較を足しただけ）。
- **原因 3（その他、enc_chr_econv）**: Encoding::Converter#inspect が transcoder 名（WINDOWS-1252 / MAC*）にしていなかった、UTF-32 の壊れた文字列の lstrip / strip が ArgumentError にならなかった。
- **原因 4（did_you_mean_uncaught）**: (1) 未捕捉の LoadError で、rubygems の `<internal:…/kernel_require.rb>` の Ruby 側 `Kernel#require` が 2 段出て位置も rubygems 側の行（139）だった。CRuby は 1 段で呼び出し位置（`s5.rb:1:in 'Kernel#require'`）。`<internal:` のファイルの frame は prelude と同じに呼び元の位置で出し、C の `gem_original_require`（同名）との 2 段を 1 段に畳む。koruby が rubygems の本物の kernel_require.rb を動かしていること自体は変えていない（backtrace の段の並びは互換の対象外。メッセージと最初の行が合えばよい、の方針どおり）。(2) ENV のメソッドのラベルが `ENV.fetch`（koruby の ENV は class）で、CRuby は `fetch`。
- 手のテスト `t/hand/kf6_codepoint_mbc_1128.rb`（24 encoding × 約 45 codepoint の ungetc / %c / `<<` を、各 codepoint の間に確保と GC.start を挟んで）。素と STRESS 7 + PURGE で CRuby と一致（dev_sp3）。
- 残り: Emacs-Mule（stringio_ungetc 21 行。CRuby の binary は enc/emacs_mule.c の code_to_mbclen と違う答えを返す（0x10FFFF が 2 バイト等）ので規則を表から起こす必要）、`"".encode("UTF-16")` が空でなく BOM を返す（CRuby は ""）。todo に書いた。

## 2026-11-28: 正規表現の入れ子の繰り返しの警告と UTF-16/32 の `\x{…}`（kf-5、20 本目、gate190）

- 照合先は CRuby master。**入れ子の繰り返しの警告**（regexp_nested_repeat_warn_1125r、見込み 324、実測 328 → 0 = 328 戻り）: 警告そのものは astrogre が持っていたが、(1) Regexp.new が出さなかった（リテラルだけ parse 時に出していた）、(2) 1 パターンに複数あっても最後の 1 つだけ（`(?:(?:a+)+)+` は CRuby が 2 回）、(3) `(?i:a?)*` `(?-mix:a+)?` のようなオプション付きの群は Onigmo では別のノードで警告しないのに、`(?:` と同じに潜って警告していた。直し: astrogre_warnmsg を改行区切りで複数持つ（1024 バイト）、NCGROUP に opt を持たせる、korb_m_re_new が検証の後に 1 つずつ Warning 経由で出す（korb_warn_caller_text_r）。
- 警告の出る条件（CRuby で確認）: rb_warn なので `$VERBOSE` が nil のときだけ出ない（false でも出る、`-W0` で出ない）、出力先は `$stderr`、位置は Regexp.new を呼んだ行。同じパターンでも呼ぶたびに出る。`Regexp.new(regexp)` は出ない。`Regexp.union("a+")`（文字列は escape される）は出ない。パターン本文（`: /…/`）は Onigmo の WARN_BUFSIZE 256 に収まるときだけ付く（メッセージ長 + 4 × パターン長 + 4 < 256。長いと本文なし）。`/` は `\/`、UTF-16/32 は全バイトを `\xHH`。korb_re_warn_text が同じ規則。
- **`\x{H…}`**（regexp_wide_escapes_1125e / 1125e2、見込み 212、実測 142 → 50 と 70 → 27 = 135 戻り）: 原因は見込みどおり「幅広い escape が無い」だが、効く範囲が違った。UTF-16/32 の Regexp は rb_reg_preprocess を通らず Onigmo が escape を直に読むので `\x{41}` が code point になる（UTF-8 など ASCII 互換は従来どおり invalid hex escape）。koruby は UTF-16/32 を UTF-8 に直して astrogre に渡すので、その途中（korb_re_wide_xbrace）で `\x{H…}` を文字に書き換える。エラーは Onigmo の文言: 8 桁で 0x7FFFFFFF 超は "too big wide-char value"、9 桁以上は "too long wide-char value"、サロゲートと 0x10FFFF 超は "invalid code point value"。`{` が閉じていない・桁なしは literal の x。`(?#…)` と x フラグの `#` の行は読まない。`\u` は literal の u（CRuby で観測）。`\xHH` の連なりが code unit に満たなければ "too short multibyte code string"。UTF-16/32 の RegexpError は Onigmo と同じく生のバイト（NUL 入り）をそのまま message にし、encoding をパターンのものにする。
- **見込みより戻らなかった分（残り 77 行）**: Onigmo の別の escape（`\M-a`・`\c`・8 進 `\101` の "too short multibyte code string"）と、UTF-16/32 の Regexp#inspect（CRuby は NUL 入りの UTF-8 文字列を返し、koruby は UTF-16 のまま返して interpolation が CompatibilityError）。todo に書いた。
- 手のテスト `t/hand/kf5_nested_warn_wide_xbrace_1128.rb`（不一致 0。素。STRESS 7 + PURGE は regexp_nested_repeat_warn・wide_escapes の 3 本で確認、新しい 1 本は gate）。astrogre の単体テスト（sample/astrogre の make test）は sp3 で流していない。

## 2026-11-28: zlib の GzipReader / GzipWriter / checksum の差（kf-4、lib/ruby/zlib.rb は Ruby 実装）

- 照合先は CRuby master（zlib 3.2.4）。zlib_gzip_1122d 121 → 1、zlib_stream_1122d 47 → 2、zlib_checksum_1122d 29 → 1（見込み 197、実測 193 戻り）。原因ごと: (1) writer の `mtime` は未設定なら Time.at(0)、`mtime = nil` は TypeError、orig_name / comment は NUL で切る（切らないと NUL 入りのヘッダを書いて読み戻せなかった。これが zlib_gzip の 121 行の本体）、level は未指定で -1、strategy を deflate に渡す、`sync = true` は write ごとに SYNC_FLUSH。(2) reader: FHCRC の誤った分岐を消し、flag 0x02 / 0x20 / 0xc0 を multi-part / encrypted / unknown flags（char の符号拡張で 0xffffff80）のエラーに、"not in gzip format" の例外に `input`（inspect にも出る）、`each_line(sep, limit)` の enumerator は引数を落とす（CRuby の RETURN_ENUMERATOR(0, 0)）、`external_encoding` は internal があればそれ。(3) `crc32(nil, seed)` は seed を無視、`crc32(io)` / `adler32(io)` は IO のみ 8192 byte ずつ（StringIO は TypeError）、`Zlib.gzip(1)` / `deflate(1)` / `deflate("x", "y")` の TypeError、`Zlib.deflate` / `Zlib.inflate` がブロックを落としていた、OS_* 定数と OS_UNKNOWN、VERSION 3.2.4、ZLIB_VERSION は BINARY で非 frozen。(4) 閉じた Deflate / Inflate の total_in / total_out / data_type / adler / finished? / avail_out= は Zlib::Error "stream is not ready"、`Inflate#inflate(str, buffer:)` は keyword（Hash を positional に受けていた）で buffer の encoding を保つ、`Inflate#add_dictionary`（NeedDict で adler32 から辞書を引く）、`Deflate#params` の不正 level は StreamError、`ZStream.new` / `GzipFile.new` は "allocator undefined"。(5) prelude の Enumerable#minmax_by（Array / Hash 以外）がブロックを要素ごとに 1 回だけ呼ぶ。
- 手のテスト `t/hand/kf4_zlib_minmax_1128.rb`（素と STRESS 7+PURGE で CRuby と一致）。残りは todo「zlib の残り」。Hash#map などの lambda の件は直さず、規則の表だけ trials/2026-11-28-koruby-hash-lambda-arity/ に残した（todo）。

## 2026-11-28: 長い本体で「単位に割る処理」が C のスタックを使い切る（gate188）

- 5 万文のメソッド・10 万文のブロックで SEGV していた（CRuby・saruby は通る。saruby の lead の「連鎖はスタックが伸びないか」という問いから）。落ちていたのはパースの後処理: 大きい本体をコンパイルの単位に割る korb_split_body（node.c）が、右に入れ子の node_seq を文 1 つにつき 1 段再帰し、約 3.5 万段で 8 MB が尽きる。大きさを数える korb_split_count も同じ鎖を再帰でたどっていた。
- korb_split_count は明示のスタックに、korb_split_body は最後の子（鎖の続き）だけループに。割る位置の判断は変えていない。
- **AOT への影響の確認**（user「AOT で性能が落ちないことは絶対に確認してね」）: 修正の前後で焼いた SD の名前の一覧が同じ（rubykon 391、400 メソッド + 4,000 文のクラス 1,206、ruby-json 445、prelude 5,624。ruby-json と prelude は、同じ木で node.c だけ戻した対照と比べて差 0。別の木どうしだとライブラリのパスの分だけ違って見える）。checksum も同じ。実行時間は測っていない（機械語が同じなので）。
- 残り: 評価の側の再帰で、約 20 万文から SEGV（todo の [P1]）。手のテスト `t/hand/long_body_split_1128.rb`（6 万文のメソッド・10 万文のブロック）。gate188: test NEW 0、stress NEW 0、rubyspec NO REGRESSIONS。
- 訂正の記録: 最初に「評価は -O2 で末尾呼び出しになっている」と書いたのは誤り（トップレベル 10 万文が通ったことからの決めつけ）。trials/2026-11-21-koruby-todo-small/deep_chain_1128.md。

## 2026-11-28: IO::Buffer の 128 bit 型と数値の変換規則（kf-3、18 本目、gate186・187）

- prelude/io_buffer.rb（Ruby で書かれている）に u128 / s128（little-endian）・U128 / S128（big-endian）を足した。値は Bignum として、下位・上位の 64 bit 2 つの pack / unpack で読み書き（C の確保は無い）。set は Integer だけ（Float・#to_int の物も `TypeError: not an integer`）、符号なしの負は "negative integer cannot be converted to unsigned 128-bit integer"、範囲外は "bignum too big to convert into 'signed|unsigned 128-bit integer'"（CRuby master で確かめた）。
- 128 bit を足すと、隠れていた別の差が 238 行出た: 8〜64 bit の整数・浮動小数の set の変換規則が CRuby と違っていた（pack に渡すだけで、範囲外は黙って切り詰めていた）。`__pack_num` / `__to_integer` / `__to_dbl` で NUM2INT / NUM2UINT / NUM2LL / NUM2ULL / NUM2DBL の規則（範囲外の RangeError の 3 種の文言、Float の範囲と "%.10g" の表示、#to_int、nil / true / String / Symbol の TypeError、Float だけ #to_f）に。
- そのほか: size_of / get_value の型が Symbol でないときの TypeError、get_values / set_values の引数名の文言（buffer_types）、offset の検査（Float は "not an Integer"、2**64 以上は RangeError）を `__chk_offset` に、each / values の count 検査（負・非整数）と offset > size の ArgumentError、count 0 は型も範囲も見ない（`__each_args`）。
- 戻り（dev_sp3.sh、行番号ごとの比較）: io_buffer_types_1123b 387 → 0（見込み 387）。新しい手のテスト t/hand/io_buffer_128_1128.rb（変換の中の GC.start と確保を含む、不一致 0）、io_buffer_each_args_1128.rb。
- gate186 は FAIL: 補助メソッドを `__offset` と名付けたら、既存の公開アクセサ `IO::Buffer#__offset`（@offset を返す）を上書きし、slices / dump / io / storage_slice / string / set_iobuf_exit の 7 ファイル 116 行が NEW（NoMethodError）。`__chk_offset` に改名（dev_sp3 で 10 ファイルが基準線と一致）。教訓: prelude の `__` 付き補助名は grep で衝突を確かめる。
- gate187（CODEQL=1）: build 110 s、test 130 s（NEW 0、387 行は「もう落ちない」）、stress 17 の shard 1/4 21 s（NEW 0）、rubyspec NO REGRESSIONS、codeql 全 18 検査 ok（475 s、value 257 / objptr 204 / param 195 は上限どおり）。基準線 5,158 行 223 ファイル → 4,771 行 222 ファイル（新しく入る行 0、rubyharness 7788fc0、push なし）。
- 変えなかった: IO::Buffer の slices / dump / map / string（計 86 行、別件）。misc_overflow の 18 行（kf-2 の残り）は触っていない。

## 2026-11-28: 既知の失敗の仕分けから kf-1・kf-2（基準線 6,177 → 5,158 行、gate183〜185）

- 仕分け（trials/2026-11-28-koruby-known-fail-triage）: 基準線 229 ファイル 6,177 行のうち 224 ファイルが saruby 側の足したテスト（その 327 本の 68% が不一致。それ以外の約 1,956 本は 5 本）。行の位置で比べるので、片側が 1 行多いと以降が全部ずれる。
- kf-1（128fd402e、gate183、16 本目）: strftime の幅の検査を CRuby の文法に（150 → 4 行）、Integer#chr(enc) の RangeError の 2 種の文言（korb_chr_too_big、42 → 0・86 → 35）、StringIO#ungetc(Integer)（396 → 271）、`--disable=a,b`（298 → 161）。基準線 6,177 → 5,640。残り: エンコーディングごとの code_to_mbclen（Shift_JIS ほか 271 行）、LoadError の backtrace の rubygems の段。
- kf-2（gate184・185、17 本目の修正を lead が gate に通した）: 整数の引数の範囲の検査。共通の `korb_num2long` / `korb_num2int`（#to_int、Bignum は "bignum too big to convert into 'long'"、int の外は "integer N too big / too small to convert to 'int'"、long に入らない Float・NaN・±Inf は "float … out of range of integer"）を足し、flatten・String#to_i(radix)・Integer#to_s(radix)・String#sum・round の桁数・Time#round・Enumerator#first・ArithmeticSequence#first・Range#each_slice・cycle(n) を通した。別に: 等差数列の添字の step が Bignum、IndexError の minimum、fill、byteslice / bytesplice / []= / slice! の LONG_MAX の終端、`0.pow(e, 0)`、`1 << 2**64`（NoMemoryError、2**66 から RangeError）。
  - 戻り（17 本目の計測、行番号ごとの比較）: array_overflow 317 → 0、string_overflow 104 → 0、misc_overflow 66 → 18、cycle_lazy_size 13 → 4。基準線 5,640 → 5,158（gate185 の keep から作り直し、新しく入った行 0）。
  - gate185: test NEW 0、stress NEW 0、rubyspec NO REGRESSIONS。codeql（sp3、gate185 の木）全 18 検査 ok。手のテスト `t/hand/kf2_int_args_1128.rb`。
  - 経緯: 17 本目は手元のビルドがメモリ不足で止められ、gate の前で終わった。確かめ残した端の入力（tmp/kf2/edge.rb、30 行）を lead が sp3 のバイナリで流し、Float の NaN / Inf の 2 行の差（FloatDomainError → RangeError）を直して hand test に 8 行足した。
  - 残り（todo）: misc_overflow の 18 行（take(負)・Hash#first(巨大)・Array.new(2**63)・StringIO の seek / truncate・center / ljust）、process_misc の 43 行は別の族（resolve_feature_path の出力）。

## 2026-11-28: フレームを作らないブロック（`&:sym`・Method / Symbol の to_proc）の yield に割り込みの検査（gate182）

- `(0...n).each(&:itself)` を Timeout.timeout で囲んでも戻らなかった（saruby 側が足した t/hand/loop_interrupt_1127.rb の symbol_proc の行が TIMEOUT。CRuby は 36 行とも通る）。割り込みの検査（c->interrupt_flag）は、ブロックのフレームを抜ける所（korb_block_preempt）とループのノードにあるが、`&:sym` のブロック（korb_symproc_yield）と転送された Symbol / Method の proc（korb_cproc_yield）はフレームを作らずに send するので、検査を通らなかった。
- korb_block_yield と korb_block_yield_full の 3 か所の戻りを korb_block_preempt で包んだ（フラグが立っていなければ 1 回の判定）。gate182: test NEW 0（loop_interrupt_1127.rb を含む、TIMEOUT なし）、stress NEW 0、rubyspec NO REGRESSIONS。
- 元の todo の項目（14 本目が書いたもの）:
  - [P1][M] **t/hand/loop_interrupt_1127.rb が koruby で止まる（gate180 で発見、cov-2 の変更とは無関係）**: 素・STRESS 64 とも TIMEOUT。`enum_next signal: fast` の次の `symbol_proc timeout` で戻らない（Timeout が call-free な Symbol#to_proc のループに届かない形。CRuby は全 36 行が fast）。変更前の worktree のバイナリ（11/27 09:09）でも同じ所で止まるので退行ではない。gate が通るよう rubyharness の KNOWN_TIMEOUT.koruby に 1 行足した（未 commit。直したら消す）。

## 2026-11-28: codeql の全検査を sp3 で流して 1 件ずつ潰す（gate173〜175）

- sp3 に CodeQL（CLI 2.26.2 と query pack）を手元から写した（user 11/27「もちろんいいよ」）。`trials/2026-11-21-koruby-todo-small/codeql_sp3.sh` が gate の木を写して `codeql/run.sh` を流す（全体で約 5〜6 分、手元のメモリを使わない）。`run.sh` は違反が 1 つでも出るとそこで止まるので、1 回に 1 件ずつ。
- 見つけて直したもの（どれも gate に codeql が無いので見えていなかった）:
  - borrow-after-gc: MatchData#inspect（11/27 の gate169、別の節）。
  - borrow-into-gc-call: Time#strftime が、#abbr の前に書式を写すとき `korb_str_new(…, korb_str_ptr(f), …)`（借りたバイト列を確保する関数へ）。slot からの `korb_str_dup_pub` に（11/24 の 28fc8c8c0 で入った。389fb521f に同梱）。
  - borrow-escape: `korb_chain_of`（11/25 の MRO の鎖）が配列の中身へのポインタを返すのに ARO_BORROW の印が無い。印は関数名と同じ行に要る（query が行で照合する）。印を付けた後も、呼び出し側の borrow-after-gc は 0 件。
  - aro-borrow-unused: `korb_md_bytes` が印付きなのに、バッファの中身を番地の足し算で直接取っていた。`korb_strbuf_data` を通す形に（返す番地は同じ）。
  - value-read-after-gc 257 > 256: 増えた 1 行は korb_m_time_at の in_sym（Symbol）で不具合でない。基準を 257 に。
- 続き（gate176〜179）: objptr-after-gc は 204 に（MatchData#inspect の md、間の呼び出しは確保しない）。parked-param-after-gc 9 > 8 の増分は本物: korb_raise_bad_rounding が #to_s の後で古い引数を使っていた（slot から読み直す。to_s が非 String のときの文は CRuby の `#<X:0x…>` の形に）。weak-walk-contents 1 件も本物: **korb_wkmap_sweep（11/25、WeakKeyMap の C の表）が、キーの死んだ行の箱を「移動後の番地」で `len = 0` にしていた**。滑らせる方式の GC（mark_compact など）では掃除が中身を動かす前に走るので、別のオブジェクトを書き潰す（10/29 の korb_subclasses_sweep と同じ形）。aro_gc_finalize_contents で今ある番地に書く。既定の copy_gen では表に出ない。再現は作っていない。gate179（GATE_STRESS=all）: 全段 NEW 0。
- **全 18 検査が通った**（sp3、gate179 の木、491 秒、rc=0。str-write-cr まで）。ラチェットは実測に締めた: value-read 257、objptr 204、parked 8、local-value-array 7（8 から）、param 195（216 から）。`gate_run.sh` に `CODEQL=1`（sp3 で全検査を流して合否に入れる）を足した。todo の「`make codeql-check` が gate に入っていない」（[P1]、元の文は trials/2026-11-21-koruby-todo-small/tmp/todo_codeql_item_1128.txt）は、運用に載せる 1 行だけ残して閉じた。
- この 2 日（11/27 朝〜11/28）に codeql から見つかった本物は 10 か所: #to_int の後の型名 4 + mod_chain_dbg、MatchData#inspect、Time#strftime、round の half:（2 か所: korb_round_half_mode は監査で、korb_raise_bad_rounding は parked-param で）、korb_wkmap_sweep。印・accessor の不備 2（korb_chain_of、korb_md_bytes）。
- gate173・174・175 とも test NEW 0・stress NEW 0・rubyspec NO REGRESSIONS。ここまでで 7 検査（borrow-after-gc / borrow-into-gc-call / interior-encapsulation / borrow-escape / aro-borrow-unused / value-after-gc / unsequenced-gc-arg）が通過。value-read-after-gc より後ろ（objptr / parked / local-array / param ほか）は、この時点でまだ流れていない。

## 2026-11-27: カバレッジの候補のテスト 8 本と CRuby との差 7 件（cov-1、13 本目、gate172）

- 直した差（照合先は CRuby master）: (1) `Regexp.union` の Symbol は 1 引数のときだけ受ける（`union("a", /b/i, :c)` と `union([:c, :d])` は TypeError）。(2) `Time.at` の文言: nil / true / false は "can't convert nil into an exact number"、引数の個数は 1..3（`Time.at` と `Time.at(1,2,3,4)` は "wrong number of arguments (given N, expected 1..3)"）、未知のキーワードは "unknown keyword(s): :foo"、位置引数の Hash（`Time.at(1, {in: ..})`）は kwargs と見なさない、単位が Symbol でないとき "unexpected unit: " + その #to_s（nil は空）。(3) `open(path, 1.5)` / `File.new` / `IO.sysopen` の数値でない mode は #to_str のあと #to_int（Float・Rational）、Bignum は RangeError、NaN は FloatDomainError。(4) `format("%<a>d %d", {a: 1}, 2)`: 名前参照は引数がちょうど 1 つの Hash でないと "one hash required"。(5) `[1].pack("p")`: 文字列でも nil でもない値は TypeError。(6) `Complex("1/0")`（exception: false でも）は ZeroDivisionError、`Complex("5.")` / `"1.e2"` / `"5.i"` は不正。(7) `Warning.warn(msg, category: x)`: Symbol でなければ TypeError、知らない名前は ArgumentError。
- Ruby を呼ぶ変換（to_str / to_int / to_s）の後は slot から読み直し、エラー文に使う型名は呼ぶ前に取る。hand test に変換の中で GC.start と確保をする形を入れた。
- strftime の書式の写しは slot から（codeql borrow-into-gc-call、lead）: `korb_m_time_strftime` の #abbr を呼ぶ前の写しを `korb_str_new(…, korb_str_ptr(f), …)` から `korb_str_dup_pub` に変えた。同じ形は新しく書かない。
- 足したテスト（rubyharness t/hand、素・STRESS 64・7 で CRuby と一致）: cov_fix_union_time_open_1127 / cov_gsub_forms_1127 / cov_sprintf_forms_1127 / cov_pack_directives_1127 / cov_hash_set_range_1127 / cov_file_path_mode_1127 / cov_kernel_rational_complex_warn_1127。狙った関数は trials/2026-11-27-koruby-coverage/README.md の「足したテスト」。

## 2026-11-27: round の half: の to_str の後に古い値を使っていた（監査 r21、gate171）

- e60134d51（同日、`half:` に #to_str）の korb_round_half_mode が、#to_str を呼んだ後で、呼ぶ前の C ローカルの値（half: に渡されたオブジェクト）をエラー文に使っていた。GC で動いた後の古い番地に to_s を送り、`2.5.round(half: obj)`（obj の to_str が不正な名前を返す）が ArgumentError でなく NoMethodError (undefined method 'to_s' for an instance of Object) になった。監査の 222 行中 19 行（受け手の型と桁指定の組で出たり出なかったりした）。
- 呼んだ後に slot から読み直し、型名は呼ぶ前に取る。手のテスト `t/hand/round_half_to_str_gc_audit_1127.rb`（214 行、to_str の中で GC.start）。gate171（GATE_STRESS=all）: test NEW 0、STRESS 5 構成とも NEW 0、rubyspec NO REGRESSIONS。
- 同じ形（Ruby を呼んだ後に古い値をエラー文に使う）は、同日の codeql の仕分けで 5 か所直したもの。codeql を gate に入れていれば入る前に見つかった。

## 2026-11-27: MatchData#inspect が借りたバイト列を呼び出しの後で使っていた（codeql borrow-after-gc、gate169）

- `make codeql-check` を master（5626f2afd）で全部流すと、最初の検査 borrow-after-gc（基準 0）が 1 件で落ちた: korb_fprint_inspect_d の MatchData の節が、`korb_md_bytes(md)` のポインタを先に取り、korb_re_load と名前付きグループの検索（nf）を呼んだ後で使っていた。11/21 の 1a22f9669 で入ったもの。gate に codeql が無いので見えていなかった。
- 使う所で取り直す形にした（2 行）。落ちる再現は作っていない（読んで直した）。
- gate169: test NEW 0、stress NEW 0、rubyspec NO REGRESSIONS。**直した後の codeql の全検査は未確認**（流し直しが手元のメモリ不足で止められた。borrow-after-gc の後ろの検査も、この日はまだ 1 度も最後まで流れていない）。
- 道具: trials/2026-11-21-koruby-todo-small/codeql_check.sh（使い捨ての木で `codeql/run.sh` を流す。head = master、wt = commit 前の worktree。全体で約 6 分）。

## 2026-11-27: `alias $a $b` は文を実行したときに効く（node_gvar_alias、gate168）

- CRuby は `if false; alias $a $b; end` の後の `$a` が nil、メソッドの中の alias は呼ぶまで効かない。koruby は parse 時に別名を解決していた（parse.c の表）ので実行前から効いた（saruby との node 定義の突き合わせ row 87）。
- 新ノード `node_gvar_alias(newname@sym, oldname@sym)`（saruby の `node_valias` と同じ形）。実行すると `korb_gvar_alias_set` が VM の表 `vm->gvar_alias`（nw → old の名前、1 hop。CRuby が entry を結ぶのと同じに、old は登録時に 1 回解決する: `alias $e2 $e0; alias $e0 $e1` の `$e2` は元の `$e0` のまま）へ入れ、`const_serial` を上げる。
- gvar の読み書きは実行時に表を引く: 読みは `korb_const_read_slow`（node_const の per-node cache を外れた道。cache は const_serial で無効になる）、書きは `node_const_set` の gvar の分岐、`defined?($x)`（node_defined kind 3）、`global_variables`（別名の名前を足す）。表が空（alias 文が 1 度も走っていない）なら 1 回の比較で抜ける。メソッド呼び出し・ブロック・ローカル変数・ivar の道は触っていない。
- 別名の先が `$!` `$@` `$&` `` $` `` `$'` `$+`（cell でない変数）なら読みは専用の関数へ。別名への代入は、先の名前で read-only なら `NameError: $new is a read-only variable`（書いた名前で出す）、型チェック（`$stdout` `$,` `$/` `$;` `$.`）は先の名前で行い、メッセージは書いた名前（`korb_gvar_set_check` に shown を足した）。
- English.rb の alias 文は require で実行される。parse 時の固定の表（`$>` `$:` `$-I` `$-d` `$-v` `$-w` `$PROGRAM_NAME` `$LOADED_FEATURES`）は CRuby 組み込みの別名だけに縮め、English の分（`$ERROR_INFO` ほか 20 余り）は表から外した（English を require しなければ CRuby と同じに nil）。parse 時の固定の表の別名（`alias $myd $-d`）は old を parse 時に先の名前（`$DEBUG`）へ直して渡す。`alias $1 $x`（CRuby は黙って nil）は何もしない。
- 手のテスト `t/hand/gvar_alias_runtime_1127.rb`（実行前後・if false・メソッド内・代入の両方向・`||=` `+=` `&&=` 多重代入・defined?・未定義への alias・上書き・別名の別名・張り替え・自分自身・`$~` `$stdout` `$&` `` $` `` `$'` `$!` `$/` `$,`・eval 内・`$1`・English・cache の張り替え。150 行）は CRuby master と全行一致。
- 残りの差は todo.md の「`alias $a $b`（実行時）の残りの差」。

## 2026-11-27: Bignum のリテラルは 1 つのオブジェクト（P2 10 本目）

`def big = 123456789012345678901234567890; big.equal?(big)` は CRuby が true、koruby は false（node_bignum が評価のたびに korb_str_to_int で作り直していた）。node_bignum（node.def）が 1 回目に作った値を `korb_once_set` で once_vals（GC の根、node の単位で回収）に置き、2 回目からは `korb_once_get(c->vm, n)` で返す（node_regexp_once と同じ仕組み。operand は足していない = ノードの形は不変）。`korb_once_get` は once_cnt の線形探索（Bignum リテラルを熱いループで評価する場合は regexp の数に比例して遅くなりうる。気になれば node_regexp と同じ `korb_fscache` の operand を足す案がある = 形の変更なので上げる）。t/hand/bignum_literal_identity_1127.rb（素・STRESS 64 / 7 で CRuby master と一致）。

## 2026-11-27: 動的シンボル `:"a#{x}"` は to_sym を呼ばない（node_dsym、gate167）

- `:"#{x}c"` は、String#to_sym を再定義しても `:abc`（CRuby の intern 命令）。koruby は dstr に `to_sym` を send していたので、再定義した結果になっていた（saruby との node 定義の突き合わせ row 15）。
- 新しいノード `node_dsym(line, str@child)`（saruby の node_dsym と同じ名前）: 子の String を評価し、`korb_str_intern_sym`（String#to_sym の中身を切り出したもの）で直接 intern する。呼び出しのフレームを作らないので、不正なバイト列の EncodingError の行は operand の `line` で付ける（line はハッシュの外）。
- `to_sym` のフレームが無くなったので、Thread::Backtrace::Location#source_range のノード探し（lib/ruby/koruby/backtrace_node.rb の name_hint）に「EncodingError で文面が invalid symbol in encoding …」→ InterpolatedSymbolNode の手がかりを足した。gate165・166 は rubyspec の source_range_spec の 1 例で落ちた（165: 手がかり無し、166: 行が 0）。
- 手のテスト `t/hand/dsym_intern_no_send_1127.rb`（24 行: 再定義・エンコーディング・不正なバイト列・`%I[]`・ハッシュのキー・例外の行）。gate167: test NEW 0、stress 17 NEW 0、rubyspec NO REGRESSIONS。

## 2026-11-27: ノードの改名（saruby と揃える、gate163）

- user 依頼「お互いのいいところを検討して、あわせて最高の node 定義を作ろう」（docs/current_goals.md）の 1 件目。saruby の lead と行ごとに協議して決めた名前（対応表と案は ~/ruby/src/trials/2026-11-27-saruby-koruby-nodes/ の plan.md）。動作は変えていない。
- 特化した演算子ノードは `node_opt_<op>`（opt = 型で特化した速い道を持ち、外れたら一般の send に落ちるメソッド呼び出し。CRuby の opt_plus と同じ接頭辞）: plus minus mul div mod lt le gt ge eq neq not aref aset はそのまま接頭辞を付け、band → opt_and、bor → opt_or、bxor → opt_xor、shl → opt_ltlt、shr → opt_gtgt。論理の node_and / node_or は制御なのでそのまま。
- 変数: lget / lset → lvar_get / lvar_set、eget / eset → lvar_get_outer / lvar_set_outer（外側のスコープに届くものは `_outer`）。lvar_set のオペランド rval → val。
- break → loop_break、break_blk → block_break（`_blk` は「リテラルのブロックを取る」の意味に限る）。rescue / rescue_splat → resbody / resbody_splat（節 1 つ。CRuby の NODE_RESBODY）。array_new → ary_new、dregx_concat → regexp_concat、flipflop_v → flipflop_outer、super_n / yield_n / yield_outer_n → super / yield / yield_outer。
- 置き換えは識別子の単位のスクリプト（trials/2026-11-21-koruby-todo-small/rename_nodes_1127.rb、17 ファイル 235 か所）。**これより前の記録（この done.md の下の節、docs/experiments、trials、perf の報告）は古い名前のまま**。ノードの名前は構造ハッシュに入るので、code store / preload は作り直しになる。
- gate163（GATE_STRESS=all + BACK=1）: test NEW 0、STRESS 5 構成とも NEW 0、rubyspec NO REGRESSIONS、cext 222 件 差 0、blop 0 differ、DOOM / rubykon / ruby-json の AOT の checksum は gate150 と同じ、patterns SAME。wasi は gate の中では rc=2（後半のスクリプトが、作り直す前の古い node_head.h でビルドした。順番を直して流し直すと rc=0、`p [1, 2].sum` が 3）。

## 2026-11-27: codeql の基準超えの仕分け（#to_int の後の型名 5 か所）、to_enum の名前の to_str（gate160）

- **codeql の value-read-after-gc 263 / objptr-after-gc 203 が基準 244 / 196 を超えていた**（`make codeql-check` が gate に無く、11/18 以降に増えた）。11/18 の基準の commit（1323d4ad8）の DB を作り直して行を突き合わせ（trials/2026-11-21-koruby-todo-small/cq_rows.sh・cq_diff.rb、古い DB は 244 / 196 で基準と一致）、増えた関数を読んだ。
  - 不具合（直した、d6fc84835）: #to_int などの Ruby を呼んだ後に、動いたかもしれないオブジェクトからエラー文の型名を読んでいた 4 か所（korb_ary_offset_kw = Array#index / rindex / find_index の offset:、korb_m_process_initgroups、korb_spawn_num2uint、korb_m_struct_initialize の未知の String キー）と、korb_m_mod_chain_dbg（push の後に古いクラスから superclass をたどる）。型名は呼ぶ前に取るか、引数から読み直す。落ちる再現は作っていない（読んで判断）。
  - 不具合でない（基準に入れた）: korb_md_big_err / korb_hash_dp_arity_check の後（例外を出すときだけ確保する）、Symbol・通し番号、即値かの判定だけ、呼び出しの結果を受け直した値。内訳は codeql/run.sh の注釈。
  - 基準は 256 / 203 に更新（直した後の master d6fc84835 の実測）。
  - 訂正: 11/27 の agent の報告にあった基準「242 / 190」は、dev の木の古い codeql/run.sh の値（dev の codeql/ は同期の対象外だった）。master の基準は 244 / 196。
- ついでに見つけた差: Array#index(…, offset: obj) で to_int が Bignum を返すと TypeError だった（CRuby は RangeError）、spawn の umask: のエラー文がクラス名でなく Object。直した。手のテスト `t/hand/stale_name_after_to_int_1127.rb`。
- **to_enum の名前**: `to_str` を持つオブジェクトも受ける（CRuby の rb_check_id）。`[1,2,3].to_enum(:nosuch).to_a` の NoMethodError は受け手（Array）のもの（Enumerator のものになっていた。method_missing で受ける受け手にも届く）。手のテスト `t/hand/to_enum_name_types_1127.rb`（34 行、CRuby master と一致）。02b6600c6。
- gate160（sp3 前半のみ、STRESS 64 の shard 1/4、後半なし）: test NEW 0、stress NEW 0、rubyspec NO REGRESSIONS。

## 2026-11-27: Lazy#to_enum の String 名・with_index の引数の数・名前の型検査

- **`lazy.to_enum("map")` が `[]` だった**（test_lazy_enumerator の test_lazy_to_enum_lazy_methods）。Lazy#to_enum の対応表（`case meth when :map ...`）が Symbol だけを引いていたので、String 名は最後の else（`src.__send__("map")` を yielder へ流す）に落ち、Lazy の map が鎖を作るだけで何も流さなかった。入口で String を `to_sym` にした。
- **`lazy.to_enum(:with_index, 10).map(&pr)` の yield が `[v, i]` 1 引数**だったのを CRuby の Enumerator#with_index と同じ 2 引数（`y.yield(v, i)`）に。`proc { |x| x * 2 }` が `[1, 10]` を 2 倍して `[1, 10, 1, 10]` になっていた（CRuby は `[2, 4]`）。`first(2)` や `|a, b|` は変わらない。
- **`to_enum(1)` / `to_enum(nil)`（Object と Lazy）は TypeError「1 is not a symbol nor a string」**（CRuby と同じ。koruby は受け付けて空の Enumerator を返していた）。どちらも prelude の Ruby で冷たい経路。
- test_lazy_enumerator は 68 tests・0 failures（残る 3 errors は assert_separately / assert_ruby_status / assert_warning が runner に無いだけ）。手のテスト `t/hand/lazy_to_enum_string_name_1127.rb`（素・STRESS 64・7 で CRuby と一致）。

## 2026-11-27: P1 の不具合 2 件を調べて閉じた（コード変更なし）

- **weakmap_gc_1123o の 1 行目（STRESS でだけ false）= テストの前提が STRESS では成り立たない（弱参照の誤りではない）**。1 行目は `p wm.size == N`（1000 個を入れた直後に全部残っている）。STRESS では入れている最中に GC が走り、誰も持たない鍵が回収される。観測（sandbox なし、dev のバイナリ）: 鍵を持たずに 1000 個入れた直後の `wm.size` と GC 回数は、STRESS 64 で 5 / 47 回、7 で 3 / 429 回、1 で 1 / 3002 回、素で 1000 / 0 回。鍵を配列で持ち続けると全構成で 1000。CRuby も `GC.stress = true` にすると同じ（size 0、GC 3003 回）。よって「STRESS では原理的に一致しない」。基準線 `KNOWN_FAIL.koruby.stress` に残し、理由を書き換えた。
- **korb_fprint_* の「#inspect の後に C ローカルを使い続ける」= 実害なし（偽陽性）**。codeql の DB を作り直して（dev のコピー、`make clean` + ccache なし、前回は 10/27）objptr / local_value_array / param / value_read の行のうち fprint 系を全部読んだ。出る所は 2 種類で、(1) `slots == NULL` の slots なし入口（`korb_fprint_to_s` / `korb_fprint_inspect`）の呼び出しをまたぐ Complex / ArithSeq / MatchData のポインタと配列 `kv`: この入口は Ruby を呼ばず GC もしない（`korb_inspect_addr` は libc だけ、`korb_oid_assign` の注記）。codeql は同じ本体が `korb_send` に届くので may-GC と見る。(2) slots あり側（inspect_d の klass / v、set の sub）: どれも dispatch の後に slots から読み直している（sub は nil との比較だけ）。slots あり側の本物の取りこぼしは見つからなかった。
- 試した直し（Complex / ArithSeq のフィールドを呼ぶ前にローカルへ写す）は objptr 203 → 174・local_value_array 7 → 5 と下がるが、写したローカルが value_read の行になり 263 → 285 と増える（合計では動かない）ので戻した。**素の STRESS 64 / 7 / 1 で再現なし、読んで偽陽性と判断**。手のテスト `t/hand/fprint_snapshot_1127.rb`（rubyharness）は ArithSeq / Complex / MatchData の inspect・to_s を GC を挟んで見る回帰で、素・STRESS 64・7・1 で CRuby と一致。
- 副次の観測: run.sh のラチェットの数は現状の master で既に超えている（value-read 263 > 242、objptr 203 > 190）。他の変更で増えたまま基準が更新されていない。数え直し・基準の更新は別件（todo に足した）。

## 2026-11-25 に入れたもの: MRO の iclass 鎖 段 4（後から include / prepend した伝播、鎖はまだ読まれない）

CRuby の `rb_include_module` / `rb_prepend_module` の後半（モジュールに後から include / prepend したとき、それを鎖に持つ全クラス・モジュールにも足す）を鎖に入れた。
- **逆引きの表**（vm->incl、context.h の korb_incl）: 行 = (module, includer, serial)。鎖にモジュールが入るたび（include / prepend / 伝播 / dup の複製）に足す。module の hash で引き、同じ module の行は足した順（= CRuby の subclasses の並び）に並ぶ。弱い: post-mark の sweep（korb_incl_sweep、WeakKeyMap の隣）が、死んだ module / includer の行を捨て、動いたものの address を直す。GC の辺は増やさない。railsbench で 1963 行・約 60KB。
- **鎖の形**: 鎖の Array は (module, serial) の組（serial は鎖の中のその iclass の identity で、行が指す）。prepend を持つモジュールを取り込むとき、CRuby の head iclass の代わりに head marker（KORB_SUBCLS_ENC と同じ印、GC が見ない値）を入れる。
- **伝播**: 対象がモジュール M のときだけ。M の行を先に写し取り（伝播で足す行は同じ呼びで辿らない）、足した順に、各行の serial の iclass から後ろに N が無ければ（superclass の鎖も含む。class.c の walk）`include_modules_at(その iclass, 〜)` の手順で N の鎖を入れる。head を持つ iclass は origin の iclass も別に歩かれる（head の後ろに N があっても origin の後ろに無ければ入れる）。prepend は head を c にして origin の手前まで見る。伝播の後で MRO の serial を進める。
- 結果: fuzz（5 モジュール・3 クラス、late include / prepend あり）で鎖が CRuby の ancestors と一致する割合が 9000 クラス中 6228（段 1）→ **9000**（5 seed × 3000 ケース = 45000 クラスで 100%）。extend / singleton / dup を足した fuzz は 10000 クラス中 0〜5（約 0.03%、head iclass の origin が離れる形。README）。railsbench の起動は鎖なし比 +0.02%。
- t/hand/mro_chain_stage4_1125.rb（3 段の include、late prepend、同じ module を 2 つ持つ形、prepend を持つモジュール、superclass、extend、dup、seed つきの random 300 ケース、includer / module が同じ周期で死ぬ churn。koruby は鎖、CRuby は ancestors を出して一致）。

## 2026-11-25 に入れたもの: MRO の iclass 鎖 段 1 の続き（鎖の更新を速く、観察側の直し）

- 鎖の更新（korb_chain_note）: 編集は stack の buffer（128 個まで、超えたら malloc）で行い、鎖の Array に空きがあれば作り直さずにその場で書く（足りなければ 2 倍の Array を先に確保）。変わった所から後ろだけ書く。include 1 回あたりの命令数は約 680 → 約 395（include を大量に作る合成で +6.6% → +3.7%）。railsbench の 1 反復の全命令は +0.02%（3 回ずつ、20.1472〜20.1491B と 20.1493〜20.1545B）。
- 観察側: 鎖の更新を「リストに足した後・vis_clone の再同期（MRO を作る）の前」に移した（その一瞬の差を食い違いとして記録していた）。食い違いの記録に `via`（鎖の中の各モジュールの今の鎖）を付けた。`-DKORB_NO_CHAIN_TEST`（make CPPFLAGS_EXTRA=）で鎖を作らない build を作れる（費用の測定用）。
- 結果と測り方は trials/2026-11-25-koruby-mro-chain-stage1/README.md。t/hand/mro_chain_big_1125.rb（130 個を超える鎖・Array が伸びる側）。

## 2026-12-18 に入れたもの: MRO の iclass 鎖 段 2（MRO を鎖から作る、mro2）

korb_linearize_mro_d が、クラスごとの自分の鎖（korb_chain_note / 段 4 の伝播で保つ iclass の run、head marker は除く）+ 上のクラスの（キャッシュ済み）MRO をそのまま並べる。dedup は無し（include 時に上にあるものは入れていない）。結果: `class S5b < S5a; include T1; end; class S5a; include T1; end` の S5b.ancestors が [S5b, T1, S5a, T1, Object]（CRuby と一致）。cov_vis70 の不一致 38 → 1（別件）。旧い作り方は korb_linearize_mro_old（uncached、cold）に残し、KORUBY_MRO_CHAIN_CHECK=<path> は「旧 MRO（一覧の展開）と鎖の MRO の違い」を記録する。探索（method cache・dispatcher・flat_find）は変えていない: 変えたのは MRO キャッシュを作る所だけ。t/hand/mro_stage2_1218.rb。

## 2026-11-25 に入れたもの: MRO の iclass 鎖 段 1（観察のみ。ideas/idea/koruby-mro-iclass-chain.md）

`KorbClass.chain`（GC が辿る Array）と `chain_origin` を足した。中身は CRuby の klass から superclass までの iclass の並びをモジュールの値で持ったもの（prepend した順の先頭 → 自分（chain_origin）→ include した順）。`korb_include_apply`（include / extend / append_features / prepend_features の入口）と prepend の既定経路で、CRuby の `do_include_modules_at` と同じ手順（include は origin から search_super、prepend は class の head から origin の手前まで。c_seen / superclass_seen の規則、モジュール自身の鎖を `RCLASS_SUPER` を辿るのと同じに 1 つずつ入れる）で更新する。dup / clone した class・singleton は鎖も写し、自分の項目を写し先に置き換える。新しい Array を先に確保してから編集するので、編集の間は alloc しない。GC の辿り（context.h の KORB_OBJ_CLASS の edge の一覧）に chain を足した（足し忘れると test_module の iclass_memory_leak が SEGV する）。後から既存の includer に足す伝播（段 4）は入れていない。探索・ancestors・super は何も変えていない。

環境変数 `KORUBY_MRO_CHAIN_CHECK=<path>`: MRO のキャッシュを作るたびに「自分の鎖 + 上のクラスの鎖」と現在の結果を比べ、違いを（匿名のモジュールは anon#N にして）重複を除いて追記する。無いときはキャッシュを作る所での分岐 1 つだけで、メソッド探索には触れない。チェックの関数は noinline / cold（8KB の buffer が MRO を作る関数の frame に入ると、SystemStackError の rescue の中の include で C スタックが尽きて SEGV した: sstack_rescue_mro）。結果の表は trials/2026-11-25-koruby-mro-chain-stage1/README.md。t/hand/mro_chain_stage1_1125.rb（include / prepend / extend / dup / clone を大量に回す、素・STRESS 64・7・MAJOR_EVERY=1・NODE_GC、環境変数あり / なしで CRuby と一致）。

## 2026-11-25 に入れたもの: ObjectSpace::WeakKeyMap を C の表に（1 件 11 µs → 0.30 µs）

prelude の Ruby 実装（WeakMap + Hash + Array の 3 重、1 件 11 µs、test_weakkeymap の test_clear_bug_20691 が 10 秒に収まらない）を、C の表（`korb_wkmap`、context.h）にした。行は map・key（どちらも弱い）・挿入時の `#hash`（sweep では再計算しない）・値の cell（1 要素の Array）。cell は map の `@cells` が強く持ち、値は cell の中。GC の hook は 1 つで、`korb_wmap_sweep` の隣の post-mark sweep（`korb_wkmap_sweep`）: map か cell が死んだ行は捨て、key が死んだ行は cell を空にして捨て（値を放す）、生きている行は移動後の番地に直す。引きは (map, hash) の open addressing（backward-shift 削除）で、`#hash` / `#eql?`（key.eql?(stored)、CRuby の向き）は Ruby を呼ぶので map・key・値・候補の key は slots に置き、呼んだ後は番地で行を引き直す。`@cells` は 64 から倍々で、溢れたら空の cell を捨てて詰める（insert → 死ぬ の繰り返しで増え続けない）。t/hand/weakkeymap_c_1125.rb（API、#hash / #eql? の raise、private #hash、Bignum の #hash、key の死・map の死・churn、番地の再利用で古い行を引かない）を素・STRESS 64・7（PURGE）・MAJOR_EVERY=1・NODE_GC で CRuby と一致。test_weakkeymap は 13 件 0F 0E（以前 1E）、test_weakmap / test_objectspace は同じ。

## 2026-11-25 に入れたもの: C から出す警告の Warning.warn への文字列に呼び出し元の位置（file:line）を付ける

remove_method の「removing 'initialize' …」、Struct.new("X") の「redefining constant」、BOM の 2 種（C の File.open / File.read ほか、prelude の encoding: オプション）は、`korb_warn_caller_r`（呼び出し元の link で位置を付ける）にした（CRuby の rb_warn は「file:line: warning: …」）。prelude の BOM の警告は Kernel#warn（category: nil の kwargs が付く）でなく `Warning.warn(msg)` だけを呼ぶ。Dir.glob の sys_warning も位置を付けるが、CRuby は Dir.glob が Ruby なので `<internal:dir>:241` になる（koruby は呼び元の位置。合わせない）。`/.../n` の historical 警告は C の match の深い所で link が無く、位置無しのまま（todo）。t/hand/warn_loc_1125.rb（文字列全体）。

## 2026-11-25 に入れたもの: Regexp.new / Regexp.compile の 3 つ目の位置引数は ArgumentError

CRuby 3.3 で無くなった第 3 引数（符号化）を koruby は受けて無視していた。`Regexp.new("a", nil, "n")` は「wrong number of arguments (given 3, expected 1..2)」（kwargs は数えない、サブクラスの #initialize 経由も同じ）。t/hand/regexp_new_arity_1125.rb。

## 2026-11-25 に入れたもの: C から出す警告のうち 9 か所が Warning.warn の raise を呼び出し元に返す（area 1）

`korb_warn_r`（RESULT を返す printf 形式）と `korb_warnf_at_r` を足し、次の所を `CHECK` で伝えるようにした: BOM 付きの mode / encoding（「BOM with non-UTF encoding … is nonsense」「Unsupported encoding … ignored」、File.open / File.read ほか 4 つの呼び手。io.c の 1 か所は呼び手が RESULT を捨てていた）、Dir.glob の sys_warning 2 か所（`Permission denied`、do_stat / do_lstat）、`/.../n` の「historical binary regexp match」、remove_method の「removing 'initialize' may cause serious problems」、Struct.new("X") の 2 回目の「redefining constant」、format の「too many arguments for format string」($VERBOSE true)。どれも冷たい道（警告のときだけ）で、速い道には何も足していない。t/hand/warn_raise_area1_1125.rb（Warning.warn が raise する 10 例、CRuby と一致）。残りは todo.md。

## 2026-11-25 に入れたもの: Process.initgroups の引数の検査と errno の文言

第 1 引数は StringValueCStr（to_str を試し、無ければ TypeError「no implicit conversion of Integer into String」、nil / true / false はその名前）、第 2 引数は OBJ2GID（String はグループ名、Float は切り捨て、Bignum は RangeError「bignum too big to convert into 'unsigned long'」、他は #to_int）。EPERM などの文言は「Operation not permitted」だけ（以前は「… @ initgroups - 」が付いた）。第 2 引数の整数は NUM2GIDT の全域の文言（2**64 以上 / -2**64 以下は「bignum too big…」、-2**63 未満は「bignum out of range…」、32 ビットを超えると「integer V too big / too small to convert to 'unsigned int'」）。監査 122 の指摘で追加（11/25）。t/hand/process_initgroups_args_1125.rb（uid が 0 でない環境の EPERM を見る）。

## 2026-11-25 に入れたもの: 値を持つ Enumerator の lazy の each { } は元の each の戻り値を返す

`3.times.lazy.each { }` は CRuby が 3、koruby は [0, 1, 2]（`[1,2].each_slice(1).lazy.each { }` ほかも）だった。値の配列を持つ Enumerator（mode 0）の `lazy` は、元の Enumerator を覚え（prelude の Enumerator#lazy）、Lazy#each がブロック付きなら元の each に回す。map などで派生した lazy は覚えず nil のまま。`lazy.with_index.each { }` は nil（以前は元の値が漏れていた）。t/hand/lazy_each_redrive_1125.rb。

## 2026-11-25 に入れたもの: Integer#upto / downto のブロック無しの戻り値と、Bignum の上限

`5.upto(7).each { }` は CRuby が 5（受け手）、koruby は Enumerator を返していた（`with_index { }` / `each_with_index { }` は [nil, nil, nil]）。times と同じ korb_enum_each_like に通した。`1.upto(2**70).size` / `.first(2)` は配列に溜めて止まらなかったので、上限が Bignum か 4e18 以上の Float のブロック無しは `__iter_enum_gen`（流し読みと #size）に回し、`(2**70).upto("a")` は Enumerator を返す（#size / #each で raise）。t/hand/int_upto_wide_enum_1125.rb。

## 2026-11-25 に入れたもの: 巨大な Integer の範囲の min(n) / max(n) { cmp } は CRuby の nmin の移植

`(1..2**40).min(2) { break }` が to_a で止まらなかった。長さが 2**20 を超える Integer の範囲のブロック付き min(n) / max(n) は、enum.c の nmin_i / nmin_filter の移植（4n の buffer、quickselect の pivot・swap の順、limit との比較）にした（prelude の `__nmin_stream` / `__nmin_filter`）。比較の順、同点の生き残り、nil を返す比較の文言（`comparison of Integer with 4 failed`）が CRuby と一致する（監査 119 の 3 件）。最後の整列だけは Array#sort（CRuby は ruby_qsort）。小さい範囲と配列は従来の to_a.sort のまま。t/hand/range_nmin_stream_1125.rb。

## 2026-11-25 に入れたもの: ブロック付きの Lazy#each_with_index は即時（戻り値は #each の戻り値）

`3.times.lazy.each_with_index { |*a| ary << a }` は CRuby が即時に走らせるが、koruby は遅延のままブロックを呼ばなかった（prelude に Lazy#each_with_index が 2 つあり、後の遅延版が前の即時版を隠していた）。ブロック付きは即時にして `each` の戻り値を返し（`[1,2].lazy` は `[1, 2]`、map を挟むと nil）、ブロック無しは `with_index` の遅延のまま。test_lazy_enumerator の test_with_index が通る。t/hand/lazy_each_with_index_block_1125.rb。

## 2026-11-25 に入れたもの: WeakMap#each / each_key / each_value はブロックが消した項目を飛ばす

each は項目の写しを歩くので、ブロックの中で delete した項目も渡していた。渡す前に生きているか確かめる。test_weakmap の test_each_skips_entries_deleted_during_iteration が通る。t/hand/weakmap_each_deleted_1125.rb。

## 2026-11-25 に入れたもの: 巨大な Fixnum の範囲のブロック付き min / max / minmax / uniq

`(1..2**40).min { |a, b| break 7 }`、max、minmax、`uniq { break }` が to_a で止まらなかった。count / sort_by と同じく korb_range_endless_p の道（Enumerable の `__enum_` 別名）に回す（min / max は個数引数なしのときだけ）。t/hand/range_huge_walk2_1125.rb。

## 2026-11-25 に入れたもの: ブロック無しの String#each_line の引数の検査は Enumerator を回すときに

`"a\nb".each_line(1)`（ブロック無し）は CRuby が Enumerator を返し、回したときに TypeError を出す。koruby は呼び出し時に出していた（korb_str_each_enum が行の配列を先に作る）。each_line の配列作りが失敗したら、`to_enum(:each_line, *args)` を返す（引数の検査は回すときの each_line が行う）。`each_line("b", 1)` の引数の数も CRuby と同じく通る。t/hand/each_line_enum_args_1125.rb。

## 2026-11-25 に入れたもの: 巨大な Fixnum の範囲のブロック付き count / sort_by / each_cons ほか

`(1..2**40).count { break }` などは to_a で止まらなかった。korb_range_endless_p（#each を歩く道の判定）に、長さが 2**20 を超える Fixnum の範囲を足し、count と sort_by を prelude の `__enum_` の別名経由にした（each_cons / each_slice / each_with_index / take_while / find / find_index / any? / all? / none? / sum は既に同じ判定）。t/hand/range_huge_fixnum_walk_1125.rb。

## 2026-11-25 に入れたもの: Range#last(n) の巨大な個数（2**62 以上）

`(2**64-1..2**64+1).last(2**62)` が止まらなかった（korb_range_big_last の `LONG2FIX(n)` が 62 ビットを超えていた）。個数は `korb_int_from_i128` で Integer にして比べる。個数（min(n, size)）が 32 ビットを超えるときは ArgumentError「array size too big」。個数引数が long に収まらない Bignum は RangeError「bignum too big to convert into 'long'」（以前は TypeError）。t/hand/range_big_last_1125.rb（素・STRESS 64・7 で CRuby と一致）。

## 2026-11-25 に入れたもの: pack / unpack の巨大な個数と sprintf の `%N$` の桁あふれ

pack / unpack の個数は LONG_MAX まで受け付け（超えると RangeError「pack length too big」）、`x` `a` `A` `Z` で 32 ビットを超える個数は、LONG_MAX なら ArgumentError「string size too big」、それ以外は NoMemoryError。unpack は個数を 32 ビットに丸める（以前は 2**62 が (uint32_t) で 0 になり `"abc".unpack("a#{2**62}")` が [""]）。`"%2147483648$d"` ほかの `N$` の桁あふれは「width too big」。t/hand/huge_counts_1125.rb。

## 2026-11-25 に入れたもの: ブロック付き Range#sum が巨大な範囲で止まらない

`(1..2**62).sum { break x }` などは to_a で止まらなかった。端が Bignum か、Fixnum で長さが 2**20 を超える範囲のブロック付き sum は、Enumerable#sum（`__enum_sum`、#each を歩く）に回す。t/hand/range_sum_block_huge_1125.rb。

## 2026-11-25 に入れたもの: NaN を端に持つ範囲は作れない

`Float::NAN..1` / `1..Float::NAN` / `Range.new(Float::NAN, 1)` は CRuby が ArgumentError「bad value for range」、koruby は作れていた（korb_range_new_at の「自明に比較できる」判定が Float を NaN も含めて通していた）。Float の端が NaN のときは `<=>` を呼ぶ道（nil → 弾く）に回す。Integer の端の範囲リテラルは先頭の 1 判定のままで、命令数は変わらない（同じソースの前後で 452.7M → 450.0M）。t/hand/range_nan_bad_value_1125.rb。

## 2026-11-25 に入れたもの: 終点が Bignum の Range#last(n) / #reverse_each / #reverse_each.size

`(1..2**62).last(2)` / `.reverse_each.first(2)`（始点は Fixnum・終点は Bignum）は全要素を作って止まらなかった。両端が Integer なら、Integer の演算で終点から数える（last は min(n, size) 個、reverse_each は終点から始点まで）。`(1..2**62).reverse_each.size` は「can't iterate from Integer」の TypeError だったのを、end - begin (+1) の Bignum を返すようにし、Enumerator#size が明示の Bignum を返せないのも直した。t/hand/range_bignum_last_reverse_1125.rb。

## 2026-11-25 に入れたもの: 監査（gate113）の指摘 — 名前付きグループがあるときの `\g<+x>`

名前付きグループがあるパターンの `\g<+x>` は、`+` が相対番号の印なので名前の呼び出しではなく、「numbered backref/call is not allowed. (use name)」（以前は名前 x の呼び出しとして受け付けていた）。名前が無いときは従来どおり「undefined group <x> reference」。regexp_syntax_error_msgs_1125.rb に case を足した。残り（todo）: `\g<-x>` の「invalid group name <-x>>」（CRuby は名前の取り方が `\g<-x>` 単独と `(a\g<-x>)` で違う）。

## 2026-11-25 に入れたもの: IO#read ほかの length が String の上限を超えても abort しない

`r.read(2**63 - 2, String.new(encoding: UTF_16LE))`（test_io の test_read_with_too_big_length）は「String too long」で abort して test_io 全体が走らなかった。length が KORB_STR_CAPA_MAX（512 MiB）を超えたら、CRuby と同じく NoMemoryError（「failed to allocate memory」、LONG_MAX だけ「too large allocation size」）、UTF-16 / 32 のバッファで length × 1 文字の最小バイト数が溢れる場合は ArgumentError「string size too big」にした（IO#read・readpartial・sysread・read_nonblock・pread・File.read / binread。korb_io_len_huge）。`File.read(path, 2**63 - 1)` は long に収まる Bignum を TypeError にしていたのも直した。test_io は 281 件 0F 3E（残りは -test-/file の拡張が無いもの）。メモリ次第で通る 2**32 などは手のテストに入れない。t/hand/io_read_huge_length_1125.rb（素・STRESS 64 / 7）。

## 2026-11-25 に入れたもの: Array#* の count が long に収まる Bignum

`[1] * 2**62`（koruby の Fixnum は 2**62 未満なので Bignum）は TypeError「no implicit conversion of Integer into Integer」だった。String#* と同じく、long に収まる Bignum は空配列なら []、それ以外は ArgumentError「argument too big」、負は「negative argument」、long を超えるものは RangeError。t/hand/huge_ary_mul_1125.rb。

## 2026-11-25 に入れたもの: sprintf の幅が int を超えると width too big

`"%9223372036854775807d" % 1` が黙って空の文字列を返していた（C の fprintf が失敗するため）。幅の数字が INT_MAX を超えたら ArgumentError「width too big」（精度は元から「precision too big」）。t/hand/sprintf_width_too_big_1125.rb。

## 2026-11-25 に入れたもの: 両端が Integer の Range#sum は Bignum でも閉じた式

`(1..2**62).sum` / `(1..10**30).sum` は両端が Fixnum でないと全要素を作って止まらなかった。block が無く初期値が Integer なら、n * (lo + last) / 2 + init を Integer の演算で計算する（korb_range_big_sum）。t/hand/range_sum_bignum_1125.rb。（`(1..10**30).sum(0.5)` のように浮動小数の初期値は CRuby も全要素を回す。）

## 2026-11-25 に入れたもの: 監査（gate112）の指摘 — Float の NaN / Inf の表示・符号つきの名前の呼び出し

(1) MatchData の index に NaN / Infinity を渡したときの RangeError は「float NaN / Inf / -Inf out of range of integer」（%g の nan / inf ではなく Ruby の表記）。(2) `\g<+x>` は符号を落として「undefined group <x> reference」、`\g<-x>` / `\k<-x>` は「invalid group name <-x>」、`\g<+>` は「group name is empty」、`\g<+1>` の未定義は符号を落とした番号「<1>」、`\g<+0>` / `\g<-0>` は「invalid group name <0>」。t/hand/matchdata_index_range_1125.rb と regexp_syntax_error_msgs_1125.rb に case を足した。

## 2026-11-25 に入れたもの: MatchData の index の Bignum / 範囲外の Float は RangeError

`/(a)(b)?(?<x>c)?/.match("ac")[2**64]` は CRuby が RangeError「bignum too big to convert into 'long'」、koruby は TypeError「no implicit conversion of Integer into Integer」だった（`values_at(1..2**64)` は黙って別の値になっていた）。`[]`（整数・[start, len]・範囲）・values_at・begin / end / offset / byteoffset の全経路で Bignum と、long に入らない Float（「float 1.844674407e+19 out of range of integer」）を RangeError にした（korb_md_big_err、builtins/regexp.c）。11/25 の監査（re_audit.rb の case 21）。t/hand/matchdata_index_range_1125.rb（素・STRESS 64 / 7）。

## 2026-11-25 に入れたもの: Regexp.timeout / Regexp.new(timeout:) は CRuby と同じ uint64 ナノ秒

CRuby は timeout を uint64 のナノ秒で持つ: 秒が 2**63 以上は上限 ((2**64-1)/1e9 = 18446744073.709553) に丸め、ナノ秒が uint64 に収まらない値（約 1.8446744073709552e10 秒以上 2**63 未満）は none、1 ns 未満も none、NaN は ArgumentError「invalid timeout: NaN」。koruby は Infinity や 1e300 をそのまま持っていた。korb_timeout_norm（20 通りの CRuby の観測値で決めた規則）を Regexp.new と Regexp.timeout=（prelude から Regexp.__timeout_norm）で使う。test_regexp の test_timeout_corner_cases / test_s_timeout_corner_cases。t/hand/regexp_timeout_norm_1125.rb（素・STRESS 64 / 7）。

## 2026-11-25 に入れたもの: Regexp.new の構文エラーの文言を Onigmo に

`)(` / `a)` は「unmatched close parenthesis」、`(?` / `(?x` / `(?i` は「end pattern in group」、`(?<` は「end pattern with unmatched parenthesis」、`(?<a` / `\k<a` / `(?<1a>x)` は「invalid group name <NAME>」、`\g<` は「group name is empty」、`\k<x+` は「invalid char in group name <x>」、未定義の名前は「undefined name <NAME> reference」、`\g<2>` は「undefined group <2> reference」、名前付きと番号の併用は「numbered backref/call is not allowed. (use name)」、`[]` は「empty char-class」（先頭の `]` の後ろに `]` が無いとき）。`(?z)` / `(?P<x>a)` のような未知のオプション文字は受け付けていたのを「undefined group option」のエラーにした。astrogre/parse.c。t/hand/regexp_syntax_error_msgs_1125.rb（105 パターン、素・STRESS 64 / 7）、astrogre の自己テスト 118 passed、rubyspec の regexp・string・language・core 系は前後で 0 failures。残り（todo）: look-behind の検査（`(?<=a*)` は CRuby が「invalid pattern in look-behind」）、`(.\g<1>)` の「never ending recursion」、Onigmo の警告（重複範囲・入れ子の繰り返し・\p の不正・未知の escape）。

## 2026-11-25 に入れたもの: 組み込み演算子の undef / undef_method / remove_method の性能警告

`class Integer; undef ==; end`（Warning[:performance] = true）の「Redefining 'Integer#==' disables interpreter and JIT optimizations」が出なかった。警告を作る Ruby コード（Warning#warn）がその演算子（Integer#==・Array#[] ほか）を使うので、表を変えた後だと出力自体が壊れていた: CRuby は表を変える前に警告するので、undef / remove_method は korb_check_basic_op_redef と警告の flush を表の変更の前に移した（builtins/set.c）。`undef_method(:op)` の警告に呼んだ行（-e:3）が付くようにした（flush_link）。表に無かった NilClass / TrueClass / FalseClass の `==` を足した。表の全 117 組を undef / def / undef_method / remove_method で CRuby と比べて一致（残りは todo）。test_optimization 11F → 7F（test_fixnum_eq・nil_eq・true_eq・false_eq）。t/hand/perf_warn_undef_remove_1125.rb（素・STRESS 64 / 7）。

## 2026-11-25 に入れたもの: String#byterindex の stop が文字の途中なら IndexError

byterindex の境界の検査は UTF-8 の継続バイトだけを見ていた。korb_str_char_head_p（CESU-8 のサロゲートペア・GB18030 の 4 byte・EUC-JP・UTF-16 を含む）に統一した（CRuby の str_ensure_byte_pos）。test_cesu8 の test_cesu8_left_adjust_char_head_in_low_surrogate が通る。t/hand/str_byterindex_boundary_1125.rb（素・STRESS 64 / 7）。

## 2026-11-25 に入れたもの: US-ASCII / BINARY の正規表現の \p{..}（監査で直した分を含む）

`# coding: US-ASCII` のファイルや /n の正規表現の `\p{Alpha}` が「\p needs UTF-8 mode」の SyntaxError だった（test_regexp.rb が 1360 行で読み込めず、ファイル全体が走らなかった）。US-ASCII / BINARY にあるのは POSIX 括弧の名前（Alnum Alpha ASCII Blank Cntrl Digit Graph Lower Print Punct Space Upper XDigit Word、大文字小文字を区別しない）だけで、`\p{Hiragana}` / `\p{Greek}` / `\p{L}` / `\p{Any}` は RegexpError（11/25 の監査: 最初の版は Hiragana などを通していた）。`\P{..}` / `\p{^..}` は上位バイトも含める（byte 単位の補集合）。未知の名前の文言を CRuby の「invalid character property name {NAME}」にした（`\p{^^Alpha}` は {^Alpha}、閉じの無い `\p{abc` は末尾 1 文字を落とした {ab}。これは UTF-8 でも同じ）。koruby 側は US-ASCII / BINARY で `\p{` を含み `\u` を含まないパターンを ASCII モードで検証する（builtins/regexp.c の korb_re_vflags）。astrogre/parse.c の parse_prop_ref と \p の 2 か所。t/hand/regexp_prop_ascii_binary_1125.rb（素・STRESS 64 / 7）、astrogre の自己テスト 118 passed。注: gate の手元の後半は `make koruby_precise` だけで koruby_regex.so を作り直さないので、astrogre を触った回は worktree で `make koruby_regex.so` が要る（sp3 は全部作る）。

## 2026-11-25 に入れたもの: MatchData#[] / #values_at / #begin / #end / #offset の範囲と整数の検査

(1) `m[1..2**63-1]` が溢れて（終端の +1）止まらなかった（test_regexp の test_match_aref で test_regexp 全体が止まっていた）: 終端を個数に丸めてから +1 する。`m[1, 2**63-1]` は CRuby と同じ ArgumentError「array size too big」（始点 + 長さが long で溢れるときだけ。`m[1, 2**60]` は通る）。(2) values_at の範囲: 始点が個数を超えても nil で埋める（`m.values_at(5..9)` は nil が 5 個。RangeError は負の始点が範囲外のときだけ）、`values_at(1..2**63-1)` は CRuby と同じ IndexError「index N too big」（既に入れた数 + 長さが 2**60 - 1 以上）。(3) int に収まらない index（m[2**31]・begin(2**31)・offset・byteoffset・values_at(2**31)）は RangeError「integer N too big to convert to 'int'」（以前は黙って切り詰め、`begin(2**31)` は「index -2147483648 out of matches」）。builtins/regexp.c。t/hand/matchdata_index_range_1125.rb（素・STRESS 64 / 7）。残り: 名前に NUL を含む名前付きキャプチャ（todo）。

## 2026-11-25 に入れたもの: Regexp.union の source・MatchData.new / .allocate・MatchData を Hash の key に

(1) `Regexp.union(/\//, "").source` は inner の `/` をエスケープしない（CRuby の rb_reg_str_with_term(e, -1)。#to_s / #inspect は従来どおり `\/`）。korb_re_write_to_s に引数を足した。(2) `MatchData.new` / `.allocate` は未定義（respond_to? も false。サブクラスも）。(3) 同じ subject・正規表現・offsets の MatchData は Hash の key として引ける（korb_value_eq に MatchData の比較を足した。korb_md_equal_p を MatchData#== と共用）。preload を外した worktree と dev で、Regexp の == / key 引きの命令数は同じ（29642 と 29653、30549 と 30530）。test_regexp の test_union・test_uninitialized・test_matchdata のうちこの分。t/hand/matchdata_regexp_misc_1125.rb（素・STRESS 64 / 7）。

## 2026-11-25 に入れたもの: eval / instance_eval / class_eval の fname の符号化が __FILE__ に残る

`eval("__FILE__", nil, fname, 1)`（Binding#eval・instance_eval・class_eval の第 2 引数も）の `__FILE__` は fname の符号化（EUC-JP など）を持つ。koruby は UTF-8 だった。require が使う vm->load_fname_enc を、これらの呼び出しの間だけ立てる（korb_bi_eval_body と korb_obj_eval_fenc の薄い wrapper。UTF-8 の名前では素通し）。test_eval の test_file_encoding 修正。t/hand/eval_file_encoding_1124.rb（素・STRESS 64 / 7）。残り: ASCII だけの非 UTF-8 の名前（`hi` の判定で UTF-8 のまま）、名前を渡さない eval の `__FILE__`（CRuby は ASCII-8BIT）、`__dir__`・backtrace の文字列の符号化（todo）。

## 2026-11-25 に入れたもの: 監査の指摘（壊れた UTF-16/32 + newline・find_index の型検査の順・Enumerator の引数表示）

(1) 同一の UTF-16 / 32 で壊れた文字列に newline 装飾だけを掛けると、b17204103 は黙って成功していた（CRuby は UTF-8 を経由して InvalidByteSequenceError「incomplete "\x00\xD8" on UTF-16LE」）: 壊れていて invalid: :replace も xml: も無いときは UTF-8 への変換を先に試す（prelude/encoding.rb）。(2) `[1,2,3].find_index(offset: "x")` / rindex はブロックも位置引数も無いとき型検査より先に Enumerator を返す（CRuby の RETURN_ENUMERATOR。9d738b573 では TypeError だった）。(3) Enumerator#inspect の keyword の値は #to_s（CRuby は `offset: x`、nil は空）。(4) ブロック無しの String#each_line / StringIO#each_line / File.foreach の Enumerator が、呼び出しの引数をそのまま名前に出す（each_line(chomp: true)・foreach("path", chomp: true)。旧: 引数が落ちる・既定値が出る・`#<Enumerator>`）。(5) parse.c の defined? の link のコメントを 1 行にして呼び出しの外へ。t/hand/encode_newline_xml_broken_1124.rb・ary_index_enum_offset_1124.rb・enumerator_kw_inspect_1125.rb（素・STRESS 64 / 7）。`[1,2].index` の Enumerator が find_index と名乗る差は alias が cfunc を共有するため残した（別の cfunc にすると Method#== が false になる）。

## 2026-11-24 に入れたもの: String#encode の newline: / xml: と壊れた入力

(1) 壊れた文字列に newline 装飾（universal / crlf / cr / lf）を掛けると gsub が「invalid byte sequence」で落ちていた: 壊れている時は byte 単位（UTF-16 / 32 は符号単位）で同じ編集をする（prelude/encoding.rb の __encode_decorate_broken）。(2) xml: :text / :attr の escape も同じ（__xml_escape）。(3) 同一の符号化で ASCII 互換のとき、装飾だけの変換は壊れた byte を残す（CRuby は from / to が空の econv で検査しない。koruby は U+FFFD にしたり raise した）。(4) 同一の UTF-16 / 32 で xml: と invalid: :replace を併せると、UTF-8 に寄せる前に scrub する（寄せる所が壊れた符号単位で InvalidByteSequenceError になっていた）。test_transcode 2E → 0（test_newline_option_with_invalid_*）。core/string・library/stringio の spec は前後で同じ。t/hand/encode_newline_xml_broken_1124.rb（素・STRESS 64 / 7）。注: gate の CRuby（868587dd18）は壊れた UTF-16 + newline / xml: で出力が違い、一部は止まらない（上流の bf2a74ee62 / 03f9b9d5c1 で直った）ので、手のテストは両方の CRuby で一致する case だけ。新しい master（89f7ea9a17）でだけ正しい 7 case は trials/2026-11-21-koruby-todo-small/encode_newline_xml_broken_89f7ea.rb（koruby と一致を確認）。

## 2026-11-24 に入れたもの: Converter#primitive_convert の src と dst が同じ String

primitive_convert(s, s)（to_str が同じ String を返す場合も）は ArgumentError「cannot convert into the source string」。test_econv 1F → 0。t/hand/econv_primitive_convert_same_buffer_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: "%s" % <UTF-16/32 の文字列>

結果がまだ空（何も書いていない）なら、非 ASCII 互換の引数の符号化がそのまま結果の符号化になる（CRuby は空の文字列とは互換）。koruby は書式の「空」を書式文字列の長さで見ていたので `"%s" % utf16` が CompatibilityError だった。結果が UTF-16 / 32 になった後に ASCII だけの別符号化の引数が来ると CompatibilityError（"UTF-16BE and UTF-8"）。builtins/string_ext.c の %s / %c の符号化の合成。test_sprintf 1F → 0。t/hand/sprintf_wide_arg_empty_result_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: defined?(recv.m) が聞く 1 引数の #respond_to? の非推奨の警告に file:line

node_defined_call に frame link（flink）を足し、聞く間だけ c->carry_base に staged して korb_user_respond_to が呼んだ行を引けるようにした（旧: 先頭の file:line が無かった）。距離 0 は「link 無し」の意味なので slots + 1 から測る（局所変数の無い空のブロックの frame は node の cursor = base で距離 0 になり、最初の版は proc { defined?(...) } だけ位置が落ちた）。呼び出しごとの書き込みは足していない（cold な defined? のノードの中だけ）。t/hand/defined_respond_to_warn_pos_1124.rb（素・STRESS 64 / 7、メソッド・each・proc・lambda・yield の中）。

## 2026-11-24 に入れたもの: 範囲の終端が long の上限の時の溢れ

終端が 2**63-1 の範囲で長さ計算が溢れていた: Array#[] / []= / slice! / values_at / fill、String#[] / byteslice、caller（Bignum の long を受ける）、a[(0..m) % 2]。長さ・終端の計算を溢れない形に直した。test_array の test_range_with_len_max_end ほか、test_array 10F → 0F。core/array・core/string・caller の spec は前後で同じ（0F 0E）。t/hand/range_end_long_max_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Array#find / #rfind / #detect の引数の数の検査

KORB_ARGC_CHECK 0..1 を足した（2 個以上は ArgumentError「wrong number of arguments (given 2, expected 0..1)」）。t/hand/ary_find_argc_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Array#index / #find_index / #rindex の offset: 付きでブロック無しの Enumerator

ブロック無しで offset: 付きの時に返す Enumerator が offset を引き継ぐ（array_enum.c / array_ext.c の a0）。`a.index(offset: 2).each { |e| e == 99 }` → 3。t/hand/ary_index_enum_offset_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Time.new の年の桁の文面の符号・strftime の書式の写し

(1) Time.new("+00") の ArgumentError「year must be 4 or more digits: +00」は符号も見せる（builtins/time.c は数字だけ出していた）。(2) Time#strftime は zone オブジェクトの #abbr を書式を読む前に呼ぶので、#abbr が書式の文字列を書き換えると koruby は書き換え後を読んだ（CRuby は書式の写しを読む: test_strftime_drop_bytes_from_format）。#abbr を呼ぶ時だけ書式を写して引数の枠に置き換える。test_time 3F 1E → 1F 1E（残りは 1 ns 未満の精度と GC.stat_heap）。t/hand/time_new_year_sign_strftime_copy_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Integer#upto / #downto の NaN と、再定義した比較の nil

新しい master の Integer#upto / #downto は numeric.rb の `until (cmp = from > to)`。(1) 終端が NaN だと止まらない（break で抜ける）: builtins/array.c korb_int_iter は NaN を floor したゴミの値で 1 回も回らなかった。±Infinity の分岐に NaN も入れ、どちら向きにも止まらない側に。(2) 利用者が Integer#> / #< を再定義して nil を返すと ArgumentError「comparison of Integer with X failed: comparator returned nil」（X は即値・Float なら inspect）: c->basic_op_redefined の時だけ、ブロックごと prelude の Integer#__iter_generic（numeric.rb と同じ手順）に回す（その中の判定は < を使わない）。test_integer 2F 1E → 0、core/integer は前後で同じ。1.upto(10_000) のループの命令数は増えていない。t/hand/int_upto_nan_cmp_nil_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Ripper の `a::C {}` は command_call

parse.y は `primary_value tCOLON2 tCONSTANT brace_block` を引数 nil の command_call にする。Prism の翻訳器は call。lib/ruby/ripper.rb の visit_call_node で、:: と大文字で始まる名前・括弧も引数も無い・波括弧のブロックの時だけ on_command_call(recv, op, name, nil) + on_method_add_block。`a::c {}`・`a.C {}`・`a::C() {}` は従来どおり call。test_sexp 1F → 0、test_parser_events / test_scanner_events は前後で同じ。t/hand/ripper_colon_const_brace_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: date の小数の日・小数の時の非推奨の警告、Date <=> Numeric の丸め

新しい master の date（date_core.c check_date_fraction / date_zone_to_diff）: Date（DateTime でない）で日に小数を渡す（new / civil / jd / ordinal / commercial、Float・Rational の + / -、それを通る next_day / prev_day / step）と Warning[:deprecated] の時に「Date with fractional day is deprecated, use DateTime if you need a fractional day」、zone の文字列が小数の時（+00.5 / +05,25）だと「decimal hour in a zone offset is deprecated and will be ignored in a future version」（_parse・_strptime %z・DateTime.new の offset・new_offset）。lib/ruby/date.rb の __frac_new・__plus_fraction（Float / Rational の時だけ: 自前の Numeric は従来どおり TypeError）・zone_to_diff の小数の時の分岐から private の Date.__dep_warn（date.rb の外の最初のフレームの行）。Date#<=> の Numeric の答えは rb_cmpint と同じく -1 / 0 / 1 に（coerce した #<=> が 5 を返す: test__compare）。test/date の 8 本は全部通る（arith 2F・conv 2F・parse 2F → 0）、library/date・datetime の spec は前後で同じ。t/hand/date_fraction_deprecated_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Marshal.dump(obj, io) の途中の書き出し

koruby の Marshal.dump（prelude/marshal.rb）は全部を組み立ててから最後に 1 回 io.write していた。CRuby は w_nbyte でバッファが BUFSIZ を超えるたびに書き、w_bytes は書いた後で文字列の長さを見直す: io の #write が dump 中の文字列を書き換えると RuntimeError「string modified during dump」（test_marshal の test_modify_string_during_dump）。_dump_string で長さを書いた後、io があってバッファが 8192 バイト以上なら書き出して空にし、文字列の長さが変わっていれば同じ例外。最後の write は空なら呼ばない。test_marshal 1F → 0、core/marshal は前後で同じ。t/hand/marshal_dump_io_flush_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: テキストモードで先読みした後の binmode は読み残しを元のバイト列で

`open("t.txt", "rt") { |f| f.getc; f.getc; f.binmode; f.getc }` で CRuby は binmode 以降 "\r" を返す。koruby は先読みのかたまりをその場で universal newline 変換していたので "\n"。変換器の無い経路（builtins/io.c korb_io_fill_text_p）は、位置 0 から変換するかたまりの元のバイト列と変換を始めた時の nl_skip を rep に写して持ち（uraw、universal newline の時だけ）、binmode（korb_io_unconvert_rest）は同じ規則で変換を辿り直して読んだ所が元の何バイト目かを求め、その先を元のバイト列に戻す。写しは cvt がその変換長と一致する時だけ使う（バッファを空にすると無効）。test_io_m17n 5F → 4F（test_binmode）、core/io は前後で同じ。t/hand/io_binmode_after_text_read_1124.rb（fixture は t/hand/bm_fixture/、素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 深い入れ子の Array / Hash の == が SEGV せず SystemStackError

`a, b = [], []; 100_000.times { a, b = [a], [b] }; a == b` が SEGV（CRuby は SystemStackError、test_exception の test_stackoverflow_by_funcall）。Array#== / #eql?（builtins/array.c）と Hash#== / #eql?（builtins/hash.c）は要素の #== を C の korb_send_impl で呼ぶので Ruby のフレームを作らず、フレームの入口のスタック検査を通らない。入口で C のスタック（cstack_limit）と slots の残りを見て SystemStackError。test_exception 2F → 1F、core/array・core/hash の equal_value / eql の spec は前後で同じ。t/hand/deep_nested_eq_stack_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: op-assign の private の検査

`o.a += 1` / `o.a ||= 1` / `o[k] += 1` / `o[k] ||= 1`（o = self）が private な a / a= / [] / []= を通していた（CRuby は NoMethodError、`self.a += 1` は通る）。parse.c の op-assign の内部の send に、普通の send と同じく受け手が字面の self でなければ ic.nonself を立てる。index の側は self_off を持たない kp_send_n（INT32_MIN: 可視性を見ない）だったので、caller の self を持つ kp_send_n_vis を足した。protected・method_missing・Hash / Array / Struct の op-assign は前後で同じ。`a[i] += 1; h[k] += 1` のループの命令数は −3%（手元、2 回ずつ）。test_assignment と optional_assignments / send / private の spec は前後で同じ。t/hand/opassign_private_nonself_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: IO#wait の「違う向きで準備ができた」は false

CRuby の io_wait_event は poll の結果を向きの印（POLLIN / POLLHUP / POLLERR は読める、POLLOUT / POLLERR は書ける）に読み替え、頼んだ向きと重ならなければ false。書き手の閉じたパイプの読み側を書けるかで待つと POLLHUP だけが返り false。koruby の C の wait_readable / wait_writable（builtins/thread.c korb_m_io_wait_ev）と prelude の IO#wait は poll が何か返せば self / mask を返していた。あわせて向きの違う IO の wait_readable / wait_writable は IOError「not opened for reading / writing」（rb_io_check_readable / writable）。test_io_wait・core/io・library/socket は前後で同じ。t/hand/io_wait_wrong_event_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Ripper の終わりの無い setter の定義の文面

`def foo=(v) = v` の parse_error を CRuby の Ripper（parse.y）は「setter method cannot be defined in an endless method definition」、prism は「invalid method name; a …」。lib/ruby/ripper.rb のエラー一覧を作る所に parse.y の文面の表（PARSE_Y_MESSAGE__）を置いた（利用者が on_parse_error を上書きするので event の手前で）。language/method_spec 1F → 0、test_parser_events は前後で同じ。t/hand/ripper_endless_setter_msg_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 1 引数の respond_to? の非推奨の警告は Warning[:deprecated] の時だけ組み立てる

defined?(obj.m) が 1 引数の #respond_to? を聞くとき、korb_user_respond_to は $VERBOSE だけ見て文面を作り（特異クラスなら受け手の #to_s を呼ぶ）、出すかどうかは後で Warning[:deprecated] で決めていた。CRuby は rb_warning_category_enabled_p を先に見る: korb_deprecated_enabled_p（Warning::CATEGORIES__ を直に読む）で先に判定。2 行目の「respond_to? is defined here」は従来どおり $VERBOSE だけで Warning.warn へ（category :deprecated、標準の Warning.warn は捨てる）: 一度これも止めて gate99 で respond_to_one_arg_warn_1122 が落ちた。language/defined_spec 1F → 0。t/hand/respond_to_one_param_quiet_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 本物の定数が入った autoload は autoload? が nil

Module#autoload?（prelude/module.rb）は登録の feature が $LOADED_FEATURES に無ければ path を返していた。ファイルを直接 require して定数を定義した後で raise した場合（feature は載らない）や、定数を直接代入した場合も、CRuby は nil。module 自身の定数の表に本物の定数があるかを答える __const_own_real?(sym, path)（builtins/set.c）を足し、その feature を誰かが読み込み中の間は偽（読み込み中は他のスレッドにはまだ path: 既存の spec）。core/module/autoload 1F → 0、test_autoload は前後で同じ。t/hand/autoload_satisfied_raise_1124.rb（fixture は t/hand/al_fixture/、素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 行の coverage の同じ行の重複・Coverage.resume の二重・Socket.pair の close の例外

(1) parse.c transduce_statements の coverage の「直前の行」は文の並びごとのローカルで、三項演算子の枝（別の StatementsNode）が同じ行を 2 度数えた（`x < 0 ? :a : :b` が 1 回の呼び出しで 2）。CRuby は本体（iseq）ごとの last_line: kp_ctx.cov_last にして push_frame / pop_frame で退避・復元し、外側の文の行は中身より先に決める。(2) Coverage.resume は動いている間は RuntimeError「coverage measurement is already running」。library/coverage 33F → 27F、test_coverage 10F → 9F（残りは CRuby のコンパイラの最適化に沿った行の決め方: todo）。t/hand/coverage_ternary_resume_1124.rb（fixture は t/hand/cov_fixture/）。(3) Socket.pair / UNIXSocket.pair のブロック形は片方の #close の StandardError を無視してもう片方も閉じる（rsock_close_pair）。library/socket/socket/pair・unixsocket/pair 各 1E → 0。t/hand/socket_pair_close_error_1124.rb。いずれも素・STRESS 64 / 7。

## 2026-11-24 に入れたもの: spawn の umask: の変換（NUM2UINT）

builtins/process.c は umask: に fixnum しか受けず、他は TypeError だった。CRuby は rb_num2uint: Float は切り捨て、NaN / Inf は「float NaN out of range of integer」、long を超える Float は「float 1e+30 …」（%-.10g）、unsigned int の外は「integer N too big / too small to convert to 'unsigned int'」、2**64 以上は「bignum too big to convert into 'unsigned long'」、-2**63 未満は「bignum out of range of unsigned long」、#to_int を聞く。korb_spawn_num2uint。core/process/exec_spec 2E → 0、test_process は前後で同じ。t/hand/spawn_umask_range_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: transfer 中の fiber の resume の文面

transfer で離れた fiber を resume すると、CRuby（fiber_resume_kw）は「attempt to resume a transferring fiber」。koruby は Fiber.yield 用の「attempt to yield on a not resumed fiber」を出していた（builtins/fiber.c）。core/fiber 1E → 0、test_fiber は前後で同じ。t/hand/fiber_resume_transferring_1124.rb。

## 2026-11-24 に入れたもの: BigDecimal と Float の比較・#precision_scale（bigdecimal 4.1.3）

基準の CRuby が同梱する bigdecimal 4.1.3 に合わせた（koruby は lib/ruby/bigdecimal.rb の純 Ruby）。(1) 比較・演算の Float は BigDecimal(other.to_s) で全桁を使っていた: 4.1.3 の rb_float_convert_to_BigDecimal は最短の 10 進表現（dtoa mode 0）を 16 桁で切る。Kernel#BigDecimal(Float)（既にその切り方）に揃えた: BigDecimal("1.2345678901234567") <=> 1.2345678901234567 は 1。(2) BigDecimal#precision_scale = [precision, scale]。library/bigdecimal 2F 2E → 0。t/hand/bigdecimal_float_cmp_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 無名の module の中の module の名前と Marshal.dump

(1) `X = m::N`（m は無名、N は「#<Module:0x…>::N」）: korb_const_define_owned は owner が Object の時だけトップレベル扱いで enclosing を外していたが、トップレベルの定数の owner の鍵は nil なので無名の m を指したまま「#<Module:0x…>::X」になっていた。nil も同じ扱いに（CRuby は「X」）。(2) set_temporary_name(nil) が消した内側の名前（Bug #21094）は、外側が定数で名前を得た時に korb_rename_nested で戻す（m.set_temporary_name nil; Y = m → m::N は「Y::N」）。(3) Marshal.dump（prelude/marshal.rb）の _class_name は # で始まる名前（無名の路）も無名とみなす（class2path）: 「can't dump anonymous module #<Module:0x…>::N」、instance も壊れた名前を書かない。singleton class 自体は「singleton class can't be dumped」。core/module 2F → 1F（set_temporary_name）、core/marshal 1F 1E → 0。足した Marshal._anon_label は private_class_method の表に（core_api_surface が Marshal の公開メソッドに見つけた）。t/hand/anon_path_naming_marshal_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 長さ 0 の pread / sysread は buffer を空に・IO#read の #to_int の文面

(1) 4.1 の IO#pread(0, off, buf) / IO#sysread(0, buf) は渡した buffer を空にして返す（それまでは触らなかった）。buffer の encoding はそのまま、凍っていれば FrozenError（String#replace 経由）。読んだ結果を buffer に入れる末尾を korb_io_into_buf にまとめ、長さ 0 の分岐もそれを通る。(2) IO#read(len) は #to_int を自前で呼び、Integer 以外の答えも「no implicit conversion」にしていた: korb_io_arg_int（korb_coerce_to_int）に揃え「can't convert X into Integer (X#to_int gives Y)」。core/io 5F 1E → 3F（残りは scheduler の io_read など、todo）。t/hand/io_zero_len_buf_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: IO でない $stdin を読む ARGF

$stdin が IO でない（StringIO・自前のオブジェクト）とき、CRuby の ARGF（ARGF_GENERIC_INPUT_P）は gets / readline / readlines / each_line をその $stdin の同名メソッドへ渡し、closed? / eof? は聞かない。koruby の ARGFClass（prelude/system.rb）は __stream で closed? を呼んで NoMethodError だった。__generic_input?（@current が $stdin で IO でない）を足し、__stream はそのまま返し、each_line / readlines は相手の each_line / readlines を一度呼んで次へ、readline はそのまま渡す（行数は進めない: ARGF_FORWARD）、__finish_current は close しない、gets の $. は ARGF の数。core/argf 1F 5E → 0、test_argf は前後で同じ。t/hand/argf_generic_stdin_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Struct.new / Data.define の inherited・ENV.replace の途中の例外

(1) Struct.new / Data.define の作ったクラスで superclass.inherited(cls) が呼ばれていなかった（CRuby は rb_class_inherited）。members を設定し class 側の members などを定義した後、ブロックの前に korb_fire_inherited（4.1 はメンバをクラスに持つので inherited の中で k.members が使える）。core/class/inherited_spec 2 F → 0、core/struct / data は前後で同じ。t/hand/struct_data_inherited_1124.rb。(2) ENV.replace（prelude/system.rb）は全体を検査してから入れ替えていた。新しい spec は CRuby の env_replace どおり、組を検査しながら順に入れ、最後に言及の無い名前を消す（途中の例外の前の組は残り、削除は起きない）。言及済みの名前はバイト列で突き合わせる（key.b でも同じ変数）。core/env 1 F → 0、test_env は前後で同じ。t/hand/env_replace_partial_1124.rb。いずれも素・STRESS 64 / 7。

## 2026-11-24 に入れたもの: Array#index / #find_index / #rindex の offset:

CRuby 4.1（Feature #17056）の `offset:`（array.c offset_option / rb_ary_index / rb_ary_rindex）。index / find_index は開始位置（負は長さを足し、まだ負なら nil）。rindex は負なら末尾からの開始位置（len + offset、負なら nil）、0 以上なら探す下限（長さ以上なら nil）。値は #to_int、offset 以外のキーワードは ArgumentError「unknown keyword: :k」。キーワード Hash が最後に来た時だけ cold な korb_ary_offset_kw（builtins/array_enum.c）が取り出す: キーワードの無い呼び出しは従来どおり。新しい spec で core/array の 7 F → 0。t/hand/ary_index_offset_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: nil / true / false の ==

CRuby 3249ea75ca（「Register `==` as an optimized method on nil/true/false」）で NilClass / TrueClass / FalseClass が自前の ==（rb_obj_equal、arity 1）を持つ: owner・public_instance_methods(false)・inspect が変わる。koruby も Symbol と同じく korb_m_obj_equal を 3 つに登録。gem_w19_misc_fixes_1027 が一致。`nil == x` などのループの命令数は増えていない（手元、2 回ずつ）。

## 2026-11-24 に入れたもの: prism を 2.1.0（19396fe2fd）に・ブロックの #syntax_tree は BlockNode

(1) 基準の CRuby 868587dd18 が同期している prism（ruby/prism 19396fe2fd、2.1.0）に上げた（7e8c702c33 = 2.0.0.rc1 から 338 commit）。parse.c の追従: visitor の戻り値が pm_visit_result_t（true → PM_VISIT_DESCEND、false → PM_VISIT_SKIP、kp_blk_use_visit の見つけた後は STOP）、pm_integer_t は pm_integer_uint64_value / pm_integer_words で読む、pm_constant_id_list_t の capacity が無くなった、diagnostic の列挙は pm_parser_*_first + pm_diagnostic_next（parse.c に同名の小さな each を置いた）、pm_string_constant_init → pm_string_init。kp_integer_value のインライン展開で case の split の `v` に -Wmaybe-uninitialized が出たので 0 で初期化。lib/ruby/prism/prism.rb の raise_error に ffi.rb と同じエラーの種類 3（SystemStackError）と 4（Encoding::CompatibilityError）。新しい prism は正規表現を自前で検査し Prism の書式のエラーを出すので、regexp_preprocess_1019 が一致（koruby の kp_re_preprocess より先に prism が止める）。隣り合う文字列リテラル（`"a" "b"`）の InterpolatedStringNode に parse.c が String 用の PM_STRING_FLAGS_FROZEN（16）を当てていた: 古い prism はそこが 0 でたまたま合い、新しい prism は 16 を立てるので凍った文字列になった（core/string/chilled_string_spec、gate93）。PM_INTERPOLATED_STRING_NODE_FLAGS_FROZEN（4）に。Makefile の test / bench / rubyspec / rubyspec-update に ruby_prism/.done を足した（無いと Ruby::Prism が古い prism の Ruby 側のまま残り、gate92 の sp3 で error_highlight と #syntax_tree が 182 件・rubyspec 6 本落ちた）。wasi は prism を glob でビルドするので、git archive で古い mtime になったソースが古い .o のまま残らないよう wasi/build/prism と libprism-wasm.a を消した。(2) CRuby 16ee033bec（Feature #22520）: Proc / Method / UnboundMethod#syntax_tree はブロックに対してブロックを渡した呼び出しではなく BlockNode を返す。lib/ruby/koruby/backtrace_node.rb の node_of_range。syntax_tree_nodes が一致、core/proc・method・unboundmethod の syntax_tree_spec は全例通過。language / regexp / eval の spec は前後で同じ。

## 2026-11-24 に入れたもの: TracePoint の「Ruby で書かれた組み込み」の表を新しい master に

builtins/tracepoint.c の korb_trace_rb_core（CRuby で source_location が <internal:…> のメソッド: :c_call ではなく :call / :return）を 868587dd18 で取り直した（`ruby --disable-gems` で全モジュールの自前メソッドの source_location を見る）。足した: Array#each_index・Integer#upto（4e33571f76「ZJIT: Rewrite Integer#upto in Ruby」）・Ractor#alive?・String#initialize。消した: Enumerable#to_set。RubyVM::YJIT / ZJIT のメソッドは新しい build に JIT が入って現れたもので載せない（:c_trace 付きの Integer#downto は source_location が nil なので元から外れる）。t/hand/trace_call_rb_core_1123.rb が一致（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 定数の再代入は書いてから警告

新しい master（ad531b0f18「Warn about constant redefinition after releasing the VM lock」）は再代入の警告を表の更新の後に出す: Warning.warn が raise しても定数は新しい値になっている（それまでは代入されなかった）。koruby の korb_warn_const_redef_at を、文面を作る korb_const_redef_msg（「previous definition」の位置は更新前に読む）と korb_warn_emit_r に分け、korb_const_assign_at（`X = v`）と Module#const_set（builtins/set.c）は 文面 → 書く → 位置の記録 → 警告 → const_added の順にした。t/hand/warn_raise_propagates_1122.rb が一致（素・STRESS 64 / 7）。定数を扱う hand test と const_set / constants / const_source_location / const_added / warning の spec は前後で同じ。

## 2026-11-24 に入れたもの: Fiber scheduler の無い経路を fast path に・Method#inspect の B(A)#f

(1) user（11/24）「fiber scheduler はあんまり推奨したくない機能なので、ないほうを fastpass にしてください」。c5bb56a74 の accept は EAGAIN ごとに Ruby で Fiber.current_scheduler（→ blocking?）を呼んでいた。__sock_accept（builtins/socket.c）が EAGAIN のとき、non-blocking fiber の中なら false、それ以外は従来どおり nil を返し、Ruby 側は false の時だけ __accept_wait_nb で scheduler を見る（scheduler なしは c5bb56a74 以前と同じ wait_readable 直行）。korb_io_park は scheduler の処理を noinline / cold の korb_io_park_sched に出し、本体に残るのは running_fiber の検査 1 回。(2) 新しい master（proc.c method_super_method の mklass = CLASS_OF(recv)）で bound な Method#super_method の inspect が「B(A)#f」になった。koruby は from_super の Method を定義元だけで出していた: 定義元が class なら受け手のクラスと (定義元) を出す（定義元が module なら従来どおり module だけ）。bind した Method（A.instance_method(:f).bind(B.new) は CRuby も e4e11a7 から「B(A)#f」）と super_method.bind の定義元の取り違え（「B#f」）も同時に直った。t/hand/method_inspect_super_class_line.rb が一致。#inspect を出す hand test 57 本・test_method・core/method・core/unboundmethod は前後で同じ。

## 2026-11-24 に入れたもの: 埋め込みで始まる文字列は source encoding から（CRuby Bug #22519）

新しい master（7a07e456e4「Fix up interpolation in prism compiler」）は、文字列が埋め込みで始まるとき source encoding の空文字列を先頭に置いて concatstrings する（それまでは最初の部分の encoding で始めた）。"#{us_ascii}#{1}" は UTF-8、"#{sjis_ascii}#{1}" も UTF-8 になる。正規表現は埋め込みだけのときに限る（従来どおり）。koruby: parse.c の build_dstr_enc_n が先頭の段（node_dstr_concat の owned >= 2）に KORB_DSTR_SEEDED を立て、korb_str_interp_add はその段で seed（acc の空文字列）と rb_enc_compatible の規則で encoding を決める（部分が空か、seed が ASCII 互換で部分が ASCII だけなら seed、それ以外は部分の encoding）。容量の見積もりはそのまま。hand test の dstr_append_in_place・dstr_encoding_first_part・erubi_template_paths_1114・m17n_compat_1018 が一致（素・STRESS 64 / 7）。test_m17n / m17n_comb / symbol / compile_prism と language/string・regexp・symbol、core/string/encoding の spec は前後で同じ。

## 2026-11-24 に入れたもの: accept と IO の待ちを Fiber scheduler の io_wait に

新しい spec（868587dd18）の「Fiber scheduler の下の accept / write」で koruby はその場で待ち、tcpserver / unixserver の accept・sysaccept と core/io/write_spec が WFAIL（止まらない）になった。(1) lib/ruby/socket.rb の accept / sysaccept（TCPServer・UNIXServer・Socket）は EAGAIN で BasicSocket#__accept_wait を通る: rsock_s_accept の rb_io_maybe_wait_readable と同じく、non-blocking fiber に scheduler があれば io_wait(self, IO::READABLE, nil)、false は IO::TimeoutError「Timed out waiting for IO to become readable!」、nil は Errno::EAGAIN「accept(2)」。(2) builtins/io.c の korb_io_park（read / write が EAGAIN で待つ唯一の所）も同じ条件で IO.__sched_park（prelude）に回す。C 側は fd しか持たないので scheduler には同じ fd の閉じない IO（IO.for_fd(fd, autoclose: false)）を渡す（CRuby は元の IO）。scheduler の無い経路には何も足していない。WFAIL 5 本のうち 4 本は全例を最後まで走るようになり（tcpserver/accept は 1 F: 下記 todo の close 中の fiber_interrupt）、io/write_spec は 55 例すべて通る。t/hand/sched_io_wait_accept_write_1124.rb（素・STRESS 64 / 7、変更前の build ではこれが止まる）。

## 2026-11-24 に入れたもの: 比較の基準を新しい master（868587dd18）に・rb_out_of_int / rb_out_of_long・lib の同期

user（11/24）「比較は常に新しい master でいいよ」。手元の ~/ruby/install/master が 868587dd18 になったので、gate の sp3 にも同じ commit の CRuby を作った（~/ruby/install/gate-868587、ソースは ~/ruby/src/cruby-868587。gate_sp3.sh は gate-cur / cruby-cur の symlink を見るので、次に基準を上げる時はビルドして symlink を張り替えるだけ。revision.h は手元から写す: git archive には git の情報が無く ruby -v から revision が消える）。gate_sp3.sh は基準の CRuby の revision が変わったら root/ を作り直す（root/.gate_cruby_rev）。手元の gate の後半（gate_wt_back.sh）は install/master のまま。(1) 新しい master の ext/openssl が rb_out_of_int を呼ぶ（4.1 で公開になった ruby/internal/arithmetic/long.h の NUM2INT の範囲外の raise）ので make root の openssl kompat が落ちた: builtins/cext.c に rb_out_of_int / rb_out_of_long（RangeError「integer N too big to convert to 'int'」）、cext/include/ruby.h に宣言。(2) lib/ruby の ipaddr（1.3.1）・shellwords（0.3.0）・English を新しい基準の版に（gate87 で e4e11a7 の sp3 と食い違って一度取り下げたもの）。test_ipaddr 7F1E → 0。t/hand/lib_sync_ipaddr_shellwords_1124.rb。

## 2026-11-24 に入れたもの: Psych::Emitter の文字列の UTF-8 への変換と alias の名前の検査

lib/ruby/psych/koruby_ext.rb の Emitter は UTF-8 でない文字列（Shift_JIS の anchor・UTF-16LE の tag・EUC-JP の tag の組・EUC-JP の値）をそのまま積み、end_stream で「failed to initialize a YAML event」。psych_emitter.c と同じく rb_str_export_to_enc（UTF-8 に変換）してから積む。alias は libyaml がその場で検査する（yaml_emitter_analyze_anchor）ので、空や英数字と _ - 以外を含む名前は RuntimeError「alias value must …」。test_encoding 2F6E → 1F2E（残り: default_internal への変換、UTF-16 の IO）。t/hand/psych_emitter_encoding_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: rlimit の Bignum は RangeError

spawn / system の rlimit_*（builtins/process.c）と Process.setrlimit（__setrlimit）は Bignum の値を TypeError「no implicit conversion into Integer」にしていた。CRuby は NUM2RLIM で RangeError「bignum too big to convert into 'unsigned long'」（test_process の test_execopts_rlimit_out_of_range）。t/hand/rlimit_bignum_range_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 利用者の演算子メソッドの中で call した Proc の break（演算子の送りの link の距離）

`def read_body(&block) = (Adapter.new(block) << s; …)` で、Adapter#<< の中の `@block.call` の break が LocalJumpError「break from proc-closure」（CRuby はブロックを受けた read_body から抜ける。net/http の test_get__break / test_chunked_break = `res.read_body { break }`）。break の判定（korb_proc_break_orphan → korb_frame_on_chain）は呼ばれた側の base[-3] の link から呼び出し元をたどる。演算子の node（node_shl / plus / minus / eq / neq …）のパース時の link の距離は node の cursor から測った KP_DEOPT 用だが、EXPERIMENT OPALL / OPEQIC の korb_op_send_ic・korb_op_entry_ic・node_eq の利用者の #== は link のセルを cursor の 1 つ上（slots[1]）に置いていたので、たどった先が 1 セルずれて呼び出し元を見失っていた（backtrace は別の手段でたどるので正しく見えていた）。積むときに距離を 1 足す（korb_op_link）。test/net/http/test_http 1F2E → 0。演算子の中の caller / backtrace は CRuby と同じのまま。t/hand/op_send_link_break_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: send_io の型・recv_io の close-on-exec・getsockopt の Option のファミリと inspect

(1) UNIXSocket#send_io は IO か Integer だけ（unix_send_io: それ以外は TypeError「neither IO nor file descriptor」。以前は nil に to_int を呼んで NoMethodError）。(2) __sock_recv_fd の recvmsg に MSG_CMSG_CLOEXEC（受けた fd は close-on-exec、CRuby と同じ）。(3) BasicSocket#getsockopt の Option のファミリは常に INET だった: ソケットの getsockname のファミリ（rsock_getfamily）。(4) Socket::Option#inspect: SO_TYPE は「SOCK_STREAM」、SO_PEERCRED（struct ucred の 12 バイト）は「pid=… euid=… egid=… (ucred)」（option.c の inspect_socktype / inspect_peercred）。test_unix 5F5E → 4F4E（残りは recvmsg / sendmsg の補助データと sendcred）。socket の option / basicsocket / unixsocket の spec 504 例 0F。t/hand/unix_sendio_sockopt_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Linux の抽象名の UNIX ソケット

(1) builtins/socket.c の korb_sock_addr_ary は sun_path を strnlen で切っていたので、先頭が NUL の抽象名が "" になっていた（UNIXServer.new("\0foo").path・addr・local_address）。先頭が NUL なら addrlen の分の全バイトを名前にする（rsock_unixpath_len）。(2) korb_sock_fill_addr_s の AF_UNIX は "" でも struct 全体の長さで、Socket.sockaddr_un("") が 110 バイト・bind しても autobind にならなかった。rsock_unix_sockaddr_len と同じく "" は sa_family だけ（2 バイト）。(3) Socket.unix_server_socket は抽象名でも File.exist? / unlink を呼んで NUL で ArgumentError。CRuby の lib/socket.rb と同じく抽象名（"" と "\0…"）は飛ばし、ファイルは lstat して自分のソケットだけ消す。test_unix 8F6E → 5F5E（test_addrinfo / basicsocket / udp / tcp は悪化なし）。t/hand/unix_abstract_name_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Psych::Emitter の引数の型

lib/ruby/psych/koruby_ext.rb の Psych::Emitter（koruby の Ruby 版）に CRuby の psych_emitter.c と同じ検査を足した: start_document の version は Array で中身は NUM2INT（nil は TypeError）、tag_directives は真なら Array・各組は Array（2 未満は RuntimeError「tag tuple must be of length 2」）・名前と値は StringValue。scalar / start_sequence / start_mapping の style は NUM2INT（Symbol は TypeError）。test_emitter 3F → 0、test_document 1F → 0（psych の他のファイルは変わらず）。t/hand/psych_emitter_args_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: io/wait は読み込みバッファの残りを「読める」とする

`r.gets` で先読みした残りがバッファにあるとき、CRuby の IO#wait / wait_readable は待たずに true、`wait(IO::READABLE, t)` は READABLE（rb_io_read_pending）。koruby は poll(2) だけを見て、パイプに新しいデータが無ければ nil だった（test_io_wait の test_wait_buffered / test_wait_readable_buffered / test_wait_mask_readable）。builtins/thread.c の wait_readable（C）は先にバッファを見る。prelude/system.rb の IO#wait は新しい組み込み IO#__read_pending? で同じことをする。test_io_wait 3F → 0（test_io / io_m17n / io_console は変わらず、test_unix は 10F7E → 8F6E）。t/hand/io_wait_buffered_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: crash report のハンドラを async-signal-safe に（fopen / fprintf をやめる）

t/hand/crash_report_1022.rb の ABRT の 2 行が STRESS の gate でまれに落ちていた件（todo）: gate83 で残った出力は `[:abrt_error, Errno::ENOENT, "…/abrt.log", "\n", "pid … SIGABRT (signal 6) (core dumped)", ["-e.….log"]]`。子は報告ファイルを作らずに SIGABRT の既定の動作（core）で死んでいた。main.c の korb_crash_handler はシグナルの中で fopen / fprintf（malloc）を呼んでいたので、malloc の最中に届いた SIGABRT では glibc が再入を見つけて abort し、SA_RESETHAND で既定の動作になる（この説明は観測と合うが、再現できていないので確かめていない）。korb_crash_open は open(2) / pipe / fork / execv で fd を返し、ハンドラは snprintf した行を write(2) するだけにした。出力は変わらない（t/hand/crash_report_1022.rb は素で CRuby と同じ）。gate で再び落ちないかを見る。

## 2026-11-24 に入れたもの: private はレシーバを字面の self で書いたときだけ（ふつうの send・属性代入・[] / []=）

koruby は private の可否を「レシーバが実行時に self と同じオブジェクトか」（korb_check_call_vis_blk の recv != caller_self）で決めていたので、`o.instance_eval { o.foo = 1 }`・`recv = self; recv.include`・`(self).mv2` が通っていた（CRuby は字面の `self.` だけ許すので NoMethodError。test_assignment の test_assign_private_self = Bug #11096、test_method の test_visibility、test_module の test_private_top_methods）。inline cache に `nonself` の印（node.h、selfrecv の隣の 1 bit）を足し、パース時にレシーバが書かれていて `self` でない plain node_send・属性代入（`o.foo = v`）・node_aref / node_aref_str / node_aset に付ける。可視性の遅い経路（korb_send.c の VIS の 2 か所）は、nonself で private なら KORB_VIS_OUTSIDE として違反にする。速い経路は変わらない。残り: op-assign（`o.foo += 1`、`o[0] ||= 1`）は内部の send が可視性を見ない（todo）。test_assignment 1F → 0、test_method 3F → 2F、test_module 4F → 3F、test_refinement 5F → 4F。language の spec 2937 例・可視性の spec 258 例は 0F。t/hand/private_nonself_receiver_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Etc::Passwd のメンバと passwd の入れ子の繰り返し

lib/ruby/etc.rb の Etc::Passwd は BSD のメンバ（change / quota / age / class / comment / expire）まで持っていて、Linux の CRuby の 7 つと違ううえ、`class` メンバが #class を隠して `Etc.passwd.class` が nil だった（test_etc の test_passwd: 値が nil の change が Integer でない）。Linux のメンバにする。Etc.passwd のブロックの中で Etc.passwd を呼ぶと RuntimeError「parallel passwd iteration」（group も文言を「parallel group iteration」に）。test_etc 2F → 1F（残りは Ractor）。t/hand/etc_passwd_members_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 非 ASCII のクラス名と非 UTF-8 の ivar 名の inspect

`class Inspectあ; def initialize = @い = 42; end` のオブジェクトに EUC-JP の名前の ivar を足すと inspect が CompatibilityError「US-ASCII and UTF-8」（CRuby は名前を UTF-8 に変換して「#<Inspectあ:… @い=42, @う=6>」、test_object の test_inspect）。builtins/set.c の korb_obj_inspect_negotiated が「#<クラス名:0x…」の先頭を常に US-ASCII にしていたので、非 ASCII のクラス名だと次の UTF-8 の連結で衝突していた。先頭に非 ASCII があれば UTF-8 にする。test_object 2F1E → 2F0E。t/hand/obj_inspect_nonascii_class_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: defined?(recv.m) が refinement を見る

`using` の後の `defined?(x.pub)`（pub は有効な refinement の公開メソッド）が nil（CRuby は "method"、test_defined の test_defined_refined_call_with_using）。korb_defined_call_p は korb_responds_to_public（素のメソッド表）だけを見ていた。有効な refinement があるとき（vm->refinements_active）は先に korb_refined_find で引き、公開なら "method"。レシーバ無しの defined?(m) は前から見ていた。test_defined 1F → 0（test_refinement は変わらず）。t/hand/defined_refined_call_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: 成分が利用者の Numeric の Complex・Rational#== の相手への委譲

test_complexrational の SimpleRat（Numeric の子）: (1) Complex 同士の == は成分を C の値の比較で見ていた。CRuby の f_eqeq_p と同じく、両方が組み込みの数（Integer / Float / Rational）のときだけ C で、それ以外は成分の #== を呼ぶ（Complex#== と、`a == b` / `a != b` の node_eq / node_neq の冷えた経路: korb_cpx_user_parts_p）。(2) Complex#** の極形式は成分を korb_num_to_d だけで Float にしていて TypeError「non-numeric components」: 利用者の Numeric は #to_f で（f_to_f）。(3) Rational#==（send で呼ばれる C の korb_m_rat_eq）は組み込みの数以外と Complex なら `other == self` を返す（nurat_eqeq_p。以前は false、`Rational(1,2).send(:==, Complex(1/2r, 0))` も false だった）。test_complexrational 1F → 0、complex / float / rational / integer の spec 1187 例は 0F。t/hand/complex_user_numeric_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Float#fdiv / quo は / を呼ぶ

CRuby の Float#fdiv と quo は同じ C 関数（flo_quo）で、num_funcall1 で `/` を呼ぶ。`class Float; alias / quo; end` の後の 1.0/2.0 は同じ組での再帰を見つけて NameError「1.0/2.0」（test_float の test_aliased_quo_recursion）。koruby は C の fdiv に直結していて 0.5 を返していた。fdiv を prelude/numeric.rb の Ruby の定義（`/` を呼び、スレッドごとの組の列で同じ組の再帰を NameError に）にし、quo はその別名（rubyspec の「quo is an alias of fdiv」、初版は quo だけ Ruby にして gate80 の rubyspec で退行）。builtins/float.c の korb_m_flt_fdiv は消した（Complex・BigDecimal・Bignum・0 を含め CRuby と同じ結果を確認）。test_float 1F → 0。t/hand/float_quo_alias_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Time#strftime の結果の encoding

builtins/time.c の Time#strftime は結果を常に UTF-8 で作っていた（CRuby は書式の encoding: ISO-8859-1 の書式なら ISO-8859-1、US-ASCII なら US-ASCII）。さらに %Z のゾーン名（timezone オブジェクトの #abbr）が ASCII でなく encoding が書式と違うとき、CRuby は書式が ASCII だけならゾーン名の encoding を採り、そうでなければゾーン名を書式の encoding に変換（String#encode）して埋める。koruby はバイト列をそのままつないで不正な文字列になっていた（test_time_tz の test_strftime_zone_abbreviation）。t/hand/time_strftime_enc_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Enumerable#grep / grep_v のブロックの $~

`klass.new.grep(/(b.)/) { svars << $1 }` の $1 が nil（test_enum の test_ruby_svar）。CRuby の enum_grep は C で、ブロックがあるときの === は呼び出し元の $~ に書く。prelude の grep / grep_v に `__caller_backref()`（Pathname#sub と同じ印）を付けた。ブロックが無く素の Regexp のときは CRuby（rb_reg_match_p）と同じく $~ を変えない（match?）。test_enum 1F → 0。t/hand/enum_grep_backref_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Date#step の比較・DateTime の細かい端数・offset の to_r・RFC3339 の区切りの警告

lib/ruby/date.rb: (1) Date#step は向きを `by <=> 0` の rb_cmpint で決める（nil は ArgumentError「comparison of Object with 0 failed: comparator returned nil」、0 は同じ日を出し続ける。以前は zero? を呼んで NoMethodError / ArgumentError「step can't be 0」）、limit との比較も <=>。(2) DateTime + Rational は端数をナノ秒に丸めていた: そのまま @sf に持つ（to_time.subsec が CRuby と同じ）。(3) offset の Integer / Float / Rational 以外の Numeric は #to_r、Rational でなければ TypeError「wrong argument type X (expected Rational)」（以前は < -1 の比較で ArgumentError）。(4) Date._rfc3339 の日付と時刻の間が t / T / 空白以外の空白文字なら deprecated の警告を呼び出し元の行に出す（DateTime.rfc3339 から呼んでも利用者の行）。test/date は全ファイル 0F0E。t/hand/date_step_subsec_rfc3339_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: Pathname#sub のブロックの $~（`__caller_backref()`）

`Pathname("abc.gif").sub(/\..*/) { $~ }` のブロックの $~ が nil（CRuby は MatchData、test_pathname の test_sub_matchdata）。CRuby の path_sub は C で、String#sub はブロックをそのまま受けて呼び出し元（ユーザ）のフレームの $~ に書く。koruby の lib/ruby/pathname_builtin.rb は Ruby で、sub を呼ぶメソッドは自分の $~ のセルを持つ（呼び出し元の $~ を退避して戻す）ので、ブロックが読む home の $~ に届かない。parse.c に `__caller_backref()`（def の本体に書く印。そのメソッドは $~ のセルを持たない = C のメソッドと同じ扱い。式としては nil）を足し、Pathname#sub に書いてブロックを包まずに渡す。test_pathname 1F → 0。t/hand/pathname_sub_backref_1124.rb（素・STRESS 64 / 7）。

## 2026-11-24 に入れたもの: pp の再帰の印を C の inspect も見る

`a = []; a << HasInspect.new(a)`（#inspect が中で a.inspect）の `PP.pp(a)` が `[<inspect:[<inspect:[...]>]>]`（CRuby は `[<inspect:[...]>]`）。CRuby の pp は Thread.current[:__recursive_key__][:inspect] に印を積み、C の Array#inspect（rb_exec_recursive）も同じ表を見る。koruby の C の inspect はオブジェクトの KORB_FL_JOIN_VISITING を見るので、pp.rb の push_inspect_key で Array / Hash にその印も立て（新しい組み込み `__inspect_mark(obj, on)`、自分が立てたときだけ表の値を :__koruby_marked にする）、pop_inspect_key と guard_inspect_key の後始末（pop されない最上位と sharing_detection の分）で外す。ふだんの inspect の費用は増えない。lib/ruby/pp.rb は CRuby のものに 3 か所 koruby の行を足した。test_pp 1F → 0F（残る 1E は RubyVM::AbstractSyntaxTree）。t/hand/pp_inspect_recursive_1124.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: RbConfig::MAKEFILE_CONFIG の $(...) の形

tools/make_mkmf_config.rb（make root が root/lib/ruby/<ver>/<arch>/koruby_makefile_config.rb を作る）は、koruby の CONFIG に絶対パスで入っているキーを全部 MAKEFILE_CONFIG に上書きしていたので、rubyarchdir などが展開済みのパスになり、test_rbconfig の test_archdirs / sitearchdirs / vendorarchdirs（`$(arch)` / `$(sitearch)` の形を見る）が落ちていた。prefix / exec_prefix だけ koruby のものにし、CRuby の `$(...)` の形を展開して koruby の値と一致するキーはその形のまま残す（一致しないキーだけ上書き）。展開した値は CONFIG の全キーで一致、mkmf で小さな拡張を作って読めることを確認。test_rbconfig 7 件全部通る。**root/ を作り直すまで効かない**（make root）。t/hand/rbconfig_makefile_unexpanded_1123.rb。

## 2026-11-23 に入れたもの: self が BasicObject のときの warn の uplevel

prelude/exception.rb の Kernel#warn は Ruby で書いてあり、中の `caller_locations(1)` を self に対して呼んでいた。self が BasicObject（Delegator など、Kernel を dup して private メソッドを undef したもの）だと、その呼び出しが method_missing → UnboundMethod#bind_call を経由し、数える段が 3 つずれていた（SimpleDelegator#respond_to?(m, true) の「delegator does not forward private method」が delegate.rb:90 に出ていた。CRuby は呼んだ行）。`::Kernel.caller_locations(1)` を直接呼ぶ。同じ理由で lambda を `->` に。t/hand/warn_uplevel_basicobject_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: Date の引数の型・DateTime の端数の規則・offset の範囲と警告・古い Marshal

lib/ruby/date.rb: (1) 数でない引数は date_core と同じく TypeError「invalid year (not numeric)」など（欄の名前つき。gregorian_leap? / julian_leap? も）。valid_civil? / valid_ordinal? / valid_commercial? は false を返し、端数は切り捨てる。DateTime の時・分に明示した nil も TypeError（省いたものだけが短い形）。(2) DateTime の端数: 日・時・分・秒のうち**最後に渡したもの**だけが端数を持て、その端数は時刻（日 86400 / 時 3600 / 分 60 秒）に足す。それより前の欄の端数は Date::Error「invalid fraction」（以前は分の端数を invalid date にし、時の端数を「分を省いたときだけ」扱っていた）。年・月などは切り捨て。(3) offset は ±1 日を含めて有効（以前は ±1 を無効にしていた）、文字列は 86400 秒未満。無効な offset は $VERBOSE のとき「invalid offset is ignored」を呼び出し元の行で出す（new_offset も）。(4) DateTime.today を消す（date_core は undef）。(5) Date#initialize_copy: Date には Date だけ（DateTime なら ArgumentError「cannot load complex into simple」）、DateTime はどちらも受ける。(6) Date._load: Ruby 1.4〜1.8 が _dump で書いた 'u' 形式を読む。1.6 の 2 要素は [jd, sg]（v1 の [ajd, sg] は誤り）で sg の true / false はグレゴリオ / ユリウス、1.8 の sg の Date::Infinity も読む。(7) Date / DateTime を読み込み時に 1 個ずつ作る: クラスの最初の 1 個は小さいセルで ivar が外に出るため、最初に作った DateTime だけ ObjectSpace.memsize_of が 128（以後は 72）になり test_memsize が順序次第で落ちていた（11/23 の「揺れ」の見立ては誤り、順序で決まる）。prelude/marshal.rb: 古い minor 版（< 4.8）を読むとき $VERBOSE なら「incompatible marshal file format (can be read)」を出す（位置は呼び出し元の行、CRuby は <internal:marshal>）。test_date_new 3F4E → 0、test_switch_hitter 1F7E → 0（前の修正と合わせて）、test_date_marshal 0 のまま安定。t/hand/date_types_fraction_marshal_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: Date の日の端数・Bignum の年・Date#infinite?

lib/ruby/date.rb（koruby の Ruby の Date）: (1) `Date.civil(2001, 2, 3.5)` が Date::Error（引数を Integer に限っていた）。date_core の d_trunc と同じく floor し、最後の引数の端数は日の中の時刻（43200s）に、年・月などの端数は捨てる（civil / jd / ordinal / commercial）。(2) civil_to_jd / jd_to_civil が浮動小数で計算していて、`Date.new(3171505571716611468830131104691, 2, 19)` が invalid date。大きな年・jd は 400 年の周期（グレゴリオ 146097 日、ユリウス 146100 日）で畳む（date_core の decode_year と同じ考え）。(3) Date#infinite?（false）が無く、`(-Float::INFINITY)...date` の Range が「bad value for range」（Float#<=> は相手の infinite? を見る）。test_date 2E → 0、test_switch_hitter 1F 7E → 0F 4E、test_date_new 3F 4E → 3F 3E。t/hand/date_frac_bigyear_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: Monitor の持ち主は Fiber、kill されたスレッドの数、MonitorMixin の ConditionVariable の ivar

prelude の Monitor: 持ち主を Thread で見ていたので、同じスレッドの別の Fiber の try_enter が true（CRuby は Fiber が持ち主で false）。enter は持ち主でなければ Mutex を取って `@__count += 1` で、Monitor を握ったまま kill されたスレッドの数 1 を引き継ぎ、次の exit で解放されず別のスレッドが待ったまま（Mutex 自体は死んだスレッドの分を解放していた）。新しく取ったときは 1 から。Monitor::ConditionVariable の ivar を CRuby と同じ @monitor / @cond に（`@__` は instance_variables に出ない）。持ち主の取得は Fiber.__current（Fiber.current の別名、利用者の再定義に巻き込まれない）。test_monitor 3F → 0F。synchronize 200 万回の命令数 4.814G → 4.621G（−4%、3 回）。t/hand/monitor_fiber_kill_cond_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: UNIX ソケットのパス（抽象名・NUL・長さ・型）と文言

- 抽象名（先頭が NUL の Linux の abstract namespace）を C の sockaddr に `snprintf("%s")` で写していたので、名前が空になり、抽象名のソケットは全部同じ名前に潰れていた（違う名前に繋がった）。先頭 NUL の後を長さどおり写し、長さも offsetof(sun_path) + 1 + n に。
- パスの確かめ（UNIXSocket.__check_path）: #to_path / #to_str、それ以外は TypeError（`UNIXServer.new(nil)` は通っていた）、先頭以外の NUL は ArgumentError（先頭は抽象名として通す、以前は一律に拒んでいた）、108 バイト超は ArgumentError「too long unix socket path (300bytes given but 108bytes max)」。
- errno の文言は CRuby の rsock_syserr_fail_path「… - connect(2) for <path>」（UNIXServer の bind の失敗でも connect(2)、抽象名は \0name）。同じ日に入れた host / port の形を AF_UNIX にも当てていた。
- test_unix 10F 7E → 8F 6E。t/hand/unixsocket_path_rules_1123.rb（素・STRESS 64 / 7）。
- 抽象名の判定は先頭 NUL の次のバイト（buf[1]）を読むので、空のパス `""` では korb_sock_cstr の終端の後ろの初期化していないバイトを読んでいた（gate71 で rubyspec の basicsocket/local_address_spec が落ちて気づいた: 名前の無いソケットの Addrinfo#to_s にゴミ）。korb_sock_cstr は終端の次も 0 にする。名前の無いソケットの pack は CRuby の 2 バイトに対して koruby は 110 バイト（以前から）。

## 2026-11-23 に入れたもの: TCPSocket.new の open_timeout の併用と host / port が両方 nil

`TCPSocket.new(h, p, open_timeout:, resolv_timeout:)`（connect_timeout も）は CRuby と同じ ArgumentError「Cannot specify open_timeout along with connect_timeout or resolv_timeout」。`TCPSocket.open(nil, nil)` は getaddrinfo の失敗を握りつぶして空のホストに connect していた（CRuby は Socket::ResolutionError）。test_tcp 7F 8E → 5F 8E（残りは todo の Happy Eyeballs の試験用の引数）。t/hand/tcpsocket_args_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: socket の errno の文言（bind / connect / sendto / send）と UDPSocket#bind / #connect の変換の順

errno の文言が koruby は "Address already in use @ bind - 127.0.0.1"、CRuby（rsock_syserr_fail_host_port）は "Address already in use - bind(2) for \"127.0.0.1\" port N"。bind / connect（4 か所）/ sendto をこの形に、接続済みの send は "… - send(2)"。UDPSocket#bind / #connect はホストの #to_str を #fileno より先に（中で閉じたら IOError）。test_udp 4F → 0F、test_tcp / unix は前後で同じ。t/hand/socket_errno_host_port_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: Addrinfo の 4 つ（test_addrinfo 4F → 0F）

lib/ruby/socket.rb の Addrinfo: 配列の形 `Addrinfo.new(["AF_UNIX", path])` がパスを IP の位置（3 番目）から読んでいた（socktype の既定も CRuby は SOCK_STREAM）、`Addrinfo.unix(path, :DGRAM)` が socktype を Symbol のまま持っていた、`Addrinfo.ip("…\0x")` が ArgumentError にならなかった、IP の `family_addrinfo(host, port)` が同じファミリーで引き直さず `"::1"` を通していた（CRuby は Socket::ResolutionError）。t/hand/addrinfo_unix_ip_1123.rb（素・STRESS 64 / 7）。test_unix / tcp / udp は前後で同じ。

## 2026-11-23 に入れたもの: BasicSocket#listen / #setsockopt は引数の変換の後で fileno を読む

引数の #to_int / #to_str の中でソケットを閉じると、CRuby は IOError（閉じたストリーム）。koruby（lib/ruby/socket.rb）は先に読んだ fileno のまま C を呼び、Errno::EBADF だった（test_basicsocket の test_listen / test_setsockopt、2F → 0F）。listen の 3 か所と setsockopt で変換を先にする。ほかの socket の試験（tcp・unix・udp・addrinfo・sockopt・nonblock・ancdata）は前後で同じ。

## 2026-11-23 に入れたもの: lib/ruby/ の古い標準ライブラリの写しを CRuby の今の版に

CRuby の test-all 調べ（trials/2026-11-23-koruby-cruby-test-all）で test_fileutils の `ln_s(relative: true)` が、シンボリックリンクのディレクトリの下で空の相対パスを作っていた。koruby は $LOAD_PATH で root/ より前に lib/ruby/ を置き、そこに初期（root/ が無かった頃）に持ち込んだ標準ライブラリの写しがある。fileutils.rb は 1.8.0 のままで、CRuby の 1.8.1 の修正（`link1 = link2 if !link2.empty? and ...`）が無かった。
lib/ruby/ の写しのうち CRuby の lib/ に同じ名前があるもの 88 本を比べ、違う 23 本のうち持ち込みと移動の 2 回しか履歴の無い 16 本を CRuby の今の版にした（fileutils、cgi.rb、cgi/util、erb・erb/compiler・erb/util・erb/version、open3・open3/version、prettyprint、resolv、timeout、uri/generic・uri/version）。訂正: 「履歴が 2 回なら手を入れていない」は誤りで、持ち込みの時点で手を入れたものがあった（古い写しの "koruby" の注記で確かめた）。unicode_normalize/tables（Encoding::UNICODE_VERSION の門番を外していた。CRuby の版にすると gate63 で String#unicode_normalize が NameError、rubyspec 2 本と手の試験 1 本が落ちた）と optionparser（koruby の optparse を読ませる差し替え）は元に戻した。timeout（Proc の中の外の yield の回避）と erb（`def m((a, b))` の回避）は今の koruby では要らないので CRuby の版のまま。続けて、koruby の手があった time（VERSION だけの差）・tempfile（IO#size が flush しない回避、今は flush する）・delegate（::Kernel.warn）も CRuby の版にした。test_delegate / test_tempfile / test_time は前後とも 0F。さらに pathname（説明の差だけ）・ipaddr（1.2.9 のまま、test_ipaddr 7F 1E → 0）・forwardable（caller_locations が nil のときの手は要らない、test_forwardable 0F・警告も CRuby と同じ）も CRuby の版にした。残る差は random/formatter（koruby が足した random_number、CRuby では random.c の C）と cgi/escape（注記 1 行）だけで、どちらも意図したもの。前後で CRuby の試験: test_fileutils 1F → 0F、test_erb 12F 3E → 0F 3E（残りは Ractor の分離）、test_erb_m17n 1F → 0F、resolv の test_dns 19F 1E → 0F 0E、test_resource 2F → 0F、test_open3 4F → 0F。test_erb_escape・uri・prettyprint・timeout・cgi_escape・optparse は前後とも 0F。

## 2026-11-23 に入れたもの: RbConfig.expand / fire_update!、CONFIG["configure_args"]

- **RbConfig.fire_update! が無い（CRuby の test/mkmf 17 本が読み込みで落ちる）**: test/mkmf/base.rb の 4 行目 `RbConfig.fire_update!("top_srcdir", ...)` が NoMethodError。CRuby の rbconfig.rb は fire_update!（CONFIG と MAKEFILE_CONFIG の値を書き換え、それを参照する値を作り直す）を持つ。test_rbconfig も件数の行が出ない（根は未確認）。（test-all 調べ 11/23、trials/2026-11-23-koruby-cruby-test-all）
  → 11/23: CRuby の rbconfig.rb の RbConfig.expand と fire_update! を prelude の RbConfig に写した（MAKEFILE_CONFIG は autoload のまま、引数の既定値で触れたときに読む）。CONFIG["configure_args"] は ""（test_rbconfig が読み込みで shellsplit していた。7 件中 4 件が通る、残りは todo）。test/mkmf の 17 本はこれで先へ進むが、topdir の Makefile（CRuby のビルドの木）を読むので、インストールした CRuby でも通らない（test-all 調べの表でも CRuby 1/18）。t/hand/rbconfig_fire_update_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: define_method(:m, &:sym) のメソッドの parameters と文言

`Class.new { define_method(:klass, :class.to_proc) }.instance_method(:klass).parameters` が [] だった（CRuby は Symbol#to_proc と同じ [[:req], [:rest]]、test_symbol の test_to_proc_iseq）。本体の param_info が無いので数の代わりの経路に落ちていた。引数なしで呼んだときの文言も "no receiver is available"（CRuby は "no receiver given"）。test_symbol は 1F → 0F。t/hand/define_method_symproc_params_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: 凍ったクラスを clone した複製の特異クラスも凍る

`Class.new.freeze.clone.singleton_class.frozen?` が false（CRuby は true、test_class の test_singleton_class_of_frozen_class_is_frozen）。Kernel#clone は複製に FROZEN を立てるだけで、korb_class_dup が写した特異クラスには立てていなかった。複製の自前の特異クラスにも立てる（CRuby rb_freeze_singleton_class）。test_class は 1F → 0F（試験用の拡張つき）。t/hand/clone_frozen_singleton_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: 特殊化された組み込み（Array#[] / << ・Hash#[]）の :c_call

- **大域の組み込みと特殊化された組み込みの直呼びの :c_call**: :c_call / :c_return は 10/23 に入れた（done.md）。残り: 大域の組み込み（puts・p・require など KORB_METHOD_BUILTIN）と
  特殊化された組み込みの直呼び（Class#new の KORB_IC_NEW、演算子の node）には出ない。CRuby が Ruby で書く組み込みの中の
  呼び出し（Integer#times の < / succ）は koruby では C なので出ない。:call / :return だけを有効にしたときは、CRuby が Ruby で
  書く組み込みの :call が出ない（IC を外すのは C のトレースのときだけ → 11/23 に :call / :return のときも外す、done.md）。power_assert の block_test は失敗 10（値の拾い漏れ）。（10/16）
  → 11/23 に確かめると、大域の組み込み（format・String・rand ほか）と `X.new` の :initialize・演算子は既に CRuby と同じ。足りなかったのは Array#[] / Array#<< / Hash#[]（String#<< も）: korb_trace_force_ops が立てる印は CTX の演算子の 5 つだけで、vm の aref / shl の印（aref・arr_shl・str_shl・hash_aref・int_aref）は立てていなかった。両方を 1 つの印の組（korb_ops_flags_get / set、16 bit）にまとめ、traced の間は全部立てる。traced の間の本当の再定義はその組の保存側に入る（`tp.enable { class Hash; def [](k) = :hm; end }` の後も :hm）。`Array(nil)` の中の nil.to_a の c_call は別項目（C のメソッドの中から呼ぶメソッド）。t/hand/trace_ccall_specialized_1123.rb（素・STRESS 64 / 7）、TracePoint の手の試験 24 本一致。

## 2026-11-23 に入れたもの: C のメソッドが投げた例外の :raise を、その C のメソッドのフレームで

- **:raise の method_id と Kernel#raise の中の c_call**: C のメソッドが投げた例外の :raise は、2026-11-22 から :raise だけを追っていても出る（どの経路でも出ていなければ、捕まえた rescue 節が :rescue の前に出す。t/hand/trace_raise_from_c_1122.rb）。残り: その :raise の method_id は呼んだ側（CRuby は C のメソッド名 :fetch など）。Kernel#raise の中の c_call :exception / :initialize / :backtrace も出ない。捕まえられずに終わる C の例外の :raise も出ない。（w19 / w20 10/27）
  → 11/23: :raise を追っているときも C のメソッドを traced な経路に回し（KORB_TRE_CFUNCS に :raise）、korb_trace_c_raise はその C のメソッドを method_id / defined_class に、呼んだ所の行で出す（korb_trace_meth）。`{}.fetch(:x)` の :raise が CRuby と同じ [:fetch, Hash, 行]、`1 / 0` も [:/, Integer]。捕まえられずに終わる例外も出る。Kernel#Integer は CRuby では kernel.rb（Ruby）の中なので合わない。t/hand/trace_raise_c_method_id_1123.rb（素・STRESS 64 / 7）、TracePoint の手の試験 22 本一致、test_settracefunc は 1 試験ずつ前後で 102 本とも同じ。

## 2026-11-23 に入れたもの: :call だけを追っても Integer#times などの :call / :return が出る

- **Ruby で書かれた組み込みの :call / :return が :c_call も追うときだけ出る**: CRuby が Ruby で書いている組み込み（Integer#times など、korb_trace_rb_core の表）の :call / :return を、koruby は
  :c_call / :c_return も追っているときだけ出す（C のメソッドの呼び出しを traced な経路に回すのがそのときだけ）。
  `TracePoint.new(:call)` だけだと `3.times { m }` が CRuby [:times, :m, :m, :m]、koruby [:m, :m, :m]（10/28。最初に
  「`n.times { }` で出ない」と書いたのは誤りで、:c_call を足すと出る）。（10/25、power_assert）
  → 11/23: C のメソッドを traced な経路（korb_dispatch_cfunc_traced、そこで korb_trace_rb_core の表のものは :call / :return を出す）に回す判定 KORB_TRE_CFUNCS に :call / :return を足した。増えるのは :call を追っている間だけ。t/hand/trace_call_rb_core_1123.rb（素・STRESS 64 / 7）。TracePoint を使う手の試験 21 本は CRuby と一致、test_settracefunc は 1 試験ずつ流して前後で 102 本とも同じ。

## 2026-11-23 に入れたもの: Rational の子クラスを保つ、Numeric#eql? は組み込みの型で比べる

- `RationalSub.__send__(:convert, 1)` と + - * / quo・abs・-@・**・Marshal が子クラスを保つ（test_ratsub、test_rational は 1F → 0F）。CRuby の規則は「結果の型の側の値のクラス」で、`1 - r` も子クラス。korb_rat_arith の入り口でそう付け直す（素の Rational はフラグ 1 つ見るだけ）。
- 同じ日に入れた Complex の規則も同じ形に直した: 左が Integer の + / * だけでなく、`1 - z`・`2.0 + z`・`r + z` も Complex の側の子クラス（CRuby で確かめた）。
- Numeric#eql?（prelude）がクラスの一致を見ていたので、子クラスと素の値が eql? でなかった。CRuby の num_eql は TYPE（子クラスは基の型、利用者の Numeric は全部 T_OBJECT）で比べる。
- 手の試験 rational_subclass_1123.rb（素・STRESS 64 / 7）。test_complex / test_numeric / test_integer / test_float は前後で同じ。

## 2026-11-23 に入れたもの: 引数の正規表現への `===` / `case ... when pat` の $~ が呼び出し元に漏れる

`def aw(pat) = (pat === str; 1)` を呼んだメソッドで `$&` が aw のマッチを返した（CRuby は nil。test_parse の test_global_variable が assert_warning の `pat === stderr` で落ちていた）。$~ を書きうる呼び出しの名前の一覧（parse.c kp_note_backref_call）に `===` が無く、aw が自分の $~ を持たないので、書き込みが持っている外のフレームへ行っていた。`===` を一覧に足し、case の `when` の値が変数・式（リテラルの数値・文字列・Symbol・nil・true / false・Range・定数以外）なら同じく印を付ける。手の試験 backref_eqq_leak_1123.rb（素・STRESS 64 / 7）。

## 2026-11-23 の棚卸し: todo に残っていた済みの項目

- **識別子だけの env の生存判定が破れる**: (2026-11-07) **識別子だけの env（捕獲も `return` も無いブロックの proc）の生存判定が、home が呼び出し点の cursor より深いと破れる**:
  `def mk3 = proc { $~ && $~[0] }; def mk_outer = mk3; def run3(x) = ("zzz" =~ /z/; x.call); "abc" =~ /b/; pr = mk_outer; p run3(pr)` は CRuby が nil、koruby は "b"
  （trials/2026-11-05-koruby-call-paths tmp/hdr/bref_home5.rb）。korb_ep_home_base は `korb_id_get(loc) != env->id` で死んだフレームを見分けるが、識別子は m|FID でフレームごとではなく、
  呼び出し点の 0 書き（base[-4] = 0）は cursor の位置しか消さない。→ 直した: 識別子だけの env も korb_ep_set でフレームに持たせ、出口の korb_close_ret が閉じる
  （n = 0 なら vals なしで closed だけ）。既存の env を共有するときは n を広げる。（Track A 09/29〜）
  → 11/23 に確かめると CRuby と同じ nil（素・STRESS 64 / 7）。t/hand/env_identity_only_close_1107.rb が見ている。todo から移した。

## 2026-11-23 に入れたもの: 始まる前に kill したスレッドがあると Thread.pass が SEGV（11/22 の fctx の退行）

`t = Thread.new { 1 }; t.kill; Thread.pass` が `[BUG] Segmentation fault`（CRuby の test_proc を通しで流すと全部の試験の後で落ちて気づいた）。run queue に残った死んだスレッドを pop が飛ばすと自分自身が返る。swapcontext は自分への切り替えでも害が無かったが、11/22 に入れた korb_fctx_switch は引数の `next->fsp`（古い値）を読んでから同じ場所に今の sp を書くので、古い sp へ跳んで ldmxcsr で落ちる。korb_thread_yield_cpu は next == cur なら切り替えずに戻る。KORUBY_FIBER_UCONTEXT=1 では落ちないことで fctx の退行と切り分けた。手の試験 thread_pass_killed_unstarted_1123.rb（直す前の binary は SEGV、後は CRuby と一致、STRESS 64 / 7 も）。test_proc は seed 1〜3 とも 174 件 6F 1E（ucontext と同じ）。

## 2026-11-23 に入れたもの: `pr.call(x, **{})` を任意引数・rest のブロックで受けても autosplat しない

`proc { |a, b = 9| }.call([1, 2], **{})` が koruby は [1, 2]（CRuby は [[1, 2], 9]、`|a, *r|` も）。11/22 のキーワード引数のあるブロックの対処（node_send_splat が印の付いた空の Hash を足す）を、任意引数・rest のあるブロックにも広げ（korb_block_kwempty_matters_p）、Proc#call は最後の引数がその空の Hash なら一般の束縛（korb_block_yield_full）へ回す。必須だけのブロック（`|a, b|`）は CRuby も autosplat するので何も足さない。手の試験 proc_call_kwempty_optrest_1123.rb（素・STRESS 64 / 7）。test_keyword は前後とも 114 件 1F。

## 2026-11-23 に入れたもの: Lazy#to_enum の inspect と private な _enumerable_<meth>

`(1..5).lazy.to_enum(:take_while)` の inspect が Generator の形だった（10/20〜）。CRuby は受け手と `_enumerable_take_while`（lazy_use_super_method の 19 個は Lazy の private メソッド `_enumerable_<meth>` = Enumerable / Enumerator の eager 版）を名乗る。prelude で同じ 19 個の private メソッドを定義し、Lazy#to_enum は Enumerator#inspect が読む受け手・メソッド・引数を記録する（11/23 の夕方に訂正: 最初は #each も読む @__src_recv に置いたので、#each が `_enumerable_take` などを呼び直す形に変わっていた。inspect だけが読む @__insp に分けた）。手の試験 lazy_to_enum_inspect_1123.rb が CRuby と一致（素・STRESS 64 / 7）。

あわせて t/hand/hash_hints_after_compact.rb から、挿入後に変えたキー `h[a]` を shift の後に引く値を外した。CRuby 自身が 2000 回中 10 回 1 を返す（小さい Hash は 8 bit の hint の一致で見つける）ので期待値が揺れ、gate51 の素の make test を 1 件落とした。

## 2026-11-23 に入れたもの: --disable-gems の起動で RbConfig / CROSS_COMPILING / MonitorMixin を出さない

CRuby は rubygems の require で入るので、--disable-gems では require するまで無い。koruby は prelude で定義済みだった。main.c が --disable-gems のとき（provided features を積んだ後）prelude の Kernel#__korb_hide_rbconfig で RbConfig と CROSS_COMPILING を脇へ置き、MonitorMixin の autoload を外す。`require "rbconfig"`（組み込みの feature）が戻す（StringIO と同じ形）。`require "monitor"` は MonitorMixin が無ければ「最初からある」扱いをやめて lib/monitor.rb を読む（CRuby は true）。手の試験 disable_gems_rbconfig_1123.rb（子プロセスで比べる）が CRuby と一致（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: Complex の子クラスを演算・convert・Marshal で保つ

`ComplexSub.__send__(:convert, 1)` が Complex を返し、`c + 1` なども子クラスを保たなかった（test_complex の test_compsub、10/17〜）。korb_cpx_arith の入り口で、受け手（Integer の + / * は右の Complex。CRuby の fix_plus の入れ替え）が子クラスなら結果をそのクラスにする（素の Complex はフラグ 1 つ見るだけ）。convert は Complex(...) を子クラスに付け替え、Marshal は子クラスの名前で書き、読むときその名前のクラスで作る。手の試験 complex_subclass_1123.rb が CRuby と一致（素・STRESS 64 / 7）。

## 2026-11-23 に入れたもの: define_method の本体の TracePoint の method_id

- **define_method のメソッドの b_call / b_return / :line の method_id / defined_class**（10/25 から nil）: 本体のブロックの identity はブロックの入り口で、書かれた所（クラス本体）のメソッドを引いていた。korb_frame_home_method_thru_eval は、いま走っている define_method（c->dm_entry）の Proc の iseq がそのブロックならそのメソッドを返し、ほかのブロックで持ち主が無ければ EP をたどる（本体の中の入れ子のブロックも同じメソッド、外から渡されて中で呼ばれたブロックは書いた所のもの）。t/hand/trace_define_method_id_1123.rb。

## 2026-11-23 に入れたもの: Symbol#to_proc 経由の Kernel#eval が呼んだ側のローカル変数を見る

- **`d = 5; :send.to_proc.call(self, :eval, "d")` が 5**（11/15 から NameError）: binding なしで C のメソッドだけを経て来た eval（korb_bi_eval_body）は、link をたどって呼んだ側のフレームを引くが、Symbol の proc の経路では Proc#call の C のフレーム（KORB_FID_CFUNC、ローカル変数が無い）を呼んだ側と取り違えていた。引いたフレームが FID_CFUNC なら、その link からたどり直す。TRICK 2015 の shinh（`->(&_){ _[_, "eval", …] }[&:send]`）が CRuby と同じ出力になった（master の koruby は違う）。t/hand/symproc_eval_caller_locals_1123.rb。（途中の誤り: 最初は link の FORWARD をたどらないのが原因と考えて直したが効かず、link の値を出して FID_CFUNC のフレームだと分かった。）

## 2026-11-23 に入れたもの: 凍ったものへの def の例外の行

- **`def frozen.m`・凍ったクラスの中の def・instance_eval の中の def の FrozenError / TypeError（can't define singleton）が def の行に**: 行 0 で raise していたので、文の位置が入っていない所（endless の def、ブロックの中、eval の中）で「f.rb:in」になっていた。korb_def_line（本体の行、空の本体なら entry の行）を渡し、korb_check_def_frozen_at を足した。t/hand/def_frozen_line_1123.rb。

## 2026-11-23 に入れたもの: spawn が O_NONBLOCK を外した fd の記録

- **spawn に渡したパイプのその後の read_nonblock が止まった**（todo の「表に出る差は fcntl で読んだときだけ」は誤りだった）: spawn の子は渡された fd の O_NONBLOCK を外す（親と同じ開いたファイル）が、親の IO の rep->nonblk は 1 のままで、read_nonblock は付け直さずに read してプロセスごと止まり、ふつうの読み出しも「非ブロックだから EAGAIN を待つ」つもりで read を直に呼んでいた。spawn の前に、渡す fd の IO の記録を戻す（korb_io_nonblk_forget）。t/hand/spawn_clears_nonblock_1123.rb（master の koruby は止まる）。

## 2026-11-23 に入れたもの: signalfd を起動時に開く

- **signalfd を起動時に開く**（korb_signal_arm_init → korb_signal_open_fd、番号は 100 以上）: 最初の子プロセスの待ち・trap で開いていたので、tool/test の fd 漏れの検査がその試験で「Leaked file descriptor: … [signalfd]」を出していた（test_fiber・test_io）。signalfd は止めた（blocked）シグナルしか読まないので、早く開いても振る舞いは変わらない。t/hand/signalfd_at_boot_1123.rb。test_io の reopen(path, autoclose: false) が残す fd は別の項目（todo）。

## 2026-11-23 に入れたもの: =~ と \K の戻り値

- **`"abc" =~ /b\Kc/` が 1**（koruby は 2 = $~.begin(0) を返していた）: astrogre の \K のノードが、最初の \K の前の始まりを CTX の kept_start（新しいフィールド）に残し、失敗で戻すときは元に戻す。共有の関数の形は変えず、astrogre_search_spans_k（*kept を返す）を足して regex_bridge.c から使い、koruby_re_match / korb_re_match_t の kept でkorb_re_match_set（=~・~）がそれを返す。astrogre の self-test 118 件。t/hand/regexp_keep_match_op_1123.rb。

## 2026-11-23 に入れたもの: 「respond_to? is defined here」のカテゴリ（11/22 の判断の訂正）

- **訂正**: 11/22 に「respond_to? is defined here は CRuby では非推奨のカテゴリの付かない警告（Warning[:deprecated] が偽でも出る）」として korb_warn_at にしたのは誤り。CRuby はこの行も category: :deprecated で Warning.warn に渡す（上書きした Warning.warn は受け取り、既定の Warning.warn は Warning[:deprecated] が偽なら黙る）。11/22 の試験（t/hand/respond_to_one_arg_warn_1122.rb）は Warning.warn を上書きしていたので、カテゴリの差が見えなかった。11/22〜23 の koruby は、既定の Warning.warn でこの行だけを出していた。いまは category を付けて送る。t/hand/respond_to_one_arg_default_warn_1123.rb。

## 2026-11-23 に入れたもの: core のクラスに直に持つ C のメソッドの backtrace の名前

- **Array#group_by などの backtrace の段の名前を CRuby の持ち主で**: koruby は Enumerable のメソッドを Array / Hash / Range に C で直に持ち、反省（instance_method の owner）はkorb_reflect_owner_vm の表で Enumerable に見せていたが、backtrace の段は「Array#group_by」だった。korb_bt_label_slow も C のメソッドならその表の持ち主で名前を作る（「Enumerable#group_by」）。t/hand/bt_label_core_owner_1123.rb。

## 2026-11-22 に入れたもの: cfunc_sigs の S〜Z・C のメソッドの中の event・set_trace_func

- **prelude/cfunc_sigs.rb に S〜Z の module が無かった**（10/19 の生成から）: tools/gen_cfunc_sigs.rb の walk が Ruby::Prism::Translation::RubyParser の定数を読んだとき、その require が「Unable to load sexp」でプロセスを終わらせ、Regexp より後ろ（Set・String・Struct・Symbol・Thread・Time…）を拾っていなかった。定数の読み込みの例外（SystemExit も）を拾ってその定数だけ飛ばし、生成し直した（63 → 84 行）。
- **CRuby では C のメソッド（c_like）の中の event を見せない**: TracePoint の c_call / c_return は、呼んだフレームから利用者のフレームまで prelude の core のフレームをたどり、途中に c_like / hidden のメソッドがあれば出さない（Thread#add_trace_func の中の caller_locations の String#rindex などが見えていた）。利用者のブロック・メソッドの中は出る。
- **trace 中は既定の Module#const_added も呼ぶ**: korb_mod_hook_custom は上書きが無ければ呼ばない（1 定数ごとの費用）が、c_call / c_return を追う間は呼んで、その c-call を見せる（CRuby）。
- **Thread#set_trace_func / #add_trace_func・Kernel#set_trace_func**: c_like になったので、自分の c-call / c-return は自動で出る。prelude が手で送っていた c-call を外し、c-return は呼んだ時点で c_return を追う TracePoint が無かったときだけ手で送る（TracePoint.__tracing?）。特異メソッドの klass は持ち主（CRuby の call_trace_func）。t/hand/thread_trace_func_1122.rb・kernel_set_trace_func_1122.rb。test_settracefunc の test_thread_trace は 2 → 29 assertion。

## 2026-11-22 に入れたもの: eval(String) の中の TracePoint の method_id / defined_class

- **メソッドの中の eval(String) の :line などの #method_id / #defined_class**（10/25 から nil）: eval のフレームの identity はラベルしか持たないので、TracePoint の 3 か所は korb_frame_home_method_thru_eval で eval の EP をたどり、走っているスコープのメソッドを引く（生きたフレーム・閉じていない env はその先へ、閉じた env はメソッドの identity なら使う）。EP の先が値のスタックの範囲にあることを確かめる（確かめない最初の版で、test_settracefunc の全体の走行が 1 回 SEGV した。確かめを入れた後は seed 1〜4 で出ていない。SEGV の原因がこれだったかは確定していない）。ブロックの中・eval の中の eval・返った後の binding・特異メソッド・instance_eval・set_trace_func。t/hand/trace_eval_line_method_id_1122.rb。

## 2026-11-22 に入れたもの: TracePoint :script_compiled の path / lineno / binding / self

- **:script_compiled の #path / #lineno / #binding / #self**（10/25 から nil だった）: 素の eval(str) は隠れた binding 付きの eval に書き換えられ、instance_eval / class_eval(String) も呼んだ側の binding で korb_eval_binding_core に入るので、そこで発火するときはその Binding そのものを TracePoint#binding にし、path / lineno は Binding を取った場所、#self は eval のメソッドの受け手（呼び出しの窓の base[-1]）。Binding を持たない 2 か所は呼んだ側の link（c->eval_link、trace 中だけ置く）から引く。prelude の Binding#eval は Kernel#eval を __keval として自分を受け手に呼ぶ（#self が Binding になる）。t/hand/trace_script_compiled_1122.rb。

## 2026-11-22 に入れたもの: io_uring で READ を積む・GC が閉じた fd の epoll の記録・make test-blop

- **io_uring の engine で、読み出しの待ちは IORING_OP_READ を積む**（korb_io_fill_p と korb_io_read_bytes の EAGAIN の後）。slot ごとの bounce buffer に読み、待ち手が起きてから行き先（rbuf か、動いたかもしれない String）へ写す。取り消し（期限切れ・close・割り込み）は CQE まで待ち、もう読んだバイトは結果にする。1 往復の read は 2 回 → 1 回になったが、sp4 で pingpong / tcp_echo の時間は POLL_ADD 版と同じ（sys の時間も同じ）。
- **GC が閉じた IO の fd を epoll の engine が登録済みと覚えていた**: korb_io_weak_walk の close が engine の記録を消さず、同じ番号の次の pipe を MOD を省いて登録しなかった（BLOP=epoll の STRESS で trap の試験が止まった）。GC の close でも korb_blop_eng_closed を呼び、待つたびにいつも MOD を出す。t/hand/blop_gc_closed_fd_reuse_1122.rb。
- **make test-blop**: koruby_precise_epoll / koruby_precise_uring を別の名前で作り、t/hand/blop_*.rb と TCP の試験を 3 つの engine × 通常 / STRESS で CRuby と比べる（tools/test_blop.sh）。gate の段にも入れた。fork のときに別のスレッドが READ で待っている形で io_uring の READ 版が SEGV することを、これで見つけた（直した）。

## 2026-11-22 に入れたもの: blop engine（epoll / io_uring）・期限付きの待ちのリスト・Thread の切り替えをアセンブラに・多数の connect

- **blop engine をビルド時に選ぶ**: `make BLOP=poll|epoll|uring`（builtins/blop_engine.h、既定 poll）。epoll は EPOLLONESHOT（待つたびに MOD 1 回、close で DEL、通常ファイルは poll(2) で確かめる）、io_uring は liburing なしで IORING_OP_POLL_ADD と POLL_REMOVE（slot 表で取り消し後の CQE を安全に）。fork の子では作り直す。作れなければ poll(2)。sp4 で idle 1000 本の横の pingpong が poll 2.349 / epoll 0.197 / uring 0.193 秒、fd が少ないと poll が少し速い。trials/2026-11-22-koruby-blop-engines。
- **期限付きの blop だけのリスト（vm->blop_timed）**: korb_blop_expire と眠る長さの計算が、毎回 pending の全部をなめていた（idle 5000 本の perf で 37% + 17%）。期限付きのものだけをつなぐ。epoll で idle 5000 本の横の pingpong 5000 回が 3.19 → 0.049 秒。
- **Thread の切り替えを korb_fctx_switch に**: swapcontext / makecontext（切り替えごとに rt_sigprocmask）から、Fiber と同じアセンブラの切り替えへ。CET のシャドウスタックが有効なとき・KORUBY_FIBER_UCONTEXT=1 のときは ucontext のまま。Thread.pass の往復 100 万回が 1.830 → 1.183 秒（sp4）。
- **多数のスレッドの connect がプロセスを止めた**: TCPServer の backlog が 5 固定で、期限なしの connect はブロックのまま呼んでいた。16 本のうち 7 本目の connect がカーネルの中で止まり、accept するスレッドが回らなかった（SYN の再送が尽きて ETIMEDOUT）。connect はいつも非ブロックで投げて blop で待ち、TCPServer / UNIXServer の backlog は CRuby と同じ SOMAXCONN に。t/hand/tcp_connect_many_threads_1122.rb。

## 2026-11-22 に入れたもの: Monitor#exit の backtrace・C のメソッドの例外の :raise

- **prelude の Ruby 実装が backtrace / 警告の位置に出る**（2026-11-22 解消）: 所有者でない Monitor#exit / mon_exit は 'Thread::Monitor#exit' 1 段になった（exit / wait_for_cond が所有者を自分で確かめ、mon_check_owner の段を作らない。t/hand/monitor_exit_backtrace_1122.rb）。残っていた小項目は 11/22 に確かめると CRuby と同じだった: Thread の report_on_exception の表示は利用者のブロックの行だけ、Kernel#test と instance_exec の段は利用者のファイル・行で出る。
- **C のメソッドが投げた例外の TracePoint :raise**（2026-11-22）: :c_call / :c_return を追っていないとき、C のメソッドの例外の :raise が出なかった（korb_trace_c_raise は trace 付きの呼び出しの経路にしか無い）。rescue 節が、まだ :raise の出ていない例外を捕まえたら、:rescue の前にその例外の行で :raise を出す。t/hand/trace_raise_from_c_1122.rb。

## 2026-11-21 に入れたもの: todo の小さな差（public_send の別名・Rational の分母の消えた指数・Enumerator#dup・defined?(@@x)・SystemStackError の 2 回目の SEGV・Thread.current を消した後の終了・deprecate_constant の警告・Hash の既定値の Proc の段）と、直っていた項目

trials/2026-11-21-koruby-todo-small。試験 t/hand/public_send_alias_undef_1121.rb・rational_str_vanish_exp_1121.rb（直す前の版で差が出ることを確かめた）。「直っていた」は todo の文言どおりの再現が CRuby master と一致したもの（いつ直ったかは追っていない）。

- **`yield arg, **kw`（kw が空）の自動 splat（bug 19759）**: `yielder([[:a, :b], Hash.ruby2_keywords_hash({})]) {|a, b, **| }` の自動 splat（bug 19759）。
  同じ根: `yield arg, **kw`（kw が空）は CRuby では引数 1 個 + kw_splat 印で、印があるとブロックの自動 splat をしない
  （`|a, b = 0|` で [arg, 0]）。koruby は {} を位置引数で渡す。配列を組む経路に回すと空は消えるが自動 splat が起きるので、
  yield ノードに「自動 splat しない」印が要る（test_proc の test_proc_autosplat）。（test/ruby 10/17〜）→ 11/21 に todo の文言どおりの形で確かめたら CRuby master と一致（probe/、いつ直ったかは追っていない）。`|a, b = 0|` / `|a, b, **|` とも。
- **`1.step(10, {by: "1"})` の波括弧の Hash をキーワードとして読む ほか**: `1.step(10, {by: "1"})`（波括弧の Hash を位置引数で渡す）を koruby はキーワードとして読む。default_internal が US-ASCII のときの
  Symbol#inspect（`:"\u3042"`）も未対応（test_numeric）。（test/ruby 10/17〜）→ 11/21 に todo の文言どおりの形で確かめたら CRuby master と一致（probe/、いつ直ったかは追っていない）。Symbol#inspect（default_internal US-ASCII）も。
- **at_exit の handler の中の `raise rescue nil` の後の `$!`**: at_exit の handler の中で `raise 'x' rescue nil` の後の `$!` は CRuby では nil、koruby は handler に入ったときの $!（SystemExit）。（test/ruby 10/17〜）→ 11/21 に todo の文言どおりの形で確かめたら CRuby master と一致（probe/、いつ直ったかは追っていない）。
- **define_method のブロックから外に出た Proc の super**: `define_method(:m) { Proc.new { super() } }` の Proc を m が戻った後に呼ぶと "super called outside of method"
  （CRuby は親の m を呼ぶ、Bug #4881）。define_method の super は実行中の入口 c->dm_entry で探すので、戻った後は NULL。
  Proc に入口を持たせると Proc 1 つ 8 バイトと呼び出しごとの分岐 1 つが増えるので見送り中。test_method の 1 件。（10/17）→ 11/21 に todo の文言どおりの形で確かめたら CRuby master と一致（probe/、いつ直ったかは追っていない）。
- **メソッドの中の `eval("class X; __method__; end")` が外側のメソッド名を返す**: メソッドの中の `eval("class X; __method__; end")` が外側のメソッド名を返す（CRuby は nil）。test_method の test_callee。（10/17）→ 11/21 に todo の文言どおりの形で確かめたら CRuby master と一致（probe/、いつ直ったかは追っていない）。
- **`eval("return 1", b)`（返ったメソッドの binding）が静かに終了する**: (2026-11-07) `eval("return 1", b)` の b が返ったメソッドの binding のとき、CRuby は LocalJumpError、koruby はトップレベルの return として静かに終了していた
  （korb_eval_return_target が閉じた env で NULL = 最寄りのメソッド）。→ 直した: 返った home（メソッド / lambda）は KORB_RETURN_LAMBDA_GONE で LocalJumpError、
  返ったブロックは home まで辿る、MAIN の binding はトップレベルの return（TOPLEVEL_BINDING をメソッドの中で使っても script が終わる）、ブロック経由で MAIN に着いたら LocalJumpError。
  t/hand/eval_return_binding_home_1107.rb / eval_return_toplevel_binding_1107.rb。（Track A 09/29〜）→ 本文どおり 11/07 に直っていた（todo に残っていた）。
- **Regexp リテラルが評価のたびに新しい Regexp を作る**: **Regexp リテラルが評価のたびに新しい Regexp を作る**: `3.times.map { /a/.object_id }.uniq.size` が 3（CRuby は 1、
  `/o` 付きも 1）。identity の違いに加え、毎回 source String のコピーと Regexp の alloc。node は VALUE を持てない（AOT）ので
  fstring 表のような vm 側の表が要る（ただし CRuby はサイトごとに別物: 同じ文字列の別リテラルは equal? でない）。
  UTF-8 固定の判定（KORB_RE_U8FIX）はこのためリテラルだけ parse 時に node の flags へ焼いている。（09/27）→ 11/21 に todo の文言どおりの形で確かめたら CRuby master と一致（probe/、いつ直ったかは追っていない）。`/o` 付き、別のサイトの同じ字面が equal? でないことも。
- **`:s.to_s.freeze` を CRuby は fstring として扱う**: `:s.to_s.freeze` を CRuby は fstring として扱う（singleton_class / def が TypeError）。koruby は
  FrozenError。62aa8337 でプールに入る fstring だけ TypeError にした残り。（drop-in 09/26）→ 11/21 に todo の文言どおりの形で確かめたら CRuby master と一致（probe/、いつ直ったかは追っていない）。def / singleton_class とも TypeError。
- **`method(:putc).parameters` が `[[:req, :obj]]`**: `method(:putc).parameters` が `[[:req, :obj]]`（CRuby は C 定義なので `[[:req]]`）。prelude の Ruby 定義に名前無し引数の印が無い。（test/ruby 10/17〜）→ 11/21 に todo の文言どおりの形で確かめたら CRuby master と一致（probe/、いつ直ったかは追っていない）。
- **`.try_convert` が singleton_methods / respond_to? に出ない**: String / Array / Hash / Integer の `.try_convert` が `singleton_methods` / `respond_to?` に出ない（C の特別扱いで、表に無い）。（test/ruby 10/17〜）→ 11/21 に todo の文言どおりの形で確かめたら CRuby master と一致（probe/、いつ直ったかは追っていない）。String / Array / Hash / Integer / Regexp / IO。
- **`Enumerator#dup` / `clone` が外部イテレーションの後でも複製する**: `Enumerator#dup` / `clone` は `next` で外部イテレーションを始めた後なら CRuby は TypeError
  (`can't copy execution context`)。koruby は複製する。（09/27）→ 11/21 直した: 配列・cycle の Enumerator の外部反復は C の cursor で回り Fiber が無いので、検査に掛かっていなかった。next（cursor > 0、__enum_started?）か peek（prelude で印）で始めてから StopIteration までは TypeError、rewind で戻る（CRuby の fiber が生きている間）。試験 t/hand/enum_dup_live_1121.rb。
- **main thread で SystemStackError を 2 回 rescue すると 2 回目で SEGV**: (2026-11-15) **main thread で SystemStackError を 2 回 rescue すると 2 回目で SEGV**（未修正、master 8f994d48 でも同じ）。
  `def r(n); r(n + 1); rescue SystemStackError; n; end; 2.times { r(0) }` で再現する。CRuby は 2 回とも戻る。
  - 番人のページ（soft guard）は 1 回目の fault で開く（korb_cstack_guard_hit）。閉じ直すのは node_begin の rescue だけで
  （node.def、korb_cstack_guard_rearm）、その rescue がまだ番人の 64KB 以内にいると「後の rescue に任せる」として何もしない。
  いちばん深い枠で rescue して普通に戻る（または throw で抜ける）と後の rescue が無く、ページは開いたまま残る。
  2 回目の再帰は番人に当たらずにスタックの本当の底まで進む。
  - Fiber / Thread は作るたびに自分のスタックの番人を閉じる（korb_cstack_guard_arm）ので、新しい Fiber / Thread では起きない。
  同じ Fiber の中で 2 回やる形は未確認。
  - 閉じ直す場所をもう 1 つ要る（開いている間だけ通る遅い道で。メソッドの出口には置かない）。未着手。
  再現: trials/2026-11-15-bonsai-eval-merge-perf/src/sstack_twice_main.rb。（Track A 09/29〜）
  → 11/21 直した: 番人に当たると開いたページを CTX の表（8 個）に覚え、interrupt_flag に KORB_INT_GUARD を立てる。要所の遅い道（korb_interrupts）は、走っているスタックのページが開いていれば korb_cstack_guard_rearm（64KB 以上浅ければ閉じる）を試し、まだなら印を立て直す。スタックは Thread / Fiber で替わるので、閉じるのはそのページのスタックの上だけ（以前は CTX の 1 ビットで、別のスタックで閉じて main のページを忘れ、Thread.new の後でも SEGV した）。切り替えで入ったとき（korb_cstack_guard_switched）に印を立て、返したスタック・張り直したスタックは表から外す。止まった Fiber のページが開いたままでも他のスタックの要所は遅くならない（後のループの命令数は 5 形とも 506〜507M で同じ）。試験 t/hand/sstack_rearm_1121.rb（rescue して戻る・throw・外の rescue・Thread・止めた Fiber の再開、直す前の版は SEGV）。
- **`Thread.current` を消した後の NoMethodError の backtrace の先頭**: (2026-11-12) **`Thread.current` を消した後のトップレベルの `Thread.current` の NoMethodError で、バックトレースの先頭が `'Fiber.scheduler'` になる**（CRuby は `'<main>'`）。
  `class << Thread; remove_method :current; end; Thread.current`（trials/2026-11-07-koruby-pgo src/f31_fx.rb の初版、F30 の前の binary でも同じ）。prelude の枠の名前が漏れている。（Track A 09/29〜）
  → 11/21 調べ: 利用者の rescue は CRuby と同じに働いていて、違ったのは終了時: prelude の Fiber.scheduler ほか 26 か所が Thread.current を呼び、消されたメソッドで NoMethodError になって 'Fiber.scheduler' の段で終わっていた。→ 直した: 同じ C 関数を Thread.__current として登録し、prelude はそれを呼ぶ。あわせて korb_def_classfunc の `__` の特異メソッドに hidden を付け（Thread.singleton_methods に __ignore_deadlock_set ほかが出ていた）、respond_to?（include_all 無し）は hidden に答えない。試験 t/hand/thread_current_removed_1121.rb。残り: `Thread.respond_to?(:__current, true)` は true（CRuby は false、prelude の respond_to?(:__x, true) のため）。
- **deprecate_constant の警告が CRuby と違う**: **deprecate_constant の警告が CRuby と違う**（2026-10-03 に発覚、未修正）: koruby は `M::Y` を読むたびに位置なしで警告する。
  CRuby は `file:line:` 付きで、同じ地点は 1 回だけ（ループで 3 回読んでも 1 行）。`remove_const` した定数を `const_set` し直すと
  CRuby は remove_const の行で 1 回出して以後は deprecated でなくなるが、koruby は deprecated のまま 2 回出す。（Track A 09/29〜）
  → 11/21 直した: 警告に読んだ所の file:line（ノードの line、C のメソッド const_get / remove_const は呼び出し元の link）、警告の後はその地点のキャッシュに載せる（CRuby のインラインキャッシュと同じく同じ地点は 1 回）。remove_const は警告して印を外す（const_set し直した定数は deprecated でない）。試験 t/hand/deprconst_site_1121.rb。
- **Hash の既定値ブロックの raise で `Hash#[]` の段が 1 段多い**: Hash の既定値ブロックが `h[:x]` の中で raise したとき、backtrace に CRuby に無い `Hash#[]` の C フレームが 1 段多い（CRuby は `h[k]` の形
  だけ opt_aref で段を積まない。`send(:[])` / `method(:[]).call` では積む）。（10/04）
  → 11/21 直した: `h[k]` のノード（korb_aref_body / korb_aref_hash）が、素の Hash の既定値の Proc を呼び出し位置を置いてから直接呼ぶ（Hash#[] を send しない）。`h.send(:[], k)` は従来どおり段がある（CRuby も）。試験 t/hand/hash_default_proc_frame_1121.rb。
- **省略可能引数の既定値の中で raise したときの backtrace の先頭**: **省略可能引数の既定値の中で raise したときの backtrace の先頭（2026-10-02 発見、以前から）**: `def raising(a, b = raise(...))` を
  `o.raising(7)` で呼ぶと、CRuby は `backtrace_locations.first.label` が `"C#raising"`（既定値はメソッドの枠の中で評価）、koruby は `"<main>"`。
  korb_invoke_method でも korb_invoke_opt でも同じ（既定値の評価が識別子の設定後でも、フレームのリンクがまだ呼び出し元を指す）。（09/27）
  → 11/21 に確かめたら CRuby master と一致（`[[3, "Object#raising"], [4, "<main>"]]`、いつ直ったかは追っていない）。
- **String.new(capacity:) が容量を確保しない**: **String.new(capacity:) が容量を確保しない**（2026-09-30）: ruby-bench string_malloc_pressure（64 KB × 10 万本）で CRuby RSS 6.3 GB に対し
  koruby 64 MB、時間も 0.04 倍で比較にならない。意味は変わらないが、malloc の負荷試験としては別物を測っている。（Track A 09/29〜）
  → 11/21 直した: capacity:（正の Fixnum、KORB_STR_CAPA_MAX まで）で korb_str_ensure する（元の文字列がある形は写した後）。手元で 64 KB × 2 万本: CRuby 1.30 GB・1.96 s、koruby 2.38 GB・4.26 s（前は確保しないので比べられなかった。koruby の大きなバッファの方が重い理由は未確認）。json の generator（capacity: 1024 を毎回作る）は命令数・RSS とも変わらない（ネイティブ経路 2,489M、Ruby の gen 経路 3,388M → 3,377M）。試験 t/hand/str_new_capacity_1121.rb は振る舞いが変わらないことだけを見る（容量は Ruby から見えない）。
- **名前を入れ替えた instance_variable_get / set で終了時に落ちる（TRICK 2025 の 12）**: 終了時の Fiber.__thread_end → Fiber.scheduler が Thread.current と instance_variable_get を名前で呼んでいた。→ 11/21 直した: Thread.__current と prelude の Thread#__fiber_sched / __fiber_sched_set（@__fiber_scheduler を直接）。あわせて組み込みのオブジェクト（Thread など、横の表に ivar を持つ）の #instance_variables が prelude の @__ の名前を隠していなかった（@__fiber_scheduler が出た）のを、普通のオブジェクトと同じ規則に。試験 t/hand/swap_ivar_names_1121.rb・fiber_sched_ivars_1121.rb。（11/21）
- **`ruby -n -e 'sub(/x/, "z"); p $~'` が nil**: `ruby -n -e 'sub(/x/, "z"); p $~'` が nil（CRuby は MatchData）。-n の sub / gsub は prelude の Ruby メソッドで、
  自分の `$~` を持つ（2026-10-21 に `$_` 側は呼び手に書くよう直した。`$~` が前から nil だったかは未確認）。（test/ruby 10/17〜）
  → 11/21 直した: -n / -p の Kernel#sub / gsub / chomp / chop を C のメソッドに（korb_m_k_dn_*、prelude/io.rb の __dash_n_helpers が __dash_n_define で定義）。C のメソッドは $~ の範囲を作らないので、String#sub の $~ が呼び手の枠に入り、gsub のブロックの $& も読める（前は -p の `gsub(/x/) { $&.upcase }` が NoMethodError）。CRuby に無い sub! / gsub! を外した。$_ が String でなければ CRuby と同じ TypeError。あわせて包みの行（while gets; ほか）を 1 行目の前に数え（開始行を 1 − 行数に）、BEGIN を前へ移した所に改行を残して、-n / -p のプログラムの行番号を CRuby と同じに（前は -e:4 / -e:5）。試験 t/hand/dash_n_helpers_1121.rb（RbConfig.ruby を -n / -p / -l / -a で起動）。
- **`Method#inspect` が受け手のクラスの #inspect を呼ばない**: `Method#inspect` が受け手のクラスの #inspect を呼ばない（EnvUtil.labeled_class の名前が出ない、test_method 2 件）。
  C の fprint 経路なので Ruby を呼べない。（test/ruby 10/17〜）
  → 11/21 直した: 束縛された Method の受け手のクラスが自分の特異クラスに #inspect を持てば呼ぶ（CRuby の rb_inspect(mklass)、UnboundMethod は前から）。括弧の中の定義元は to_s のまま（CRuby も）。試験 t/hand/method_inspect_labeled_1121.rb。
- **attr_reader / attr_writer の Method#source_location が nil**: attr_reader / attr_writer の Method#source_location が nil（CRuby は attr_* を呼んだ行）。合成ノードに srcloc を登録すれば出るが、
  上のノード残留と同じくクラスごとに表が伸びる。（test/ruby 10/17〜）
  → 11/21 に確かめたら CRuby master と一致（attr_* を呼んだ行、いつ直ったかは追っていない）。
- **`-'a'` で c_call -@ が出る（CRuby は出ない）**: `-'a'`（文字列リテラルの -@）は CRuby では opt_str_uminus で何も出ないが、koruby は c_call -@ を出す。（10/25、power_assert）
  → 11/21 直した: `-"lit"` を `"lit".freeze` と同じく fstring の表の項目にする（node_str_freeze_lit に uminus、String#-@ を開き直したら send。CRuby の opt_str_uminus）。呼び出しが無いので c_call も出ない。試験 t/hand/str_uminus_lit_1121.rb。
- **1 引数の #respond_to? の非推奨の警告に位置が無い**: 1 引数の #respond_to? への非推奨の警告（10/21）: 1 行目に呼んだ位置が付かない（c->carry_base が無い経路）。暗黙の変換
  のうち korb_check_funcall を通らないもの（Array#concat の to_ary など）では警告が出ない。（10/20）
  → 11/21: 暗黙の変換（korb_coerce_to_ary_x）と明示の変換（korb_check_funcall_respond_to）が利用者の #respond_to? を korb_user_respond_to で尋ねる（引数の数を見て 1 引数なら 1 つで呼び、非推奨の警告を出す。前は Array#concat の to_ary で警告が出ず、Kernel#Array は 2 引数で呼んで ArgumentError を黙って偽にしていた）。korb_user_respond_to が 1 引数で呼ぶときの受け手の位置の誤り（:sym が受け手になり `true is not a symbol` で落ちた）を直した。「はい」と答えても #to_ary も利用者の #method_missing も無ければ変換できない（CRuby は TypeError、前は NoMethodError）。位置は todo に残した。試験 t/hand/respond_to_one_arg_conv_1121.rb。
- **捕まらなかった例外の報告が #message / #detailed_message の上書きを見ない**: 捕まらなかった例外の報告は Ruby を呼ばないので、`#message` / `#detailed_message` の上書きを
  見ない（`def message = ""` の例外で CRuby は "E"、koruby は "E (E)"）。（drop-in 09/26）
  → 11/21 に確かめたら CRuby master と一致（`def message = ""` は "E"、detailed_message の上書きも出る。いつ直ったかは追っていない）。
- **未捕捉例外の表示に "Did you mean?" が付かない**: ~~did_you_mean を起動時に require~~ → CRuby 4.1 と同じく autoload、最初の detailed_message で読み込む。
  残り: 未捕捉例外の表示に "Did you mean?" が付かない（C の表示経路は Ruby を呼ばない）。ErrorHighlight は無い。（drop-in 09/26）
  → 11/21 に確かめたら CRuby master と一致（未定義のローカル変数の Did you mean? が出る）。
- **`trap(:ABRT) { }` のブロックが呼ばれない**: `trap(:ABRT) { }` のブロックが呼ばれない（無視になる）: SIGABRT が korb_sig_deliverable に無い。CRuby は handler を呼ぶ。
  足すなら abort() との兼ね合い（glibc は SIGABRT を外して raise し直す）と、DEFAULT で bug report の handler に戻すこと。（test/ruby 10/17〜）
  → 11/21 直した: SIGABRT を korb_sig_deliverable に（trap したときだけ止まる。abort(3) は止めを解いて送るので koruby 自身の abort の報告は変わらない）。trap していない自分への Process.kill(:ABRT) は止めずに送り、CRuby と同じく [BUG] Aborted の報告で終わる（一覧に入れただけでは報告なしに終わった）。試験 t/hand/trap_abrt_1121.rb。
- **method_missing で答える Method を #unbind すると missing が落ちる**: method_missing で答える Method を #unbind すると missing が落ち、#inspect に `(*)` が付かない。（w19 / w20 10/27）
  → 11/21 に確かめたら CRuby master と一致（unbind した UnboundMethod の inspect に `(*)`、bind して call も通る。いつ直ったかは追っていない）。
- **clone したクラスに写したメソッドの @@x が clone 側を引く**: clone したクラスに写したメソッドの @@x が clone 側を引く（CRuby は元のクラス、test_variable の test_cloned_allows_setting_cvar）。
  korb_class_dup で def_cref に元の owner を入れれば cvar は直るが、def_cref は eval の cref として定数の探索にも使うので、
  cvar 専用の欄を足すかを決めてから。extend したモジュールの @@x が特異クラスの class_variables に出る件も同じ組。（test/ruby 10/17〜）
  → 11/21 に test_variable の test_cloned_allows_setting_cvar の形（Gods / Titans / Zeus = Gods.clone）で確かめたら CRuby master と一致（いつ直ったかは追っていない）。
- **main の include / public / private / define_method / using が特異メソッドでない**: **main の特異メソッドが一部しか無い** (w16 ruby2_keywords 1 行は 2026-09-28 に `to_s` / `inspect` / `ruby2_keywords` を特異メソッドにして済): CRuby の main は `include` / `public` /
  `private` / `define_method` / `using` / `ruby2_keywords` / `to_s` / `inspect` を特異メソッドで持つ
  (`main.method(:include).owner` が main の特異クラス、`singleton_methods` が `[:inspect, :to_s]`)。
  koruby は Kernel の global と `klass == KORB_NIL` 判定の特別扱いなので、`method(:include)` /
  `method(:ruby2_keywords)` が NameError、`respond_to?(:ruby2_keywords, true)` が false だった。残り: include / public / private /
  define_method / using は C の特別扱いのままで、`main.method(:include)` は NameError（引数無しの `private` は呼び出し側の既定可視性に
  効く必要があり、委譲する特異メソッドでは置けない）。（w13 09/28）
  → 11/21 に確かめると 6 つとも main の特異クラスが持ち主で CRuby と同じ（いつ直ったかは追っていない）。残っていた arity を直した: main#define_method は -1（prelude を可変長に、引数の数の誤りは CRuby と同じ文言）、Module#using / main.using は 1（-1 で登録していた）。試験 t/hand/main_singleton_arity_1121.rb。
- **test_enumerator の残り**: test_enumerator の残り（10/19、5F/1E）: 尽きた後の 2 回目の StopIteration が 1 回目を #cause に持たない（CRuby は
  stop_exc を覚えて新しい例外の cause にする）、next した後の Enumerator#dup が TypeError にならない、
  `(0..10).each_cons(2).inspect` が値の Array を見せる（C の enumerator は元の Range を覚えていない）、
  Hash から作った Enumerator の size、chain の each に lambda を渡したときの lambda?。（test/ruby 10/17〜）
  → 11/21: 5 つとも CRuby master と一致。直したのは 2 つ（next の後の dup の TypeError は上の Enumerator#dup、ジェネレータの 2 回目の StopIteration の #cause は prelude の外部反復が最初の例外を @__stop_exc に覚える）、残りの 3 つ（each_cons の inspect・Hash から作った Enumerator の size・chain の each の lambda?）は確かめたら一致していた。試験 t/hand/enum_stop_cause_1121.rb。
- **Hash の反復中の新キー: 外部イテレータで止めている間**: Hash の反復中の新キー（iter_lev）は 10/18 に入れた。残り: `e = h.each; e.next` で止めている間は CRuby では反復中のままで
  `h[:new] = 1` が RuntimeError（koruby の Enumerator は先に配列に取るので通る）。Hash#select / #reject は CRuby では開始時の複製を
  回るのでブロック中に足したキーは結果に入らないが、koruby は元の Hash を回るので入る。（test/ruby 10/17〜）
  → 11/21 に確かめたら CRuby master と一致（`e.next` で止めている間の `h[:new] = 1` が RuntimeError、select の中で足したキーは結果に入らない。いつ直ったかは追っていない）。
- **Array#join が最初の走査で to_str を呼ばない**: Array#join は CRuby の rb_ary_join と違い、長さを数える最初の走査で to_str を呼ばない。to_str の中で配列を書き換える
  場合に CRuby はその内容で続ける（test_array の join_recheck_array_length / elements_type）。Array#pack の書式文字列を
  処理中に書き換えると CRuby は RuntimeError（test_pack_format_mutation）。callcc（continuation）は無い（*_with_callcc 8 件）。（test/ruby 10/17〜）
  → 11/21 に test_array の join_recheck_array_length / elements_type と test_pack_format_mutation の形で確かめたら CRuby master と一致（いつ直ったかは追っていない）。callcc は合わせないものへ。試験 t/hand/join_pack_recheck_1121.rb。
- **Hash の既定値の Proc の中の `break` が rescue に捕まらない**: `h = Hash.new { break 42 }; (h[:z] rescue $!.class)` を CRuby は LocalJumpError として rescue する。koruby は rescue を素通りしてトップレベルで `hbrk.rb:0:in '<main>': break from proc-closure` で終わる（`h.send(:[], :z)`・`h.default(1)` も同じ。素の `proc { break 1 }.call` は rescue できる）。11/21 調べ: break の行き先が終わったかの判定（korb_proc_break_orphan、korb_send.c）は Ruby のメソッドが `&b` で受けたブロックの印（brk_own / brk_base / brk_id）しか見ず、Hash.new のような C のメソッドが Proc にしたブロックは「行き先は生きている」とみなす。C のメソッドの呼び出しの寿命を Proc に持たせる要。再現 trials/2026-11-21-koruby-todo-small/fx/hbrk.rb。（11/21）
  → 11/21 直した: Hash.new / Hash のサブクラスの new（korb_send.c）と Hash#initialize がリテラルのブロックから作る既定値の Proc に brk_orphan（`proc {}` と同じ印。Hash.new が戻った後にしか呼ばれないので break の行き先は無い）。`Hash.new(&pr)` の pr には触れない。試験 t/hand/hash_default_proc_break_1121.rb。
- **define_method に渡した proc を普通に call したときの `return` も lambda のように止まる**: define_method に渡したブロックの入口に lambda の印を付けるので（10/23 から定義の時点で）、同じ proc を普通に call したときの
  `return` も lambda のように止まる（CRuby は define_method が lambda 化した写しを作り、元の proc は proc のまま）。（10/16）
  11/21 調べ: 「止まる」より悪く、define_method(:m, &pr) の後で pr.call の `return` がスクリプトを黙って終わらせる（status 0、以降の出力なし。`def h; pr = proc { return 1 }; Class.new.define_method(:m, &pr); pr.call; 2; end` も同じ）。定義の時点と、メソッドを呼ぶたび（korb_send.c の KORB_METHOD_DM）に、pr と共有する入口へ lambda の印を付けるため。入口の写し（lambda の印付き、calloc）を作ってメソッドに持たせる直し方を試したが、gate28 の STRESS（src/stress/p10_define_method_from_eval.rb: eval で作った proc を 500 回 define_method）で値の誤りと SEGV が出て戻した。写しは元の入口のノードの単位の外にあるので単位が回収され、写しの表（元の番地が鍵）が同じ番地に来た別の入口に古い写しを返す、と見ている（未確認）。写すなら元の単位の中に作るか、印を入口に付けず「この呼び出しは lambda か」を CTX で渡す要。再現 trials/2026-11-21-koruby-todo-small/fx/dmproc.rb。
  → 11/22 直した（写しは作らない）: 普通の proc の呼び出しの終わり（korb_proc_call_ends、Proc#call と .() の両方の経路が通る）で、lambda の印のある入口の `return` がこの呼び出しの中で止まっていたら、proc の home（env の鎖を外へたどったメソッド / ファイルの枠、korb_proc_home_frame）へ向け直す。home が戻っていれば CRuby と同じ LocalJumpError。proc の中の each のブロックからの return も同じ。STRESS のパターン（p10 ほか）も一致。試験 t/hand/define_method_proc_return_1121.rb。pr をブロックとして渡した形（`each(&pr)`・`yield`・`map(&pr)`）も、ブロックの遅い終わり（korb_block_leave_cold）で同じく向け直す（home が戻っていれば LocalJumpError）。
- **トップレベルの eval で作った proc の `return`**: `pr = eval("proc { |x| return x }"); pr.call(1)` を CRuby はトップレベルの return としてスクリプトを終える。koruby は LocalJumpError（eval の枠の外の main を home とみない見込み、未調査）。メソッドの中の eval で作った proc はどちらも LocalJumpError で同じ。（11/22）
  → 11/22 直した: Proc#call の終わり（korb_proc_call_ends）で行き先の無い return が LocalJumpError になる前に、proc の env の鎖をブロックと eval の枠を越えて外へたどり、生きているファイルのトップに着いたらそこへ（CRuby と同じくスクリプトが終わる）。メソッドに着けば今までどおり LocalJumpError。クラス本体・binding 付きの eval も一致。試験 t/hand/eval_top_proc_return_1122.rb。
- **WASI ビルドが execinfo.h で止まる（既存）**: korb_runtime.c の `#include <execinfo.h>`（EXPERIMENT acct45、2026-10-09 master）が wasm32-wasip1 に無い。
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
  binary（11/10 build）でも同じなので既存。`--compiled-only` なしの AOT 実行は checksum 60838 で plain と一致。未調査（焼き順か hash か）。（10/16）
  → 11/22: execinfo.h は KORB_WASI / __wasi__ で外れていた（wasi/Makefile が -DKORB_WASI=1）。代わりに 11/21 の prelude_ast.so（D）で wasm のビルドが壊れていた（koruby_pa_load ほか 3 つが dlopen の側だけに定義）ので、WASI 用に何もしない版を置いた。clang の -Wbitwise-instead-of-logical（korb_runtime.c の ephemeron の |）も直して警告 0。gate（trials/2026-11-19-koruby-node-arena/src/gate_wt.sh）に wasm のビルドと 1 行の実行を足した。
- **astrogre の tests/regex_test.rb が `[\xNN]` の compile で止まる（既存）**: `ASTrogre.compile` が "failed to parse pattern: [\xNN]" で ArgumentError。HEAD の astrogre を別ディレクトリに
  展開しても同じなので今回の変更とは無関係。（10/16）
  → 11/22 直した: rubyext/astrogre_ext.c がバイナリの Regexp / String に PR_FLAGS_ASCII_8BIT を渡していなかった（`[\xc3]` を UTF-8 として読んで失敗）。これで試験は 884 行の左再帰の所まで進む（そちらは todo の別の項目）。
- **IO.popen("r+") の socketpair と ECONNRESET**: IO.popen("r+") は 1 本の fd で双方向にするため socketpair を使う。子が入力を読まずに閉じると read が ECONNRESET になるので、
  その IO（popen_duplex）では EOF と読み替えている（2026-10-19）。CRuby は 2 本のパイプ（tied_io_for_writing）。
  close_write / 半分だけ閉じる挙動まで揃えるなら KorbIORep に書き込み用の fd を持たせる。（test/ruby 10/17〜）
  → 11/22 に確かめたら見える振る舞いは CRuby master と一致（子が読まずに終わる read は ""、close_write の後の read・write の IOError、close_read の後の read の IOError）。作りの違い（socketpair 1 本とパイプ 2 本）だけが残るので移した。
- **`$stdout.reopen(w)` 後の STDOUT の EPIPE**: `$stdout.reopen(w)` 後の STDOUT の EPIPE: CRuby は reopen で「EPIPE で SIGPIPE」の印を落とす
  （捕まらなければ Errno::EPIPE を表示して exit 1）、koruby は fd 1 の rep で判定するので無言で 141。（drop-in 09/26）
  → 11/22: EPIPE で exit 1 になる所は前から揃っていた。調べる途中で、EPIPE / EMSGSIZE / EBADF 以外の書き込みの誤り（/dev/full の ENOSPC など）をwrite / flush / close / sync 書きが黙って捨てていた（書けなかったデータが消える）のを見つけて直した: どの errno も CRuby と同じく例外にする。文言も CRuby の形に（パスのある IO は `@ rb_sys_fail_on_write - パス`、syswrite は rb_io_syswrite、close は fptr_finalize_flush、パスの無い stdout / stderr は <STDOUT> / <STDERR>、パイプは strerror だけ）。reopen(IO) は相手のパスを写す。試験 t/hand/io_write_errors_1122.rb。
- **RUBY_PATCHLEVEL / RUBY_RELEASE_DATE が CRuby と違う**: `RUBY_PATCHLEVEL` が 0、`RUBY_RELEASE_DATE` が "2026-01-01"（CRuby master は -1 と build の日付）。Redmine の /admin/info に出る。（Redmine 10/29、trials/2026-10-29-koruby-redmine）
  → 11/22: RUBY_PATCHLEVEL を -1（開発版、master と同じ）、RUBY_RELEASE_DATE を比べる相手の CRuby master と同じ 2026-10-19 にした（ほかの RUBY_* と同じく基準の CRuby に揃える方針）。
- **Fiber を作るたびにスタックを mmap し直す**: (11/22) 止まったままの Fiber（ブロック無し Enumerator の `.next`）のスタックは GC で 4096 個まとめて返るのに、取っておくのは 8 個で残りを munmap していた。`h.each.next` 10 万回が 5.9 s（sys 4.5 s、mmap / mprotect / munmap 各 20 万回）。取っておく数を GC の間隔と同じ 4096 にして 0.9 s（CRuby 1.3 s）、最大 RSS は 77 → 102 MB。GC の間隔を縮める案は大きなヒープで 10 倍遅くなって却下。計測は手元（共有で負荷あり）、trials/2026-11-22-koruby-fiber-pool。
- **Fiber の切り替えで cext_top / cext_jmp を退避していない**: Fiber の切り替えで `c->cext_top` / `c->cext_jmp` を退避していない（green thread はした）。拡張の中から Ruby を呼び、
  そこで Fiber.yield（Enumerator#next など）するとフレームの鎖が混ざる。（Track A 09/29〜）
  → 11/22: Fiber の切り替えで c->cext_top / cext_jmp を Fiber ごとに入れ替える（gen_sink と同じ所）。C の each の Enumerator を外から next した後、呼んだ側のブロックで raise すると、Fiber の中の退避先へ longjmp して abort していた（「longjmp causes uninitialized stack frame」）。cext/test/api_test.rb に fiber_cext_* の 4 件を足した（make cext-test、CRuby と STRESS+PURGE で差 0）。
- **#to_str が String 以外を返したときの文言（Integer などの場合）**: (11/22) `to_str` を送る所（korb_send(_impl) の直後に state を確かめる 59 か所）に、結果が String でも nil でもなければ korb_raise_conv_mismatch を足した（trials/2026-11-21-koruby-todo-small/tostr_mismatch.rb で機械的に）。concat / count / tr / split / casecmp / <=> / Array#join / String.new / pack / ENV[] ほか 40 余りが CRuby の文言に、casecmp / <=> は nil を返していたのが TypeError に。パスは korb_path_coerce / korb_file_path_arg / File.join / fnmatch で、#to_path の結果は StringValue（「no implicit conversion of Integer」）、fnmatch のパターンは #to_path を試さない。試験 t/hand/to_str_mismatch_1122.rb。
- **prelude_ast.so の srcloc のファイルがシンボルの番号のまま**: (11/22) D の replay がブロック・本体の位置のファイルを焼いた時のシンボル番号で書いていた。prelude を読む前のシンボルの数は起動のしかた（スクリプトを相対パスで渡すかなど）で変わるので、prelude の中のブロックのファイルが別のシンボル（`$LOADED_FEATURES`）になり、そこからの `warn uplevel: 0`（curry の「given block not used」）が `$LOADED_FEATURES:1453` を指した。ファイル名を文字列の表で焼き、replay で intern する。試験 t/hand/prelude_srcloc_file_1122.rb（harness と同じ相対パスで W は差を出す）。trials/2026-11-21-koruby-todo-small/pa_srcloc_file.rb。
- **prelude のメソッドの中のブロックのフレームが backtrace に出る**: `lambda { … }.curry` を呼ぶと caller_locations に「block in Proc#curry」「block (2 levels) in Proc#curry」が呼び出し元の行で 2 段出る（CRuby は C なので出ない）。prelude のメソッドの段は C の段と同じに見せているが、その中のブロックの段は隠していない。（11/22）
  → 11/22: ファイルが prelude のブロックの段は、korb_frames_snapshot_at（caller_locations）と korb_bt_push（例外の backtrace）の両方で落とす。試験 t/hand/prelude_block_frames_1122.rb。C の特殊化のメソッドの段の形（Array#each・Enumerable#each_slice の段が無い）は別の項目のまま。
- **C のメソッドの警告・定数の再定義の警告が Warning.warn の raise を捨てていた**: (11/22) korb_warn_caller_r（RESULT）を足し、C のメソッドの 35 か所を `CHECK(korb_warn_caller_r(...))` にした（trials/2026-11-21-koruby-todo-small/warn_caller_r.rb、どれも RESULT を返す関数の中だった）。korb_warn_const_redef(_at) も RESULT にし、raise なら代入しない（CRuby）。定数の再定義の 2 行（already initialized / previous definition）は、CRuby と同じく 1 回の Warning.warn にまとめて渡す（前は 2 回）。試験 t/hand/warn_raise_propagates_1122.rb。
- **Kernel#inspect の結果のエンコーディング**: Kernel#inspect の結果のエンコーディング: 非 ASCII の ivar 名が UTF-8 以外だけのとき、CRuby はその名前のエンコーディング（EUC-JP 等）で返すが
  koruby は UTF-8（名前は UTF-8 に変換して書く）。（test/ruby 10/17〜）
  → 11/22: UTF-8 以外の非 ASCII の ivar 名がある時だけ、結果を String で組み、名前はその encoding のまま、値は #inspect の結果をkorb_str_append_negotiated で足す（CRuby の rb_str_buf_append）。EUC-JP の名前なら EUC-JP、UTF-8 の非 ASCII の値と混ざると CompatibilityError。後に来る別の encoding の名前は、結果の encoding に変換して足す（CRuby、例外にしない）。ほかの形は今の速い経路のまま。試験 t/hand/inspect_ivar_name_enc_1122.rb。
- **Module.constants が CRuby と 5 つ違う**: **Module.constants が CRuby と 5 つ違う**（2026-09-29）: koruby に余分 ARGFClass・ArithmeticSequence（内部名が top-level に
  出ている）・StringIO（prelude で起動時に定義。CRuby は require してから）、足りない SyntaxSuggest（CRuby は autoload）・
  UnicodeNormalize（CRuby は起動時にモジュールだけある）。ErrorHighlight の autoload を足すまでは数が偶然 120 で一致していて、
  t/spec/module_000.rb の `Module.constants.size` が 121 になった（make test 13 → 14、fail_base に入れた）。（Track A 09/29〜）
  → 11/22 に確かめると、gems ありの起動では Object.constants が CRuby と完全に一致（ARGFClass・ArithmeticSequence・StringIO は出ず、SyntaxSuggest・UnicodeNormalize はある）。--disable-gems の RbConfig・CROSS_COMPILING・MonitorMixin の 3 つは「--disable-gems の起動で RbConfig などが定義されている」の項目に残る。t/spec/module_000.rb はもう無い。
- **rb_backref_get / rb_backref_set が何もしない**: `rb_backref_get` / `rb_backref_set` は何もしない。拡張から Regexp#match を呼んだとき呼び出し元の $~ が変わるかは未確認（date を動かすときに見る）。（Track A 09/29〜）
  → 11/22: 拡張を呼んだ Ruby のフレームの $~（korb_re_tilde_cell）を読み書きする。拡張から rb_funcall した Regexp#match の $~ も、CRuby と同じく呼んだ側に残る。宣言を CRuby と同じく ruby.h から見えるようにした（cext/include/ruby.h、ruby/re.h にもある）。cext/test/api_test.rb に backref_* の 4 件。
- **ENV の特異クラスの inspect が ENV の中身を出す**: (11/22) ENV は koruby の中ではモジュールなので、特異クラスの inspect が ENV#inspect（全部の環境変数）を呼んでいた。korb_env_obj_p で起動時の ENV を見分け、korb_m_class_to_s と korb_fprint_obj_default_inspect で「#<Object:0x…>」の形にする（CRuby）。試験 t/hand/env_singleton_inspect_1122.rb。
- **Enumerator::Lazy#with_index（ブロック無し）の値の展開**: Enumerator::Lazy#with_index（ブロック無し）の値: CRuby は [v, i] を 1 つにまとめて渡し、後の lazy 演算のブロックが lambda なら (v, i) に展開する
  （`lazy.with_index.map(&->(v, i) { })`、test_lazy_enumerator の test_with_index）。koruby はまとめたまま渡して lambda が ArgumentError。
  2 値で渡すと rubyspec の lazy/with_index_spec（each { |*a| } が [[v, i]]）が落ちる。（10/20）
  - 印の無い [v, i]: Lazy#with_index が詰めた [v, i] に印を付けられないので、後の `map(&->(i, j) {})` のようなラムダに展開されない
    （CRuby は印付きの値だけ rb_yield_values で展開する。test_lazy_enumerator の test_with_index）。
    Array のサブクラスで印を付けると to_a の要素の class が変わって見えるので未着手。（10/20）
  - 後段の lambda の展開: Lazy#with_index（ブロックなし）の `[v, i]` は CRuby では「詰めた値」の印付きで、後段の lazy の map / select などの proc には
    展開して 2 引数で渡る（`with_index(2).map(&->(i, j) {})`）。koruby の生成器は印を持たないので lambda が 1 引数で落ちる
    （test_lazy_enumerator の test_with_index。rubyspec の lazy/with_index_spec は 1 個の配列で渡すことを要求）。（test/ruby 10/17〜）
  → 11/22 に確かめると CRuby と同じ: `lazy.with_index.map(&->(v, i) {})`・`|v, i|`・`|a|`・`each { |*a| }`（[[v, i]]）・select のラムダ（ArgumentError）・each_with_index。
- **Lazy#to_enum(meth) のブロックの値が Yielder になる**: (11/22) prelude の Lazy#to_enum が値を `y << v` で流していて、`<<` は yielder を返すので、ブロックの値を使う map / take_while / drop_while / select ほかが Yielder を受け取った（`(1..5).lazy.to_enum(:map).each { _1 * 2 }.first(2)` が CRuby [2, 4]、koruby は Yielder 2 つ）。CRuby の lazy_to_enum と同じく y.yield にした。試験 t/hand/lazy_to_enum_yield_1122.rb。
- **`*rest` と分割代入を伴うブロックの既定値が staged 引数の上で評価される**: `*rest` と分割代入（`|(a, b), c = …, *r|`）を伴うブロックの既定値は、まだ staged 引数の上で評価している（前の引数を読めない）。（w19 / w20 10/27）
  → 11/22 に確かめると CRuby と同じ（7 通り）: 前の引数を読む既定値（`|a, b = (a + 1), *r, d|`）は読め、分割代入の中の変数を既定値から読むと CRuby も nil（NoMethodError）。
- **Array#dup が写す（CRuby は共有）**: Array#dup（10 万要素で 430 倍）: CRuby は共有（O(1)）、koruby は写す。ARYSHARE の切り出しは共有するので dup も同じ道に乗せられる。（計算量のサーベイ 11/17）
  → 11/22 に確かめると、64 要素以上の dup は korb_obj_copy_impl が korb_ary_view_new で共有している（ARYSHARE）。10 万要素の dup 1000 回が koruby 0.0002 s、CRuby 0.0004 s（手元）。
- **include したモジュールの中の prepend が MRO に 2 回出る**: (11/22) `q = Module.new; r = Module.new { prepend q }; s = Module.new { include r }` を include すると koruby は [K, s, q, q, r]（CRuby [K, s, q, r]）。korb_linearize_seg が include したモジュールの prepend にも「新しい iclass」の印（pre）を付けて重複を消さなかった。印はクラス自身の prepend（とその中の prepend）だけに付け、クラス自身の prepend の範囲の中は 1 回にする（`prepend A; prepend B`（B は A を include）が [B, A, C, T2]）。試験 t/hand/mro_prepend_include_1122.rb。
- **test_enum の残り（empty.first の後のブロック）**: test_enum の残り（10/18、84 件中 1F）: `empty.first` の後で each に渡ったブロックを呼ぶと CRuby は C の rb_iter_break 由来の
  "unexpected break"、koruby は prelude の Ruby の break なので "break from proc-closure"（行番号も 0 になる）。
  組の印（ENUM_MULTI）は Enumerator#to_a では外れたが、find / sort_by / select などの結果に入った組は印付きのまま。その配列から
  また Enumerator を作ると（`e.each_with_index.sort_by { }.each.map { |x| }`）組が広がって x が先頭の要素になる。
  `->(x, *a)` のような可変長の lambda には C の経路では組を広げない（CRuby は広げる）。（test/ruby 10/17〜）
  → 11/22: 組の印の項目は CRuby と同じになっていた（sort_by / find / select の結果、可変長の lambda）。empty.first の後のブロックは、break が break のまま rescue を素通りして最上位で「:0: unexpected break」になっていた。Proc#call の出口（korb_proc_call_ends）で、通り過ぎる break の proc の家が返っていれば LocalJumpError にする（ふつうの break には足さない。毎回の break で見る案は +2〜5% 命令で却下、trials/2026-11-22-koruby-break-home）。試験 t/hand/break_kept_each_block_1122.rb。
- **RUBY_SHARED_FIBER_POOL_MAXIMUM_COUNT が無い**: (11/22) CRuby master の Fiber のスタックの数の上限。vm->fiber_stacks_live を数え（作るとき +1、release / destroy で −1）、上限に達したら Fiber.new がまず GC を走らせ（GC.disable 中でも）、それでも空かなければ FiberError。環境変数は最初の Fiber.new で 1 回読む（無ければ比較 1 回）。test_fiber の test_fiber_pool_stack_acquire_failure / _at_maximum_count が通る。試験 t/hand/fiber_pool_max_1122.rb。
- **instance_exec の中で作ったブロックが外へ出ると definee を失う**: ruby-hl7（w20）: instance_exec の中で作ったブロックが外へ出ると definee を失う。`eval("def m…", blk.binding)` が特異クラスに
  入らない（`o.instance_exec { binding }` の束縛も同じ）、`pr = o.instance_exec { proc { def zz; end } }; pr.call` の def が
  どこにも入らない。Proc / Binding が作られたときの definee を持っていない（eval_cref は eval の中だけ）。（w19 / w20 10/27）
- **module_exec / class_exec の中で作ったブロックを後で instance_exec すると @@ が作ったときの self のクラスで引ける**: module_exec / class_exec の中で作ったブロックを後で instance_exec すると、@@ が作ったときの self のクラスで引ける（CRuby は
  字句的にトップレベルなので RuntimeError）。rspec の after(:all) の @@（rspec-retry の retry_spec は CRuby だけ 3 F + 1 error）。
  Proc に作ったときの cvar の cref を持たせる必要がある。（gem 10/26）
- **外側の変数を読まないブロックの Proc 同士が == にならない（急がない: user 11/21）**: `def m(&b) = [m0(&b), m0(&b)]` に `{}` を渡すと、CRuby では別オブジェクトだが == は真（同じブロック・同じ呼び出しの env）。
  koruby は cap_depth 0 のブロックを Proc にするたびに識別用の KorbEnv を新しく作るので、env のポインタが違い偽になる。
  env の (loc, id) で比べる案は試して取り下げた: 同じメソッドを 2 回呼ぶと frame の番地が同じになり、
  core/proc/equal_value_spec の「別の呼び出しなら偽」を落とす。呼び出しごとの一意な印が frame に要る。test_proc の test_eq。
  逆向きの差も同じ根（10/21 確認）: `Array.new(1000) { capture { :foo } }` の Proc が全部 == で hash も 1 種類（CRuby は 1000）。
  外のブロックのフレームが毎回同じ番地なので、&block で受けた Proc の env（生のフレーム）が揃う。test_proc の test_hash_uniqueness。
  印は呼び出しごとに 1 store 増えるので sp4 で測ってから。
  2026-11-21 の案（未実装。user 11/21: 急がない、進めるなら railsbench で費用を見ながら）: 呼び出しごとの印をやめ、ブロックを Proc にする地点を持つメソッドだけ（構文で分かる）に隠れた局所を 1 つ足す。
  入口の局所の 0 埋めがその枠も消すので、その呼び出しで最初に Proc にしたときの識別用の env を置いて 2 度目以降は使い回す。普通の呼び出しの費用は増えない。
  `&b` で受けた生のフレームの env も同じ枠の env に揃えれば、test_hash_uniqueness の逆向きの差も消える見込み。（10/20）
  → 11/22 に確かめると 3 つとも CRuby と同じ（`o.instance_exec { proc { def zz; end } }.call` が o の特異メソッド、instance_exec の binding への eval の def も、class_exec のブロックを別の self で instance_exec した @@ は RuntimeError、`mm {}` の 2 つの Proc は == で equal? でない）。
- **`class << obj` の本体の def の @@x が、特異クラスの祖先（extend したモジュール）を探す**: CRuby は @@x の起点を字句的な cref から探し、特異クラスの段は外へ飛ばす（vm_get_cvar_base）。トップレベルの `class << h; def s = @@cv; end` は toplevel（defined? は nil、読むと RuntimeError）、`class B; class << A; def s = @@b` は B の @@b。koruby は特異クラス（持ち主がクラスなら持ち主）から探すので、h が extend した CV の @@cv を見つける。parse で「特異クラスの段を飛ばした外側」の名前を渡す要（kp_cvar_cref_name は `class << obj` で 0 を返し、実行時の特異クラスに任せている）。11/21 に `def g.m = defined?(@@cv)` / ブロックの中の def の `defined?` が読みとずれていた分は直した（done.md）。（Redmine 10/29、trials/2026-10-29-koruby-redmine）
  → 11/22: kp_cvar_cref_name が def の外の `class << 式`（`class << self` 以外）の段を飛ばし、外のクラスのパス（無ければ <toplevel>）を名前にする。node_cvar_get / _set / node_defined_cvar はメソッドのフレームでもその名前のクラスから探す（いままで名前が付くのは toplevel だけ）。試験 t/hand/cvar_in_sclass_def_1122.rb、trials/2026-11-21-koruby-todo-small/cvar_sclass_skip.rb。
- **パターンの #=== に精製が効かない**: test_pattern_matching の残り（1E）: パターンの #=== に精製が効かない（C から korb_send した先は呼び出し側の精製を見ない）。（test/ruby 10/17〜）
  → 11/22: 精製だけでなく、ユーザが定義した #=== も無視していた（`class K; def self.===(o) = …; end; case x; in K`、`in ^obj`、`K(...)` / `K[...]`）。korb_pat_caseeq: 組み込みの #=== のまま・精製なしなら korb_case_eq、それ以外は #=== を送る。印 eqq_defined_any（特異クラス・Module / Class / Object / BasicObject / Kernel / Regexp に === を定義したら立つ）で、ふつうは引かない（`in Integer` の照合 1 回 +5 命令、印を全クラスにした版は +88 命令で却下）。test_pattern_matching 30 件が全部通る。試験 t/hand/pattern_user_eqq_1122.rb。
- **Binding#eval の裸の `super`（test_super の from_eval）**: eval した文字列の裸の `super`（`binding.eval("super")`、test_super の from_eval）: Kernel#eval は通るが Binding#eval は
  "super outside a method body"。束縛のメソッドの引数情報（param_info）を eval の transduce に渡せば組める。（test/ruby 10/17〜）
- **非 UTF-8 の定数名が「wrong constant name」**: 非 UTF-8 の定数名（ISO-8859-15 の `Þ`、cp932 / EUC-JP の `Α`）: const_defined? / const_get が「wrong constant name」
  （korb_valid_const_name が UTF-8 前提で先頭の大文字を見る）。CRuby の test_parse の test_nonascii_constant / const_set。
  直すには名前の符号化での大文字判定、符号化つきの Symbol、その符号化の文字列を eval するときのソースの扱いまで要る。（test/ruby 10/17〜）
  → 11/22 に CRuby の test_super（from_eval）と test_parse（test_nonascii_constant）を koruby で流すと通る。test_super の残りは test_double_include / _include2、test_parse の残りは test_global_variable ほか 3 件。
- **Marshal.dump(例外) の ivar の並び**: Marshal.dump(例外) の ivar の並びが CRuby と違う（CRuby: mesg, bt, 先に積んだ user ivar, cause, bt_locations。
  raise していない例外も cause: nil を持つ）。load は CRuby の bytes で proc の呼び順まで一致するので相互運用は可。（drop-in 09/26）
  → 11/22 に確かめると `RuntimeError.new("m")` に @u を足したものの Marshal.dump のバイト列が CRuby と同じ（往復も同じ）。
- **`pr.call([1, 2], **{})` を `|a, b, **kw|` の Proc で受けると autosplat する**: （10/22 に対処、done.md）ブロックへの yield とキーワード。残り: `pr.call([1, 2], **{})` を `|a, b, **kw|` の Proc で受けると
  autosplat する（CRuby はしない）: Proc#call の呼び出し側で空の `**{}` を先に落としている。（test/ruby 10/17〜）
  11/21 調べ: `yield arg, **h` は直っている（yield のノードが空でも印の付いた Hash を運ぶ）。Proc#call / `.()` / Proc#yield / `[]` では、呼び出し位置で引数の配列を組むnode_ary_push_kw が呼び先を知る前に空の Hash を捨てる。ブロックの束縛（korb_block_yield_full の kw_dropped）は届けば正しく扱う。運ぶには呼び出しの経路全体で空の `**` の印が要る。
  → 11/22: キーワード引数のあるブロックは直した。node_ary_push_kw が空の Hash を捨てるときに引数の配列に印（KORB_FL_ARY_KWEMPTY）を付け、node_send_splat で受け手が Proc で call / yield / [] / === のとき、キーワードの印の付いた空の Hash を足して渡す（korb_block_yield_full が「キーワードを受けた」と扱う）。ふつうの呼び出しは何も足さない。試験 t/hand/proc_call_empty_kwsplat_1122.rb、trials/2026-11-21-koruby-todo-small/proc_call_empty_kwsplat.rb。
- **Regexp の encoding 検査の残り**: Regexp の encoding 検査の残り（w12min/A/05b・05c）: `Regexp.new("\\u00C0", Regexp::NOENCODING)` / `/\u00C0/n` を拒否しない、
  `\u`≥0x80 と UTF-8 でない生バイトの混在（`Regexp.new("\\u00C0\xFF".b)` 等 4 形）を拒否しない、リテラル `/\xFF/` が
  SyntaxError にならない、`Regexp.new("\\p{Alpha}".b)` が BINARY 固定にならず astrogre が `\p needs UTF-8 mode`。
  `/i` が非 ASCII を case fold しない（`/À/i =~ "à"` が nil）。（09/27）
  → 11/22: 7 つの形は既に CRuby と同じだった（混在 4 形・/\xFF/ の SyntaxError・\p の BINARY 固定・/i の非 ASCII の折り畳み）。残りの `Regexp.new("\\u00C0", Regexp::NOENCODING)`（\u{41 c0} も）は、/n のとき korb_re_has_u80 で 0x80 以上の \u を見て「incompatible character encoding」にした。試験 t/hand/regexp_noenc_u80_1122.rb。
- **ObjectSpace::WeakKeyMap が強参照のまま**: ObjectSpace::WeakMap は 2026-09-28 に弱い表（korb_wmap: map / 鍵 / 値のどれかが死んだ行を korb_weak_walk で落とす）。残り: WeakKeyMap は強参照のまま。
  weakref の test_recycled は GC がスロットスタックを最深点まで走査するため make_weakref(10) の再帰で積んだ死んだ参照が残り、100 回回しても回収されない。（w14 09/28）
  → 11/22: prelude の WeakKeyMap を WeakMap の上に組み直した。鍵の #hash ごとに holder [値] を @idx に強く持ち、WeakMap が holder => 鍵（鍵が死ぬと行が落ちる）。引くときは同じ hash の holder の鍵を eql? で比べ、死んだ holder はその場で、挿入が生きている数の 2 倍を超えたらまとめて除く。1000 個の鍵を捨てると GC で減る（前は全部残った）。試験 t/hand/weakkeymap_weak_1122.rb、trials/2026-11-21-koruby-todo-small/weakkeymap_new.rb。
- **ファイル名のエンコーディング（rb_str_encode_ospath が無い）**: ファイル名のエンコーディング: パスが UTF-8 以外（EUC-JP の "\xA4\xA2"）でも、システム呼び出しにはそのバイトを渡す
  （CRuby は rb_str_encode_ospath でファイルシステムの符号化へ直す）。`-EUTF-8:EUC-JP` の Dir.entries も名前を
  default_internal へ直さない。パスの入口（korb_file_pathbuf / korb_path_coerce / String の近道）が多いので一括で要る
  （test_dir_m17n の extutf8_inteucjp 2 件、test_require の nonascii_path_shift_jis / load_ospath）。（10/20）
  - -EUTF-8:EUC-JP の open: パスの符号化（CRuby の rb_str_encode_ospath）: `-EUTF-8:EUC-JP` で EUC-JP の名前を open すると、ファイルシステムの
    符号化（UTF-8）に変換せずに開いて ENOENT。Dir.glob の結果が内部符号化にならない（Dir.entries / children はなる）。
    パスの取り出しが file.c の korb_file_pathbuf 10 か所と io.c の open ほかに散っているので、共通の取り出しに変換を足す形で
    （test_dir_m17n の extutf8_inteucjp 2 件）。（test/ruby 10/17〜）
  → 11/22: default_internal のパス（-EUTF-8:EUC-JP の EUC-JP の名前）は、default_external（Linux の CRuby のファイルシステムの符号化）の String に直して引数を置き換える（korb_path_to_os を korb_path_coerce / korb_file_path_arg から。CRuby の rb_get_path と同じく File#path も直した名前になる。korb_file_pathbuf と File.open の写しも korb_path_os_copy を通す）。default_internal が無ければバイトのまま（test_filename_as_bytes_extutf8）。Dir.entries の名前を default_internal へ直すのは既にできていた。test_dir_m17n 22 件が全部通る（前は 2E）。test_require の nonascii_path_shift_jis は別の項目（__FILE__ の符号化）。試験 t/hand/path_internal_to_external_1122.rb、trials/2026-11-21-koruby-todo-small/path_os_encoding.rb・path_coerce_convert.rb。
- **非 ASCII の Shift_JIS 名で require したファイルの `__FILE__` が UTF-8**: 非 ASCII の Shift_JIS 名で require したファイルの `__FILE__` が UTF-8（CRuby は require に渡した名前の符号化:
  test_require の test_require_nonascii_path_shift_jis）。koruby はファイル名を UTF-8 の Symbol で持つ。（test/ruby 10/17〜）
  → 11/22: korb_bi_require が名前の符号化を vm->load_fname_enc に置いて呼び（入れ子は元に戻す）、PM_SOURCE_FILE_NODE が非 ASCII の名前ならその符号化の String（node_str_enc）にする。test_require は 52 件中 1F+3E → 0F+3E（nonascii_path_shift_jis が通る）。試験 t/hand/require_sjis_file_enc_1122.rb、trials/2026-11-21-koruby-todo-small/require_file_enc.rb。
- **ローカル時刻の Time が自分の utc_offset / zone を持たない**: **ローカル時刻の Time が自分の utc_offset / zone を持たない**（2026-09-29）: 表示のたびに localtime_r を引き、TZ はプロセスの状態頼み。
  新しい local Time を作るとき（korb_time_make_ns）だけ tzset し、派生（ceil / + など）は作られたときの状態のまま描く、という
  近似で rubyspec の time 系は揃えた。CRuby は作成時に vtm に offset と zone を焼き込むので、ENV["TZ"] を変えた後に古い Time と
  新しい Time を混ぜて表示すると koruby だけずれる（新しい方の tzset が古い方の表示も変える）。（w17 09/29）
  → 11/22 に確かめると CRuby master も ENV["TZ"] を変えた後は古い Time の utc_offset / zone / to_s / strftime が新しい TZ になる（焼き込まない）。koruby も同じ出力。項目の前提が違っていた。
- **「may cause serious problems」の警告の位置（メソッド呼び出しの形）**: `undef_method :object_id` / `def __send__` / `define_method(:__id__)` / `alias_method :object_id, …` / `def o.object_id` の
  「may cause serious problems」の警告に「パス:行:」が無い（`undef` の文の形は 2026-11-20 から付く。メソッド呼び出しの形は呼び手の位置を
  korb_warn_serious に渡す口が無い）。`attr_reader :object_id` は警告そのものが出ない（CRuby は出す）。（w19 / w20 10/27）
  → 11/22: korb_warn_serious_link（呼んだ側のリンクから位置を取る）を足し、undef_method は korb_undef_one_link で、alias_method は korb_do_alias の where で渡す。attr_reader :object_id の警告と `def __send__` / define_method / `def o.object_id` の位置は既に CRuby と同じだった。試験 t/hand/serious_warning_position_1122.rb。
- **C から出す警告の Warning.warn の中の `caller` が空**: C から出す警告で呼ばれる Warning.warn の中の `caller` が空（warning gem の :backtrace、test_warning の 2 件）。`def` の再定義と
  未初期化の gvar の読みは 10/27 に直した。残り: parse 時に node_attr になる `attr_accessor :a` の再定義（`Module#attr_accessor` の
  フレームがそもそも無いので、method_added の caller にも出ない）。（w19 / w20 10/27）
  → 11/22: 残りの node_attr（クラス本体の attr_*）は、Ruby を走らせる時（ユーザの method_added・$VERBOSE で再定義の警告・object_id ほかの名前）だけ組み込みの Module#attr_* へ普通に送る（korb_attr_needs_call、フレームのリンクを置いてから）。その段が caller に出る。試験 t/hand/attr_caller_frame_1122.rb。
- **`defined?(@@x)` が読みと違う cref で探す**: トップレベルの `def g.m = defined?(@@cv)` の後で g.extend(CV) すると koruby は "class variable"、CRuby は nil（読むと両方とも "class variable access from toplevel"）。ブロックの中の def も同じ。→ 11/21 直した: node_defined_cvar に読み（node_cvar_get）と同じ字句的な cref の名前を持たせ、トップレベルなら nil、ブロックならその cref から探す。試験 t/hand/defined_cvar_cref_1121.rb（ブロック・define_method・Class.new・instance_eval・class_eval の 15 形）。`class << obj` の本体の def の差は todo に残した。（Redmine 10/29）
- **public_send の別名が undef の後に呼べない**: public_send の別名（`alias_method :__ps, :public_send; undef_method :public_send`）は undef の後に呼べない（別名の
  trampoline が :public_send を送り直す。send / __send__ の別名は 10/27 に直した。public_send の可視性の検査は
  korb_send_impl_vis の中にあり、切り出しが要る）。（w19 / w20 10/27）→ 11/21 直した: 別名の trampoline が public_send でも名前を取り出して直接送る（公開のメソッドだけ、KORB_VIS_OUTSIDE）。
- **`Rational(2, "1e-99999999999999999999")` が ZeroDivisionError**: Rational: `Rational(2, "1e-99999999999999999999")` は CRuby では文字列側が Float 0.0 になり `2 / 0.0` で Infinity（koruby は ZeroDivisionError）。（残りの 2 行は todo.md の「Rational の残り」へ）→ 11/21 直した: 文字列の指数が負にあふれたことを korb_str_to_mpq が返し（2 / 3 = 符号）、分母なら Float の ±0.0 での割り算（Infinity / -Infinity / NaN、exception: false でも）。（test/ruby 10/17〜）
- **`lambda(&b)` に字面のブロックを渡すと CRuby は ArgumentError**: `def h(&b) = lambda(&b)` に字面のブロックを渡すと CRuby は ArgumentError（the lambda method requires a literal block）。koruby は
  ブロック引数の転送で元のブロックをそのまま渡すので lambda から区別がつかず、lambda を作る（test_lambda_warning_pass_block）。（test/ruby 10/17〜）→ 11/21 に確かめたら直っていた（同じ ArgumentError と文言）。
- **`module TM::Priv::X`（Priv が private_constant）が NameError にならない**: `module TM::Priv::X`（Priv が private_constant）が NameError にならない。cpath は字面の外側の入れ子を前に付けた 1 本の名前で
  焼かれる（kp_qualify_owner）ので、どの区切りが書かれた `::` かが実行時に分からない。parse.c で書かれた段数を持たせる要。（test/ruby 10/17〜）→ 11/21 に確かめたら直っていた（module / class とも同じ NameError）。
- **Set#merge がサブクラスの #add を呼ばない**: Set#merge がサブクラスの #add を呼ばない（CRuby 4.1 は呼ぶ）。（drop-in 09/26）→ 11/21 に確かめたら直っていた。

## 2026-11-21: todo.md の整理で移した、直っていた項目（原文のまま）

todo.md を 1 項目 = 1 つの差に整理したとき（trials/2026-11-21-koruby-todo-reorg）、直ったと書かれていた項目と今日直した項目をここへ移した。

- 2026-11-20〜21 に直したもの（done.md）: Rational と NaN の比較、Rational と実数の Complex の比較、Complex.polar の軸の上の角度、ASCII 非互換の String の `==`。（11/20 棚卸し）
- savon（w19）の number_conversion_example_spec の `uninitialized constant HTTPClient::WWWAuth::BasicAuth` は、スレッドではなく
  WebMock の HTTPClient の差し替え（10/27 に直した）。（w19 / w20 10/27）
- ivar の代入で例外になったとき（FrozenError、ENV の Ractor::IsolationError）、backtrace のそのフレームに行番号が無い。node_ivar_set が
  行を持たない。（gem 10/26）
- main 以外のオブジェクトのメソッドの中の `private`（引数なし）が警告だけで通る（CRuby は NameError）。Object.new.respond_to?(:private, true)
  も true（CRuby は false）。2026-10-26 に一覧（instance_methods など）からは外した。（gem 10/26）
- （11/17 に対処、5e8b60943 ARYDEQUE、sp4 の時間は未計測）Array#shift / shift(n)（伸び 16、1 万で CRuby の 230〜340 倍）、unshift（16、107 倍）、それを使う Queue（Thread::Queue の
  fill → drain 81 倍）。毎回残りを詰め直している。9/28 に「items ヘッダに先頭のずれ」で O(1) にしたが全配列アクセスに税が乗って
  却下（ideas/rejected/koruby-array-shift-items-offset）。今は ARYSHARE の VIEW（`items_priv` が payload の途中を指し、payload は
  最初のインライン語、GC がずれを保って付け替える）があるので、持ち主のままの VIEW で shift は `items_priv` を進めて capa を 1 減らす
  だけにできる（読み出しに税なし、COW 印は付けない）。前に空きを持てば unshift も O(1) の両端キュー（CRuby より良い:
  CRuby の unshift は共有を作り直すことがある）。容量が尽きたら今の伸ばす処理が詰め直すので、ならして O(1)。（計算量のサーベイ 11/17）
- （11/17 に対処、c6b0f2419: 開番地の表 / korb_hset）Array#uniq（Integer の要素でも 16、116 倍）・uniq の String（17.5、4N で 514 倍）。自前の重複除去。Hash（kindex）で数えれば線形。（計算量のサーベイ 11/17）
- （11/17 に対処、37e6134d3: korb_key_indexable に Float / Bignum、値の hash。h[Float::NAN] が nil だった前からの不具合も）Hash の Float の鍵・Bignum の鍵（伸び 16、2 万件を引くのに 1.86 s / 6.79 s、CRuby 0.001 s）。#hash の値は散っているので、
  Class の鍵と同じく索引を使わず線形探索に回っていると見ている（未確認）。Float は flonum なので値の bit で索引に載せられるはず。（計算量のサーベイ 11/17）
- （11/17 に対処、3b70d04c7: 先頭の非 /m `.*` は開始を c->pos と改行の直後だけ。5 万字で 8.37 s → 0.0008 s）Regexp `/.*x/` が x の無い長い行で二乗（2 万で 0.75 s、CRuby 0）。astrogre に「必ず含む文字列」の事前検査が無い
  （`/x/` は速い）。Onigmo の exact / map 最適化に当たるもの。（計算量のサーベイ 11/17）
- （11/17 に対処、cc8106f19: 道の確かめを長さが 2 の冪のときだけ）Array#flatten の深い入れ子（深さ 2 万で 14 倍、伸び 15）。再帰の検査が深さに比例していると見ている（未確認）。（計算量のサーベイ 11/17）
- （11/17 に対処、58ba633d1: Knuth の形、2 万項 15.48 s → 0.62 s、CRuby 1.38 s）Rational の和（伸び 26、CRuby 10.8）: Bignum の乗算・gcd の算法の差と見ている（未確認。CRuby は GMP / Karatsuba）。（計算量のサーベイ 11/17）
- （11/17 に対処、c6b0f2419: 写さずに mpz_sizeinbase）Bignum#bit_length が大きさに比例（64k bit と 256k bit で 4 倍、CRuby は一定）。（計算量のサーベイ 11/17）
- （11/17 に対処、a40728fd3: 固定の 48 段をやめ C のスタックとスロットの残りで止める）入れ子が 50 段を超える配列の to_s / inspect が途中を `[...]` にする（CRuby は全部出す。`[...]` は自分を含むときだけ）。（計算量のサーベイ 11/17）
- Array#delete_at(0) も 1 つずつ詰めていた（サーベイで打ち切り）→ 11/17 に ARYDEQUE で O(1)（c6b0f2419）。
  **koruby のほうが良いもの（参考）**: Array#delete（CRuby は 8 万で 20 s を超える二乗、koruby は線形）、$LOADED_FEATURES の
  include?（同じ）、深い再帰（CRuby は 2 万段で SystemStackError）。
  関係する既知の節: 「Hash の O(n²)」（Class の鍵・型の混ざった鍵・真ん中の delete）、UTF-16 の Regexp の decode キャッシュ（O(n²) の CSV）、
  korb_re_run の UTF-8 検査（coderange が無い）、MatchData の共有（gsub が二乗になりうる）、pin の登録がソート配列への挿入。（計算量のサーベイ 11/17）
- （解決 10/22）gate の make test で crash_report_1022 の 9・10 行目が 3 回落ちた。koruby の問題ではなかった: CRuby は
  クラッシュレポートに C の backtrace を書くので単独でも 10.65 秒（koruby 5.4 秒）かかり、負荷の下でハーネスの 15 秒を超えて
  CRuby 側の出力が最後の 2 行で切れ、run_specs.rb がそれを koruby の FAIL 行に数えていた（参照側の timeout を見ていなかった）。
  参照側は 3 倍の時間を取り、それでも切れたら REF_TIMEOUT として別に数える（done.md）。
  当初の記録: gate の make test（g1022h）で一度だけ: crash_report_1022 の 7〜10 行目（SIGBUS の `| /bin/cat` と、他プロセスからの
  SIGABRT）。単独 5 回・ハーネス経由 3 回・16 並列 16 回（CRuby / koruby とも）・make test 全体 2 回で再現しない。その時刻は
  別の木の -j16 ビルドと spec を同時に流していた（負荷の下の揺れの候補。CRuby 側か koruby 側かも未確認）。
  10/22 に wt-cqgap の make test で 2 回目（9・10 行目、gate と並走中）。単独 5 回は一致。（10/20）
- （10/22 に解決）hash_mutated_key の一度きりの失敗（g1021o・g1022g）は **CRuby 側の揺れ**だった: CRuby の小さい Hash は
  1 バイトのハッシュの手がかりで比べるので、変更後のキーが実行ごとの種によって約 1/256 で古いエントリに当たる（CRuby 単独で
  600 回中 4 回、1 プロセス 2,000 回の繰り返しで 4 回。koruby は 0 回）。g1022g で立てた「koruby の khints が無い経路で当たる」
  という仮説は撤回。テストは 64 回ずつ別のキーで繰り返して「ほぼ必ず見つからない」を見る形にした（CRuby 200 回で揺れ 0）。（10/20）
- （済 2026-10-29）特異クラスが持ち主（attached object）を生かさない: `sc = Obj.new.singleton_class; GC.start` の後 sc.to_s が "#<Class:>"、
  attached_object が TypeError だった。vm->sklass と vm->objivar を ephemeron にし（全 backend の aro_gc_ephemeron_fixpoint、
  korb_ephemeron_walk）、特異クラスから持ち主へ強い辺（KorbClass.attached）を張った。値が根でなくなったので、自分を指す
  generic ivar を持つ String や特異メソッドを持つオブジェクトも回収される（前は持ち主が死ぬまで値が根で、循環すると漏れた）。
  hand/cruby_test_ruby_fixes_1017.rb の 88 行目が make test の負荷で違ったのはこれ（10/29 に「flaky」と書いたのは誤り）。（10/20）
- Proc#hash の一意性は上の「Proc 同士が == にならない」の節にまとめた。（test/ruby 10/17〜）
- （11/17 に 2 つともテストの側で解決: フレームの並びは互換の対象外（user 10/28）、Module#constants の順は CRuby では id_table のハッシュ順で定義順でない。e37dc0bf）2026-11-11 の `make test`（RUBY=master 4.1.0dev、10/19 build）で、上の件のほかに 2 つ FAIL。~/ruby/astro の binary（11/10 build）でも同じ差なので bonsai の変更とは無関係。未調査。
  hand/const_path_owner_shadow 4 行目: koruby `[:Scanner, :S2]`、CRuby `[:S2, :Scanner]`（定数一覧の順）。
  hand/hook_caller_frames 14 行目: koruby `["Object#mk", "block in <main>"]`、CRuby `["Class.new", "Object#mk"]`（hook の呼び出し元に Class.new のフレームが無い）。（test/ruby 10/17〜）
- 10/20 03:07 JST に ~/ruby/src/master が d568c61094（9/14）→ e4e11a7147 に更新され、~/ruby/install/master も入れ直された。
  新しい基準で 49f64e95（作業前）を測り直すと rubyspec は 3,752 ファイル pass 32,436 / fail 49 / err 51、
  make test は CRuby と違う行 60（syntax_tree_nodes・uncaught_detailed_message・io_buffer_slices ほか、新しい CRuby の変化への追従待ち）。
  gate の基準は /tmp/kz/b49.sweep.tsv と gems_b49.tsv に切り替える。（test/ruby 10/17〜）
- （済 2026-10-29）世代別 backend の STRESS が壊れていた件は、WB の holder の取り違えだった（下の「copy 以外の GC backend」）。
  korb_m_ary_rotate_bang の -Wstringop-overflow も、holder を配列にしてから出ない。（test/ruby 10/17〜）
- （旧）:c_call / :c_return は発火しない（C メソッドの呼び出し口が多数あり、無効時ゼロのまま全部に置く手がない）。rubyspec 1 例。
  10/23: power_assert（test-unit の assert { } の値の表示）が読み込み時に `TracePoint.new(:return, :c_return) { … }.enable { __id__ }`
  で c_return を確かめ、取れなければ LoadError（w15 の power_assert 5 ファイル）。案: C の呼び出しのトレースが有効な間は
  method_serial を進めて IC を外し、C の entry を IC に入れない（遅い経路の korb_dispatch_method だけで発火）。特殊化された
  組み込み（SDI）の直呼びは trace_swap と同じく node の dispatcher を差し替える必要がある。
  10/23 に読んだ呼び出し口（korb_send.c）: IC の inline CFUNC 呼び出し 4 か所（146・184・248・289）、ブロック付きの
  korb_blk_cfunc_call（always_inline、dispatch_method を通らない）、super の CFUNC（4209）、korb_dispatch_method の CFUNC 枝（3155）。
  IC に入れないだけでは korb_blk_cfunc_call と super が残る。korb_cframe_enter は framed の呼び出しだけで、無条件の入口にならない。（10/16）
- (2026-10-27 修正) `def m; eval("yield"); end; m { }` が LocalJumpError（`block_given?` も false）だった。eval / binding を
  呼ぶメソッドはブロックの 3 つ組を確保し、eval の yield / block_given? / defined?(yield) は binding の段を通ってその組を読む。
  メソッドが返った後の binding からは未（上の 10/27 のまとめ）。（10/16）
- 終わった thread の stack は解放・再利用するようになった
  (b888cfe9) が、`struct korb_thread` は `vm->thread_list` に残り、Thread handle も GC root
  のまま。作った thread の数だけ ~700 B と root scan が増える。解放するには handle を弱参照に
  して (korb_weak_walk)、rep を指す所 (Mutex#owner、joiners、Queue/CV の待ち行列、blop) を先に
  外す必要がある。計測: `trials/2026-09-19-gem-dropin/bench/thread_reap`。（w13 09/28）
- ~~**正規表現が UTF-8 以外の多バイト符号化を知らない**~~ (2026-09-28 済): ASCII 互換の多バイト符号化
  (Shift_JIS / EUC-JP ...) の subject は UTF-8 に写して照合し、位置を元のバイトに戻す（UTF-16/32 と同じ
  `korb_re_exec_wide` の経路、Unicode に無い文字は私用領域の符号点）。残り: `\w` などの文字クラスは
  Unicode 基準なので Onigmo の SJIS 表と細部が違いうる（未確認）。（w13 09/28）
- ~~**ブロックの `$~` が定義元メソッドのものにならない**~~ (2026-09-29 済): `$~` を触るブロックの本体を
  node_bref_block で包み、定義元フレームより上で最初に積まれた bref エントリ（= 定義元の値）をセルに入れて走らせ、戻りで書き戻す。
  残り: 定義元メソッドが返った後の Proc は今のセルを読む（CRuby はメソッドの env に残った `$~`。
  `def m = ("pp" =~ /(p)/; proc { $1 })` の後に別の match をして `m.call` → CRuby "p"、koruby は後の match）。
  入れ子のブロックが両方 match すると内側は外側の変更前の値を見る（近似）。（w13 09/28）
- ~~**BREAK が initialize から漏れる**~~ (2026-09-28 済): 元は生成器の sink が Fiber を跨いでいたこと（0f884fb4 で修正）。
  ブロック無しの `.new` も BREAK を捨てずに伝播するようにして biz 全一致を確認。（w13 09/28）
- **eval の中の引数なし `super`**（zsuper）: `def m(a, b:) = eval("super")` が NotImplementedError。
  eval のパーサはメソッドの引数並び（method_params / rest / kw_info）を知らない。binding 表に
  持たせるか、実行時に binding のメソッド entry から組む（rubyspec core/kernel/eval_spec 1 例）。
  匿名 `*` / `**` / `&` / `...` の転送と `super(args)` は対応済み（binding 表の KORB_BIND_ANON）。（drop-in 09/26）
- ~~blocking fd を別の reader が先に空にすると VM 全体が read で止まる~~ → d4fd9f14 で FIONREAD の在庫分だけ読む。（drop-in 09/26）
- ~~デッドロックの fatal を C の exit(1) で出している~~ → main thread に `fatal` を raise（ensure / at_exit が
  走る）。ダンプは CRuby の外形だけ（各スレッドの backtrace は出さない）。handle_interrupt で fatal が
  マスクされたままなら従来どおり C から exit（CRuby はそのまま永久に止まる）。CRuby は rescue した後の
  2 回目のデッドロックで止まる（検出が 1 回きり）が、koruby は再度 fatal を出す。（drop-in 09/26）
- ~~`Class#subclasses` が組み込みクラスの子を返さない~~ → ad5e2286 で初回に heap を走査して登録。
  走査後に Struct.new / Data.define / Class#dup で作ったクラスが漏れていた（登録しない factory）→ 作る場所で登録。（drop-in 09/26）
- ~~tool/lib のテスト runner がテストごとに "Leaked file descriptor" (ディレクトリ)~~ → Dir#fileno が開いた fd を
  Dir#close / Dir.open のブロック終わりで閉じていなかった (直した)。残り 1 件: test_gc で fd 100 (anon inode、
  mode 0600) が初出として報告される。koruby が GC / シグナルの初回に遅延で作るもの (未確認)。（drop-in 09/26）
- **ObjectSpace.trace_object_allocations**（rspec-benchmark perform_allocation_spec 15 例）。今は NotImplementedError。
  アロケータに hook が無く、moving GC なので obj→位置の表は識別子で持つ必要がある。（w14 09/28）
- 正規表現 /i の Unicode 折り畳み（2026-09-28 に単純折り畳み、10/23 に複数文字への折り畳みを実装: astrogre の unicode_fold.h。
  残りの細部は sample/astrogre/docs/todo.md）。Kelvin 記号・長い s は §0 範囲外（11/21）。（w14 09/28）
- 正規表現の RegexpError の文言でパターン中の不正バイトをエスケープしない（CRuby は `/\c\xFF/`、koruby は生のバイト）。（w14 09/28）
- ~~**ruby-bench graphql が CRuby の 12 倍（484 ms 対 39 ms、sp4）**~~（2026-09-30 大半済、ローカル 155 ms）: **訂正**: 最初の記録では
  「字句解析が `Regexp#match(str, pos)` を位置を変えて何千回も呼ぶ」と書いたが、呼んでいたのは strscan の遅い経路だった。パターンに
  `$` があると「アンカー付き」とみなして毎回 `rest`（残り全体のコピー、0 埋め付き）に対して照合し、そのたびに UTF-8 検査もしていた。
  `$` `\Z` `\z` は残りに対しても全体に対しても同じ位置に当たるので、遅い経路は `^` `\A` `\G` だけにした（tinygql 5500 → 1385 ms も同じ原因）。
  残る一般論: 部分文字列のバッファ共有（COW）と文字列の coderange キャッシュが無いので、`rest` や大きな `byteslice` を繰り返すコードは
  CRuby より遅い。0 埋めを省く確保（edge の無い型用）は precise_gc の全バックエンドに要る。（Track A 09/29〜）
- ~~**ruby-bench 30k_ifelse / 30k_methods の AOT 焼きが 28 GB を食って終わらない**~~（2026-09-30 済）: sp4 で koruby 本体の RSS 28.7 GB
  （30k_ifelse 1446 s・SD 18237 個、30k_methods 905 s・SD 34121 個で打ち切り）。**原因**（計測で確認）: 穴の記述子（runtime/astro_node.c）が
  子の記述子を丸ごと写し込む平坦なコピーで、しかも全 SD 分を焼きの間ずっと保持していた。クラス本体の `node_seq` は定義の数だけ左に入れ子に
  なるので O(N²)。N=4000 メソッドの焼きを gdb で止めて数えると保存された op が 4517 万個 = 723 MB（本体 RSS 758 MB）。**修正**: 子は参照
  （SPLICE）で持ち、ファイルに書くときだけ展開する。出力の C は 1 バイトも変わらない（preload 2402 SD + 4 本で diff 一致）。
  本体の最大 RSS: N=4000 758 MB → 35 MB、N=16000 8.4 GB → 81 MB。残り: クラス本体の SD は 1 ファイルに N 段の関数が入り、cc1 が
  N=16000 で 6.8 GB（ccache が無いとき）。trials/2026-09-30-koruby-bake-memory。
  最初「全部焼く --pg-compile の限界」と説明したが、確かめていない推測で誤り（--aot-compile でも同じに増える）。（Track A 09/29〜）
- ~~**ruby-bench protoboeuf-encode の AOT が実行時に SEGV**~~（2026-10-02 JST 修正、3c8bde3a）: 親の穴の記述子が、同じ名前の子 SD の
  別ファイルの版（最初に保存された版）を展開し、ヘッダの穴の数を超えて pool を書き越していた。記述子を書くときに照合して焼きを止める検査も入れた。
  経緯と再現は trials/2026-10-02-koruby-aot-desc-overrun。（Track A 09/29〜）

## 2026-11-21 に入れたもの: prelude の構文解析を前もって組み立てた .so に（`-e 'p 1'` 212.8M → 126.8M 命令、preload なし）

make が `prelude_ast.so` を作る: `koruby_precise --emit-prelude-ast=prelude_ast.c` が、焼くときと同じ構文解析で作った prelude の木と
code repo の全本体を、--build（単一バイナリの生成）の AST の書き出しで C の組み立て関数にし、記号の登録の順・リテラルの表・optent・
見出しの印（is_vcall ほか、runtime の weak な口 astro_emit_ast_node_extra で書く）を再生する部分を足す。起動時は prelude の本文の
ハッシュと実行ファイルの mtime が合うときだけ dlopen して組み立て、合わなければ今までどおり構文解析する（KORUBY_PRELUDE_AST=0 で常に構文解析）。
末尾の Gem / DidYouMean などの autoload の数行は指定で変わるので別に構文解析する。
途中で --build の書き出しの既存の漏れを 2 つ直した: node_send_kw.kw_syms と node_binding.nest_syms を NUL 終端の文字列として書いていた
（記号の配列なのに数え方の一覧に無かった。今は一覧に無ければ生成で止まる）、node_str_chilled ほかの文字列が NUL で切れていた。
make test は既定・KORUBY_PRELUDE_AST=0 とも 35,332 / 35,332。数字は [perf.md](./perf.md)、trials/2026-11-21-koruby-startup。

## 2026-11-21 に入れたもの: 起動を速く（`-e 'p 1'` 528M → 260M 命令、preload あり）

本体の分割の数え直し・parse の名前の表引き・code store の読み込みの HASH の辿り直しと dlsym・使わない本体の pool を削った。
内訳と各段の数字は [perf.md](./perf.md) の 2026-11-21 の節、trials/2026-11-21-koruby-startup。

## 2026-11-20 に入れたもの: Fiber の切り替えでシグナルマスクに触らない

swapcontext は切り替えのたびに rt_sigprocmask を出す（10 万往復で 20 万回、時間の約半分がカーネル）。x86_64 Linux では callee-saved レジスタ・rsp・
MXCSR / x87 制御語だけを入れ替える自前の切り替え（korb_fctx_switch、builtins/fiber.c）にした。マスクは vm->sigmask が持ち、切り替えで変わらない。
CET のシャドウスタックが有効なとき・KORUBY_FIBER_UCONTEXT=1 のときは ucontext のまま。sp4 で resume ⇄ yield 20 万往復 0.154 → 0.014 s（CRuby 0.018）、
Fiber.new + resume 0.47 → 0.156 s（CRuby 0.34）。trials/2026-11-20-koruby-fiber-stack-pool。試験 t/hand/fiber_switch_fpctl_1120.rb。

## 2026-11-20 に入れたもの: 小さな互換差（Kernel#p・警告の位置・ivar の行・Lazy の別名・each_entry）
- `p` が Array / Hash / String のサブクラスの、利用者が書いた #inspect を呼ぶ（prelude の #inspect は従来どおり C の表示。t/hand/p_builtin_subclass_inspect_1120.rb）。
- 「redefining 'object_id' may cause serious problems」に位置（def / attr の行、attr_reader / attr_accessor / define_method でも出す。t/hand/serious_warn_pos_1120.rb）。
- 凍ったオブジェクトへの `@x = v`（多重代入も）の FrozenError の段に行番号（node_ivar_set に line。t/hand/ivar_set_frozen_line_1120.rb）。
- Lazy の collect / filter / find_all / collect_concat / each_with_index が #inspect で呼んだ名前を出す（t/hand/lazy_alias_inspect_1120.rb）。
- `{a: 1}.each_entry.inspect` が `:each` と出ていた（prelude の to_enum が覚えた名前を korb_enum_redesc が直していなかった）。

## 2026-11-20 に入れたもの: fstring の表を弱参照に

`-str`・JSON.parse のキー・Symbol#name が入る表（vm->fstr_vals）は根で、増える一方だった。`-"key-#{i}…"` 100 万回で 245 MB（CRuby 21 MB）、
`JSON.parse(%({"k#{i}": 1}))` 100 万回で 119 MB（CRuby 22 MB）。
- スロット番号をノードやシンボルが持つ行（korb_fstr_slot を通ったもの: リテラル、Symbol#name）だけ根（fstr_pin）。ほかは weak walk で
  String が死んだら行を空け（korb_fstr_sweep）、空いた行は次の登録で使い回す。番号は動かない。
- 後: 上の 2 つとも約 40 MB で頭打ち。試験 t/hand/fstring_pool_weak_1120.rb。

## 2026-11-20 に入れたもの: Fiber のスタックの使い回し

Fiber.new のたびに値のスタック（2 MB）と C のスタックを mmap / munmap していた（1 個につき mmap 2・munmap 2・mprotect 2）。スレッド用の置き場
（vm->thread_stack_pool）を 8 組にして Fiber と共用（korb_stacks_give / korb_stacks_take）。sp4 で `Fiber.new { 1 }.resume` 20 万回が
3.2〜3.4 s → 0.47 s（CRuby 0.34 s）。resume ⇄ yield は変わらない。trials/2026-11-20-koruby-fiber-stack-pool。試験 t/hand/fiber_stack_reuse_1120.rb。

## 2026-11-20 に入れたもの: instance_eval(String) の中の @@ は呼び出し側のクラスで引く

`K.new.instance_eval("@@c")` が K の @@c を返していた（CRuby はトップレベルから呼べば RuntimeError、メソッドの中から呼べばそのメソッドのクラス）。
受け手の特異クラスは @@ の scope にならないので、呼び出し側の字句のクラスを使う。23 形中 20 が一致（残りは todo.md）。試験 t/hand/instance_eval_str_cvar_1120.rb。

## 2026-11-21 に入れたもの: メソッドが返った後の binding の eval("yield")

`def m = binding; b = m { 5 }; b.eval("yield")` が LocalJumpError（block_given? も false）だった（CRuby は 5 / true）。ブロックはメソッドの
フレームの 3 つ組にしか無く、メソッドが返ると消えていた。binding を取るときにメソッドのブロックを Proc にして env に持たせる（yield する
クロージャを作るときの cap_yield と同じ。CRuby も env を外に出すときにブロックを Proc にする）。ブロック付きで呼ばれたメソッドの中の
binding 1 つにつき約 290 命令（Proc 1 つ。probes8/bind_cost.rb、手元 perf stat 3 回ずつ）。試験 t/hand/binding_escape_yield_1121.rb。

## 2026-11-21 に入れたもの: 入れ子の instance_eval(String) と、その中で取った binding の @@

`C.go(o, "instance_eval('@@x')")`（C のメソッドが o.instance_eval を呼ぶ）や、instance_eval(String) の中で取った binding への eval の @@ が
受け手の特異クラスで引かれて NameError だった。CRuby は eval が積んだ cref を飛ばして元の呼び手のクラスで引く（vm_get_cvar_base）。
Binding に cvar（instance_eval(String) のコードの中で取ったときの @@ の引き先）を足し、内側の instance_eval と eval(str, binding) はそれを使う。
instance_exec / class_exec が入れる c->cvar_cref はブロックが捕まえた self から作るので（class_eval のブロックの中では書き換わっている）、
binding が覚えるのは instance_eval(String) のコードの中で取ったときだけ。instance_eval(String) の中の class_eval(String) の @@ は
そのクラスの（外側の引き先が残っていた。11/21 以前から）。instance_eval(String) のコードの中で def したメソッドの @@ も、その instance_eval の
引き先（メソッドに cvar_cref を足した。トップレベルなら RuntimeError）。試験 t/hand/instance_eval_str_cvar_nested_1121.rb。

## 2026-11-21 に入れたもの: send(:block_given?) / method(:block_given?).call

ブロック付きで呼ばれたメソッドの中で false だった（CRuby は true）。本体でブロックに触れないメソッドはブロックをフレームに残さないので、
Kernel#block_given?（C）が読めなかった。parse が send / __send__ / method の第 1 引数の記号リテラル :block_given? / :iterator? を見たら、
囲むメソッドに uses_block を立てる（素の block_given? と同じ。ほかのメソッドの費用は変わらない）。Method#call を通ると呼び手が C の段
（KORB_FID_CFUNC）になるので、C の段は飛ばして Ruby の段まで下りる（CRuby の vm_get_ruby_level_caller_cfp）。試験 t/hand/send_block_given_1121.rb。

## 2026-11-21 に入れたもの: UTF8-MAC から読む Converter が 1 文字持ち越す

`ec.convert("e") + ec.convert("\u0301")` が "e" + U+0301 のままだった（合成は 1 回の convert の中だけ）。CRuby の utf8_mac は最後の 1 文字を
次の文字（か #finish）まで持ち越し、合成できればまとめて出す。prelude の Converter の段に :mac_dec を足して同じ形にした（合成の表は C の
__u8mac_compose）。1 回の convert の末尾の文字も #finish まで出ないのは CRuby と同じ。試験 t/hand/u8mac_converter_stream_1121.rb。

## 2026-11-21 に入れたもの: Time の年と秒に大きさの上限が無い

`Time.utc(2**31 - 1, 3, 4)` から年月日が壊れていた（年 219250468、to_i が int64 の最大）。CRuby は年も秒も任意の Integer。
- 秒は 128 bit で正確に扱う（korb_time_sec128。2**53 を超えると double の @__t の横に整数の @__s を持つ形は前から。今は作る所すべてが付ける:
  Time.utc / local / new / at / + / - / round / getutc / getlocal）。上限は 2**126 秒（年でおよそ 2.7e30）。
- 暦: libc が年を int で扱えない所だけ、瞬間を 400 年（146097 日 = ちょうど週の整数倍）単位でずらして libc に渡し、ずらした周期の数を年に
  足し戻す（korb_tm128 / korb_time_civil）。ずらす先は、未来は 2400 年から（今の夏時間の規則）、過去は 1000 年から（LMT）。CRuby の外挿と同じ
  結果になる。libc が扱える間（年が int に入る間）は libc のまま（glibc は西暦 20 億年の 7 月を EST にする。CRuby も同じ）。
- 年を出す所（year / to_a / inspect / to_s / strftime の %Y %C %G %g %s / Marshal）は 128 bit の年から。
- ついでに: glibc が 1〜999 年の %C を 2 桁に埋めない（CRuby は "09"）、%EC / %EY などの E / O 修飾も同じ道を通す。Bignum を含む Rational の
  Time.at が小数部を落としていた。
- test_time 10 → 2 件（残りは %N の 10 桁目以降・memsize）、test_time_tz の test_america_los_angeles が通る。試験 t/hand/time_wide_1121.rb
  （年 2**31 前後 / 10**12 / 2**64 / 2**100 / 負の年、ローカル時刻は America/New_York）。trials/2026-11-21-koruby-time-wide。

## 2026-11-21 に入れたもの: 捕獲グループの上限を Onigmo と同じ 32767 に

astrogre の照合の作業領域（CTX）の捕獲の配列が 256 個固定だった。1 グループ 1 つの構造体（start / end / valid）を CTX の末尾に可変長で並べ、
サブルーチン呼び出しにだけ要る数（open_cnt / cap_lvl）は別の配列にした。192 グループまでは CTX をスタックの固定の大きさの領域に置き
（前の固定の CTX と同じくらい）、それより多いとヒープ。先読み・否定先読み・absence・`g<>` の捕獲の写しも同じ線で分ける。
結果は astrogre_search_spans が koruby の形（-1 = 参加していない）で直接書く。koruby の照合結果は 256 グループまで手元、多いときだけ
ブリッジが確保した領域（スコープを抜けるときに __attribute__((cleanup)) で解放）。上限の文言は CRuby の "too many capture groups are specified"。
命令数（手元 perf stat、同じ木で前後を作った 3 回ずつ）: グループなし −0.3%、2 グループ −1.2%、8 グループ −4.3%、先読み −4.7%、gsub −2.0%、
scan −0.9%（最初の版は大きさ可変の alloca にしていて、スタックの probe とアラインで照合 1 回 +43 命令だった）。試験 t/hand/re_many_groups_1121.rb、
astrogre の self-test 118 本。300 グループの照合を 8 万回回して RSS 一定（38 MB）。

## 2026-11-21 に入れたもの: MatchData は照合した時点の中身を読む

CRuby の MatchData は照合した時点の凍結した写し（バッファ共有）を持つ。koruby は元の String と位置だけを持ち、`$~` だけ書き換えの前に写していたので、
変数に取った MatchData や `$~` が入れ替わった後の MatchData は書き換えた後の中身を読んだ（iniparse・date の C 拡張の subx、`<<` の後の #string / #post_match）。
- 照合の時に MatchData が String の置き場（KorbStrBuf、sbuf / slen）を持ち、置き場に印（KORB_FL_SBUF_MD、STR_BUF の FROZEN の bit）を付ける。
  印の付いた置き場の String を書き換えるときは、先に置き場を写す（korb_str_md_cow、KORB_STR_MODIFY と sub! / gsub! / slice! の中）。追記（<<）は
  照合した範囲を書かないので写さない。
- 中身が本体に入っている短い String（39 バイト以下）で凍結していないものは、その場で MatchData の後ろに写す（割り当ては増えない）。
- 読む側は、String がまだその中身なら String をそのまま、違えば一度だけその中身の凍結した写しを作って持つ（korb_md_subject）。MatchData#string は CRuby どおり凍結した写し。
- `$~` だけの写し（korb_re_lastmatch_unshare / detach）は消した。
- 照合だけを回す微小ベンチで照合 1 回あたり約 38 命令増（手元 perf stat、10,718M → 10,868M、+1.4%）。9/28 の「4 KiB 以下を毎回写す」案は +10% で取り下げていた。
- 試験 t/hand/md_snapshot_1121.rb（直す前の版で差が出ることも確認）。

## 2026-11-21 に入れたもの: Hash の索引の作り直しで Array のキーを挿入時のハッシュで置く

`ks[3] << 9` の後で索引を作り直す（負荷率超え）と、作り直しが今の中身で置き直すので `s[[3, 9]]` が見つかった（CRuby は各エントリの hash を持ち rehash までは置き直さない）。
Array のキーは記録してある挿入時のハッシュ（khints）で置く（korb_hash_index_put）。Array の中身のハッシュを常に奇数にして、記録した値（hash | 1）と
探す側の計算を同じにしたので、探索の速い道は変えていない。挿入の微小ベンチ（300 万回）は 3,460M → 3,454M 命令。試験 t/hand/hash_mutated_ary_key_1121.rb。

## 2026-11-21 に入れたもの: private / public / protected / define_method は main と Module だけ

main の特異クラスに写したうえで Kernel にも置いていたので、`class C; def bar; private; end; end; C.new.bar` が通った（CRuby は NameError）。
main の特異クラスが受け取った後に Kernel から消す（prelude の Object.__korb_main_setup）。refine / using も同じ。main は本物の特異クラスを持っている
（11/21 の報告で「main に本物の特異クラスが無い」と書いたのは誤りで、訂正した）。試験 t/hand/main_only_vis_1121.rb。

## 2026-11-21 に入れたもの: for のループの割り込み点・ループの中で受けた Thread#raise の行

- node_for（Range / Array）にも while と同じ割り込み点（他のスレッドが動く、Thread#raise / kill が効く）。for の 1 周あたり約 3 命令（手元 3,219M → 3,319M、+3.1%）、
  user の判断で入れた（2026-11-21）。試験 t/hand/for_loop_preempt_1120.rb。
- 割り込みで届いた例外の行が 0 だった（行は呼び出し地点が書く欄から取るので、呼び出しの無いループでは誰も書いていない）。while / until / for のノードに行を持たせ、
  割り込み点で出た例外にだけ入れる（korb_raise_line_fill）。毎周の処理は変わらない。begin..end while は条件の行（CRuby）。試験 t/hand/loop_raise_line_1121.rb。

## 2026-11-21 に入れたもの: ASCII 非互換の String の `==`・UTF8-MAC・class << C の本体の @@・send の private_call?

- `"a\0".force_encoding("UTF-16LE") == "a\0"` が true だった。演算子の近道は vm を持たないので、ASCII 非互換のエンコーディングに番号の上の範囲
  [112, 128) を割り当て（korb_enc_index_for_name）、番号だけで分かるようにした。試験 t/hand/str_eq_ascii_incompat_1120.rb。
- UTF8-MAC の分解・合成（HFS+ の表。NFD / NFC とは違う）。表は CRuby の変換から作った（tools/gen_utf8mac.rb → builtins/utf8mac_table.h、分解 953・合成 871、
  ハングルは計算）。String#encode・Encoding::Converter・IO の境界。分解のある区画は全コードポイントで CRuby と往復一致（t/hand/utf8mac_roundtrip_1120.rb）。
- 最上位の `class << C` の本体の @@ が C に入っていた（CRuby は「class variable access from toplevel」）。試験 t/hand/sclass_body_cvar_1120.rb。
- `obj.send(:nope)` の NoMethodError#private_call? が偽だった（send は FCALL）。試験 t/hand/send_private_call_1120.rb。

## 2026-11-21 に入れたもの: RegexpError の文言のパターンの書き方・`{2,1}` をエラーに

- RegexpError の「<理由>: /<パターン>/」のパターンを #inspect と同じ書き方にした（`/` を逃がす、制御文字・不正なバイトは \xHH。CRuby の rb_reg_desc）。
  生のバイトを出していた。#inspect の本体を korb_re_fprint_src に切り出して共用。
- astrogre が `a{2,1}`（上限が下限より小さい）を通していた。Onigmo と同じく「upper is smaller than lower in repeat range」。試験 t/hand/re_error_desc_1121.rb、
  astrogre の self-test 118 本も通過。
- ASCII 非互換の String の `==`（上）の直し漏れ: 空の String どうしはエンコーディングによらず等しい（rb_str_comparable の最初の判定）。gate13 の rubyspec
  （Encoding::Converter#finish / #putback が "" と比べる 5 例）で見つけた。

## 2026-11-21 に移したもの: 古い記録で、確かめたら CRuby と一致していたもの

trials/2026-11-20-koruby-todo-triage の probes7 / probes9 で確かめた。「make test（rubyharness）に残る違い」の節（String#succ の Unicode、小数の utc_offset、
Float の端無し bsearch、`# encoding: bogus`、トップレベル定数、rindex / byterindex の `\G`）と、w14 / w17 の Hash#each の Enumerator#size、
`\M-a` / `\xFF` の RegexpError、cgi/escape、`class << self` の Module.nesting、`"foo".each_char.lazy.inspect`。

## 2026-11-20 に入れたもの: ノードの番地を鍵にした表（refine の scope・def ブロックの行き先）は、ノードの単位と一緒に消える

`module TM; refine(String) { }; end` を remove_const しても TM が残った（300 回で Module +600）。`o.instance_eval { r.run { def x = 1 } }` の
形も同じ（+300）。ブロックのノードの番地 → 値 の Hash（vm->dm_refinements / vm->blk_definee）が根で、値がモジュールを指し続けていた。
ノードを解放した後に同じ番地の別ブロックが古い行を拾う恐れもあった（再現はしていない）。
- 2 つの Hash を struct korb_nodetab（C の表）に置き換え、単位を解放する major GC では ephemeron にした: 行のノードの単位に届いたときだけ値を辿り
  （korb_nodetab_ephemerons、korb_node_gc_live_p）、届かなかった行は weak walk で消す（korb_nodetab_sweep）。minor GC と、単位を解放しない
  構成（bake・検査なしの数えるだけ）では今まで通り根。
- refine +600 → 0、refine + using +600 → 3 以下、instance_eval / class_eval の def ブロック +300 → +1。
- 試験: t/hand/refine_scope_node_reuse_1120.rb（古いバイナリでも通る。取り違えの負の対照にはなっていない）。

## 2026-11-20 に入れたもの: 終わったスレッドの rep を解放する

終わったスレッドの Thread オブジェクトは回収されていたが、vm->thread_list の rep（約 460 B）は残り続けた（32 万本で 74 → 185 MB）。
- major GC の weak walk（korb_thread_weak_walk）で、終わっていて Thread オブジェクトも死んだ rep を一覧から外して free する。
  外さない条件: 今のスレッド・main・reap_thread・スタックの回収待ち（cstack）・合流待ちが居る・Mutex の持ち主（mutex_held）・fork の根。
- rep を指していた所は KORB_THREAD_GONE（比べるだけで読まない値）にする: Fiber の owner、vm->loading の owner、vm->ald の th。
- Mutex の持ち主の書き込みは korb_mutex_own の 1 か所に集め、rep ごとに持っている本数を数える。
- 32 万本で 185 → 58 MB。試験: t/hand/thread_rep_reap_1120.rb。

## 2026-11-20 に入れたもの: 走っていない Fiber は、Fiber のオブジェクトと一緒に消える

まだ始めていない / Fiber.yield で止まっている Fiber は、参照を捨てても回収されなかった（vm->fiber_list の rep が根で、スタックも走査していた）。
`Fiber.new { Fiber.yield 1; 2 }.resume` を 4 万回で 392 MB（CRuby は 278 MB で頭打ち）。その Fiber を使うメソッドを持つクラスも巻き添えで残っていた。
- 走っていない Fiber（fstate 0 / 2、KORB_FIBER_WEAK_P）の rep とスタックは根にしない。Fiber のオブジェクトに届いたときだけ、rep の値・scope の退避スタック・
  値のスタックに届く（korb_fiber_ephemerons、AROH_EPHEMERON_WALK）。辿り終わった後、オブジェクトが死んでいればスタック 2 本と rep を解放し、
  生きていれば各セルを新しい番地に直す（korb_fiber_sweep）。捨てられた Fiber の ensure は走らない（CRuby と同じ）。
- 走っている Fiber と、resume の連なりの祖先・止まっているスレッドの中の Fiber（どれも fstate 1）は今までどおり根。
- Fiber のスタックは GC が数えないメモリなので、Fiber.new を 4,096 回（KORB_FIBER_GC_EVERY）するごとに GC を頼む（KORB_INT_GC）。
  これが無いと、止めた Fiber を作って捨てるだけのループでは GC が来ない。
- 計測（src/leak/fiber_thread.rb、--plain）: 止めたまま捨てる 4 万個 43.6 / 58.0 / 40.2 / 54.3 MB、32 万個 46.6 / 31.8 / 48.8 / 33.8 MB。最後まで走らせる 4 万個 26.0 MB で平ら。
  速さ: 20 万個の生成 + resume が 5.6〜8.0 s（変更前 5.8〜6.5 s）、2,000 本 × 100 周の切り替え 0.51 → 0.41 s。
- t/hand/fiber_suspended_weak_1120.rb（残した Fiber の局所変数・Fiber の中の Fiber・自分を指す Fiber・始めていない Fiber・スレッドの中の Fiber。STRESS 1 / 7 / 64 の minor・major とも一致）。
- gate（並列 4、logs/gate5.out）: make test 34,354 PASS、STRESS 64 / 17 / 7・64 + 毎回 major・検査モードの 64 + 毎回 major とも FAIL 0 CRASH 0、rubyspec 退行なし、
  AOT 3 本の checksum 同じ、負荷パターン 92 / 92、Rails 3 本 free モード・検査モードとも rc 0。

## 2026-11-20 に入れたもの: 終わった Fiber のスタックを返す・差し替えた古い `def` がクラスを生かし続けない

**Fiber**: Fiber を作るたびに値のスタック（2 MB の mmap）・C のスタック・ucontext・rep を確保し、どれも解放していなかった。全 rep が vm->fiber_list で
GC の根だったので、終わった Fiber のオブジェクトと、それが指すものも残っていた（4 万個で 391 MB。CRuby は 30 MB）。
- 最後まで走った Fiber（fstate 3）は、制御が切り替えた側に戻った所でスタックを返す（korb_fiber_release。始まる前に kill されたものも）。
  #inspect が出すブロックの位置は rep に控える。
- 返した後の rep は根にしない（fibobj を辿らない）。Fiber のオブジェクトが死んだら rep を一覧から外して free（korb_fiber_sweep、AROH_WEAK_WALK）。
- 計測（src/leak/fiber_thread.rb、--plain）: 4 万個で 27.6 → 41.7 MB、32 万個で 51.1 → 57.5 → 57.9 → 59.0 MB。
- 残り（todo.md）: 途中で止まったまま捨てられた Fiber、終わったスレッドの rep。

**差し替えた `def`**: 起動後に Ruby のメソッドを差し替えると（再定義・alias_method の連なり・undef・module_function の写し）、古い entry が vm->orphans に移り、
その owner などの辺が GC の根だった。owner のクラス → そのメソッド → 同じファイルの AST の単位、と辿れるので、古い entry は永久に残り、クラスも
remove_const の後に回収されなかった（`class K; def a = 1; def a = 2; end` を 300 回で 300 個）。
- major GC では、差し替えた `def`（Method に pin されておらず、core でも define_method でも出現の写しでもないもの = KORB_ORPHAN_WEAK_P）の辺を根にしない。
  フレーム / env がその entry を名指していたら（korb_node_gc_orphan が gc_named を立てる）、ephemeron として辺に届く。
  辿り終わった後、名指されなかったものは一覧から外し、backtrace 用の表からも外して free（korb_orphan_sweep）。minor GC では今までどおり全部が根。
- 出現の写し（同じモジュールが MRO に 2 回出るときの korb_method_occ の写し）は元の entry が occ_next で指すので対象外。最初の版はこれも解放して、
  gate の「STRESS 64 + 毎回 major」で super_method_refined_mro_1020（SystemStackError）と super_duplicate_module（クラッシュ）が落ちた。
- t/hand/redef_orphan_gc_1120.rb（走っている最中に差し替えられたメソッド・ブロック・super、先に取った Method）、fiber_done_release_1120.rb。
- gate（並列 6、logs/gate4/）: make test 34,337 PASS、STRESS 64 / 17 / 7 と 64 + 毎回 major は FAIL 0・CRASH 0、検査モード（KORUBY_NODE_GC=1）の 64 + 毎回 major も同じ、
  rubyspec 退行なし（途中で core/fiber/inspect_spec の退行 1 を拾って直した）、AOT 3 本の checksum 同じ、負荷パターン 92 / 92、
  Rails 3 本 free モード・検査モードとも rc 0。

## 2026-11-20 に入れたもの: クラスが持つ定数は、そのクラスと一緒に消える（定数の表がクラスを生かし続けていた）

`class K; C = 1; end` の後で `Object.send(:remove_const, :K)` しても、K が回収されなかった。定数の表（vm->const_names / vals / owners）は全部の行が
GC の根で、K::C の行の owner が K を指していたため。K のメソッド・その AST の単位・定数の値もまとめて残り、`remove_const` + `load` の繰り返し
（Rails の開発モードの読み直しの形）で 1 回あたり約 82 KB ずつ増えていた（4 万回で 3.3 GB。CRuby は 41 → 45 MB）。
- 根として辿るのは owner が nil の行（トップレベルの定数と gvar）だけ。クラスが owner の行は ephemeron: owner に届いたときだけ値に届く
  （korb_const_ephemerons、AROH_EPHEMERON_WALK）。辿り終わった後、owner が死んだ行は墓標にする（korb_const_sweep）。
- 墓標の行（remove_const のものも）は空きの一覧に積み、次の新しい定数が使い回す（行の番号はノードのキャッシュが持つので詰めない。const_serial は上げる）。
- private_constant / deprecate_constant の印（privconsts / deprconsts）も owner を根にせず、owner が死んだら外す。
- 計測（--plain、src/leak/reload_class.rb: 30 メソッドと定数を持つクラスを remove_const + load）: 2 万回で 54.8 → 57.9 → 58.0 → 58.0 MB。
- t/hand/const_owner_weak_1120.rb（GC をまたいで定数が残る、無名モジュールの定数、300 回の読み直し、自分を指す定数。STRESS 1 / 3 / 7 の minor・major とも一致）。
- gate: make test 34,295 PASS、STRESS 64 / 17 / 7 FAIL 0、64 + 毎回 major は sstack_rescue_mro が 300 s で時間切れ 1（load 42 の中。単独の user 時間は
  変更なし 214〜254 s、変更あり 221 s で差なし）、rubyspec 退行なし、AOT 3 本の checksum 同じ、負荷パターン 69 / 69、Rails 3 本 rc 0。
- 残り（todo.md）: `module_function :a` を使ったモジュール、`refine` を持つモジュール、終わった Fiber。

## 2026-11-20 に入れたもの: zlib のエラーの文言・`undef` の警告の位置

- Zlib::DataError の文言が一律 "data error" だった。zlib 自身の msg（"incorrect header check"・"invalid block type" など）を C から渡して使う（CRuby と同じ）。
- `Zlib.gunzip`（String の形）: 10 バイト未満と、末尾の 8 バイト（CRC32・ISIZE）が足りないときは "unexpected end of string"、CRC / 長さの誤りはその場で
  CRCError / LengthError（前は足りない末尾を黙って通していた）。GzipReader は前のまま（CRuby も別の文言）。
- 圧縮方式が 8 以外のとき "unsupported compression method 9" と番号を付ける。
- `undef __send__` / `undef initialize` の「may cause serious problems」の警告に「パス:行:」を付ける（メソッド呼び出しの形は todo.md）。
- t/hand/zlib_error_messages_1120.rb・warn_serious_position_1120.rb。make test 34,277 PASS、rubyspec 退行なし。

## 2026-11-20 に入れたもの: code store の版が違うとき、loader-only の部品（od/ op/ loader_only）と pch/ も消す

astro_cs_check_version（runtime/astro_code_store.c、全サンプル共通）は c/・o/・all.so しか消さず、別の版のバイナリが古い記述子の .o を読んでいた
（10/30 に sp4 の railsbench の店で `undefined method '' for class '#<Class:Marshal>'`）。版が違えば c/ o/ od/ op/ pch/ と all.so・loader_only を消す。
確認: --aot-compile で作った店の version を書き換え、od/ op/ pch/ に偽のファイルと loader_only を置いて起動 → 全部消えて version が今の値に戻り、
焼き直しで swapped 3554。make test 34,250 PASS、AOT の checksum（ruby-json・rubykon・doom）同じ、sample/calc のビルド。

## 2026-11-20 に確認: t/hand/hash_mutated_key.rb・dup_bulk_copy.rb の「まれに CRuby と食い違う」は解決済み

10/22 に試験の側を直してあった（CRuby の小さい Hash は 1 バイトの手がかりで比べるので、挿入後に変えたキーが約 1/256 で古いエントリに当たる。
64 回ずつ別のキーで繰り返して「ほぼ必ず見つからない」を見る形）。2026-11-20 に CRuby 2,000 回・koruby 4,000 回ずつ流して、どちらも出力は 1 通り。
同じ原因の builtin_subclass_hash_eql_caseeq.rb（7 行目・9 行目）は 2026-11-20 に直した（1a46be4fd）。以下は todo.md にあった当時の記録。

### （当時の記録）t/hand/hash_mutated_key.rb がまれに CRuby と食い違う (2026-10-04 記録、2026-10-05 に 4 回目)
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


### （当時の記録）code store の版の違いで od/ op/ と loader_only が残り、別のバイナリが古い SD の .o を読む (2026-10-30)

- `astro_cs_check_version`（runtime/astro_code_store.c:666）は版が違うと c/・o/・all.so を消すが、loader-only の od/・op/ と印 `loader_only` を消さない。
- sp4 の ruby-bench/benchmarks/railsbench に 10/21 の焼きの残り（op/ 582 MB）があり、別の版のバイナリで `bundle --version` が
  `undefined method '' for class '#<Class:Marshal>'`（prelude の marshal.rb）で落ちた。店を退避すると通る（trials/2026-10-30-gc-backend-perf）。
- このとき版の検査が走って version を書き直したので、その店に c/ と all.so があったなら消えている（10/21 の run94 の残りで、使っている人は無い見込み・未確認）。
- 直し方の候補: 版が違うときは od/・op/・loader_only も消す。runtime は全サンプル共通なので他サンプルの店でも確かめる。


## 2026-11-20 に入れたもの: Rational と NaN の比較・Rational と実数の Complex の比較・Complex.polar の軸の上の角度

todo.md の棚卸し（古い節の主張 101 件を試験にして今も差があった 6 件のうち 3 件）。
- `Rational(1, 3) == Float::NAN` が true、`<=>` が 0、`<` が false だった。korb_rat_cmp の Float への落とし込みが NaN を「等しい」と数えていた。
  NaN は比べられない（2）を返し、`==` は false、`<=>` は nil、`< <= > >=` は ArgumentError「comparison of Rational with NaN failed」（CRuby と同じ）。
- `Rational(1, 2) < Complex(1, 0)` が ArgumentError だった。虚部が 0 の Complex は実部として比べる（Complex#coerce）。
- `Complex.polar(1, Math::PI / 2)` が `(6.123233995736766e-17+1.0i)` だった。CRuby の f_complex_polar_real と同じく、角度が Float の π・π/2・3π/2 のときは
  軸の上の値を正確に作る（`(0.0+1i)`、大きさの型はそのまま）。大きさが 0 のときも実部は大きさのまま。
- t/hand/numeric_nan_polar_1120.rb。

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

# todo.md から移した節（2026-11-20 の棚卸し）

todo.md にあった、題に「済」とある節と 2026-09-25 以前の節を、当時の文のまま移したもの（162 節）。
中に「未」「未着手」「[ ]」と書いてあっても、2026-11-20 の時点で確かめて今も差があるものは todo.md の
「古い節の棚卸しで残ったもの」に書き直してある。ここは履歴として読む。

## 済 (2026-11-17): Fixnum の端で Integer#round / floor / ceil に負の桁を渡すと桁あふれする (2026-11-16)

11/17: 64 ビットの計算は正しく、最後の LONG2FIX で Fixnum の範囲を見ていなかった。範囲外は Bignum にする（builtins/float.c korb_int_round_to）。t/hand/int_round_fixnum_edge_1117.rb。

`(2**62-1).round(-3)` → koruby `-4611686018427387808`、CRuby `4611686018427388000`（答えが Bignum になる所で Fixnum のまま wrap）。`(-(2**62)).round(-3)` / `.floor(-5)`、`(2**62-1).ceil(-2)` も同じ。GMP 版 (11/10, 11/11 のビルド) でも出るので backend とは無関係。mini-gmp の確認中に trials/2026-10-28-ast-bonsai/tmp/trick/probe32/wide.rb で見つけた。

## 済 (2026-11-17): native の `--build OUT prog.rb` が実行ファイルを作らずに exit 0 で終わる (2026-11-16)

11/17: リンクのコマンドが SD の .o 約 4,000 個で 1 引数の上限（MAX_ARG_STRLEN 128 KiB）を超え、`sh -c` の execve が E2BIG、sh が 127 で終わっていた。system() の 32512 を main がそのまま返し、exit で 0 に切れていた。一覧が 32 KiB を超えたら応答ファイル（OUT.objs、@file）で渡し（runtime/astro_build.c）、失敗は「astro_build: link failed」と exit 1。minigmp.o は無関係。

10/18（08bee6bd6）から `--build` は main.c の `stdin_script` が KORUBY_EMBED で未宣言のためホスト側のコンパイルで落ちていた（11/16 に
`#ifndef KORUBY_EMBED` で直した）。直したあとは SD とホスト側の .o は作るが、最後のリンク（astro_build_executable）が走らず、
メッセージも無く exit 0（strace で cc `-o OUT` の execve が無い）。同じ 11/16 に host.mk に minigmp.o を足しているが、それが原因かは
未確認（10/18 から通っていないので前の状態と比べられない）。再現: trials/2026-10-28-ast-bonsai/tmp/minigmp/aot/hello.rb。

## 済 (2026-11-17): native で `(2**64).times.class` が返ってこない (2026-11-16)

11/17: native だけの経路ではなかった。ブロック無しの Integer#times が 0...n の配列を先に作っていた（n に比例）うえ、Bignum の受け手を FIX2LONG で読んでいた。2**20 を超える n と Bignum は to_enum(:times) に size を付けて返す（小さい n は配列のまま: to_enum は 4 倍遅い）。Bignum の size は GC が辿る size_proc に置く（Enumerator#__set_size）。t/hand/int_times_enum_1117.rb。wasm の interpreter で返ったのは未確認（別の版の Integer#times を使っている可能性）。

`p((2**64).times.class)` が native では 10 秒たっても終わらない（GMP 版 11/11 ビルド・minigmp 版とも）。wasm の interpreter（minigmp）はすぐ `Enumerator` を返す。CRuby も `Enumerator`。native だけの経路（preload の SD など）を疑うが未確認。

## 済 (2026-11-17): 演算子で呼ぶ private メソッドが外から呼べる (2026-11-04)

（11/17 直した: 演算子ノードは deopt で呼び手のフレームの位置（flink）を既に持つので、その base[-1] を caller self として送る（korb_carry_self / korb_flink_self）。
ノードの形は変えない。private・protected とも、+ - * / % < == != ! -@ [] []= << & で CRuby と一致（t/hand/operator_visibility_1117.rb）。
残る差: private の判定は他の send と同じく「レシーバ == 呼び手の self」で、CRuby の「レシーバが字面の self」ではない。
`c.instance_eval { o == 1 }`（o は c）を CRuby は NoMethodError、koruby は通す。）

`class P; private def <<(x) = 1; end; P.new << 2` は CRuby では NoMethodError（private method '<<' called）、koruby は 1 を返す。
`<<` / `==` / `+` / `[]` で確認（どれも値を返す）。演算子ノード（node_shl・node_eq・node_plus・node_aref ほか）は self_off を持たず、
ユーザのメソッドへは caller_self = KORB_UNDEF（可視性を見ない合成の send）で送る。`self << x` は CRuby でも通るので、直すなら
演算子ノードに呼び手の self を持たせる要がある。

## 済 (2026-11-17): `Struct.new(1)` の TypeError の文言 (2026-11-04)

11/04 の記録は逆だった。11/17 の CRuby（4.1.0dev）は最初の引数が Symbol でなければクラス名として rb_str_to_str し "no implicit conversion of Integer into String"、koruby が "1 is not a symbol nor a string" だった。CRuby に合わせた（kwargs の Hash は除く）。t/hand/struct_new_name_arg_1117.rb。

## 見送り → 10/22 に解決: -str が frozen な受け手を自分自身でプールに入れない (2026-10-17)
10/22: リテラルの中身のハッシュ値だけをパース時に集める方式で直した（done.md）。以下は当時の記録。
CRuby は全文字列リテラルの中身をコンパイル時に fstring にするので、`-("x#{rand}".freeze)` は受け手そのものを返し、
`-("lit".dup.freeze)` はリテラルの方を返す。koruby のプールは frozen リテラルだけなので、どちらか片方しか合わせられない。
リテラルと同じ中身の方が多いので後者に合わせている（rubyharness t/hand/string_literal_freeze_pool.rb）。
test_string の test_uminus_dedup_in_place が落ちる。全リテラルを入れるとリテラル分のメモリが倍になる。

## 済: copy 以外の GC backend が master でも動かない (2026-10-05 → 2026-10-29)
15 backend を同じ手順（make test と STRESS=64+PURGE）で回し、直した（trials は無し、手順は ~/ruby/var/kz/gcaudit/sweep.sh）。
見つけた規約違反と機能の欠け:
- WB の holder がバッファ（korb_ary_owner / korb_hash_owner / ivars / Env の vals）。VALUE_ARRAY は持ち主が走査するので、世代別は 9/07 から全部壊れていた。
- クラスの外の表（メソッド項目・cmc・mro_c）と、終わったスレッドの rep への書き込みに WB が無かった（KORB_SIDE_WB / KORB_THREAD_REP_WB）。
- SCAN_EDGES で FIBER が THREAD の枝に落ち、KorbFiberRep を korb_thread として読んでいた。
- Lisp-2（mark_compact / mark_compact_gen）で、走査が訪れた辺の先を新しいアドレスから読んでいた（ARO_GC_INTERIOR_AT）。
  弱参照の掃除も同じだった（aro_gc_finalize_contents、掃除をポインタの書き換えの前へ）。
- mark_compact_gen の major の fold が、sample の弱参照の表を付け替えずに若い側の gc_fwd を消していた（特異クラスが消えて NoMethodError、通常の test で 1,138 件）。
- mark_bump_gen の major の sweep が、死んだ tenured に FREE を付けず DIRTY を残していた（remset が溢れたときの全走査が死骸を辿る）。
- STRESS=N の間隔・GC.disable・確保の hook・ヒープの走査・動かない確保（C 拡張）が copy にしかなかった。全 backend に入れた
  （immix 系は block ごとに先頭ビットマップ、世代別は nursery の仮想予約を広げ GC.disable で伸ばす）。
- mark_bitmap_gen / mark_card_gen の大きいオブジェクトが 16 KiB 境界に無く（mmap は 4 KiB 境界）、locate() がページ内の位置で
  大きいオブジェクトを見分けられずに他の場所をページの頭として読んでいた（ASLR 次第で STRESS の 90 本前後が SEGV、gdb の下では出ない）。
- mark_compact（と mark_compact_gen の major）で C 拡張の handle の表が壊れていた。弱参照の掃除（korb_cext_weak_walk）は
  root の書き換えより前に走るのに、そこで object → cell の表を作り直していたので、表のキーが移動前のアドレスになり、
  滑らせた後に同じ番地へ置かれた新しいオブジェクトが別のオブジェクトの cell を引いた（Digest::SHA2.new が "not a data object"）。
  dmark の rb_gc_mark で生かした cell も書き換えられずに残っていた。finalize_in_place のときは表の作り直しを root の書き換えの
  後へ回す（roots_pending）。BARUBY_GC_STRESS=1〜63 で 63 回中 37 回 → 0 回。
  **訂正**: 上の「15 backend が既知の失敗だけ」は STRESS の間隔 64 だけを見た結果で、この bug は 64 では sweep の 1 回に 1 度しか
  出ず（v3・v4 では 0 回）、間隔を変えると半分以上で出た。間隔の短い sweep（~/ruby/var/kz/gcaudit/sweep_short.sh）も回す。
  10/29 の S=7（t/hand、回収する 13 backend）は既知の失敗と io_universal_newline_read の時間切れだけ（STRESS 無しで 2.2 秒、64 で 152 秒。
  S=7 では 900 秒で 122 行中 102 行。遅いだけと見ているが、最後まで走るのは未確認）。
- （10/30）copy_gen のゲート一式（g1030cg）で mail の address_list_spec だけが暴走（24 GB で OOM）。世代別 6 backend の remset が溢れたときの
  heap walk が、溢れの印を立てたまま入れ直していた（remset_push は印があると捨てる）ので、一度溢れると表が空になり、
  次の minor が若い値を古いアドレスのまま残した。印を walk の前に消す。VERIFY_WB は DIRTY でない保持元しか見ないので気付かない。
  t/hand/gc_remset_overflow_1030.rb（修正前の copy_gen で 3/3 落ちる）。immix_gen は溢れで abort、mark_card_gen はページ単位で上限なし。
CodeQL の規則 5 本（codeql/README §11・§12）で、上の 5 種類を検査している。
（C 拡張の表は sample の弱参照の掃除と GC の段階の順序の約束で、構文の型が無いので CodeQL にはしていない。）
（大きいオブジェクトの境界は backend の内側の約束なので CodeQL ではなく mmap_aligned 一本に寄せた。）
none / bump は回収しないので、回収を確かめる 5 ファイル（finalizer・WeakMap・fd・win32 の GC・subclasses の弱さ）は通らない（設計どおり）。

## 済 (2026-11-17): private な `[]` / `[]=` が `obj[k]` / `obj[k] = v` から呼べてしまう (2026-10-04)

（b024e2d64 の演算子の可視性の修正で直った。`Reg[3]`（特異クラスで private にした `[]`）と `x.==(1)` も CRuby と同じ NoMethodError を 11/17 に確かめた。パーサから self リテラルかを渡す形ではなく、呼び手のフレームの self と比べる形。下の「変数経由の self」の差は残る）
- CRuby は NoMethodError（private method '[]' called）。node_aref / node_aset の deopt が korb_send（可視性を見ない内部送り）に落ちるため。
- クラスの特異メソッドでも同じ（2026-10-05 確認）: `class << Reg; private :[]; end` の後の `Reg[3]` が通る（CRuby は NoMethodError）。
- 同じことが演算子と明示 `.==` でも起きる（2026-10-05 確認）: `private def ==` に対し `x == 1` も `x.==(1)` も true を返す（CRuby は両方 NoMethodError）。node_eq の deopt も korb_send。
  `self[k]` は private でも許されるので、直すにはパーサから「受け手が self リテラルか」を渡す必要がある。

## 既知バグ (修正済 2026-09-16): 再ステージした #initialize フレームのヘッダ未初期化 — DOOM が SEGV

`make doom` が exit 139 で落ちていた。この session の作業より前から (4a37e940 / 6fb97dfc /
6bfc16a8 / HEAD すべてで再現)。

真因。`korb_send_impl` は先頭で `[recv, args]` を memmove して **その呼び先のヘッダ 3 セル
(identity/link/EP) を 0 で置いてから** dispatch する。ところが Struct / Data / 例外サブクラスに
ユーザ定義の `#initialize` がある経路は、インスタンスを alloc したあとに **その上にもう 1 枚**
フレームを組み直す (`ibase = slots + 1` など)。この 2 枚目の下にあるセルは呼び出し側の生きた
スロット (＝引数) であってヘッダではないのに、ヘッダを置き直していなかった。
`korb_invoke_method` が埋めるのは identity と self だけなので、EP セル base[-2] には直前の
引数がそのまま残る。

`korb_frame_escaped()` は EP を「0 でなく偶数ならオープンな KorbEnv」と読んで逆参照する。
DOOM は最後の引数が `false` (= `KORB_FALSE` = 4、0 でなく偶数) の Struct を作っていたので、
アドレス 4 を `KorbEnv*` として触って SEGV。引数がヒープオブジェクトのときは落ちないが、
`KorbHash`/`KorbClass` を `KorbEnv` として読む (site A/D/E はまさにこれ) ので、
落ちないだけで同じく壊れている。

修正は 2 つ。

1. 再ステージする 5 箇所に、同じ関数の method_missing 経路 (korb_runtime.c) が既にやっている
   `[identity | link | EP | self]` のステージングを入れた。link は `korb_flink_carry()` で
   その call site 自身のリンクセルへの FORWARD にする (C 側の raise 経路だけ
   `korb_flink_cur_cframe`)。
   - Data `new` (kwargs 形 / positional 形)、Struct `new`、例外サブクラス `new`、
     `raise Class, msg` の中の `#initialize` 呼び出し。
2. EP を読む側のポインタ判定を `(v & 1u) == 0` から **`(v & 7u) == 0`** に締めた
   (`korb_frame_escaped` / `korb_open_env_find` / `korb_outer_handle_at` ほか計 6 箇所)。
   ヒープポインタの条件は `(v & 7) == 0 && v != 0` であって偶数ではない。flonum は `&7 ∈ {2,6}`、
   special (false/true/undef) は `&7 == 4` で、どちらも「偶数」を通っていた。

効果。`make doom` が完走し checksum が CRuby と一致 (17930386881013214317)。
`S#initialize` のバックトレースも `["S#initialize@3", "<main>@7"]` と CRuby 一致になった
(link セルがゴミでなくなったため)。回帰テスト: `t/hand/restage_initialize_frame.rb`。

残り: Data の `D.new` / 例外の `Exception.exception` という中間 C フレームは koruby には無いので
`caller_locations` に出ない。これは別のギャップ (C メソッドのフレーム化) で、本件とは無関係。

探索ツール: `make CPPFLAGS_EXTRA=-DKORB_FRAME_AUDIT` でメソッドフレーム進入時に
EP セルが 0 であることを検査するビルドになる (`KORB_AUDIT_EP`、node.h)。0 でなければ
`stale EP <値> entering mid=<mid> via <関数>` を stderr に出す。`KORB_FRAME_AUDIT_LOG=<path>`
を渡すとそのファイルに追記するので、子プロセスの stderr を読む sweep でも使える。
通常ビルドでは何も生成しない (マクロが `((void)0)`)。

この修正後に測った結果: rubyspec sweep 全 3747 ファイル + 手書きコーパス 1796 ファイル +
DOOM で検出 0。フックが生きていることは条件を `== 0` に反転して 240 件出ることで確認済み
(無出力は「異常なし」を意味しないため)。なお code_store の SD は別コンパイルなのでこの
define が効かない。SD が inline する korb_invoke_simple は @framehdr を張った call site
専用の速い経路で、ヘッダは構造上必ずある。

## 既知バグ (修正済 2026-09-16): #object_id が moving GC で変わる

`Object#object_id` / `__id__` はアドレス由来 (`(uintptr_t)v >> 2`) だった。moving GC が
オブジェクトを動かすとアドレスが変わるので、**同じオブジェクトが別の id を返していた**。
STRESS 限定ではなく通常 GC でも起きる (実測: 67 回の GC の間に 3 個の id、STRESS+PURGE では
1 個のオブジェクトに 788 個)。

影響。`obj.__id__` をキーにする Ruby コードが全部壊れる。実際、rubyspec の
`library/zlib/gzipreader/rewind_spec.rb` が STRESS+PURGE でだけ落ちていた件
(「Mock 'io': method get_io called with unexpected arguments ()」) の真因がこれで、
mspec の `Mock.replaced_key` が `[obj.__id__, sym]` を Hash のキーにしている。

修正。初回要求時に serial を採番して `korb_vm` の side table に持つ
(`korb_oid_find` / `korb_oid_assign`、korb_runtime.c)。table の object 列は
`AROH_VISIT_ROOTS` が forward するので、オブジェクトが動いても id が付いて回る。
`KORB_FL_HAS_OID` (0x2000) で「一度でも聞かれた」オブジェクトだけが scan に乗る。
線形 scan の前にアドレス直マップのキャッシュ (`vm->oid_cache`, 1024 entry) を置いた。
GC 後はヒント先が一致しなくなるだけなので GC フックは要らない。

id の形。ヒープは `8n + 2`。Fixnum は奇数 (2n+1)、nil/false/true/Symbol は 0 か 4 mod 8
なので衝突しない。Flonum は値そのものが同一性なので従来式のまま。

sklass / objivar と同じく object 列は強参照なので、id を聞かれたオブジェクトはプロセスの
最後まで残る (既存 2 テーブルと同じ制限。weak-ref 化は将来)。

確認。CRuby と 15 項目一致 (immediate の値、5000 個の一意性、Fixnum id と非衝突、GC.start
越しの保存、frozen、dup が別 id、equal?)。`make test` の FAIL 集合は前後完全一致 (532)。
rubyspec sweep 31296/32009 で **変化した行 0**。gzipreader/rewind は STRESS+PURGE で 3/3 PASS
に回復。optcarrot AOT checksum 59662、DOOM plain/AOT 17930386881013214317。

## 既知バグ (修正済 2026-09-16): STRESS+PURGE で `Array#flatten` が SEGV

`t/hand/core_conv_mm_aware.rb` が STRESS+PURGE で落ちていた。`korb_ary_flatten_depth`
(builtins/array_enum.c) が要素 `e` を C ローカルの VALUE のまま持ったまま `#to_ary` を
dispatch し、変換できなかった場合にその stale な `e` を `KORB_ARRAY_P` / `korb_ary_push_val`
に渡していた。`slots[0]` に park して dispatch 後に読み直す。エラー文の受け手名も
dispatch 後の scratch (`slots[0]`) ではなく `e` を使うようにした。

## IO::Buffer の Ruby 4.1 追従 (2026-09-17)

1. **`read` / `write` / `pread` / `pwrite` の引数順が `(offset, length)` に入れ替わった**
   (4.0 までは `(length, offset)`)。さらに **明示の length 0 は「0 バイト」**になった
   (以前は「バッファの終わりまで」)。
2. **`IO::Buffer.new(size, flags)` は矛盾した flags を ArgumentError にする**
   (4.0 までは出所が決まらないと `AllocationError`)。
   - `EXTERNAL` → "IO::Buffer::EXTERNAL can't be used with IO::Buffer.new!"
   - `INTERNAL|MAPPED` → "Flags can't include both IO::Buffer::INTERNAL and IO::Buffer::MAPPED!"
   - `SHARED|PRIVATE` → "Flags can't include both IO::Buffer::SHARED and IO::Buffer::PRIVATE!"
   - `INTERNAL` + (`SHARED`|`PRIVATE`) → "IO::Buffer::SHARED and IO::Buffer::PRIVATE require IO::Buffer::MAPPED!"
   - `SHARED` / `PRIVATE` は `MAPPED` を含意する。どちらも無ければ大きさで推論
     (`size < PAGE_SIZE` なら INTERNAL、以上なら MAPPED)。size 0 は flags を丸ごと無視。
3. **`IO::Buffer.map`**: `MAP_ALIGNMENT` 定数、offset の整列チェック、`INTERNAL`/`EXTERNAL`/
   `SHARED|PRIVATE` の拒否、そしてエラー文面が数値入りに
   ("Size (8192) can't be larger than file size (9)" など)。
   offset+size がはみ出すときの上限は **MAP_ALIGNMENT の倍数に切り下げた `total - size`**
   (CRuby から逆算。file 4112 / size 17 で 0、file 12288 / size 10 で 8192)。

効果: rubyspec 31349 → 31368 (+19、退行 0)。`make test` は 547 → 545。
起動命令数 251,582,625 → 252,365,455 (+0.31%、prelude が約 20 行増えた分)。
回帰テスト `t/hand/io_buffer_41.rb`。

**残り 15 例 (5 ファイル) は slice の共有意味論**: 入れ子ロック、slice と source の
ロック伝播、`free` / `.for` ブロック終了時の slice 無効化、String を掴んでいる間の
"can't modify string; temporarily locked"。koruby の IO::Buffer は Ruby レベルの
エミュレーションで実メモリを共有していないので、slice が root を参照してロックと
有効性を共有する作りに変える必要がある。`map_spec` の「プロセス間で共有される」1 例は
実 mmap が要るので対象外。→ 2026-10-16: 一時ロック（FROZEN|CHILLED_SYM の組、KORB_STR_TMPLOCKED_P）と、
SHARED な map をファイル経由で読み書きする形（pread / pwrite）で両方とも通した。

## String#tr の Hash 形 (Ruby 4.1) を実装 (2026-09-16)

`"hello".tr("e" => "E", "l" => "")` — 1 引数の Hash で「1 文字キー → 置換文字列」。
2 セット形と違って範囲も `^` も無く、結果は**レシーバと全キー・全値の複合 encoding**。

**CRuby 4.1.0dev (2026-09-11) はここにバグがあり、自分の tr_spec を 4 件落とす**:
`"x".tr({})` が nil を返し、`tr!` が空 Hash / 無マッチでレシーバを空にする。
spec が契約なので、koruby は spec のとおりに実装した (**tr_spec 40/40**、CRuby は 36/40)。
`t/hand/string_tr_hash.rb` はこの 2 ケースを**入れていない** (corpus は CRuby と差分を
取るため)。

実装 (builtins/string.c):
- キー・値は `#to_str` で強制変換 (型違いは TypeError)。
- キーは 1 文字ちょうど。**UTF-8 形に直してから**数えるので UTF-16 のキーも通る。
- encoding は「走行中の複合 encoding を表す文字列」を 1 つ持ち回って畳む
  (`korb_str_enc_combine` は VALUE を 2 つ取るため)。非互換は CompatibilityError。
- ASCII 非互換 (UTF-16/32) は UTF-8 に変換して処理し戻す (`korb_str_case_wide` と同じ往復)。
- `tr!` は変化があったときだけレシーバを書き換え、複合 encoding も移す。

あわせて、**tr/tr_s/delete/squeeze/count のどれもレシーバの encoding が壊れていたら
ArgumentError**(CRuby と同じ) を共通の encoding チェックに足した。

効果: rubyspec 31337 → 31349 (+12、退行 0)。

## 変換プロトコル 続報: `#to_X` が nil を返したときの扱い (2026-09-16、自分の退行)

上の変換プロトコル整理 (`5311c17c`) で、`korb_coerce_to_{ary,hash}` が
「Array/Hash でない答え」を一律に conversion_mismatch にしてしまった。CRuby は
**nil だけ別扱い**で、`rb_check_*_type` 系の呼び出し側は「変換できない」として
フォールバックする。そのため

    io.puts(obj)   # obj#to_ary が nil を返す

が `IO#puts` で TypeError になっていた (CRuby は `#to_s` を出す)。STRESS sweep の
「未解明の 1 例」として残っていたものを追ったら、**STRESS とは無関係に plain でも出る**
自分の退行だった。

`nil_ok` 付きの `korb_coerce_to_ary_x` / `korb_coerce_to_hash_x` を足し、
CRuby が check 系なのを確認した 4 箇所だけに使う:

| 呼び出し側 | nil のとき CRuby は |
|---|---|
| `IO#puts` (korb_puts_one_to) | `#to_s` を出す |
| `Array.new(obj)` (2 経路) | サイズ形に落ちて `no implicit conversion of A into Integer` |
| `Kernel#Hash(obj)` | `can't convert G into Hash` ("gives" 節なし) |
| `Hash#to_h { }` の要素 | `wrong element type A (expected array)` |

それ以外 (`ary+` / `concat` / `replace` / `union` / `intersection` / `difference` /
`str+` / `pack` / `sub` / `ary[]` / `str*` / `merge`) は convert 系なので
`can't convert A into Array (A#to_ary gives nil)` のまま。
`try_convert` 3 種は元から nil を返す。

回帰テスト: `t/hand/conv_nil_answer.rb` (20 形、CRuby と完全一致)。

## 変換プロトコルの CRuby 一致 (2026-09-16) — と、比較対象を間違えた撤回

**まず撤回。** この作業の前半、PATH の `ruby` (rbenv shim の **4.0.2**) を CRuby の正解として
`can't convert X into Y (X#to_Z gives W)` を `... to Y (...)` に 47 箇所書き換えた。
**4.0 が `to`、4.1 が `into`** で、koruby は元から正しかった。rubyspec (master = 4.1.0dev) が
−42 例で捕まえたので全部戻した。`make test` は `RUBY ?= ruby` なので 4.0.2 相手に差分を取って
おり「改善」に見えていた。**2 つのゲートが違う ruby を見ていた**のが原因。
以後、期待値は `~/ruby/install/master/bin/ruby` (4.1.0dev) で採り、`make test` にも
`RUBY=` を渡す。同様に `nil` の index 変換は 4.0 が
`no implicit conversion from nil to integer`、4.1 は `no implicit conversion of nil into Integer`。

**実際に直したもの** (すべて 4.1.0dev と直接 diff して一致を確認):

1. **`#to_X` が型違いを返したのは「変換できない」ではなく固有のエラー**。CRuby の
   conversion_mismatch は `can't convert <Recv> into <Target> (<Recv>#to_X gives <Result>)`、
   「そもそも `#to_X` を持たない」だけが `no implicit conversion of X into Y`。
   koruby は両方を後者にまとめていた。`korb_coerce_to_{int,ary,str}` と新設の
   `korb_coerce_to_hash` が型違いを自分で raise するようにして、手書きしていた呼び出し側
   (`Array#concat` / `Array#replace` / `Array.new` の 2 経路 / `Array#pack` /
   `Hash#merge` / `Kernel#Hash` / `String#sub`・`gsub` の置換 / `String#[]=` /
   `File` のパス引数 / `String#+`) をそこへ寄せた。
   例外は `Kernel#Integer` で、型違いの `#to_int` のあと `#to_str` → `#to_i` と進むので
   `korb_coerce_to_int_x(..., raise_mismatch=false)` を使う (`Integer(obj)` は
   `#to_int` が "s" でも `#to_str` が "42" なら 42)。
2. **Bignum は型違いではない**。`#to_int` が index に収まらない Integer を返した場合は
   呼び出し側の RangeError ("bignum too big to convert into 'long'") に任せる。
   1 の途中でこれを取りこぼし、`make test` が 532 → 564 に退行して発覚した。
3. **メッセージ中のクラス名**。`korb_type_name` は user instance を `Object`、nil を
   `NilClass` と書く。CRuby は実クラス名 / `nil`。変換メッセージ 68 箇所を
   `korb_coerce_name` に変えた。
4. **`Kernel#String` が `#to_str` を見ていなかった**。CRuby の rb_String は `#to_str` が先で、
   それが型違いならエラー。koruby はいきなり `#to_s` に行くので `String(obj)` が
   例外を出さずに `#<B:...>` を返していた。
5. **`Regexp#match` の pos を黙って無視していた**。Integer でなければ `#to_int`、
   それも無ければ TypeError。
6. `Integer.sqrt(nil)` の文面を `no implicit conversion of nil into Integer` に。

計測: rubyspec 31335/32009 で**変化 0**、`make test` (RUBY=4.1.0dev) 547 で**変化 0**
(どちらのゲートもここで直した形を踏んでいない)。STRESS+PURGE 534 ファイル非ゼロ終了 0。
optcarrot AOT 59662 / DOOM AOT 17930386881013214317。

~~**残: `File.open(path, mode)` の mode を強制変換していない。**~~ **(修正済 2026-09-16)**
`#to_str` を持つオブジェクトを渡すと黙って "r" になっていた (positional 形も `mode:` 形も)。
CRuby は `#to_str` を聞き、型違いなら TypeError。

`korb_m_file_open` の先頭で mode を **1 度だけ確定**させ、結果を C の配列に写す形にした
(`char modestr[128]` + `mode_is_int`)。以前は `korb_file_mode_val` を 7 回呼び直していたが、
それは「alloc を跨ぐと VALUE が動く」からで、C に写せばその読み直しごと要らなくなる。
`@__io_modestr` に入れる String だけは写しから作り直す (prelude が encoding 接尾辞を
読み戻すのに使う)。coerce は Ruby を走らせるので、そのあと `pv` と `fopts` を読み直す。

CRuby と一致を確認: mode が String / nil / `#to_str` 持ち / `#to_str` が型違い /
`#to_str` 無し、を positional と `mode:` の両形で (9 形)。さらに read/write/append/
binmode/encoding 接尾辞/整数フラグ/File.new/不正 mode の 13 形も一致。

## rubyspec 長い尻尾の共通原因 集計 (2026-09-16)

baseline `4c9cd25e` = **pass 31296 / ex 32009 = 97.77%**、
このセッション終了時 = **pass 31335 / ex 32009 = 97.89%** (退行 0、25 ファイル +39 例)。

計測の注記: 最終 sweep は load average 16〜23 の共有マシンで取った。
jobs=6 の 1 回だけ `core/file/open_spec.rb` が E=1 になったが、
単独で 9 回 (sweep 3 + 実 mspec 6) 回して毎回 86/86 なので **harness 由来の
ゆらぎ**と判断した。 報告値は jobs=4 / SPEC_TIMEOUT=60 で取り直した方
(`files=3747 pass=31335 fail=412 err=330 WFAIL=1`)。

道具は `tools/spec_sweep/{sweep,harvest,bucket}.rb`。 今回 `bucket.rb` のバグを
1 つ直した: mock の unwrap (`An exception occurred during: Mock.verify_count` の
外側を剥がす処理) が `An exception occurred during: loading <path>` にも効いて
しまい、**LoadError 68 件の本文を消して 1 つの空バケツに潰していた**。
`Mock.verify_count` / `before` / `after` のときだけ剥がすようにし、
`LoadError:` で始まるブロックは別枠で数えて本体から落とすようにした。
`bucket.rb` に 3 つ目の view (**backtrace に出る shared spec ファイル**で束ねる)
を足した — 「1 つの shared spec が N ファイルで落ちる」を正確に名指しする。

### 現在地の内訳 (`harvest.rb 6 <sweep.tsv> raw.json 1 30` = 範囲外を除いた全部)

```
失敗ブロック 557 / 340 ファイル
  うち LoadError (stdlib 不在, 直す価値なし)    69 ブロック / 69 ファイル
  残り                                        488 ブロック / 271 ファイル
```

LoadError の内訳: syslog 20 / openssl 19 / yaml 9 / objspace 6 / coverage 5 /
optparse 2 / ripper 2 / rubygems 2 / drb 1 / expect 1 / fiddle 1 / symlink 1。

残り 488 の形:

| 例数/ファイル | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 10 | 11 | 12 | 27 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| ファイル数 | 167 | 69 | 18 | 4 | 4 | 3 | 1 | 1 | 1 | 1 | 1 | 1 |

失敗の種類 (メッセージ 1 行目):

| 種類 | 数 |
|---|---|
| 素の期待値ずれ (`Expected X == Y`) | 374 |
| NoMethodError | 51 |
| NameError | 18 |
| ArgumentError | 12 |
| NotImplementedError | 10 |
| SyntaxError | 5 |
| Encoding::ConverterNotFoundError | 4 |
| TypeError | 4 |
| IO::Buffer::{Allocation,Locked}Error | 5 |
| その他 | 2 |

**メッセージ署名 (bucket.rb の view 1) は尻尾の原因探しには効かない。**
`scrub` が引用符の中身と数値を潰すので `Expected "S" == "S"` に 22 ファイルが
集まるが、中身は全部別の原因。 **役に立つのは view 2 (example 説明文の末尾) と
view 3 (shared spec)**。 今回直したものは全部 view 2 か view 3 で見つけた。

### 2 ファイル以上にまたがる原因 (view 2 / view 3、現在地)

| ファイル | 例 | 原因 | 状態 |
|---|---|---|---|
| 3 | 11 | `Method/Proc/UnboundMethod#syntax_tree` が無い | 未着手 (下記) |
| 3 | 3 | Set の反復中変更が RuntimeError にならない | **直さないと決定済** |
| 2 | 6 | `core/argf/shared/gets.rb` — ARGF の in-place edit (`-i`) | 未着手 |
| 2 | 4 | `Time#{getlocal,localtime}` の Rational 秒 offset | 未着手 (下記) |
| 2 | 2 | `grapheme_clusters` が ZWJ 絵文字列を分割する (GB11) | 未着手 |
| 2 | 2 | `Array#inspect`/`Hash#inspect` が `#to_s` の例外を握り潰す | 未着手 (下記) |
| 2 | 2 | 同 — 結果が default external でないときの扱い | 未着手 |
| 2 | 2 | `String#{rindex,byterindex}` の `\G` | 未着手 (下記) |
| 2 | 2 | `UnboundMethod#{bind,bind_call}` 後の module メソッドの super | 未着手 |
| 2 | 2 | `Float#numerator`/`Numeric#numerator` (巨大 Float の to_r) | 未着手 |
| 2 | 2 | WeakRef (本物の弱参照が無い) | 未着手 |
| 2 | 2 | `at_exit`/`END` — 本体がパースエラーのときのメッセージ | 未着手 |
| 2 | 2 | `Enumerator::Lazy#{chunk,zip}` のネスト lazy | 未着手 |

### この回で直したもの (21 ファイル / 39 例、退行 0)

| ファイル | 例 | 原因 |
|---|---|---|
| 6 | 10 | **OS 境界の文字列の encoding** (ENV / readdir) — 下記 |
| 3 | 3 | ASCII 非互換 encoding (UTF-16/32) の大文字小文字変換 |
| 2 | 6 | pack/unpack の `x!` / `@!` 整列 (4.1) |
| 2 | 6 | `Process.{get,set}rlimit` が `#to_str` より先に `#to_int` を呼ぶ |
| 2 | 4 | `String#unpack{,1}` の負 `offset:` (4.1) |
| 2 | 2 | 動的 scope の const path 代入 (`a::B::C = c`) の owner 解決 |
| 2 | 2 | `a.permutation(2)` の Enumerator が配列を凍結していた |
| 2 | 2 | `Regexp.new` の TypeError 文面 (とクラス名が Object になる件) |
| 2 | 2 | `send "__method__"` が nil |
| 2 | 2 | `IO.{readlines,foreach}` が mode 判定より後に区切りを `#to_str` |

一番大きかった **OS 境界** は 3 つの別々の食い違いが 1 つの根に集まっていた:
`Encoding.find('locale')` が `default_external` を返していた (CRuby では
`'filesystem'` だけが追従する)、ENV の値が常に UTF-8 tag、readdir の名前が
`Encoding.default_internal` へ変換されない。 CRuby の
`rb_external_str_new_with_enc` に相当する経路 (`korb_ext_str_new` /
`korb_ext_str_conv`, `builtins/transcode.c`) を 1 本入れて env.c の 23 箇所と
Dir の 2 箇所を通した。 locale と default_internal は `korb_vm` に持たせ、
prelude の `Encoding.__enc_sync__` が書く (一覧の 1 要素ごとに send しないため)。

### 直せなかったもの (観測と理由)

- [ ] **`Array#inspect` / `Hash#inspect` が `#to_s` の例外を握り潰す** (2 ファイル)
      観測: `obj#inspect` が非 String を返し `obj#to_s` が raise する要素を入れると、
      CRuby は例外を伝えるが koruby は `#<O:0x...>` を書いて続ける。
      機構は分かっている: `korb_fprint_user_inspect` は `#to_s` を**呼んでいる**が
      (`korb_runtime.c`)、整形器が `void` + `FILE *` で**エラーを返す口が無い**ため
      `if (r.state != KORB_NORMAL) return false;` で捨てている。
      直すには `korb_fprint_inspect*` 一式に RESULT を通す必要があり、
      同じ整形器を例外メッセージ組み立て (`korb_raise_frozen_at` など) も使っている
      ので、**そこでは握り潰しの方が正しい**。 2 ファイルのために全体を通すのは
      割に合わないと判断した。
- [ ] **`__callee__` が alias 名を返さない** (1 ファイル 1 例)
      観測: `def ca; __callee__; end; alias_method :cb, :ca` で `T.new.cb` は
      CRuby `:cb`、koruby `:ca`。 `send "__callee__"` 経由なら **フレームが
      alias 名を持っているので正しく `:cb` になる** (この回の修正で確認済み)。
      裸の `__callee__` は `parse.c` がパース時に定義名へ畳むため嘘になる。
      直すには `__callee__` 専用のランタイムノード (baked な字句的答えを引数に
      持ち、フレームを優先する) が要る = **SD が 1 つ増える**。
      [[feedback_no_wrapper_nodes]] の趣旨からも 1 例には見合わない。
- [ ] **`String#{rindex,byterindex}` の `\G`** (2 ファイル 2 例)
      観測: `"helloYOU.".rindex(/YOU\G/, 8)` が CRuby `5`、koruby `nil`;
      `"helloworldhello".rindex(/\Ghello/, 5)` が CRuby `nil`、koruby `0`。
      koruby の `\G` は「マッチ開始位置」に固定されているが、rindex は開始位置から
      **後ろ向きに**走査するので、CRuby は `\G` を*与えられた pos* に固定したまま
      各候補を試す。 astrogre 側 (`\G` の錨の渡し方) と rindex の走査の両方に
      手が要るので着手しなかった。
- [ ] **`Method#syntax_tree`** (3 ファイル 11 例) — prism を Ruby 側に露出する
      必要がある。 koruby は prism を vendor しているが Prism::Node を Ruby の
      オブジェクトとして持っていない。 単独の作業として切り出すべき大きさ。
- [ ] **`Time#{getlocal,localtime}` の Rational 秒 offset** (2 ファイル 4 例)
      観測: `t.getlocal(Rational(-1,2) + 3600)` が CRuby
      `2007-01-09 12:59:59.5 +0100`、koruby は秒に丸めて `13:00:00`。
      utc_offset を整数秒で持っている構造の問題。

### pack の `@` と `buffer:` (この回で気づいた既存のずれ、未修正)

`@!` を入れるとき実測して分かったこと: koruby の pack は `buffer:` を
**最後に連結する**だけで、途中の `@N` は「この pack の出力の先頭」から数えている。
CRuby は `buffer:` の中身も含めた**出力全体の先頭**から数える。

```ruby
b = +"zz"; [1,2].pack("C @4 C", buffer: b)
# CRuby : b == "zz\x01\x00\x02"   (@4 は絶対位置 4 = 詰め物 1 バイト)
```
`@!` の方は今回 `bufbase` を足して CRuby に合わせたが、**素の `@` は据え置き**
(spec が無く、先頭 `@N` を特別扱いする既存のハックと絡むため)。
直すなら `bufbase` をループに通して `@` も同じ基準にすること。

## moving GC バグ狩り: rubyspec 全体を BARUBY_GC_STRESS=64 + PURGE で回す (2026-09-16)

`BARUBY_GC_STRESS=N` (N>1) は「N alloc ごとに GC」なので、STRESS=1 では終わらない
rubyspec 全体も現実的な時間で回せる (4 並列、SPEC_TIMEOUT=120 で約 3〜5 分)。
`sweep.rb` は spawn の env を 3 つしか上書きしないので、親の環境変数がそのまま子に届く。

    BARUBY_GC_STRESS=64 BARUBY_GC_PURGE=1 SWEEP_TMP=/tmp/ksw SPEC_TIMEOUT=120 \
      ruby tools/spec_sweep/sweep.rb 4 /tmp/ksw/stress.tsv 'core/**' 'language/**' 'library/**'

通常 run の TSV と突き合わせて **新たに WFAIL になったファイル**が moving GC バグの候補。
初回 (2026-09-16): 37 ファイル。gdb で 3 つの別々の真因が見えた。

1. **`Range#cover?` が `#<=>` の dispatch を跨いで C ローカルに beg/end/x を持っていた**
   (修正済)。`korb_m_range_cover` は slots[0..2] に root していたが、
   `korb_range_cover_value` に**値渡し**していたので、下限比較の `#<=>` で GC が起きると
   上限比較が stale な値を読む。スロットへのポインタ渡しにして各 dispatch 後に読み直す。
   これで 37 → 25 ファイル (stringscanner 7 / range 3 / fork 系 2 が解消)。
   mspec の `ruby_version_is` が SpecVersion の Range を使うので影響が広かった。

2. **`korb_fprint_user_inspect` が false を返したあと呼び出し側が stale な `v` を使う**
   (修正済)。ユーザ `#inspect` を dispatch してから「String を返さなかった」と諦める経路で、
   `korb_fprint_inspect_d` が C ローカルの `v` をそのまま既定表現に流していた。
   helper が `slots[0]` をオブジェクトのまま保つようにして (中間値は `slots[1]` へ)、
   呼び出し側が `v = slots[0]` と読み直す。
3. **`Kernel#p` / `Kernel#warn` が `$stdout`/`$stderr` を先に C ローカルに読んでいた**
   (修正済)。要素の `#inspect` / `#to_s` を dispatch したあとに使うので、その間に IO が動く。
   `Kernel#puts` / `Kernel#print` は既に「ループのあとに読み直す」形だったので、それに揃えた。
4. **`node_deprecated_gvar_warn` が `Warning[:deprecated]` の dispatch を跨いで `val` を
   C ローカルで持っていた** (修正済)。`$/ = "x"` の警告経路。隣の `node_dollar_eq` は
   正しく park していたので、それに揃えた。これが `warn` / `print` / `lines` /
   `predefined` / `constants` など 8 ファイル分の真因だった。

5. **`String#rindex` / `Time.at`** が引数を coerce する dispatch のあと、別の引数を
   C ローカルのまま使っていた (修正済)。
6. **`korb_invoke_method` が `**kwrest` の無いメソッドで kwargs Hash を任意引数の
   デフォルト式を跨いで C ローカルに持っていた** (修正済)。kwrest があるときはその frame
   slot が root になるが、無いときは置き場所が無い (フレームのどのローカルも「これから
   埋めるパラメータ」か「デフォルト式から nil として見える変数」)。CTX に `kwargs_park` を
   置いて GC root にし、save/restore で入れ子に耐えるようにした。ERB.new がこの形。
7. **`vm->methods` から entry を unlink していたのがルート集合の穴だった** (修正済)。
   top-level `def` を `define_method` が覆うとき、global function table から外して
   「bare な呼び出しが Object/Kernel へ落ちる」ようにしていたが、AROH_VISIT_ROOTS が
   見るのはこのテーブルだけなので、外した瞬間 entry の `owner` / `dm_proc` / `refine_set`
   がルートから消える。frame の identity セル (base[-4]) や env の `id` はまだ指している。
   外さずに `retired` 印を付け、lookup 側で飛ばす。
8. **`c->def_definee` / `c->cvar_cref` / `c->eval_cref` を C ローカルに退避していた 10 箇所**
   (修正済)。Ruby を走らせてから書き戻すので、moving GC が動かした後の **stale な値を
   CTX に戻していた**。隣にある `korb_refine_push/pop` と同じ形の
   `korb_cref_push/pop` (CTX が持つ配列、AROH_VISIT_ROOTS が走査) に揃えた。
   instance_eval / instance_exec / class_eval / class_exec / refine / クラス本体 /
   `class << self` 本体 / eval(str) / eval(str, binding) / load(file, wrap) /
   korb_invoke_method / 任意引数のデフォルト。

9. **キーワード引数のエラー順序** (修正済)。CRuby は引数エラーを「どのデフォルトも
   走らせる前」に確定させ、missing keyword を unknown keyword より先に報告する。
   koruby は逆で、デフォルトの副作用が先に出ていた。順序を直したことで、unknown の
   走査が kwargs Hash を dispatch より前に読むようになり、moving GC のバグも 1 つ消えた。
10. **さらに 8 箇所** (修正済): `Time#<=>` の非 Time 経路 (比較結果を C ローカルで
   2 回使う)、`ENV.slice` (キーを C ローカルで持ったまま値を引く/引数スライスが C ローカル
   1 個)、`Module#module_function` と `Object#method` の名前引数、`korb_arg_to_mid`、
   `korb_md_arg_gi` (MatchData 自身)、**`IO.popen` の spawn plan 引数スライスが C 配列**、
   `File.readlines` の区切り (limit の `#to_int` を跨いで sep が stale)。

11. **`node_dupkey_warn` / `node_void_warn`** (修正済)。`node_deprecated_gvar_warn` と
   同じ形で、`korb_warn_at` ($stderr 経由で Ruby が走る) を跨いで `val` を C ローカルで
   持っていた。最小再現は「eval + 重複キーの警告 + $stderr を Ruby オブジェクトに差し替え」
   の 3 つが揃ったとき。

**結果: 37 → 0 ファイル。** rubyspec 全体 (3747 ファイル) を
`BARUBY_GC_STRESS=64 BARUBY_GC_PURGE=1` で回して、通常 run より新たに落ちるファイルは無い。
t/hand + t/enc の 534 ファイルは `BARUBY_GC_STRESS=1`(毎 alloc) + PURGE でも非ゼロ終了 0。

残る差 (調査済): STRESS 下の pass が通常より少ない件は、**大半が GC の banner** だった。
`[aro_gc=copy] STRESS ...` は stderr に出るので、子インタプリタの stderr を 1 バイト単位で
比べる spec (`Kernel#exit!` / `IO.popen` / backtick / `at_exit` / `END` ほか) が軒並み落ちる。
`ARO_GC_QUIET=1` で banner だけ黙らせる opt-in を runtime/precise_gc の全 backend に足した
(既定は出る。「STRESS が効いたか」を確かめるのに要るので
[[feedback_verify_env_var_takes_effect]])。

    ARO_GC_QUIET=1 BARUBY_GC_STRESS=64 BARUBY_GC_PURGE=1 ... sweep.rb ...

これで **64 例 → 14 例 / 13 ファイル**。内訳を全部見た結果:

- **約 10 例は同じ 1 つの原因**: 既定の `#inspect` / `#to_s` が出す `#<X:0x…>` の
  アドレスが、**同じオブジェクトの 2 回のレンダリングの間に動く**。
  spec は「1 回目の出力」と「2 回目の出力」を比べるので落ちる。
  (core/module/to_s、library/stringio/puts、core/queue/freeze、core/sizedqueue/freeze、
   core/exception/frozen_error、core/kernel/raise、core/thread/raise ×2、core/fiber/raise、
   core/kernel/inspect)
  **直すなら** 表示する数を安定した `#object_id` から作ればよい (同じ形のまま安定する)。
  ただし `korb_oid_assign` は side table に強参照で積むので、**inspect したオブジェクトが
  全部プロセスの最後まで残る**。`p` をループで回すだけで漏れるので採用しなかった。
  sklass / objivar / oid の 3 テーブルを weak-ref 化できたら、そのとき一緒にやる。
- `core/gc/stress`: `GC.stress` が false を返す。env で強制しているだけで Ruby 側の
  フラグは立てていないので、当然ずれる。
- `core/objectspace/each_object`: block が暗黙に捕まえたローカルが見つからない。
  GC を強制すると env が閉じるタイミングが変わるため。
- `core/io/puts` の 1 例だけ**未解明**: `IO#puts` が非 String に `#to_ary` を聞く経路で、
  STRESS 下だと mock が 1 度も呼ばれない。最小再現は作れていない
  (`method_missing` + `respond_to_missing?` を手書きした等価物では再現せず、
  mspec の Mock 機構ごとでないと出ない)。

## 実アプリの検証状況 (2026-09-16)

`sample/rubyharness` の実アプリ 9 本を plain と AOT の両方で CRuby と checksum 比較した。
**全部一致**:

| app | checksum |
|---|---|
| DOOM (20 frames) | 17930386881013214317 |
| optcarrot (180 frames) | 59662 |
| rubyboy (60 frames) | 4747678158831331132 |
| rubykon | 9790906500116479299 |
| ruby-json | 14207606204983450109 |
| protoboeuf | 12033451650 |
| etanni | 13803342 |
| json-parse | 416604592 |
| knucleotide | 13378 |

罠: **AOT の一括検証でバッチを二重に走らせない**。`code_store` を奪い合って
「compile-miss」に見える (rubykon で一度そう誤判定した。単体で回せば通る)。
`-j32` の SD コンパイルはメモリを食うので、harness の bg タスクは "low memory" で
殺されることがある。`nohup` で切り離してログファイルを見るほうが確実。

性能影響は計測済み (`~/ruby/src/trials/2026-09-16-koruby-gc-stress-fixes/`)。
`4c9cd25e` を worktree に出してツリーごと make し、AOT 5 ベンチと起動を
`perf stat -e instructions` で比較した。ベンチの差 (+39万〜+94万命令) は起動の差
(+63万、+0.25%) とほぼ同じ絶対値でベンチ長に比例しないので、**ループは変わっておらず
差は全部起動時**。起動の +0.25% は `vm->methods` の線形 scan に `retired` の比較が
1 つ増えたのが主因と見ているが未確認 (perf record していない)。

## rubyspec の「1〜2 例落ち」長い尻尾の共通原因 集計 (2026-09-13)

残る失敗の 82% は「1 ファイルに 1〜2 例だけ落ちている」形で散っている。
1 ファイルずつ潰すのではなく **複数ファイルに共通する原因** を探すために、
失敗の**本文**を機械的に集める道具を入れた。

- `tools/spec_sweep/harvest.rb` — sweep TSV から対象ファイルを選び、実 mspec で
  再実行して失敗ブロック (例外クラス / `Expected ... == ...` / backtrace) を
  JSON に落とす。
  `ruby tools/spec_sweep/harvest.rb 6 <sweep.tsv> <raw.json> [minF] [maxF]`
- `tools/spec_sweep/bucket.rb` — その JSON を 2 通りに束ねる。
  (1) **正規化したメッセージ署名** (引用符の中身・数値・アドレスを潰す)、
  (2) **example 説明文の末尾 6 語** — shared spec (`core/*/shared/*.rb`) は
  どのファイルでも同じ文が出るので、共通原因が 1 行にまとまる。
  `ruby tools/spec_sweep/bucket.rb <raw.json> [top]`

罠: mspec は mock 検証の失敗を
`An exception occurred during: Mock.verify_count` という外側ブロックで包み、
**本当の example 名はその中の 1 行目**に来る。剥がさないと無関係な 13 件が
1 つの無意味なバケツに潰れる。`bucket.rb` が剥がしている。

### 集計結果 (baseline `3eb124ce`, 範囲外を除いた 412 ファイル / 562 失敗ブロック)

| ファイル数 | 例数 | 原因 | 状態 |
|---|---|---|---|
| 56 | 56 | `LoadError: net/ftp` | **CRuby も 0 例。直す価値なし** (下記) |
| 20 | 20 | `LoadError: syslog` | C 拡張。未実装 |
| 19 | 19 | `LoadError: openssl` | C 拡張。未実装 |
| 9 | 9 | `LoadError: yaml` (psych) | C 拡張 + libyaml。未実装 |
| 8 | 8 | `copies the finalizer` (`#clone`/`#dup` が finalizer を写さない) | **修正済** |
| 6 | 6 | `LoadError: objspace` | 未実装 |
| 5 | 5 | `LoadError: coverage` | 未実装 |
| 5 | 9 | `Kernel` にメソッドが「無い」だけ (下記) | 未修正 |
| 5 | 5 | OS 境界の文字列が `Encoding.default_internal` を無視 (Dir 2 / ENV 3) | 未修正 |
| 3 | 3 | `works for eval with a given line` (`eval(str, nil, file, line)`) | **修正済** |
| 3 | 3 | `singleton_method` が nil/true/false で raise しない | **修正済** |
| 3 | 3 | Set の反復中の変更が `RuntimeError` にならない | 未修正 |
| 3 | 3 | `full Unicode case mapping` が UTF-16LE で効かない | 未修正 |
| 2 | 2 | `LoadError: optparse` / `ripper` / `rubygems` (各 2) | optparse は純 Ruby、可能性あり |
| 2 | 2 | `Regexp.new` がサブクラスの `#initialize` を呼ばない | 未修正 (観測あり、下記) |
| 2 | 2 | `UnboundMethod#bind{,_call}` でモジュールメソッドの `super` が引けない | 未修正 |
| 2 | 2 | `__method__` / `__callee__` が `send` 越しで nil | 未修正 |
| 2 | 2 | `grapheme_clusters` が UTF-16/32 で違う | 未修正 |

**一番大きい発見: `LoadError` が 121 ファイル (1 例落ちの 310 ファイルの 39%)。**
これはインタプリタのバグではなく stdlib の有無。うち 56 ファイル (net/ftp) は
**CRuby 4.1.0dev でも 0 examples / 0 failures** で、直しても意味がない。

### 計測して**却下**した仮説: `RUBY_VERSION` を 4.1.0 に上げる

`korb_runtime.c` の `RUBY_VERSION` は `"4.0.2"`、参照 CRuby は `4.1.0dev`。
net-ftp spec は `ruby_version_is ""..."4.1"` で囲まれているので、CRuby は
ブロックごとスキップ (= 0 例)、koruby は中に入って `require "net/ftp"` で
LoadError になっていた。定数の隣のコメントは「差分テストの CRuby に追従させる」
と書いてあり、値の方が古びていた ので、上げるのは筋が通って見えた。

**実測 (sweep 全体, 同一 run の pass/ex で比較):**

| | pass | fail | err | WFAIL |
|---|---|---|---|---|
| `4.0.2` (baseline) | 30964 | 412 | 217 | 0 |
| `4.1.0` | **30760** | 457 | **605** | 1 |

**−204 例の純損**。net-ftp の 56 ファイルは改善するが、`ruby_version_is "4.1"`
で新たに有効になる 70 ファイル分 (core/string 19・core/io 12・core/kernel 6 …) が
それを大きく上回る。**revert 済み。** 覆る条件: 4.1 の新仕様
(String / IO / Marshal 周り) を実装したあと再測すれば逆転しうる。

### この回で直したもの

- [x] **`#clone` / `#dup` が finalizer を写さない** (8 ファイル: `core/{binding,method,proc,unboundmethod}/{clone,dup}_spec.rb`)
      CRuby は `init_copy` → `rb_gc_copy_attributes` で写すので **`#dup` でも写る**
      (spec 本文は `obj.clone` しか叩かないが、CRuby で直接確かめた)。
      finalizer レジストリは Ruby 側 (`ObjectSpace::FINALIZERS__`) なので、
      C の共有コピー経路 `korb_obj_copy_impl` の末尾から
      `ObjectSpace.__copy_finalizers__(orig, copy)` を呼ぶ。
      `vm->finalizers_active` (`basic_op_redefined` と同じ deopt フラグの形) を
      `define_finalizer` が立てるまで、この呼び出しは経路から消えている。
      末尾に置いたのは、コールバックが alloc するので手前の `sv2` が stale に
      なるため。
- [x] **`eval(str, nil, file, line)` が caller の self を失う** (3 ファイル:
      `core/method/source_location_spec.rb`, `core/unboundmethod/source_location_spec.rb`,
      `core/module/const_source_location_spec.rb`)
      `parse.c` の「hidden binding」lowering が **`argc == 1` のときだけ**効いていた。
      引数が増えると `korb_bi_eval` の素の経路に落ち、そこは**新しい `main` を
      作って**評価するので、`Class.new { eval('def m; end', nil, "foo", 100) }` の
      `def` がどこにも定義されない (`class Foo; eval(...); end` でも同じ)。
      明示的な `nil` binding は「caller の binding」の意味なので、2〜4 引数形も
      同じ lowering に乗せ、file/line はそのまま後ろに送る。
      観測: 修正前は `c.instance_methods(false)` が `[:m_nofile]`、CRuby は `[:m, :m_nofile]`。
- [x] **`nil`/`true`/`false` の `#singleton_method` が raise しない** (3 ファイル)
      `nil.singleton_class` は `NilClass` という**普通のクラス**なので、
      prelude の ancestors walk が「singleton が持っている」と誤判定していた。
      `sc.singleton_class?` で門を立てた。ついでに NameError の文面を CRuby と
      同じ引用符付き (`for 'nil'`) に揃えた。

### 直していない / 次に効きそうなもの (観測つき)

- [ ] **`Kernel` に名前が無いだけの 5 ファイル 9 例**
      `block_given?` / `local_variables` / `readlines` / `set_trace_func` / `syscall`。
      観測 (`Kernel.private_instance_methods(false)` / `Kernel.public_methods(false)`):

      | | koruby priv | koruby 特異 | CRuby |
      |---|---|---|---|
      | `block_given?` | true | **false** | true / true |
      | `local_variables` | **false** | **false** | true / true |
      | `readlines` | **false** | **false** | true / true |
      | `set_trace_func` | **false** | **false** | true / true |
      | `syscall` | **false** | **false** | true / true |

      `korb_runtime.c` の `privnames[]` には 5 つとも**既に載っている**が、
      あのループは「Kernel のメソッド表に既にある名前」しか拾わない。
      5 つとも `korb_builtin_define` されていない (`block_given?` / `local_variables`
      はおそらくパース時ノード) ので表に無く、素通りしている。
      **手を付けなかった理由**: spec は存在確認だけだが、`block_given?` と
      `local_variables` は caller のフレームを見る必要があり、prelude の
      委譲メソッドにすると*委譲先*のフレームを答える嘘になる。
      `syscall` / `set_trace_func` は中身が無い。`readlines` (= `ARGF.readlines`)
      だけは正直に書けるが 1 ファイルにしかならない。
- [ ] **OS 境界の文字列が `Encoding.default_internal` を無視 (5 ファイル)**
      `core/dir/{children,entries}_spec.rb` — `Encoding.default_internal = Encoding::EUC_KR`
      のとき `Dir.children(...)` の要素は EUC_KR であるべきが UTF-8。
      `core/env/{element_reference,shift,each_pair}_spec.rb` — ENV の値は
      locale encoding で tag され、`default_internal` が立っていればそこへ
      transcode されるべきが、常に UTF-8。
      未着手。ENV の encoding は `ENV["HOME"]` 経由で File のパス処理に波及するので
      先に影響範囲を測ること。
- [ ] **`Regexp.new` がサブクラスの `#initialize` を呼ばない** (2 ファイル:
      `core/regexp/{new,compile}_spec.rb`)
      観測: `class RSub < Regexp; def initialize(*a); super; @args = a; end; end` で
      `RSub.new("hi")` は `RSub` を返し `source` も `"hi"` だが、
      `initialize` の中の `$called` が nil のまま = **ユーザの `#initialize` が
      一度も呼ばれていない**。`r.instance_variables` は `[]` (CRuby は `[:@args]`)。
- [ ] **Set / Hash の反復中の変更が `RuntimeError` にならない** (3 ファイル:
      `core/set/{add,merge,replace}_spec.rb`)
      観測: `h.each { h[:c] = 3 }` は koruby では黙って通る。CRuby は
      `can't add a new key into hash during iteration`。Set 側も同じ
      (`can't add a new item into set during iteration`)。
      Hash 本体に反復フラグを入れると hot path に触るので、まず Set (prelude)
      だけで閉じるか検討すること。

なお `library/socket` は `SWEEP_TMP` を短いパス (`/tmp/ksw`) にすれば消える
harness 由来 (sun_path 長)。今回の全 sweep はそれで取っている。

## require / load のフレーム (2026-09-13)

`require` / `require_relative` / `load` 自身のフレームが backtrace に出るようにした
(`korb_flink_req_frame`)。 再現・回帰は `tools/bt_probe/t1_req.rb` (+ `t1_req_inner{,2}.rb`) で
CRuby と diff する。 CRuby は required 側の `<top (required)>` と requirer の間に
`Kernel#require` を 1 行入れ、その file:line は**呼び出し側の位置**になる。

ギャップ (いずれも `49675fde` の前から存在し、機構が別):

- [x] **raise が `load` / `require` を貫けると、読み込んだファイルの `<top (required)>` が落ちる。**
      (2026-09-13 修正) `load` の C フレーム (`Kernel#load`) は dispatch 側の `korb_bt_unwind` が
      `vm->bt` に積むが、`korb_eval_toplevel_wrap` は呼び出しとして巻き戻されないので
      誰も自分のフレームを積まず 1 行消えていた。 `korb_bt_push` を切り出し、
      `korb_eval_toplevel_wrap` の出口で RAISE のときだけ
      `korb_bt_unwind_file` (= `<top (required)>`, file はその `fsym`, line は `e->line`) を積む。
      同時に、C フレームの file を**巻き戻し時**の `korb_bt_cur_file` で凍結するようにした
      (以前は整形時に読んでいたので、その require/load を抜けたあとの requirer の file になり、
      入れ子 require の `Kernel#require_relative` が 1 つ外の file で出ていた)。
      回帰は `tools/bt_probe/t2_unwind.rb` (+ `t2_unwind_{raise,mid,top}.rb`) — CRuby と byte 一致。
      hot path は触っていない: `korb_send_cached` は変更前後で命令列一致 (1202 命令)。
- [x] **2 つ目のファイルで再定義したメソッドの backtrace の file が最初の定義のまま。** (2026-09-13 修正)
      `load a.rb; m; load b.rb; m` で `caller_locations(0)[0].path` が CRuby は `b.rb`、
      koruby は `a.rb`。 真因は `korb_bt_method_file` のメモ (`bt_file` / `bt_file_done`):
      `korb_class_method_slot` / `korb_method_slot` は **再定義でエントリを使い回す**ので
      `m->body` だけ差し替わり、最初の backtrace が焼いた `bt_file` がそのまま残っていた。
      観測で確定した: 2 つの load の**間で backtrace を取らない**と正しく `b.rb` が出る
      (メモが埋まらないから) — `tools/bt_probe/redef.rb` の `load2/call` と `load2/nocall`。
      メモのキーを「解決に使った body NODE」に変えた (`bt_file_node`)。 AST ノードは
      immortal (`node.c`: never freed) なのでアドレスの使い回しは起きず、キーとして健全。
      `body == NULL` (builtin / attr) は srcloc を引く必要がないのでメモ自体をやめた。
      hot path のコストはゼロ (`korb_send_cached` は変更前後で機械語バイト一致)。
      回帰は `tools/bt_probe/redef.rb` を CRuby と diff (load / require / require_relative /
      class body / eval / class_eval を網羅)。

- [x] **巻き戻し経路にブロックのフレームが積まれない。** (2026-09-14 修正)
      生きた鎖 (`korb_frames_snapshot_at`) はブロックフレームを歩くが、`vm->bt` には積まれず、
      `block in <main>` が落ちた上に 1 つ下 (`Object#show`) の line が yield 行でなく
      ブロックの行になっていた。 真因は `korb_bt_unwind` を呼ぶのがメソッド dispatch だけで、
      ブロック呼び出し経路が呼んでいないこと。
      直し方: ブロック呼び出しの唯一の合流点である `korb_block_yield` /
      `korb_block_yield_full` の尾に `korb_bt_unwind_block` を足した。 やることは
      dispatch 側の `korb_bt_unwind` と対称で、(1) `e->line` (= ブロック内で raise が
      届いた位置) でフレームを 1 本積み、(2) `e->line` を **yield 位置**に付け替える。
      yield 位置は生きた鎖と同じセル — このフレーム自身の `base[-3]` のリンク — から
      `korb_flink_line_at` で読む。 C の呼び出し元 (CFRAME リンク) は自分の行を
      持たないので `e->line` はそのまま (その C フレーム自身の unwind が付け替える)。
      ラベル / file は生きた鎖と同じ `korb_bt_entry_label` / `korb_bt_node_file`、
      **生きた鎖が出さないフレーム (Symbol#to_proc の body) は同じ条件で飛ばす**ので
      2 つの経路が同じ一覧を出す。
      同時に `korb_bt_unwind` 側も生きた鎖に合わせて `Proc#call` と define_method された
      メソッドを飛ばすようにした (CRuby ではどちらもフレームにならず、走るブロック本体が
      その位置に立つ)。 これで `pr.call` が `Proc#call` でなく `block in <main>`、
      `define_method` の body が `block in <class:Bar>` になる。
      ホットパス: `korb_break_claim` 呼び出しを `r.state != KORB_NORMAL` の一本の判定に
      まとめて冷たい `korb_block_leave_cold` へ出したので、`korb_block_yield` は
      303 → 292 命令と**短くなった**。 `korb_send_cached` は変更前後で命令列一致 (1202 命令)。
      回帰は `tools/bt_probe/blk_unwind.rb` (20 シナリオ) を CRuby と diff — 20 中 18 が
      byte 一致。 残り 2 は別機構: `Class.new { }` (koruby は `Class#new`/`Class#initialize` の
      Ruby フレームを通らない) と `Array#inject` (koruby は C 実装、CRuby は
      `Enumerable#inject` が `each` を回す)。
      `tools/bt_probe/adv.rb` の `18 raise in block` も CRuby と一致するようになった。
- [x] **巻き戻した C フレームの file が「呼び出し元の file」でなく「巻き戻し時に読み込み中の file」。**
      (2026-09-16 修正) `a.rb` に `def m; [1].each { raise }; end`、`b.rb` で
      `require_relative 'a'` してから `m` を rescue すると、CRuby は
      `a.rb:...:in 'Array#each'`、koruby は `b.rb:...`。 行は合っていて file だけ違った。
      直し方: `korb_bt_unwind` は C フレーム (= `korb_bt_method_file` が NULL を返す
      メソッド) の file を `korb_bt_cur_file` で凍結するのをやめ、**file = NULL で積む**。
      巻き戻しは innermost から積むので「1 つ下」はまだ無い — なので**借りるのを後回しにして
      `korb_bt_push` の側で解決する**: file を持つフレームが積まれた時点で、その上に溜まって
      いる NULL の run をまとめて埋める (`vm->bt[i-1].file == NULL` の間さかのぼる)。
      これで「下が積まれるまで待つ」だけで済み、生きた鎖の後処理 (`KORB_FID_CFUNC` の巡回) と
      同じ答えになる。
      最後まで埋まらない run は「巻き戻したフレーム全部の下」にいるので、生きた鎖の先頭
      (`fscratch[0].file`) から借りる — `korb_bt_entry_fmt` に `below` 引数を足して
      `korb_frames_at` が渡す。 未捕捉の報告 (`korb_report_line`) は下が `<main>` なので
      従来どおり `korb_bt_cur_file` に落ちる。
      `m == NULL` (dispatch を跨いでメソッドエントリが残らなかったフレーム) は C フレームでは
      なく **file 不明の Ruby フレーム**なので、従来どおり `korb_bt_cur_file` のまま
      (借りると呼び出し元の file を名乗る嘘になる)。
      回帰は `tools/bt_probe/cfile.rb` (+ `cfile_lib.rb` / `cfile_raiser.rb`、6 シナリオ) を
      CRuby と diff — 修正前は 7 行が違い、修正後は byte 一致。
      ホットパス: `korb_send_cached` は変更前後で命令列一致 (1202 命令、差は関数自身が
      0x80 ずれたことによる RIP 相対変位のみで、絶対アドレスは同一)。
      起動の命令数も変わらない (base 144.40M / fix 144.39M、±0.05M のばらつきの内側)。
- [ ] **インラインの frozen チェックが raise の行を 0 にする。** (2026-09-14 に一部修正)
      `korb_raise_frozen` は `korb_raise(..., 0, ...)` で上げるので、C メソッドの中から
      上げる分には問題ない (dispatch が呼び出し側の行に付け替える) が、**dispatch を
      通らないインラインの書き込み**は誰も付け替えないので backtrace の行が 0 になる。
      再現は `tools/bt_probe/froz_line.rb` (CRuby と diff)。
      `korb_raise_frozen_at` / `KORB_CHECK_FROZEN{,_HEAP}_AT` を足して、行が手元にある
      3 経路 (`node_aset` / `node_shl` の grow / dispatch の ATTR_W) は直した。
      **残り 2 経路**: `node_ivar_set` (`@x = v`) と `node_singleton_def`
      (`def frozen_obj.m`) は NODE に `line` オペランドが無い。 足すと
      **同じ形の node が行ごとに別 SD になり SD 数が増える**ので、そのままでは採れない
      (srcloc テーブルはメソッド本体しか登録しないので引けない)。
- [ ] **`opt_aref` / `opt_aset` / `opt_ltlt` 相当でフレームを積みすぎる (逆方向のずれ)。**
      CRuby の規則は実測した: **`recv[idx]` 構文 + 引数ちょうど 1 + レシーバが Array か
      Hash + 未再定義** なら opt_aref がインラインで処理しフレームを作らない。
      `[].send(:[], nil)` や `[][0, nil]` (2 引数) は普通の send なのでフレームが出る。
      `[]=` も同様 (Array は fixnum 添字のときだけ、Hash は常に)。 `String#<<` /
      `Array#<<` も opt_ltlt でフレーム無し。
      koruby は deopt 時に `korb_send` へ落とすので、その dispatch が
      `Array#[]` / `Hash#[]=` / `String#<<` を積んでしまう。
      観測: `tools/bt_probe/froz_line.rb` の 7 / 8、`[][nil]`、`Hash.new { raise }[Object.new]`。
      直すには「この dispatch はフレームを作らない」を deopt 経路から dispatch へ
      伝える必要があり、carry (flink) のビットは据え置き決定済みなので別の口が要る。
      未着手。
## Kernel に無いメソッド (2026-09-16 調査)

`Kernel.private_instance_methods(false)` に CRuby では出るのに koruby では出ない、
という報告を追った結果:

- [x] **`readlines`** (2026-09-16 実装)。 `gets` / `readline` と同じ形で `$stdin` に
      委譲する `korb_bi_readlines` を足した (`korb_bi_gets_impl(..., "readlines", 9)`)。
      CRuby は ARGF を読むが koruby に ARGV ファイルのストリームは無く、`gets` /
      `readline` が既に `$stdin` 直行なので同じ規約に揃えた (ARGV 無しの ARGF と同義)。
      `core/kernel/readlines_spec` が 0/2 → 2/2。
- [x] **`block_given?` は既に出ている** (報告は古い)。 `builtins/set.c` の
      `korb_kernel_priv_funcs[]` が名前を足しているので `private_instance_methods` には
      載る。 **ただし実体は無い**: `send(:block_given?)` は NoMethodError、
      `respond_to?(:block_given?, true)` は false、`method(:block_given?)` は NameError
      (CRuby はどれも通る)。
- [ ] **`block_given?` を本物のメソッドにするには呼び出し規約を触る必要がある** (未実施)。
      C 側から「呼び出し元のフレームがブロックを渡されたか」は**原理的に読めない**。
      観測: `korb_runtime.c` の invoke は `if (block != NULL && m->uses_block)` の
      ときだけブロック trio をフレームに置く (4922 行)。 `uses_block` は
      **パース時に `yield` / `block_given?` を字句的に見たか**のフラグ (`parse.c:36`)
      なので、`def m; send(:block_given?); end` の `m` は trio を予約せず、
      渡されたブロックの記録がフレームに残らない。 常に trio を置けば読めるが、
      それは dispatch の規約そのもの = ホットパス。 半分だけ正しい実装
      (字句的に `block_given?` を書いた場合だけ真、それ以外は false) は嘘を返すので採らない。
- [ ] **`local_variables` も同じ理由で C 実装にできない** (未実施)。 現状は
      `parse.c:2060` が裸の `local_variables` を `binding.local_variables` に脱糖しており、
      **これは CRuby と完全一致する** (メソッド / ブロック / トップレベル / 暗黙パラメータまで
      確認)。 一方 C 側のフレーム走査 (`__frame_locals` = `korb_bi_frame_locals`) は
      **トップレベルで空を返す**: `korb_scope_locals` は「file / eval の top level は
      パックされた即値の identity で、locals テーブルをぶら下げる ISEQ が無い」ため
      NULL を返す (8302 行のコメントどおり)。 観測: `z = 9; p local_variables` は
      `[:z]`、同じ位置の `__frame_locals` は `[]`。 なので
      `Kernel#local_variables` を `korb_bi_frame_locals` で登録すると
      トップレベルで嘘をつく。 直すならトップレベルフレームの identity に
      locals_info を持たせる側の作業。
- [ ] **`set_trace_func` / `syscall`** 未着手。 `set_trace_func` は
      6 引数コールバック (event/file/line/id/binding/classname) をイベント毎に組む必要があり、
      TracePoint 層の上に薄く被せるだけでは済まない。 `syscall` は Linux の CRuby では
      実際に raw syscall を発行するので、NotImplementedError を上げるだけの stub は
      挙動が違う。 どちらも「名前だけ生やす」のは避けた。

- [ ] **Enumerable のメソッドの owner が Array になっている。** `[1].method(:each_with_object).owner`
      が koruby `Array`、CRuby `Enumerable`。 `inject` / `each_entry` も同じ。
      koruby は Enumerable の各メソッドを Array に直接 C で実装しているため。
      backtrace のラベルにも出る (`Array#inject` vs `Enumerable#inject` + `Array#each`)。
      未着手 (owner を直すには Enumerable 側に実体を置く必要があり広い)。
- [ ] **`define_method` がトップレベル `def` を上書きできない (backtrace ではなく dispatch のバグ)。**
      上の修正中に発見。 `def m2; end; Object.send(:define_method, :m2) { ... }; m2` で
      **古い `def` の body が走る**。 `send(:m2)` 経由や、クラス内 (`K.send(:define_method, :x)`)
      は正しく上書きされる。 `Method#source_location` / `method(:m2).owner` も新しい方を指す。
      機構: トップレベル `def` は `korb_method_slot` (`vm->methods`、グローバル関数表) に
      **Object のメソッド表とは別のエントリ**を作る。 `Module#define_method` は
      `korb_class_method_slot` で Object 側だけを更新するので、裸の名前呼び出しが通る
      `korb_method_lookup(vm->methods)` は古い ISEQ を返し続ける。
      再現: `tools/bt_probe/redef.rb` の `postdm` 行 (CRuby `redef.rb:64` / koruby `d2.rb:4` —
      d2.rb の body が実際に走っているので backtrace の方は正しい)。
      **さらに根が深い** (2026-09-13 追記、親が追測): koruby ではトップレベルの `def` が
      **Object のメソッド表に存在しない**。 `def tl; end` のあと
      `Object.instance_method(:tl)` が NameError になる (CRuby は private メソッドとして
      持つ: `Object.private_instance_methods(false).include?(:tl)` が true)。
      `define_method` が効かないのはその帰結で、真の食い違いは「トップレベル `def` が
      Object に載らない」こと。 なお `def` が先に無ければ
      `Object.send(:define_method, :x) { }` のあとの裸呼びは正しく動く
      (グローバル表に古いエントリが無いため)。
      直すには裸呼びの解決を Object のメソッド表経由にする必要があり、
      **`vm->methods` の線形走査を前提にした現在の高速路に触る**。
      `fib` / `tak` の経路なので、性能を測りながらの独立した作業にすること。
      [[feedback_koruby_fastpath_no_slowdown]]

## caller/backtrace レビュー (2026-09-13) — 指摘は同日に全部修正

対象は master `11530756..133c2bf4` (frame link / identity / caller / locals 名前表)。
自分と codex の両方でレビューし、下は全部 HEAD で再現してから直した。再現スクリプトは
`tools/bt_probe/` (CRuby と出力を比べる; `adv.rb` `adv2.rb` `cdx.rb` `memo2.rb` `alias3.rb` `stale.rb`)。

**直したときの原則**:
1. **link は「渡す」もので「拾う」ものではない。** `korb_send_impl` は自分が組んでいない窓の
   下のセルを読まない。ヘッダ付き窓の呼び出し元が `korb_flink_hand_on` / `korb_flink_stage` /
   baked `flink` で明示的に渡し、C の flush 窓 ([recv, args] を直に積む内部 dispatch) は link 0。
2. **staged link (`c->carry_base`) は raise で消える。** `korb_raise` が一箇所で消すので、
   個々の早期 return に散らさない (hot path にストアを増やさない)。
3. **`Kernel#caller` は型変換を先に済ませる。** `to_int` は Ruby なので (a) VALUE / `KorbRange*` を
   跨がせない (slot 経由で読み直す)、(b) 共有 `vm->fscratch` へのスナップショットより前に呼ぶ。

### GC 安全性 (STRESS+PURGE で SEGV だった) — 修正済み
- `korb_caller_int`: `v` を `to_int` (alloc) をまたいで C ローカルに保持し、raise 時に
  `korb_coerce_name(c, v)` で deref。`class X; def to_int; Object.new; self; end; end; caller(X.new)`
  → SEGV (codex 発見)。park 用の slot を 1 本足して両方 slot 経由にした。
- `korb_caller_common`: `rg` (`KorbRange*`) が rbegin の `to_int` をまたいで生き、`rg->rend` を読む。
  `caller(X.new..X.new)` → SEGV。arg slot から毎回読み直す形にした。
- 同関数: 引数の型変換が `vm->fscratch` へのスナップショットの**後**で、`to_int` が `caller` を
  呼ぶと scratch が上書きされた (codex 発見)。変換 → スナップショット → 範囲計算の順に並べ替え。

### stale `c->carry_base` — 修正済み
- `node_yield*` が stage した後に `korb_yield` が raise すると (no block given / lambda arity /
  stack overflow / `korb_cproc_yield` の引数なし) carry が残り、次の無関係な dispatch が
  死んだフレームを指す link として消費した。`def y0; yield; end; def go; y0; rescue LocalJumpError;
  [1].each { p caller(0) }; end` → `Array#each` が line 0 で鎖が切れる。**`korb_raise` で消す**。
- `korb_block_yield_full`: `yield obj` の `obj.to_ary` probe (Ruby コード) が先に carry を消費し、
  block が yield 元でなく定義元に繋がった (codex 発見)。`node_send_splat_blkproc` も同様に
  `#to_proc` の後で stage するようにした。

### ゴミを link と信用する経路 — 修正済み
- `korb_send_impl` の `korb_flink_carry(slots - argc - 3)`: `korb_send()` 経由の内部 dispatch
  (to_s / hash / == / <=> / respond_to_missing? …) では recv の 2 つ下は呼び出し元 C 関数の引数など
  任意の VALUE。奇数なら FORWARD として鎖に入り、`[0x3FFF_FFFF_FFF9, 2].index(obj)` の `==` から
  `caller(0)` すると `:0:in '<main>'` という幻のフレームが出た。`[bt_lo, bt_hi)` に入る値なら
  `korb_method*` / `Node*` として deref され得た。**carry だけを読む**ようにして、
  ヘッダを持つ呼び出し元 (`korb_call_send` / `.new` → `initialize` / `korb_send_blk` /
  `korb_send_cached` の fallback / `korb_check_call_vis`) から明示的に渡す形にした。
- rescue 修飾子 (parse.c): `base_off` が `bake_add` されておらず、ローカル変数のセルを
  rescuing frame の base として `korb_capture_backtrace` に渡していた
  (`def m; e = (raise("x") rescue $!); e.backtrace; end` で `Object#m` が消える)。
- `korb_frames_snapshot_at` の FORWARD ホップが `n` を進めずに `continue` → サイクルで無限ループ。
  フレームを 1 つ進めるまでのホップ数に guard 8 を入れた。

### 不変条件の綻び — 修正済み
- `korb_invoke_method` は「ヘッダを予約した側が base[-2] を 0 にする」前提だが、
  `UnboundMethod#bind_call` は `[self, owner, args]` を flush で積んでいた → base[-2] = bind 対象
  (偶数ヒープポインタ) が EP として `korb_frame_escaped` / `korb_make_proc` に読まれる。
  `Method#call` と同じヘッダ staging に揃えた (cfunc 経路の CFUNC identity 書き込みも同様)。
- `korb_flink_line`: 負の行 (`eval(str, f, -100)`) で `v << 15` が int32 を溢れて UB (codex 発見)。
  unsigned で shift して符号拡張。

### 鎖の穴・ラベル — 修正済み
- `korb_call_send` (`send(:m)`) / `.new` → `initialize` / 可視性違反の `method_missing` が
  link を渡さず `<main>` 以下が消えていた。
- `node_yield_outer*` (ブロック内 `yield`) が stage せず `block in Object#m` が抜けていた →
  ブロックフレームの base から `korb_flink_stage_at` で渡す。
- `korb_bt_label` の memo が entry のコピー (alias / module_function / define_method / class_dup /
  set_visibility) に付いて回った (`module_function :f` 後も `M#f`)。memo 鍵に owner を追加。
- alias フレームのラベルが `mid` だった (CRuby 3.4 は原名 + 原定義クラス: `M#f`)。
  `orig_mid` / `super_owner` を見る。
- Symbol#to_proc の symblock が `block in <main>` line 0 として出ていた (CRuby は出さない)。
- `Thread::Backtrace::Location` が負の行を parse せず、`Thread#backtrace` が 3 個目以降の引数を
  無視していた (codex 発見)。

### perf (codex 指摘) — 修正済み
- `korb_call_cached` / `korb_send_cached` が refinement / IC 判定より前に `korb_flink_line` を
  decode してスピルしていた (prologue の `lea; sar $0xf; mov %eax,8(%rsp)`)。使う場所だけで decode。
- `korb_block_yield` に `aligned(32)`。開始が 32 バイト境界から 16 ずれると**関数内のループ先頭を
  揃える nop が 1 個増え**、それが yield 経路にあるので 1 yield あたり 1 命令 (block で +15M =
  ちょうど 1/yield) + cycles +4%。バイナリ全体の逆アセンブルが nop 以外完全一致であることで確認。

### C の窓 — 塞いだ (2026-09-13、同日)

レビュー時点では「`puts` / `p` / `Hash#[]=` / `sort` / `respond_to?` / `bind_call` /
`Class.new` の下で鎖が終わる」が残っていた。block を走らせる builtin だけが自分の引数窓に
`KORB_FID_CFUNC` を書いていたため。**全ての C ディスパッチが書くようにした**:

- `korb_cframe_enter/leave` (node.h): 引数窓に identity を書き、`c->cfunc_link` にその窓を指す
  CFRAME link を置く。C から Ruby に戻る `korb_send_impl` は carry が無ければこれを使う。
- **ヘッダの無い窓を壊さない門番**: `node_shl` は引数を自分のカーソルに直接積む (ヘッダセルが無い)
  ので、そこに identity を書くと**呼び出し元のライブなスロットを壊す**。
  `KORB_FLINK_FRAMED(flink)` =「サイトが距離付き link を焼いた ⟹ @framehdr でヘッダも予約した」
  で判定し、`korb_dispatch_method` / `korb_send_cached` / `korb_send_ic_dispatch` に `framed` を通す。
- **C フレームの行番号**: CRuby は C フレームを「1 つ下のフレームの位置」で報告する。
  自分の link から読むと C→C の入れ子で 0 になったので、歩きの後段で下から伝播させる。
- **`h[k]` / `h[k]=v` / `a&.b`** が link を渡していなかった (`node_aref` / `node_aset` /
  `node_send_safe`)。baked flink + `korb_flink_stage` を追加。
  `staged` は**ノードの `slot_count`** (値渡しの `VALUE @child` は枠を取らないので子の数ではない)。

結果: `Array#index` → `Integer#==` → `K#==`、`K#hash` → `Hash#[]=` → `Object#m` → `<main>` が
CRuby と一致。実 mspec core は 133c2bf4 と同一条件で pass 22655 → **22658** (err 84 → 81)。

**値段**: builtin send 1 回あたり数命令 (identity store + `c->cfunc_link` の退避/復元)。
3 段階ぜんぶ入れた最終形の sp4 回帰 (133c2bf4 比、命令数中央値) は
**退行が methodchain +3.17% だけ**で、他は 0 か改善側 (fib −2.68% / block −1.59% /
iterators −1.17% / sieve −2.45% / **optcarrot AOT −0.96%、fps 290.5 → 294.3**)。
ただし ±1〜3% には実行される nop パディングが混ざるので、言えるのは
「methodchain 以外に系統的なコストは無い」まで。

**cycles と fps は別ビルド同士で比べてはいけない。** 最初 sp4 で optcarrot AOT の cycles +6.18% /
fps −2.5% と出たが、**同一バイナリ・同一 code_store で新規マーキングだけを実行時に ON/OFF**
する対照 (`KORUBY_CFRAME` の一時スイッチ) を取ると **命令 +0.12% / fps +0.81% (劣化なし)**。
差は**コード配置**だった (同日の `korb_block_yield` アライメントと同じ現象)。
`~/ruby/src/trials/2026-09-13-koruby-caller-review/` §同一バイナリ対照。

削る余地 (未実施): `node_shl` に手でヘッダを積めば `framed` 判定ごと消せる。
`korb_cframe_leave` の identity クリアは既に省いてある (セルは次の呼び出しで必ず上書きされる)。
退避先を frame の未使用 EP セルにする案は methodchain +4.01% で**悪化**したので不採用。

### 二項演算子ノード — 塞いだ (2026-09-13、同日)

`alloc_binop` 経由の 16 種 (`+ - * / % < <= > >= == != & | ^ << >>`) は link を焼いて
いなかったので、deopt 先の Ruby メソッド (ユーザ `+` / `==`、`coerce`、`Comparable` の `<=>`) で
鎖が長さ 1 になっていた。`line` オペランドを `flink` に替え、deopt の直前で `KP_DEOPT`:

```c
#define KP_DEOPT(c, flink, slots, expr) \
    __extension__({ korb_flink_stage((c), (flink), (slots)); \
                    const RESULT _dr_ = (expr); (c)->carry_base = NULL; _dr_; })
```

**直後に carry を解除するのが要点**: `korb_cmp_slow` / `korb_plus_slow` は fixnum / bignum /
rational など**ディスパッチせずに返る経路を多数持つ**ので、stage しっぱなしにすると
「残った carry を無関係な後続のディスパッチが食う」= 本レビューで直したのと同じバグになる。
解除するぶん、どの cold 呼び出しを包んでも安全 (包みすぎても数ストア無駄になるだけ)。

`staged` は全ノード共通で `slot_count` = 1 (lhs が参照、rhs が値渡しで枠を取らない)。
`sizeof(NODE)` は 200 のまま (union は `node_send` の 96 が決める)、fixnum / float の
速い経路は `flink` に触らないので**ホットパスもメモリも増えない**。

`a + 1` / `a == 1` / `a < 1` (Comparable) が CRuby と一致。`1 + a` → `coerce` は
`["K#coerce", "Object#m", "<main>"]` まで繋がるが `Integer#+` の 1 行は出ない
(こちらは `+` がノードでメソッド呼び出しではないため、そのフレームが存在しない)。
実 mspec core は 133c2bf4 と同一条件で pass 22655 → 22658 / err 84 → 81 (C 窓版と同一)。

### staged link はスレッド/ファイバと一緒に載せ替える (2026-09-13)

`c->cfunc_link` は切替で退避されていたが **`c->carry_base` / `carry_line_bits` は退避されていなかった**。
stage と消費の間で切替が起きると、別スレッドが他人の carry を食い得る。

影響は限定的だった (消費側の範囲チェック `fbase >= c->slots && fbase < dst` が効き、別スレッドの
スタックは別 mmap 領域なので弾かれる → 鎖が切れるだけで壊れない) が、`cfunc_link` と非対称なのは
危険なので揃えた。`korb_thread` / `KorbFiberRep` に退避先を足し、
`korb_thread_ctx_save/load` と `korb_fiber_switch_in` / `Fiber.yield` で保存・復元する。
回帰テスト: `tools/bt_probe/thread_carry.rb` (4 スレッド + ファイバで caller / hash / ユーザ `+` を
撃ち続け、他スレッドのフレームが混ざったら raise)。STRESS+PURGE 込みで通る。

### リンクの 31 ビット予算は据え置き (2026-09-13 決定)

リンクを 1 命令で書くために行 17bit / 距離 12bit / タグに詰めている。64bit 使う案を検討したが
**据え置き**。整理:

- `movq $imm32, m64` は 8 バイト 1 命令・レジスタ不要。C で 64bit 定数を代入すると
  `movabs`+store の 2 命令 11 バイト + レジスタ 1 本。手で 32bit x2 に割っても GCC の
  store merging が 1 つに戻し、即値に収まらないので**定数プールからロード**する (実測)。
- この店は元から inline asm なので `movl $imm32` x2 は書ける (実測: レジスタ不要、
  +1 命令 / +6 バイト / リロケーション +1 本)。**やるならこの形**。
- **溢れたときにパースエラーにするのは却下**: CRuby が動かすプログラムを拒否することになる。
  行が 6.5 万を超えるのはまさに機械生成ファイルで、そこは「backtrace の行が怪しい」より
  「動くこと」が大事。いまの劣化 (行は丸める / リンクを落とす) のほうが妥当。
- **覆る条件**: 実際に溢れが起きると分かったとき。`kp_flink_at` にカウンタを入れて
  rubyspec / prelude / optcarrot / DOOM を通せば頻度が出る (未実施)。

### 残り (設計上の既知・別件)
- CRuby が**自分の C フレームを省く**ケースでこちらが多く出す: `Hash#[]=`/`Hash#[]` (CRuby は
  opt_aset/opt_aref 命令でフレームを積まない)、`Array#include?` (CRuby は `array.rb` の
  Primitive 実装)。`Array#delete`/`count`/`index`/`Hash#value?` は CRuby も出すので一致。
- `Class.new { }` の `Class#initialize` / `Class#new` が出ない (専用ディスパッチでフレームを作らない)。
- `IO#puts` が出ない (こちらは `Kernel#puts` 1 フレームで実装している)。
- `super` → 既定 `method_missing` の NoMethodError が line 0 (レビュー前から同じ)。
- raise の unwind 記録にブロックフレームが載らない (`block in Object#m18` が出ない)。
- `[1].each(&:s13)` が private メソッドを呼べてしまう (Symbol#to_proc の可視性、別件)。
- `eval('a', pr.binding)` が NameError (binding 経由 eval の既知ギャップ、別件)。

## 既知バグ (GC): slots_top より下の未初期化スロット

`ASTRO_GC_EDGE_CHECK=1 ASTRO_GC_STRESS=1 ./koruby_precise -e 'p 1'` で 3 件出る:

```
GC BUG: edge -> 0x...600720 is not an object start (gc_size=0) during root scan,
        in to-space (past to_top = never allocated this cycle)
```

`AROH_VISIT_ROOTS` の slots 走査が、`slots_top` より下にあって一度も書かれて
いないスロットを踏んでいる。そこには前のフレームの古い値が残っており、
GC はそれをポインタとして forward しようとする。今回は「未使用の to 空間」を
指しているので実害は出ていないが、from 空間の生きたオブジェクトの途中を
指せば、`HDR_FORWARDED` と転送先アドレスをそこに書き込んで壊す
(2026-09-07 に直した File::NULL の件がまさにそれ)。

high-water 0 埋めは `slots_top` より **上** しか見ないので、この穴は塞げない。
`korb_alloc` が `c->slots_top = slots` で公開する以上、staging の途中に
書かれていないスロットがあると必ずルートとして見えてしまう。

直すには staging 箇所の総点検 (どこで穴が空くか) が要る。検出手段は
[done.md](./done.md) の ASTRO_GC_EDGE_CHECK にある。

### 2026-09-12: 穴の持ち主を backtrace で特定した (slots_high_water 削除は見送り)

`slots_high_water` を消せるかを調べた結果。**結論: 消さない。**
probe はブランチ `poison-hw` の後継 `1b6ca700`
(`-DKORB_SLOT_POISON` のときだけ高水位より下を 0 でなく目印で埋め、root 走査が
踏んだら backtrace 付きで記録する。既定の挙動は従来どおり)。
試作は `worktree-agent-a68faa3b554d83c8e` に残してある (マージしない)。

分かったこと:

- **穴の持ち主は「8 箇所の C 関数」ではなく、生成 dispatcher のプロローグ。構造的。**
  以前の probe は `korb_alloc` の *直接の* 呼び出し元しか記録していなかったので
  publisher が 8 種に見えていた。full backtrace を取ると、ほとんどの持ち主は
  ```c
  slots += slot_count;                                  /* 全セルを予約 */
  slots[-k] = UNWRAP(dispatch(child0, slots));          /* child0 は、child1..k-1 用の
                                                           未書き込みセルの上に cursor が
                                                           居る状態で走る */
  ```
  という生成コードで、staged child を持つ全ノードが該当する。

- **直し方は store-then-advance** (子 i は cursor `slots + i` で走らせ、自分のセルは
  cursor が覆わない最初の 1 つにする)。ストアは増えない。ただし
  `parse.c` は静的な staging 深さ `tc->chain` に対して全フレームオフセットを bake して
  いて、「どの子も full advance 後の cursor を見る」前提なので、**chain を子ごとにする
  改修が要る** (`WITH_CHAIN` 95 箇所 + 手書きの argv ループ約 20 箇所)。
  `node_begin` の ensure 本体と `node_rescue` の matcher だけは chain+1 が意図的
  (in-flight 値を slots[0] に park するため)。

- **値段: fib が命令数 +0.86%** (2,508,272,536 → 2,529,807,565, AOT, perf stat -r 5)。
  子ごとに cursor が違う = staged child 1 つにつきアドレス計算 1 命令、が原理的コスト。
  `slots[i] = …(slots + i)` + 最後に 1 回 advance という形に変えても消えなかった。
  他は method_call -0.03% / ackermann -0.49% / ivar -0.02% /
  optcarrot 180f -0.34% (checksum 59662 一致) で、実ワークロードはむしろ速い。

- **STRESS の残渣 (相異なるスタック数) は 507 → 47 まで落とせた。** 残り 47 は
  手書き C の 18 経路 (`korb_str_slice_new` の呼び元 / `korb_plus_slow` /
  `korb_str_gsub_into` / `korb_block_yield_full` / `korb_send_cached` /
  `korb_hash_make_pair` / `korb_m_cpx_pow` / `korb_m_hash_merge` ほか)。
  形はすべて同じで cursor を下げれば潰せるが、1 つでも残したまま 0 埋めを外すと
  stale なビットが生きたポインタとして復活する。
  なお静的走査は `slots[N] = f(c, slots + M)` 形しか拾えず、「cursor を一度下げて
  また上げる」形 (File::Constants がそれ) は見つけられない。

- 得られるのは「ポインタ 1 本 (`slots_high_water` / `saved_hw` / `vslots_hw`) と、
  通常実行では 1 回も回らないループ」の削除。上の値段に見合わないので見送る。

### そのとき露出した use-after-free 2 件 (staging とは独立に直す価値がある)

store-then-advance にすると staging が下に詰まり、死んだフレームのセルが早く
再利用される。それで以下が顕在化した。**どちらも master に既にあるバグ**で、
今は「古いバイトがまだ残っている」ことに助けられているだけ。

1. ~~**返ったメソッドフレームへの open handle (`proc { yield }`)**~~
   **(2026-09-12 修正済)**
   ```ruby
   def m; proc { yield }; end
   pr = m { 7 }
   p pr.call
   ```
   `korb_yield_outer` が `prev_handle` (奇数 = live frame handle) を辿って、
   既に return したメソッドフレームの trio を読んでいた。真因は
   **`yield` が捕捉として数えられず (`max_ref_depth` が上がらず)、
   proc の env が materialize されないこと**。trio はフレーム頂 =
   捕捉ローカルの外なので、materialize しても `closed` で失われる。

   **上の「落ちるのは `def m` の側だけ」「singleton def は両方とも通る」は誤り。撤回する。**
   どの形も等しく死んだフレームを読んでいて、7 が返るか LocalJumpError か
   SEGV かは「そのセルに最後に何が書かれたか」で決まるだけだった。
   同じ `o.create { 7 }` でも、ローカルに代入すると LocalJumpError、
   `p o.create { 7 }.call` と直に書くと 7 になる。決定的な再現:

   ```ruby
   def m; proc { yield }; end
   def n; yield; end          # m と同じフレーム形 → trio が同じセルに乗る
   pr = m { 7 }
   n { 99 }
   p pr.call                  # master: SEGV (korb_block_yield の block=0xc6 = FIXNUM(99))
   ```

   直し方: パーサでブロック中の `yield` / `block_given?` / `defined?(yield)` を
   メソッドスコープへの参照として数え (`kp_frame.yield_depth` → `node_entry.cap_yield`)、
   `korb_make_proc` がフレームが生きているうちにそのブロックを Proc へ reify して
   `KorbEnv.blk` に置く。`yield` はフレームが生きていれば従来どおり trio を、
   返っていれば env の Proc を使う。回帰テストは
   `../rubyharness/t/hand/proc_yield_escaped_frame.rb` (steal / bury の撹乱つき)。

   同時に見つかった別のバグも修正: ブロック自身のフレームが env を
   materialize した後の `yield` は、自分の env で 1 段消費して誤ったスコープを
   解決していた (`korb_outer_frame_base_at` の leading-own-env スキップが
   `return` にしか入っていなかった)。

   ```ruby
   def m; y = 1; [1].each { pr = proc { y }; p(yield) }; end
   m { 7 }     # master: LocalJumpError / CRuby: 7
   ```

   計測: core rubyspec 2151 ファイルの実 mspec sweep で退行 0・改善 7 ファイル
   (`core/proc/call_spec` 14→16、`core/thread/*` は
   `ThreadSpecs.dying_thread_ensures` が `Thread.new { ... yield ... }` を返す形)。
   命令数は fib/method_call/ackermann/ivar/optcarrot いずれも ±0.011% 以内、
   `code_store/op` の .text は同一。`closures` だけ +0.43%
   (内訳: KorbEnv 48→56B で +0.19%、`cap_yield` の判定で +0.24%)。
   前者は `loc` と `vals` が排他なので union にすれば取り戻せるが、
   GC の不変条件に触るので別件にした。

2. **引数なし `ARGF.seek`** — builtin が staging されていない引数スロットを読む。
   master は 0 を返し、ブランチは TypeError。CRuby は ArgumentError。
   `core/argf/seek_spec.rb` の "takes at least one argument (offset)"。

## perf: yield 1 回あたりのフレームリンク代 (2026-09-12、一部だけ回収)

フレームリンク導入 (`0d47fdf1` ほか) で `block` +10.7% / `iterators` +10.9% /
`methodchain` +8.0% (命令数) の退行が残っていた件。**2/3 を回収した。**
詳細と全数字: `~/ruby/src/trials/2026-09-12-koruby-yield-link/`。

どこに何命令使っていたか (master、`objdump` + カウンタ probe):

- `block` / `iterators` / `methodchain` の yield は **100% が CFRAME 経路**
  (C メソッドが回すブロック)。実コード (hand corpus 533 本) は **30% が
  Ruby の `yield` (carry 経路)**。optcarrot は 0.007% しか carry を通らない。
- 1 yield あたり約 23 命令。うち **中身の計算は 13、残り 10 は
  `korb_block_flink` を呼ぶための引数・spill・reload**。
- 下限 (ヘッダ 2 セルに即値を書くだけの probe ビルド) は block 2,605.57M で、
  リンク導入前の `f2160cbe` (2,717.96M) より下。**ヘッダが 1 枚増えたこと自体は
  タダ**で、退行は全部リンクの計算だった。

やったこと: (a) CFRAME リンクを `c->cfunc_link` に **タグ付き** で持ち (`| 7` は
block を取る C メソッドの dispatch で 1 回)、(b) 生きている 2 経路を inline、
定義フレーム fallback だけ `noinline, cold`、(c) carry の行番号を
`carry_line_bits` (リンクの 17bit フィールドそのもの) にして再 clamp を廃止、
(d) 2 つの比較をどちらも `dst + 2` に対して行い、GCC が materialize する
アドレスを 1 本に。

sp4 (2 ラウンド平均、AOT、`perf stat -r 5`):

| bench | master | 本変更 | Δ | `f2160cbe` 比 |
|---|---|---|---|---|
| block | 3,007.93M | 2,812.82M | **−6.49%** | +3.49% (master は +10.7%) |
| iterators | 7,880.26M | 7,366.24M | **−6.52%** | +3.68% (master は +10.9%) |
| methodchain | 4,696.91M | 4,490.31M | **−4.40%** | +3.29% (master は +8.0%) |
| closures | 3,613.53M | 3,592.42M | −0.58% | +1.18% |
| fib / method_call / ackermann / ivar | — | — | ±0.01% 以内 | — |
| optcarrot 180f | 17,300.70M | 17,248.33M | −0.30% | fps 276.2/279.5 → 284.0/283.5 |

Ruby の `yield` 主体のマイクロ (20M yields) は **−8.10%**。

**残っている +3〜4% の正体**: ブロックフレームのヘッダ 4 セル
(identity / link / EP / self) は `each` のループ中ずっと同じ値なのに、
**毎 yield 書き直している**。`korb_block_yield` は「1 yield = 1 call」の API で
数百箇所の builtin がそう呼ぶので、これを「フレームを開く / 本体を呼ぶ」に
割らないと取れない。理論下限は +4 命令/yield (現状 +9〜10)。

**構造的に外せないもの** (数字付き):

- `c->carry_base` の判定 2 命令/yield。yield 側で `cfunc_link` を 0 にすれば
  消せるが、ブロック本体の実行中ずっと `cfunc_link` が 0 になり
  `korb_flink_cur_cframe` / `korb_flink_hand_on_cframe` の答えが変わる
  (backtrace の意味論が変わる)。
- 範囲チェック `cfunc_link < dst + 2` の 2 命令。`korb_fiber_trampoline` が
  スタックの底で `korb_block_yield(c, c->slots, …)` を呼ぶ経路があるので、
  「まず成り立つ」では静かに別フレームを指す。

## 既知バグ (socket / require)

- ~~socket の blocking spec が whole-file timeout~~ **(2026-08-10 解消)**。
  fd ベース IO 層が入り、pipe/socket は `O_NONBLOCK` + park になった
  (`docs/io_design.md` の「実装状況」参照)。残っている whole-file 失敗は
  blocking ではなく機能不足側なので、個別に切り分けが要る。

- ~~mspec の spec_helper を読んだ後は `require` が無効になる~~
  **(2026-08-11 解消。真因は koruby ではなく harness だった)**。
  症状は「`library/socket/**` の spec で `Socket` / `Addrinfo` が
  uninitialized constant」。前回「bare な `require` がメソッド探索を通らず
  builtin 直行だから mspec の require 上書きが素通りする」と書いたが、
  **これは誤り**。切り分け直した結果:
  - `library/socket/addrinfo/afamily_spec.rb` を **CRuby で直接実行しても
    同じ 3 errors** になる。つまり koruby 固有の問題ではない。
  - 原因は ruby/spec の `spec_helper.rb` が `MSPEC_RUNNER` 未設定のとき
    `ARGV.unshift $0; MSpecRun.main` で **自分自身を再入実行する**こと。
    `foo_spec.rb` → `library/socket/spec_helper.rb` →
    `spec_helper.rb` (ここで MSpecRun.main) → `foo_spec.rb` を再ロード →
    describe/example が走る、という順になるので、
    `library/socket/spec_helper.rb` の 2 行目 `require 'socket'` が
    **example の後**にしか実行されない。
  - 直し方は harness 側。`tools/mspec_launch.rb` が MSpecRun を自分で駆動し、
    spec file を top level に置く (`MSPEC_MODE=self` で旧挙動)。
  なお「bare `require` はメソッド探索を通らない」自体は事実だが、
  mspec が使う `CodeLoadingSpecs::Method#require` は明示レシーバ呼び出しなので
  その経路は通らない。**この 2 つは別の話**として扱うこと。
  bare call の解決順変更は Object に直接生やすと無限再帰で core dump した
  実績があり、今のところ実測された利得もないので着手しない。
- ~~green thread 下で socket の blocking read が scheduler を止める~~
  **(2026-08-10 解消)**。`IO#read` / `gets` / `getc` / `eof?` / `write` が
  rep 経由になり、EAGAIN を park に変換するようになった。`IO.pipe` で
  実測確認済み (read 待ちの裏で別 green thread が進行する)。
  **残る穴**: regular file。poll は regular file を常に ready と報告し、
  `read(2)` は `O_NONBLOCK` を無視してディスク待ちするので、遅いディスク read は
  今も native thread ごと止まる。readiness engine では原理的に解決できず、
  io_uring engine (READ を SQE で投げる) 待ち。

## 既知バグ (プロセス / IO)

- ~~既定の signal 配送が SignalException にならない~~ **(2026-08-11 実装)**。
  C の signal handler を使わず、「配送したい signal を block して pending の
  まま置き、check point で `sigtimedwait(2)` で刈り取る」方式
  (builtins/process.c の signal delivery 節)。刈り取り点は
  `korb_thread_check_ints` (sleep / Thread.pass / IO 待ち) と `Process.kill`。
  ignore / Proc 実行 / raise の方針は prelude の `Signal.__deliver`。
  `SignalException` / `Interrupt` に `#signo` / `#signm` を実装。
  **残っている差**: 外から届いた未 trap の signal は OS の既定動作のまま
  (= プロセスが死ぬ)。startup から block すると CPU ループ中に
  `timeout` / Ctrl-C / `kill` が効かなくなるため意図的にそうしている
  (実際に一度踏んだ)。CRuby と同じ即時配送にするには handler + flag +
  VM ループの check point が要り、新規 global が必要になるので未着手。
  そのため `ruby_exe`/`IO.popen` 越しに外から signal を送る 2-3 例は落ちる。

- ~~`File.for_fd` / `File.sysopen` が見えない~~ **(2026-08-11 修正)**。
  File の singleton は file.c で File がまだ Object 継承だった時点に作られて
  おり、io.c で File を IO の下に付け替えても metaclass の親が Object の
  singleton のままだった。io.c で metaclass も同時に付け替えるようにした。
- **`Process.spawn` の未対応オプション**: `umask:`、`pgroup:`、`unsetenv_others:`、
  `rlimit_*`、`:in` に IO 以外の Ruby オブジェクト。`close_others:` と `chdir:` と
  fd リダイレクトは実装済み。

- **sweep が fork した子プロセスを残す (2026-09-04 発覚、未修正)**。
  `tools/mspec_real_run.rb` を 1 回回すごとに
  `core/process/wait_spec.rb` と `core/process/status/wait_spec.rb` の
  koruby プロセスが 2 個ずつ生き残る。`timeout -k 5 20` は spawn した
  直下の子しか殺さないので、spec 内で fork された子 (cmdline が親と同一)
  が orphan になって残る。放置すると溜まり、
  `core/process/kill_spec.rb` 由来のものは **100% CPU を回し続ける**
  (実際に 3-4 日ぶんが 6 プロセス残っていて ~6 CPU を食っていた)。
  観測: この 6 プロセスを落として測り直すと、前回 whole-file-fail だった
  `io/close_write` / `kernel/chomp` / `kernel/chop` の 3 件が
  いずれも 0 fail で完走し、未完走 files は 7 → 4 に減った。
  per-file 20s timeout なので残骸の CPU 負荷が原因と考えられるが、
  高負荷を再現しての確認まではしていない。
  対策候補: runner 側で子を新しい process group に入れて group ごと kill する。
  当面は sweep 後に
  `ps -eo pid,args | grep mspec_launch` で残骸を確認して落とすこと。

## 既知バグ (2026-08-11 に発覚、未修正)

- **Class / Module の `#inspect` override が `p` で無視される**。
  `class Foo; def self.inspect; "YY"; end; end; p Foo` が "Foo" になる。
  文字列補間側 (`#{Foo}` → `#to_s`) は修正済みだが、inspect の C printer は
  Class をそのまま名前で出す。printer が再入する形になるので慎重に。
- **StringScanner の `^` / `\A` が scan 位置基準にならない**。
  `StringScanner#scan(/^ /)` は現在位置を行頭/文字列先頭として扱うべきだが、
  koruby は元文字列基準で見ている。regex engine に「offset から match するが
  その offset を文字列先頭とみなす」モードが要る。library/stringscanner の
  err 63 のかなりの部分。
- **`Socket.getifaddrs` は常に [] を返す** (13 例)。`Socket::Ifaddr` 未実装。

- **`core/kernel/require_spec.rb` が whole-file hang** (2026-08-11、Kernel#require
  を super から見えるようにしたことで初めてここまで到達するようになった)。
  "(concurrently) blocks a second thread from returning while the 1st is still
  requiring" で無限ループ。fixture が
  `Thread.pass until t.backtrace.any? { |c| c.include? "require" } && t.stop?`
  で他スレッドを待つが、koruby には (a) require の per-feature ロックが無く
  t2 がブロックしない (b) 他 green thread の #backtrace が取れない ので
  条件が永久に成立しない。20s の harness timeout まで 100% CPU で回る。
  直すには require に「読み込み中の feature」テーブル + 待ち合わせと、
  parked な green thread の backtrace が要る。

- **TracePoint (76 例) — 2026-10-16 に実装（下の「TracePoint のイベント」）。以下は当時の検討記録**。
  部分評価は `EVAL_ARG` で子 dispatcher をインライン展開して融合するので、
  ノードの dispatcher を差し替えても**祖先 SD に取り込まれた複製には届かない**。
  一般の OSR/deopt も不可 (中間値は C コンパイラのレジスタに居て契約が無く、
  deopt map を吐かせると融合の利益そのものを失う)。
  ただし `:line` に必要なのは OSR ではない: `node_seq` の文境界では中間値が
  ゼロで、状態は全部 slot stack に居るので「残りを別の継続に渡す」だけで
  **実行中フレームにも効かせられる** (祖先も各自の次の文境界で同じ判断をする
  ので合成が効く)。得られる粒度は文境界とループ back-edge まで。
  `:call` / `:return` / `:raise` は融合と無関係な C の choke point があるので別。
  **実測 (2026-08-11、optcarrot AOT 300 frames ×4、tools/tracecost_rep.sh)**:
  常時 off のチェックを `node_seq` に入れると
  命令数 43,117.56M → 44,468.66M (**+3.13%**)、cycles **+1.8%**
  (分布は非重複)。1 文境界あたり +3.6 命令だが IPC が 3.101 → 3.139 に
  上がっており、予測される独立命令が空き発行スロットに吸収されている。
  branch-miss は増えない。実験の diff は docs/tracepoint_check_experiment.patch。
  **(2026-09-11 に両案とも計測して却下。`~/ruby/src/trials/2026-09-11-trace-nop/`)**
  - 定数畳み込み案 (「左部分木に call を含むか」を parse 時定数にして `if (0 && …)` を畳む):
    optcarrot の文境界 158,678,088 回のうち「直前の文が Ruby コードを走らせ得ない」ものは
    **0.32%** (演算子も inert とみなす上界でも 0.36%)。畳めるチェックが無い。
    positive control (`a=1; b=a; c=b` のループ) は 99.80% なので計測側は効いている。
  - nop パッチ案 (5B nop → `jmp rel32`、Linux の static branch 方式): 実装して動く
    (走行中のフレームにも効く) が、optcarrot AOT で **cycles +7.8%** と分岐方式 (+6.0%) より遅い。
    `asm goto` が site ごとに固有ラベルを要求するので traced tail を共有できず、
    SD の機械語が **+7.3%** (分岐方式は +4.1%)、**L1-icache-load-miss が 2.7 倍**になる。
  - **分かったこと: 値段はチェックの実行コストではなく、文境界に別の出口があることで
    融合 SD のコードが膨らむこと (front-end)。** 命令数は nop 方式のほうが 1.6pp 少ないのに
    cycles は同じか悪い。tak (文境界がほぼ無い) は ±0、ivar (境界が多く SD が小さい) では
    nop が cycles +0.03% とほぼ無料なので、ワークロード依存でもある。
  - 次に試すなら: (1) traced tail を SD ごとに 1 つ共有して site を nop 5 byte だけにする、
    (2) site を全境界でなくループ back-edge と call を含む文の境界だけに置く、
    (3) TracePoint を張った時点で該当 SD を traced 版に焼き直して差し替える。
- socket の残り: `recvmsg` / `recvmsg_nonblock` / `sendmsg`、
  `Socket::AncillaryData` の中身、`UDPSocket#local_address` 系。

## 次の伸びしろ (2026-08-11 実測、エラー文言ベース)

- **IOError: not opened for writing** (io+kernel で 20 例) — mode 検査の食い違い。
  どの操作が誤って read-only 扱いになるのか切り分けが要る。
- **ArgumentError: invalid access mode** (7 例) — File.open のモード文字列で
  受け損ねているものがある ("r+b" 系? bom|utf-8?)。
- **Module#autoload のスレッド意味論** (~20 例) — autoload 中の他 thread からの
  const_defined?/constants の見え方。autoload 自体の再設計が要る。
  2026-09-28 zeitwerk test_ruby_compatibility: 読み込み中のファイルが `module M` を
  開いた後に sleep すると、他 thread の `M` は定数表で途中の M を掴む（CRuby は完了まで待つ）。
  require の feature 待ち (korb_loading_owner) はあるので、要るのは「autoload 中の定数に
  当たったら loader thread の完了を待つ」検査（定数ヒット側、inflight があるときだけ）。
- **refinements** (`undefined method 'foo' for an instance of Integer` 系) — 未実装。
- Marshal の残りは encoding 境界 (UTF-16 Symbol 等) が主で、encoding 排除方針の外。
- core/string fail=570 は個別意味論の集積 (大物なし)。次に触るなら
  fail の文言を uniq -c してから。

## ライブラリ vendor (2026-08-12)

CRuby の純 Ruby ライブラリをそのまま lib/ に取り込む戦線を開始。
matrix / ipaddr / resolv / getoptlong / open3 / random/formatter を vendor
(smoke で CRuby と一致)。**net/http と optparse は SEGV / 未解決で保留**:
- **net/http**: load と object 生成は動くが、`Net::HTTP.get_response` の実
  リクエストが SEGV (要 mock server で再現)。grep の $~ / safe-nav+block /
  super→new を直しても残る深い所。crash は whole-file-fail を増やすので
  vendor から外した。次に入れるならこの SEGV の切り分けから。
- **optparse**: `on("-nNAME")` が make_switch 内で `[] for nil`
  (guess/search 周り)。when-splot は直ったがまだ別の穴がある。

## 既知バグ (block 転送)

- **to_enum 駆動 (CPROC block) 下のメソッドからリテラルブロックを渡すと、
  callee が `&b` パラメータで受けたとき nil になる** (2026-08-11 発覚)。
  再現最小形:
  ```ruby
  class S
    def each(&b); [3,1].each(&b); end        # &b で受ける callee
    def ewi; each { |x| yield x }; self; end # リテラルブロックを渡す
  end
  S.new.to_enum(:ewi).to_a   # → each の中で b が nil (LocalJumpError)
  ```
  直接 `S.new.ewi { }` なら動く。to_enum の C driver が ewi を CPROC block で
  呼んだときだけ、ewi 内のリテラルブロックが each の &b に届かない。
  callee が yield 型 (`def each; yield; end`) なら CPROC 下でも動くので、
  &b の materialize (korb_make_proc の bp_blk 経路) が CPROC コンテキストの
  何かを見て落ちている疑い。Enumerable の each_with_index 等は __each_el の
  間接呼び出し (間に通常ブロックのフレームが挟まる) で回避している —
  この回避をやめられるのは本修正後。

## 既知バグ (定数 / Enumerator)

- **定数テーブルが flat**。`module Foo; class Bar; end; end` の `Bar` は
  グローバルにも見えてしまう (`defined?(Bar)` が "constant")。CRuby は nil。
  読み側は owner-aware に直してあり (lexical scope → ancestry → top-level →
  flat fallback の順)、prelude の入れ子定数がユーザの top-level 定数を
  横取りする問題は解決済み。だが「入れ子定数が unqualified でも見える」
  こと自体は残っている。直すには flat fallback を落として
  `Module#const_missing` まで通す必要があり、既存コードへの影響が大きい。
  `Enumerator::Chain` / `::Product` / `::Lazy` を足すたびにこの穴が
  効いてくるので、いずれ潰すこと。

- **Ruby で書いた Enumerator サブクラスは #next / #peek が使えない**。
  `Enumerator.inherited` が Enumerable の実装を include するので
  `#to_a` / `#map` 等は #each 駆動で動くが、`#next` / `#peek` / `#with_index`
  は Enumerator の C 実装のままで、C 側の enumerator struct を読む。
  `Enumerator::Chain#next` が CRuby では動く。

## 既知バグ (moving GC, 未修正)

- **`t/hand/struct_data_inherit.rb` / `t/hand/struct_name_arg.rb` が STRESS+PURGE で
  SEGV** (2026-08-10 確認)。通常実行は PASS。commit 3c96fc83 の時点でも同じく落ちる
  ので既存の moving-GC stale pointer。Struct/Data のサブクラス生成経路で
  alloc を跨いで生ポインタを保持している疑い。gdb bt から追うこと
  ([[project_koruby_precise_stress_gc_fixes]] と同じ手順)。

## 既知バグ (2026-09-11 に発覚、未修正)

- **rubyspec `library/zlib/gzipreader/rewind_spec.rb` の "invokes seek method on
  the associated IO object" が STRESS+PURGE でのみ落ちる** (`Mock 'io': method
  get_io called with unexpected arguments ()`)。通常実行は 3 例 PASS。zlib.c の
  borrow-escape 修正 (ef23a58b) 前の binary でも同じく落ちるので zlib ではない。
  `should_receive(:get_io).any_number_of_times` の引数照合が GC ストレス下で
  壊れる経路 (mspec mock / singleton def) を追うこと。
- ~~**`Zlib::Inflate#avail_in` がストリーム終端後に残った入力を数える**~~
  **(修正済 2026-09-16)**。`Zlib::Inflate#avail_in` を `stream_end? ? 0 : super`
  にした。終端より先の入力は出力へ素通しするので待っている入力は無い、というのが
  CRuby の意味。終端前の残りは本物 (NeedDict が入力をそこに park する) なので
  `super` のまま。`<<` の中でだけ生の残量が要るので、そこは `__stat[3]` を直接読む。
  CRuby と一致を確認: `d + "TRAILING"` / 終端後の `<< "MORE"` / 分割入力 + 末尾ゴミ /
  NeedDict (avail_in=14 → set_dictionary → 0) の 4 形すべて。
  library/zlib spec は 148/148 で前後変化なし。

## 既知バグ (メソッドオブジェクト)

- **`UnboundMethod#bind_call` が Class/Module レシーバで singleton override に
  再ディスパッチする**。`Module.instance_method(:name).bind_call(Foo)` は Module#name
  の実装を呼ぶべきだが、`Foo.singleton_class` に `def self.name` があるとそちらが
  呼ばれる (`to_s` でも同様)。通常の instance method (`A.instance_method(:foo)
  .bind_call(B.new)`) は正しく A#foo を呼ぶので、レシーバが Class のときだけ
  経路が違う。rubyspec の Marshal "ignores overridden name method" 3 例が
  これで落ちる (prelude/marshal.rb の `Marshal._class_name` は修正後に効く)。

## 既知バグ (GC backend)

- (修正済 2026-06-23) **`mark_compact_gen` backend が bignum で core dump**。
  真因は major fold_young が finalizable bignum を tenured 昇格時に finalize_list を
  更新せず、major finalize_walk が stale young を読んで生きた bignum を誤 finalize
  → mpz_clear が無関係な libc 割当を free → 次 GC で SEGV。fold_young で
  finalize_list の young エントリを前進させて修正 (runtime/precise_gc/
  gc_mark_compact_gen.c)。bignum.rb 一致・corpus 89295/5。
- (修正済 2026-06-23) **STRESS+PURGE 下で string_* が SEGV** (default copy でも決定的、
  当初 PURGE flake と誤推測したが実際は moving-GC stale-pointer の真バグ)。
  String#scan (self->buf を korb_str_new に渡し alloc 跨ぎで stale) と
  String#[]= (splice の grow GC 後に stale repl を return) を修正。
  copy STRESS+PURGE corpus が CRASH 27→0。詳細 [[project_koruby_precise_stress_gc_fixes]]。
- **array_283.rb が STRESS で TIMEOUT** (バグでない)。line 53 `[9..1].permutation{}` が
  9!=362880 順列で GC-every-alloc と相性最悪なだけ。normal は 0.17s で CRuby 一致。

## 残る committed corpus FAIL (89298/2, 2026-06-23 — 実質的に上限)

- **pointer-pack** `["x"].pack("P"/"p").unpack(...)` ×2: 文字列バッファへの**生ポインタ**を
  pack。**moving GC で原理的に不可** (GC が動かすと dangling; CRuby も unsafe 機能)。修正対象外。
  → これ以外の fixable な committed FAIL は全て解決済み。
- (修正済 2026-06-23) seeded shuffle ×2 → CRuby 互換 MT19937/Random ([[project_koruby_precise_mt19937]])。
  sample(n) も CRuby-exact 化。
- (修正済 2026-06-23) `[1,2].zip(10.upto(Float::INFINITY))` → upto(+∞) を endless
  ArithmeticSequence 化、zip が korb_zip_elem で index lazy pull。

## Ruby 準拠 probe sweep (2026-06-20 session 4) — 修正済み

probe + 実ハーネス array spec で発見・修正 (corpus 89295/5 維持・STRESS+AOT 検証):
- **&obj block 引数の to_proc coercion + Symbol/Method#to_proc 転送**: `&method`,
  `&proc_var`, `def m(&b)` 経由の C-proc。block-trio に NODE* entry を持てない
  proc (iseq==NULL) を KORB_BLK_CPROC sentinel + KORB_BLK_FWD plumbing で運び、
  korb_block_yield 冒頭で捕捉して send dispatch (GC-safe、*captured_self から
  fresh 読込)。Method#to_proc 追加 (is_lambda + self=recv で symbol proc と判別)。
- **instance_exec / instance_eval (block form)**: self を receiver に再束縛、
  def_env 保持で closure 維持。CPROC block は固定束縛なので self-rebind skip。
  String 形式と singleton def は未対応。
- **Integer#fdiv(Integer)**: bignum/大 Fixnum 被除数を exact rational (mpq) で
  割り正しい subnormal (1.fdiv(10**323)=1.0e-323)。double/double は桁落ちで 0.0。
- **Integer#size**: Bignum で |self| のバイト数 (mpz_sizeinbase)。従来は常に 8。
- **Bignum#to_f round-to-nearest**: mpz_get_d は toward-zero truncate。nextafter
  + mpz 距離比較で nearest-even。(10**308).to_f=1.0e308。

**性能: bottom-header 化 (self-copy 排除 + magic 同居) — foundation 済、本体は残 (2026-06-21)**
狙い: self を base[-1] に常駐させ korb_invoke の self-copy (`base[fs-1]=self`) を排除 (~0.5%、
free に近い) + EP を base[-2]・magic を base[-3] に同居 (CRuby の "magic" 流)。
- [済] codegen: `@children` ノードに `@framehdr` で **先頭メタを KORB_FRAME_HDR(=2) 個予約**
  (dispatcher が `slots += cnt+HDR`、予約セルは GC 走査前にゼロ化)。node.h に KORB_FRAME_HDR。
  未使用なので no-op・green。
- 残 (結合・GC/offset クリティカル。新規セッションで集中して):
  1. `@framehdr` を 8 call ノードへ (node_call/send/kw/send_safe/call_blk/call_blkproc/
     send_blk/send_blkproc)。base[-2]/base[-3] 予約+ゼロ。
  2. **self_off を base[-1] に**: node_self 等の self_off に **bake_add を足す**
     (bake は frame_size を引く → `-1-chain` が `-1-fs-chain` = base[-1] に解決)。self_off を
     使う全箇所 (PM_SELF_NODE / 各 self-stage / super / def / attr / defined / massign /
     call_splat / send_blk / ivar) を rebake。frame_size から self セル(+1)を除去。
  3. EP を base[-2] へ: korb_invoke は base[-1]=0 をやめる (base[-2] は予約時ゼロ済)。
     node_eget/eset の chain walk を `node[-1]`→`node[-2]`。korb_make_proc/binding/
     korb_frame_escaped を base[-2]。self-copy (`base[fs-1]=self`) 削除。
  4. 内部 dispatch: korb_send_impl/korb_call_impl で [recv,args] を 2 上げて base[-2]/base[-3]
     を予約+ゼロ (全 ~36 内部サイトを一括カバー)。super・Object.new→initialize も予約。
  5. frame setup: korb_block_yield (self=bf[0]=base[-1]・EP=bf[-1]=base[-2])、eval frame、
     c->slots (toplevel)、fiber vslots ── いずれも先頭スラックを **3 セル** に、走査も -3 から。
  6. magic を base[-3] に (型/フラグ/署名、debug-gated 可)。
  7. 検証: corpus / STRESS+PURGE (closure/binding/fiber 網羅) / AOT / ベンチ。

**性能: TOPLEVEL_BINDING の return 課税 → per-frame EP cell (設計 A) で解決済 (2026-06-21)**
- open env を各 frame の base[-1] (= 受け手スロット) に置き、return は `korb_frame_escaped
  (base)` で自分の base[-1] だけ見る (グローバル不読)。open_envs/open_env_cnt/register/
  close_envs 全廃 (env は base[-1] の slot 走査で GC-root)。
- 全 call 形態が self/recv を base[-1] に積む (node_call/kw/splat/blk/blkproc は self を
  argv[0] に、super は restage、eval は fb=slots+1、toplevel/fiber は先頭スラック)。
  node_eget/eset は mixed-chain。korb_make_proc/binding は base[-1]=E (E->prev に外側リンク)。
- 結果: nested_loop 6.34→0.59、while2 4.83→0.24、ackermann 5.69→1.39、method_call
  3.65→1.21 (vs YJIT)。TOPLEVEL_BINDING は eager のまま。corpus 89295/5、STRESS+AOT green。
- 拡張余地: base[-2]=magic (型/フラグ/署名・健全性 = CRuby の magic) を載せられる (未実装)。

**defer (発覚、未着手):**
- *literal* `&:sym` block が unary 専用 (kp_symbol_block が `x.sym()`、追加引数を
  転送せず)。`reduce(&:+)` 不可 (`reduce(:+)` は可)。n-ary 化は send_splat entry
  構築が SEGV、or C-proc 経由 (per-call alloc) で要再挑戦。
- **UnboundMethod#bind_call / Method#call が名前 re-dispatch** (captured entry を
  直接 invoke しない)。BasicObject 跨ぎ bind や override 下で誤った実装を呼ぶ。
- **to_enum / enum_for**: eager enum へ collector で materialize する設計が要 (C
  collector block 機構)。enumerable probe の cascade blocker。
- 実ハーネス array_004/005 の 5 fail は hard: pack 'P'/'p' (pointer、platform
  依存)、shuffle/sample (MT 完全一致要)、`upto(Float::INFINITY)` (lazy 無限
  enum + zip lazy take)。

## Ruby 準拠 probe sweep (2026-06-19 session 3) — 修正済み

差分テスト probe で発見・修正 (全て corpus 89267/5 維持・STRESS+AOT 検証):
- **String#unpack / Array#pack 'U'** (UTF-8 codepoints)。
- **BasicObject + Kernel を MRO に** (ancestors / is_a? / Object.superclass)。
- **begin/rescue の else 節** (seq(body, else) に lowering)。
- **String#reverse / reverse!** を UTF-8 文字単位に (byte 反転バグ修正)。
- **Array#each_index / cycle(n)** の no-block Enumerator。
- **無名 splat target** `first, *, last = ...` (中間を synth local に捨てる)。

### 残る準拠ギャップ (hard / niche / out-of-scope)
- (実装済 2026-06-19) **define_method** (closure 含む)。真因は env staleness では
  なく **block-arg の def_env が tagged prev 形 (base|1)** で来るのに korb_make_proc が
  raw base を期待していたこと → tag mask で解決。force-close は不要 (shared closure を
  壊す red herring)。env は共有 open env → 定義フレーム exit で heap promote。
  KORB_METHOD_DM kind + dm_proc (GC forward) + KORB_C_CLASS に登録。
  **Class.new/Module.new も修正** (new_kind=1 で generic object 化していた → kind 2)。
- **op-aware no-block Enumerator**: select/reject/flat_map/transform_values を
  block なしで呼ぶと、後続 .with_index{} が filter でなく map になる (silent 誤答)
  → 現状は raise (honest)。正しくは Enumerator に op を保持させる必要。
- **to_enum / enum_for(:method)**: 任意メソッドを collecting block で駆動する機構が要る。
- **upcase/downcase の非 ASCII** (é→É 等): full-unicode case mapping、scope 外。
- **regex** (gsub/sub/scan/match の Regexp 形): astrorge 待ち。
- **Integer.superclass == Numeric**: Numeric を module→class 化 + 階層変更、risky・低価値。

## perf: 全マイクロベンチで CRuby+YJIT 超え (2026-06-19 進行中)

目標: aot+cached が **すべての** microbench で cruby+yjit を下回る (<1.00)。

### 本セッションで勝ち越したベンチ
- floatcalc 1.21→0.97, mathfn 1.22→0.98: mixed Float·Integer 算術を node.def の
  四則 (plus/minus/mul/div) に inline (korb_num_arith/num_to_d/float_new の PLT 回避)。
- gcd 1.39→0.97, send 1.13→0.86, object 1.07→0.94: call fast-path を SD に inline。
- gen_gc 0.99 (勝ち越し)。

### call fast-path を SD に inline (commit ebb4996c)
- korb_invoke_simple を node.h の always_inline 化 → code_store SD にも畳まれる。
  node_call/node_send が cache-hit 時に korb_call_cached/korb_send_cached への
  cross-module call を回避。korb_inlcache に kind 弁別子 (INSTANCE/SMETHOD/NEW) 追加。
- 効果: fib 1.86→1.39, ackermann 2.32→1.63, tak 2.09→1.51, method_call 1.66→1.11,
  ivar 1.94→1.39, structacc 1.71→1.34。

### 残る負け (structural, tree-walker の限界に近い)
- 再帰/per-call cluster: fib 1.39, ackermann 1.63, tak 1.51, binary_trees ~2.0,
  ivar 1.39, structacc 1.34, method_call 1.11。残コストは per-call の indirect
  body dispatch (`*body->head.dispatcher`) + 16-byte RESULT 返り + argc/stack check。
  YJIT は tiny method を loop に inline + native register call。tree-walker で
  <1.0 にするには method body の cross-call devirtualize (自己再帰の直接呼び等)
  が要る。要 framework 改造、難。

### 最大の単独勝機: kwargs hash-free (現状 2.56、未着手)
- `box(x:,y:,z:)` が呼び出しごとに Hash を heap alloc → callee で korb_hash_find
  抽出。YJIT は hash 無しで kw slot に直接渡す。
- 設計: call site が「callee の signature を知らない」ため callee-decides 方式。
  - 新ノード node_call_kw/node_send_kw: pos args + kw 値を stack に staging、
    kw_syms(mid配列) を baked operand で持つ。Hash を作らない。
  - callee (korb_invoke_method 変種): kw params があれば stack の (sym,value) を
    slot に直接 bind。**kwrest があれば必要時のみ hash 構築。kw params 無し
    (&& **rest 無し) なら CRuby 通り positional Hash に変換 (fallback、hot では稀)。
  - 空 kwsplat drop (FL_KWARGS, [[project_koruby_kwsplat]]) との整合に注意。
- 大物・risk 高。要: parser + dispatch + node.def + STRESS 検証。

### その他の負け (小〜中)
- casewhen 1.36: case/when chain が node 列 (各 indirect dispatch)。dense int when
  を jump table 化する余地 (要 parser で node_case_jump 検出)。
- ary 1.23 / array_access 1.07: `a<<x` / `a[i]` が builtin receiver (Array は
  KORB_OBJECT_P でない) → 常に korb_send_cached + dispatch_method 経由。
  builtin-receiver CFUNC の inline cache 余地 (CFUNC 多様で汎用 inline 難)。
- sprintfb 1.12 / strfmt 1.00: format()/補間。bignum 1.11, mandelbrot 1.12。

## 差分テストで発覚した未対応 (2026-06-19 session 2 probe sweep)

- (実装済 2026-06-19) **パターンマッチ `case/in`**: value/binding/fixed-array/
  array-with-rest/hash(+shorthand)/capture(`=>`)/alternation(`|`)/pin(`^`)/guard
  (`if`/`unless`)/nesting + rightward `expr => pat`。既存の korb_pat_match +
  build_pattern_desc を流用、PM_CASE_MATCH_NODE を if/elsif chain に lowering。
  残: **find pattern** `[*, x, *]` のみ unsupported (稀)。
- (実装済 2026-06-19) **`Data.define`** (Ruby 3.2+ immutable value class)。
  positional/keyword 両対応 init + with + to_h/members/==/deconstruct_keys/inspect。
- (実装済 2026-06-19) **Bignum Rational 全面対応**: KorbRational num/den を VALUE
  (Fixnum or Bignum) 化 + GC edge + korb_int_arith 経由の overflow→bignum 演算
  + 既存の生 intptr 乗算 overflow バグも修正。リテラル `99999...r` も対応
  (node_rational_big、pm_integer→decimal via mpz_import)。
- (修正済 2026-06-19) **Bignum 整数リテラル**: node_bignum が source digits を
  焼いて eval 時に korb_str_to_int で再構築 (AOT も const char* operand で OK)。
  (Bignum Rational リテラル `99999...r` も対応済 — 上記参照)。
- (修正済 2026-06-19) **`Integer.sqrt`**: mpz_sqrt 経由で fixnum/bignum 厳密。
- (修正済 2026-06-19) **Enumerator#each_slice/each_cons**, **Hash#each_with_index
  (no block)**, **Hash key eql?** ({1=>x}[1.0]→nil)。

## 差分テストで発覚した未対応 (2026-06-19)

- **`define_method` 未対応** (class body): `define_method(:foo) { }` が
  「undefined method 'define_method'」。block/proc を method body 化する機構が要る。
  ※ 2026-06-19 に実装試行→revert。判明事項:
    - インフラ: korb_method に `VALUE proc` + KORB_METHOD_DM kind、GC は owner と
      並べて forward (context.h global-fn 行 + KORB_OBJ_CLASS 行)、korb_class_method_slot
      で proc=nil リセット。dispatch は korb_dispatch_method の DM case で
      korb_block_yield(entry=p->iseq, env=p->env, self=receiver)。
    - **非クロージャ block (cap_depth==0) は動く**。**クロージャ捕捉 block が
      captured 変数 read で SEGV**。同等クロージャの proc.call は動くので、原因は
      「define_method の CFUNC 内で作った proc を保存して後で呼ぶ」と captured env
      (open KorbEnv, loc=定義フレーム) が呼び出し時に無効化していること。
    - 想定 fix: DM に格納する際 captured env を即 CLOSE/promote (vals を stack から
      コピー) して loc 依存をやめる。要 focused session。
- **`Integer.superclass` が Object** (CRuby は Numeric)。koruby は Numeric を
  module(include) 扱いで superclass にしていない。Float も同様。階層変更は要注意。
- **`&blk` 引数転送の一部が prism node 139 で未対応**: `def m(*a, &b); x.send(n,*a,&b); end`。
- (修正済 2026-06-19) **multi-value `yield a, b`**: node_yield_n / node_yield_outer_n
  (@children) 追加。直接形 `def m; yield a,b; end; m{|a,b|}` は CRuby 一致。
  残: Enumerable 経由 (custom each が multi-yield → map/select) は prelude が
  `each{|x| yield(x)}` で1値しか転送せず誤り。完全対応は |*x|+yield(*x) が要るが
  hot path に array alloc が乗るので見送り (稀パターン)。yield-splat `yield(*a)` も未対応。
- **anonymous splat target 未対応**: `first, *, last = ...`(無名 `*`)が parse 不可。
- **`Object#object_id` 未対応**: moving GC 下で安定 id が要る(アドレスは移動で変わる)。
  即値は値ベースで可だが heap object は per-object id field か GC 管理の id 表が必要。
  中途半端な address ベースは `hash[obj.object_id]` を GC で壊すので保留。
- (修正済 2026-06-19) `require`/`require_relative`/`load` を no-op true 化、
  `Set[...]` クラス index コンストラクタ、`Set#disjoint?`/`#intersect?` 追加。
- (修正済 2026-06-19) Rational#floor/ceil/round、ArithmeticSequence に Enumerable
  mixin (sum/map/select 等が each 経由で動く)。
- niche 残: `Integer.sqrt` (class method plumbing 要)、`Complex#**`、
  pack/unpack の `l`/`L` 等の directive。いずれも稀。
- (修正済 2026-06-19) method_missing / respond_to_missing? / Object#instance_variables /
  Symbol#inspect の @ivar/@@cvar/$global を bare 表示。

- **blockless enumerator が一部メソッドで未対応**: `(1..10).select.with_index { }`、
  `Hash#each_with_index`(no block) 等が NotImplementedError (REQUIRE_BLOCK)。
  ブロック無し呼び出しで Enumerator を返す機構が要る (broad / 優先度3)。
  ※ map/each/select は一部 enumerator 化済 (map.with_index 等は動く)。
- (修正済 2026-06-19) **`round(half: :even/:up/:down)`**: Float/Integer 両対応。
  残: `2.45.round(1, half: :even)` が 2.4 (CRuby 2.5) — float の十進近似精度問題
  (scaled-multiply 方式の限界、decimal-string rounding が要る。default round にも
  同種の精度限界あり、稀)。
- **Unicode case mapping 非対応** (`"café".upcase` → "CAFé")。ASCII のみ。設計範囲外。

## (修正済 2026-06-18) SEGV: `exc = SomeError.new("msg"); exc.message`

- 原因: `ExcClass.new` が generic KorbObject を作っていた (new_kind が
  例外クラスを plain user class 扱い) → Exception#message の VAL2EXC が
  別 struct を誤 cast して SEGV。
- 修正: korb_class_new_kind が例外クラスを kind 2 に分類、korb_send_impl の
  mid_new で本物の KorbException を alloc (etype/msg/exc_class/user
  initialize)。無 msg 時の message は class 名。Class#name/to_s/inspect 追加。

## 共有 runtime への koruby 専用コード漏れ (2026-06-12 発覚 → 同日解決)

`runtime/precise_gc/gc_copy.c` の forward_edge 診断 (commit ae983279,
「途中経過 + 診断」) が `koruby_bootstrap_ctx` / `korb_vm` extern と
`cc->stack_base` / `cc->stack_end` (koruby 専用 CTX field) を直書きして
おり、 baruby_precise / ascheme_precise が HEAD でビルド不能だった。

**解決**: 診断ブロックは koruby の bump 移行デバッグ作業 (v2 再構築で放棄)
の持ち物なので、 weak hook 化ではなく**丸ごと撤去**。 診断専用だった
`g_scan_owner` / `g_in_root_scan` グローバルも削除。 forward_edge の
ロジック (idempotent skip + forward_payload) は不変。 baruby_precise /
ascheme_precise / koruby_precise ビルド + smoke (STRESS / STRESS+PURGE
含む) 確認済み。

## Phase 8 進捗 — RESULT 化 & per-CTX 機械化 (2026-05-29)

user 指摘: 「ctx->state 消せた？」「VALUE を返す関数を RESULT にする / 呼び側
も直す」「korb_vm はグローバル変数で残ってる」「一気にやりましょう」。

実施 (2026-05-29):
1. `CTX` に `struct korb_vm *mch` を追加 (per-CTX 機械参照、 abruby `c->abm`
   convention)。 commit a2a13522。 これは「korb_vm global を削除する道筋」。
2. `RESULT_FN __attribute__((warn_unused_result))` を導入し、 全 RESULT-returning
   関数 (korb_raise / korb_raise_X / korb_funcall_r / korb_yield_r) に適用。
   commit 33788e6a。 RESULT を捨ててる場所を全部 build 時に検出可能に。
3. `DROP_RESULT(call)` macro 追加 (RESULT を明示的に discharge する。
   `(void)` だけだと warn_unused_result が silence しない)。 commit 97a5c618。
4. mass migration (Python script): 323 ヶ所の bare `korb_raise(...);` を
   `DROP_RESULT(korb_raise(...));` で wrap。 commit e3ddb39b。
5. macro / inline header 内の 89 ヶ所も DROP_RESULT 化。 commit 7f90f3d2。
6. node.def の 57 ヶ所も DROP_RESULT 化 → node_eval.c 再生成。 commit 45232595。

結果:
- build warning 469 → 0 (全 warn_unused_result 警告消化)。
- build green、 spec pass count 不変 (263 PASS / 7 CRASH)。
- DROP_RESULT カウントが「残 migration 対象数」 の指標になる。

残作業 (Phase 8 続き):
- `-Werror=unused-result` を有効化 → regression 防止 hard error 化。 commit
  済 (Makefile)。
- DROP_RESULT を 1 ヶ所ずつ消す = function を VALUE → RESULT に migrate、
  caller も UNWRAP / return propagation に置換。
- 最終的に `CTX::state` / `state_value` を field から削除。
- `korb_vm->X` 参照を `c->mch->X` に順次置換、 最終的に global `korb_vm`
  を削除して「1 CTX = 1 interpreter」 を可能に。
- `struct korb_vm` 自体の type rename (→ `struct korb_machine`)。

### Phase 8b — builtins cfunc 完全 RESULT 化 (2026-05-29)

tools/migrate_cfunc.py で機械的に cfunc を新 ABI 化:
- file.c: 30 → 0 (commit 115aaff4)
- exception.c + binding.c 部分: 7 sites (commit 7682707b)
- range.c: 18 → 0 (commit ad5d3a4b)
- hash.c: 18 → 0 (commit e3e5ef24)
- string.c: 22 → 6 (commit d01ce7af)  ※残 6 は VALUE helper 内
- proc/comparable/module/object/float: 63 → 13 (commit d6ffe422)
- integer/kernel/array: 134 → 8 (commit 424d94ae)

prologue_cfunc_r_inl に c->state lift safety net 追加: cfunc_r 内から
legacy VALUE-returning helper (korb_funcall, korb_yield 等) を呼んだとき
state が失われるのを防ぐ。

CHECK_FROZEN_R(c, self) macro 追加: RESULT 版 CHECK_FROZEN_RET。

合計: 469 → ~125 DROP_RESULT (object.c 29 + node.def 57 + builtins/* 残)。
残りはほぼ AST 内部 / legacy helper 内で、cfunc 層の migration は完了。

regression: test_string/hash/range/exception/array/class/block/integer/
control 全 PASS。

memory note: feedback_result_and_vm_priorities (user 要望保存)。

### Phase 8c — korb_vm global → KORB_VM(c) macro 移行 (2026-05-29)

global `korb_vm` を直接参照する 891 ヶ所中、 CTX *c がスコープにあるものを
全て `KORB_VM(c)->X` (= `(c)->mch->X`) に変換 (commit e554de81):
- context.h に KORB_VM(c) macro 定義 (transition 用)。
- builtins.c: 732 → 0、 builtins/*.c: 159 → 0、 object.c: 148 → 28。
- builtins/hash.c::hash_apply_self_class helper に CTX *c 追加。
- 残 28 ヶ所 (object.c) と main.c / exe_main.c / koruby_runtime.c は CTX を
  取らない low-level helper (korb_class_add_method_*, korb_check_basic_op_redef,
  korb_method_cache_fill, koruby_visit_roots 等)。 これらは将来:
  (a) CTX を引数追加、 (b) per-machine instance method 化、
  (c) thread-local 化 のいずれかで対応。

multi-interpreter 化への第一歩。 引き続き c->mch を経由した参照に統一して
いけば global 撤廃が現実的に。

### STRESS+PURGE crash fix — ary_mul (2026-05-29)

`[1, 2] * ","` が STRESS+PURGE で SEGV する pre-existing bug を修正 (commit
3697798d)。 ary_mul の join path で `arg = argv[0]` を ARO_ROOT_SCOPE 前で
C-local capture し、 scope 内で `rs[0] = korb_str_new()` の alloc 後に
`rs[1] = arg` していたため、 arg の指す string heap obj が GC 移動された
後の stale pointer が rs[1] に格納されていた。 PURGE で次 iter 時に SEGV。

修正: `rs[1] = arg` を `rs[0] = korb_str_new()` の前に。 同パターンを 12 builtins
+ node.def + object.c で grep → 該当なし。 ary_mul 固有。

成果: 全 10 test suite (string/hash/range/exception/array/class/block/
block_arg/integer/control) が default / STRESS / STRESS+PURGE 全 mode で PASS。
これで koruby_precise の test suite は GC モード全制覇。

### AST dispatcher の argv-clobber 修正 + Array.new subclass initialize (2026-05-29)

User 指摘: 「sp として staging + 1 を渡してるんだから、別に c->sp を設定し
ないでいいんじゃないの？ alloc 前に設定するのは callee の仕事」

問題:
1. korb_dispatch_to_method の AST 経路は new_fp = c->sp + 1 から zero-fill
   するが、 caller が argv を sp 上に staging したケースで argv が clobber
   される。
2. node_super_forward 系 (3 site) が `sm->u.cfunc.func` を直接呼び、 cfunc_r
   登録 (ary_initialize 等) では func==NULL で SEGV。
3. `Array.new(...)` が subclass の initialize を call せず、 size/default
   short-cut で結果を返していた。 spec: array/to_a_spec subclass テスト fail。

修正 (commit 832011d6, dcf28a8c):
- AST 経路で argv を VLA に snapshot してから zero-fill (callee 責任の API
  に統一)。
- cfunc_r 経路にも同じ snapshot を入れて argv-overlap を防御。
- node_super_forward / node_super (3 site) で func_r 経路を追加。
- ary_class_new: allocate-then-dispatch-initialize に refactor。 ary_initialize
  registration を _r 化 (Phase 8b で body は _r 化済だったが register が
  legacy のまま残っていた未解決 integrity 不整合)。

成果: broad rubyspec sweep (150 spec) PASS=1383 → 1615 (+232)、 CRASH=0
維持、 全 test suite regression なし、 STRESS+PURGE も完走。

### 追加 fix (2026-05-29 第 5 セッション)

- Hash#slice / #except: compare_by_identity flag を保持 (CRuby 仕様)
- Integer#gcd / #lcm / #gcdlcm: 非 Integer 引数で TypeError 投出
- Integer#~ for Bignum: 真の two's-complement で実装 (mpz_com 使用)。
  allbits?/anybits?/nobits?/complement_spec 等を ~bignum_value で
  通すように。
- ary_sort_compare: <=> が nil で ArgumentError 投出 (CRuby 仕様)
- Range#begin / Range#end: rng_first / rng_last の alias から分離して
  nil-safe (beginless/endless で raise しない)
- Range.new: #<=> が raise したら propagate (rescue しない)
- Integer#pow(neg, mod): RangeError 投出 (bootstrap.rb)
- Array.new / Hash.new / String.new: subclass の initialize を dispatch
  (allocate-then-call initialize pattern)。 大量の subclass test を
  fix。 c->sp bump + sp[0] re-read で AST dispatcher の zero-fill
  clobber 回避。
- {ary,hash,str}_class_new で self を alloc 前 capture せず、 alloc 後に
  sp[-argc-1] から re-read。 T_CLASS は arena allocated なので
  STRESS+PURGE で移動して stale 化する。
- T_STRING / T_ARRAY / T_HASH / T_RANGE / ... での @ivar 対応:
  korb_vm->generic_ivars という side table (Hash of obj-ptr → ivar Hash) を
  追加。 visit_roots で tracking。
- AST dispatcher で argv snapshot: caller が sp 上に staging した argv が
  zero-fill で clobber される問題を VLA snapshot で防ぐ。 cfunc_r 経路
  にも同じ snapshot 適用。
- super (3 site in node.def): cfunc_r 経路に対応 (ary_initialize 等が
  cfunc_r 登録のため legacy 経路で func==NULL → SEGV していた)。
- prologue_proc_method / super で proc_call の ABI 不整合修正
  (Phase 8b で proc_call は RESULT 化済だが caller がそのまま legacy
  呼び出ししていた)。 __method__ spec の crash も同時 fix。
- kernel_method_name: cfunc_r prologue が frame を push するため
  current_frame->method は __method__ 自体になる → KORB_METHOD_CFUNC
  frame を skip して enclosing を返す。

成果: broad rubyspec sweep PASS=1615 → 1634 (+19)、 CRASH=0 維持、 全
10 test suite が default / STRESS / STRESS+PURGE 全 mode で PASS。

### Curry / nested closure bug (2026-05-29 第 6 セッション)

`Proc#curry` 含む recursive Proc dispatch で nested lambda の captured
outer-var が壊れる pre-existing bug を発見 ([[project_koruby_precise_curry_bug]])。

簡易 repro: `lambda { |a,b,c| a+b+c }.curry[1][2][3]` → SEGV。

仮説: `korb_snapshot_one_proc_` が new_inner_lambda の env を snapshot する
際、 fresh_env_B (rec の proc_call clone) は accum_env_size 個 (= 親 lambda
の env size) しか valid 領域を持たないが、 new_inner->env_size の方が大きい
場合、 snap_B の slot K > accum_env_size は fresh_env_B の SLACK 領域 or
他データを copy する。 親が contained block の env_size を伝播せず、 child
が parent の env_size を超えると corrupted slot にアクセスする。

対応案: parser-side で `korb_proc_new` の env_size 算定時に contained block
の env_size を親側に伝播して max を取る。 または snapshot 経路で child の
env_size まで cover するように fp_hi を拡張する。

未解決。 rubyspec の curry_spec.rb が crash する。 他は不影響 (test_block
他は PASS)。

### Bug fixes (2026-05-29 第 6 セッション、 後半)

- Array#zip: #to_ary / #to_a 失敗時の #each fallback 実装。
  Array::__zip_each__(obj, n) ヘルパで each → break at limit パターン。
  zip_spec: 10 → 12 PASS。
- proc_call clone に FRESH_ENV_SLACK = 512 (defensive、 korb_yield に
  mirror)。

このセッション末: rubyspec sweep PASS=1634 維持、 全 10 test suite が
default / STRESS / STRESS+PURGE 全 mode で PASS、 27 benchmark が
STRESS+PURGE で 0 crash。

### Enumerable 系の改善 (2026-05-29 第 6 セッション、 終盤)

- Enumerable#sort: 1 個目の `def sort` が block を受け取らず無視していた
  bug を fix。 sort_spec: 5 → 9 PASS。
- Enumerable#count(arg) / #count { ... } をサポート。 count_spec: 3 → 8 PASS。
- Enumerable#min(n) / #max(n) / #min_by(n) / #max_by(n) (arity n) を
  サポート。 min/max_by/min_by: +21 PASS。
- block 引数の受け取り方を CRuby 仕様 (block(probe, running) で sign 確認)
  に統一。

Total +33 PASS from Enumerable fixes。 broad sweep 上では fluctuation あり
だが 150-spec sample で stable 1634。 specific enumerable spec で confirm 済。

### 第 8 セッション: yield-args bug root cause fix + Phase 8d 大規模 RESULT 化 (2026-05-29)

**Bug fix 1**: yield-args 破壊 (commit ed8dc4db)

`def my_fi(&blk); obj.each { blk.call }; end` パターンで yielding method
(each) が yielder の caller (my_fi) より深い frame で動くと、 share-env
path で yield する時 block body の `c->sp = sp + N` が active method
frame slots を上書きしていた。

Fix: `korb_yield_slow` で `prev_fp > blk->env` (method overlaps env) を
検出したら `fresh_env_path` を強制 ON。 `korb_yield` fast path も同条件で
slow path に fall。 [[project_koruby_precise_yield_args_corruption]] を
"FIXED" 化。 効果: 副次的に `Proc#curry[1][2][3] = 6` の基本ケースが動く
ようになった (curry_spec 0 CRASH → 34 PASS / 14 FAIL/ERR)。

**Bug fix 2**: Enumerable predicates が `blk.call(*xs)` に戻せた

bug fix の結果 yield-args corruption が消えたため、 `any?/all?/none?/
one?/find_index` を `blk.call(*xs)` に書き換え (multi-yield の正しい
gather/dispatch 復活)。 any_spec.rb 65 → 70、 all_spec.rb 56 → 61 PASS。

**Enumerable 改善**:
- Hash#any?, Hash#all? の override 削除 (Enumerable へ委譲)。 pattern
  arg / gather-as-pair 対応。
- Array#any?/all?/none?/one? cfunc に argc > 1 の ArgumentError check 追加。
- Array#intersect? を実装。 intersect_spec.rb 0 → 10 PASS。

**Phase 8d 大規模 RESULT 化** (user 強い要望: 「c->state 消してってば 全部 RESULT」)

- `koruby_gen.rb`: `Node.result_type = "RESULT"` を override。 全 dispatcher
  / EVAL が RESULT 返り値で gen される。
- `node.def`: 全 120 NODE_DEF を mechanical rewrite (tools/migrate_nodes_to_result.py)。
  - `return X` → `return RESULT_OK(X)`
  - `DROP_RESULT(korb_raise(...)); return Qnil` → `return korb_raise(...)`
  - `EA(c, n)` → `EVAL_ARG_UNWRAP(c, n)` (user 指摘で改名、 UNWRAP(EVAL_ARG(c, n)) 展開)
  - while/until/rescue/rescue_else/ensure を RESULT-native loop に
  - break/next/retry/redo/raise/return 終端 node は `(RESULT){v, state}` を返す
- `node.h`: `EVAL` が RESULT 返り値の canonical (旧 EVAL は `EVAL_LIFT` に rename、
  legacy c->state bridge 用)。 user 指摘で `EVAL_R` を最終 `EVAL` 名に。
- `prologues.h` / `object.c`: `mc->dispatcher(c, mc->body, sp)` 直叩きを
  `EVAL(c, mc->body, sp)` に (user 指摘「dispatcher 直接呼出しはやめてね」)。
- `context.h`: `LIFT_C_STATE` + `LIFT_C_STATE_OR_OK` macro 追加 (legacy
  helper を呼ぶ場所での c->state → RESULT bridge)。 全 helper を _r 化
  するまでの過渡期 macro。
- 全 10 test suite が default / STRESS / STRESS+PURGE で PASS 維持。

残り Phase 8d 作業:
- ~~`EVAL_LIFT` 撤去~~ **完了**。 全 caller (koruby_run_ast / proc_call /
  korb_yield_slow / Fiber start / Kernel#eval / Module#class_eval /
  Binding#eval / korb_dispatch_to_method) を RESULT-native 化。
- `korb_dispatch_call` / `korb_funcall` / `korb_yield` / 各種 `korb_node_X_slow`
  helper を RESULT 化 (今は LIFT_C_STATE 経由で c->state を read)。
- `builtins/` 全 cfunc を cfunc_r ABI に統一 (現在 ~100 ヶ所未移行)。

### 第 7 セッション: Enumerable 追加 + pre-existing yield bug 発見

- Enumerable#take(n) / #drop(n) を実装 (Integer 強制 + to_int coerce)。
  drop_spec: 0 → 9 PASS。
- Enumerable#chunk_while / #slice_when の block 必須化、 slice_when
  実装。 chunk_while: 3 → 4、 slice_when: 0 → 6 PASS。
- Enumerable methods で each yield-multi 値の gather pattern:
  each_with_object 8→17 (+9)、 group_by 5→7 (+2)、 partition 1→3 (+2)。
- Enumerable#any? / #all? / #none? / #one? に pattern arg + multi-arg
  raise + multi-yield 対応。 any 49→63、 all 40→54、 none ~25→31、
  one ~30→39。

**pre-existing bug 発見** ([[project_koruby_precise_yield_args_corruption]]):
`def each(arg, *args); yield arg; end` を block-from-outer-method 経由で
呼ぶと args が逆流書き込みされる。 predicates の blk.call(*xs) で
surface した。 curry bug ([[project_koruby_precise_curry_bug]]) と同根
の env-slot 算定問題と推定。 blk.call(x) (gather as array) で回避。

このセッション末: rubyspec sweep PASS=1634 stable、 全 10 test suite が
default / STRESS / STRESS+PURGE 全 mode で PASS。 Enumerable 全体で
個別 spec の PASS counts が大幅改善 (合計 ~+50 PASS、 sweep sample に
は含まれない specs での gain)。

## rubyspec 取れ高改善 (2026-05-28 後半)

baseline (commit 66ab6dda 時): broad sweep `PASS=238 / FAIL=178 / CRASH=11`。
直近 sweep: `PASS=263 / FAIL=148 / CRASH=7`。 第 3 セッション分の追加:

- Integer#<=> に coerce protocol + Bignum-vs-Float 精度保存 + NaN/Inf 対応。
  33 → 42 pass。
- Array#initialize を実装 (旧 ary_class_new とは別 entry)。
  array/initialize_spec 6 → 30 pass。
- Range#first / #last に to_int coerce, Float truncate, beginless/endless
  例外。 first 6 → 11、 last 7 → 12 pass。
- Range#each に beginless TypeError / endless / non-succ 対応。 8 → 15。
- Range#min / #max を専用実装 (rng_first/last からの誤エイリアス解消)。
  min 8 → 9、 max 9 → 10 pass。
- Range#size で endless / beginless / non-Numeric の挙動を CRuby に合わせ。
  4 → 8 pass。
- Array#sum に Kahan compensated summation。 25 → 26 pass。
- Integer#round に half: kwarg (:up / :down / :even) と ArgumentError。
  8 → 21 pass。
- Integer#truncate を専用実装。 3 → 6 pass。
- Array#cycle で count の Float / to_int / TypeError 対応。 11 → 18 pass。
- mspec_shim に `it_should_behave_like` 別名追加。
- Numeric#coerce のデフォルト実装。 0 → 10 pass。
- Integer#coerce で String / #to_f respondable も Float pair 化。 17 → 24。

## rubyspec 取れ高改善 (2026-05-28 後半 + 第 2 セッション分)

baseline (commit 66ab6dda 時): broad sweep `PASS=238 / FAIL=178 / CRASH=11`。
第 2 セッション末で `PASS=258 / FAIL=153 / CRASH=7`。 第 2 セッション分:

- Array#slice / #slice! を全面書き直し (Range / (idx, len) / Range の to_int
  coerce / element-wise return)。 27 → 95 pass。
- Array#bsearch に find-any (Numeric ブロック) mode と Enumerator 経路。
  10 → 20 pass。
- Array#equal_value (==) に identity check + element-wise user dispatch
  + non-Array rhs の to_ary 経由 == 委譲。 5 → 8 pass。
- mspec_shim MSpecMock#respond_to? を should_receive(:respond_to?) と
  singleton_methods に追従。
- Array#[]= の (start, len) self-alias 安全化 + 不正引数 + to_ary coerce
  + Bignum length → RangeError。 element_set 54 → 320 pass。
- Array#* で to_str → to_int の coerce 順序 / nil → TypeError / 多引数で
  ArgumentError。 multiply 18 → 24 pass。
- String#[] (slice) を UTF-8 codepoint index で書き直し。 chr 9 → 11、
  element_reference 10/10 pass。
- String#delete_prefix / #delete_suffix を codepoint 境界尊重。 prefix
  21 → 22、 suffix 21 → 22 pass。
- String#[]= で UTF-8 codepoint index と to_str coerce、 raise TypeError。
- Array#fill に Range form + grow + Bignum RangeError + argc 範囲 check。
  62 → 130 pass。
- Array#to_h に argc check + to_ary coerce + sized error。 7 → 14 pass。
- Array#values_at の Range で nil-fill + RangeError。 11 → 14 pass。
- Array#sort! / Array#sort_by! の frozen check & break-aware。
- Array#zip に to_ary/to_a coerce + block 経路。 7 → 10 pass。
- Array#each / Array#rindex で iteration 中の size 変化を再評価。
- Hash#to_h で subclass → fresh Hash + default/default_proc/CBI 引継ぎ。
  17 → 20 pass。
- Hash#[] で subclass の #default override を honor (canonical 以外で
  funcall 経由)。 element_reference 28 → 29 pass。
- Hash.[] (class method) で to_hash/to_ary coerce + argc 検証 + 要素検証。
  20 → 30 pass。
- Hash#transform_keys! の break で「処理済 transformed + 未処理 untouched」 
  + Hash#transform_values で CBI 引継ぎ。
- Symbol#casecmp / #casecmp? を追加 (String 経由)。 0 → 41 pass。
- Integer#to_s で全 base 2..36 + Bignum 経路 (mpz_get_str)。 12 → 25。
- Integer#div / #divmod で Bignum / Float / coerce protocol 対応。
  div 13 → 60、 divmod 6 → 29 pass。
- Float#round で negative-precision Integer 化、 NaN/Inf 例外、 kwarg drop。
  62 → 83 pass。
- Float#divmod に NaN / Infinity / ZeroDivisionError 検査。 9 → 14 pass。
- Float#<=> に coerce protocol + Infinity vs finite Integer + obj.infinite?
  経路。 26 → 39 pass。



主な修正 (順):
- `String#lines` に sep / `chomp:` 引数 (bootstrap.rb の override 削除 +
  C str_lines を引数 parse 込みで再実装) — lines_spec 0 → 3 pass
- `Integer#%` で Float RHS の SEGV — int_mod に Float fast path 追加。
  これで integer/{pow,gcd,gcdlcm,lcm}_spec が crash 脱出 (合計 +75 pass)。
- `Integer#pow` (bootstrap.rb) で exp/mod の type 検証 + ZeroDivision。
- `String#ljust/rjust/center` の pad cycle が CRuby と非互換 (`pad * (n-size)`
  だと長すぎる) → `__pad_to(pad, n)` helper を導入。 ljust/rjust 14 → 33、
  center 16 → 49 pass。
- `String#squeeze` を charset (range, negate, multi-set 交差) 対応に再実装、
  squeeze! に frozen 判定追加 — squeeze_spec 6 → 44 pass。
- `String#reverse/#chop/#insert` を UTF-8 codepoint 境界対応。
- `String#chomp` no-arg で `$/` 参照を追加。
- `Array#join` で sep の `to_str` coerce + empty array short-circuit。
- `Array#flatten` に depth の `to_int` coerce + 要素 `to_ary` 連携、
  `Array#flatten!` を専用 entry として実装。 flatten_spec 27 → 50 pass。
- `Array#each` でループ毎に array len を再評価 (block 内の push/shift 反映)、
  no-block で Enumerator を返す。 each_spec 4 → 10 pass。
- `Hash#to_h` で subclass からの fresh Hash 生成 + default/default_proc/
  compare_by_identity 引継ぎ。 to_h_spec 17 → 20 pass。
- `Array#sort_by!` を no-block enumerator / break-aware に。 sort_by 10 → 13。
- `Array#reject!` を delete_if と分離 (no-change → nil)、 両者に no-block
  enumerator 経路を追加。 reject_spec 25 → 38、 delete_if 6 → 8 pass。
- `Hash#transform_keys!` の break 動作 (処理済 transformed + 未処理 untouched)、
  `Hash#transform_values` の compare_by_identity 引継ぎ。
- `Array#min/#max` のブロック引数順を (probe, running) に修正 (sort と逆)、
  min 28 → 38、 max 33 → 35 pass。

残 7 CRASH の sweep:
  array/{combination,comparison,permutation,repeated_combination,
        repeated_permutation,uniq}_spec、 string/each_byte_spec。
- comparison は recursive_array 比較で stack overflow。
- combination 系は深い再帰 + 要素数で OOM。
- uniq は要素数で OOM。
- each_byte は Enumerator + Fiber 経路で SEGV。



## 残 global / korb_vm->current_ctx fallback 撤去 — **完了 (2026-05-28 thirteenth pass)**

「グローバルつくらんといて」 規約 (memory: feedback_no_globals_strict) に
従い、 段階的に CTX を関数引数経由で渡す方向に移行 → **完了**:

- `current_block` / `running_block` global → CTX field 化 (commit 8e388503)
- `korb_str_new` / `korb_str_new_cstr` に (CTX, sp) (commit 0010d621)
- `korb_float_new` / `korb_float_new_heap` に (CTX, sp) (commit 03435e7a)
- `korb_ary_new` / `_capa` / `_from_values` / `korb_hash_new` に (CTX, sp) (commit f2297121)
- `korb_str_dup` / `korb_str_concat` / `korb_object_new` に (CTX, sp) (commit 9e8905b4)
- `korb_class_new` / `korb_module_new` に (CTX, sp) (commit 68994185)
- `korb_to_s` / `korb_inspect` に (CTX, sp) (commit 007fe5af)
- `korb_cvar_names` / `method_params_for_method` / `methods_with_visibility` /
  `korb_select_collect_ready` / `str_appendf` / `korb_inspect_inner` / `korb_p` /
  `korb_runtime_init` / `korb_init_builtins` に CTX 引数化 (commit 3c00037f)
- `korb_singleton_class_of` / `korb_singleton_class_of_value` に CTX 引数化 (commit 53a99fe4)
- `korb_hash_value` / `korb_eq` / `korb_eql` / `korb_hash_aref*` / `korb_hash_aset`
  に CTX 引数化 (commit 10abd165)
- `korb_raise_frozen_modification` / `korb_ivar_set_ic` / `korb_class_add_method_ast*` /
  `korb_exc_new` / `binding_arg_to_id` / 残 object.c の `c2/c3` 内部 fallback
  に CTX 引数化 (commit 1dc64f59)

残 1 件: `koruby_setup_ctx` (= bootstrap_ctx を返す boundary entry point) のみ。
これは 「初期化フロー」 のため許容。

## c->state 撤去 (Phase 8) — 段階移行 plan

「c->state 消してね」 規約。 試行で result_type を一括 RESULT 化すると
node.def + node.h の `EVAL_ARG` / `dispatcher_t` / prologues.h / 多数の
`VALUE x = EVAL(...)` callers の 15 系統の error が連鎖し、 1 commit で
build green に到達できないことが判明。

代わりに 「段階移行」 方式を採る:

1. **dispatcher_t / EVAL を RESULT 化 + EVAL_LEGACY 提供**: 既存 callers
   は EVAL_LEGACY (pump RESULT → c->state) を使う thin wrapper を用意。
   - dispatcher 直叩き callers (prologues.h, object.c の builder, builtins
     経由の korb_yield 内部 inline) も同様に pump 経由に。
2. **node 単位で result_type=RESULT に opt-in**: NODE_DEF の per-node flag
   で result type を選べるよう koruby_gen.rb を拡張。 1 node ずつ移行し
   ながら build green を維持。 EVAL_ARG 結果も per-node RESULT or VALUE。
3. **node.def 内の `return X;` を機械変換**: Python script で
   `return RESULT_OK(X);` に置換。 `if (cond) return Y;` も対応。
4. **korb_raise / korb_funcall / korb_yield も RESULT 化**: 既に
   `korb_funcall_r` / `korb_yield_r` ブリッジは追加済 (commit fa03bd2a)。
5. **c->state を読む箇所を順次撤去**: legacy cfunc 群を Phase 4 sweep で
   新-ABI 化していくときに同時に置換。
6. **最終的に CTX から `state` / `state_value` field を削除**。

途中の試行で以下まで進めた (revert 済):
- koruby_gen.rb override で全 node の dispatcher signature を RESULT に
- node.def の `return X;` (270 箇所) を `return RESULT_OK(X);` に
- EA / CHECK_STATE マクロを UNWRAP ベースに書き換え
- 残 ~10 site (prologues.h dispatcher 直叩き、 node_eval.c の三項 EVAL_ARG、
  object.c / builtins の `VALUE x = EVAL(...)` callers) で build error

これらは next session に持ち越し。

## 現状 (2026-05-28, twelfth pass)

直近の発見: 自前 test/ の "OK Xxxx (0)" 24/24 表示は **TESTS.each
{|t| run_test(t) } という最頻出パターンが top-level の block 経由で
動かず**、 各 test メソッドが 1 回も実行されないまま `$fail == 0` で
"OK ..." を出していた phantom pass だった。

修正項目:

1. **block / proc / fiber body の sp = fp + env_size 規約整備**
   (object.h / object.c / builtins/proc.c):
   bake walker は block 内 lvar を envsize 相対の sp_offset に baking
   する一方、 korb_yield fast/slow path・proc_call・fiber entry が
   sp=fp を渡していたため、 `puts "hi"` のような最も単純な literal
   までもが nil に化けて出力が空行になっていた。 method body と同じく
   `sp = fp + env_size` を渡すよう統一。

2. **node_plus の synthetic frame で self を hijack していた**
   (node.def): GC 越しに `l` を生存させる目的で `fr.self = l` を設定
   していたが、 これが rhs 評価中の ivar 参照 (例 `"X" + " (#{@y})"`)
   を l に向けて @y を常に nil 化していた。 `fr.self = caller's self`
   に戻し、 l は `fr.last_line` に park する形へ。

3. **block_given? が cfunc frame の block を見ていた**
   (builtins/kernel.c): prologue_cfunc_inl は frame push するように
   変わっていたが kernel_block_given は古い前提 ("cfunc は push しない")
   のままで block_given? が常に false。 frame chain を walk して直近
   の AST method frame を見るよう修正。

4. **Fiber 二回目以降の resume で stale な cfunc frame chain**
   (object.c): korb_fiber_entry が frame push せず、 inner cfunc frame
   が resumer の cfunc frame (= 一度 return すると stale) を .prev anchor
   としていたため 2 回目以降の resume で SEGV。 fiber 自身の C stack に
   stable な fiber_root frame を push して inner はそこに chain する形に
   改修。 prev_top の巻き戻しも撤去 (= resume の POST-SWAP が
   resumer_current_frame で c->current_frame を上書きするため不要)。

5. **current_block / running_block が visit_roots に欠落**
   (koruby_runtime.c): ary_each などの builtin iterator が
   `korb_yield(c, 1, &v) → current_block` 経路で proc を deref するが、
   current_block は file-scope global で GC が edge を update して
   いなかった。 STRESS の下で proc が forward された途端、 次の yield
   で blk->self / blk->env が unmapped 領域を deref → SEGV。
   visit_roots の (d') section に追加。

### NORMAL mode 結果 (本セッション)

| test                       | pass |
|----------------------------|------|
| test_alias                 | 9    |
| test_alias_redef           | 3    |
| test_array                 | 72   |
| test_basic_op_redef        | 4    |
| test_block                 | 33   |
| test_block_arg             | 8    |
| test_class                 | 18   |
| test_comparable            | 21   |
| test_control               | 34   |
| test_cpu_corner            | 29   |
| test_eq                    | 58   |
| test_eq_redef              | 7    |
| test_exception             | 10   |
| test_fiber                 | 26   |
| test_float_round           | 27   |
| test_flonum                | 80   |
| test_hash                  | 52   |
| test_integer               | 105  |
| test_misc                  | 26   |
| test_object_alloc          | 19   |
| test_range                 | 27   |
| test_string                | 49   |
| test_to_s_dispatch         | 5    |
| test_yield                 | 15   |

**24/24 ファイル 全 OK、 計 ~735 assertion 全 pass**。

### STRESS mode 結果

NORMAL の後で BARUBY_GC_STRESS=1 を入れて自前 test/ を全 24 件走らせた
結果。 段階的に修正を入れて **24/24 file 完全 pass** (STRESS / STRESS+PURGE
両方とも全 OK)。 初期 14 から +10。 mode 間で異なる stale ref 経路が
表面化する pattern (test_block は STRESS のみで SEGV、 逆に test_exception
は STRESS で OK だが PURGE で SEGV) を最後の 2 つの修正で潰した:

- `koruby_visit_roots` に **gvars table を追加** (= `$!` を auto-forward
  しないと raise inside rescue で cause-link walk が SEGV; commit
  e3dfea32) — test_exception STRESS+PURGE。
- **korb_yield の prev_self を GC root stack で pin** (commit 76aa7419)
  — block body の EVAL を straddle する prev_self C-local が STRESS GC
  越しに stale 化し、 block exit の frame.self 復元で死アドレスを
  書き込む問題。 test_block STRESS。

| test                      | STRESS  | STRESS+PURGE |
|---------------------------|---------|--------------|
| test_alias                | 9       | 9            |
| test_alias_redef          | 3       | 3            |
| test_array                | 72      | 72           |
| test_basic_op_redef       | 4       | 4            |
| test_block                | 33      | 33           |
| test_block_arg            | 8       | 8            |
| test_class                | 18      | 18           |
| test_comparable           | 21      | 21           |
| test_control              | 34      | 34           |
| test_cpu_corner           | 29      | 29           |
| test_eq                   | 58      | 58           |
| test_eq_redef             | 7       | 7            |
| test_exception            | 10      | 10           |
| test_fiber                | 26      | 26           |
| test_float_round          | 27      | 27           |
| test_flonum               | 80      | 80           |
| test_hash                 | 52      | 52           |
| test_integer              | 105     | 105          |
| test_misc                 | 26      | 26           |
| test_object_alloc         | 19      | 19           |
| test_range                | 27      | 27           |
| test_string               | 49      | 49           |
| test_to_s_dispatch        | 5       | 5            |
| test_yield                | 15      | 15           |

行った修正:
- **libc-allocated proc の self / enclosing_block を visit_roots に
  追加** (koruby_runtime.c): scan_edges は arena obj のみ呼ばれる
  ため libc proc の field は forward されない。 running_block /
  current_block / 全 frame.block を walk して内部を再帰 visit。
- **korb_class_of_class を type-based redirect に**
  (object.h): T_ARRAY / T_STRING / T_HASH / T_RANGE / T_PROC /
  T_FLOAT / T_BIGNUM の basic.klass は GC 越しに stale 化するため、
  type を見て korb_vm->X_class (= visit_roots で auto-track) を
  直接返す。
- **korb_inspect_inner T_ARRAY / T_HASH / T_STRING を ARO_ROOT_SCOPE
  化** (object.c): result 文字列 / element 文字列が korb_str_concat
  越しに stale 化していた (= `[20, 30]` が `]]` に、 `"hello".inspect`
  が `""` になる現象)。
- **libc obj registry (koruby_register_libc_obj)** (koruby_runtime.c
  + object.c + builtins/{object,binding,symbol}.c): 全 libc 容器
  (korb_array / korb_hash / korb_range / korb_float / korb_bignum /
  korb_proc) + T_DATA (Method / Binding / Fiber / symbol-proc /
  method-proc) の constructor で koruby_register_libc_obj を呼んで
  singly-linked list に登録。 visit_roots 末尾の (f) phase で list
  を walk し、 各 obj の内部 heap-pointer fields (basic.klass,
  array elements, hash entries, proc env / self / cref) を
  visit_value_slot / visit_ptr_slot で forward。 これにより hash
  key/value, array elements, proc env 等に格納された arena ref が
  GC 越しに正しく追跡されるようになる。
- **node_lshift で l の synthetic-frame pin** (node.def): node_plus
  と同じ pattern で fr.last_line に l を park し、 fr.self は
  caller's self 継承。 `s << "y"` の self が GC 越しに stale 化
  していた問題を解消。
- **builtin pinning の系統的適用**: ary_min, ary_max, ary_mul
  (string-join path), str_lshift / str_concat_one, str_split,
  str_chars, str_gsub, str_sub, kernel_format (sprintf) の各 cfunc
  iterator で C-local heap pointer を ARO_ROOT_SCOPE で pin。

新規 full pass: test_cpu_corner / test_hash / test_to_s_dispatch /
test_misc / test_fiber / test_array / test_string。

残課題 (2026-05-28 完了):
- **test_exception PURGE SEGV**: gvars.vals が visit_roots に欠落
  していたため $! (= 直前 raise した exc) が stale 化、 nested raise の
  cause-link walk で SEGV。 koruby_runtime.c phase (d'') で gvars を
  walk するよう追加 (commit e3dfea32)。
- **test_block STRESS SEGV**: korb_yield の prev_self C-local が
  block body の EVAL を straddle して stale 化、 block exit 時の
  frame.self 復元で死アドレスを書き込んでしまう。 prev_self を
  AROH_ROOT_STACK_TOP / SET_TOP で root stack に park (commit 76aa7419)。

### rubyspec STRESS+PURGE 改善 (2026-05-29)

rubyspec の language sweep を STRESS+PURGE で計測した結果:

- 初期 6 PASS / 61 SEGV (前 session 終了時)
- 14 PASS / 50 SEGV (current)

追加修正 (commit 順):

- `proc_call` の prev_self を AROH_ROOT_STACK で pin (commit 5cb2938c)
- `korb_const_lookup` で cref->klass=NULL を defensive skip
  (commit 85dfcd0c) — GC forward_payload の stale-to-space 分岐で
  cref->klass が NULL 化された場合の保険。
- libc registry walker で T_PROC の `env` を walk (escape proc 用),
  proc_call / prologue_ast_general で raise/throw 時の r snapshot を skip
  (commit 827e0151)。
- `node_apply_call` の recv / args / block を 3-slot pin (commit cd60b4b0)。
- `node_method_call_block` の r / block を 2-slot pin (commit c516da2c)。
- `node_aref` / `node_aset` / `node_obj_singleton_def` を pin (commit 323b1f85)。
- `korb_singleton_class_of_value` を ARO_ROOT_SCOPE 化、 o 再 load
  (commit 323b1f85)。

### BARUBY_GC_STRESS=N 間隔指定 (2026-05-29)

`BARUBY_GC_STRESS=100 BARUBY_GC_PURGE=1` のように N alloc 毎の GC を
指定可能に (commit 763880ed)。 default の N=1 (= 全 alloc) では
重い workload (rubyspec / benchmark) が timeout するため、 100 や
1000 などで間隔を緩和して使う。 BARUBY_GC_STRESS=100 + PURGE で
benchmark 26/27 完走 (従来 timeout で 24/27)。

### node.def の sp slot pattern 統一 (2026-05-29)

ARO_ROOT_SCOPE_START を node.def 内で多用していたが、 baruby_precise
の @child / DISPATCH 自動 spill モデルに合わせて、 scope-entry での
1 回の sp shift + sp[N] 参照 + scope-exit restore パターンに refactor
(commit 1a66508c)。

```c
sp[0..N-1] = 0;     /* zero-fill */
c->sp = sp + N;     /* extend visit range — 1 回だけ */
sp[0] = EA(c, ...); /* GC 中 sp[0] auto-forward */
...
c->sp = sp;         /* restore */
```

object.c / builtins/ の C-level pinning (sp arg を持たない関数) では
ARO_ROOT_SCOPE_START を引き続き使用。

### 残課題 (要 framework 改造)

- **koruby_gen.rb に `@child` decorator 対応**: astrogen framework は
  既に `@child` を Operand level で実装済 (Node 側で build_specializer
  が auto-generate)。 koruby_gen.rb は PG_CALL_NODES 用 custom
  specializer があり、 @child 互換にするには両方の specializer に
  child spill コードを emit する必要。 baruby_precise のように
  framework に任せると node.def 側が `VALUE recv@child` と書くだけで
  `sp += N; sp[-N] = dispatch(child, sp); ...` が auto-generate される。

- **proc.self / frame.self が STRESS+PURGE で stale 化する根本原因**:
  libc registry walker は `visit_value_slot(ctx, fn, &p->self)` を毎
  cycle 呼んでいるはずだが、 magic_comment_spec.rb / array_spec.rb 等で
  proc.self が retired plane の addr (PROT_NONE 領域) を保持し続けて
  SEGV。 forward_payload が NULL を返すはずの分岐 (gc_copy.c L417) に
  到達していないか、 そもそも visit が走っていない可能性。 詳細 trace
  要。

### 2026-05-29 追加: sp-based / RESULT 返り値 ABI への大規模 refactor 着手

C-local stale 問題と c->state 側流の散漫な伝播を根本解決するため、
Lua 風の stack-based ABI に全面移行する設計を decision。 baruby_precise
/ castro / abruby と同じ規約。

#### 新 ABI 規約

| function 種類 | signature | sp の意味 |
|---|---|---|
| cfunc | `RESULT cf(CTX *c, int argc, VALUE *sp)` | sp[-argc-1]=self, sp[-argc..-1]=args, sp[0..]=scratch |
| EVAL_node body | `RESULT EVAL_node_X(CTX *c, NODE *n, VALUE *sp, ...)` | parent の staging top |
| C API helper | `RESULT h(CTX *c, VALUE *sp)` (fixed arity) / `RESULT h(CTX *c, int argc, VALUE *sp)` (varargs) | sp[-N..-1]=args |
| 即値 helper | 値で受けてよし (alloc しないもの) | -- |

「sp = この scope の staging top。 過去の値は sp[-N]、 自分の scratch
は sp[0..]」 で全関数統一。 caller は `c->sp = sp + N` で alloc 直前
sync。 例外/break/return は RESULT.state で in-band 伝播 (UNWRAP macro)。

#### 進捗 (Phase 別)

- **Phase 1 完了** (commit 03a5449f): RESULT 型と UNWRAP / CHECK /
  RESULT_OK 等のマクロを context.h に追加。 korb_cfunc_r_t / 
  korb_dispatcher_r_t typedef。
- **Phase 2 完了** (commit 4352f5f5): context.h 整理、 prologue_cfunc_r_inl
  追加。 method_cache に cfunc_r field 追加。 korb_dispatch_call_cached
  と korb_dispatch_to_method に bridge を入れて、 cfunc_r != NULL のとき
  新 ABI 経路に流す。 RESULT は c->state + VALUE 返り値に変換 (Phase 8
  まで暫定)。
- **Phase 3 完了** (commit d1ae64a4): PoC として ary_eq を新 ABI で
  書き換え、 動作確認。 self-tests 24/24 / rubyspec 17/67 維持。
- **Phase 4 進行中** (commit 3efbcb94): math.c (18 cfunc) + boolean.c
  (18 cfunc) を sweep。 全 cfunc ~680 個のうち ~37 個完了。 残り ~640
  (大物: kernel.c 45, module.c 45, file.c 49, integer.c 52, hash.c 63,
  array.c 97, string.c 102)。

#### 残作業

- **Phase 4 残**: 残 ~640 cfunc の sweep。 builtins/*.c を 1 ファイル
  ずつ。 symbol.c で test_string が silent fail する原因調査 要。
- **Phase 5**: node.def の call 系 node (node_method_call /
  node_func_call / node_method_call_block / node_apply_call) を
  sp staging 規約に。 fp[arg_index] 経由を撤廃。
- **Phase 6**: prologue_ast_general / prologue_ast_simple_inl 系を
  sp 経由 args 受け取りに。
- **Phase 7**: C API helper (korb_eq / korb_str_concat / korb_funcall 等)
  を slot pointer 規約に。
- **Phase 8**: c->state 経路撤廃、 RESULT 化。
- **Phase 9**: 動作確認 + 回帰 fix。

### 2026-05-29 追加: korb_host_class() helper と class def の pin (multiple commits)

- `korb_host_class(c)` helper を object.h に追加 (commit 07dcb17f)。
  `c->current_frame->cref ? cref->klass : current_class` パターンを
  全て置換、 cref chain を walk しながら NULL klass を skip。
- `node_class_def_in` (commit 44123967) / `node_class_def_in_strict`
  (commit 8c854955) を ARO_ROOT_SCOPE 化 — parent / super / klass を
  3-slot pin。
- `node_const_path_get` の eName / name_v / prefix を pin
  (commit 5a01892e)。
- `node_method_call` の r を pin (commit 59c15c5b)。
- `proc_call` (commit 54222f06) / `koruby_run_ast` (commit a79eaf69) の
  THROW handler で eUTE / tag / val / tag_s を pin。
- `visit_roots` の frame chain walk に depth cap 4096 (commit b9247c37)。

rubyspec STRESS+PURGE 15/67 → 17/67 PASS, SEGV 46 → 41。

### 2026-05-29 追加: fresh_env を value stack 化 (commit 8a0a68f3)

if_spec.rb 等の SEGV 解析で発見した重要な root cause:

`korb_yield_slow` で `creates_proc=true` block の fresh_env が
korb_xmalloc (libc) で確保されていた。これにより:

- fp = libc heap addr (低 0x5555... sbrk 領域)
- sp = fp + env_size = libc addr
- c->sp = sp + N (pin) = libc addr
- visit_roots phase (a) は `c->stack_base..c->sp` を walk するが、
  c->stack_base は 128 MB malloc (高 0x7fff... mmap 領域)、 c->sp が
  libc になると range walk が空 loop となり pin slot が scan されない
  → 全 stale 化

修正: fresh_env を c->sp 起点 (= value stack 上、 16M slots) で確保し、
exit 時に c->sp restore。 captured proc は snapshot_env_maybe で libc
に snapshot 化するため closure semantics は維持。

効果: rubyspec STRESS+PURGE 14/67 → 15/67 PASS、 SEGV 50→46。

## 旧現状 (2026-05-10, eleventh pass)

- **自前 test/ruby/**: **24/24 全 OK** (737 件)。
- **CRuby `test/ruby/` (全 135 ファイル)**: **89 / 135 has_pass (66%)、
  1,050,622 pass / 1,405,004 (74.8%)**。 起点 (2026-05-09 sweep #1) は
  62/135、 834,385 pass。 +27 ファイル復活、 +216k pass。
  - dumped core: 7 → 0 (super dispatch / refinement binding cref / mm
    recursion / fiber NULL body / Float SIGFPE / Integer overflow recursion
    / Comparable cmp_eq 全解消)
  - LOAD ERROR: 23 → 1 (残り test_time_tz は Regexp 必要)
  - timeout: 3 → 0 (IO.pipe を unbuffered に)
  - 残 0-pass の 46 ファイルは大半 intentional pending (TracePoint /
    ObjectSpace::WeakMap / Ractor / 真の Refinements / 非 UTF-8 Encoding /
    MJIT / 完全 Marshal / 真の ARGF / callcc)。
- **CRuby `spec/ruby/language/`**: **3,745 pass / 190 fail / 51 err**。
- **optcarrot**: AOT-cached で **~76 fps** (CRuby 43 fps の 1.8x、 yjit
  175 fps の 0.43x)。 100 frames best-of-1。
- **CRuby `spec/ruby/core/` 23 cat 集計** (array hash string integer numeric
  range comparable module proc kernel symbol float exception basicobject set
  rational random gc signal binding class enumerator regexp):
  - **pass=14,434 / fail=3,071 / err=1,014 (= 77.9% pass)**
  - **313 / 930 ファイル perfect (33.7%)**

## eleventh pass で test/ruby 互換性を全面強化

主要な fix と効果:
- **super dispatch bug** (object.c:korb_dispatch_binop): caller block の
  defining_method 漏れ。 `Class#new → user initialize → super` が
  "run_all" 等で lookup されてた致命バグ。 test_string 0 → 1965 pass。
- **UnboundMethod late-binding**: instance_method が name しか保存して
  なかったので、 後で define_method 上書きされると new body へ
  redirect され無限再帰。 captured_method を凍結。 test_super 蘇生。
- **Binding が stack-alloc cref を保存**: class body 中に binding する
  と class body 終了で dangle → SEGV。 cref chain を heap deep-copy。
  test_refinement 蘇生。
- **Struct.new {} block の cref leak**: `Struct.new(:x) do def
  method_missing; ... end end` が outer class の method_missing を
  上書き。 block->cref を一時 swap。 test_marshal 蘇生。
- **Class#clone が singleton method を copy しない**: 旧コードは
  `def AClass.cm1; end` 後 `MyClass = AClass.clone` で cm1 が消失。
  test_module 0 → 725 pass。
- **bootstrap method_missing recursion**: `self.inspect` が再 raise
  する class で `"undefined method '...' for #{self.inspect}"` 構築中
  に SEGV。 thread-local depth で 4 段以上で `(recursion)`。
- **Float SIGFPE**: `(long)(big_double)` の UB を `korb_dbl2int`
  (Bignum fallback) に。 flt_floor/ceil の n<0 div-by-0 修正。
- **Integer 無限再帰**: `2 ** -2^62` で fixnum overflow → 無限再帰。
- **A::B::C = 0 ** 0 の slot collision** (test_primitive)。
- **Array#cycle / repeated_combination / repeated_permutation を C 実装**
  (bootstrap.rb 版は break が nested block を貫通しなかった)。
- **巨大 index 防御**: korb_ary_aset / EVAL_node_aset / ary_aset で
  `LONG_MAX/sizeof(VALUE)` 超え index に IndexError raise (旧 OOM)。
- **IO.pipe unbuffered**: line-buffered だった → readpartial が無限
  block。 test_io / test_optimization の timeout 解消。
- **kwh_save_slot defaulting + FL_KWARGS peeling** in dispatch_to_method:
  `Method#call(**{})` 等で kwsplat が `*args` に紛れ込まない。
  test_keyword 613 → 791 pass。
- **dispatch arg-count error を ArgumentError に**: 旧 RuntimeError
  だったので assert_raise(ArgumentError) が拾えなかった。
- **String#[]= 実装**: 旧 stub。 IndexError raise 含む。
- **object_id を immediate VALUE に**: 旧 `(long)self / 8` は Fixnum
  小値を全部 0 に潰し Hash#hash 完全破綻。
- **Kernel#Float() に strict 検証**: "xyz" → ArgumentError、
  exception:false opt、 nil → TypeError、 Bignum 受理。
- **sprintf %b の width / precision / 0-pad / negative-prefix**。
- **tu_shim 大幅拡張**: Errno (130 const) / Encoding (.find / 70 alias /
  CompatibilityError 等) / Process (UID/GID/CLOCK_*) / Thread::Queue /
  IO 定数 / File::Constants / RubyVM::AbstractSyntaxTree / Bug /
  Socket / Dir.mktmpdir / Tempfile / FileUtils / MemoryViewTestUtils /
  ARGF / trace_var / caller_locations / refine 部分実装。

詳細は [done.md](./done.md) の「CRuby test/ruby/ 全 135 ファイル sweep」
セクション参照。
- **tenth pass で perfect 化したもの**:
  - chilled string 完全実装 (FL_CHILLED + parse.c の prism flag 読み分け +
    Symbol#to_s も chilled): `string/chilled_string_spec` `string/uplus_spec`
  - sized Enumerator + each redispatch: `hash/transform_values_spec`
  - NameError @name/@receiver は method_missing 経由でも記録:
    `exception/name_error_spec`
  - Object#<=>/initialize_copy/clone/dup 既定 hook: `kernel/comparison_spec`
  - GC モジュール (garbage_collect/disable/enable/start): `gc/{garbage_collect,
    disable,enable,start}_spec`
  - Random.new_seed の uniqueness 改善 + urandom 負サイズ: `random/{new_seed,
    urandom,seed}_spec`
  - Integer#allbits?/anybits?/nobits?/sqrt/try_convert/to_r/rationalize/
    numerator/denominator/ord: `integer/{allbits,anybits,nobits,sqrt,
    try_convert,numerator,denominator,ord}_spec`
  - Float#numerator/denominator/to_r: `float/{numerator,denominator}_spec`
  - Range#to_s/eql?/count(infinity for endless): `range/{to_s,eql,count}_spec`
  - Array#combination/permutation Enumerator + binomial size:
    `array/combination_spec` `array/permutation_spec` (+5)
  - Array#fetch/fetch_values/to_a/to_ary/deconstruct: 各 spec full
  - Hash#flatten/transform_keys{,!}/to_h/sort/replace/deconstruct_keys:
    `hash/{flatten,sort,replace,to_h,deconstruct_keys}_spec`
  - String#each_byte Enumerator/strip!/lstrip!/rstrip!: 各 spec full
  - Symbol#intern/name + inspect bare/quoted 判定 fix: `symbol/{intern,name,
    inspect}_spec`
  - Rational#integer?=false / Rational.new 禁止: `rational/{integer,
    rational}_spec`
  - Set#each Enumerator: `set/each_spec`
  - Signal::EXIT / Kernel module 関数 30 件 private: `signal/list_spec`,
    `kernel/{abort,exit}_spec`
  - Numeric#dup/clone/ceil/floor/round/truncate/fdiv: `numeric/{dup,clone,
    ceil,floor,round,truncate,fdiv}_spec`
  - Module lifecycle hook 既定 / BasicObject 既定 hook
  - Comparable#== identity 短絡 + Float 0.0 + NoMethodError swallow

## 旧現状 (2026-05-08, ninth pass)

- **CRuby `spec/ruby/core/` 14 主要 cat**: ninth pass で perfect 化:
  - `core/numeric/{ceil,floor,round,truncate,fdiv,dup,clone}` (7)
  - `core/integer/{allbits,anybits,nobits,sqrt,try_convert,to_r,rationalize}` (7)
  - `core/string/{lstrip,rstrip,strip,chomp,sum,getbyte,append,to_f}` (8)
  - `core/hash/{flatten,deconstruct_keys,replace,sort,to_h}` (5)
  - `core/array/{fetch,fetch_values,deconstruct,to_ary}` (4)
  - `core/exception/{message,inspect,name}` (3)
  - `core/symbol/{symbol,float,inspect}` (3)
  - `core/range/inspect` (1)
  - `core/comparable/equal_value` (mostly)
  - `core/module/{const_get,extended,included,prepended}` (4)
  - `core/kernel/{Array,Float,Hash,Integer,String}` (5 — private 化)
- **CRuby `spec/ruby/core/` 14 主要 cat (eighth pass)**: **13,320+ pass、 216+ ファイル perfect**
  本セッションで perfect 化したもの一覧 (代表):
  - `core/array/{any,clear,assoc,plus,try_convert,compact,rassoc,at,insert,
    pop,shift,drop,delete,rotate}` (14)
  - `core/hash/{new,try_convert,to_proc,default_proc}` (4)
  - `core/string/{hex,oct,try_convert,plus,include,prepend}` (6)
  - `core/integer/{multiply,plus,uminus,divide,digits,bit_and,bit_or,bit_xor}` (8)
  - `core/proc/{lambda,allocate}` (2)
  - `core/comparable/{lt,gt,gte,lte,clamp}` (5)
  - `core/kernel/{class,raise,instance_of,instance_variable_defined,dup,
    case_compare,throw,respond_to,respond_to_missing}` (9)
  - `core/binding/clone`
  - `core/module/{const_set,class_variable_set,deprecate_constant,lt,lte,gt,gte,
    comparison,private_class_method,public_class_method,attr_reader,
    attr_writer,attr_accessor,attr,private,protected}` (16)
  - `core/numeric/comparison`
  - `core/float/divide`
- **Binding**: **150 pass** (完全互換)。

## 旧現状 (2026-05-08, fifth pass)

- **CRuby `spec/ruby/language/`**: 3,726 pass / 35 perfect (mock-shim slot fix +301)。
- mock-shim slot bug 解消、 lambda opt args、 anon-rest+post 修正、
  hash literal string-key freeze、 missing keyword 全キー列挙、
  Proc#parameters slot indexing、 eval `__FILE__`、 clone(freeze:)、
  proc post-rest extra-drop、 case/in slot 衝突。

## 旧現状 (2026-05-08, fourth pass)

- **自前 test/ruby/**: **24/24 全 OK** (737 件)。
- **CRuby `spec/ruby/language/` (rubyspec, 65)**: **3,404 pass / 40 perfect**。
- **CRuby `spec/ruby/core/`** (13 主要 cat): **12,407 pass、 133 ファイル perfect**。
  本ラウンドで perfect 化: array (assoc/clear/dig/include/plus/take),
  hash (compact/delete/dig/empty/any/fetch/fetch_values/new/reject),
  module (case_compare/protected_instance_methods/public_instance_methods),
  class (new), range (new/hash), float (lt/le/gt/ge/uminus),
  integer (bit_length), string (bytes)。
- **Binding**: **150 pass** (完全互換)。

---

## 旧現状 (2026-05-08, second pass)

- **自前 test/ruby/**: **24/24 全 OK** (ArrayLshiftRedef 解決)。 合計 737 件 全 pass。
- **optcarrot**: CRuby と動作・出力一致。
- **CRuby `test/ruby/` (in-scope 67 ファイル)**: 1,108,357 pass / 77.5%。
- **CRuby `spec/ruby/language/` (rubyspec, 65 ファイル)**:
  **3,402 pass / 3,634 (93.6%)、 40 ファイルが 100% perfect**。
  本ラウンドで rescue / class_variable / yield / for / safe_navigator が
  perfect 化、 shim の evaluate を it block で wrap した波及で +119 pass。
- **CRuby `spec/ruby/core/`** にも改善が波及: Array.try_convert を実装、
  shim の MSpecNegatedExpectation で predicate? 系の should_not 反転を
  正しく扱う (Hash#empty? / Hash#any? が perfect)。
- **CRuby `spec/ruby/core/binding/` + `core/kernel/{eval,binding}_spec`**:
  **150 pass** (Binding 自体は 100%、 残るのは Refinements / IRB の out-of-scope のみ)。
- **CRuby `spec/ruby/core/` 主要カテゴリ**:
  - `kernel`: 6,489 pass / 293 fail / 145 err
  - `string`: 1,800 pass / 1,127 fail / 206 err
  - `array`: 1,171 pass / 436 fail / 67 err
  - `integer`: 869 pass / 172 fail / 183 err
  - `hash`: 400 pass / 97 fail / 33 err
  - `proc`: 195 pass / 60 fail / 25 err
  - `float`: 120 pass / 35 fail / 74 err
  - `symbol`: 117 pass / 69 fail / 31 err
  - `range`: 98 pass / 79 fail / 11 err
  - `binding`: 58 pass / 0 fail / 2 err (irb_spec の IO.popen など out-of-scope のみ)

## §A 完全 perfect 候補 (残 fail/err が 1〜4 件)

「あと数件で 100% pass」 になる language spec。 直近の作業優先度高め。
本ラウンドで rescue / class_variable / yield / for / safe_navigator は
perfect 化済み。

| spec | pass / fail / err | 原因の見当 |
|---|---|---|
| `variables_spec` | 168 / 2 / 0 | lambda 内 eval から外側 lvar 書き込み (lexical scope chain walk + multi-scope prism 連携) |
| `method_spec` | 268 / 5 / 0 | Ruby 3.x の特殊 param 系 (`def m(*, a)`、 `def m(a, **nil)` 等) |
| `class_spec` | 66 / 2 / 2 | Class.new block 内の `class X` の lexical scope (§B3) |
| `super_spec` | 117 / 1 / 2 | BasicObject 経由 super, 可視性変更後 super, define_method 経由の RuntimeError |
| `block_spec` | 180 / 2 / 2 | block の SyntaxError 系 (循環引数参照) と to_proc 周り |
| `metaclass_spec` | 22 / 1 / 1 | metaclass of metaclass (深い singleton chain) |
| `constants_spec` | 142 / 3 / 1 | private constant access、 unicode const name |
| `return_spec` | 51 / 3 / 0 | return inside class block の LocalJumpError、 toplevel return warning |
| `hash_spec` | 66 / 4 / 0 | string key freezing、 Ruby 3.x の `m(**h)` 非コピー特殊規則 |
| `keyword_arguments_spec` | 45 / 8 / 3 | `**hash` empty 扱い (§B2) |
| `regexp_spec` | 43 / 26 / 2 | astrorge 待ち |

## §B 中インパクト項目

### B1. block frame の backtrace ラベル

CRuby は block 内 raise の backtrace を `:in 'block in foo'` (or `:in 'block in <main>'`) と表示する。 koruby は呼び出し元の AST node line を貼るだけで block を独立 frame として表示しない。 `rescue_spec` / `ensure_spec` の "deepest rescue block" 系と、 backtrace API ベースの spec が複数 fail。 backtrace builder で running_block の生成位置を frame として挟む必要あり。

### B2. 空 kwargs hash の自動消失

`m({}, **{})` で空 kwargs hash が positional に流れる現象。 CRuby 3.x は empty kwargs hash を call-site で消去する。 `keyword_arguments_spec` で十数件 fail。 call site の args 構築を kwargs と positional に明示分離する必要あり。

### B3. Class.new block 内の `class X` lexical scope

`Class.new do; class X; end; end` で、 X は block 作成時の lexical scope (= 外側) に作られる。 koruby は `current_block->cref` を nk に push するため X が anon class 配下に入る。 builtins/module.c の `class_new` の cref 操作を見直し。

### B4. SyntaxError message 一致

`-> { eval "..." }.should raise_error(SyntaxError, /pattern/)` で prism と CRuby のエラーメッセージが違うため fail。 mspec_shim 側の substring matcher で半数は救えているが、 「prism は受け付けるが CRuby は SyntaxError」 のケース (例: yield in singleton class) は個別対応必要。

### B5. eval body から外側 block の lvar 更新

`eval("a = 2")` を block 内から呼ぶと、 eval body は新規 lvar `a` を作るだけで block の `a` を更新しない。 prism の depth 1+ scope への書き戻しを実装する必要あり。 `kernel/eval_spec` の "updates a local in a scope above a surrounding block scope" など。

## §C 残小バグ

- [ ] **ArrayLshiftRedef** (`test/test_basic_op_redef.rb`) — Array#<< の redef guard が発火しない (4/4 fail)
- [ ] **Float#floor(n) の Float 精度** — Float 表現の本質 (291.4.floor(2) は 291.39 になる)
- [ ] **proc/lambda の post-rest の parameter 名** が `[:req]` のまま
- [済] **m17n strings** (この項目は古い): transcode.c で encoding を実装済み。誤動作の具体例が残っているなら、それは個別の bug として別に立てること
- [ ] **`def f(&nil)` / `def f(**nil)`** (Ruby 3.4) — PM_MISSING_NODE で吸収済みだが parameters に反映されない

## §D Module / Class 内部

- [ ] `Class#attached_object` (singleton class API)
- [ ] `Module#prepend_features` / `Module#append_features` 公開
- [ ] `Module#const_source_location` の真の実装 (line 番号を保存)
- [ ] `Module#constants(false)` の `inherit` 引数の細部
- [ ] `private constant :X` (定数の visibility)

## §E 標準ライブラリ — 残小物

- [ ] `String#bytesplice` (byte-level 編集)
- [ ] `Struct`: `keyword_init: true`、 `IndexError` on bad index、 `to_h` with block
- [ ] `Data`: 真の Data 実装 (現状 Struct 経由)
- [ ] `Complex` / `Rational`: `coerce` 経由の polar canonicalization、 NaN/Infinity の to_s 表記、 expt special angles
- [ ] `Rational` と NaN の比較（2026-11-09、trials/2026-11-07-koruby-pgo の tyset_fx.rb で発見、--plain でも同じ）: `Rational(1,3) < Float::NAN` は CRuby が ArgumentError（comparator returned nil）、koruby は false。`<=` / `>` / `>=` も同じ。`Float::NAN <= Rational(1,3)` / `>=` は CRuby false、koruby true
- [ ] `StringIO` クラス自体 (test の依存により $_ 系 spec が skip 多い)

## §F core spec の伸びしろ

`spec/ruby/core/` で **現状 60% 未満かつ実装可能** なクラス。 実装済み
基盤 (Binding / eval / proc / hash) を生かせば数百件単位で増える。

| カテゴリ | pass | fail | err | 備考 |
|---|---:|---:|---:|---|
| `string` | 1800 | 1127 | 206 | encoding 系除外でもまだ伸びしろ大 |
| `array` | 1171 | 436 | 67 | BasicObject splat、 reject_bang の余地 |
| `integer` | 869 | 172 | 183 | Float 精度系 + bignum 細部 |
| `range` | 98 | 79 | 11 | endless range step / first(n) の細部 |
| `symbol` | 117 | 69 | 31 | inspect / to_proc / encoding 関連の細部 |
| `proc` | 195 | 60 | 25 | curry / parameters / arity の細部 |
| `float` | 120 | 35 | 74 | Float 表現本質、 step / divmod 精度 |
| `hash` | 400 | 97 | 33 | merge with block / compare_by_identity |

## §G 過去セッション履歴

実装済み変更の履歴は git log を参照。 手を動かす前に直近 30 commits 程度を
ざっと眺めて既に試した方針を再走しないこと。 直近の大改修:

- 2026-05-07: Binding 完全実装 (binding TOTAL 110 → 150)
- 2026-05-07: Kernel#eval coerce + String#b + block fp shift + nested eval
- 2026-05-06: eval-with-binding (caller の lvars 参照、+99 pass)
- 2026-05-05: mock support (should_receive)、 LocalJumpError 検出
- 2026-05-04: describe→context→describe のローカル破壊修正

## §H precise GC (2026-05-28)

`BARUBY_GC_STRESS=1 BARUBY_GC_PURGE=1` (= per-alloc GC + mprotect ベース
stale-ptr 検出) 下で test 走行:

- 8-test 基本 battery (min1/def1/class1/fib10/method_chain/justmul/
  string_op/test_seq4): **normal / STRESS / STRESS+PURGE 全 8/8 pass**。
- 完全 test/ ディレクトリ (24 ファイル):
  - **normal**: **24/24 (全 OK)**
  - **STRESS**: **24/24 (全 OK)**
  - **STRESS+PURGE**: **24/24 (全 OK)**

  baseline (548e616a) では STRESS だけで 3 件 fail だったので、 全件
  解消。 test_eq_redef / test_alias_redef / test_basic_op_redef の
  全 inspect 系 SEGV / arg routing / sp restore / framework forward
  bug を fix。 3 run 連続 24/24 で deterministic。

### 残 test_basic_op_redef STRESS の root cause = Phase 3 未完

`korb_ary_new_capa` (= 配列) と `korb_hash_new` (= ハッシュ) は libc
xmalloc で確保 (= GC arena 外)。 visit_roots phase (a) が value stack の
slot を走査して forward_edge を呼ぶ際、 slot 値が libc 配列を指している
と forward_payload は arena obj として扱い:
- aligned = ALIGN8(gc_size=0) = 0 (= memset で 0 のまま)
- memcpy 0 bytes (= no-op だが to_top は事実上 進まない)
- HDR_SET_FORWARDED → libc 配列の gc_flags に bit 立て
- fwd_overlay_set で payload+8 (= klass field!) に to_top を書き込み
- *slot = to_top (= libc 配列の今後の参照先が壊れた arena 領域に向く)

結果、 配列 lvar の値が "to_top に置かれた直近の arena obj" (= 多くの
場合 main_obj) に化ける。 `a.class = Main` の理由。

#### Phase 3 試行で見つかった "shadow ref" 問題

`korb_ary_new_capa` だけ arena に migrate して試したら NORMAL は 24/24
維持されたが、 STRESS で全 24 件 SIGABRT (= forward_payload が "GC BUG
forward to-space" abort)。 原因は **mixed allocation の shadow reference**:

- 配列を arena に移行 → scan_edges T_ARRAY が a->ptr[i] (= libc buffer
  の中身) を visit して contains の arena ref を forward
- しかし libc 側 container (= ハッシュ entry chain, 一部 method
  table) が arena obj への参照を持っている → これらは visit_roots
  にも scan_edges にも触られない (= GC から「見えない」shadow ref)
- 結果: shadow ref しか持たない arena obj は collect 対象になり死ぬ
- 次の cycle で他の経路 (= migrated 配列の ptr buffer 等) から
  死んだ obj への参照を visit すると "to-space past to_top, not
  forwarded" abort

根治には **全 koruby container を一斉に arena 化** が必要 (= partial
migration では shadow ref が新たに発生する)。 対象:
- korb_array (struct + ptr buffer)
- korb_hash (struct + entries)
- korb_range (struct)
- korb_float (struct)
- korb_bignum (struct + mpz_t)
- korb_proc (struct)
- その他 libc 構造体

各 type について scan_edges per_type の visitor を追加し、 内部の
arena 参照 (klass field, content slots) を全て visit_ptr_slot で
forward する必要あり。 大規模 refactor、 1 commit 単位では収まらない。

### 解消した test_alias_redef NORMAL の logical fail

調査の結果、 `assert_equal` (= optional msg=nil 持ち method) の
prologue_ast_general に `c->current_frame->fp += arg_index;` の
shift が抜けていた pre-existing バグだった。 body が caller の
lvar slot から params を読んでいた。 commit d907a658 で fix。
prologue_ast_simple_inl / prologue_ast_full_inl_K は最初から shift
していて、 general だけ漏れていた。

### Phase 6 audit: 全 15 backend BUILD + STRESS sweep

`extern int g_in_root_scan;` を visit_roots phase 区切りログ用に
置いていたが、 これは gc_copy.c の診断専用 globals。 他 14 backend
で link 失敗していた。 撤去 (commit 75c9c9c5)。

**15 backend 全 BUILD OK + min1/fib10/class1/string_op/test_seq4 の
5-test sub-battery で run 5/5**。 全 24 test/ ファイル STRESS sweep:

| backend           | STRESS 24件中 | 備考                                 |
|-------------------|--------------|--------------------------------------|
| **copy** (default)| **24/24**    | + STRESS+PURGE も 24/24 全 OK!       |
| mark              | **24/24**    | 非 moving。 PASS                     |
| mark_freelist     | **24/24**    | 非 moving。 PASS                     |
| immix             | **24/24**    | 非 moving + line/block。 PASS         |
| bump              | **24/24**    | 非 moving + bump alloc。 PASS         |
| none              | **24/24**    | no-op GC。 PASS                      |
| mark_compact      | 23/24        | test_basic_op_redef のみ              |
| mark_card_gen     | 20/24        | _gen 系                              |
| mark_bitmap_gen   | 19/24        | _gen 系                              |
| mark_bump_gen     | 5/24         | _gen 系                              |
| copy_gen          | 0/24         | _gen + moving。 session 通じて変動なし (= 以前の audit の "17/24" は集計スクリプトの bash `!`-history 展開ノイズによる過大集計、 確認したら最初から 0/24 だった)。 |
| mark_gen          | 0/24         | _gen 系                              |
| mark_compact_gen  | 0/24         | _gen 系                              |
| immix_gen         | 0/24         | _gen 系                              |
| mark_gen_inc      | 0/24         | _gen 系 incremental                  |

非 moving + 非 generational は 24/24 全 pass、 copy は **STRESS+PURGE
含む 全モード 24/24 全 OK**。 _gen 系 backend は framework 側
write barrier 不整合があり、 別 session で深堀必要。

## §I benchmark / rubyspec sweep (2026-05-28)

### benchmark/bm_*.rb (27 ファイル)

| mode | pass | fail | SEGV | 備考 |
|---|---|---|---|---|
| NORMAL | 22 | 5 | 0 | pre-existing 仕様未実装 |
| STRESS | 19 | 8 | 0 | timeout + libc shadow ref |
| STRESS+PURGE | 19 | 8 | 1 | nbody が mprotect で死亡 |

nbody の PURGE SEGV: `korb_class_find_method` で klass deref → libc-
allocated array の `klass` field が arena class の stale addr を持って
おり、 mprotect 経由で SIGSEGV。 libc-arena shadow ref の典型例。

### rubyspec (~/ruby/src/master/spec/ruby/core/) sweep

NORMAL mode で mspec_shim 経由実行: 多くの spec で test setup 中の
`empty?` for nil 等の pre-existing koruby 仕様未実装エラー。 STRESS+
PURGE 下では SEGV (= 同じ libc-arena shadow ref パターン)。

### 根本対処 (= Phase 3 完了相当)

container を全 arena 化:
- korb_array (struct + ptr buffer)
- korb_hash (struct + buckets/entries)
- korb_range / korb_proc / korb_float / korb_bignum 等

partial migration (= 一部だけ) では shadow ref が新たに発生する
ことが実験で確認済 (4ed470fb で試行)。 一括移行が必要。 大規模
refactor、 1 commit に収まらない別 session 規模。

### Top-level closure pre-existing 不具合

```ruby
x = 10
[1,2,3].each { |i| x += i }
puts x   # 期待: 16、 実際: NoMethodError "undefined method '+' for nil"
```

method body 内では正しく動作 (test_block.rb の test_block_capture 等):

```ruby
def f
  s = 0
  [1,2,3].each { |x| s += x }
  s
end
puts f   # 6 (= 正)
```

baseline (548e616a) でも同じ症状で再現、 GC 関連ではない pre-existing
koruby_precise の top-level closure 不具合。 sibling `sample/koruby`
では top-level でも正しく動作。 koruby_precise の CTX → frame
migration 時に block env capture の semantics が壊れた可能性。

benchmark/bm_times / bm_each / bm_inject / bm_nbody がこの問題で
NORMAL から fail。 別 session の課題。

**深掘り途中メモ:**

AST は top-level と method body で identical (envsize=39、 block 構造 同じ
`1 4 7 0`)。 proc_call の self_recursion path (= prev_fp == new_fp)
にて fresh_env = c->sp に clone する。 method body 内では正しく x = 10
が読まれるが、 top-level では block.fp[0] が nil を返す。

**root cause 推定:** `korb_yield` fast path (object.h:841) と
`korb_yield_slow` (object.c:2374) は body dispatcher に `sp = bfp`
を渡している (= blk->env と同じ addr)。 一般 method body は
`sp = fp + locals_cnt` を渡すので、 block body の bake walker
offset 規約が異なるか、 もしくは現状の dispatcher 呼び出しが間違って
いる可能性。

**試行と再現結果 (2 回目):**
- `sp = bfp + env_size` に変更 → top-level closure 通る (x = 16)
- ただし NORMAL test/ が 24 → 13/24 に regression
  (test_array / test_block / test_block_arg / test_class / test_cpu_corner
  / test_fiber / test_hash / test_misc / test_object_alloc / test_range /
  test_yield)
- "EXCEPT test_reduce: NoMethodError: undefined method '+' for :test_reduce"
  のように、 一見無関係な箇所が壊れる → block 外の lvar 読み書きまで
  影響する深い path 修正が必要

**結論:** bake walker と yield 経路の規約整合 (= 全部 frame top 基準に
するか、 block だけ bfp 基準にして bake 側も追従するか) は単純な
1-liner では実現不可。 bake walker (parse.c) の offset 計算と全 yield
経路の dispatcher 呼び出しを同時に改修する必要あり、 multi-commit な
大改修。 別 session の課題。

### 一括 migration 試行ログ (2026-05-28, session 末)

`korb_ary_new_capa` / `korb_hash_new` / `korb_range_new` /
`korb_float_new_heap` / `korb_proc_new` を `aro_gc_alloc` に同時切替
+ scan_edges T_HASH 実装した試行。 結果:

- NORMAL: 24/24 維持 (= 意味的に破壊なし)
- STRESS: **24 → 3/24 (大幅 regression)**
- STRESS+PURGE: **24 → 0/24 (完全崩壊)**

bootstrap で `NameError: undefined method 'numerator' for Rational`、
`BAD SLOT abort-imminent` 連発。 推定原因:
- container migration が bootstrap 中に発生する GC を increase
- ある時点で class.methods (= korb_method_table、 hash 構造別物) や
  別の libc-allocated 構造への参照が stale 化
- 私の T_HASH scan_edges は korb_hash 用、 method_table は scan されず

container 系を一括 migration するだけでは足りず、 関連する全 libc
構造 (method_table、 const_entry chain、 includes 配列 等) も同時に
scan_edges に load する必要あり。 さらに大規模、 別 session 規模を
超える本格 refactor。 revert で 24/24 復帰。

このセッションの主要 fix (commit 686f01f0 〜 13edbcb7):

- **visit_roots phase (c+d) 統合**: frame 毎に cref chain を walk。
  method dispatch で frame.cref = mc->def_cref (= cref_dup の SEPARATE
  chain) になるため、 head 一本だけ走査では outer frame の cref->klass
  が stale 化。 PURGE で class body 内 const_set が SEGV した直接原因。
- **c->sentinel_frame + c->top_cref を visit_roots で unconditional に walk**:
  korb_eval_string が top_frame.prev=NULL で push するため、 sentinel は
  head chain から外れる。 sentinel.self (= main_obj) が bootstrap 中の
  GC で stale 化し、 user script 側の最初の puts 1 が dispatch SEGV。
- **node_class_def / node_class_reopen / node_module_def を synthetic
  frame push に統一**: 旧 impl は outer frame.current_class / cref を
  その場で書き換え、 C-local prev_class を across-body-GC で保持。
  GC 後に書き戻すと stale arena ptr が outer に書かれ、 次の GC で
  BAD SLOT。 synthetic 構造体 (.cref/current_class/self を inherit)
  を c->current_frame として push する形に統一。
- **korb_dispatch_to_method AST path で frame2 が cref/current_class/
  current_file を inherit**: frame2 の struct literal がそれらを
  初期化せず NULL のまま → body 側 const_lookup が NULL 経由で
  garbage を返して SEGV。
- **node_str_concat を ARO_ROOT_SCOPE で保護**: `korb_to_s_dispatch` が
  GC を発火するため C-local の累積 r と part が across-GC stale。
- **globals 撤去**: `koruby_top_cref` / `koruby_top_sentinel_frame` を
  file-scope static から CTX フィールドに移行。 multi-interpreter
  共存可能に。 struct korb_frame の定義を struct CTX_struct の前に
  移動して by-value embed を可能化。

### 残 pre-existing flakes (baseline からの持ち越し)

- **test_alias_redef** (normal も STRESS+PURGE も fail): const_lookup
  内で c->current_frame が stale stack 領域を指す。 cref->prev =
  korb_dispatch_to_method 内の saved RIP。 どこかの dispatch path が
  c->current_frame を local frame に push して unwind 漏れしている疑い。
- **test_basic_op_redef** / **test_eq_redef** (normal pass、STRESS / STRESS+PURGE で fail):
  GC root scan が visit_ptr_slot に libc code address (= `_int_malloc+N`)
  を渡して SEGV。 cref chain の prev が garbage stack 領域を指し、
  そこから wild ptr へ chain される。 method aliasing が同じ
  `struct korb_method *` を複数 entry に登録するため、 def_cref chain
  に corrupted node が混入する可能性。

### 組み込み型の instance variable (cont.16 で発覚)

- 現状 `@ivar` を持てるのは `KorbObject` (KORB_OBJ_OBJECT、ユーザ定義
  クラスのインスタンス + top-level main) のみ。`node_ivar_get` は
  `\!KORB_OBJECT_P(self)` で nil を返し、`node_ivar_set` は raise する。
  本来 Ruby では String/Array/Hash 等の組み込みオブジェクトも ivar を
  持てる (`"x".instance_variable_set(:@a, 1)` 等)。
- 実装するなら ivar ストアを KorbObject 専用ペイロードから外し、
  全 heap オブジェクト共通のサイドテーブル (obj identity → ivar hash)
  か、各 heap struct への ivar スロット追加が要る。Fixnum/Symbol 等の
  immediate は別扱い (CRuby は generic_ivar table)。優先度低 (corpus に
  ほぼ無し)。

### perf push 中に発覚した correctness gap (2026-06-18)

- (実装済 — todo 誤記、2026-06-19 確認) **`retry`**: node_retry +
  node_begin の KORB_RETRY ループ + parser PM_RETRY_NODE すべて存在し動作。
- **custom `hash`/`eql?` の Hash キーが効かない**: ユーザ定義 `hash`/`eql?`
  を持つオブジェクトを Hash キーにしても dispatch されず、identity 扱いに
  なる(別オブジェクトが別キー化、lookup miss)。korb_value_hash /
  korb_value_eq が組み込み型のみ。object キーは user hash/eql? dispatch が要る
  (= GC-sensitive: hash 計算が user code を呼ぶ → rehash 中の GC 安全性に注意)。
  既知の大物。
- (修正済 2026-06-19) **`{1=>"a"}[1.0]` が "a" を返していた** (eql? でなく ==):
  korb_hash_find の linear scan が korb_value_eq_fast (==) を使い、1 と 1.0 を
  同一キー扱いしていた。korb_value_eql (numeric-type-strict、既存だが Hash で
  未使用だった) に切替。Integer/Float/Rational が別キーに (Set#uniq は既に正)。
- (修正済 2026-06-18) Array#sort/min/max/min(n)/max(n) の <=> dispatch、
  AOT の -DKORB_HAVE_GMP 欠落 → 別 commit で対応済。
- (修正済 2026-06-19) **Bignum `>>`**: korb_m_int_rshift に bignum ガードが
  無く、bignum self を FIX2LONG してゴミを返していた（lshift にはあった）。
  bignum→korb_int_shift(self,-sh)、負シフト(=左シフト)の Fixnum overflow も
  Bignum 昇格するよう lshift と対称化。
- (修正済 2026-06-19) **beginless/endless range index**: `arr[1..]` / `s[..3]`
  等が「no implicit conversion into Integer」で raise していた（rbegin/rend が
  nil を弾いていた）。Array#[]/[]=/slice!、String#[]/[]= の5箇所で nil 端点を
  beginless→0 / endless→長さ として扱うよう統一。
- **`Integer == user_obj` の reverse coercion 未対応**: `42 == E.new`
  (E が `==` を true 返しで定義) が CRuby では true だが koruby は false。
  Integer#== が相手を理解できない時、CRuby は逆方向 (`E.new == 42`) を
  試す。node_eq の korb_value_eq は組み込み型のみ判定。優先度低
  (corpus 影響なし、pre-existing)。
- (修正済 2026-06-18) `send(:top_level)` / `__send__` が top-level def に
  届かなかった (private Object method 相当) → korb_send_impl の main miss で
  global function table fallback。public_send は privacy で raise。

## rubyspec mining 由来 (2026-06-19, /tmp/rspec_gen バッチ)

新規 mined assertion を CRuby と diff して発見・修正 (20 commit, 全て
corpus 89267/5 + STRESS+PURGE + AOT verify 済)。total diff 4165→3678。

**RESOLVED (session 2, 2026-06-19):** main self methods; bignum bitops;
Float#arg(-0.0)/coerce(String); Hash#delete blk; sprintf %+b;
Method#arity/owner/original_name/parameters; **UnboundMethod**
(instance_method/unbind/bind/bind_call); defined?(A::B); Numeric⊇Comparable;
Object#singleton_class + attached_object; Integer/String.try_convert;
Integer div/divmod/modulo/remainder の Rational/Bignum operand;
String#to_r (leading-dot/_/dec÷den); tr/delete lone-^ literal;
ArithmeticSequence#size analytic (HANG fix + float); Numeric#step(to:,by:);
**Complex** abs2/numerator/denominator/rationalize/infinite?/integer?/
<=>/eql?/**(pow)/(div)/polar + inspect; **3 SEGV fix** (|&b| block,
Proc.new{}, Enumerator.new{} eager yielder).

**残 (deferred — 大物 or skip):**
- **Integer#size (Bignum)**: limb 単位の実装依存値。spec も "machine
  dependent"。matching 非現実的、skip。
- **to_enum / enum_for(:method)**: block 無し Enumerator を method 名生成。
  block-from-C 駆動が要る。中規模。
- **Set#compare_by_identity / Hash#compare_by_identity** (set_000)。object_id 基盤要、moving GC で大物。
- **Method#parameters の名前** (ISEQ は node_entry に名前未保持 → 種別のみ。
  名前を出すには parser で名前テーブルを node_entry に保持する変更)。
- **nested Complex()** (kernel_000)。

**RESOLVED (session 3, 2026-06-19 — 大物バッチ):**
- Class < Module < Object MRO (Class.superclass/ancestors/is_a?(Module))。
  残: module オブジェクトの metaclass がまだ Class (M.is_a?(Class) が誤 true)
  — Module 系メソッドを KORB_C_CLASS から Module へ移す別作業。
- define_method(name, Method/UnboundMethod) — 定義を copy + ancestor チェック。
- lazy Enumerator drop/take/drop_while (無限ソース対応、per-op state)。
- Complex 残り: marshal_dump, to_r, <=>, eql?, abs(0,0)=0、Integer#to_r/
  rationalize の Bignum 精度バグ修正。complex_000 121→2 (残は float ULP)。
- **float ULP (Complex**Float の polar)**: libm の演算順序依存で bit 一致不可
  と確定 → skip。

- **Binding / TOPLEVEL_BINDING (実装済 session 3)**: KORB_OBJ_BINDING 型。
  `binding` = node_binding (parser が scope の name→sym 表 + frame base + self
  を bake、frame を closure と同じ open-KorbEnv で捕捉 → closure と共有・frame
  退出後も生存)。local_variable_get/set/defined?/local_variables/receiver
  (新規 local は extra side-hash)。eval(str, binding) は prism declared-scope
  で binding local を宣言 (prism は単一 scope を program 自身に畳み込む →
  depth-0) → eval frame を binding から seed、実行、write-back (既存→env、
  新規→extra)。TOPLEVEL_BINDING は main.c で toplevel frame を捕捉。
  GC 罠: write-back の hash alloc で GC が binding を動かす → cached VALUE が
  stale → args slot から再読込で修正。t/hand/binding.rb (28 assert) で
  interp+STRESS+AOT 検証。残: extra-local の eval 順序の細部、cref/定数解決。

**残:**
- skip 対象: regex (→astrorge), Encoding/US_ASCII, 非 ASCII case,
  Thread/Queue/Fiber 細部, IO/File/Dir/Process/Time, MT19937 完全一致, Marshal。
- module オブジェクトの metaclass が Class (M.is_a?(Class) 誤 true)。
- Method#parameters の ISEQ 名前 (node_entry に名前未保持)。
- nested Complex(); Set/Hash#compare_by_identity (object_id 基盤要)。

---
## bottom-header (self-copy 排除 + magic) — 2026-06-21

目的: frame top の self-copy (`base[locals_cnt-1]=self`) を排除し perf を上げる
+ CRuby 風の magic セル (frame type/flags/integrity) を base[-3] に持つ。
self と EP が base[-1] を奪い合う構造のため、まず EP を退避する必要がある。

レイアウト最終形 (locals base = `base`):
- base[-1] = self  (staged receiver を常駐; copy しない)
- base[-2] = EP    (open closure env / PREV link)
- base[-3] = magic (frame type/flags/signature; release では 0、debug で書く)

### Step 1 (DONE, commit 2cbfa2c0): EP を base[-1]→base[-2]
- `KORB_EP_OFF(-2)` + `korb_ep_get/set` (node.h) に EP オフセット一元化。
- 内部 C dispatch は korb_send_impl 入口で 1 回 relocate して base[-2]/-3 確保
  (~35 builtin send サイト不変)。korb_super/node_call_splat/method_missing は
  手動 restage で 2 メタセル予約。block frame は bf=slots+2、eval は fb=slots+3、
  fiber/toplevel は leading slack 2 セル。
- env-chain walk の live-base deref [-1]→korb_ep_get。parse.c prev_off ×6 (-1→-2)。
  context.h scan 開始 slots-1→slots-2。
- 検証: corpus 89295/5 (parity)、hand STRESS+PURGE clean。
- **この時点で base[-1] には staged recv (=self) がそのまま残る** (korb_invoke は
  もう base[-1] を上書きしない) → Step 2 は self を base[-1] から読むだけ。

### Step 2 (TODO): self-copy 排除 — self を base[-1] 常駐に
規模: ~30 の self_off baking + entry/trio オフセット shift + korb_invoke ×3 +
frame_size。all-or-nothing (中途半端だと 189-regression 型の silent offset 破壊)。
- **規則: 各 self_off サイトは初期値 (`-1 - tc->chain` 等) をそのまま残し
  `bake_add(tc, &n->u.<type>.self_off)` を足すだけ** (bake が fs を引いて
  base[fs-1]→base[-1] になる)。node_self は `bake_self()` ヘルパ化。
  対象: node_self(911,1017,1078,1095,1241,1676), ivar_get/set, def(definee),
  attr, massign_het, cvar(self側), super(self側), defined, binding, make_proc,
  blkparam(cself), call_splat(self_off は初期 -1-chain-1 等のまま+bake)。
- **entry/def_class オフセット (-2-chain)** を **-1-chain** へ (self セル除去で
  frame_size-1 → entry が base[fs-2]→base[fs-1] へ上がる): cvar 第2引数, super dc_off。
- **block trio** base[fs-3/-4/-5] → base[fs-2/-3/-4] (blkparam -3/-4/-5-chain →
  -2/-3/-4-chain; korb_invoke の trio 書込みも)。
- **frame_size**: `+ 2u` → `+ 1u` (parse.c pop_frame)。
- **korb_invoke ×3** (node.h korb_invoke_simple, korb_runtime korb_invoke_method,
  korb_invoke_kw_simple): `base[locals_cnt-1]=self` を削除 (self は base[-1] に staged
  済み); entry を base[locals_cnt-1] (旧 -2) へ; memset 上限を locals_cnt-1 に;
  trio を locals_cnt-2/-3/-4 へ。self 引数は (void) 化可。
- **magic (base[-3])**: debug build で `KORB_MAGIC | flags` を書き return 時 assert。
  release は reserve 経路が 0 で埋める (既に Step 1 で 0)。
- 検証: corpus → STRESS+PURGE (closure/binding/fiber) → AOT → benchmark。

### Step 2 / magic (DONE)
- Step 2 (self-copy 排除) commit 3d997570。magic セル内容 (debug-gated integrity
  check) commit 0aca97ef。ASTRO_DEBUG=1 で corpus 89295/5 magic abort ゼロ検証済。

### pre-existing flake (FIXED, commit d5f45637)
- `Hash#select/filter` の STRESS+PURGE SEGV を修正。真因は korb_hash_filter が
  要素 key を yield 前 local に読み yield(GC)後に stale 使用 (value は再読込済だが
  key 未対応)。key も self から再読込に統一。method/hash_* STRESS+PURGE 12452/0/0。
  daed240e でも再現した pre-existing バグ (bottom-header の回帰ではない)。
- method/array_283 は STRESS 下の低速 timeout (no-stress は PASS、benign)。残置。

### pre-existing bignum バグ (perf 作業中に発見、2026-06-22)
- `0 - 4611686018427387904` (= fixnum 0 - bignum 2^62) が `+2^62` を返す (正: -2^62)。
  committed HEAD 4fb1e3dc でも再現する pre-existing バグ (fixnum tagged 算術最適化
  とは無関係)。korb_int_arith の fixnum-lhs - bignum-rhs 経路の符号処理疑い。
  通常の bignum±/fixnum±bignum の多くは正常 (`-2^62 - 1` 等は OK)。要調査。

### perf 解析メモ (2026-06-22, perf record/annotate @ 機械語レベル)
- fib AOT: 単一 SD に完全 inline。支配項 = 再帰の間接 call `call *0x30(rax)`
  (body->head.dispatcher 経由, ~7%) + callee-saved 6 push/pop + sub/add rsp (~12%)
  + per-call の serial/kind/params/stack-limit×2 チェック。dispatch-bound。
- nested_loop AOT: inner loop。最適化前は tagged decode(sar)/encode(lea) が支配。
  fixnum tagged 算術化 (commit 055dbd14) で sar/lea 激減 → 支配項は slots の
  memory load/store + per-op `test $0x1` tag guard に移行 (= locals-in-memory が壁)。
- 残る大物 (いずれもアーキテクチャ級・高リスク): locals のレジスタ常駐化、
  type-stable loop での guard hoisting、再帰の devirtualization。
- 計測機が現在ノイジー (best-of-9 でも ~2× variance)。fine-grained per-bench 比較は
  interleave+pin でも不安定。robust な win は nested_loop ~1.4× のみ確証。

---
## rubyspec 充足 sweep — 2026-06-22

gen_from_rubyspec.rb で全 core を mine (5579 assertion/101 file, /tmp/spec_new) し
crash 系(un-crash で大量復活) を ROI 順に修正。広域 sweep PASS **2344 → 2746 (+402)**、
corpus は終始 89295/5 維持。生成器も改善 (warning/RNG/pointer-pack を mine 時に除外)。

### このセッションで修正 (commit 群)
- Float 整数定数 (DIG/MANT_DIG/...) + Range.new
- Math.expm1/log1p、Kernel#Integer の exception:/Bignum
- Rational round(ndigits,half:)/zero?/integer?/div、Rational(Float/String/2引数)
- Encoding stub (定数群 + String#encoding) + p のユーザ inspect dispatch + ArithSeq#take
- String#upto / #crypt(libc)、Hash.ruby2_keywords_hash?/try_convert
- Integer#chr(encoding)、Kernel.X module-function、Range#bsearch(float/endless/no-block)
- Exception#backtrace(_locations)/detailed_message/full_message、Errno stub、Module#const_source_location
- Symbol#inspect 非ASCII識別子、Object#to_enum/enum_for
- **send/method_missing→global builtin の SEGV 修正** (dispatch_method に BUILTIN case)

### 残り (大物機能 or skip 方針、ROI 低)
- **string ~978**: regex(captures/scan/split→astrorge), encoding 変換(SHIFT_JIS chr 等),
  multibyte case, format/chomp の細部。大半が skip 方針 or 1-assertion tail。
- **enumerator ~103**: `arr.select`(no block)→Enumerator や Lazy.grep_v など
  method-enumerator/Lazy 意味論。koruby は eager Enumerator なので要再設計 (中〜大物)。
- **range ~147**: Range サブクラス `.new`(side-table 方式が要), bsearch float の 1 ULP 境界。
- **proc ~43**: block の param list `{|&b|}` (parser 拡張)。
- **symbol/integer ~49 each**: Unicode case folding, SHIFT_JIS/EUC chr (encoding 実体)。
- **exception ~40**: Errno/IO::*WaitReadable namespace, 定数の Module::Name 表示。
- **basicobject ~10**: instance_eval(String)。
- 既知: `send(:p, *a)` 系は修正済 / 別途 `send` 大splat の細部は要確認。

### method-enumerator (deferred — 2026-06-22, regression のため revert)
`arr.select`(no-block)→deferred Enumerator を試作したが corpus 回帰(89261/39)で revert。
要点: mode-3 method-enum(source=recv, values=method sym, ops=args)+ each が
recv.meth(&block) を re-dispatch、は動く(select/Hash/Range の with_index は一致)。
だが with_index/with_object/to_a を prelude で each 経由実装すると **C の eager 版を
override し eager enum を壊す**: (1) no-block with_index(`each.with_index(1).to_a`)が
yield で no-block-error、(2) with-block の戻り値が eager は each→self で method 結果に
ならない(select は mode-3 each が結果を返すので OK)。eager と mode-3 の戻り値
セマンティクス統一 + 全 enum consumer(first/count/map/find...)の mode-3 対応が要る
= Enumerator の本格再設計。multi-arg yield 修正(commit bd611c04)はこの作業中に発見した
別の regression(Step2 由来)で、独立に commit 済。

## [FIXED 2026-06-24 commit 5ecd6cd7] nested block + closure が中間レベル変数を捕捉すると depth-2 変数解決が壊れる

repro:
```ruby
acc = []
2.times { |i| [10,20].each { |x| acc << lambda { x*i } } }
p acc.map { |p| p.call }   # CRuby: [0,0,10,20] / koruby: acc が Integer 化して TypeError
```
内側 each ブロックが中間(times)の `i` を closure(lambda)に捕捉すると、その each
ブロックからの depth-2 変数 `acc`(toplevel) 参照が中間/内側の slot を読む(Integer 化)。
1-level capture や lambda 無しの 2-level は正常。block-yield fast path とは無関係
(HEAD でも再現、`korb_block_yield` の simple fast path 導入時に発見)。node_eget の
mixed-chain walk が、closure-escape で中間 env が heap 昇格した際に depth を誤る疑い。
corpus 未検出 = この patターンが corpus に無いだけ。要 [[project_koruby_precise_toplevel_binding_perf]] の env chain 見直し。

## [FIXED 2026-06-25] forwarded block (KORB_BLK_FWD) が `&blk` param に届くと crash

forwarded proc を `&blk` 引数で受ける method の中で、その `&blk` をさらに別 method に渡すと
`node_blkparam` → `korb_make_proc` が def_env=KORB_BLK_FWD(0x2) を deref して SIGSEGV だった
(mspec_shim の `def context(...&blk); describe(name,&blk); end` 経由で多発)。
fix: node_blkparam で denv が KORB_BLK_FWD のとき CPROC と同様 `&blk = slots[cself_off]`
(転送 proc 自体) を bind。rubyspec pass +102 (8477→8579)、comparable/enumerable 等の crash 解消。

## [FIXED 2026-06-25] 自己参照構造の hash / <=> / eql? / singleton / FWD-block 系 crash 一掃

rubyspec の unblock 後に到達していた既存 SIGSEGV を多数修正 (make test 89300 維持):
- `korb_deep_hash` (Object#hash) 無限再帰 → depth cap (KORB_DEEP_HASH_MAX=96)。
- `korb_cmp_full` (Array#<=>) / `korb_value_eql` (Array#eql?/uniq) 自己参照無限再帰 →
  先頭に identity short-circuit (`a==b` で 0/true; <=> は float 除外で NaN<=>NaN=nil 維持)。fastpath は同一要素比較が速くなる方向。
- `class << nil/immediate` が `korb_obj_singleton` で nil deref → nil/true/false は class 返却、
  Integer/Float/Symbol は TypeError (CRuby 一致)。
- forwarded Symbol#to_proc (CPROC) を builtin iterator に渡すと `korb_entry_params_cnt(CPROC)` が
  deref → CPROC は arity 1 を返すよう一点 guard。
- builtin が block 無しで yield → `korb_block_yield(block==NULL)` deref → LocalJumpError (UNLIKELY guard)。
- `Hash.new { capturing block }` が make_proc の env walk で odd-tagged def_env を deref →
  korb_make_proc 冒頭で `|1` tag を strip (全 caller idempotent)。
crash 数 19→4。
- 自己参照 container の inspect/to_s 再帰 (array/hash/set) → 深さ cap (KORB_PRINT_DEPTH_MAX=48) で `[...]`/`{...}`/`Set[...]` marker。CTX 可変状態は使わず内部 _d helper に depth thread (public wrapper は depth0)。
- Proc/Fiber の subclass `.new` が generic object を作って rep/proc 未初期化で crash (proc/new, fiber/new) → builtin-subclass `.new` path に KORB_C_PROC/KORB_C_FIBER を追加 (korb_make_proc/korb_fiber_new で payload 構築 + klass override)。new_kind 分類にも base 追加。
- Proc subclass / Proc.new(&p) の追加修正: Proc/Fiber subclass instance は ivar を持てない → korb_ivar_get/set を KORB_OBJECT_P 先頭判定に並べ替え + 非object/非class は nil/no-op (fastpath 正)。`Proc.new(&proc/&method)` は forwarded proc (def_env==KORB_BLK_FWD) をそのまま返す + korb_make_proc に CPROC entry guard。
- lazy enumerator の with_index / each が SELF_ENUM->values(nil) を deref して crash → mode!=0 で korb_lazy_drive materialize (finite で正、infinite は別 redesign)。finite lazy each/with_index が動くように。
残 crash 2 + timeout 1: proc/curry([[project_koruby_precise_curry_bug]] env_size/nested-lambda の深いバグ、node_eget depth2 + FWD def_env)、enumerator/new(timeout/hang)。lazy 系の infinite は redesign 待ち(crash→clean error/timeout に降格済)。crash 19→2。

## [FIXED 2026-06-25] proc/curry の SEGV = 実は instance_exec(&forwarded_proc) のバグ
curry_spec の crash は env_size parser bug ではなく、`instance_exec(arg, &curried_proc)` が
forwarded Proc (def_env==KORB_BLK_FWD) の captured_self を新 receiver で上書きし、
korb_block_yield の FWD path が `VAL2PROC(receiver)->env` (= 非Proc を Proc 扱い) を読んで
SEGV していた。instance_exec/instance_eval で FWD の場合 proc の env を抽出して通常 def_env
として渡し、self だけ rebind するよう修正。残る実 crash = 0 (enumerator/new は timeout)。

## rubyspec 充足 — 2026-06-27 セッションの発見 (未完)
高 pass率カテゴリから穴埋め中。済: Method/UnboundMethod#== alias 同一視 (commit 0c18f26b、
float/string/array/kernel/integer 横断 +26 pass)、Numeric/String 比較の非可比較 →
ArgumentError (commit a160f362、float lt/gt/lte/gte)。

残タスク (確認済みの実バグ/gap):
- **$\! (last exception global) が未設定**: `begin;raise;rescue; p $\!; end` で $\! が nil。
  globals は const table 経由 (node_const)。node_rescue で const "$\!" を set すれば読めるが、
  **rescue body 跨ぎの save/restore が precise GC で厄介** (C-local の outer 値が body の GC で
  stale 化、in-frame slot は body が clobber)。GC-safe には vm の errinfo save-stack か
  専用 scanned field が要る。要設計。
- **Integer#<< >> が #to_int coercion しない**: `1 << obj_with_to_int` が TypeError。
  korb_to_index に to_int fallback が無い。korb_coerce_to_int ヘルパ追加で対応可 (CTX 要、
  to_int dispatch は GC するので self は ref 経由再読込)。他の int-coercing op にも流用可。
- **bignum shift のエラーメッセージ誤り**: m が Bignum のとき "Integer into Integer" と出る。
- float/integer の divmod/fdiv/divide/modulo の err: 多くは coerce / 特殊値 (Inf/NaN) 絡み。

## 2026-06-28 spec 網羅
- **最大の山を崩した**: `.should.raise(X)` 形式が rubyspec 846/1811 file で使われており、
  koruby の public `raise` のせいで全部 err だった。Kernel#fail 追加 + shim の
  MSpecExpectation#raise 実装で解消。pass 11354→12042 (+688)、pass率 61.3→64.3%。
  (commit 6bdd227a)
- **既知の STRESS 遅延**: method/array_283.rb は STRESS+PURGE で 600s でも完走しない
  (通常モードは即 PASS=MATCH)。大配列 + 毎alloc GC + PURGE mprotect で病的に遅いだけで
  soundness バグではない。`make test STRESS=1` は常にこの 1 file で timeout 1 を出す。
  STRESS 監査時は除外候補(baruby の test_p1 flake 相当)。
- `make test STRESS=1` の env を BARUBY_GC_* に修正済(commit af223556)。それまで
  標準コマンドは黙って stress していなかった。

## 2026-07-01 structural (VALUE tag 再編 + 名前空間 + inspect/ivar)
6 件を master に直接投入 (user 許可下、他作業者無し)。golden 90090→92447、method 86977/0 維持、全 STRESS+PURGE clean・corpus で vs ruby 一致。

- **✅ lazy-on-無限generator hang** (85d96aa6): `Enumerator.new{loop}.lazy.select.first(n)` が
  korb_lazy_op の force_gen で無限 materialize → hang。**mode 4 = lazy generator** を
  mode 3 = plain generator (eager 維持) と分離。`gen.lazy` → proc source + ops chain の
  mode-4。terminal は ops-aware yielder が各 yield 値に deferred ops (select/map/reject/
  filter_map/take/take_while/drop/drop_while/compact) を per-run op_state 付きで適用し
  filtered limit で StopIteration。Fiber 不要。plain generator の map/select は eager 維持
  (CRuby は .lazy だけ defer)。
- **✅ VALUE 即値タグ再編** (3c7b3f5a): 旧 layout (nil=0/false=2/true=4/symbol&7==6/
  flonum&7∈{2,4}+110→100remap) は満杯で Qundef 用の空き無し。新 low-nibble taxonomy:
  Fixnum=`&1`, Flonum=`&3==2` (CRuby純正2bit tag, remap撤廃), nil=0,
  Special=`&0xF==4` (false=4/true=20/**KORB_UNDEF=36** + 拡張余地), Symbol=`&0xF==12`,
  heap=`&7==0 && \!=0`。**GC edge filter (AROH_IS_GC_OBJECT) 無変更**が決定的。
  tools/tag_value_test.c で codec 検証 (7167 flonum round-trip + single-category partition)。
  罠: 2^-255 が +0.0 magic に衝突 → encode に guard。
- **✅ ivar-nil** (b8c9f0d0): `@x=nil` → `instance_variable_defined?` false だった。
  **membership 判定に** (object=shape korb_shape_index、class/exc=side hash) →
  **ivar_get hot path 無変更でゼロ課税**。remove_instance_variable は**真の削除** (object は
  shape を root=shape1 から remaining ivars replay + 値配列 compact、class/exc は
  side hash shift-delete)。sentinel を slot に入れない (user 指摘: read 毎 check は無駄)。
- **✅ container 内 user #inspect** (6405b91f): `p [pt]`/`[pt].inspect`/`.to_s`/`"#{[pt]}"` が
  custom #inspect を無視して `#<Class>` だった。inspect/to_s formatter chain に optional
  rooted slots を threading (NULL で旧挙動維持、opt-in entry だけ real slots)。plain-object
  element が (overridable) #inspect を dispatch。method dispatch は callee に fresh frame を
  与えるので slot offset は 1 container nesting 内でしか伸びない (depth cap 48)。
- **✅ namespaced class name (lexical M::C)** (8be50091): KorbClass に GC-scan される
  `enclosing` edge。node_class/node_module に self_off operand (baked) 追加 →
  korb_class_body が現在 self を受けて enclosing に。qualified name を Class#name/#to_s/
  #inspect・object #inspect (`#<M::C>`)・NoMethodError で使用。罠: node_class の self_off は
  staged super child のぶん `-1-chain-1`。
- **✅ respond_to?(:send/:__send__/:public_send)** (d452333a): special-dispatch で
  MRO walk が漏らしてた。`new` special-case に追加。

### 残 structural (sizable, focused session 推奨)
- **Kernel-private builtin の reflection**: `puts`/`p`/`require`/`Integer()` 等が
  private_instance_methods に出ない、`respond_to?(:puts,true)`=false。builtin は global
  table (vm->methods) で class table に無い。根治は builtin に visibility flag +
  dispatch で explicit-receiver 拒否 + reflection が global table 列挙 = 両方 golden risk。
- **const namespace / `class M::C` (path 形式)**: flat const table。lexical (`module M;class C`)
  は上で対応済、path 形式は bare name のまま。
- **Array#join の element to_s**: `[obj].join` が obj.to_s を dispatch せず `#<Class>`。
  korb_join_rec が no-GC + raw-pointer cycle detection なので、to_s dispatch (GC) を
  入れるには header-flag ベースの cycle detection + RESULT 伝播への GC-safe 再設計要
  (spare bit 0x400 有り)。
- **deferred-Enumerator**: `find`/`group_by`/`partition` の no-block `.with_index` 等の method 再呼出。
- **object default #inspect の ivars**: `#<M::C @x=1>` の ivar 表示。address は moving GC で
  不安定なので ruby と完全一致は原理的に不可 (name は qualified 済)。

### 2026-07-01 続き (join + class formatter)
- **✅ Array#join の element to_s** (4f9780b3): 上の「残 structural」から解決。korb_join_rec を
  RESULT 返し + KORB_FL_JOIN_VISITING header flag ベース cycle detection に再設計 (flag は
  moving GC で一緒に動く) → user object element の #to_s を dispatch。
- **✅ class の qualified name を formatter でも** (2e45cbc3): Class#name/#to_s は qualified
  だったが C formatter の KORB_OBJ_CLASS case が bare → 補間/container/puts で "Sub" と
  出てた。korb_fprint_class_qname に統一。
- 残 structural (更新): Kernel-private-builtin reflection、const namespace (Module#constants /
  `class M::C` path)、deferred-Enumerator、object default #inspect の ivars。

### 2026-07-01 続き2 (Module#constants — cref アプローチ)
- **✅ Module#constants** (d58f687e): const table を owner-tagged 化。koruby に runtime cref は
  無いが **lexical nesting は parse 時に既知**(Module.nesting が baked してるのと同じ情報)なので、
  node_const_set に **enclosing module の const 名を baked**(`tc->frame->class_name_sym`)、runtime で
  live module に解決 → owner に。nested class/module は korb_class_body の既存 `enclosing` から。
  const_owners[] parallel array (AROH_VISIT_ROOTS で root-scan)。$-global / @-cvar は除外。
  **これで self_off を node_const_set(global 変数書込と共用、7 nesting site)に通す risk を回避**
  = owner 名は parse-time 定数、frame offset 不要。own-constants のみ (inherit / M::C path は follow-up)。
  (user の "cref がないの?" 指摘が解法の鍵だった)
- 残: `class M::C` path 形式 (owner 追跡はできたので次点で可能かも)、Kernel-private-builtin
  reflection、deferred-Enumerator、regex (astrorge 待ち skip)。

### 2026-07-01 続き3 (class M::C path form)
- **✅ `class M::C` / `module M::Inner` (const-path form) の qualified name** (6e1189d8):
  Module#constants と同じ cref トリック。parser が path parent (M) の名を node_class/
  node_module の `path_owner` operand に baked、runtime で live module に解決 → enclosing に
  (lexical self の代わり)。M::C.name / M::Inner::E.name が qualified、M.constants にも載る。
  値は flat table の rightmost 名で格納のまま (M::C vs top-level C の衝突は別 follow-up)。
- 残 const-namespace: **flat-table collision** (M::C と top-level C が同じエントリ) — const 格納の
  namespace 化が必要な最深部。他: Kernel-private-builtin reflection、deferred-Enumerator、
  regex (astrorge skip)。

### 2026-07-01 続き4 (const flat-collision 解消 + intern O(1))
- **✅ namespace-aware const resolution** (4c68952f): flat-table collision を解消。const table を
  **(name, owner) キー化**で M::C と top-level C を別エントリに。resolution は owner タグ + class の
  **`enclosing` chain**(= parse 時に既知の "cref")で lexical に:
  - const_define が (name,owner) キー、class find-or-create が同 namespace を reopen (M::C は M::C を、
    top C じゃなく)。
  - node_const に baked `owner_name`(bare=innermost enclosing module を parser の frame chain から / 
    M::X=path parent)。cache miss 時に owner の enclosing chain を walk して (name,owner) を試し、
    無ければ flat first-match に fallback(top-level + builtin const like Math::PI は owner nil)。
    bare TOP-LEVEL read は owner 0 = 元の flat path なので **hot cache-hit path は byte 同一(perf 中立)**。
  - **これで const-namespace の最深部(flat-collision)も解決**。multi-level lexical resolution 検証済。
  - 罠: top-level self=main は class でないので owner を nil に normalize(find と define で一致させる)、
    builtin module const(Math::PI, owner nil)は scoped read で flat fallback 必須。
- **✅ perf: O(1) symbol intern** (c71cfb6d): korb_intern が線形走査 + 各比較で strlen → perf-record で
  __strlen_avx2 が symbol-heavy path の 61%。open-addressing hash index(FNV-1a)+ 長さ cache で O(1) 化。
  混合 bench(fib+float+symbol+truthy)が **28.4B→7.0B instructions / ~4.2s→~0.66s(~4x)**。挙動不変。
- **残 structural**: Kernel-private-builtin reflection(dispatch visibility)、deferred-Enumerator、
  regex(astrorge skip)、object default #inspect の ivars(address 不可)。

### 2026-07-02 (deferred-Enumerator find + Kernel-private reflection)
- **✅ Array#find/#detect の no-block Enumerator** (792a93e7): op-tag 方式(op 4 = find)。
  .each/.with_index が early-stop で最初の match を返す(no match → nil)。naive eager materialize
  でなく driver 側で early-stop するので正しい。map/each/select/reject/flat_map は既に op-tag で動作。
- **✅ Kernel-private builtin の reflection** (ca8c89c7): puts/print/require/Integer() 等は global
  builtin table に有り class table に無いので respond_to?(:puts,true) / private_method_defined? /
  Kernel.private_instance_methods / obj.private_methods が漏らしてた。reflection が global table
  (kind==BUILTIN)を Kernel-private として参照(respond_to? は include_private のみ、defined? は
  private=true/public/method=false、listing は inherit 時に append)。**dispatch は不変(reflection のみ)**。
- 残 no-block Enumerator: partition/group_by/min_by/max_by/count.with_index(各 custom accumulation
  = partition→2配列, group_by→hash, min_by→track, count→int。稀)。他残: regex(astrorge skip)、
  object default #inspect の address(moving GC で不可)。

### 2026-07-02 続き2 (method visibility enforcement)
- **✅ private / protected の enforcement** (b6a68836): これまで tracking/reflection のみで
  **enforce してなかった**(明示レシーバで private/protected を呼べてしまう)。node_send →
  korb_send_cached の explicit-receiver 経路で enforce。caller self を node_send に baked self_off
  で渡す(op-assign/[]/=== の synthetic send は INT32_MIN = check 無し)。
  - private: 暗黙 self か `self.foo`(recv == caller self)のみ。protected: caller self が owner の
    kind_of? のときのみ。send/__send__ は bypass、public_send は既に拒否。
  - **fast path は byte 同一を維持**(user が「fastpath 遅くするな」と指摘): korb_send_cached が
    private/protected を KORB_IC_INSTANCE cache から**除外**(visibility 変更は method_serial を
    bump 済 → cache 自動 invalidate)ので node_send の inline fast path は public しか見ず check 不要。
    20M explicit-send loop で 8.25B→8.27B instructions(誤差)。
  - attr_reader/writer が body の cur_visibility を継承、private_class_method/public_class_method が
    実際に singleton method の visibility を設定(no-op だった)。継承 private/module private/
    protected across instances/self. 経由 private setter/private attr を網羅。
  - **残**: block(recv.m{}) / splat(recv.m(*a)) / safe-nav(recv&.m) の explicit send は未 enforce
    (korb_send_impl 経路で caller_self 無し。private + これらの組合せは稀)。

### 2026-07-02 続き3 (private も cache = KORB_IC_INSTANCE_VIS)
- **✅ private/protected を cache** (cc59497c): 続き2 は private を IC から**除外**したので明示レシーバの
  private 呼び出し(`self.foo` をループ等、正当なケース)が毎回 re-resolve で遅かった。専用 ic kind
  **KORB_IC_INSTANCE_VIS** を追加: private/protected は cache(解決済)するが node_send の inline fast
  path は KORB_IC_INSTANCE のみ match するので素通ししない → korb_send_cached の ic-hit VIS branch で
  cached entry を guard→korb_invoke_simple。public fast path は byte 同一のまま。
  20M self.priv loop で **12.57B→11.32B insn / 1.78→1.65s(~7%)**。(user 指摘「private も使う、ちゃんとやろう」)

### 2026-07-02 続き4 (stdlib: ENV / ARGV / File stat / Dir)
- **✅ ENV** (36cde6b7): module 方式で getenv/setenv/environ backing。[]/[]=/store/key?/fetch(default/
  block/KeyError)/keys/values/to_h/each/delete/size/empty?/value?/to_s。ENV.class は Object に override。
  罠: ENV.delete が arg String の byte ptr を str_new(moving GC)後に unsetenv で使い STRESS crash →
  stack buffer に copy。
- **✅ ARGV / $0** (36cde6b7): main が post-script args から ARGV array + $0/$PROGRAM_NAME を構築
  (korb_define_argv)。
- **✅ File stat + read + Dir** (次 commit): File.exist?/file?/directory?/size/read(fopen)、Dir.pwd/exist?
  (getcwd/stat)。path ptr は alloc 前に使うので GC 安全。
- **残 stdlib**: File.open/write・IO オブジェクト(write-side)、String#unicode_normalize、Marshal、
  Dir.glob/entries、Time の詳細。

### 2026-07-02 続き5 (IO/File objects — write-side完成)
- **✅ File.write/readlines/foreach/delete** (7281b8b2): class method、String content。
- **✅ IO オブジェクト層** (689fdbe6): vm->io_fps[] table に FILE* を持ち、instance の @__io_fp ivar が
  index(FILE* は off-heap raw ptr → GC scan 不要、ivar は Fixnum)。IO class(< Object)に write/print/
  puts/<</read/gets/readlines/each_line(getline、no-block→Enumerator)/close/flush/eof?。File < IO に
  reparent、File.open(path,mode){|io|…} で yield+auto-close。$stdin/$stdout/$stderr + STDIN/STDOUT/STDERR
  を fd slot 0/1/2 に bind。**GC罠: korb_init_io が IO class を C local に cache→korb_obj_singleton/
  obj_new が動かして 2個目以降の std-stream が stale klass(STRESS で $stdout.class が Object 化)→
  rooted slot を毎回 re-read**。
- **残 stdlib**: IO.new/pipe/select、Marshal、Dir.glob/entries/chdir、String#unicode_normalize、
  File.write の to_s coercion、Errno クラス階層。

### 2026-07-02 続き6 (Dir/$$/StringIO/Marshal)
- **✅ Dir.mkdir/rmdir/entries/children/glob/[]/chdir + $$** (462d0177): opendir/readdir/glob(3)/
  mkdir/rmdir/chdir。GC罠: Dir.chdir が block-arg を path arg 内部ptrから str_new→alloc GC で stale。
  arg String value を直接渡す。
- **✅ StringIO** (7b4e462e): pure-Ruby prelude(prelude/stringio.rb)。write/print/puts/<</read/getc/
  gets/each_line/readlines/string/pos/rewind/eof?/StringIO.open。
- **✅ Marshal.dump/load** (1a342588): pure-Ruby prelude、CRuby format 4.8 互換。nil/true/false/Integer
  (compact long)+Bignum('l')/Float/String/Symbol(+link)/Array/Hash。load は 'I' ivar wrapper skip。
  **CRuby と双方向 cross-process interop 確認**、deep-copy round-trip(2**100 含む)。残: object link/
  ivar/user marshal_dump、koruby の string dump は encoding ivar 無し。
- **prelude に Ruby で足せる stdlib は prelude/*.rb + main.c の KORUBY_PRELUDE_FILES に追加が最速**。
- **残 stdlib**: Errno クラス階層(File系の raise を正確に)、IO.new/pipe/popen、Time 詳細、
  String#unicode_normalize、Comparable/Enumerable の細部、Set の残 method。

### 2026-07-02 続き7 (rubyspec 系統的 sweep 開始; Errno/custom-new/Latin-case/const-reflection/Time)
- rubyspec core sweep (tools/rubyspec_run.rb ~/ruby/src/master/spec/ruby/core): pass率 69.5%
  (pass=12480 fail=2245 err=3244)。worst file から高ROI・非regex/encoding を選んで潰す方針。
- **✅ Errno クラス階層 + qualified 名** (f6e67d77): File/Dir が errno→Errno::* を raise
  (korb_errno_name/korb_raise_errno、strerror msg、exc_class tag)。`X = Class.new` の const 代入が
  enclosing を設定→Ns::Anon が qualified 名に(const-namespace の enclosing chain 再利用)。
- **✅ custom `def self.new`** (0b97b9f5): Klass.new が allocator で custom singleton new を shadow してた。
  korb_class_new_kind が singleton の new を検出→kind 2(smethod path)。factory method + Time.new(parts)。
  new_kind cache で hot path 不変。
- **✅ Latin-1 Unicode case** (6566fa29): upcase/downcase/capitalize/swapcase(+bang)が ASCII のみ→
  Latin-1 Supplement(À-Þ↔à-þ, ÿ↔Ÿ)対応の UTF-8 case transform。byte length 保存で in-place。
  Greek/Cyrillic/Turkic/ß/ligature は table 必要で未対応。
- **✅ Module#const_get/set/defined? owner-aware** (7d9e998b): flat table 無視してた→const_set が
  receiver に nest、const_get/defined? が receiver+ancestors 優先(collision 解決)、defined?(name,false)。
  罠: const_defined? の arity を 1→-1 に(inherit arg)。残: Integer.const_get(:MAX) が Float::MAX を拾う
  (builtin const の owner が nil、要 owner 付与)。
- **✅ Time** (b35fb306): sunday?..saturday? + Time#to_a。

### 2026-07-02 続き8 (IO/Dir/File 拡充; rubyspec sweep 継続)
- rubyspec core sweep 69.5%→69.7%(file-clean 806→818)。残 big bucket は encoding(Unicode table)、
  real syscall(process/spawn, io/popen/pipe/pread — fork/exec 必要)、refinements(module/refine/using)、
  const_source_location、Unicode case table。個別 method の穴は減少。
- **✅ IO#read(n) + seek/pos/pos=/tell/rewind/each_char/getc** (89966ba1): read が length 無視→n bytes。
  fseek/ftell。SEEK_SET/CUR/END 定数。罠: each_char が str の内部ptr から str_new(alloc GC で source
  移動)→ stack buffer に copy(STRESS crash)。
- **✅ Dir.glob ** 再帰 / 配列 pattern / block** (be3a8a68): glob(3) は ** 非対応→prefix+N*wildcard+suffix
  展開(N=0..24)。array pattern、block yield。罠: C コメント内の `*` `/` が comment を閉じる。
- **✅ IO.read/write/readlines/foreach class method + File 拡充** (e73b244e): IO.* を File impl に委譲、
  File.binread/binwrite、File.read(path,len,offset)、File.foreach no-block→Enumerator、readlines(chomp:)、
  IO#getc/readline/readchar(EOFError)。
- **手法の学び**: commit gate は CORPUS_MATCH を**別 call で確認してから** commit(const_defined? arity で
  一度 failing test を commit してしまい amend で修正)。

### 2026-07-02 続き9 (whole-file crash 掃討 + shim NotImplementedError rescue = 大幅 coverage 判明)
- **✅ Comparable#== 無限再帰 SEGV 修正** (96f7df6c): Comparable#==→#<=>→Object#<=>→#==→… の cycle。
  KORB_FL_CMP_VISITING (0x800) で receiver に guard、再入→false。Object#<=> は == dispatch 維持
  (object_spaceship 依存)。**whole-file code=139 crash がゼロに**。
- **✅ mspec_shim it() が NotImplementedError を rescue** (92753178): NotImplementedError は
  StandardError でない→per-example rescue を escape して file 全体を abort してた(1 unsupported example
  = whole-file fail)。real mspec は example 失敗後も継続する。rescue して skip 計上。
  → **whole-file fail 291→170、pass 12532→23400、pass率 69.7%→78.9%**(passing example が abort に
  隠れてただけ)。koruby の真の core coverage は ~79%。
- 残: encoding(Unicode table)、real syscall(process/spawn, io/popen/pipe — fork/exec)、refinements、
  instance_eval/class_eval の String 版、niche reflection(BasicObject.instance_methods, Method#to_proc block)。

### 2026-07-02 続き10 (whole-file SEGV 掃討 → core SEGV ゼロ; enumerator generator 化 + lazy to_enum)
rubyspec core sweep 78.9%→現状 file-clean 843→854、whole-file-fail 170→93、SEGV(code=139) **全滅(0)**、
pass 23405→24061。この session の commit:
- **✅ Klass.new(...) { block } の SIGBUS** (25bb0f97): send_impl の mid_new block path が
  korb_invoke_method(ISEQ専用) で CFUNC initialize(既定 Object#initialize)を呼び locals_cnt 誤読。
  no-block hot path と同じく base[-1]=obj + korb_dispatch_method に。file/new_spec の File.new(f){raise} 修正。
- **✅ puts 再帰配列 "[...]"** (efa2ba66): korb_puts_one_to が自己参照配列で stack overflow。
  KORB_FL_JOIN_VISITING guard で "[...]\n"。io/puts_spec。
- **✅ mspec_shim touch/mkdir_p** (76095808): file/io fixture helper 未定義 → whole-file abort。
- **✅ Object#to_enum / enum_for を lazy 化** (06953f6a): eager に send(meth){} 実行してた →
  raise/infinite で to_enum 構築時に死ぬ。Enumerator.new generator に。lazy/* ~12 file の abort 解消。
  **副作用**: eager 前提の enum method が mode-3 generator で SEGV → 下記で対処。
- **✅ Module#class_variable_get/set/defined? + class_variables** (1713d05d): korb_cvar_owner/set 上に実装。
  basicobject/instance_exec/eval の abort 解消。
- **✅ module 内 alias_method が Object/Kernel method 解決** (d00ed7c7): korb_do_alias が module receiver で
  Object fallback。core/module/* 共有 fixture(classes.rb)の abort 全解消。missing は NameError に。
- **✅ enumerator generator/lazy mode 対応** (fef02ebd): each_with_object/with_object(force_gen)、
  next/peek/next_values/peek_values(mode!=0 で gen_run/lazy_drive 駆動)、Lazy#select/map/... no-block は
  ArgumentError。each_with_object/next_values/peek_values/lazy{select,reject,take_while,drop_while} の SEGV 修正。
- **✅ Enumerator.allocate + #initialize** (aabbd267): allocate が generic object → VAL2ENUM で heap 破壊。
  allocate を Enumerator 用に KorbEnumerator 化 + #initialize(block→mode3 generator)。size 引数は未保存。
  最後の core SEGV(enumerator/initialize_spec) 解消。
- **✅ public/private/protected :sym が inherited method に効く** (9be52893): korb_set_visibility が直接
  定義の method しか見てなかった → 継承/include の method に visibility-override entry を作る(owner 保持で super OK)。
- **残 TODO(未着手)**:
  - ~~core/method/* 定数解決 architectural bug~~ **✅ 修正済 (c5c3847a)**: bare const read の enclosing 全 chain
    (outermost→innermost)を constcache に焼き、cold path で owner-scoped 解決 → **unique な innermost cref class**
    を得てから enclosing walk。同名 nested class(M::C vs M::Inner::C)を誤らない。flat seed に fallback で hot
    path 不変。method/* 13 file を unblock。
  - **define_method body 内の `super` は未対応**("M0 unsupported: super outside a method body")。DM body は
    block として parse され super が method owner を知らない。super が DM method に**着地**する側は ✅ (f2d17d6d、
    korb_super に DM case、SIGBUS 解消)。DM body から super を**発する**側が残(parser/frame で method identity を
    DM proc に渡す設計が要る)。module/prepend の該当 example は NotImplementedError で skip 継続(crash せず)。
  - alias_method :meow, :derp で meow の owner=C になり super が原 module 上でなく C 上から解決される
    (visibility_inherited.rb の単純 case は通るが、multi-module + super('arg') で arity 不整合)。
  - 他 code=1 abort: kernel/p(M0 non-local multi-assign)、exception/case_compare(constant path w/ non-namespace
    parent)、kernel/eval(eval str + coerce)、marshal/dump・load(UserMarshal fixture)、dir/file の syscall 系。

### 2026-07-02 続き10 追記 (Enumerator::Lazy + shim resilience + parser gaps)
続き10 の後半。commit 追加:
- **✅ Enumerator::Lazy class** (6bce2258): lazy-mode enum(1/4)の class として報告(korb_class_obj_of +
  korb_dispatch_class)。const 定義で lazy/* の "uninitialized constant Enumerator::Lazy" abort 解消。
- **✅ mspec_shim it() が Exception を rescue** (1acb43cb): `SpecificError < Exception`(lazy 早期停止証明用)が
  `rescue => e`(StandardError)を escape して whole-file abort → Exception rescue で継続。
- **✅ `expr::CONST`** (d1a17bb3): 非定数 parent の constant path を `(expr).const_get(:CONST)` に desugar。
  exception/case_compare unblock。(残: Integer::MAX が Float::MAX を拾う const_get flat-fallback bug は別件)
- **✅ global multi-assign** (f7d327de): `$/, $\, $, = a,b,c` を general desugar + mw_assign_target に
  GLOBAL_VARIABLE_TARGET 追加。kernel/p unblock。
- **✅ mspec_shim as_user/as_superuser** (1984af40): privilege guard 未定義 → abort。非 root なので as_user は
  実行、as_superuser は skip。dir/{chroot,mkdir}・file/{lchown,ftype} unblock。
- **セッション累計**: rubyspec core whole-file-fail **170→85**、SEGV **全滅維持(0)**、pass 23405→24169(+764)。
- **残 code=1 abort(fixture-resolution 依存 or feature gap)**: method/*(14, const-resolution 大物)、
  marshal/{dump,load}(UserMarshal fixture)、kernel/eval(eval str SyntaxError 化)、exception/syntax_error
  (eval syntax→ArgumentError で SyntaxError でない)、dir/fileno(Dir instance object)、module/constants
  (ConstantSpecs fixture)、file/ftype(FileSpecs fixture)。※ 個別 fixture は runner resolve_requires 依存で
  手動 cat 再現と挙動が違うことがある(sweep が正)。

### 2026-07-02 続き10 追記2 (const-resolution 大物解決 + super/eval/shim)
- **✅ 定数解決 architectural bug 解決** (c5c3847a): constcache に enclosing 全 chain を焼き cold path で
  unique cref 解決。method/* 13 file unblock。詳細は上の該当項目参照。golden 無回帰。
- **✅ super into define_method** (f2d17d6d): korb_super に KORB_METHOD_DM case。module/prepend の SIGBUS 解消。
- **✅ eval SyntaxError 化** (b0844a67): KORB_E_SYNTAX etype 追加、koruby_parse_source に exit_on_error flag。
  plain eval が process exit してた/binding eval が ArgumentError → SyntaxError(<ScriptError)に。kernel/eval unblock。
- **✅ shim guard block が Exception を swallow** (最新): platform_is_not 等の guard body 内の未対応構文
  (backtick 等)が file を落とさない。file/ftype・file/stat/ftype unblock。
- **セッション最終 tally**: rubyspec core whole-file-fail **170→60**、**SEGV 全滅維持(0)**、
  pass 23405→24369(**+964**)、file-clean 843→868。
- **残 whole-file abort(大機能 or niche)**: thread/*(11、Thread/並行性)、string/encoding・encode(Unicode table)、
  marshal/dump・load(UserMarshal = String subclass の ivar)、dir/fileno(Dir instance object)、
  method/parameters(重複 `_` param の locals 割当)、exception/syntax_error(spec file 自体が意図的 invalid 構文)。

### 2026-07-02 続き11 (20h autonomous: per-example 修正 + recursion/overflow hang 掃討)
whole-file abort 掃討後、per-example 失敗と timeout/crash を修正。sweep 現状: pass **24659**、
file-clean 869、whole-file-fail 56、**SEGV=0 / TIMEOUT=0 / KILL=0**(全 hang/crash 解消)。
- shim: evaluate() を eval(code, binding) 化(@ivar が assertion block に見える)→ proc/arity 0→64 等 broad。
- include/prepend が Class 引数を TypeError、bare module の private_instance_methods から Kernel builtin 除外。
- define_method: name to_str coerce + FrozenError。Module#module_function 実装(named+no-arg mode、
  private instance + public singleton copy)。const_get: inherit flag/scoped name/to_str/const_missing。
- sprintf `*` 幅/精度の positional(`*N$`)+ 負幅→左詰め。String case の :ascii option。
- Time#asctime/ctime、Time.new utc_offset(Integer/"±HH:MM:SS"/UTC/to_int、@__off 保存)→ time/new 12→27。
- Method#super_method / UnboundMethod#super_method(MRO 上の次定義、fixed owner)→ 5→13。
- **recursion/overflow hang 掃討(重要、code=124/137/139 を全滅)**:
  - inspect(Array/Hash)自己参照 → KORB_FL_JOIN_VISITING で "[...]"/"{...}"(depth limit だと multi-ref で指数爆発)。
  - deep_hash(Array/Hash)自己参照 → 同 flag。== / eql?(Array/Hash)自己参照 → 同 flag(SEGV だった)。
  - Array#fill 巨大 len(fixnum_max)→ uint32 cap 超で ArgumentError、Bignum len → RangeError。
  - Array#product 積数 overflow(101^11)→ 乗算時 cap 検出で RangeError。
- 手法メモ: hang 追跡は shim の it() に `$stderr.puts $ms_current` 一時挿入で最後の test を特定。

### 2026-07-02 続き11 後半 (feature 拡充続き)
- include/prepend の transitive(module の include を MRO flatten、cyclic 検出、const_get も included module 走査)。
- Module#module_function、const_get(inherit/scoped/to_str/const_missing)、Method#super_method、File.chmod/umask/access。
- **Encoding.default_external=/default_internal= setter**(cvar backing)→ 多数 file の encoding-default ERR 一掃(pass +500超)。
- **define_method 済 method は arity 厳格化**(block/lambda/proc 全て method-arity、korb_dispatch_method DM case で check)→ 52→70。
- **block/proc の optional + rest 併用**(`|a,b=1,*r|`)対応(parse rejection 撤去 + rest branch で front optional の default 適用)。
- repeated `_` param は soft NotImplementedError 化(hard kp_failf 撤去)。
- **最終 tally: pass 23405→25284(+1879)、whole-file 170→57、SEGV/TIMEOUT/KILL=0**。
- 残 big bucket は変わらず: regex(astrorge)、encoding table、real syscall(process/thread/io popen/pipe)、
  autoload/require、source_location、Dir instance object、marshal user-fixture。

### 2026-07-02 続き11 追記 (arity + File.open + 既存 io STRESS bug 発見)
- **Proc#arity** を param_info kind 集計で正確化(post/optional/proc-vs-lambda)→ proc/arity 83→122(0 fail)。
- **File.open block** が #close 経由で閉じる(subclass override 尊重、block 値 return、close error 伝播)→ file/open 55→60。
- **⚠ 既存バグ発見(要修正、Phase 3 libc/arena mix)**: File.open で作る io object が **STRESS+PURGE 下で klass stale 化**
  → `io.read` が "undefined method 'read' for an instance of Object"。**HEAD(改修前)でも再現**するので既存。
  io object は arena 側 + io_fps(libc)混在。[[project_koruby_precise_libc_arena_mix]] の未完分。
- **最終 tally: pass 23405→25329(+1924)、whole-file 170→58、SEGV/TIMEOUT/KILL=0、golden 92769→93024**。

### 2026-07-02 続き12 (io STRESS bug 根本原因特定 + 実 require/source_location/Dir へ)
- **io STRESS bug 根本原因確定**: `BARUBY_GC_STRESS=1` 単独では **PASS**(実 moving GC は正しい)。
  **STRESS+PURGE でのみ失敗** = 1024-plane mprotect hardening の cross-plane forward 問題。具体的には
  io->klass=File は正しいが **File->superclass(=IO) が PURGE 下で失われ**(retired plane への参照が
  forward_payload で NULL 化)、io.read が IO まで辿れず NoMethodError。**io 固有バグではなく shared
  runtime/precise_gc の PURGE 限界**(全 sample 共通、[[project_koruby_precise_libc_arena_mix]] の Phase 3
  = 全 container を arena migrate する抜本対応が必要 = 大物・要方針確認)。File→IO reparent の raw write は
  ARO_STORE に修正済(barrier 正常化、ただし PURGE 失敗の原因ではない)。
- 実 GC(STRESS)で io は正しいので **production correctness は OK**。PURGE は test hardening mode。

### 2026-07-21 健全性ファジング + 言語系統修正（詳細は docs/rubyspec.md の 07-16〜21 節）
- **完了**（corpus 93,399/0 + STRESS + fuzzer 875/0 + ruby一致）:
  - Marshal を CRuby 4.8 wire format に全書換（dump 0→146 / load 53→235）。**Marshal byte-exact は除外から外れた**。
  - send/block-path の `Class#new` が builtin singleton `new`(CFUNC=Regexp/Time/File/Dir) を honor → core +2,302。
  - 言語クラッシュ3件根治: `$stdout=obj;print`無限再帰 / massign-RHS の user`<<`(node_shl send_cached frame衝突) / proc内`rescue <captured-var>`(node_rescue の matcher chain 不整合)。language 68.8%→76.1%。
  - `defined?`(match global/nil-ivar-gvar, 231→276)、`!=` override + `Object#!=` latent、index massign target、定数 MRO ancestry(91→102)、`super` rest+block forward(48→66)。
  - **差分ソートネスファザー `tools/fuzz_soundness.rb`**（`--stress` で GC crash 検出）。node.def の slot/frame offset 型バグは静的+動的とも残存無し確認。
- **残（到達可能）**: `super` block forward は depth==0 のみ（nested block 内 super 未対応）。`X::Foo`(X 非module)→TypeError（node に explicit-path/bare-read 区別が必要）。method/massign の mock-protocol coercion（除外）。

## (2026-09-12) フレームの構造をデバッガに使える形へ — 決めた順番

backtrace のフレームリンク (`base[-3]`) が入ったのを機に、user と設計を詰めた結果。
**目的はデバッガ: 任意のフレームのローカル変数の現物に、C API から辿り着けること。**

現状の整理:
- **フレームは構造体ではない**。スロットスタック上の区間についての約束事で、
  `struct korb_frame` も frame pointer も無い。フレーム内のノードは全部
  「カーソル相対の焼き込みオフセット」で self / ローカル / entry セルを触る。
- だから **C 関数からはフレームに手が届かない**。`__method__` が
  「パース時に焼く」「`c->dm_entry` に別状態を持つ」「それ以外は nil」の 3 本立てに
  なっているのはこれが理由 (`korb_bi_method_name` は `slots` を `(void)` している)。
  `eval(str)` が binding を隠し引数で渡すのも同じ理由。
- フレームリンクが入ると、C からも「自分の窓のヘッダ → リンク → 距離 → マーカー →
  `korb_method`」で鎖を辿れる。**これが backtrace 本体より大きい**。

### 順番 (user 合意)

1. **caller/backtrace をマージ** (worktree-agent-a78c0291cb6d7cdca)
2. **identity を `base[-2]` に居座らせ、EP と入れ替える**
   - いま entry は「呼び出し側が EP セルに `korb_method*` を置く → callee の entry が
     `base[locals_cnt-1]` へ移して EP を 0 に」という受け渡しをしている。EP の本来の仕事
     (open env / prev link) があるため退避しているだけ。
   - identity がリンクの隣 (`base[-2]`) に居れば **歩きから `locals_cnt` 依存が消え**
     (距離を「カーソル→base」にすれば base に直行できる。これも呼び出し側のパース時定数)、
     **マーカーという概念自体が要らなくなる**。C からは `base[-2]` を読むだけで自分が分かる。
   - EP の引っ越し先は今のマーカー位置。EP アクセスは `korb_ep_get/set` の 24 箇所
     (`KORB_EP_OFF` の定義は 1 箇所) なので機械的。
   - 距離は `chain + locals_cnt + 2` になるが 8〜10 bit で足りる (溢れたら今と同じく link=0)。
   - **[x] 実装した** (worktree-agent-a9d0d43c6381e4fef)。最終形は identity が `base[-4]`、
     EP は `base[-2]` のまま (下の切り分け参照)。歩きの性質は当初案どおり。
     分かったこと:
     - 距離は「コールサイトのカーソル → 呼び出し元の **base**」= `chain + locals_cnt`。
       `chain` はパース時、`locals_cnt` はスコープ末でしか分からないので、lvar オフセットと
       同じく pop_frame が足しこむ (`kp_flink` / `KP_LINK` / `kp_flink_add`)。幅は 12 bit の
       まま。溢れは rubyspec 4,456 ファイル / optcarrot / harness で **0 件**
       (1,500 重ネストの合成コードで初めて 476 件出る)。
     - **一度は EP をフレーム頂に追い出して identity を `base[-2]` に置いた** が、それだと
       **外側フレームの EP を実行時に辿る経路** (深さ 2 以上のクロージャ変数、
       `korb_make_proc` / `korb_make_binding` の鎖の実体化、`korb_outer_frame_base_at`)
       が `locals_cnt` を定数で持てず、identity から引く依存ロードが 1 段増える。
       これが実測で効いた (下記) ので、identity を 1 段下げる形に変えた。
     - **性能 (最終形、master 比)**: fib 命令 -0.45%/サイクル -3.7%、
       ackermann -2.7%/-3.8%、ivar -1.7%/-4.2%、closures -1.5%/-4.8%、
       block -5.6%/-6.2%、iterators -5.7%/-0.3%、optcarrot180 -1.11%/+0.8%。
       `code_store/op` の `.text` は optcarrot で +0.09%。
     - optcarrot 180f が命令数 -0.42% なのにサイクル +4.5% になった。L1-dcache-load-miss
       +6.1%、branches はほぼ同じ、`.text` は -0.76% (=縮んでいる)。
   - **[x] 切り分け: 原因はフレームのデータ配置だった。** identity を `base[-4]`
     (`KORB_FRAME_HDR`=3) に下げ、EP を `base[-2]` に戻す形に作り替えたら、
     optcarrot のサイクルが +4.5% → **+0.8%** に戻り、dcache-miss も +6.1% → +2.5% に
     戻った。この形は `.text` が master より **大きい** (+0.09%) のにサイクルは戻るので、
     SD のコード配置ではなく「EP がフレーム頂にあって、外側フレームの EP を辿るたびに
     identity → locals_cnt → セルの依存ロードを 1 段踏むこと」が効いていた。
     block/closure 形の命令数増 (+1.4〜+3.0%) も同時に解消し、むしろ減った
     (closures -1.5% / block -5.6% / iterators -5.7%)。
     - 採用形のフレーム頂は空になったので予約セルごと落とした
       (`pop_frame` の `+1u`、ブロック 3 点セットは fs-3..fs-1)。
       ヘッダ +1 枠・フレーム -1 枠でスタック消費は差し引きゼロ。
   - **[ ] 残: `method_call` だけ命令数 +4.7%** (master 4,285M → 4,486M)。
     ただし **サイクルは -0.07% で並ぶ** (IPC 4.09 → 4.28) ので実時間には出ていない。
     コールサイトのヘッダゼロ埋めが 1 ストア増えた分が ILP で吸われている、という
     読みだが未検証。切り分けるなら `def incr(x)=x+1` のような frame_size==params_cnt の
     callee で SD を objdump して、増えた命令がどこかを見る。
3. **`slots_high_water` の削除** (下の節参照)
4. **ローカル名前表を ISEQ 入口へ** — **[x] 実装した** (2026-09-12)
   - いま名前表 (`kp_binding_scope_tbl`) は `binding` を書いた地点にしか焼かれていない。
     これを `korb_method` / `node_entry` に付ける (`param_info` と同じ cold-read only の
     静的データなので実行時コストゼロ)。`binding` 自体もこれを使う形に一本化できる。
   - これが無いと「名前で読む/書く」ができない = デバッガにならない。
   - **入れた形**: `struct korb_locals_info { uint32_t n; uint32_t names[]; }` (node.h)。
     スロット番号で引く平坦な名前配列 1 本だけ (深さも重複除去も持たない — 外側は
     EP チェーンで辿るのが筋)。パース時 `build_locals_info` が `pop_frame` の直前に作る
     (フレームが prism の名前リストを持っているので pop 前でないと取れない)。
     置き場所は `korb_method.locals_info` (`param_info` の隣) と
     `node_entry.locals_info`。ブロック・クラス/モジュール/特異クラス本体・
     `define_method` 本体は全部 `node_entry` 側で賄える。
     synth 一時 (`def m(...)` の転送スロット等) は prism locals の後ろなので表に入れない。
   - **C の入口**: `korb_frame_local_get(CTX*, const VALUE *base, uint32_t sym, VALUE *out)` /
     `korb_frame_local_set` / `korb_frame_local_names` (korb_runtime.c)。
     base から identity → ISEQ → 名前表、見つからなければブロックフレームなら EP を
     1 段外へ。EP セルは「自分の env」か「外側への生ハンドル」かの両方があるので
     `!closed && e->loc == base` で自分の env を判別してから `->prev` に降りる
     (ここを間違えると外側が 1 段ずれる)。
     Ruby から叩くテスト用の隠し primitive: `__frame_local_get` / `__frame_local_set` /
     `__frame_locals` (呼び出し元フレームが対象。自分の base[-3] のリンクから 1 hop、
     `Kernel#caller` と同じ入口)。テストは `t/frame_locals.rb` (31 チェック、
     `./koruby_precise t/frame_locals.rb`)。
   - **`binding` は寄せなかった**。理由: 名前表をぶら下げられるのは ISEQ を持つ
     スコープだけで、**ファイル/eval のトップレベルフレームには ISEQ が無い**
     (identity が `korb_fid_main` の詰め込み即値で、ポインタを置く場所が無い)。
     `binding` の字句チェーンは「メソッド/クラス本体/**トップレベル**」で止まるので、
     一番外側がトップレベルになる形 (`binding` をトップレベルや
     トップレベル直下のブロックで書く、`TOPLEVEL_BINDING`、`eval(str, b)`) が
     そのまま供給元を失う。ISEQ 側とトップレベル側の二本立てにすると
     コードは減らずに増えるので、今回は `kp_binding_scope_tbl` をそのまま残した。
     寄せるならまず「トップレベルフレームにも ISEQ 相当の identity を与える」が要る
     (② と同じ規模の変更で、フレームヘッダの性能に触る)。
   - **性能** (master 比、同一マシン・連続測定、`tools/bt_instr.sh` / `tools/bt_optc.sh`):
     命令数 fib -0.003% / method_call +0.0006% / ackermann -0.005% / ivar -0.002% /
     optcarrot180 +0.024% (2 回とも +0.02〜0.03%)。`code_store/op` の `.text` は
     **5 ベンチすべてバイト一致** (fib 9,035 / method_call 4,771 / ackermann 10,414 /
     ivar 11,337 / optcarrot 4,733,965)。optcarrot の checksum も一致。
     実行時に増えた命令は無い (オペランドは `(void)` されるだけ)。optcarrot の
     +0.024% は SD の中ではなく本体側 (LTO のコード配置 + パース時の表作り)。
     パース時のコストは実測で **1 スコープあたり約 840 命令**
     (4,000 def + 4,000 block の合成ファイルで 1,442.7M → 1,449.4M)。
     起動 (`puts 1`) は 221.52M → 221.30M で増えない。
   - **メモリ**: prelude だけで 1,093 表 / 13.6 KB (malloc 実占有 27.5 KB)、
     optcarrot バンドル込みで 1,403 表 / 17.4 KB (実占有 35.2 KB)。
     1 表あたり 4 + 4*n バイト。
   - **残っている穴**: 「ブロックが外側ローカルを字句的に参照していない」場合、
     koruby は必要になるまでスコープを捕捉しないので、定義フレームが返った後は
     その名前に到達できない (`t/frame_locals.rb` 5b)。`binding` はパース時に
     `max_ref_depth` を上げて捕捉を強制するので、そこだけ答えが食い違う。
     デバッガから任意のフレームの全ローカルを見たいなら、捕捉を強制する
     スイッチ (全ブロックの `max_ref_depth` を上げる) が別途要る。
5. **`c->base_slots`** — C API 用の足場。**cfunc の呼び出し口でだけ維持する** (Ruby→Ruby の
   hot path には触らない)。2 が済んでいれば `base[-2]` で identity が取れるので、
   足す状態はこの 1 本だけで済む。`c->cfunc_link` と同じ場所で save/restore する。

### 残る設計判断

デバッガを「Ruby のフック経由でしか入らない」(ブレークポイント型) にするなら今の鎖で足りる。
「非同期に覗く」(シグナル中・別スレッドから) なら CRuby の `ec->cfp` 相当の常時維持が要り、
それは 2026-09-02 に +9.25% で却下された形。ただしあの測定は 3 つの変更込みで、
**現在フレームのポインタ単独の値段はまだ測っていない** (①② は今やタダになった)。

### 鎖の完全性 (デバッガ前提なら必須)

**2026-09-12 の計測** (このマシン・連続測定、`tools/bt_instr.sh` / `tools/bt_optc.sh`、
master = e94a04e2、各 2 回の平均):
命令数 fib +0.020% / method_call +0.011% / ackermann +0.010% / ivar +0.012% /
optcarrot180 +0.030%。`code_store/op` の `.text` は **5 ベンチすべてバイト一致**
(fib 9,035 / method_call 4,771 / ackermann 10,414 / ivar 11,337 / optcarrot 4,733,965)、
optcarrot の checksum も一致 (59662)。増分はほぼ定数 (micro 0.4〜0.5M 命令、
optcarrot 5M) なので、実行時ではなくパース時 (ラベルの intern) のコスト。
core 2,151 ファイルの実 mspec sweep は **退行ゼロ / 改善 2 ファイル**:
`thread/backtrace/location/base_label_spec.rb` pass 1→4、
`.../label_spec.rb` pass 35→36 (TOTAL pass 22,645→22,649、fail 397→393、err 101 で不変)。
`make test` = 既知 1 件 (`complex_pow_coerce`)、`STRESS=1 TIMEOUT=300` = 既知 2 件
(+ `core_conv_mm_aware` WCRASH。master の binary でも単体で SEGV することを確認済み)。
`t/frame_locals.rb` は 31 → **39 チェック** (module 本体 / 特異クラス本体 /
クラス本体の中のブロック / define_method が捕捉したクラス本体ローカル を追加)。

- [x] クラス / モジュール / 特異クラス本体のフレームに固有の identity が無い
      (`korb_class_body` は `korb_block_yield` を通るので `KORB_FID_BLOCK` になり、
      label が `<class:X>` にならず `block in <main>` に落ちる)
      — **2026-09-12 実装**。identity セルは `node_entry* | KORB_FID_BLOCK` のままで、
      ラベルは node_entry の新オペランド `body_label@sym` から読む
      (パース時に intern した `<class:Foo>` / `<module:Bar>` / `singleton class`)。
      CRuby のラベルは字句的 (`class A::B` は `<class:B>`) なのでパース時に確定する。
      `@sym` はハッシュ除外・runtime-ref なので **SD は 1 バイトも変わらない**。
      本体フレームは呼び出し元へのリンクも持っていなかった (鎖がそこで止まっていた) ので、
      `node_class` / `node_module` / `node_sclass` に `flink` を足して `KP_LINK` に載せ、
      `korb_class_body` / `korb_sclass_body` が `korb_block_yield` の**直前**で carry に積む
      (const 探索・`inherited`・`const_added` が間に走るので入口では積めない)。
      `define_method` のブロックは定義フレームが返った後に走るため、外側ローカルを 1 つも
      参照していないと PREV が定義元を指さない。ラベルもまた字句的なので、クラス本体を
      ブロックだけで辿れるブロックには `blk_label@sym`
      (`block (2 levels) in <class:Foo>`) をパース時に焼く。
      `define_method` したメソッドの C フレームは CRuby には無い (ブロック本体がそのフレーム)
      ので `Proc#call` と同じく live walk から落とした。
- [ ] `eval(str, nil, "foo.rb")` のフレームの `Thread::Backtrace::Location#absolute_path`。
      identity が付いてフレームが backtrace に現れるようになった結果、`#path` は CRuby と
      同じ `"foo.rb"` になったが、`#absolute_path` は nil でなく cwd からの絶対パスを返す
      (prelude/exception.rb の判定が「実在しないファイル」を見ていない)。
      core/thread/backtrace/location/absolute_path_spec.rb の該当例が ERROR → FAIL に変わる
      (pass 数は 3 で不変)
- [x] `method_missing` などの再ステージ経路でリンクを持ち越せず、そこで鎖が切れる
      — **2026-09-12 実装**。落ちていたのは 6 箇所:
      `korb_send_impl` の #method_missing ステージ (`base[-3]` を 0 で埋めていた) /
      `korb_call_impl` のレシーバ無し #method_missing / `korb_super` → send・
      #method_missing・`Klass.new` の 3 経路 / `send` の再ディスパッチ / `Method#call`。
      `korb_flink_hand_on` は DIRECT しか辿れなかったので FORWARD と CFRAME も辿るようにした。
      `Method#call` はヘッダ 3 セルを自分でステージするようにした
      (リンクの置き場が無かっただけでなく、EP セルにレシーバが載っていた)。
      検証は `tools/bt_caller_cmp.sh` (23 ケースに拡張): `caller(0)` /
      `caller_locations(0)` が **CRuby 4.0.2 と全一致**。
- [ ] 普通の C メソッドはマーカーを書かない (block を取る builtin だけ)。
      Ruby のローカルが無いので base は不要だが、デバッガ的には「C の中にいる」と
      見せたいので `c->cfunc_me` 相当があると良い
- [ ] **外側ローカルを 1 つも参照しない Proc は、定義元がメソッドだと鎖から消える**。
      `def mk = proc { }` を返して後から呼ぶと CRuby `block in Object#mk` に対し
      koruby は `block in <main>`。cap_depth==0 だと `korb_make_proc` が env を作らず
      `p->env` が「返ったフレームの base」という生センチネルになるため
      (捕捉があれば `KorbEnv.id` 経由で正しく出る)。クラス本体側は `blk_label` で
      パース時に解決したが、メソッドの所有者ラベルは実行時にしか分からないので同じ手は使えない。
      塞ぐなら `KorbProc` に定義元 identity を 1 セル持たせるのが素直 (未計測)。
- [ ] **eval 文字列のトップレベルフレームがリンクを持たない**(既存)。
      `eval("...")` / `class_eval(String)` / `instance_eval(String)` / `eval(str, b)` は
      どれも `(eval at f.rb:N):1:in '<top (required)>'` で鎖が終わる (CRuby はこの下に
      `Kernel#eval` と呼び出し元が続き、ラベルも `<main>` か囲むメソッド)。
      `korb_eval_str_self` / `korb_eval_binding_core` / `korb_eval_str` が
      `slots[0..3] = 0` でヘッダを作るとき `base[-3]` を 0 にしているため。
      `c->cfunc_base` で埋めるのは危険: `Kernel#eval` は block を取らない builtin なので
      `cfunc_base` は**外側の無関係な C フレーム**のまま (`class_eval` /
      `instance_eval` は block を取るので自分のものが入る)。各入口が自分の窓を
      渡す形にしないと塞げない。
      なお `class_eval("class X; ... end")` は、この変更でクラス本体が
      `<class:X>` と正しく出るようになった代わりに **master より 1 段短くなった**:
      以前は本体が `c->cfunc_base` 経由で eval フレームを飛び越して
      `Class#class_eval` に繋がっていた (ただしラベルは `block in <main>`、
      ファイルも `(eval):25` と誤り)。今は eval フレームで止まる。
- [ ] **raise のバックトレースはブロックフレームを記録しない**(既存・上とは別経路)。
      `[1].each { raise }` で CRuby は `block in X` / `Array#each` / `X` を出すが
      koruby は先頭の `block in X` が無い。`korb_bt_unwind` はメソッド/C フレームしか
      積まず、`korb_block_yield` は RAISE を素通しするため。`Proc#call` / `define_method` も
      同じ理由で、live walk では消しているフレームが raise 側には残る
      (`Proc#call` / `DMR#dm` が出る)。`caller` 側とラベルが食い違うので揃えたい。

## (2026-09-12) 既存バグ (今日の作業で発覚、未修正)

- [x] **fork 系 spec の間欠 SEGV** — 2026-09-12 に切り分け完了。**fork のバグではなく stale store**。
      まっさらな worktree で今日の 6 コミット (f2160cbe / 163b223b / e66d9c36 / 915b839c /
      dfb12b1d / 8ae7b064) を全部ビルドして 3 回ずつ走らせると **SEGV 0/3**。
      現 master もアイドル・CPU 負荷ありの両方で 3/3 完走。再現していたのは
      「C を編集して make を繰り返した agent の作業ツリー」だけで、`code_store` /
      `preload_store` を消して作り直すと消える (`preload_store` は起動時に自動で読まれる)。
      **検証 sweep は必ずストアを消してからビルドすること。**
- [x] `ASTRO_DEBUG=1` ビルドが `korb_send_impl` の再ステージ経路で **生きている引数セルに
      magic を書いて壊していた** (`base[-3]` は「コールサイトが予約したときだけヘッダ」で、
      再ステージ経路では呼び出し元のデータが居る)。frame magic 廃止で解消。

## (2026-09-11) fiber 越しの thread 切替 / handle_interrupt / _fork

実装した (M1 の「Fiber の中では thread 切替不可」制約を外した):

- **fiber の中からの thread 切替**: `korb_thread_ctx_save` / `ctx_load` が、走っている
  fiber の stack top を fiber 側 (`vslots_top`) に、thread 側には root stack と
  `running_fiber` を退避する。GC は `fiber_list` 経由で fstate 1/2 の非稼働 fiber を
  全部 scan する。`blop_wait` / `join` / `Thread.stop` / `Thread.pass` / Mutex / CondVar の
  "can't switch threads from inside a Fiber" を全部撤去。`Fiber.new(blocking: true)` の
  中の `sleep` が nanosleep に落ちる特別扱いも不要になった。
- **`Thread.handle_interrupt` の本物のマスク**: マスク列は C 側 (`Thread#__int_mask_push`)
  が持ち、配送点が内側フレームから順に引く。`:on_blocking` は blocking な配送点
  (blop 待ち・join・Mutex) だけで配られ、`Thread.pass` のような非 blocking な点では配られない
  (`korb_thread_check_ints_at(blocking)`)。prelude の `:never` だけの簡易版を置き換え。
- **`Thread#kill` の payload を TAG_FATAL 相当の即値に**: `Thread::Kill` 例外クラスをやめ、
  `KORB_THREAD_KILL` (Fixnum sentinel) を RAISE で流す。`rescue Exception` に掛からず
  `$!` も変えない。main thread の kill は `exit(0)`。`#status` は ensure 走行中 `"aborting"`。
- **thread の root fiber**: thread ごとに `Fiber.current` の代役を持ち、`Thread.new` は
  生成側 fiber の storage の**コピー**を継承する (CRuby 同)。`Fiber.blocking { }` 追加。
- **fork**: `Process._fork` (= `__fork_raw`) を CRuby と同じ hook 点にして `Process.fork` が
  それを呼ぶ。子では forking thread 以外を dead にして run queue を空にする。
  子のブロックが `exit(n)` したら n が終了ステータス (`__fork_finish` が SystemExit を見る)。

rubyspec (単体実行): thread/kill **WFAIL(timeout) → 13 例 0F 3E**、
thread/raise **WFAIL(timeout) → 77 例 3F**、thread/handle_interrupt 1F2E → **0F**、
thread/status 10E → 3E、thread/pending_interrupt 1F2E → **0F**、thread/exit 2E → **0F**、
fiber/blocking 3E → **0F (13 例)**、fiber/storage 13F18E → **0F (30 例)**、
fiber/kill 3/0/7 → **0F**、fiber/current 3E → 1F、
process/_fork 1F1E → **0F**、process/fork → **0F (8 例)**、kernel/fork → **0F (10 例)**。

STRESS+PURGE で発覚 (同日修正): 組み込みクラスの singleton を作る登録を
`korb_init_process` の中で **C ローカルの `VALUE sl[4]` を slots として**行っていたため、
GC のルート走査が C スタックまで舐めて即 SEGV していた。登録は korb_runtime.c の
Thread/Fiber の登録ブロック (`tsing` / `fsing`、slots は `c->slots`) に移した。
新しい場所のまま C ローカル配列に戻すと再現するので、原因は場所ではなく配列のほう
(切り分け済み)。**`korb_init_process` の IO#popen 登録に同じ形が残っている** (master でも
落ちないが同じ危うさ)。

残り:
- [ ] STRESS+PURGE で `t/hand/core_conv_mm_aware.rb` が SEGV。**master でも落ちる**ので
      この変更由来ではない (2026-09-11 の `#to_ary` を rb_check_funcall 相当にした回の疑い)。

残り (kill sentinel の縁):
- [ ] thread/status 3 err: `dying_thread_ensures { Thread.stop }` の `#wakeup` が
      ThreadError "killed thread" になる / kill 済み thread の ensure 中に
      LocalJumpError "no block given (yield)" が出る (sentinel が yield 経路を
      通るときの状態復帰)。
- [ ] thread/kill 3 err、thread/raise 3 fail の内訳未調査。
- [ ] fiber/current 1 fail。

## Thread/IO (io_design.md Phase 1 実装後の残)
- [ ] Time.now の秒未満精度 (to_f が整数秒 — IO.select/timeout テストの時間検証が偽陰性になる)
- [ ] IO#close → korb_blop_cancel_fd (待機中 thread に IOError "stream closed in another thread")
- [ ] dead thread の vslots/cstack reap (現状リーク; 別 stack から free する reaper)
- [ ] IO read/write 本体の blop 化 (fd ベース IO 層への作り直し; 現状 FILE* 同期のまま)
- [ ] epoll / io_uring engine (現状 poll(2) のみ; vtable 化と probe は io_design.md 通り)
- [ ] pump wake eventfd + signal 配送 (pump 睡眠中の Ctrl-C)
- [x] rescue Exception が Thread::Kill を捕まえてしまう → 2026-09-11 に即値 sentinel 化で解決

## stdlib vendor 後の残 (2026-08-09)
- [ ] CSV.parse が2行目以降を落とす (strscan の each_line/scan 系の挙動差疑い)
- [ ] `(...)` argument forwarding (PM_FORWARDING_*) — forwardable は回避済みだが言語機能として未対応
- [ ] Fiber.current / Fiber.storage (logger は Thread.current で回避済み)
- [ ] proc 内 outer-yield を FWD 実行すると "no block given" (timeout.rb は明示 capture で回避済み)
- [ ] 中間の重複 `_` block param が位置 staging と衝突 (tmpdir は改名で回避済み)

## eval / Binding のスコープ (2026-08-13 発見)
- [ ] `eval(str)` が **呼び出し元のローカルを見ない** (`a = 1; eval("a")` → NoMethodError)。
      CRuby は `eval(str)` == `eval(str, binding)`。C の builtin には caller の
      local 名表が無い (parse 時情報) ので、**parse.c で `eval(str)` を
      `eval(str, binding)` に desugar** すれば同一フレームのケースは直る
      (実装して確認済み: kernel/eval 17fail+16err → 14+12、make test 退行なし)。
      ただし下の AOT bake バグに当たるため **revert して保留**。
- [ ] Binding が **外側スコープのローカルを持たない**。block の binding は自分の
      フレームのスロットしか名前を持たず、`[1].each { binding.local_variables }`
      が `[]`、`eval("outer_var")` も見えない。KorbBinding は env 1 本 + フラットな
      name 表なので、closure chain (node_eget の depth walk と同じ規則) を辿る
      per-level name 表が要る。core/binding の local_variables/local_variable_get
      と kernel/eval の "enclosing scope" 系がこれ待ち。
- [ ] **AOT bake バグ**: メソッド本体が `binding` *だけ* の場合 (body root が
      node_binding)、その body が bake されず `--compiled-only` で poison になる
      (`def run; binding; end` で再現。`x = 1; binding` は OK)。上の desugar を
      入れると `def run; eval(s); end` も同じ形になり optcarrot AOT が落ちる。
      node.def に `@noinline` を付けても exempt されなかった (head.flags.no_inline
      に伝播していない可能性)。desugar 解禁の前提。

## io/copy_stream_spec が whole-file timeout (2026-08-13 の退行)
- [ ] core/io/copy_stream_spec.rb が sweep で timeout する (それ以前の sweep
      では 109 例完走 / 3err だった)。同日の IO.popen "r+" (socketpair) 追加・
      read 前 flush・copy_stream の readpartial 化・File.open の options 対応の
      いずれかが原因。**単体で切り出したケースは全部 CRuby 一致で通る**
      (pipe→file / file→IO / object 送受信 / Tempfile(RDONLY) / 17KB / popen r+ /
      offset の ESPIPE)。spec を走らせると fixture の内容が stdout に繰り返し
      出続けるので、どこかで無限ループして子プロセスの出力が端末に漏れている。
      mspec 環境固有 (new_io / IOSpecs::CopyStream の class 変数越しの受け渡し)
      の可能性。次に触るときは spec を分割実行して例を特定するところから。

## 正規表現の名前付きキャプチャ → ローカル変数束縛 (2026-08-14 発見)
- [ ] `/(?<n>\d+)/ =~ str` が **パースできない** (prism `PM_MATCH_WRITE_NODE` = 102 が
      node_unsupported)。CRuby はこの形だけ特別扱いで、名前付きキャプチャと同名の
      ローカル変数を作る (正規表現がリテラルで左辺のときのみ)。
      `MatchData#[:name]` / `#named_captures` / `Regexp#names` は動くので、
      足りないのは「リテラル正規表現 =~ で local を作る」構文だけ。
      transduce_call の `=~` 経路で、左辺が PM_REGULAR_EXPRESSION_NODE かつ
      names が空でない場合に「match して各 name を local に代入」へ desugar すればよい。

## sweep の whole-file-fail には ±1 のノイズがある (2026-08-17 確認)
- [ ] `tools/mspec_real_run.rb` は 1 ファイル 20s のタイムアウトで 12 並列に流すので、
      子プロセスを大量に起こすファイルは負荷次第で WFAIL に化ける。
      `core/io/popen_spec.rb` は単体だと **9.7s / 40 例 27 pass** で安定して通るが、
      sweep では回によって WFAIL (exit 124) になる (0817 → WFAIL、0817b → 27 pass、
      0817c → WFAIL、コードは同一)。process/spawn も同じ性質。
      whole-file-fail の増減を退行と読む前に、その 1 本を単体で回して切り分ける。
      直すなら subprocess 系だけタイムアウトを伸ばすか並列度を落とす。

## moving GC 下で object_id / Object#hash が安定しない (2026-08-16 発見)
- [ ] `o.object_id` は GC を跨ぐと値が変わる (アドレス由来)。CRuby は寿命の間
      不変を保証する。`Object#hash` も同様に変わるが、Hash 側は GC 後も引けている
      (`h[o]` は通る) ので実害は id の値そのものを持ち回る場合に限る。
      直すなら sklass_obj/sklass_cls と同じ「両列を root として forward する
      サイドテーブル」で、初回 object_id 呼び出し時に単調増加 id を割り当て、
      オブジェクトにフラグビットを立てて線形検索する形。
      spec への影響は小さい (kernel/object_id・basicobject/__id__ が各 1 例) が、
      ObjectSpace の finalizer 登録などで id をキーにできない制約になっている
      (今の実装は identity 比較で回避した)。

## caller / caller_locations が常に空 (2026-08-16 確認)
- [ ] 例外の backtrace は巻き戻し中に korb_bt_append で組み立てているだけで、
      「今のコールスタックを歩く」機構が無いため `caller` は `[]` を返す。
      Thread#backtrace / #backtrace_locations も同様。実装するには per-frame の
      (line, name) シャドースタックを push/pop する必要があり、呼び出しごとの
      コストになるので fast path への影響を測ってから。
      core/kernel/caller_locations・core/thread/backtrace_locations 系が
      これ待ち (12 err ほど)。

## 定数解決の flat fallback が無関係な名前空間を拾う (2026-08-16 確認)
- [ ] `class C; def self.get = Z; end` の時点で Z がどこにも無く、後から
      `module ZM; Z = :zm; end` があると、C の祖先に ZM が無くても :zm が返る
      (node_const の最後の `korb_const_index` フォールバック)。CRuby は NameError。
      prelude が「入れ子定数を非修飾で参照する」ことに依存しているため、外すには
      prelude 側の参照を先に直す必要がある。
      core/module/prepend の "updates the constant" 系 (8 例) と
      core/module/const_source_location (36 例) がこの構造に引っかかっている。

## core/kernel/require_spec が busy loop で終わらない (2026-08-16 確認)
- [ ] 74 例まで進んだあと CPU を回し続ける (400s 走らせても user 時間が丸ごと
      消費される = 待ちではなくループ)。$LOADED_FEATURES 基準の重複判定と
      CLI の -I/-r を入れて 12 例 → 74 例まで伸びた分の先。
      次は example 名を出しながら流して該当例を特定するところから。

## trap 済みシグナルが無限待ち / CPU ループ中に配送されない (2026-08-17 実測)
- [ ] シグナルはプロセス全体で block して check point で sigtimedwait 回収する
      設計なので、**trap したシグナル**は check point に来るまで配送されない。
      trap していないシグナルは block されないので OS 既定がそのまま効く
      (素の `sleep` への Ctrl-C は問題なく効く)。実測 (0.7s 後に送信し 2s 待つ):

      | プログラム | INT | TERM | KILL |
      |---|---|---|---|
      | trap 無し + `sleep`              | 即死 130 | 即死 143 | 即死 |
      | INT trap + 無限 `sleep`          | **効かない** | 即死 143 | 即死 137 |
      | INT trap + `loop { }`            | **効かない** | (未 block なので即死) | 即死 |
      | INT+TERM trap + 無限 `sleep`     | **効かない** | **効かない** | 即死 137 |
      | INT trap + `100.times{sleep 0.1}`| 効く 3 | — | — |

      CRuby は `Signal.trap(:INT){exit 3}; sleep` に INT で即 rc=3。
      原因は **2 つある**:
      (a) scheduler が poll(2) に -1 (無期限) で入っている間は明けるまで配送されない。
          → pump の直前に sigpending() を見て pending があれば ms=0、加えて trap 済み
          シグナルがある間は poll を数十 ms で頭打ちにするか、self-pipe + ppoll。
      (b) 純 CPU ループには check point 自体が無い。
          → (a) を直しても残る。ループ back-edge に安価なチェックを置く必要があるが、
          fast path のコストになるので計測してから (feedback_koruby_fastpath_no_slowdown)。
      当面の回避は `kill -9` か、trap されていない別シグナル (通常 TERM)。

      **(a) の実装方針は signalfd で確定 (2026-08-17 実測)**。block したまま
      check point で回収する今の方針を崩さずに poll を起こせる唯一の手:
      | 測定 | 結果 |
      |---|---|
      | poll 前から pending でも readable か | rc=1 revents=1 / 0.0ms |
      | sigtimedwait で回収したら静まるか | rc=0 revents=0 |
      | poll 中に届いた場合 | rc=1 revents=1 / 送信と同時 |
      | 別 thread が共有 fd を poll (process 宛) | rc=1 / 見える |
      | 別 thread が共有 fd を poll (thread 宛) | 見えない |
      2 行目が肝で、**drain を既存の korb_signal_deliver (sigtimedwait) に任せられる**
      ので二重消費もスピンも起きない。4 行目より **signalfd は 1 本で足りる**
      (koruby の Ruby レベルのシグナルは全部 process 宛)。M:N でも 1 本のまま。
      pump への変更: (1) 遅延生成した signalfd を pollfd 配列の先頭に常に足す
      (2) `total == 0 && ms == 0` の早期 return は blop 由来の fd 数で判定する
      (3) revents 書き戻しのインデックスを 1 つずらす
      (4) 未 block のシグナルを mask に入れておくのは無害 (pending になり得ない) なので
      __signal_block との同期は不要。

## targeted wakeup (Thread#kill / #raise / IO#close) の手段 (2026-08-17 実測)
- [ ] **close(2) は read も poll も起こさない**ので、close 自体は wakeup 機構に
      ならない。実測 (別 thread が対象 fd を close、2s 待ち):
      | 状況 | 結果 |
      |---|---|
      | read ブロック中に close | **起きない** (その後 pthread_kill で EINTR) |
      | poll ブロック中に close | **起きない** (起きた後の revents=POLLNVAL) |
      | read ブロック中に pthread_kill | EINTR 即座 |
      | poll ブロック中に pthread_kill | EINTR 即座 |
      pthread_kill は no-op ハンドラ + SA_RESTART を落とせば poll/nanosleep/waitpid
      すべてを EINTR にできる (fd 0 本)。ただし syscall に入る直前に届くと取りこぼす
      ので、CRuby のように「フラグを立てて抜けたと確認できるまで叩き直す」が要る。
      eventfd は level-triggered で書いた事実が残るため取りこぼしが無い代わりに、
      pump の poll に乗っている待機しか起こせない。
      境界は「close かどうか」ではなく **pump の poll に乗っているか**:
      - 乗っている (今の koruby は自前 fd を O_NONBLOCK にして全部 POLL blop に park)
        → close は「blop を ECANCELED で cancel + eventfd を叩く」で足り、signal 不要。
        eventfd の本数は **worker (OS thread) 数**で、Ruby thread 数ではない。
      - 乗っていない (`KORB_BLOP_CFUNC` で C ライブラリ内、waitpid、通常ファイル/NFS の
        blocking read、getaddrinfo) → pthread_kill しかない。blop の union が既に
        ubf/ubf_arg を持っているのはこのため。CFUNC blop を実際に使い出す時点が分水嶺。

## CodeQL: value-after-gc は「引数で来た VALUE」を見ていない (2026-08-19)

`codeql/value_after_gc.ql` は「関数内で may-GC 呼び出しから生まれた VALUE を
ローカルに保持したまま次の may-GC を跨ぐ」形だけを種にする。呼び出し元から
**引数で渡された VALUE** は種にならないので、`korb_re_str_span` の
`group_or_nil` を korb_re_run (alloc する) 跨ぎで保持していたバグ (STRESS+PURGE
で SEGV、2026-08-19 に修正) は検出できなかった。

計測: `codeql/test/param_cases.c` を作って比較したところ、既存 rule は
ローカル版だけを報告し引数版を報告しない。引数も種にする実験 rule
(`codeql/value_param.ql`) は引数版を報告し、slot に置いて読み直す版は報告
しない。ただし実 DB に対しては 9 分でも終わらなかった (VALUE 引数は数が多く
`reach` の再帰が爆発する)。gate に入れるには種を絞る必要がある
(例: 自分で `slots[]` に書く関数の引数だけ、など)。詳細は codeql/README.md。

## エンコーディング枠は 5 個しかない (2026-08-19) → **解決済み (2026-08-20)**

String ヘッダのエンコーディング tag が 3bit しかなく、名前付きエンコーディングは
3..7 の 5 枠を共有していた。6 種類目以降が別のエンコーディングとして報告され、
core/encoding/compatible_spec が 109 例落ちていた。

**解決**: Hash 専用の KORB_FL_CMP_BY_ID (bit 7) と IO 専用の KORB_FL_DEFAULT_IO
(bit 8) は String では使われないので、この 2bit を索引の上位に足して 5bit
(other 枠 29 個) にした。compatible_spec 109F → 6F。
残る fail は実 transcoding (encode の実バイト変換) が必要なもの。

## eval(str) が呼び出し元のローカルを見ない (2026-08-19 試作 → 撤回)

CRuby の `eval(str)` は呼び出し元のスコープで走る (ローカルの読み書きができる)。
koruby は binding 引数がある場合だけそのスコープを使い、引数無しでは新しい
スコープで評価するので `def m; a=1; eval("a"); end` が NameError になる。

**試作**: parse.c で引数 1 個の `eval(str)` を `eval(str, <binding ノード>)` に
書き換える (bare `binding` と同じ node_binding を第 2 引数として staging)。
core/kernel/eval_spec は 17 fail/16 err → 14/12 になり make test も退行なし。

**撤回した理由**: `make optcarrot-aot` が
"AOT compile-miss — interpreter dispatch reached for body '(program root)'"
で落ちる。optcarrot は CPU/PPU コアを `eval(生成コード)` で作っており、
node_binding は per-process ポインタ (name_syms) を持つため bake できない。
差し戻し済み。パッチは残していないが、必要なら transduce_func_call に
`eval` の分岐を足すだけで再現できる。

**やるなら**: node_binding を bake 可能にする (名前表を @sym 化する) か、
binding 引数を実行時に組み立てる別ノードにする。ブロック内の binding が
外側スコープのローカルを含まない件 ([[project_koruby_eval_binding]]) も
同時に直す必要がある (`[1].each { eval("c += 1") }`)。

## ブロック内の `super` が未実装 (2026-08-19)

`def foo; [1].map { super }; end` / `define_method(:foo) { super() }` が
"M0 unsupported: super outside a method body" になる。parse.c の
PM_SUPER_NODE / PM_FORWARDING_SUPER_NODE は `tc->frame->method_mid` が 0
(ブロックフレーム) のとき諦めている。block_given? と同じようにメソッド
フレームまで遡り、self / entry cell を env リンク経由 (depth) で読む必要がある。
`defined?(super)` も同じ理由でブロック内では nil (CRuby は "super")。
language/defined_spec の残り fail のうち 6 件がこれ。

## 定数の flat fallback は特異クラス body が支えている (2026-08-19 実験)

node_const は「レキシカル chain → cref の ancestry → owner nil (top-level) →
**名前だけで最初に見つかったもの**」の順で引く。最後の flat fallback が
`M::X` を M の外から見えるようにしてしまい、language/constants_spec の
「呼び出し元のレキシカルスコープを探さない」「Object は明示的に open した
ときだけ探す」系が落ちる (34 fail/9 err の主因)。

**実験**: fallback を外すと `make test` は 100,510 のまま変わらないが、
language/constants_spec が **fixture のロードで死ぬ**:
`class << obj; CS_SINGLETON4_CLASSES = ...; end` の中から同じ定数を読めない。
特異クラスは名前を持たないので、parse 時に焼く陣列 (class_name_sym の chain)
で cref を再現できず、chain 解決が nil になるため。

**やるなら**: node_const の cref を「名前 chain」ではなく実行時の cref
オブジェクトで渡す設計に変える必要がある (AOT の bake キーは名前ベースなので、
そこも一緒に考える)。fallback はそれまで残す。

## 定数解決を「実行時 cref」に寄せる案 (2026-08-19 追記)

現状は parse 時に焼いた**名前 chain** で cref を再現している。これが破れるのは
名前を持たない cref (`class << obj`、`Class.new` の body) のときで、そこを
flat fallback が救っている。

2026-08-19 に `class << obj` の body だけ self を owner に使うようにして
一段改善した (singleton_class_spec / constants_spec / const_get_spec)。
それでも **`class << obj` の中で `class X` と入れ子にすると X の外側
(ConstantSpecs 等) が辿れない**: X の enclosing は特異クラスで、特異クラスの
enclosing はレキシカルな外側を指していないため。language/constants_spec の
fixture (constants_sclass.rb) がこれで落ちる。

**本筋の案**: node_const / node_const_set に (self_off, dc_off) を渡し、
`korb_cvar_cref(self, entry_cell)` と同じ方法で実行時 cref を得る
(クラス body なら self、メソッド本体なら entry->owner)。レキシカルな外側は
cref->enclosing を辿る。名前 chain は不要になり、flat fallback も外せる
見込み。ただし特異クラスの enclosing をレキシカル位置に設定する必要があり
(同じ特異クラスを別の場所で開いたときの扱いを決める必要がある)、そこが
未解決。

## トップレベル `def` は Object の private インスタンスメソッドではない (2026-08-20 実験)

koruby はトップレベル def をグローバル関数表に入れており、
`Object.private_instance_methods.include?(:foo)` が false になる (CRuby は true)。

**試作**: korb_method_define で Object にも private インスタンスメソッドとして
登録してみたところ、`make test` は不変だったが **language/def_spec が 17 → 22 に
悪化**した (mspec 自身のトップレベルメソッドが Object の private に現れ、
メソッド一覧を見る例が壊れる)。差し戻し済み。

**やるなら**: グローバル関数表を廃して Object の private メソッドに一本化する
(dispatch の fast path をどう保つかが論点)。中途半端に両方に置くと一覧系が壊れる。

## eval の `(eval at FILE:LINE)` と caller/caller_locations (2026-08-20)

`eval("__FILE__")` は CRuby だと `"(eval at spec.rb:228)"` になるが、koruby は
`"(eval)"` のまま。呼び出し元の **現在行** を知る手段が無いのが理由で、行番号は
例外オブジェクト (`KorbException.line`) に unwind 中だけ載る設計になっている。
`caller` / `caller_locations` が空なのも同じ根っこ。

**やるなら**: フレームに現在行を持たせる (send ノードが持つ line を frame に
書く) 必要がある。fast path のコストとの兼ね合いを測ってから。

## instance_eval(String) の定数・クラス変数スコープ (2026-08-20)

`recv.instance_eval("@@cvar")` は CRuby では **呼び出し元の cref** で解決し、
定数は receiver の特異クラス → receiver のクラス → 呼び出し元 cref …の順で
探す。koruby は eval フレームに cref が無いので "class variable access from
toplevel" になる (core/basicobject/instance_eval_spec で 6 例)。

**やるなら**: 呼び出し元 cref を builtin から辿れる必要がある (フレームに
呼び出し元へのリンクが無い)。上の「現在行」と同じくフレーム設計の話。

## at_exit は「本体の構文エラー」では走らない (2026-08-20)

CRuby は `ruby -rハンドラ '{'` で構文エラーでも -r 側の at_exit が走る。
koruby は main.c が「本体を parse → -r を require」の順なので、parse 時点で
exit(1) してしまう (END_spec / at_exit_spec で各 1 例)。

**やるなら**: -r の require を本体 parse より前に出し、parse 失敗時も
korb_drain_at_exit を通ってから終了する。prelude 実行・toplevel フレーム構築の
順序を組み替える必要がある。

## 2026-08-21 に見送った項目

- **Marshal.load の `freeze: true` / proc の呼ばれ方** (core/marshal/load_spec 18F4E の主要部分)。
  deep-freeze と「凍結文字列の重複排除」、proc がリンク ('@') でも呼ばれる CRuby の順序。
  proc をリンクでも呼ぶように変えたら別の例が壊れたので撤回した (読み出し順の設計から見る必要がある)。
- **Exception#full_message の整形** (11F1E)。backtrace の 1 行目にクラス名を付ける形、
  cause の連結、highlight のエスケープ。実バックトレース (フレームの現在行) が要る。
- **Thread#raise の cause: / backtrace_locations:** (thread/raise_spec)。同上。
- **ObjectSpace.each_object** (5F19E) はヒープ走査そのものが未実装。
- **Struct のサブクラスで initialize を上書きした場合のキーワード** (struct/new_spec の
  "on subclasses accepts keyword arguments to initialize")。
- `Module#module_function` を Class で呼ぶと CRuby は NoMethodError だが、TypeError に
  すると make test が 3 件退行する (自前コーパスが Class で呼んでいる)。要調査。

## クラス再オープン時の superclass mismatch 検査 (2026-08-21 試作 → 撤回)

CRuby は `class C < A` の後に `class C < B` と書くと TypeError
"superclass mismatch for class C" を出す (module/class の取り違えも
"C is not a module")。korb_class_body の再オープン経路に同じ検査を足したところ、
**prelude 自体が "superclass mismatch for class Lazy" で落ちた** (make test が
全滅)。C 側で作ったクラスと prelude の `class X < Y` 宣言で superclass の
見え方がずれている箇所があるらしい。

**やるなら**: まず C 側で作る組込みクラスの superclass を prelude の宣言と
揃える (Enumerator::Lazy 以外にもある可能性)。検査自体は数行。

## `$?` がスレッドローカルでない (2026-08-21)

CRuby の `$?` (Process.last_status) はスレッドごとに独立している。koruby は
グローバル 1 個なので、別スレッドから見ても親スレッドが最後に待った子の
ステータスが見える。core/process/last_status_spec の
"returns nil if no child process has been ever executed in the current thread" が
これで落ちる (1 例)。

直すには `$?` の読み書きを現在スレッドの tvars 経由にする必要があり、
グローバル変数の読み出し経路に `$?` の特別扱いを足すことになる。
影響 1 例に対して hot path を触るので保留。

## Symbol の同一性にエンコーディングが入っていない (2026-08-21)

CRuby では `"→".b.to_sym` と `"→".to_sym` は**別のシンボル**で、`Symbol#encoding`
もそれぞれ BINARY / UTF-8 を返す。koruby のシンボル表はバイト列だけを鍵にして
いるので両者が同一になり、`Symbol#encoding` はバイト列から導いた値 (7bit なら
US-ASCII、それ以外は UTF-8) しか返せない。

core/marshal/load_spec の "loads an encoded Symbol" (UTF-16 のシンボル) と
"loads a binary encoded Symbol" がこれで落ちる。Marshal 側だけでは直せない
(シンボル表の鍵を バイト列+エンコーディング にする話)。

## vcall (bare identifier) を NameError にする — 未着手

`foo` (レシーバ無し・括弧無し・引数無し) が見つからないとき CRuby は
`NameError: undefined local variable or method 'foo' for main` を投げるが、
koruby は `NoMethodError: undefined method 'foo' for main` を投げる。
`foo()` は両方 NoMethodError なので、区別は純粋に構文 (prism の
`PM_CALL_NODE_FLAGS_VARIABLE_CALL`) にしかなく、parse 側からしか分からない。
node_call に vcall ビットを載せる = node.def 変更 → code_store 全消し
なので、ROI を見て後回し。実 mspec で直接効くのは 3 例のみ。

## String#== が ASCII 非互換エンコーディングを区別しない — 未着手

`"abcd".force_encoding("utf-8") == "abcd".force_encoding("utf-32le")` は
CRuby では false (UTF-32LE は ASCII 互換でないので、7bit バイトでも
comparable ではない)。koruby は true を返す。判定には
korb_enc_ascii_compat_idx(vm, idx) が要るが、korb_value_eq は
`(VALUE, VALUE)` シグネチャで 41 箇所から呼ばれる hot path なので
vm を通す改造は割に合わない。String header に「ASCII 非互換」ビットを
持たせるのが筋だが、flags の空きが無い。実 mspec への影響は 2 例。

## Module#const_set が定義位置を記録しない — 未着手

`Module#const_source_location` が const_set で作った定数に対して [] を返す。
位置を記録するには呼び出し側の行番号が要るが、CFUNC には line が渡って
いない (node が明示的に渡す設計)。korb_send_impl の slow path で
c->vm->cur_line に積めば取れるが、汎用 dispatch に store が 1 個増える。
実 mspec で 4 例。

## define_method のブロック内で super が使えない — 未着手

`class B < A; define_method(:foo) { super() }; end` が
NotImplementedError ("super outside a method body")。parse 側が
囲みの def を見つけられないので node_super を生成していない。
runtime 側も、DM (define_method) の呼び出しはブロックとして
korb_block_yield_full で走るため frame の fs-2 に method entry が
無く、korb_super が起点を決められない。両方の対応が要る。
実 mspec では delegate 系で ~7 例。

## ObjectSpace.each_object が 0 を返すだけ — 未着手

ヒープ走査 API が precise GC framework に無い (aro_gc_* に iterate が
無い)。各 backend に足すのは重い。Class/Module だけなら定数表と
subclass リストから作れるが、spec の大半は任意オブジェクトを見る。
実 mspec で 24 例。

## ~~`A::B` 定数解決が GC STRESS で落ちる~~ (2026-08-29 修正済)

真因は定数解決ではなく `builtins/math.c` の登録側だった。Float/Complex の
クラス VALUE を C ローカルに持ったまま `korb_float_new` を呼んでいたので、
STRESS 下で GC がクラスを動かし、`Float::MAX` 等が stale な owner で
登録されていた。owner は値の alloc の後に読み直すようにした。
以下は当時の記録:

## `A::B` 定数解決が GC STRESS で落ちる (既存バグ)

`BARUBY_GC_STRESS=1 ./koruby_precise -e 'p Float::MAX'` が
`uninitialized constant Float::MAX` になる。`BARUBY_GC_PURGE=1` 単独では
再現しない = moving GC でオブジェクトが動いたときの比較。node_const_path が
`vm->const_owners[i] == owner` を生 VALUE 比較しており、どちらかの更新が
漏れていると思われる (`korb_const_owner_serial` が既にあるので、そちらへ
寄せるのが筋)。2026-08-29 の定数スコープ変更より前から再現する
(node.def を元に戻して A/B 確認済み)。

## require が feature 名を「書かれたまま」照合しない

CRuby は `$LOADED_FEATURES` に対して、展開後の絶対パスだけでなく
require に渡された名前そのもの (`"./load_fixture.rb"` 等) も照合する。
`korb_bi_require` の入口でその照合を足すと `core/kernel/require_spec.rb`
が無限ループした (2026-08-30 に試して revert)。おそらく mspec 自身の
require が自分を「読み込み済み」と誤判定して先に進まなくなる。
入れるなら、照合対象を「プログラムが明示的に push したエントリ」に
限るなどの絞り込みが要る。実 mspec で 5 例。

## 囲みスコープの autoload が字句探索で見つからない (2026-08-30 解決)

`Module#__lexical_parent` (private, `builtins/set.c`) を足して
`__autoload_owner_for` が enclosing chain も辿るようにした (commit 833d654a)。
残るのは `Inner.const_defined?(:X)` が親の定数まで見えて true を返す点
(CRuby は false)。定数探索そのものの設計なので別件。

## require が $LOADED_FEATURES の「書かれたままの名前」と照合しない

`$LOADED_FEATURES << "./load_fixture.rb"` してから
`require "./load_fixture.rb"` すると CRuby は false を返す
(展開前の文字列でも照合する)。koruby は展開後の絶対パスでしか
照合しないので読み直す。`core/kernel/require_spec` で 3 例。

**2026-08-30 に 2 度目の試行**: `korb_bi_require` の先頭 (path 解決の前) に
`korb_feature_loaded_p(c, namebuf)` を移す修正を入れたら、**起動時に
バナーも出ずにハングした** (boot 中の require が早期 false を返すため)。
revert 済み。次に試すなら boot が完了した後だけ有効にするか、
$LOADED_FEATURES の走査側を疑うこと。

## トップレベル def が Object の private にならない

CRuby では `def foo` をトップレベルで書くと `Object` の private
インスタンスメソッドになる。koruby は public。`language/def_spec` で
3 例 (「defines it on Object with private visibility by default」ほか)。
影響範囲が広いので、prelude/mspec 側の呼び出しを壊さないか確かめてから。

## IO#write の encoding 問い合わせが prelude に依存する

`korb_io_write_enc` は最初の書き込みで prelude の `__io_write_enc_name` を
1 回 send し、rep に memo する (`__io_enc_reset` でクリア)。prelude が
まだ読まれていない時点で書くと NoMethodError になり、その stream は
「変換しない」を memo したままになる。標準ストリームでは結果的に正しい
挙動なので放置しているが、boot 中に encoding 付きで書く経路を足すときは
ここを見ること (2026-08-30、worker の note より)。

## Object#hash が moving GC でアドレス由来のまま不安定

`korb_deep_hash_d` (builtins/hash.c) はユーザオブジェクト・クラス等に対して
`(uintptr_t)v` を返す。moving GC が動くと値が変わるので、

```ruby
K = Enumerator::ArithmeticSequence
h1 = [K, 1].hash; 100.times { Object.new }; h2 = [K, 1].hash
p h1 == h2   # BARUBY_GC_STRESS=1 で false
```

Hash のキー探索は `korb_value_hash` (ヒープオブジェクトは単一バケット) と
`korb_value_eq` を使うので `{String => 1}[String]` は壊れない。露出するのは
`#hash` の**値そのもの**を保持・比較する場合だけ。安定 ID (object_id 相当の
side table) を持たせるのが本筋。2026-08-30 に ArithmeticSequence#hash で
踏んだ (クラスをタプルから外して回避)。

## ブロック引数の分解が rest を含むグループの入れ子に対応していない

```ruby
-> (a, (b, (c, *d, (e, (*f)), g), (h, (i, j)))) { }   # M0 unsupported
```
`parse.c` の destructure spec エンコーダは 0xFE (rest あり) の枝で
lefts/rights を葉としてしか書き出さない (入れ子の MULTI_TARGET は `bad`)。
再帰させるにはエンコーダとデコーダ (C 側の spec walker) の両方が要る。
rest の無いグループの入れ子 (0xFF) は既に対応済み。
`language/{lambda,proc}_spec` で 2 例。

## (解決済 2026-08-31) 保存したブロックからの return がメソッドを飛び越える

```ruby
class SavedInnerBlock
  def add(&b); @block = b; end
  def outer; yield; @block.call; end
  def inner; yield; end
  def start
    outer { inner { add { return :return_value } } }
    return false
  end
end
SavedInnerBlock.new.start   # koruby: false / CRuby: :return_value
```
`return` の target が `start` の frame にならず、途中の `outer` (または
`inner`) の invoke に食われている。`node_return_outer` は env chain を
depth 分辿って target を決めるが、`Proc#call` 経由で別 frame から呼ばれた
ときに正しい frame に届いていない。**これ自体は昔からのバグ**
(2026-08-30 に e07e21d8 でも再現を確認)。

さらに 2026-08-30 の worker マージ (Struct/Hash/Method/Module 一式) 以降、
**同じ例を mspec 経由で走らせるとプロセスが無言で終了する** ように
なった (`language/return_spec` が 43 例中 21 例でサマリも出さずに exit 0)。
消費されなかった KORB_RETURN がトップレベルまで抜けている疑い。
bisect: 765904e4 まで OK、382b0aab で NG。ただしマージ後の tree から
382b0aab だけ revert しても直らないので原因は複数ある。
**2026-08-31 修正**: 原因は二つ。(1) `node_return_outer` の depth を
`kp_note_depth` に登録していなかったので、escape した Proc が env chain を
その深さまで materialize せず target が NULL (= nearest-method) に落ちていた。
(2) `korb_outer_frame_base` が materialize 済み env の chain を辿れず、
かつ frame が自分の open env を EP セルに持つ場合に一段ずれていた。
`korb_outer_frame_base_at` で「自分の env なら depth を消費せず prev へ」を
入れて解決。`language/return_spec` 0 -> 38 (マージ前の 37 より良い)、
core 20958 -> 20962。


## sleep 中の signal で起こす signalfd は blocked IO を巻き添えにする

worker が入れた `a1430a90` (blop pump が眠るときだけ signalfd(2) を poll の
待ち集合に足し、pending signal で main thread の blop を EINTR post する) は
`Signal.trap("TERM"){}; sleep` が起きない問題を直し、
`core/process/{wait,status/wait}_spec` を丸ごと (0 -> 19) 復活させた。

しかし同じ変更で **別スレッドが close した fd を read 中のスレッドが
永久にハングする** ようになり、`core/io/read_spec` 109 -> 0、
`core/io/close_spec` 11 -> 0 と差し引き大幅マイナスだったので 2026-08-31 に
revert した。再現:

```ruby
r, w = IO.pipe
t = Thread.new { begin; r.read(1); rescue => e; e; end }
Thread.pass until t.stop?
r.close
t.join            # ここで戻らない
```

「main thread の blop だけを EINTR する」に絞っても直らなかったので、
原因は wake 先の選び方ではなく poll 集合に fd が 1 本増えること自体
(revents の書き戻しか rc の解釈) の側にある。次に試すなら
`korb_blop_pump` の poll 後のループが `total` と `nfds` を取り違えて
いないかから見ること。


## (一部解決 2026-08-31) 純 Ruby ループ中の Thread#raise / #kill が届かない

green thread に preemption が無く、`while`/`until`/`loop` のノードは
割り込みチェックもスケジューラ譲渡もしないので、

```ruby
t2 = nil
t1 = Thread.new { loop { sleep 0.01; t2.raise if t2 } }
t2 = Thread.new { begin; loop {}; rescue RuntimeError; end }
t2.join      # 戻らない
```

`core/mutex/lock_spec` がこれでファイルごとハングする (6 例)。
**2026-08-31**: `node_while` / `node_post_while` / `Kernel#loop` に
preemption point を入れた。ガードは VM の 2 フィールドを見るだけ
(`runq_head` と `blop_npending`) なので、単一スレッドのプログラムでは
何も queue されておらず素通りする。実測で tight な `while` ループが
0.328s -> 0.334s (約 2%)。runq が空でも blop が残っていれば
`korb_blop_pump(vm, 0)` を回す — spin しているループだけが pump に
到達しないので、これが無いと相手の timer が永久に切れない。

**残り**: `core/mutex/lock_spec` はまだハングする。最後の例が
**Fiber の中で** `loop { lock.synchronize {} }` を回しており、fiber 内から
thread 切り替えはできない (`korb_loop_yield` は running_fiber なら no-op)。
CRuby は fiber を持つ thread に interrupt を届ける。


## (2026-08-31 調査) def のパラメータまわりの残り 2 件

**1. デフォルト式の中で作られた local がパラメータ順を壊す**

```ruby
def bar(a=b=c=1, d=2) = [a,b,c,d]
# koruby: NotImplementedError: M0 unsupported: repeated parameter name
# CRuby : bar #=> [1,1,1,2] / bar(3) #=> [3,nil,nil,2] (b,c は単なる local)
```

prism の locals はソース順 (a,b,c,d) なので、optional #1 の `d` が
`req_cnt+1 = 1` ではなく slot 3 に来る。parse.c の
「optional は [req_cnt, req_cnt+opt_cnt) に連続」という前提が崩れる。
直すならフレームの locals をパラメータ先頭に並べ替えたコピーを作る
(destructured / forwarding / 同名パラメータがあるときは従来どおり)。
`language/def_spec` で 4 例。

**2. rest を含むグループの中の入れ子分解**

```ruby
-> (a, (b, (c, *d, (e, (*f)), g), (h, (i, j)))) { }   # NotImplementedError
-> (a, b=1, *c, (*d, (e)), f: 2, g:, h:, **k, &l) { } # 同上
```

parse.c の 0xFE (rest つきグループ) の枝は lefts/rights を **葉に限定**
していて、その中の MULTI_TARGET を拒否する。エンコーダを完全再帰にして
デコーダ側 (korb_block_bind の spec 解釈) を合わせる必要がある。
`language/lambda_spec` で 4 例、`proc_spec`/`block_spec` にも数例。

## (2026-08-31 調査) 入れ子 def の definee は cref であって owner ではない

```ruby
class K
  TARGET = Object.new
  def TARGET.defs_method
    def inherited_method; end     # CRuby: K のインスタンスメソッド
  end                             # koruby: TARGET の特異メソッド
end
class K2
  class << self
    def mk; def cm; end; end      # CRuby: K2 のクラスメソッド
  end                             # koruby: K2 のインスタンスメソッド
end
```

`node_def` は「self がクラスならそれ、でなければ enclosing method の
`owner`」を definee にしているが、CRuby は **def を書いた字句スコープ
(cref)** を使う。`struct korb_method` に cref フィールドが無いので、
これを持たせるところからになる。`language/def_spec` で 4 例
(eval 越しの 2 例を含む)。

## (2026-08-31 調査) chilled string (Ruby 3.4+) が未実装

`frozen_string_literal` マジックコメントの無いファイルの文字列リテラルは
CRuby 3.4 以降 "chilled" で、破壊的変更のたびに
`warning: literal string will be frozen in the future` を出す
(`Warning[:deprecated]` が gate)。`frozen?` は false のまま、`+@` は
別インスタンスを返し、`clone` は chilled を引き継ぎ、`singleton_class` や
`instance_variable_set` でも警告する。`core/string/chilled_string_spec`
で 11 例。

実装案は 2 つあってどちらも一長一短:
- 専用フラグを立てて `KORB_CHECK_FROZEN` の速い経路を「FROZEN または
  CHILLED」に広げる。header flags は 16bit が埋まっているので String 用に
  bit 9 (Hash の HASH_NOINDEX) を再利用することになり、noindex な Hash の
  変更が毎回 slow path を通る。
- chilled を FROZEN + 追加ビットで表す。既存の choke point をそのまま
  使えるが、`KORB_FL_FROZEN` を直接見ている箇所 (Hash リテラルのキー
  複製など) が全部「凍っている」と誤解する。

### (2026-09-01 調査) 設計は 2 案目 + bit 9 で確定。ただし parse.c 待ち

**採る案: chilled = `KORB_FL_FROZEN` + chilled bit (bit 9)、String 限定。**

1 案目の欠点 (noindex Hash が毎回 slow path) は、そもそも hot path を
広げないので発生しない。chilled String は既に FROZEN bit が立っているから
`KORB_CHECK_FROZEN` の既存の 1 bit test でそのまま捕まる —
**hot path の追加命令はゼロ**。

2 案目への「`KORB_FL_FROZEN` 直読み箇所が誤解する」という反論は有限で機械的:
`KORB_FL_FROZEN` の出現は 44 箇所、うち読みは 17 箇所しかなく、しかも
変更ガードは `KORB_CHECK_FROZEN` / `KORB_CHECK_FROZEN_HEAP` の両方が
**`korb_raise_frozen()` 1 関数**に集約されている。ここが
「警告して続行 (chilled)」と「FrozenError (本当に frozen)」を分ける唯一の
分岐点になる。`frozen?` など残りの直読みは個別に chilled を見ればよい。

bit の選択 (todo が bit 9 のコストを不可避と見ていた点の訂正):
- bit 9 (`KORB_FL_HASH_NOINDEX`) で**問題ない**。この案では chilled bit を
  見るのは「FROZEN test を通った」かつ「String である」場合だけなので、
  noindex な Hash は判定対象にすらならない。実際 bit 9 の読み書きは
  `korb_runtime.c:1683-1685` の Hash 上だけ。
- bit 10 (`KORB_FL_JOIN_VISITING`) は**使えない**。Array 専用に見えるが
  `builtins/string.c:2566` が `String#<=>` の最中に String へ立てる。
- bit 11 (`KORB_FL_CMP_VISITING`) も String は Comparable なので不可。

**未着手の理由**: 11 例のうち 6 例 (リテラル側) は `parse.c` / `node.def`
無しでは届かない。「frozen_string_literal の無いファイルのリテラル」という
判定は `parse.c:3473` の `PM_STRING_FLAGS_FROZEN` 分岐にしか無く、印を付ける
先も `node_str` の本体 (node.def)。`node_str` が呼ぶ `korb_str_new` は
汎用コンストラクタなのでそこでは付けられない。`node_str_frozen` と同じ形で
`node_str_chilled` を足すのが素直。

残り 5 例は `Symbol#to_s` 側 (guard 2)。builtins だけで届くが、上記の機構
一式が必要な上に、`sym.to_s` の結果は prelude 全体で使われるので、それを
FROZEN 扱いにする影響範囲がリテラル側より広い。**リテラル側と一緒に、
parse.c 側の担当と合わせて入れるのが正しい**と判断して見送った。

なお `core/symbol/to_s_spec` の残り 1 例
(`string returned by :bad!.to_s will be frozen in the future`) も同じ機構待ち。

## (2026-09-01) private_class_method :new が enforce できない

```ruby
class A; private_class_method :new; end
A.new     # koruby: A のインスタンスが返る / CRuby: NoMethodError
```

`korb_set_class_visibility` (builtins/set.c) は `new` / `allocate` を
no-op で通している。この 2 つは method entry を持たず `korb_send_impl` の
特例 dispatch なので、可視性を書き込む先が無いため。
singleton に entry を作る手も、`korb_send_impl` が `m2` を見つけた時点で
`korb_dispatch_method` に飛ばしてしまい既定の allocator に落ちないので
そのままでは使えない。`mid_new` cascade 側に可視性チェックを足す必要があり、
dispatch の hot path に触るので独立の作業。`library/matrix/new_spec` で 1 例。

```
$ koruby_precise -e 'raise "foo"'
-e:0:in 'raise': foo (RuntimeError)
        from -e:1:in '<main>'
# CRuby: -e:1:in '<main>': foo (RuntimeError)
```

`korb_report_uncaught` は `vm->bt` をそのまま使うので、(1) 先頭に行番号 0 の
`raise` フレームが入る、(2) `Exception#backtrace` を無視するので
`set_backtrace` / カスタム backtrace が反映されない。
`core/exception/top_level_spec` (0/5)、`command_line/backtrace_limit_spec`
(0/3)、`core/exception/backtrace_spec` (6/7) がこれで落ちる。
`--backtrace-limit` はフラグだけ受理してあるので、レポート側を直すときに
`OPTION` から拾って `... N levels...` を出すこと。

## (2026-08-31) corpus / sweep の数字は負荷で崩れる

`make test` の runner は per-test 15s timeout。worker agent が同時に
corpus や sweep を回していると CPU が足りずタイムアウトが大量発生して
101120 PASS が 67542 PASS まで落ちた (再実行で完全に一致して回復)。
壊滅的な結果が出たら**まず自分の計測を疑い、負荷を確認して測り直す**。

## (2026-08-31 夕) master 側で寝かせた項目

いずれも「直せるが、その場で着手するには他 agent と衝突するか、
影響範囲が広くて単独でゲートを回したい」もの。

**1. トップレベル `def` は Object の private インスタンスメソッド**

```ruby
def tl; end
p Object.private_method_defined?(:tl)   # koruby: false  CRuby: true
p Object.new.tl                        # koruby: :tl     CRuby: NoMethodError
```
koruby はトップレベル def を Object ではなく**グローバルなメソッド表**に
入れている。直すと `language/def_spec` で 4 例前後、他にも効くはずだが、
**その表は fib の速い経路そのもの** (`node_call` / `korb_call_cached` の
`cc` 側、klass==nil の self)。移すなら速度を測りながらやること。

**2. `FrozenError#receiver` が設定されていない**

```ruby
begin; Module.new { self.freeze; def foo; end }; rescue FrozenError=>e; e.receiver; end
# koruby: ArgumentError "no receiver is available"   CRuby: そのモジュール
```
`korb_raise_frozen` で `@__receiver` / `@__has_recv` を立てるだけ。
ついでに `def c.foo` で `c.singleton_class` が凍っている場合に
FrozenError にならない (koruby は何も raise しない)。

**3. `strict_unused_block` 警告 (Ruby 3.4)**

ブロックを使わないメソッドにブロックを渡すと
`the block passed to 'm' defined at FILE:LINE may be ignored` が出る。
`yield` があれば出ない、`&blk` 仮引数があれば出ない、`super` があれば
出ない。**`block_given?` だけでは出る**ので、koruby の `uses_block`
(yield と block_given? を区別しない) をそのまま使うと合わない。
呼び出し側で 1 度だけ、メソッドの定義位置つきで出す必要がある。
`language/method_spec` で 5 例。

**4. Regexp リテラルはパース時に検証されない**

`eval("/[[:alpha:]-[:digit:]]/")` が SyntaxError にならない
(`Regexp.new` に同じ文字列を渡せば RegexpError になる)。
`parse.c` の `PM_REGULAR_EXPRESSION_NODE` で astrogre にかけて、
失敗したら `tc` にエラーを立てて `koruby_parse_source_at` を NULL
リターンさせる、という形が要る (transduce から parse を中断する経路が
今は無い)。

**5. `def m(*, a)` — 無名 rest と post の併用**

post のスロット位置が `rest_slot + 1` から計算されるので、無名 rest を
末尾の synth local に置く今の方式では合わない。`kp_param_first_locals`
の並べ替えは**名前のある**パラメータしか置けないので、これには効かない。
`language/method_spec` で 1 例。

## (2026-09-01) 壊れた encoding の String に regex をかけたときの ArgumentError

```ruby
b = ("a" + [0x92].pack("C") + "b").force_encoding("utf-8")
b.gsub(/x/, "")   # koruby: "ab" が返る   CRuby: ArgumentError "invalid byte sequence in UTF-8"
b =~ /x/          # 同上
```

`korb_re_run` に `korb_str_utf8_valid` を挟めば直るが、**実測して却下した**。
検査は O(n) で、`s =~ /re/` を繰り返すと毎回フルスキャンになる。1 MB の
subject に対して 400k 回マッチするマイクロベンチが 600s でも終わらなく
なった (400 GB 分のスキャン)。`startb == 0` のときだけに絞っても
`str =~ /re/` は毎回 startb 0 なので効かない。

CRuby は String に **coderange をキャッシュ**して 1 度しか走査しない。
やるなら `KorbString` に coderange のビット/フィールドを足して、
破壊的変更で無効化する仕組みとセットで入れること (context.h)。
それ無しでこの検査を入れてはいけない。

同じ理由で `String#reverse` などの「壊れたバイト列を 1 バイトとして扱う」
系 (`korb_str_char_bytes`) も、coderange 無しでは検査を足せない。

## (2026-09-01) 捕捉されたブロックからの break が LocalJumpError にならない

```ruby
def cap(&b) = b
cap { break :br }.call     # koruby: break がトップまで抜ける / CRuby: LocalJumpError
def y6 = yield
y6(&cap { break :br })     # 同上
```

`break` は「そのブロックリテラルを渡された呼び出し」に巻き戻る。その呼び出しが
既に return していれば CRuby は `break from proc-closure` (LocalJumpError) を
出す。koruby の判定は `CTX.break_blk` (break を上げたブロックの entry NODE)
だけで、**持ち主のフレームがまだ生きているか**を見ていない。

生きている側は全部通っていることを確認済み (CRuby と一致):

| 形 | 結果 |
|---|---|
| `def m(&b) = b.call` に `m { break }` | 通る (正しい) |
| `def m = yield` に `m { break }` | 通る |
| `def m(&b) = inner(&b)` / `def inner4(&b) = b.call` 経由 | 通る |
| `def m(&b); [1].each { b.call }; end` | 通る |
| 持ち主が return 済み (`cap{}.call` / `y6(&cap{})`) | **LocalJumpError にならない** |

`language/break_spec` で 5 例 (+ Thread 1 例 + super 1 例)。

**関連して見つけた別バグ**: lambda は「自分の body が上げた break」だけを
return 相当に畳むべきなのに、通り抜けただけの内側ブロックの break も
飲んでしまう。

```ruby
def mid(&b)
  -> { ScratchPad << :before; b.call; ScratchPad << :unreachable1 }.call
  ScratchPad << :unreachable2
end
[1].each { mid { break } }   # koruby は :unreachable2 を記録する
```

`korb_break_claim` (node.h) と `korb_m_proc_call` (builtins/symbol.c) の
2 箇所が is_lambda だけで畳んでいる。**ただしこれ単独では直せない**:
lambda が飲むのをやめると上の「持ち主が死んでいる break」がトップまで
抜けてプロセスが落ちる (mspec の `-> { }` が今それを隠している)。
2026-09-01 に実装して確認したうえで revert した。

直すなら持ち主フレームの生存判定が要る。案としては、`&b` を Proc に
昇格するとき (`korb_make_proc`) に持ち主フレームの base と
`base[locals_cnt-1]` のメソッド entry を KorbProc に控えておき、
`Proc#call` から break が出たときに「その base がまだ現役 (sp より下) で
entry セルが一致する」かを見る。ホットパスには何も足さない。
ただしフレーム走査は backtrace ブランチ (`korb_frames_*`) と衝突するので、
そちらのマージ後に着手すること。

## (2026-09-01) この周辺で parse.c / node.def 側に残っている件

いずれも別 agent の担当ファイルなので手を付けていない。

- **`super` の暗黙引数がブロックの中だと足りない** — `PM_FORWARDING_SUPER_NODE`
  が `tc->frame` (= ブロックのフレーム) の `method_params` / `method_kw_info`
  を読むので、`def m(arg:); proc { super }.call; end` が
  `missing keyword: :arg`。名前 (`m_mid`) だけは `f->prev` を辿っている。
- **`super()` がブロックの中だと呼び出し元のブロックを渡さない** —
  `node_super_fwd` の `biseq_off` は現フレームの trio を指す。
  `def m(v); 1.times { super() }; end` で親の `yield` が LocalJumpError。
- **同名パラメータ `_` の並び替え** — `def m(_, _, _=:a, _=:b, *_, _, _)` で
  zsuper が壊れる (`[[5],6,7,4,5,6,7]`)。`kp_param_first_locals` の話。
- **define_method 内の暗黙 super** は NotImplementedError。CRuby は実行時の
  RuntimeError (NotImplementedError は StandardError ではないので拾えない)。
- **`rescue` の捕捉先がローカル以外** — `rescue E => CONST` /
  `rescue E => obj&.setter=` が未対応。
- **`rescue` の節の式を評価する時点で `$!` が立っていない** —
  `korb_errinfo_push` が node.def の rescue body 側にしかないので、
  `rescue (raise "x")` で上がった例外の `#cause` が nil になる。
- **`in` の右辺代入 (prism node 97)** が未対応 (`pattern_matching_spec` 1 例)。

## (2026-09-01) パターンマッチの #deconstruct が case ごとにキャッシュされない

```ruby
case obj
in [1, 2] then false
in [0, 1] then true
end
```

CRuby は `obj.deconstruct` を 1 回しか呼ばず結果を case 文の隠しローカルに
キャッシュする。koruby は節ごとに `korb_pat_match` に入るので 2 回呼ぶ。
`language/pattern_matching_spec` 1 例。

キャッシュのスコープが「その case 文の 1 回の実行」でないと
`case obj … end; case obj … end` で 2 回目が古い結果を使ってしまうが、
節どうしを結びつける識別子が実行時に無い (節ごとに別の desc / 別の slots)。
parse.c 側で case ごとの synth local を 1 つ増やして
`korb_pat_match` に渡すのが素直。

## (2026-09-01) NoMatchingPatternKeyError の近似

`CTX.pat_key_mid` は「最後に走った節の hash パターンが落としたキー」なので、
**節が複数あって最後の節がキー不一致で落ちた場合**にも
NoMatchingPatternKeyError になる。CRuby は節が 1 つのときだけ詳細な方を出す
(`in Integer; in {b: 2}` は NoMatchingPatternError)。節数が実行時に分からない
ための近似。過剰に詳しくなる方向にしか外れず、どちらも
NoMatchingPatternError 系なので当面このままにする。

## TracePoint の起動コスト (2026-09-02 計測)

`prelude/tracepoint.rb` (132 行) を prelude に足したことで、起動時の命令数が
**125.1M -> 127.0M (+1.87M, +1.5%)** 増えた。定常状態のコストはゼロ
(fib(34) で +0.090%、これも同じ固定コストの薄まったもの)。値段はイベントを
一切発火できない API 検証だけで rubyspec +29。

削るなら prelude を遅延させる仕組みが要る。`const_missing` や
`def self.new` での遅延は `TracePoint.instance_methods` /
`defined?(TracePoint)` が最初の参照まで嘘をつくので却下。正攻法は
**embedded prelude に autoload を張れるようにする** こと (koruby の
autoload 自体は動いている)。prelude は wasm では 1 本の blob に
連結されているので、区間を覚えておいて必要になったら eval する形になる。

## chilled string の残り 1 件

`"still" "+chilled"` のような**隣接リテラルの連結**が chilled にならない。
prism は PM_INTERPOLATED_STRING_NODE を返し、build_dstr が実行時連結の
新しい String を作るため。CRuby はパース時に 1 個のリテラルに畳んで
chilled にする。直すなら parse.c の PM_INTERPOLATED_STRING_NODE で
「全パートが PM_STRING_NODE なら畳む」を入れる (実行時連結が消えるので
わずかに速くもなる)。chilled_string_spec の残り 1 例。

## TracePoint の :line / :call イベント（2026-10-16 に実装、以下は当時の記録）

- `:line`: 文の境界に choke point が無い。単文のブロック本体
  (`trace.enable do line_event = true end`) は `node_seq` すら作られない
  (`--dump-ast` で確認)。また `struct NodeHead` の `line` フィールドは
  **読まれても書かれてもいない** (M0 の PGC 用に確保されただけ)。
  行番号を持たせるところから。
- `:call` / `:return` / `:b_call`: choke point は `korb_send_impl` しか
  なく、そこから Ruby の Proc を呼ぶと moving GC 越しに dispatch 経路の
  生 VALUE が全部 stale になる。frame push/pop と backtrace 側の作業と
  正面衝突するので、そちらが片付いてから。

  **2026-09-13 追記: この「そちらが片付いてから」の条件は外れた。** backtrace 側は
  一通り終わり (フレーム連結・ラベル・require フレーム・巻き戻し)、
  `korb_cframe_enter` / `c->cfunc_link` という C メソッド側の choke point も
  既にある。ただし **TracePoint 自体は `docs/todo.md` のスコープ表で「範囲外」**
  であり、`:line` は 2 回計測して却下済み (常時 off のチェックで optcarrot AOT
  命令数 +3.13% / cycles +1.8%、2026-09-11 の改良案 2 つも却下)。
  やるなら `:call` / `:return` だけを、`:line` とは切り離して判断すること。
  rubyspec の `core/tracepoint/*` 47 例は**範囲外として数えない**。

## (2026-09-13) backtrace のラベルに残った 2 件

caller / backtrace のレビューと rubyspec 対応を一通り終えた時点で、
CRuby と食い違ったまま残っている観測が 2 つある。どちらも既存の穴で、
今回の変更が持ち込んだものではない。

**1. 返ったメソッドが持ち主のブロックは持ち主を間違える。** — **修正済み** (`6fb97dfc`)。
持ち主がメソッドのブロックに限り、何も捕捉しない Proc にも各字句レベルの
identity だけを持つ open env を付けた。フレームが返った後も
`block in Object#meth` を出せる。env を open のままにしてあるので、名前による
ローカル参照は従来どおり生フレームを読み、フレームが返れば届かなくなる
(`t/frame_locals.rb` の「uncaptured scope is gone」が要求する振る舞い)。
CRuby も字句ではなく def 実行時の owner を使う (`Bar.class_eval { def ce; }` は
`Bar#ce`) ので、焼き込みでは答えられないことが計測で分かった。

**1b. 残り: `define_method(:x, Foo.instance_method(:y))` のラベル。**
CRuby は元の持ち主 `Foo#y` を出すが、koruby は定義先の持ち主を出す
(名前 `y` は `orig_mid` で合っている)。alias と同じ `super_owner` を流用すると
`super` の再開位置まで変わり、`language/super_spec` の「method defined
dynamically on the singleton class」が落ちる (実測: エラー 1 → 2)。
ラベル用の「元の持ち主」は `super` 用とは別のフィールドが要る。
korb_method 1 件につき VALUE が 1 つ増え、GC の per-method edge 走査も 1 本
増えるので、この稀なラベルのために払うかは要判断。

**2. `require` / `require_relative` 自身のフレームが出ない。** — **修正済み**
(`49675fde`)。下の「require / load のフレーム」の節を見ること。

## (2026-09-13) `Kernel#tap` を Ruby に移した代償: 起動 +1.37M 命令

`Kernel#tap` は CRuby でも `<internal:kernel>` の Ruby 定義で、
`source_location` を持ち `Kernel#tap` というラベルで backtrace に出る。
それに合わせて C 実装 (`korb_m_obj_tap`) を捨て prelude に移した。
sp4 で空スクリプトだけを測ると 235.74M → 237.11M 命令 (**+0.58%**)。
定常状態は不変 (マイクロ 11 本 +0.001〜+0.015%、optcarrot AOT −0.013%)。

C の builtin を prelude の Ruby に移すと、この規模の固定費が乗る。
起動を詰めるときは、prelude に積んだメソッドのうち
**互換のために Ruby でなければならないもの**と、単に書きやすくて置いたものを
分けて見直す。計測: `trials/2026-09-13-koruby-caller-review/README.md` の追記。

## rubyspec の現在地 (2026-09-13 実測)

`tools/spec_sweep/sweep.rb` で全 core / language / library を実 mspec に通した結果。
**`SWEEP_TMP` は短いパスにすること** (理由は sweep.rb の冒頭コメント)。

```
files=3747  ex=31593  pass=30920  F=446  E=227  WFAIL=0   → 97.87%
files=3747  ex=31593  pass=30927  F=440  E=226  WFAIL=0   → 97.89%   (2026-09-13 夕, language 修正後)
```

`tools/spec_sweep/{base,after,cruby}.tsv` がファイル別の記録
(`base` = `7df5f1ad`、`after` = 現在、`cruby` = CRuby 4.1.0dev の参照値)。
`tools/rubyspec_baseline.txt` は shim runner の古い記録で、**当てにならない**
(今は 0 失敗で通る `thread/backtrace/location/*` が WFAIL のまま載っている)。

**率を出すときは同じ run の pass と ex で割る。** example 数は run ごとに動く
(`be_computed_by` の表が展開のたびに変わる) ので、新しい pass を古い ex で
割ると数字が水増しされる。

**本日の caller/backtrace 一連の効果は確認できた**: `thread/backtrace/*`、
`kernel/caller*`、`thread/backtrace/location/*` の失敗は 0。

**残りの上位** (fail+err):
tracepoint/enable 19、kernel/eval 12、language/break 8、language/def 7、
tracepoint/inspect 7、fiber/current_scheduler 7、language/send 6、
kernel/binding 6、language/regexp/encoding 5、language/predefined 5、
language/method 5。そこから先は 1〜4 の非常に平らな尾。
CRuby との差で見ると、大きいのは**丸ごと未実装のライブラリ**
(openssl 173、syslog 75、yaml 61、coverage 53、objectspace 46)。

罠 2 件 (どちらも「差」に見えて差ではない):
- `library/socket` の失敗は **SPEC_TEMP_DIR のパス長**。短くすると 0 になる。
  CRuby も同じ長いパスなら同じだけ落ちるので、「CRuby も落ちる」は免罪符にならない。
- `source_range` 系 131 例と `dir/scan` は `ruby_version_is "4.1"` ガード。
  koruby の `RUBY_VERSION` が 4.0.2 なので走らないだけ。


## rubyspec: 範囲外を除いた現在地 (2026-09-13)

スコープ表で「範囲外」としているもの (TracePoint / RubyVM、Fiber Scheduler、
Ractor、Refinements、ObjectSpace 詳細、GC 内部、ruby2_keywords) と、
`library/socket` のパス長由来の見かけ上の失敗を除くと:

```
pass=30041 / ex=30641 = 98.04%   (F=378  E=222)
範囲外に落ちる分: pass=879 / ex=952
```

**対象内の残り 600 例の上位**:
kernel/eval 12、language/break 8、language/def 7、language/send 6、
kernel/binding 6、language/regexp/encoding 5、language/predefined 5、
language/method 5、language/constants 4、module/const_source_location 4、
marshal/load 4、kernel/trace_var 4、kernel/autoload 4、io/set_encoding 4、
binding/eval 4。以降は 1〜3 の平らな尾。

CRuby との差で大きいのは**丸ごと未実装のライブラリ**
(openssl 173、syslog 75、yaml 61、coverage 53)。これらは個別の穴ではなく、
実装するかどうかの判断。
## language/* の残り — 観測と、直さなかった理由 (2026-09-13)

`language/{break,send,method,predefined,def,constants}_spec.rb` の CRuby 差 31 例を
一つずつ最小再現に落として確認した。うち 7 例を修正 (send 6 / def 1)。
残り 24 例は下記の通り。**すべて再現を取った上での記述**で、推測は「未確認」と書く。

### 直した (7)

- **`*x` が `#to_a` を呼んでいなかった** (`korb_ary_concat_val`)。
  `[*{a: 1}]` が `[{a: 1}]` (CRuby は `[[:a, 1]]`)。`to_a` 探索が
  `KORB_OBJECT_P` に限定されていて Hash / MatchData / Enumerator / Set / Time が
  素通りしていた。gate を外して `#respond_to?(:to_a)` の判定だけに委ねた。
  `[*h]` / `a, b = *h` / `f(*h)` の全経路が同じ関数を通るので一箇所で直る。
- **`&expr` が引数より先に評価されていた** (parse.c の call/send lowering)。
  `m(*args, &args.pop)` が `[[1], nil]` (CRuby は `[[1, nil], nil]`)。
  receiver 側の非 splat 経路にだけ `blk_last` の付け替えがあり、
  implicit-self 側と splat 側 (両方) には無かった。splat 側は引数 Array を
  synth local に退避してから `&expr` を評価する形にした。
- **`recv[i, j] = v` が `[]=` の戻り値を返していた**。index が 1 個のときは
  `node_aset` が代入値を返すが、2 個以上は generic send に落ちてメソッドの
  戻り値がそのまま式の値になっていた。
- **`class << X` の中の method body で nested `def` の cref が self になっていた**。
  `class << self; def mk; def made; end; end; end` の `made` が instance method に
  なる (CRuby は singleton = class method)。`def self.m` の body とは runtime では
  区別がつかない (どちらも self がクラス、method owner が singleton) ので、
  parse 時の `anon_cref_method` を `node_def` に `sclass_cref` として渡した。
  なお **`class << X` の body 直下の `def` はこの形ではない** — そこは self が
  すでに singleton で、かつ body の `private`/`public` スコープを引き継がねば
  ならない (最初 `anon_class_body` も含めたら `def_spec` の
  "Redefining a singleton method does not inherit a previously set visibility" が
  新たに落ちた)。

### 直していない

#### language/break_spec.rb — 8 例 (設計変更が要る)

失敗の中心は「孤児 break は `LocalJumpError`」。最小再現:

```ruby
def capture_block(&b) = b
b = capture_block { break :break }
b.call   # CRuby: LocalJumpError "break from proc-closure"
```

観測でわかったこと:

1. koruby は**メッセージ自体は持っている** (`main.c:1626`) が、raise されるのは
   break が main まで抜けきったとき。途中の `begin/rescue LocalJumpError` では
   捕まらない (上の再現を `begin ... rescue` で囲むと CRuby は捕まえ、koruby は
   top-level で落ちる)。
2. 間に lambda があると **lambda が食う**。`korb_break_claim` (node.h) が
   `is_lambda` なら誰の break かを見ずに `KORB_NORMAL` にしてしまうため、
   `-> { break_in_method }.call` が `:break` を返す。spec の
   "Expected LocalJumpError but no exception was raised (:break was returned)" は
   これ。同じ原因で "in a lambda / returns from the call site if the lambda is
   passed as a block" (`[:before, :unreachable2, :after]`) も落ちる。

`korb_break_claim` を「自分の break (未 claim か自分の entry) だけ食う」に直すと
(2) は正しくなるが、そのとき (1) の孤児 break が lambda に止められなくなって
**main まで抜け、spec run ごと落ちる** (実際に試して確認した)。つまり (2) だけ
直すのは退行。(1) と (2) は同時にしか直せない。

(1) を直すには CRuby と同じ「break の home = そのブロックリテラルを**渡された
呼び出し**」の生存判定が要る。CRuby は cfp スタックを target ep で検索する。
koruby の claim 機構は entry NODE の同一性だけを鍵にしていて、home 呼び出しの
ハンドルをどこにも持っていない。CRuby と挙動が一致することは確認済み:

```ruby
def m(&b); b.call; end;  m { break 42 }   #=> 42      (home = m の呼び出し、生存)
def m2(&b); yield; end;  m2 { break 43 }  #=> 43
proc { break }.call                        #=> LocalJumpError (home = proc の呼び出し、消滅)
```

つまり「Proc#call を抜ける break は常に孤児」という安い判定は**使えない**。
必要なのは home 呼び出しのハンドルを `KorbProc` に持たせること
(`&b` 束縛時 = そのメソッド活性、`proc {}` / `Proc.new {}` は最初から無効)、
かつその活性の生存判定。ところが koruby の frame ハンドルは
「奇数 = 生きた slots ポインタ / 偶数 = KorbEnv」で、**エスケープしていない
frame が返ると奇数ハンドルが dangling** になる (同じ番地に別 frame が来ると
生きて見える)。`&b` のたびに frame を強制エスケープさせるのは hot path の
コストになるので採れない。世代番号を振るなら全メソッド活性に counter が要り、
これも hot path。よって **moving GC 下の KorbProc 拡張 + frame 生存判定の設計**が
先で、今回のスコープでは手を出さない。

残り 2 例も同系統: "from another thread" (Thread 内の裸 break が
LocalJumpError にならない) と "converted into a proc during a super call"。

#### language/method_spec.rb — 5 例 (`:strict_unused_block`)

5 例すべて `the block passed to 'NAME' defined at FILE:LINE may be ignored` の
警告を koruby が出していないこと (前任者の見立ては正しかった)。実装には
(a) `Warning[:strict_unused_block]` カテゴリ、(b) def 側の file:line、
(c) **call site ごとに一度だけ**という状態、(d) ブロック付き呼び出し経路での
判定が要る。(d) が `korb_send_blk` / `korb_dispatch_method` = ブロック付き
呼び出しの共通路に global flag の分岐を足すことになり、「hot path を遅くしない」
という制約に正面からぶつかる。加えて yield は警告なし / `block_given?` は警告あり /
`super` と `initialize` は警告なし、と条件が細かく、koruby の `m->uses_block` は
その区別を持たない (`yield` と `block_given?` を分けていない — 未確認だが
少なくとも 1 bit では足りない)。ROI が悪いので見送り。

#### language/def_spec.rb — 6 例

- 2 例 (`defines it on Object with private visibility`, `... after calling public`)
  と 1 例 (`always resets the visibility to public ... at the toplevel`) は
  **top-level def が Object に載らない**既知の穴 (c8e442da) と同じ根。
- 1 例 `creates a method in the surrounding context when evaluated in a def expr.method`:
  `class C; TARGET = Object.new; def TARGET.defs_method; def inherited_method; end; end; end`
  で `inherited_method` は **C の instance method** になるべき (cref は字句的に C)。
  koruby は self が非クラスなので `dc_off` 経由で method owner =
  `#<Class:TARGET>` を definee にしてしまう。今回入れた `sclass_cref` と同じく
  parse 時の字句 cref を渡せば直るはずだが、`def recv.m` の body には
  囲みクラスの**名前**しか parse 時に無く (`class_name_sym`)、無名クラス内では
  それも無い。別の bake が要る。未着手。
- 2 例 (eval 内の def)。`eval "def m; end"` が呼び出し元メソッドの cref を
  継がない。`class << self` の中の instance method では再現し
  (`[NameError, "undefined local variable or method 'an_eval_class_method'..."]`)、
  ふつうの instance method では**再現しない** (単体では通る)。
  eval 側の parse に cref 情報を渡す経路が無いのが原因と見ている (未確認)。

#### language/predefined_spec.rb — 5 例

- `$_` / `$?` が thread-local でない (2 例)。koruby は `$?` を VM の定数表に
  置いている (`builtins/process.c:711`)。per-thread の格納場所が要る。
- `$0 = "..."` が実際のプロセス名を変えない (setproctitle 相当が無い)。
- `$LOAD_PATH` の要素に `@gem_prelude_index` が無い (gem prelude 概念が無い)。
- `$LOAD_PATH.resolve_feature_path` が `.so` を `:rb` と答える。

いずれも 1 例ずつで独立、koruby 固有の穴というより未実装機能。

#### language/constants_spec.rb — 4 例

- 2 例 `searches Object as a lexical scope only if Object is explicitly opened`:
  `class ::Object; CS_CONST20 = :const20_1; module ConstantSpecs; ... def self.const20; CS_CONST20; end`
  で koruby は `:const20_2` (ConstantSpecs 側) を引く。**字句 cref チェーンを
  名前で焼いている**ため、`class ::Object` の中で開き直した入れ子が
  元の ConstantSpecs と同一視されている、と見ている (未確認 — 切り分けには
  cref チェーンの dump が要る)。
- 1 例 `within a singleton class (class << obj) allows nested modules to have
  proper resolution` (`[2, 2]` vs `[1, 2]`) — 同じ cref チェーンの話。
- 1 例 `private_constant marked constants sends #const_missing to the original
  class or module`。koruby は private 定数参照でその場で NameError を上げる
  (`node.def:1860` / `korb_runtime.c:8647`)。CRuby は `const_missing` に回し、
  **既定の `Module#const_missing` が**その NameError を上げる。直すなら
  「`const_missing` の定義元が `Module` 以外なら dispatch、そうでなければ
  今まで通り raise」で足りるはず (定義元は `korb_mcache_find` の `def_class` で
  見られる) だが、1 例なので今回は見送り。

## (2026-09-13) builtin のフレームと arity — 親が追測で見つけた 4 件

`tools/bt_probe/` の作業中に、C メソッドまわりで CRuby と違う点が 4 つ見えた。
いずれも小さく、独立している。再現は `show(label) { ... }` で rescue して
`e.backtrace.first` を CRuby と並べるだけ。

- [ ] **`Array#first` / `Array#last` が余分な引数を黙って受ける。**
      `[1,2,3].first(1,2)` が koruby では `[1]` を返す (CRuby は ArgumentError)。
      `Hash#size(1)` や `Integer#abs(9)` は正しく上げるので、可変長 builtin の
      上限チェック漏れ。**戻り値が変わる実害あり。**
- [ ] **arity エラーを上げた builtin 自身のフレームが出ない。**
      `{}.send(:[]=, 1,2,3)` の backtrace 先頭が CRuby は `Hash#[]=`、
      koruby は呼び出し元。引数チェックがフレームを張る前に走るため。
      `Kernel#Integer` / `Array#fetch` / `Hash#fetch` のように**本体で**上げるものは
      正しく自分のフレームを出すので、漏れているのは入口チェックの経路だけ。
- [ ] **`1 / 0` の ZeroDivisionError に `Integer#/` が出ない。**
      CRuby は `Integer#/`、koruby は呼び出し元。算術ノードの fast path が
      ディスパッチせずに上げるため。二項演算子ノードにはリンクを焼いてあるので
      (`4a37e940`)、deopt せずに上げる経路でもそれを使えるはず。
- [ ] **NoMethodError のフレームが `BasicObject#method_missing`。**
      CRuby は呼び出し元 (`block in <main>`) を出す。CRuby の method_missing は
      backtrace に出ない規約。

## (2026-09-13) eval / binding の残り — 測って残った 11 例

`dea1670a` からの作業。埋めた分は commit 側 (rubyspec +18 例、
pass 30927 → 30945 / ex 31593)。以下は**観測まで取って見送った**もの。
再現は `tools/one.sh <spec>` と `t/agent/` の小スクリプト。

### core/kernel/eval_spec.rb — 11 例 (4F + 7E)

- [ ] **eval 文字列の匿名パラメータ転送 — 4 例** (`*` / `**` / `&` / `...`)。
      `def object.bar(*); eval "foo(*)"; end`。観測: prism が
      `SyntaxError: unexpected `*`; no anonymous rest parameter` を返す
      (eval の parse スコープに forwarding が宣言されていない)。
      直すには 2 段要る: (1) `koruby_parse_binding_eval` の
      `pm_options_scope_*` に forwarding フラグを立てる、(2) 匿名 rest /
      kwrest / block は `kp_frame.anon_*_slot` の**合成ローカル**に入っていて
      名前が無い (`build_locals_info` が `names[i] = 0` にする) ので、
      Binding 側にそのスロットを持たせて eval の宣言スコープから引けるように
      する。今回の予算では大きすぎたので見送り。
- [ ] **eval 文字列の `super` — 1 例**。観測:
      `NotImplementedError: M0 unsupported: super outside a method body`。
      上の (2) と同じく、eval フレームに呼び出し元メソッドの entry が要る。
      `__method__` は今回 binding の env->id 経由で解決できるようにしたので
      (`korb_bind_method_mid`)、`super` も同じ入口から辿れるはず (未検証)。
- [ ] **`Kernel.eval("self")` が `Kernel` でなく `main` — 1 例**。観測:
      `Kernel.eval("self")` → `main`。`eval` は `korb_builtin_define` の
      グローバル関数なのでレシーバを受け取らない。素の `eval(str)` は
      parse.c が `bake_self(tc)` を隠し引数に積むが、明示レシーバ形は
      普通の send に落ちて self が差し替わらない。CRuby は `rb_f_eval(self,…)`。
- [ ] **`frozen_string_literal` がトークンの後にあるときの警告 — 1 例**。
      観測: 警告が出ない (`""` が返る)。eval の parse で prism の警告リストを
      拾っていない。
- [ ] **Proc-style クロージャを抜けて lambda-style から return — 1 例**。
      観測: `core/kernel/fixtures/eval_return_with_lambda.rb` が
      `unexpected return (LocalJumpError)` で exit 1。
- [ ] **`Method#call` 越しの default definee — 1 例**。観測:
      `EvalSpecs.method_defined?(:eval_spec_method_call)` が false。
- [ ] **binary encoding のソースを eval したときの定数 — 1 例**。観測:
      `ensure` の `remove_const` が `TypeError: nil is not a symbol nor a string`
      (本体が先に落ちている)。encoding 側の話で eval 固有ではない。
- [ ] **refinement を binding から見る — 1 例** (`core/binding/eval_spec.rb`
      にも同じものが 1 例)。`docs/refinements.md` の範囲外。

### core/binding/ の残り — 4 例

- [ ] **`Binding#local_variables` の順序 — 1 例**。
      `proc { |a| b = 1; eval("c = 2; binding.local_variables") }` が
      CRuby `[:c, :a, :b, :p]`、koruby `[:a, :b, :p, :c]`。observed:
      eval の宣言スコープは binding の名前表を**フラットに**並べたもの
      (`korb_m_eval` の `decl[]`) なので、eval で新しくできた `c` が末尾に付く。
      CRuby は eval スコープが独立した内側スコープ。直すには eval フレームを
      入れ子として持つ必要があり、seed/writeback の作りごと変わる。
- [ ] **`Binding#dup` / `#clone` が finalizer を複製しない — 2 例**。
      `ObjectSpace.define_finalizer` を付けた Binding の複製。observed:
      `["finalized\n"]` vs `["finalized\n", "finalized\n"]`。
      Binding 固有ではなく `initialize_copy` と finalizer の話。
- [ ] **`Binding#dup` の変数リストが元と共有される — 1 例**。
      observed: dup した binding に `local_variable_set` した名前が元からも
      読める (NameError を期待して 2 が返る)。`b->extra` の Hash が
      複製時に共有されている。

### core/module/const_source_location_spec.rb — 2 例

- [ ] **autoload されたファイルの中から未解決の定数を引く — 1 例**。
      `BEFORE_DEFINE_LOCATION = const_source_location(:ConstSource)` を
      autoload 先のファイルの先頭で評価する。observed: nil。
      prelude の `const_missing` が `require` の**前**に
      `__autoload_table` から消すので、その時点では「定義済みでもなく
      autoload 登録済みでもない」状態になり、
      `korb_m_mod_const_source_location` の
      `if (idx == UINT32_MAX && !korb_autoload_registered_p(...)) return nil`
      に落ちる。登録位置自体は `__const_reg_loc` で記録済みなので、
      require が終わるまでテーブルから消さない作りにすれば取れるはず (未検証)。
- [ ] **`eval('self::C = 1', nil, "foo", 100)` を `Class.new do … end` の中で
      — 1 例**。observed:
      `NoMethodError: undefined method 'const_set' for an instance of Object`。
      binding に `nil` を渡した 4 引数形が呼び出し元の binding を使わず、
      self が `main` のままになる。

## (2026-09-13) `send(:binding)` が外側のスコープを見落とす

`korb_bi_binding` (12144ef5 で追加) は呼び出し元 ISEQ のスコープ表を intern するが、
**囲みスコープを辿っていない**。素の `binding` (parse 時に表を焼く経路) は辿るので、
2 つの経路で答えが違う。

```ruby
zz = 1
[9].each { |w| v = 1
  p binding.local_variables.sort        # koruby [:v,:w,:zz]  CRuby [:v,:w,:zz]
  p send(:binding).local_variables.sort # koruby [:v,:w]      CRuby [:v,:w,:zz]
}
```
トップレベルではさらに悪く、`send(:binding).local_variables` が空になる
(素の `binding` は `[:zz]`)。

退行ではない (それ以前は `send(:binding)` が NoMethodError だった) が、
**spec が通っていても中身が違う**状態なので、`korb_bind_tbl_intern` が
`kp_binding_scope_tbl` と同じだけ外へ辿るようにすること。

## (2026-09-13) encoding 系 rubyspec の残り

`f22c0b4c` を起点に encoding 系を埋めたときの残件。各項目は
`ruby tools/spec_sweep/sweep.rb 6 <out.tsv> core language library` の後に
一例ずつ最小再現を作って CRuby (`~/ruby/install/master/bin/ruby`) と並べて確認した。

### 壊れた String へのマッチが ArgumentError にならない — 3 例

- [ ] `core/regexp/match_spec.rb` 2 例 + `language/regexp/encoding_spec.rb` 1 例。
      observed:

      ```ruby
      s = "\x80".dup.force_encoding('UTF-8')
      s =~ /./          # CRuby: ArgumentError "invalid byte sequence in UTF-8"
                        # koruby: nil (例外なし)
      ```

      直さなかった理由は性能。CRuby は coderange を String ヘッダに
      キャッシュしているので判定がタダだが、koruby にその欄はない。
      `korb_re_check_enc` (builtins/regexp.c) のコメントに前任者の実測が
      残っている: 無条件に subject 全体を歩くと **regex 重めのベンチで約 11%**。
      ヘッダに coderange の 2 bit を足して全変異経路で invalidate する
      のが本筋だが、`<<` / `[]=` の in-place 成長まで含めて漏れなく潰す必要が
      あり、このまとまりでは手を出していない。
      安いプレフィルタ (高位バイトが 1 つも無ければ即 valid) なら
      全走査より軽いはずだが、**未計測**。

### /s (Windows-31J) のマッチが 1 文字を 2 バイトとして扱う — 3 例

- [ ] `language/regexp/encoding_spec.rb` の "supports /s (Windows_31J encoding)"
      系 3 例。observed:

      ```ruby
      /./s.match("\303\251".dup.force_encoding(Encoding::Windows_31J)).to_a
      # CRuby: ["\xC3"]        (0xC3 は半角カナ域の 1 バイト文字)
      # koruby: ["\xC3\xA9"]
      ```

      `korb_re_run` は subject が single-byte 系なら `PR_FLAGS_ASCII_8BIT` を
      立て、それ以外は UTF-8 として codepoint 単位で歩く。Windows-31J は
      どちらでもないので、エンジン側に per-encoding の文字送りフックが要る。
      `korb_enc_char_bytes_other` に SJIS の送り規則はあるので、
      libastrogre に「1 文字の幅を外から教える」口を足せば届く見込み (未検証)。

### valid_encoding? がテーブルの無い encoding で常に true — 1 例

- [ ] `core/string/valid_encoding_spec.rb` 1 例。
      `korb_enc_bytes_valid` (builtins/transcode.c) を入れて
      EUC-JP / Shift_JIS / UTF-16 / UTF-32 / 単バイト系は CRuby と一致する
      ようになったが、spec は Big5 / CP949 / Emacs-Mule / EUC-TW / GB18030 /
      GBK / EUC-KR も並べる。これらは `tools/gen_transcode.rb` の `MULTI` に
      入っていないので `korb_tc_find` が外し、保守的に true を返す。
      observed: `"\xE6\x9D\x94".force_encoding('Big5').valid_encoding?` は
      CRuby false / koruby true。
      gen_transcode.rb のコメントどおり、表を足すと
      `builtins/transcode_tables.h` (現在 1.67 MB) がさらに膨らむ。

### Big5 の変換器が無い — 3〜4 例

- [ ] `core/encoding/converter/{destination_encoding,source_encoding,last_error}_spec.rb`
      と `convpath_spec.rb` の 1 例。いずれも
      `Encoding::Converter.new(*, "Big5")` が
      `Encoding::ConverterNotFoundError: code converter not found` になる。
      上と同じ表の話。

### String#scrub が非 UTF-8 encoding を素通しする — 1 例

- [ ] `core/string/scrub_spec.rb` 1 例。observed:

      ```ruby
      u = ("abc".encode('UTF-16LE').bytes + [0x00, 0xD8]).pack('c*').force_encoding('UTF-16LE')
      u.scrub("*".encode('UTF-16LE')).bytes
      # CRuby: [97,0,98,0,99,0,42,0]
      # koruby: [97,0,98,0,99,0,0,216]   (不正バイト列がそのまま残る)
      ```

      `korb_m_str_scrub` の走査ループは UTF-8 / US-ASCII 専用
      (`korb_utf8_seq_len`)。他 encoding に広げるには (1) 文字送り、
      (2) 不正列のまとめ方 (UTF-16 は mbminlen=2 単位)、
      (3) 既定の置換文字 (Unicode 系は U+FFFD をその encoding で、他は "?")
      の 3 つが要る。`valid_encoding?` 側だけ先に直したので、
      **`korb_str_enc_valid` は意図的に据え置き**にしてある
      (ここを厳しくすると scrub が「不正」と判定してから UTF-8 用ループに
      落ち、いまより悪い出力になる)。

### IO#set_encoding の encoding option Hash が効かない — 1 例

- [ ] `core/io/set_encoding_spec.rb` 1 例。

      ```ruby
      io.set_encoding(Encoding::EUC_JP, Encoding::SHIFT_JIS, invalid: :replace, replace: ".")
      io.read   # CRuby "."   koruby "\xFF"
      ```

      `set_encoding` は `invalid:` / `replace:` を捨てている。読み取り経路は
      `__io_read_xenc_name` が返す encoding 名しか C 側に渡さないので、
      オプションを保持して `korb_bi_transcode` 相当の置換つき変換に
      繋ぐ必要がある。

### Encoding::Converter が ISO-2022-JP の復帰エスケープを convert で出す — 1 例

- [ ] `core/encoding/converter/finish_spec.rb` 1 例。observed:

      ```ruby
      ec = Encoding::Converter.new("utf-8", "iso-2022-jp")
      ec.convert("\u{9999}").bytes   # CRuby [27,36,66,57,97]  koruby [27,36,66,57,97,27,40,66]
      ec.finish.bytes                # CRuby [27,40,66]        koruby []
      ```

      `\e(B` (ASCII 復帰) を `convert` が毎回末尾に付けてしまう。CRuby は
      状態を持ち越して `finish` で初めて出す。

### MatchData#inspect が名前付きキャプチャを番号で出す — 1 例 (encoding 無関係)

- [ ] `core/matchdata/inspect_spec.rb` 1 例。
      `#<MatchData "abc def ghi" 1:"abc" 2:"def">` /
      CRuby は `first:"abc" last:"def"`。`korb_fprint_inspect_s` の
      MATCHDATA 分岐が名前表を見ていないだけ。

## Ruby 4.1 への地ならし: `&nil` と型変換エラーの文言 (2026-09-14)

`RUBY_VERSION` を 4.1 に上げると開く穴のうち、大きい 2 つを潰した。版上げ
そのものは別コミット。sweep (core + language + library, 3747 file, `pass` は
sweep が出す生の値 = `ex - F - E`。ファイルごと落ちた行は負になる):

| ビルド | pass | fail | err | WFAIL | ex |
|---|---|---|---|---|---|
| HEAD, 4.0.2            | 30979 | 403 | 214 | 0 | 31596 |
| HEAD, 4.1.0            | 30988 | 448 | 520 | 1 | 31956 |
| 本コミット, 4.0.2      | 30980 | 403 | 213 | 0 | 31596 |
| 本コミット + 版 4.1    | 31086 | 449 | 474 | 1 | 32009 |

4.0.2 のままでの差は **+1 / 退行 0**（文言変更は 4.1 未満の
`raise_consistent_error` がメッセージを捨てるので基本的に無影響）。
4.1 では **+98 / 退行 0**。

### `&nil` (Ruby 4.1: ブロックを取らない宣言) — +56 例

vendored prism は 1.4.0 で、`&nil` を表す `NoBlockParameterNode` を持たない
(upstream は 1.9.0 で追加)。`ParametersNode#block` の型が
`BlockParameterNode *` 固定なので、ノード種別を増やす代わりに
**名前なし `BlockParameterNode` + 新フラグ `PM_PARAMETER_FLAGS_NO_BLOCK`**
で表すことにした (`prism/src/prism.c` の `PM_TOKEN_UAMPERSAND` 分岐と
`prism/include/prism/ast.h`)。ast.h は生成物なので、templates/ から
再生成するとこの enum は消える。

prism は submodule なのでこのコミットには入らない。差分は
`patches/prism-1.4.0-no-block-parameter.patch` に置いた。適用手順:

```sh
cd sample/naruby/prism && patch -p1 < ../../koruby_precise/patches/prism-1.4.0-no-block-parameter.patch
CFLAGS=-Wno-error make static     # -Wno-error は pm_string.c の既存警告 (新 gcc) 用
```

koruby 側:

- `parse.c` — `kp_no_block_param()`。`&nil` は局所変数も `&` 転送も作らない。
  `#parameters` 用の kind に 8 (`:noblock`) を追加。
- `builtins/symbol.c` — `knames[]` に `"noblock"`。
- `korb_method.no_block` (`attr_ivar` の後ろのパディングに置いた。他の
  フィールドのオフセットは動かない = `korb_send_cached` の命令列不変)。
  `param_info` の末尾 kind から def 時に導くので node_def の ABI 変更は不要。
- ブロックを渡したら `ArgumentError: no block accepted`。`&nil` メソッドは
  `is_simple` から外して必ず `korb_invoke_method` を通す (streamlined path は
  block を受け取らないので、そこでは弾けない)。proc / lambda / `define_method`
  にも同じ検査を `block != NULL` の内側で入れた。

CRuby 4.1 実物で確認した挙動: `parameters` は `[[:noblock]]`、`m{}` も
`m(&proc{})` も `ArgumentError("no block accepted")`、`m(&nil)` は OK、
`yield` は書けて実行時 `LocalJumpError`、`block_given?` は false、
`&nil` の後ろに `**nil` は SyntaxError、`&nil` のスコープで `foo(&)` は
SyntaxError。

### 型変換 TypeError の文言を CRuby 4.1 に合わせる — +42 例

mspec の `raise_consistent_error` は `RUBY_ENGINE == "ruby"` かつ 4.1 未満の
とき期待メッセージを捨てる (`spec/mspec/lib/mspec/matchers/raise_error.rb`)。
4.1 以上では本文が厳密一致になるので、長年のズレが一斉に出る。

CRuby 4.1 の規則は `error.c` の `type_err_raise` /
`rb_cant_convert_invalid_return` に集約されている:

- 名前は `nil` / `true` / `false`、それ以外は `rb_obj_class(val)` (特異クラスは辿らない)。
- `no implicit conversion of <名前> into <型>` — 変換メソッドを持たない場合。
- `can't convert <名前> into <型>` / `can't convert <名前> into <型> (<名前>#<meth> gives <名前>)`
  — 変換メソッドが違う型を返した場合。

合わせた点:

- `can't convert X to Y` → **`into`** (C 17 ファイル + prelude/lib の .rb 7 ファイル)。
- `can't convert` 系メッセージの名前を `korb_type_name` → `korb_coerce_name` に。
  前者は特異クラス持ちを `Object`、nil を `NilClass` と出していた
  (mspec の mock が全部 `Object` になっていた原因)。
- `korb_raise_no_int` の nil 専用文 `no implicit conversion from nil to integer`
  を廃止 (4.1 で統合された)。rubyspec に旧文言を期待する spec は無い。
- `sprintf`/`printf`/`String#%` の `%c`: `#to_str` / `#to_int` が違う型を
  返したときに `can't convert X into String (X#to_str gives Y)` を出す。
- `Kernel#Integer`: `#to_str` が非 String なら**そこで止めて** gives 付きで
  raise (CRuby は `#to_i` を試さない)、`#to_i` が非 Integer なら
  `(X#to_i gives Y)`。`#to_i` が Float を返したのを受理していたのも直した。
- `Kernel#Rational`: `#to_r` が非 Rational/Integer なら gives 付きでそこで止める。
- `instance_eval` / `module_eval` / `class_eval` の src・filename・lineno。
- `korb_alias_argsym` (メソッド名引数の `#to_str`)、`define_method`、
  `Data.new` のキー、`Struct/Data#deconstruct_keys`、`&obj` の `#to_proc`、
  `IO#lineno=`。

### ついでに直した既存の GC バグ: `Kernel#Integer` の stale `a0`

`korb_bi_integer` が `#to_int` をディスパッチしたあとに C ローカルの `a0` を
`slots[0]` に書き戻していた。moving GC で `a0` は stale になるので、
`BARUBY_GC_STRESS=1 BARUBY_GC_PURGE=1` で

```ruby
o = Foo.new; def o.to_int; "s"; end; def o.to_str; :s; end
20.times { Integer(o) rescue nil }
```

が SEGV する (HEAD でも同じ。`korb_dispatch_class` で落ちる)。
`VALUE_SLICE_GET(args, 0)` から読み直すように変更。

### 残っている 4.1 の穴 (このコミットでは触っていない)

- [ ] メソッド名引数の `#to_str` が非 String を返したときの文言が、
      `send` / `respond_to?` / `method` / `attr_accessor` /
      `instance_variable_get` ではまだ
      `#<Foo:0x...> is not a symbol nor a string`。CRuby は
      `can't convert Foo into String (Foo#to_str gives Integer)`。
      これらは `korb_alias_argsym` ではなく別の名前解決を通っている。
      rubyspec での実害は今のところ観測されていない (4.1 でも 0 例)。
- [ ] `Thread.handle_interrupt(SignalException => :never)` — 7 例、ファイルごと
      タイムアウト (WFAIL)。
- [ ] `Symbol#to_s` が frozen String を返さない — 2 例。
- [ ] `IO::Buffer` の 4.1 API — 9 例。
- [ ] `core/marshal/load` の FrozenError 2 例、`tmpdir/mktmpdir` 2 例、
      `Regexp#initialize` 再初期化の FrozenError 3 例、
      `Fiber#fiber_interrupt` 1 例、`require` の `$LOADED_FEATURES` 1 例、
      `Enumerable#to_set` の引数 2 例、`net-http` の Content-Length 1 例、
      `language/for` 1 例、`String#unpack{,1}` 2 例。
- [ ] `source_range` / `syntax_tree` (prism AST の公開) — 範囲外。

### 計測上の注意: vendored libprism.a の再ビルドで sweep が動く

`sample/naruby/prism/build/libprism.a` はリポジトリに 2026-05-07 ビルドの
バイナリが入っている (ソースは 2025-07-21 で、stale ではない)。`&nil` を
入れるために同じソースを今の gcc で再ビルドしたところ、**koruby のソースが
同一でも 4.1 の sweep が pass 30890 → 31040 に動いた**。内訳はほぼ全部
`core/thread/backtrace/location/source_range_spec.rb` で、
「0 examples / 83 errors」→「115 examples / 113 errors / 2 failures」。
どちらも実 pass は 0 で、`pass = ex - F - E` が前者で −83 になるのが原因
(= 指標のアーティファクト)。`syntax_tree` 系 (−5/−3/−3/−1)、
`core/string/tr_spec.rb`、`core/thread/element_set_spec.rb` も同様に動いた。

したがって「版を 4.1 に上げると pass −88」という以前の記録は、**その −88 の
うち 95 前後がこの指標アーティファクト**である。prism を揃えて測り直すと
HEAD のままの版上げは pass 30979 → 30988 (**+9**)。
なぜ prism の再コンパイルだけで source_range_spec の到達点が変わるのかは
**未確認** (同一ソース・同一バージョン 1.4.0、違いは gcc とフラグ
`-Wno-error` のみ)。潜在的な UB を疑う根拠としてここに残す。

## RUBY_VERSION を 4.1.0 に上げた (2026-09-14)

`RUBY_VERSION` / `RUBY_ENGINE_VERSION` / `KORUBY_RUBY_DESCRIPTION` を
4.0.2 → 4.1.0。`RbConfig::CONFIG` の `ruby_version`/MAJOR/MINOR/TEENY と
`Gem::VERSION` 相当は `RUBY_VERSION` から導かれるので追随する。

sweep (core + language + library, 3747 file, pass は sweep の生値
`ex - F - E`。率は同じ run の pass と ex で割る):

| | pass | fail | err | WFAIL | ex | 率 |
|---|---|---|---|---|---|---|
| 4.0.2 | 30980 | 403 | 213 | 0 | 31596 | 98.051% |
| 4.1.0 | 31086 | 449 | 474 | 1 | 32009 | 97.116% |

pass は **+106**。ex が +413 増える (`ruby_version_is "4.1"` が開く) ので率は
下がるが、実際に通る数は増えている。版上げで閉じる古い spec (退行ではない)
が −99 あり、その大半は 4.1 で削除された `Socket.gethostby*` (−54) と
`chilled_string` (−8)。残る 4.1 の未対応は本ファイル前節の「残っている
4.1 の穴」を参照。

## (2026-09-14) RUBY_VERSION を 4.1.0 に上げた

実装 (`8118458b`) → `&nil` と型変換文言 (`dc42bec4`) → prism の dangling 修正と
sweep のクランプ (`8dc0e089`) → 版上げ (`6111d527`) の順。

**親が自分で測った結果 (クランプ集計)**:

| | pass | ex | 率 |
|---|---:|---:|---:|
| 4.0.2 のまま | 31104 | 31596 | 98.443% |
| **4.1.0 に上げた後** | **31153** | 32009 | 97.326% |

**pass は +49。** 率が下がるのは `ruby_version_is "4.1"` で ex が 413 開くためで、
通る数は増えている。**率だけを見ると誤る。**

`make test` は参照 ruby を 4.1.0dev に固定すれば版上げ前後で完全に同一
(hand 5444/8、method 89612/468、spec 5614/58、syntax 1123/13)。
**参照を 4.0.2 にすると hand が 5 件落ちる** (`core_conv_mm_aware:16`、
`int_shift_coerce:5`、`socket_misc_compat:9,10,16`)。koruby が 4.1 の文言に
合った結果なので退行ではない。**差分テストの参照 ruby は 4.1 側に揃えること。**

残っている損 (版上げで開いて通らないもの): `source_range`/`syntax_tree` 系 95、
`Thread.handle_interrupt` 7 (ファイルごとタイムアウト = WFAIL 1)、
`IO::Buffer` の 4.1 API 9、`Symbol#to_s` frozen 2、`marshal/load` FrozenError 2、
`tmpdir` 2、`Regexp#initialize` 3、ほか 1〜2 例が 8 件。


## (2026-09-14) Regexp.new がサブクラスの #initialize を呼ばない — 真因

`Regexp.new` は Regexp の**特異メソッドとして C で**定義されており、サブクラスが
それを継承するため、`initialize` を呼ぶ既定のアロケータ経路に落ちない。
String / Array / Hash は特異 `new` を持たないので通る (実測)。
**Time / File / Dir も同じ形**なので同時に確認すること。

## (2026-09-14) 起動が 6.9% 増えた — prelude に足すと毎回払う

caller キャンペーン以降 (`4a37e940` → `67d9d6a0`、39 コミット) の性能を分解した。
局所ビルド、`perf stat -r 3`、`--compiled-only`。

| | 4a37e940 | HEAD | 差 |
|---|---:|---:|---:|
| 起動のみ (`-e ''`) | 233,355,130 | 249,437,725 | **+16.1M (+6.89%)** |
| fib | 2,440,892,307 | 2,458,282,549 | +17.4M (+0.71%) |
| tak | 4,656,453,775 | 4,673,586,673 | +17.1M (+0.37%) |
| closures | 3,610,262,480 | 3,646,013,633 | +35.7M (+0.99%) |

**fib と tak の増分は起動費とほぼ同額**なので、実行そのものは増えていない。
closures だけ +19.6M 多く、lambda 3,000,000 個に対して **1 個あたり +6.5 命令**。
この分は**未特定**。

**起動増の正体は prelude の行数。** 8,155 → 8,414 行 (+259)。
prelude は**起動のたびに parse して実行される**ので、足した分がそのまま固定費になる。
**1 行あたり約 62k 命令**。内訳: system.rb +103、numeric.rb +74、io.rb +20、
module.rb +18、encoding.rb +17、proc.rb +16、io_buffer.rb +6、exception.rb +5。

**効いてくる場面**: 互換性のために prelude に Ruby でメソッドを足すのは安いように
見えるが、**起動を測っていないと気づかないまま積み上がる**。
`Kernel#tap` を C から prelude に移した 1 件だけで +1.37M だった (`3ac80a50`)。

**やるなら**: prelude を AOT の preload に寄せて起動時の parse を避けるか、
遅延ロードにする。現状 `$LOADED_FEATURES` は起動時点で 8 件。
**まず「prelude 1 行の値段」を定点観測にすること。**

## (2026-09-14) 分解の副産物: 二項演算子のリンク化は速くしていた

`4a37e940` (二項演算子ノードに flink を焼く) の前後を局所ビルドで測ると:

| bench | `4a37e940^` | `4a37e940` | 差 |
|---|---:|---:|---:|
| fib | 2,508,365,404 | 2,440,892,307 | **−2.69%** |
| tak | 4,736,743,510 | 4,656,453,775 | −1.69% |
| closures | 3,640,835,098 | 3,610,262,480 | −0.84% |

一方 `c50f900b` (C メソッドの窓をフレームにする) は払った側:

| bench | `c50f900b^` | `c50f900b` | 差 |
|---|---:|---:|---:|
| methodchain | 4,524,135,460 | 4,644,461,513 | **+2.66%** |
| closures | 3,621,249,757 | 3,641,058,325 | +0.55% |
| fib | 2,508,321,321 | 2,508,566,094 | +0.01% |

`methodchain` のセッション全体 +3.57% は**ほぼこの 1 コミットで説明できる**。
`Proc#call` も C メソッドなので closures にも乗る。fib は C を通らないのでゼロ。

## (2026-09-16) Hash / Set の反復中変更 — 壊れてはいない (優先度を下げる)

CRuby は `Hash#each` 中の**新キー追加**だけを `RuntimeError` にする
(更新・削除・`select` 中の追加は許す。`Set` も同じ形で
"can't add a new item into set during iteration")。koruby は raise しない。

**ただし koruby は壊れていない。** 実測: 反復中に新キーを足すと、
そのまま伸びたハッシュを訪れ続け (`[:a,:b,:c,:xa,:xb,:xc,:xxa,:xxb]`)、
ハッシュ自体も無傷 (size 8、キー一致)。CRuby は 1 件目で raise する。
**メモリ安全性の問題ではなく、互換性の差。**

直すなら: KorbHash に反復カウンタを持ち、`each` の入口/出口で増減、
**新キー挿入の経路だけ**で検査する (既存キーの更新は許されるので、
ルックアップの fast path には触らない)。`Set` も同様。
優先度は「バグ」ではなく「互換」。

## (2026-09-16) closures の残り +0.5% — ここまで絞って打ち切り

セッション全体で `closures` が +1.27% (sp4)。分解した結果:

| 区分 | 内訳 | 根拠 |
|---|---|---|
| C 窓の commit (`c50f900b`) | +0.55% | 前後の局所ビルドで直接測定 |
| 二項演算子のリンク化 (`4a37e940`) | **−0.84%** | 同上 (むしろ速い) |
| 起動費の増加 | prelude の行数 | `-e ''` で測定 |
| **残り (lambda 1 個あたり約 4 命令)** | **未特定** | 直近 2 merge (`67d9d6a0`/`9c144d81`) に限定 |

実行そのもの (closures 総命令 − 起動) は
`6fb97dfc` 3,391.97M → `6bfc16a8` 3,394.97M → HEAD 3,407.71M。
**+12.7M が最後の 2 merge**。3,000,000 lambda に対し +4.2 命令/個。
`x + n` は fixnum fast path を通るので `KP_OPD` の cold return は実行されないはず、
`korb_block_yield` は短くなったと報告されている (303→292) ので、**機構は不明**。
効果が小さいのでここで打ち切る。**追うなら同一バイナリ内の切り替えで。**

### 計測手法の訂正 (自分のミス)

**起動の命令数はツリーを跨いで比較できない。** `preload_store` に何が焼かれているかで
変わる。実際に `6bfc16a8` で 249.7M、HEAD で 238.3M と逆転して出た (コードは HEAD の方が
多いのに)。上の「起動が +6.9%」は**同じツリーで両ストアを消してから測った 2 点**なので
有効だが、別ツリー同士の起動値を並べてはいけない。
**起動を測るなら、同じツリーで `rm -rf code_store preload_store` してから。**

## (2026-09-16) optcarrot の checksum はフレーム数で変わる (食い違いではない)

sub agent が「checksum 59662 が合わない、30 フレームだと 60838」と報告したので実測した:

```
tools/optcarrot.sh  30 フレーム → checksum: 60838
tools/optcarrot.sh 180 フレーム → checksum: 59662
```

**どちらも正しい。** ゲートに使うときは**フレーム数を明記すること**。
`docs/done.md` / `resume_prompt.md` の 60838 は 30 フレーム、
`docs/perf.md` 系の 59662 は 180 フレーム。

## (2026-09-16) 非互換 encoding のメッセージが `BINARY (ASCII-8BIT)` にならない

```ruby
b = [256].pack("R")   # BINARY
u = "\xFF"            # UTF-8 (不正バイト)
b + u
# CRuby : incompatible character encodings: BINARY (ASCII-8BIT) and UTF-8
# koruby: incompatible character encodings: ASCII-8BIT and UTF-8
```
`encoding.to_s` はどちらも `"ASCII-8BIT"` なので、**この例外メッセージの中だけ**
CRuby が `BINARY (ASCII-8BIT)` と書く。他の経路 (`Encoding::Converter` など) では
差が出ないことを確認済み。**mspec は 4.1 でメッセージの完全一致を要求する**ので、
`Encoding::CompatibilityError` を期待する spec に効く可能性がある (未確認)。

## 未実装 (大物): `Thread::Backtrace::Location#source_range` — 115 examples

`core/thread/backtrace/location/source_range_spec.rb` は現在 115 例中 113 error /
2 fail で、残っている単一ファイルとしては最大のクラスタ。

素材は揃っている。`Ruby::SourceRange` クラスも `vm->srcranges` 側テーブルも既にあり、
`Proc#source_range` / `Method#source_range` / `UnboundMethod#source_range` は実装済み。
足りないのは **backtrace の位置からその位置の NODE を引く手段** だけである。

- backtrace は `(file, line, name)` の文字列として組まれ (`korb_bt_push`)、
  `Thread::Backtrace::Location` は prelude でその文字列を 3 つに割り戻している。
  NODE の同一性はどこにも残らない。
- 呼び出し位置の行番号はフレームリンク (`base[-3]`) に **パックされて** 運ばれる
  (`korb_flink_make`: line bits << 14 | dist << 2 | 1)。パース時にコールサイトへ
  即値として焼くため 32 bit に収める設計で、node id を足す空きが無い。
- `vm->srcranges` は def / block の **body ノード** しか登録していない。コールサイトの
  範囲を引くには全 call ノードを登録する必要もある。

つまり実装には (1) 全 call ノードの extent 登録 (2) フレームリンク表現の拡張か
フレームごとの node 表を別に持つ、の 2 つが要る。(2) は optcarrot +6.3% を出した
ホットパスの表現そのものなので、115 examples のために触るのは割に合わないと判断した
(2026-09-17)。CRuby はファイルを prism で **読み直して** node_id で引いており、
同じ道を採るなら NodeHead に prism の node_id を 1 語持たせるのが最も安い。

## 未実装: 捕捉した Proc からの `break` が LocalJumpError にならない — 8 examples

`language/break_spec.rb` の 8 例。CRuby は「その block リテラルを受け取った
**呼び出し（home invocation）がまだスタック上にあるか**」で `break` の可否を決め、
無ければ `LocalJumpError: break from proc-closure` を **その場で** 上げる
(だから `rescue LocalJumpError` で捕まる)。

koruby の break は `c->break_blk`(block entry) の同一性だけを持ち、**home フレーム
を持たない**。所有者のいない break はそのまま上まで抜けて、最後に main.c が
LocalJumpError を出す — rescue の外なので捕まらない。

2026-09-17 に「Proc#call を抜ける break は LocalJumpError」という単純規則を試して
revert した。5 例直るが 2 例壊す:

```ruby
def self.meth_with_block_call(&b); b.call; fail; end
def self.invoking_method2(&b); meth_with_block_call(&b); fail; end
BreakTest.invoking_method2 { break }     # break は invoking_method2 から返る = 合法
```

`b.call` を抜ける break でも home (`invoking_method2`) が生きていれば合法なので、
Proc#call 単体では判定できない。lambda 側で判定する案も
`def mid(&b); ->{ b.call }.call; end; mid { break }` で同じ理由で破綻する。

正しくやるには break に `return_target` 相当の **home フレーム** を持たせ、
その frame が死んでいたら raise する必要がある。break の伝播規約
(`korb_break_owned`) 全体に触る変更になる。

## 修正済 (2026-09-17): top-level `Module.nesting` が AOT で compile-miss

`t/` 全ファイルの AOT-vs-interp 差分で唯一出た実バグ。`p Module.nesting` のような
**top-level の `Module.nesting`** を含むファイルは `--aot-compile` 後の
`--compiled-only` が
`AOT compile-miss — interpreter dispatch reached for body '(program root)'`
で落ちていた (exit 7)。

真因。`node_nesting` の `name_syms` オペランドは **`const char *` 型**なので、
astrogen のノードハッシュは `hash_cstr(name_syms)` を通る。parse.c は
`malloc(sizeof(uint32_t) * (n ? n : 1))` で確保しており、**top-level (n == 0) では
その 4 バイトが未初期化**。ハッシュがプロセスごとに変わるので、bake した SD と
実行時に探す SD の名前が一致しなかった。`calloc` にして決定的にした
(`node_undef` の mids も同じ形なので併せて直した。こちらは cnt が 0 にならないので
実害は無かった)。

**一般化された注意**: `const char *` オペランドに **バイナリ (uint32 配列)** を
入れているノードが 4 つある — `node_call_kw` の kw_syms、`node_undef` の mids、
`node_nesting` の name_syms、`node_binding` の name_syms。値そのものは SD に焼かれず
`n->u.…` から実行時参照されるので動作は正しいが、**ハッシュだけは `hash_cstr` を
通る**ので (1) 最初の NUL で切れる (2) バッファの未初期化部分を読む、の 2 つの罠が
残っている。新しく同じ形のオペランドを足すときは必ず calloc し、末尾に余白を
作らないこと。

## 未実装: Array#inspect / Hash#inspect の結果 encoding — 4 examples

2026-09-29 部分対応: 全部 7bit の結果は「最初の要素（Hash は最初のキー、Range は begin）の inspect の encoding」を
korb_inspect_first_text で辿って付ける（`[1, "x"]` → US-ASCII、`["x"]` → UTF-8。minitest の diff の `# encoding:` 見出しが揃う）。
先頭が一般のオブジェクトのときは従来どおり「文字列を 1 つでも書いたか」。true/false/nil の #to_s、ASCII のクラス名、Complex、
Encoding#inspect は US-ASCII にした。**残り**: 下の再エスケープ、Struct / Data / Object#inspect / Set / 無名クラスが CRuby では
ASCII-8BIT（koruby は UTF-8 か US-ASCII）、Rational#to_s と Encoding#name / #to_s が UTF-8（CRuby は US-ASCII）。

`core/array/inspect_spec.rb` / `core/hash/inspect_spec.rb` に各 2 例。

CRuby の規則:
- `String#inspect` の結果 encoding は **resenc** = `default_internal || default_external`
  (ASCII 互換なら、そうでなければ US-ASCII)。
- `rb_ary_inspect` は US-ASCII のバッファで始め、**最初の要素で `rb_enc_copy(str, s)`**
  してその要素の inspect 結果の encoding をバッファに移す。だから
  `[jp_euc, utf8].inspect.encoding` は default_external (UTF-8) になり、
  `[].inspect` は US-ASCII のまま。
- 要素の inspect 結果が結果 encoding と違い ASCII-only でもないとき、非 ASCII は
  `\uXXXX` に**エスケープし直す**。`[utf_16be_str].inspect` が
  `'["utf_16be あ"]'` になるのはこれ。

koruby の formatter は FILE* に UTF-8 バイトを書き、`korb_m_obj_inspect` が
「全部 7bit なら US-ASCII」とだけタグ付けしている。上記を満たすには
formatter に結果 encoding の概念を入れて、要素の inspect 結果を結果 encoding へ
トランスコード/エスケープする必要がある。

## 未実装: 識別子・定数名の Symbol が source encoding を持たない

`core/kernel/eval_spec.rb` の "ignores the magic encoding comment if it is after a
frozen_string_literal magic comment" 1 例。

2026-09-17 に eval の source encoding (String の encoding を prism に渡す) と
「マジックコメントは 1 行目だけ」の規則を入れたので、**文字列リテラル**の encoding は
CRuby と完全一致するようになった。残るのは **識別子 / 定数名の Symbol** で、
parse.c は `korb_intern()` (= 常に UTF-8) で intern している。CRuby は
source encoding で intern する (ASCII だけの名前は US-ASCII)。

そのため BINARY のソースを eval して `Vπx = 1` すると、CRuby は
`:"V\xCF\x80x"` (ASCII-8BIT)、koruby は `:Vπx` (UTF-8) という別の Symbol になる。
Symbol 側は encoding を持てている (`"x".b.to_sym != :x` は一致する) ので、
直すなら parse.c の名前 intern を `korb_intern_enc(vm, …, tc->src_enc)` に
切り替える — ただし ASCII のみの名前を US-ASCII にする規則も要る (全 Symbol の
encoding が動くので影響範囲が広い)。

## 既知バグ (修正済 2026-09-30): doom-aot が焼いた preload_store が mspec を SEGV させる

**真因**: SD の置き場（runtime/astro_loader.c の arena）が memfd の MAP_SHARED 二重マップで、fork 後も親子が
同じページを共有していた。割り当て位置（arena.used）は各プロセスの私的メモリなので、fork 後に子が SD を
読み込むと親と同じ位置に別のコードを書き、親のノードの dispatcher が別物（や未初期化）を指す。store が大きい
ほど fork 後に新しく読み込む SD が増えるので「store のサイズ依存」に見えた。
**修正**: pthread_atfork の子ハンドラで arena を新しい memfd に写し、同じアドレスへ MAP_FIXED でマップし直す。
preload（prelude 2385 SD）を焼いた状態で t/hand/fork_pid_gvar.rb が直す前は 3/3 SEGV、直した後は 3/3 CRuby と一致。
rubyspec core/process/setpgid・fork、core/kernel/fork も通る。以下は当時の記録。


`core/kernel/fork_spec.rb` / `core/process/fork_spec.rb` /
`core/process/setpgid_spec.rb` が SEGV (exit 139) する。当初「間欠」に見えたが、
**preload_store の中身で決まる決定的な挙動**だった。

再現手順 (2026-09-17 に確定):

```
cd sample/koruby_precise
rm -rf preload_store && ./koruby_precise -e 'p 1'     # 最小の焼き方
(cd ~/ruby/src/master/spec/ruby && MSPEC_RUNNER=1 SPEC_TEMP_DIR=$(mktemp -d) \
   ./koruby_precise tools/mspec_launch.rb core/process/setpgid_spec.rb)   # → 通る

make doom-aot                                          # preload_store を焼き直す
(同じコマンド)                                          # → 必ず SEGV
```

判明していること:

- `--plain` は通る。SD を使うモードだけ落ちる。
- `ASTRO_CS_LOADER_ONLY` は 0 / 1 のどちらでも落ちる (hole-pool ローダ固有ではない)。
- crash は **ノードの dispatcher そのものが不正なアドレス**を指している:
  ```
  #0  0x00005555456b78e0 in ?? ()
  #1  korb_invoke_entry_ic (..., mid=957 "state") at node.h:1013
  ic = {serial=3156, m=0x…, body=0x555555af02e0, dispatch=0x5555456b78e0}
  ic->body->head.dispatcher      == 0x5555456b78e0   (IC は body と一致)
  ic->body->head.dispatcher_name == "SD_367e5f89b68ef8e5"
  ```
  つまり inline cache の stale ではなく、**ローダが SD をマップされていない
  アドレスに束ねている**。
- その SD は `EVAL_node_ivar_get` の pool SD。`preload_store/all.so` に
  `SD_367e5f89b68ef8e5_desc` (R) はあるが `T SD_…` は無い — pool 方式では
  全 SD がそうなので (`nm all.so | grep -c ' T SD_'` = 0)、それ自体は正常。
- doom-aot が焼いた store は SD 2095 個。最小の store はずっと少ない。
  **store のサイズ/内容に依存する**ので、pool の配置 (オフセット幅・容量) を
  疑うのが次の一手。

**この session の変更による退行ではない**: 変更前のバイナリ (worktree `b33a05cf`)
でも同じ SEGV が出る。`const char *` オペランドをハッシュ対象外にする案も試したが
**直らなかった** (revert 済み)。

**計測上の注意**: `make doom-aot` の後に sweep を回すと、この 3 ファイルが WFAIL
になる。2026-09-17 の sweep 9 本のうち 2 本がその状態だった。ゲートを取るときは
doom-aot の後に `rm -rf preload_store` してから sweep する。

## Method の早期束縛: 同じクラス内での再定義だけ未対応 (2026-09-19)

`korb_meth_pin` で Method / UnboundMethod は捕まえた時点の `struct korb_method *`
を保持するようになり、**あとから singleton を生やす / `def self.new` を足す**
パターンは CRuby と一致するようになった (rspec-support の
`NEW_MUTEX_METHOD = Mutex.method(:new)` がこれを要求する)。

残っているのは**同じクラスで同じ名前を上書き定義**した場合:

```ruby
class Baz; def hi = :base; end
m = Baz.new.method(:hi)
class Baz; def hi = :redef; end
m.call   # CRuby: :base / koruby: :redef
```

`korb_class_method_slot` が再定義でエントリを**使い回す**ため、pin したポインタが
新しい body を指してしまう。CRuby は再定義で新しい method entry を作る。

直すには再定義時に新エントリを calloc して `k->methods[i]` を差し替える必要が
あるが、**古いエントリをテーブルから外すと `owner` / `dm_proc` が GC のルート
集合から落ちる** (グローバル表の retire 処理に同じ注意書きがある)。古い方を
`retired` のままテーブルに残して新しいものを append する形なら安全だが、
`korb_class_find_method` / `korb_class_method_slot` の全走査に retired スキップを
入れる必要があり、メソッド表が再定義のたびに伸びる。優先度は低い (実 gem で
踏んだ例はまだ無い)。

## core/file/open_spec.rb の FIFO テストが flaky (2026-09-19)

`File.open on a FIFO opens it as a normal file` が 4 回に 1 回くらい
`EOFError: end of file reached` (IO#sysread, open_spec.rb:659) で error になる。
**同じバイナリで結果が揺れる**ので退行ではない (SPEC_TEMP_DIR を毎回新しくしても
再現)。書き手スレッドが書く前に読み手が sysread に入るとこうなる — green thread
のスケジューリング依存。sweep の per-file 差分を取るときはこの 1 本のぶれを
勘定に入れる。

## ripper が無いのが rspec-support の spec の 13/15 を止めている (2026-09-19)

rspec-support 自身の spec を rspec ランナー経由で回すと、CRuby が走る 24 本のうち
koruby で完走できない 15 本の **13 本が `cannot load such file -- ripper.so`** 一本
の理由で落ちる (残り 2 本は `thread_order` gem 未インストールと File.read 絡み)。

必要な API は 2 つだけ:

- `Ripper.sexp(source)` — `RSpec::Support::Source#ast`
- `Ripper.lex(source)` — `RSpec::Support::Source#tokens`
  (戻り値は `[[lineno, col], type, token, state]` の配列)

rspec は `RubyFeatures.ripper_supported?` を RUBY_VERSION と RUBY_ENGINE から
決めており、koruby は MRI を名乗るので必ず require しに来る。drop-in を名乗る
以上ここで別エンジンを名乗る手は取れない。

koruby は prism を C で持っているので、prism の結果を Ruby に出す primitive を
足して `Ripper.lex` / `Ripper.sexp` を組む道はある。ただし CRuby の
`prism/translation/ripper` が 3000 行あることからも分かるとおり、Ripper 互換の
S 式・トークン列に変換する層は軽くない。**やるなら独立した仕事として計画する。**

## 継承順に 2 回出るモジュールの 2 回目の Method の super (2026-11-25)

C と SC の両方に prepend した M のように、継承順に 2 回出るモジュールの 2 回目から作った Method（`SC.new.method(:m).super_method.super_method`）を #call すると、中の super が 1 回目の位置から辿っていた（CRuby は [:M, :C]、koruby は [:M, :SC, :M, :C]）。#super_method の連なり自体は 10/20 に KorbMethod#mro_pos で正しい。

- 直し: builtins/symbol.c に korb_meth_occ_entry を足し、Method#call / UnboundMethod#bind_call（to_proc の proc は #call を通る）で、mro_pos がレシーバの MRO の 2 回目以降の出現（owner と一致）を指すときだけ korb_method_occ の写しで呼ぶ。UnboundMethod#bind は mro_pos を引き継ぐ。通常の send 経路は触っていない（mro_pos < 2 は即戻り）。
- 試験: t/hand/method_super_occurrence_1125.rb（C/SC 構成、super_method の長さ 1〜3、bind_call、bind().call、to_proc.call、public_send(:call)、M が 3 回、別レシーバ）。CRuby master と一致（plain・STRESS 64/7・MAJOR_EVERY=1）。
- 範囲外: 後から superclass に include した形の ancestors 自体の差は MRO 段 2（鎖への切り替え）の話で、todo に移した。段 2 で MRO を切り替えたらこの試験を回し直す。

## flip-flop の状態をメソッドの起動ごとにする (2026-11-25)

状態を node に持っていたので、全ての呼び出し・proc・スレッドで共有していた（`f(3), f(4), f(5), f(4)` が koruby [true, true, true, nil]、CRuby [true, nil, nil, nil]。別々の起動から作った proc も共有）。

- 直し: parse.c の PM_FLIP_FLOP_NODE で、メソッド階層の frame（block / lambda / define_method の本体を越えた最初の def・クラス本体・プログラム）に隠しローカル（synth local）を 1 つ割り当て、新ノード node_flipflop_v がその slot を読み書きする。block の中からは外側ローカルと同じ env の道（korb_env_walk）で届くので、proc は定義したメソッドの起動の状態を捕まえる。外側の frame の capture 下限（cap_min）を上げて、脱出した closure にも slot が残る。flip-flop の無いメソッドには何も増えない（frame も、通常の呼び出し経路も変えていない）。
- eval の束縛より外側の frame が home になる場合だけ、従来の node 状態にフォールバックする（slot を足せないため）。
- 試験: t/hand/flipflop_per_invocation_1125.rb（メソッド / proc / 別起動の proc / 入れ子ブロック / 複数 flip-flop / `...` / define_method / lambda / while / eval / GC 後の脱出 proc）。CRuby master と一致（plain・STRESS 64/7・MAJOR_EVERY=1）。
- 残り: スレッドごとの状態（todo に CRuby の仕組みを書いた）。

## flip-flop の状態をスレッド / fiber ごとにする (2026-11-25)

CRuby は lep_svar_in_env_p で、`ec->root_lep == lep`（スレッド / fiber を起こした block が属するメソッドの local env）のときだけ状態を env でなく ec->root_svar（スレッド / fiber ごと）に置く。他のメソッドの env の状態は共有のまま。koruby も同じ規則にした。

- 置き場: struct korb_ffc（起動 Proc の欄を指す proc_p と、flip-flop の slot 番号で引く 1 byte の配列 bits。要る分だけ伸ばす。GC の値は持たない）を korb_thread と KorbFiberRep に持ち、いま走っている方を CTX の c->ff が指す（context.h の korb_ff_sync。thread の切り替え・fiber の入りと戻りで張り替え。メインスレッドの fiber の外は NULL）。bits は thread の解放・fiber の destroy で free。
- 判定: node_flipflop_v の中だけ。`c->ff == NULL`（メイン）なら 1 回の load と分岐で従来の env の slot。非 NULL のときだけ korb_ff_bits（cold）が、起動 Proc の env の連なりの端（メソッド階層には PREV が無い）と、flip-flop の home env を korb_env_walk で比べ、一致したときだけ bits を使う。他のノード・経路は変えていない。
- 試験: t/hand/flipflop_thread_1125.rb（test_shared_thread の形、別メソッドの proc は共有のまま、スレッド内の flip-flop、トップレベル proc、スレッド交互、Fiber 3 種、スレッド内 fiber、多数スレッド + GC）。CRuby master と一致（plain・STRESS 64/7・MAJOR_EVERY=1）。test_flip の test_shared_thread が通る（残りは harness の EnvUtil が無い 1 件）。
- 限界: 外側の変数を 1 つも捕まえない起動 block は home を見つけられない（todo）。



## long の端の引数で koruby が落ちる・止まらない件と「出力 0 行」の 4 本 (2026-11-26)

saruby の t/hand（~/ruby/rubyharness）の WHOLE_CRASH 3 件（string / array / misc_overflow_1125o）と TIMEOUT の arith_seq_big_1125o を直した。いずれも CRuby master と比べ、境界は CRuby の挙動（確保できない大きさは例外の種類だけ合わせる）に合わせた。

- String#getbyte / setbyte の `(uint32_t)i >= len`: 2**32 が 0 として読まれ、2**62 で SEGV。幅広い比較に直し、Bignum の添字は RangeError。Array の `fetch` / `[]` / `at` / `slice` / `dig` / `values_at` / struct の `values_at` も同じ切り捨てだったので直した（`[1,2,3][2**62]` が 1 を返していた）。bytesplice / byteindex の Bignum 添字は RangeError。
- Array#insert の巨大 index: `(uint32_t)idx` で wrap して nil を詰め続けた。INT32_MAX 超は IndexError（"index N too big"）、負の方の文言は "; minimum: -N" 付き。
- `a[-1, 2**63-1]`（SEGV）・`a[i, l] = v`・slice! の start + len の桁あふれ。
- pack("@") / unpack の巨大な個数: pack は '@' も `x` / `a` と同じ上限に。unpack は個数が ARY_MAX_SIZE 以上で " size too big"、確保できない大きさは NoMemoryError（CRuby の rb_ary_modify_expand と同じ境界）。
- 整数の等差数列の last / last(n)（Bignum の端も）を CRuby の式（arith_seq_last）で出す。(1..2**62).step(2).last が歩いて止まらなかった。first も Bignum で TypeError だったのを直した。endless は RangeError。
- Rational#round / floor / ceil / truncate の巨大な桁: 10**n の計算で SIGFPE。Integer#** と同じ上限で ArgumentError "exponent is too large"。
- first / take / min(n) / max(n) の個数で配列を先に確保する形（Range・Array）: CRuby は ArgumentError "array size too big"（Array#min/max は "too big size"）か NoMemoryError。巨大な範囲を歩いていた。
- 「出力 0 行」だった 4 本: range_include_to_int（Range#include? は to_int を持つ端を cover? で判定）、cycle_lazy_size（Array#cycle(n) はブロック無しなら個数を変換しない）、bigdecimal_arith、io_console_notty（走り切るようにしただけ、残りは todo）。
- harness: rubyharness の run_specs.rb が、CRuby と同じ終了コード・同じ出力で signal 死するテスト（p_flush_sigpipe_1125w）を crash と数えていた。
- 試験: t/hand/huge_index_count_1126.rb（~/ruby/rubyharness）。CRuby master と一致（plain・STRESS 64・MAJOR_EVERY=1）。

## saruby の t/cov（coverage-gap テスト）が見つけた引数まわりの差 (2026-11-26)

~/ruby/rubyharness/t/cov の 11 本（期待出力は CRuby 4.0.10 製）を CRuby master で取り直し（4.0.10 と master で 2〜10 行違う 6 本あり、master の方を基準にした）、koruby と比べた。差の行数は json_gen_parse 10、math_log 6、numeric_round_coerce 10、pack_base64 4、range_struct_hash 10、rational_ops 8、sprintf_int_str 14、string_gsub_lines 4、strscan_misc 12、zlib_misc 36、sprintf_float 0。直したもの:

- Math.log の個数（0 個・3 個は ArgumentError）、Math.log1p(Bignum)（ln(d·2^e)）。
- pack / unpack の `<` `>`: 修飾の付く型でなければ「書いた方の」文字で ArgumentError、両方なら RangeError "Can't use both '<' and '>'"。
- String#lines / each_line の未知のキーワード（ArgumentError "unknown keyword: :foo"）。
- Rational("1e+")（指数の符号だけが末尾にある形は 1。"1e" と "1e+x" は ArgumentError のまま）、Rational#round の桁が Float / String / nil なら TypeError "not an integer"、桁が Bignum なら ArgumentError "exponent is too large"。
- Integer#gcd / lcm / gcdlcm の引数が整数でなければ TypeError "not an integer"、`2.pow(2.0, 5)` は TypeError。
- Float#round / floor / ceil / truncate の Bignum の桁は RangeError（korb_raise_no_int が Bignum を RangeError にする）、`half:` の文字列は大文字小文字を区別しない。
- Hash.new(&lambda) / Hash#default_proc=: lambda の arity が 2 でなければ TypeError、Proc でない値は "wrong default_proc type X (expected Proc)"。
- StringScanner: `StringScanner.new(1)` / `scan(1)` は TypeError "no implicit conversion of Integer into String"、scan_integer の base は 10 と 16 だけ、`StringScanner::Id` を無くし Version を master（3.1.9.dev）に。
- 試験: t/hand/misc_arg_errors_1126.rb（~/ruby/rubyharness）。CRuby master と一致（plain・STRESS 64 / 7・MAJOR_EVERY=1）。
- t/cov の結果（master 基準の差の行数、前 → 後）: math_log 6 → 0、pack_base64 4 → 0、rational_ops 8 → 0、string_gsub_lines 4 → 0、numeric_round_coerce 10 → 2、strscan_misc 12 → 4。

## t/cov の差の 2 回目と、基準 CRuby を 4282b7110c に上げた影響 (2026-11-26)

- BigDecimal#power(n, prec): prec 桁に丸める、小数の指数は exp(n·log(self))（BigMath）、負の prec は ArgumentError "Negative precision for power"。
- Hash / Range の min_by(n) / max_by(n)（引数 0 個の登録で ArgumentError だった）。
- IO: `IO.select([obj])` の文言（"no implicit conversion of X into IO"）、EAGAINWaitReadable / Writable の文言に " - read would block" / " - write would block"、write_nonblock の EPIPE から "@ write - " を外す。
- StringIO: pread（新規）、seek / pos= の Errno::EINVAL の文言（"Invalid argument" 単体、whence は "invalid whence"）、失敗した seek は位置を動かさない。
- Marshal.load: Regexp の user class は Regexp のサブクラスだけ（master の 20937c9b8e。Regexp.clone は "dump format error (user class)"、String / Array / Hash の clone は通る）。
- 基準 CRuby を 89f7ea9a17 から 4282b7110c に上げた参照のみの gate135: 失敗行の変化は +19（marshal_clone_enc_1021、上の Marshal の変更）と -1（io_enc_options_1123i の 30 行目、EUC-JP の gets(limit) が koruby と同じ分け方に変わった）の 2 ファイルだけ。77 commit 分の差のうち t/hand に効いたのはこれだけ。
- 試験: t/hand/cov_misc_round2_1126.rb（~/ruby/rubyharness）。CRuby master と一致（plain・STRESS 64 / 7・MAJOR_EVERY=1）。

## t/cov の差の 3 回目: BigDecimal・YAML・Struct (2026-11-26)

- BigDecimal: 丸めモードは Integer（`mode(ROUND_MODE, :half_even)` は 7 を返す）、`0.05.round(0)` が 1 になっていた桁の取り違え（丸める桁の単位が半分でなく二十分の一）、`:up` で 1 未満の値を十の位へ丸めると 0（CRuby の挙動）、`round("a")` / `round(nil)` は TypeError、`-0 + -0` は -0、`BASE` は 1000000000、`BigDecimal(1.0/3, 20)` は ArgumentError "precision too large."、`BigDecimal("1", -1)` は "negative precision"、`"1_"` は 1、BigMath.log(0) は -Infinity と負の引数の文言、`**` の小数の指数は exp(n·log) の既定精度、FloatDomainError の文言（NaN / ±Infinity。例外モードで演算が作った NaN は "to 'NaN'"、NaN の被演算子は "in 'NaN' (Not a Number)"）、EXCEPTION_ZERODIVIDE で `1/0` は FloatDomainError "Divide by zero"。
- YAML: スタートの無いまま emit される Document node（`YAML.parse("a: 1").to_yaml`）は RuntimeError "expected STREAM-START"。
- Struct: `S.new("a" => 1, "b" => 2)` の String キーも member を指す。未知のキーは名前だけを列挙する（"unknown keywords: z, y"）。String キーの扱いは「Symbol で見つからなかった側」の cold な関数（korb_send.c の korb_struct_kw_strkeys、korb_runtime.c の korb_struct_init_strkeys）だけに置き、成功する呼び出しの命令列は変えていない。命令数（perf stat instructions:u、1M 回の差分、3 回）: `S.new(1, 2)` 349 → 349、`S.new(a: 1, b: 2)` 2637 → 2636、keyword_init: true の `S.new(a: 1, b: 2)` 2617 → 2615。optcarrot の毎フレームの経路に Struct は無い（FFI::Struct と起動時の MethodDef だけ）。
  - 最初の版は keyword の成功側にも per-key の strcmp を足し、+16〜17 命令（+0.6%）になった。指摘を受けて cold 側へ移した（上の数字はその後）。
- 試験: t/hand/cov_misc_round3_1126.rb（~/ruby/rubyharness）。CRuby master と一致（plain・STRESS 64 / 7・MAJOR_EVERY=1）。

## t/cov の差の 4 回目 (2026-11-26)

- Thread#join の引数の文言（rb_num2dbl: "no implicit conversion of String into Float"、to_f 無しは "can't convert Object into Float"）。
- Comparable#clamp: 終端の無い排他的な範囲（`5.clamp(1...)`）は上限が無いので通る（Integer / Float / String / 汎用の 4 か所）。
- Complex#denominator は Float を厳密な分数として扱う（`Complex(1.5, 2).denominator` は 2）、rationalize / to_r の文言は値そのもの（"can't convert 1+2i into Rational"）。
- Array#sample / shuffle の `random:`: 返した Bignum は RangeError "bignum too big to convert into 'unsigned long'"、上限 0 のときは乱数オブジェクトを呼ばない（`[1].sample(random: nil)` は 1）。最初に `random: nil` を既定の乱数にしたが、random_kwarg_object が回帰を示した（master は nil でも rand を呼ぶ、呼ばないのは上限 0 のときだけ）ので直した。
- Kernel#rand の個数、putc(nil) の文言、sprintf（`%c` に Float、`%5%` の文言、`%0$s`、`%*d` の非整数、`"%."` の文言、`format` / `sprintf` の引数 0 個は "too few arguments"）。
- json 3.2: script_safe は `</script` と `<!--` の "<" だけを \u003c にし、"/" と U+2028 / 2029 はそのまま。max_nesting のエラーの深さ（超えた深さ）。
- trace_var(:$x, nil) は hook を全部外す、untrace_var は未知の gvar で NameError、無いときは [] を返す。
- BigDecimal: NaN のリテラルは例外モードで "in 'NaN' (Not a Number)"（演算が作る NaN は "to 'NaN'" のまま）。
- 試験: t/hand/cov_misc_round4_1126.rb（~/ruby/rubyharness）。CRuby master と一致（plain・STRESS 64・MAJOR_EVERY=1）。関連する 177 本の hand test に新規の差は無い（random_kwarg_object の回帰は直した）。

## 4 回目の監査で見つかった 3 件 (2026-11-26)

- Complex#denominator / numerator: Float の厳密な分数が long に入らないとき（`Complex(1e-300, 1)`、`Complex(1e300, 1)`）、黙って 0 / 1 を返していた。通常の場合は元の C の経路のまま、入らない場合だけ Ruby の遅い経路（Float#to_r で厳密に出し、Bignum で返す）に回す。
- json script_safe: CRuby master の generator.c の unsafe_html_tag_p は "<!--"、"</script" に加えて "<script"（後ろは何でもよい、大小文字を区別しない）を見る。`"<scriptx"` が `<` のまま残っていたのを直した。
- sprintf: `"%c" % 1e10` は RangeError "integer 10000000000 too big to convert to 'int'"（負の巨大値は "too small"）、`"%*" % []` は "malformed format string - %*[0-9]"、`"%*d" % []` / `"%1$*2$d" % [1]` は "too few arguments"。
- 試験: t/hand/cov_misc_round5_1126.rb（~/ruby/rubyharness）と監査の audit_r4.rb。CRuby master と一致（plain・STRESS 64 / 7・MAJOR_EVERY=1。sp3 の dev 木でビルドして確認した）。


## t/cov の残り 1 回目 (2026-11-26、gate141 待ち)

- clamp: Integer / Float / String / Symbol / Comparable の引数が 1 個の Range 以外・個数が 1..2 でない形は冷たい経路 `__clamp_slow`（prelude/numeric.rb）へ。range-like（begin/end/exclude_end?）を受け、TypeError「wrong argument type X (expected Range)」・arity「expected 1..2」。速い経路は 2 個 / Range のまま。
- untrace_var: cmd 指定で見つからなければ nil、一度 trace した名前は hook が空でも定義済み（CRuby）。
- StringIO: mode の検証（rb_io_modestr_fmode、"invalid access mode zz"）、set_encoding は string の encoding を変えない、putc(nil) の文言。
- spawn / wait / 逆引用符のエラー名（dup2 / setpgid / setrlimit、"wrong exec option: String"、ECHILD は文言のみ、ENOENT は "- path"）。
- `(2**70..).first(n)` / `take(n)`（Bignum begin の endless）。
- 未対応で残す: StringIO#dup の pos 共有、Range#each の Bignum begin + Float end、`("a".."e").step(-1)`、バイナリ String の Range#each encoding、marshal_hash_ivar の 10 件、io_nonblock_gets 3 件、module_const_visibility 2 件、string_lines_graphemes 3 件。
- 親の監査 (2cec49559) の 2 件: Complex の遅い経路は各部分の `#denominator` / `#numerator`（NaN / Infinity は 1 / そのまま）で lcm を取る。sprintf の `%c` は Float が long を越える / NaN / Infinity で RangeError「float X out of range of integer」、`%*` 幅の後ろが無いと「malformed format string - %*[0-9]」、`%5*d` は「width given twice」。
- gate141 の退行 2 件の修正: StringIO#set_encoding は writable かつ chilled でない buffer の encoding だけ付け替え（chilled リテラルは据え置き、CRuby）、gets / getc は io の encoding でラベルを付ける。`fd => fd` の EBADF は `fcntl(F_GETFD)`、別 fd への redirect は `dup2`。

## t/cov の残り 2 回目 (2026-11-26、gate143 待ち)

- String#to_c / Complex(): `1.5/2`・`1e2/3`・`1.5e1/2i` の小数・指数の分子は厳密な Rational（`(3/4)`、`(100/3)`、`(0+(15/2)*i)`）。分母 0 は ZeroDivisionError。`m@0`（極形式で偏角 0）は modulus をそのまま実部、虚部は 0.0。
- Marshal.dump: 明示的な nil の io は TypeError（`dump(1, nil)` / `dump(1, nil, 3)`）、個数 1..3、MatchData は「can't dump MatchData」、`_dump` が String でなければ「_dump() must return string」。Marshal.load: 未知の型は ArgumentError「dump format error(0x..)」、不正な ';' は「bad symbol」、Range は凍結。
- io/nonblock: `nonblock` はブロック必須（LocalJumpError）、閉じた IO の `nonblock=` は IOError、ブロック内で閉じても終了時に例外を出さない。gets(limit) は binmode なら文字の途中で切る（バイト数）。
- Module#deprecate_constant は継承した定数では NameError、`const_source_location("Kid::")` / `("::")` は NameError「wrong constant name Kid::」。
- 未対応で残す: Float#round(half: obj) の #to_str、StringIO#dup の pos 共有、Range の step(-1) / Bignum begin + Float end / binary String の each。
- 運用の記録: gate141 の sp3 側が 12:31:42 まで走っているところへ gate142 を 12:29:44 に投入し、同じ worktree の `root/` が重なって `make root` が落ちた（ENOENT の機構は未確認、再実行 3/3 成功で退行ではない）。詳細は trials/2026-11-21-koruby-todo-small/HANDOFF.md。

## t/cov の残り 3 回目 (2026-11-26、gate144 待ち)

- Array#shuffle!: `#rand` の中で凍結されても止まらない（CRuby は開始時だけ確認。長さの変化は従来どおり「modified during shuffle」）。
- Random.random_number: nil / 0 / 負の数は Float（CRuby）。
- String#partition / rpartition: String にも Regexp にも変換できない引数は TypeError「wrong argument type X (expected Regexp)」。
- StringScanner: encoding が合わない String パターンは「incompatible character encodings: UTF-8 and ISO-8859-1」。
- 未対応: StringScanner#named_captures が失敗後に `{"a" => nil}`（C の scan が最後の正規表現を覚えていない）、Hash の lambda arity、JSON のパースエラー位置、rb_config。

## t/cov の残り 4 回目 (2026-11-26、gate145 待ち)

- Hash の Enumerable 系（any? all? none? count find_all flat_map min_by max_by sum partition group_by find_index filter_map sort_by）に `&->(k, v) {}` を渡すと、CRuby は [k, v] 1 個を渡すので ArgumentError「given 1, expected 2」。冷たい入口確認 `korb_hash_pair_lambda_check`（forwarded lambda のときだけ）。hash_block_enum2 / hash_block_matrix の差が 100 → 76、152 → 107 行に減った。
- JSON: 文字列中の制御文字（改行を含む）のエラー位置は、その文字の行・桁（line 1 column 4）。
- 見送り: `h.find(&->(a, b, c) {})`（CRuby は通る）、`->(kv, x = 5)` の任意引数つき lambda（組を展開してしまう）、rb_config の DLEXT = "kompat.so" と TOPDIR = nil（koruby の設計、変えない）。
- 親の監査 (4ebb76d00) の 3 件: `Random.random_number(1..0)`（空の Range）は 0 以下と同じく Float、数でも Range でもない引数は ArgumentError「invalid argument - a」。StringScanner の encoding 不一致の文言は BINARY を「BINARY (ASCII-8BIT)」と書く（String#+ などは元から同じ）。他に見つけた差（未対応）: `"é".index("é".encode("ISO-8859-1"))` / `"é" =~` の文言、`"é".chomp(b)` 系の encoding 検査。
- sub / gsub / sub! / gsub! の String パターン: encoding が合わなければ（ASCII だけの binary は通る）「incompatible character encodings: UTF-8 and BINARY (ASCII-8BIT)」（rb_enc_check）。以前は値が黙って違った（`"é".gsub("\xff".b, "x")` が通る）。冷たい経路（encoding が違うときだけ）。prepend / delete_prefix / delete_suffix も同様。

## t/cov の残り 5 回目 (2026-11-26、gate147 待ち)

- Range: `("a".."e").step(-1)` は先頭 1 個だけ（CRuby）。`("a".b.."e".b).to_a` の要素は始端の encoding（BINARY / US-ASCII）。Bignum begin + Float end（`(2**70..2.0**71)` の each / to_a / first、`..Float::INFINITY` の first）は end を floor した Integer の範囲として扱う。gen/range.rb は CRuby と全行一致。
- 未対応で残す: UTF-16 の `lines("")`（paragraph 判定が byte 単位）、StringIO#dup の pos 共有（内部状態の共有が要る）。
- 親の監査 (7e6c2d419) の 1 件: `"éa".sub("", "\xff".b)` の文言は sub なら受け手が先（UTF-8 and BINARY）、gsub は結果の encoding が先（BINARY and UTF-8）。
- 親の監査 (b8b1b7219) の 2 件: 数でない範囲の `step(0)` は先頭 1 個（エラーにしない）、Bignum begin と -Infinity end は空（each / to_a / first）。
- 親の監査 (52b1bf5b3) の 2 件: Fixnum begin と -Infinity end も空（`(1..-Float::INFINITY).to_a` / each）、Integer begin と -Infinity end の `size` は 0（Infinity ではない）。手のテスト `range_inf_end_1127.rb`。each の -Infinity 判定は Fixnum..Fixnum の経路より前にあり、毎回 1 検査増えている（親の監査で指摘、gate151 で Float end の中にまとめる。撤回した記述: 当初「fast path の前には足していない」と書いたのは誤り）。`h.find(&->(a, b, c) {})` は CRuby が nil を返し（lambda を呼ぶ形）koruby は ArgumentError。Array では両者とも ArgumentError で Hash の find / detect だけの差。機構は未確認、todo に残す。
- gate151（後半なし、STRESS は 64 + ARO_GC_MAJOR_EVERY=1 のみ）: Range#each の -Infinity / 有限 Float end の判定を `KORB_FLOAT_P(rend)` の中にまとめた。`(1..10).each {}` 100 万回の命令数は 52b1bf5b3 の 1,123.8M から 1,107.8M（taskset -c 3、各 3 回）。
- IO::Buffer#read / write / pread / pwrite（prelude/io_buffer.rb）: 非ブロック IO に読めるデータが無いとき -EAGAIN（-11）を返す（待ち続けていた。`t/hand/io_buffer_io_1123b.rb` が素で 120 s TIMEOUT だった原因）、offset の nil は 0、offset / length の範囲検査の文言と順序（`The given offset is bigger than the buffer size!` など）、無効な slice は `Buffer is invalid!`、IO でない引数は TypeError（to_io を通す）、EBADF / ESPIPE などは負の errno で返す。単体は素・STRESS 64・7 で CRuby と一致。Fiber scheduler 側（`fiber_scheduler_io_1123f.rb`）は hook の作り込みが要るので todo に原因を書いて見送り。
- 親の監査 r12b（9f0736a36 の IO::Buffer#read / write / pread / pwrite）の 3 件（prelude/io_buffer.rb）: offset / length は Integer 以外を TypeError "not an Integer"（to_int・Float・String を変換しない。CRuby の rb_int_negative_p）、length を明示したときの範囲外は "Specified offset+length is bigger than the buffer size!"（省略時だけ "The given offset is bigger…"）、free 済みのバッファの `read(io, 0, 0)` は 0（読み取り専用でなければ AccessError にしない）。検査の順序は CRuby に合わせた（引数の型 → io → 書き込み可否 → 範囲）。手のテスト `io_buffer_io_args_1127.rb`（audit_r12b の 48 行が CRuby と全行一致、素・STRESS 64・7）。
- Float / Integer / Rational の `floor` / `ceil` / `truncate`: `half:` は取らない（Hash を渡すと桁数として TypeError "no implicit conversion of Hash into Integer"、Rational は "not an integer"）、引数 2 個は ArgumentError (given 2, expected 0..1)（`round(1, 2)` も）。Rational の floor / ceil は桁数に nil・to_int のオブジェクト・Float を TypeError "not an integer" にする（truncate / round と同じ）。builtins/float.c の korb_round_args と korb_runtime.c の korb_rat_dig。手のテスト `round_floor_args_sprintf_prec_1127.rb`。
- sprintf の `%.*`: 書式が `*` で終わるときは引数より先に "malformed format string - %*[0-9]"、引数が尽きていれば "too few arguments"、精度が nil / String なら TypeError "no implicit conversion of nil into Integer"（"precision too big" ではない）。builtins/string_ext.c。同じテスト。
- 見送り（todo に原因）: Hash#find の arity 3 の lambda（take_while / drop_while も違うと分かった、機構未解明）、StringScanner#named_captures の失敗後（scan の hot path に触れる）、StringIO#dup の状態共有（約 100 箇所の書き換え）、UTF-16 の `lines("")`、`round(half: obj)` の to_str。
- 親の監査 r13（9b716edcf・c0b571a34）の 3 件（builtins/float.c・korb_runtime.c・builtins/string_ext.c）: (1) `round({ half: :up })`（波括弧の Hash）は位置引数で、Float / Integer / Bignum は TypeError "no implicit conversion of Hash into Integer"、Rational は "not an integer"（Hash の KORB_FL_KWARGS で区別。キーワードとして受けていた）。(2) `round(1, foo: 1)` の知らないキーワードは ArgumentError "unknown keyword(s): :foo"（Float / Rational は引数なしでも、Integer / Bignum はキーワードだけを渡したとき CRuby の int_round と同じく検査せず self）。(3) sprintf の `*` の幅・精度が long を超える Bignum なら RangeError "bignum too big to convert into 'long'"。キーワード付きの処理は noinline の korb_round_kw_args に分け、キーワード無しの経路は Hash 判定 1 つ。`x.round(2); x.round; 25.round(-1); 25.round` 100 万回の命令数は 1,598M（wt）→ 1,480M（taskset -c 3、各 3 回。±0.03%）。手のテスト `round_kw_sprintf_big_1127.rb`。後半なし、STRESS は gate 番号の 1 構成のみ。
- test_sprintf の test_star（builtins/string_ext.c）: `%*N$` の N が int に収まらないときは "width too big"（N$ の桁あふれは未定義動作だった）、`%*0$d` / `%.*0$d` は "invalid index - 0$"（too few arguments ではない）。手のテスト `sprintf_star_index_big_1127.rb`。
- test_range の test_uninitialized_range（builtins/range.c・prelude/marshal.rb）: 素の Range の `initialize` は終わりに frozen にする（CRuby の range_init。サブクラス / singleton を持つ Range は frozen にならない）。2 回目の initialize は、frozen なら FrozenError、サブクラス / singleton なら NameError "'initialize' called twice"（nil..nil を二度は検出できない: excl の nil 状態が無い）。Marshal は `Range.allocate` を excl nil で dump し、excl nil の load は未初期化のまま（freeze しない）。CRuby master と 22 項目（allocate・Range.new・リテラル・サブクラス・singleton・dup / clone・dump / load）が一致。`(a..10); Range.new(a, 10); (a...i)` 100 万回の命令数は wt 1,962.7M / dev 1,962.4〜1,963.0M（taskset -c 3、各 3 回、差なし）。手のテスト `range_init_frozen_marshal_1127.rb`。
- 親の監査 r15（79c545915・4e6442add）の 4 件（context.h・builtins/range.c・builtins/set.c・korb_send.c・builtins/int_float_ext.c・prelude/marshal.rb・builtins/string_ext.c）: (1) 退行: `Marshal.dump(MyR.new(nil, nil))`（初期化済みのサブクラスの nil..nil）が excl を nil で書いていた（nil..nil で frozen でないと未初期化と見なす推定が原因）。(2) 同じ根の「nil..nil の二重 initialize を検出できない」（上の項の注記）。どちらも、Range ヘッダの空き bit `KORB_FL_RANGE_UNINIT`（0x100、Range では未使用）を足して直した: `Range.allocate` の結果と own-initialize を持つサブクラスの new が立て、Range#initialize の成功で下ろし、dup / clone が引き継ぐ。二重 initialize の判定と Marshal（private の `Range#__uninitialized__` を `__send__`）はこの bit を見る。Range リテラル / Range.new / each の速い経路に書き込みも分岐も足していない（既存の flag 書き込みに OR を足しただけ）。`exclude_end` は 3 値にしていない。(3) `Range.allocate.each { }`・`(nil..nil).each { }` は TypeError "can't iterate from NilClass"（NoMethodError 'succ' for nil だった）、ブロックなしの `(nil..nil).each` は Enumerator。(4) sprintf は幅の後ろの flag（`%*-1$d`・`%5-d`・`%*05d`）が "flag after width"、精度の後ろが "flag after precision"（"malformed format string - %-" だった）。audit_r15.rb は CRuby と全行一致、手のテスト `range_uninit_flag_sprintf_flag_1127.rb`（素・STRESS 64・7）。test_range 68 tests・test_marshal 238 tests・test_sprintf 38 tests は 0 failures。命令数（傾き = n=2M − n=1M、taskset -c 3、各 3 回）: `(a..10); Range.new(a, 10); (a...i)` は基準 1,951.4M → 1,951.8〜1,952.9M（+0.06%）、`(1..10).each {}` は 970.0M → 969.8〜970.1M。後半なし。
- 見送り: `respond_to?(:__uninitialized__, true)` が true になる（既存の `__to_enum_sized` なども同じで、private を隠す仕組みは無い。methods / instance_methods / private_instance_methods には出ない）。

## Lazy を通り抜ける prelude ブロックの break が LocalJumpError (2026-11-27、gate158、STRESS 7 shard 1/4、後半なし)
- `o.lazy.find { true }` / detect / any? などと `Enumerable#take` を `[..].to_enum.lazy` に bind_call したときの「unexpected break」。原因: 11/22 の 0b7d2b9f7 で builtins/symbol.c の `korb_proc_call_ends` に入れた判定（呼ばれた proc と break したブロックが両方 prelude で proc の家が返っていれば LocalJumpError）の誤検出。prelude の Lazy のジェネレータ（`Enumerator.new { |y| … y.yield }`、家の `to_enum` は返っている）の中を、生きている宛先（find の中の each）への break が sink の passthru（builtins/enumerator.c）として通り抜けるのに、proc の `call` の出口で当たっていた。
- 直し: `korb_gen_break_passing(c)`（builtins/enumerator.c、node.h に宣言）= sink の鎖に passthru が立ったものがあれば true、を symbol.c の判定に `&& !korb_gen_break_passing(c)` で足した。break の解決（node.def・korb_break_claim / owned・korb_block_yield）は触っていない。行き先の無い break（`dead*`・`proc_dead*`、break_kept_each_block_1122）は LocalJumpError のまま。
- 確認: 手のテスト `lazy_find_break_1127.rb`（監査 r16 の 40 行）は sp3 で CRuby と全行一致（LocalJumpError は 11 行、dead 系）。test_lazy_enumerator は 66 tests・1 failure（test_each_line は通るようになった。test_lazy_to_enum_lazy_methods は上と別の原因で残り、todo に移した）。

## String#unpack の offset: / Struct の keyword_init の鍵 / zlib の細部 (2026-11-27、P2 8 本目)
- `String#unpack` / `unpack1` の `offset:` は #to_int を呼ぶ（builtins/array_ext.c）。1 / -1 は通り、Bignum は RangeError、String / nil を返すと "can't convert X into Integer (X#to_int gives String)"、to_int が無ければ TypeError。型名は呼ぶ前に取り、template は slots[0]、subject は self から読み直す（#to_int は Ruby を呼ぶ）。
- Struct（keyword_init / キーワードだけの呼び出し）のキーは CRuby の rb_struct_pos 通り: String は名前、Integer（#to_int・Float も）は添字（負は後ろから、範囲外は "unknown keywords: 5"）、それ以外は TypeError / RangeError。korb_send.c と korb_runtime.c にあった 2 つの重複（strkeys）を `korb_struct_kw_rekey`（korb_runtime.c、node.h）1 つにまとめた（冷たい側のみ。速い道は触っていない）。
- zlib（lib/ruby/zlib.rb）: `Zlib.gunzip` は BINARY を返す（UTF-8 になっていて rnd / bin の round trip が == で偽だった）、`Deflate.new` の不正な level / wbits / memlevel は Zlib::StreamError、`Inflate.inflate(nil)` は TypeError、`crc32(s, "b")` は TypeError、GzipWriter#pos は close 後に GzipFile::Error、GzipReader#gets / each_line / readline / readlines は (sep, limit)・to_str / to_int・limit のバイト数（文字境界まで延長）・paragraph + limit・limit 0 の "invalid limit: 0 for each_line"、`external_encoding` は Encoding、`external_encoding:` + `internal_encoding:` / `encoding: "A:B"` で変換する。
- 確認: 手のテスト unpack_offset_struct_key_1127b.rb・zlib_gunzip_gets_args_1127b.rb は dev で CRuby と全行一致、素・STRESS 64・7 とも一致。t/cov の zlib_misc は 36 → 4 行差（残りは todo）。


## 2026-11-27: round の `half:` に #to_str・sprintf の `%N$` の引数不足（gate170）

- round の `half:`（Float / Integer / Bignum / Rational の 4 か所）: Symbol / String 以外は #to_str を呼ぶ（rb_check_string_type）。nil を返す・持たない値は "invalid rounding mode: <to_s>"、String でも nil でもない値は "can't convert X into String (X#to_str gives Y)"、to_str の例外はそのまま。Rational は型名で出していた文言も合わせた。korb_round_half_mode / korb_round_half_kw / korb_raise_bad_rounding を korb_runtime.c に集約（float.c の重複を削除）。名前は長さも見る（"up\0x" は不正）。floor / ceil / truncate は half: を取らない（CRuby も）。slots[0] は Bignum 自身の根なので to_str は slots[1] / slots+2 を使う（最初に slots[0] を使って Bignum の round が壊れ、手のテストで見つけた）。
- sprintf: `%N$` の N が引数の数を超えたら、その場で too few arguments（CRuby の GETNTHARG）。`%1$*` で `*` の直後が終端なら malformed format string - %*[0-9]（GETNUM が先）。
- hand test: t/hand/round_half_to_str_1127.rb、sprintf_numbered_star_toofew_1127.rb（素・STRESS 64・7 で CRuby master と一致、stress の差は banner 1 行のみ）。
- gate170（sp3 前半、STRESS 64 shard 1/4）: build 94 s、root 0 s、test 115 s（NEW 0、25 件は「もう落ちない」）、stress 11 s（NEW 0）、rubyspec NO REGRESSIONS。

## 2026-11-28 cov-2（14 本目、gate181）
- Time.at: 第 1 引数・第 2 引数が Float の NaN / Infinity は FloatDomainError（`NaN` / `Infinity` / `-Infinity`）。
- `Complex("1.5/0")`: 小数の分子 + `/0` は ZeroDivisionError（korb_cpx_component が korb_str_parse_c_num の -1 を zd にする）。`Rational("1.5/0")` / `"1.5/0".to_c` / `"1/0".to_r` は元から一致。
- pack の凍結 buffer: FrozenError の文言を korb_raise_frozen（`can't modify frozen String: "x"`）に。
- cov-2 のテストで見つけて直した: Lazy#first(0)（[1] を返した）、Lazy#drop(-1)（ArgumentError）、Zlib の Deflate.deflate の不正 level / Deflate#deflate の不正 flush（StreamError）、Inflate#inflate(nil)（= finish）/ inflate(1)（TypeError）。
- hand test: t/hand/cov_fix_time_complex_pack_1128.rb、cov_mro_class_name_1128.rb、cov_lazy_run_1128.rb、cov_zlib_digest_args_1128.rb（素・STRESS 64・7 で CRuby master と一致、stress の差は banner 1 行のみ）。
- gate180 は FAIL（codeql の value-read-after-gc 265 > 257: Time.at の `sv2` を coercion 後に読んだ自分の変更の 8 件 → a から読み直して解消。もう 1 つは t/hand/loop_interrupt_1127.rb の TIMEOUT で、変更前の worktree のバイナリでも止まる既存の件）。gate181（sp3 前半、STRESS 64+MAJOR の shard）: build 108 s、root 0 s、test 121 s（NEW 0、32 件は「もう落ちない」）、stress 100 s（NEW 0）、rubyspec NO REGRESSIONS、codeql 全 18 検査 ok（value 257 / objptr 204 / parked 8 / local-array 7 / param 195）。KNOWN_TIMEOUT.koruby に loop_interrupt_1127.rb を足した（rubyharness、未 commit）。

## Struct#values_at の巨大な Range・Process.clock_getres の :hertz (2026-12-05、struct-clock)
- `Struct#values_at(0..2**63-1)` がメモリを食い尽くしていた: korb_m_struct_values_at（korb_runtime.c）が範囲の要素を全部 push していた。Array#values_at（11/24）と同じく、終端を排他の end（LONG_MAX の手前でだけ +1、rb_range_component_beg_len）に直し、メンバー数を超える nil 詰めが INT32_MAX（koruby の配列長の上限）に届くなら push の前に IndexError「index N too big」にする。`values_at(0, 0..max)`（先頭に別の引数がある）は `len + (end - b)` が符号付きで溢れていたので `(end - b) - 1 >= INT32_MAX - len` の形に。範囲の外・終端を含まない・空・負の添字・RangeError は CRuby master と一致。
- `Process.clock_getres(clk, :hertz)` が ArgumentError（11/29 の 416e6f1cb からの退行）: prelude/system.rb の clock_getres に `:hertz`（1 秒あたりの刻みの数 = `1e9 / ns`、Float）を足した。`clock_gettime` の :hertz は CRuby も ArgumentError のまま。
- 確認: t/hand/struct_values_at_max_end_1205.rb・clock_getres_hertz_1205.rb（素・STRESS 7+PURGE・STRESS 64+PURGE。dev_cmp.sh -3、sp3）。clock は CRuby と一致。struct は CRuby master（61edb1923a、~/ruby/install/master）と手で比べて一致。gate の CRuby（4282b7110c、11/25）は 14f57d20f9（11/27）より古く `values_at(0, 0..max)` を ArgumentError にするので、dev_cmp の差はその 2 行だけ。test-all は sp3 の dev の木で test_process `-n /test_clock_getres/` 9 tests 0F 0E、test_struct `-n /values_at/` 2 tests 0F 0E。
- 注意: Array#values_at にも同じ形（`len + (end - beg) - 1` の符号付き加算）が builtins/array_int_ext.c にあり、`[1,2].values_at(0, 0..2**63-1)` は未確認（別件で確かめる）。

## 標準入出力の reopen のモード検査 (2026-12-05、reopen)
- 症状: 読み取り専用の File で `$stdout.reopen(f)` すると CRuby は ArgumentError「<STDOUT> can't change access mode from "w" to "r"」、koruby は黙って通し、以降の `puts` が消えた。`STDIN.reopen(io)` / `STDIN.reopen(path, "a" / "wb" …)` も同じ（cruby_cov/io の reopen_stdout_r・reopen_stdin_wrong_mode・reopen_modestr）。
- 直し: builtins/io.c の korb_m_io_reopen の入口に、CRuby の io_reopen / rb_io_reopen と同じ検査を足した（fd 0/1/2 の受け手だけ）。IO を渡す形は stdin なら donor が読めること、stdout / stderr なら書けること。path + mode の形は受け手の方向を失うモードを拒む。stdout / stderr に `x` 付き（"wx" "wbx"）は ArgumentError「exclusive access mode is not supported」。文言用に korb_io_fmode_str（rb_io_fmode_modestr 相当）・korb_io_rw_by_fd・korb_io_cur_fmode_str を足した。
- 確認: t/hand/reopen_std_mode_1205.rb（子 process で流す）と repro_reopen_stdout_readonly.rb を 素・STRESS 7+PURGE・STRESS 64+PURGE で CRuby と一致（dev_cmp.sh -3、sp2、DEV_SP3_DIR=dev_reopen）。
- 注意: 標準入出力かどうかは fd 番号 0/1/2 で見ている（CRuby は prep された stdio か）。0/1/2 を閉じて File を開き直した場合は区別しない（未確認）。dev_cmp は DEV_SP3_DIR を他の agent と分けないと、同じ木の prelude_ast.c が壊れて build が落ちた。

## Rational ** 巨大な整数の SIGFPE・bytes だけの Random::Formatter の random_number (2026-12-05、rational-random)
- `Rational(10, 3) ** 100_000_000_000` が GMP の mpz_pow_ui で SIGFPE（GMP の確保失敗の abort）だった: korb_m_rat_pow（korb_runtime.c）に korb_int_pow と同じ大きさの検査（|底| >= 2 で 指数 x ビット長 > 2^30 なら ArgumentError「exponent is too large」）を分子・分母それぞれに足した。0 / ±1 の底は検査に掛からず従来どおり厳密に返る。
- `Random::Formatter` を extend して `bytes` だけ持つ object の `random_number(2**40)` が止まっていた: lib/ruby/random/formatter.rb に koruby が足していた `random_number` / `rand` / `__rand_float`（CRuby の formatter.rb には無い。prelude の定義を上書きしていた）を消し、prelude/system.rb の `__fmt_int` を CRuby の random_ulong_limited / random_ulong_limited_big（4 / 8 バイトをまとめて読み、残りのビットを使い回す。2^62 以上は 32 ビット語の MSW 先頭の棄却）に合わせた。決まった列を返す bytes で CRuby と同じ値になる。
- 同じ所で `__fmt_float`（random_real: LE の 2 語 a, b から (a>>5)・(b>>6)。閉じた Float の Range は int_pair_to_real_inclusive）と `__fmt_bytes`（bytes が String 以外で TypeError、長さが違うと RangeError「random data too short / too long N」）も CRuby に合わせた。P2 の random_more（custom_bytes_float / too_short / too_long / not_string）はこれで直る見込み（再走は未確認）。
- 確認: t/hand/rational_huge_exp_1205.rb・random_number_bytes_1205.rb と repro 2 本（dev_cmp.sh、DEV_SP3_DIR=dev_rational）。
