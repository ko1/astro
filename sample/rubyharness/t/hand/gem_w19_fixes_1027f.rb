# warning gem (2026-10-27, 6): Warning.warn's caller for an unset $gvar under -w, and a Warning.warn that raises
# aborts what warned (a parse warning in an eval'd string, the $gvar read)
module Warning
  def self.warn(msg, **kw)
    raise msg if $kz_raise
    $kz_w << [msg.lines.first.sub(/^.*warning: /, "").chomp, caller(1, 2).map { _1.sub(/^.*\//, "") }]
  end
end
$kz_w = []
$kz_raise = false
$VERBOSE = true
def kz_read = $kz_unset_one
kz_read
x = $kz_unset_two
$kz_raise = true
r1 = begin; instance_eval("def self.kz_b; return; 1 end", "f.rb"); :noraise; rescue RuntimeError => e; [:raised, e.message]; end
r2 = begin; $kz_unset_three; :noraise; rescue RuntimeError => e; [:raised, e.message.sub(/^.*\//, "")]; end
r3 = begin; eval("def kz_c; return; 2; end"); :noraise; rescue RuntimeError => e; [:raised, e.message.sub(/^\(eval at .*?\)/, "(eval)")]; end
$kz_raise = false
$VERBOSE = false
$kz_w.each { p _1 }
p r1, r2, r3, respond_to?(:kz_c, true)
