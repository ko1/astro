# repl_type_completor (2026-10-28, i/j): Integer#chr with a dummy encoding (one byte for 0..255),
# and a binding taken right in `module m::M` inside an eval in a method (its cref is M, not the method's class)
%w[UTF-7 UTF-16 UTF-32 IBM037 ISO-2022-JP ISO-2022-JP-2 CP50220].each do |e|
  r = [75, 255, 256, 0x3042, -1].map { |n| begin; s = n.chr(e); [s.bytes, s.encoding.to_s]; rescue => x; "#{x.class}: #{x.message}"; end }
  p [e, r]
end
p 75.chr(Encoding::UTF_7).to_sym.inspect
class KzBindAnonT
  def t
    bind = eval('m = Module.new; module m::M; @@foo = 1; binding; end')
    p((bind.eval('@@foo') rescue $!.class), bind.eval('class_variables'))
    b = eval('module ::KzBindAnonM; @@w = 2; binding; end')
    p((b.eval('@@w') rescue $!.class))
    b = eval('o = Object.new; class << o; X = 3; binding; end')
    p((b.eval('X') rescue $!.class))
  end
end
KzBindAnonT.new.t
