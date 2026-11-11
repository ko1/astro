# Brainfuck のインタプリタ: インタプリタの中のインタプリタ（case の枝が命令ごとに光る）
def run_bf(prog)
  jump = {}
  stack = []
  prog.each_char.with_index do |c, i|
    if c == "["
      stack.push(i)
    elsif c == "]"
      j = stack.pop
      jump[i] = j
      jump[j] = i
    end
  end
  tape = Array.new(300, 0)
  ptr = pc = 0
  out = +""
  while pc < prog.size
    case prog[pc]
    when ">" then ptr += 1
    when "<" then ptr -= 1
    when "+" then tape[ptr] = (tape[ptr] + 1) & 255
    when "-" then tape[ptr] = (tape[ptr] - 1) & 255
    when "." then out << tape[ptr].chr
    when "[" then pc = jump[pc] if tape[ptr] == 0
    when "]" then pc = jump[pc] if tape[ptr] != 0
    end
    pc += 1
  end
  out
end

hello = "++++++++[>++++[>++>+++>+++>+<<<<-]>+>+>->>+[<]<-]>>.>---.+++++++..+++.>>.<-.<.+++.------.--------.>>+.>++."
print run_bf(hello)
# A to Z: make 65, then 26 times "print, +1"
alpha = "++++++++[>++++++++<-]>+>++++++++++++++++++++++++++[<.+>-]"
20.times { run_bf(alpha) }
puts run_bf(alpha)
