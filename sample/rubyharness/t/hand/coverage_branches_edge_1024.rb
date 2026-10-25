# Coverage branches: &. assignment / index / chain, modifiers, case without else, folded elsif / unless (2026-10-24).
begin; require "coverage.so"; rescue LoadError; require "coverage"; end
require "tmpdir"
$VERBOSE = nil
E = {
  "safe_opasgn" => "def f(a) = (a&.x ||= 1)\n",
  "safe_asgn" => "def f(a) = (a&.x = 1)\n",
  "safe_opasgn2" => "def f(a) = (a&.x += 1)\n",
  "safe_index" => "def f(a) = a&.[](1)\n",
  "safe_chain" => "def f(a) = a&.b&.c(1) { 2 }\n",
  "mod_if" => "def f(a)\n  x = 1 if a\n  y = 2 unless a\n  z = 3 while false\nend\n",
  "in_noelse" => "def f(a)\n  case a\n  in 1 then :a\n  end\nend\n",
  "when_noelse_nosubj" => "def f(a)\n  case\n  when a then :a\n  end\nend\n",
  "when_splat" => "def f(a)\n  case a\n  when *[1, 2] then :a\n  end\nend\n",
  "nested_tern" => "def f(a) = a ? (a > 1 ? 1 : 2) : 3\n",
  "and_or_cond" => "def f(a)\n  if a && a.b || !a\n    1\n  end\nend\n",
  "flipflop" => "def f(a)\n  if (a==1)..(a==2)\n    1\n  end\nend\n",
  "while_begin_empty" => "def f(a)\n  while a\n  end\nend\n",
  "until_mod_begin" => "def f(a)\n  begin; end until a\nend\n",
  "elsif_fold" => "def f(a)\n  if a\n    1\n  elsif true\n    2\n  else\n    3\n  end\nend\n",
  "unless_fold" => "def f(a)\n  unless nil\n    1\n  else\n    if a then 2 end\n  end\nend\n",
  "case_in_hash" => "def f(a)\n  case a\n  in {x:} if x then 1\n  in [] unless a then 2\n  end\nend\n",
  "lambda_cond" => "def f(a)\n  x = -> { a ? 1 : 2 }\n  x.()\nend\n",
  "block_safe" => "def f(a) = [a].map { _1&.to_s }\n",
  "while_mod_complex" => "def f(a)\n  a -= 1 while a > 0 && a.odd?\nend\n",
  "defined_cond" => "def f(a)\n  if defined?(a)\n    1\n  end\nend\n",
  "rescue_mod_if" => "def f(a)\n  (1 if a) rescue 2\nend\n",
  "safe_asgn_stmt" => "def f(a)\n  a&.x = 1\n  nil\nend\n",
  "safe_asgn_nested" => "def f(a) = (a&.x = (a ? 1 : 2))\n",
  "safe_asgn_called" => "S = Struct.new(:x)\ndef f(a) = (a&.x = 1)\nf(nil); f(S.new); f(S.new)\n",
  "safe_aset" => "def f(a) = (a&.[]=(1, 2))\n",
  "heredoc_cond" => "def f(a)\n  if a\n    <<~X\n      t\n    X\n  end\nend\n",
}
Coverage.start(branches: true)
dir = Dir.mktmpdir
E.each { |n, s| File.write(p = File.join(dir, "#{n}.rb"), s); load p }
r = Coverage.result
E.each_key { |n| puts "#{n}: #{r[File.join(dir, "#{n}.rb")][:branches].inspect}" }
