# 電卓: 字句解析 → 構文解析（再帰下降）→ 評価、の 3 段
def tokenize(src)
  toks = []
  i = 0
  while i < src.size
    c = src[i]
    if c == " "
      i += 1
    elsif c >= "0" && c <= "9"
      j = i
      j += 1 while j < src.size && src[j] >= "0" && src[j] <= "9"
      toks << [:num, src[i...j].to_i]
      i = j
    else
      toks << [:op, c]
      i += 1
    end
  end
  toks
end

class Parser
  def initialize(toks) = (@toks = toks; @pos = 0)
  def peek = @toks[@pos]
  def take = (@pos += 1; @toks[@pos - 1])

  def expr
    node = term
    while peek && (peek[1] == "+" || peek[1] == "-")
      node = [take[1], node, term]
    end
    node
  end

  def term
    node = factor
    while peek && (peek[1] == "*" || peek[1] == "/")
      node = [take[1], node, factor]
    end
    node
  end

  def factor
    t = take
    if t[1] == "("
      node = expr
      take
      node
    else
      t[1]
    end
  end
end

def evaluate(node)
  return node if node.is_a?(Integer)
  op, l, r = node
  a = evaluate(l)
  b = evaluate(r)
  case op
  when "+" then a + b
  when "-" then a - b
  when "*" then a * b
  when "/" then a / b
  end
end

src = (1..300).map { |i| "(#{i} * #{i % 7 + 1} - #{i % 5}) / #{i % 3 + 1}" }.join(" + ")
toks = tokenize(src)
tree = Parser.new(toks).expr
p toks.size
p 200.times.sum { evaluate(tree) }
