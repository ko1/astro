# a raise in Warning.warn reaches the code that warned: a C method's warning (korb_warn_caller_r) and a constant's reassignment,
# whose two lines go to Warning.warn as one message (CRuby) and which then does not happen
def Warning.warn(m, **) = raise(ArgumentError, "from warn: #{m.strip[-30..]}")
def t = (yield; :no_raise) rescue [$!.class, $!.message]
$VERBOSE = true
p t { [1, 2].count(1) { } }
p t { eval("def zz; end; def zz; end") }
p t { Object.const_set(:ABC, 1); Object.const_set(:ABC, 2) }, ABC
p t { eval("XYZ = 1; XYZ = 2") }, XYZ
p t { warn "plain" }
p t { [1].each_slice(1, &nil); [1, 2].sum(0) { } }
p t { (1..3).step(1).each_slice(2) { } ; :ok }
def Warning.warn(m, **kw) = p([m.gsub(/^.*\//, ""), kw])
Q = 1; Q = 2; Object.const_set(:B, 1); Object.const_set(:B, 2); module M; C = 1; end; M.const_set(:C, 3)
