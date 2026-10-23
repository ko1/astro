# Proc#refined: a lambda made inside a refined body (in a method) keeps that body's refinements, and `using`
# inside one is refused with "main.using / Module#using is not permitted in a proc with refinements".
module SO; refine(String) { def shout = upcase + "!" }; end
module IO2; refine(Integer) { def doubled = self * 2 }; end
def t
  -> {
    inner = ->(s, n) { [s.shout, n.doubled] }
    inner.refined(SO).call("hi", 3)
  }.refined(IO2).call
end
p((t rescue $!))
r = proc { using SO }.refined(IO2)
p((r.call rescue $!.message)); p((Module.new.module_eval(&proc { using SO }.refined(IO2)) rescue $!.message))
p((proc { -> { using SO }.call }.refined(IO2).call rescue $!.message))
