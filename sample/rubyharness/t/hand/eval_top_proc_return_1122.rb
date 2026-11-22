forms = [
  'pr = eval("proc { |x| return x }"); p((pr.call(1) rescue :lje)); p :after',
  'def m = eval("proc { |x| return x }"); pr = m; p((pr.call(1) rescue $!.class)); p :after',
  'pr = eval("[1].map { proc { return 3 } }.first"); p((pr.call rescue :lje)); p :after',
  'b = binding; pr = eval("proc { return 4 }", b); p((pr.call rescue :lje)); p :after',
  'class X; PR = eval("proc { return 5 }"); end; p((X::PR.call rescue $!.class)); p :after',
]
forms.each { |f| p IO.popen([RbConfig.ruby, "-e", f], err: [:child, :out], &:read) }
