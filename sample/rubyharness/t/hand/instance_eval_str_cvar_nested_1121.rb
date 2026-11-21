# @@ in a nested instance_eval(String) and through a binding taken in one: the outermost caller's class
# (CRuby vm_get_cvar_base skips the crefs an eval pushed); an instance_exec around it does not count
class C; @@x = 1; def self.go(o, s) = o.instance_eval(s); end
module M; @@m = 3; def mie(o) = o.instance_eval("@@m"); def mie2(o) = o.instance_eval("instance_eval('@@m')"); end
class K; include M; end
class C; def ie(o) = o.instance_eval("@@x"); def ie2(o) = o.instance_eval("instance_eval('@@x')"); end
o = Object.new
def t(label) = (p [label, yield] rescue p [label, $!.class])
t(:plain) { C.go(o, "@@x") }
t(:nested) { C.go(o, "instance_eval('@@x')") }
t(:three_deep) { C.go(o, "instance_eval('instance_eval(%q(@@x))')") }
t(:binding) { C.go(o, "binding").eval("@@x") }
t(:nested_binding) { C.go(o, "instance_eval('binding')").eval("@@x") }
t(:bind_dup) { C.go(o, "binding").dup.eval("@@x") }
t(:bind_then_ie) { C.go(o, "b = binding; b.eval('instance_eval(%q(@@x))')") }
t(:in_method) { C.new.ie(o) }
t(:in_method_nested) { C.new.ie2(o) }
t(:mod_lexical) { K.new.mie(o) }
t(:mod_lexical_nested) { K.new.mie2(o) }
t(:class_eval_nested) { C.class_eval("instance_eval('@@x')") }
t(:top_plain) { o.instance_eval("@@x") }
t(:top_nested) { o.instance_eval("instance_eval('@@x')") }
t(:top_binding) { o.instance_eval("binding").eval("@@x") }
t(:c_nested_from_top) { C.class_eval("o2 = Object.new; o2.instance_eval('instance_eval(%q(@@x))')") }
t(:c_ie_binding) { C.class_eval("Object.new.instance_eval('binding')").eval("@@x") }
t(:iexec_ie) { C.class_eval { o.instance_exec { instance_eval("@@x") } } }
class D; @@y = 2; end
t(:class_eval_in_ie) { C.go(o, "D.class_eval('@@y')") }
t(:class_eval_in_ie_x) { C.go(o, "D.class_eval('@@x')") }
# a method defined in instance_eval(String) code reads @@ where that code did
t(:def_body) { C.go(o, "def zz = @@x; zz") }
t(:def_body_sdef) { C.go(o, "def self.yy = @@x; yy") }
t(:def_body_later) { o.zz }
t(:top_def) { Object.new.instance_eval("def ww = @@x; ww") }
t(:c_ie_def) { C.class_eval("Object.new.instance_eval('def vv = @@x; vv')") }
t(:def_in_class_in_ie) { C.go(o, "class ::E; @@e = 5; def ee = @@e; end; ::E.new.ee") }
