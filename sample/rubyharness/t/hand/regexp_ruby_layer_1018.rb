# Regexp/MatchData Ruby layer: match? coercion, match(str, -4), to_s escapes control bytes, MatchData#[] / values_at #to_int,
# group names with NUL or another encoding, Regexp.new arity, an uninitialized Regexp's ===.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message[0, 120]}"; end
t(:match_p_obj) { /.../.match?(Object.new) }
t(:match_p_sym) { /.../.match?(:abc) }
t(:match_neg4) { /../.match("abc", -4) }
t(:match_4) { /../.match("abc", 4) }
t(:to_s_nul) { Regexp.new("\0").to_s }
t(:to_s_slash) { Regexp.union(/\//, "").to_s }
t(:inspect_slash) { Regexp.union(/\//, "").inspect }
t(:source_slash) { Regexp.new("/").source }
t(:inspect_new_slash) { Regexp.new("/").inspect }
t(:to_s_new_slash) { Regexp.new("a/b").to_s }
m = /(...)(...)(...)(...)?/.match("foobarbaz")
t(:aref_nil) { m[nil] }
t(:aref_obj) { m[Object.new] }
idx = Object.new; def idx.to_int; 2; end
t(:values_at_idx) { m.values_at(idx) }
t(:values_at_range) { m.values_at(1..5) }
t(:values_at_neg) { m.values_at(-11..1) }
t(:values_at_nil) { m.values_at(nil) }
mm = /(?<a>.*)/.match("foo")
key = "\u{30ad 30fc}"; m2 = /(?<#{key}>.*)/.match("xxx")
t(:new_noarg) { Regexp.new }
%i[hash to_s source options names].each { |sym| t(:"alloc_#{sym}") { Regexp.allocate.send(sym) } }
t(:alloc_eq) { Regexp.allocate == Regexp.allocate }
t(:alloc_eqq) { Regexp.allocate === Regexp.allocate }
t(:alloc_tilde) { ~Regexp.allocate }
t(:alloc_inspect) { Regexp.allocate.inspect =~ /^#<Regexp:.*>$/ }
t(:alloc_match) { Regexp.allocate.match("") }
t(:nul_cls) { [(mm["a\0foo"] rescue $!.class), (mm[:"a\0foo"] rescue $!.class), (m2[key.dup.force_encoding(Encoding::Shift_JIS)] rescue $!.class)] }
