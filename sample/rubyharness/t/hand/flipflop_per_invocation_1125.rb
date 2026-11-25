# flip-flop の状態は、メソッドの起動ごと（CRuby の svar）。proc は定義したメソッドの状態を共有する（todo「flip-flop の状態をノードに持つ」、11/25）
def t(name)
  r = yield
  p [name, r]
rescue Exception => e
  p [name, e.class, e.message[0, 80]]
end

# 1: 起動ごとに別の状態
def f(n) = (true if n==3..n==5)
t(:method_calls) { [f(3), f(4), f(5), f(4)] }

# 2: 同じメソッドを 2 回呼ぶ（それぞれの中で最後まで回る）
def two = (1..9).select { |n| true if n==3..n==5 }
t(:two_calls) { [two, two] }

# 3: トップレベルの proc は 1 つの状態を持つ
ff2 = proc { |n| true if n==3..n==5 }
t(:top_proc) { (1..9).select { ff2[_1] } }
t(:top_block) { (1..9).select { |n| true if n==3..n==5 } }
pr = proc { |n| true if n==3..n==5 }
t(:proc_pair) { [pr[3], pr[4], pr[5], pr[4]] }

# 4: 別々の起動から作った proc は別の状態、同じ起動の proc は共有
def g = proc { |n| true if n==3..n==5 }
a = g; b = g
t(:procs_separate) { [a[3], b[4], a[4]] }
def h = [proc { |n| true if n==3..n==5 }, proc { |n| true if n==3..n==5 }]
t(:two_sites_one_call) { x, y = h; [x[3], y[4], x[4], y[5]] }
def shared_site
  pr = proc { |n| true if n==3..n==5 }
  [pr, pr]
end
t(:one_site_shared) { x, y = shared_site; [x[3], y[4], y[5], x[4]] }

# 5: 入れ子のブロックから外のメソッドの状態へ
def nested
  r = []
  [1, 2].each do |k|
    (1..6).each { |i| r << [k, i] if (i==2..i==4) }
  end
  r
end
t(:nested_blocks) { nested }
def nested_proc
  q = proc { |i| (i==2..i==3) ? :on : :off }
  [1, 2, 3, 4].map { |i| [1].map { q[i] }.first }
end
t(:nested_proc) { [nested_proc, nested_proc] }

# 6: 同じメソッド内の複数の flip-flop は別の状態
def multi
  (1..8).map { |i| [(i==2..i==4) ? 1 : 0, (i==3..i==6) ? 1 : 0, (i==5...i==5) ? 1 : 0] }
end
t(:multi) { multi }

# 7: 排他 (...)
def excl(a) = a.select { |i| true if (i==2...i==2) }
t(:excl_same) { excl([1, 2, 3, 2, 4]) }
def excl2(a) = a.select { |i| true if (i==2...i==3) }
t(:excl_diff) { [excl2([1, 2, 3, 4]), excl2([2, 2, 3, 3])] }
def incl(a) = a.select { |i| true if (i==2..i==2) }
t(:incl_same) { incl([1, 2, 3, 2, 4]) }

# 8: define_method の本体（状態は定義した場所の外側のメソッド・クラス本体のもの）
class K
  define_method(:dm) { |n| true if n==3..n==5 }
  def self.make
    define_method(:dm2) { |n| true if n==3..n==5 }
  end
end
k = K.new
t(:define_method) { [k.dm(3), k.dm(4), k.dm(5), k.dm(4), K.new.dm(4)] }
K.make
t(:define_method_in_def) { [k.dm2(3), k.dm2(4), K.new.dm2(5), k.dm2(4)] }

# 9: lambda、while の中、メソッドの値として
l = lambda { |n| true if n==3..n==5 }
t(:lambda) { [l[3], l[4], l[5], l[4]] }
def in_while
  i = 0; r = []
  while i < 8
    r << i if (i==2..i==4)
    i += 1
  end
  r
end
t(:while) { [in_while, in_while] }

# 10: 例外で抜けても状態は残る（起動をまたがない）
def raiser(n)
  (n==1..n==9) ? raise("x") : :no
rescue
  :rescued
end
t(:raise_in_cond) { [raiser(1), raiser(2)] }
def rescued_again(n) = (true if n==1..n==9)
t(:fresh_after) { [rescued_again(1), rescued_again(2)] }

# 11: クラス本体・インスタンス・eval の中
class K2
  R = (1..6).select { |i| true if i==2..i==4 }
end
t(:class_body) { K2::R }
t(:eval_str) { eval("(1..6).select { |i| true if i==2..i==4 }") }
def with_eval(n) = eval("(true if n==3..n==5)")
t(:eval_in_def) { [with_eval(3), with_eval(4)] }

# 12: GC を挟む（proc が脱出した後の状態が env に残る）
def esc = proc { |n| true if n==3..n==5 }
ps = Array.new(4) { esc }
t(:escaped_gc) { 3.times { GC.start }; ps.map { |q| q[3] } + ps.map { |q| q[4] } + ps.map { |q| q[5] } + ps.map { |q| q[4] } }
