# Thread#set_trace_func / #add_trace_func は CRuby では C のメソッド: 自分の c-call / c-return だけが見え、中身（prelude の Ruby）の
# 呼び出しは見えない。クラスの定義の Module#const_added（上書きしていない既定）の c-call も見える
events = { set: [], add: [] }
name = "KzTT#run"
prc = Proc.new { |ev, file, line, mid, _b, klass| events[:set] << [ev, line, mid, klass] if file == name }
prc2 = Proc.new { |ev, file, line, mid, _b, klass| events[:add] << [ev, line, mid, klass] if file == name }
th = Thread.new do
  th = Thread.current
  eval <<-EOS.gsub(/^.*?: /, ""), nil, name
   1: th.set_trace_func(prc)
   2: th.add_trace_func(prc2)
   3: class KzThreadTraceInner
   4:   def self.foo
   5:     _x = 1 + 1
   6:   end
   7: end
   8: KzThreadTraceInner.foo
   9: th.set_trace_func(nil)
  EOS
end
th.join
events.each { |k, v| puts "#{k}:"; v.each { p _1 } }
