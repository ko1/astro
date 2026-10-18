def t(s) = (p(eval(s)) rescue p([$!.class, $!.message]))
def y0() yield 0 end
def y1() yield [[1,2],3] end
def y2() yield [1,2],3,4 end
%w[y0 y1 y2].each do |y|
  t "#{y} {|(a,b), *r| [a,b,r]}"
  t "#{y} {|(a,b), *| [a,b]}"
  t "#{y} {|(a,b),| [a,b]}"
  t "#{y} {|x, (a,b), *| [x,a,b]}"
  t "#{y} {|x, (a,b),| [x,a,b]}"
  t "#{y} {|*, (a,b)| [a,b]}"
  t "#{y} {|*r, (a,b)| [r,a,b]}"
  t "#{y} {|x, *, (a,b)| [x,a,b]}"
  t "#{y} {|(a,b), c=9| [a,b,c]}"
  t "#{y}(&lambda {|(a,b),| [a,b]})"
  t "#{y}(&lambda {|(a,b), *| [a,b]})"
end
t 'def m() yield() end; m(&lambda {|(*),| []})'
t 'proc {|(a,b),| }.arity'
t 'proc {|x, (a,b),| }.arity'
t 'proc {|*, (a,b)| }.arity'
t 'proc {|*, (a,b)| }.parameters'
t 'lambda {|x, (a,b), *| }.arity'
