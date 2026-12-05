# 小さな Lisp: 読んで（read）、評価する（eval/apply）。Ruby の木の上で Lisp の木が動く
def tokenize(s) = s.gsub("(", " ( ").gsub(")", " ) ").split

def read(tokens)
  t = tokens.shift
  if t == "("
    list = []
    list << read(tokens) while tokens.first != ")"
    tokens.shift
    list
  elsif t =~ /\A-?\d+\z/
    t.to_i
  else
    t.to_sym
  end
end

class Env
  def initialize(vars, outer = nil)
    @vars, @outer = vars, outer
  end

  def find(k) = @vars.key?(k) ? @vars : @outer.find(k)
  def [](k) = find(k)[k]
  def []=(k, v)
    @vars[k] = v
  end
end

Lambda = Struct.new(:params, :body, :env)

def evaluate(x, env)
  case x
  when Symbol then env[x]
  when Integer then x
  else
    op, *args = x
    case op
    when :if
      evaluate(args[0], env) ? evaluate(args[1], env) : evaluate(args[2], env)
    when :define then env[args[0]] = evaluate(args[1], env)
    when :lambda then Lambda.new(args[0], args[1], env)
    else
      f = evaluate(op, env)
      vals = args.map { |a| evaluate(a, env) }
      if f.is_a?(Lambda)
        evaluate(f.body, Env.new(f.params.zip(vals).to_h, f.env))
      else
        f.call(*vals)
      end
    end
  end
end

GLOBAL = Env.new({
  :+ => ->(a, b) { a + b }, :- => ->(a, b) { a - b }, :* => ->(a, b) { a * b },
  :< => ->(a, b) { a < b }, :"=" => ->(a, b) { a == b },
})

def run(src) = evaluate(read(tokenize(src)), GLOBAL)

run "(define fib (lambda (n) (if (< n 2) n (+ (fib (- n 1)) (fib (- n 2))))))"
run "(define fact (lambda (n) (if (< n 2) 1 (* n (fact (- n 1))))))"
run "(define twice (lambda (f) (lambda (x) (f (f x)))))"
p run("(fib 15)")
p run("(fact 20)")
p run("((twice (twice (lambda (x) (* x 2)))) 1)")
