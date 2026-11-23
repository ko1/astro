# Kernel#set_trace_func: 自分の c-call / c-return だけが見え（prelude の中身は見えない）、特異メソッドの klass は持ち主のクラス
ev = []
name = "KzK#x"
prc = Proc.new { |e, file, line, mid, _b, klass| ev << [e, line, mid, klass] if file == name }
eval <<-EOS.gsub(/^.*?: /, ""), nil, name
 1: set_trace_func(prc)
 2: class KzKInner; def self.foo = 1 + 1; end
 3: KzKInner.foo
 4: set_trace_func(prc)
 5: x = 1
 6: set_trace_func(nil)
EOS
ev.each { p _1 }
