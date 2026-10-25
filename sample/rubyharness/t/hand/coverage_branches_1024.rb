# Coverage branches: CRuby's (prism compiler's) ids, locations, folded conditions and counts (2026-10-24).
# The fixtures are simplecov's static_coverage_extractor_spec shapes; CRuby's own coverage.so is taken directly.
begin
  require "coverage.so"
rescue LoadError
  require "coverage"
end
require "tmpdir"
FIX = {
        "if_else" => "def fx(a)\n  if a\n    :a\n  else\n    :b\n  end\nend\n",
        "if_no_else" => "def fx(a)\n  if a\n    :a\n  end\nend\n",
        "if_elsif" => "def fx(a)\n  if a == 1\n    :a\n  elsif a == 2\n    :b\n  end\nend\n",
        "if_elsif_else" => "def fx(a)\n  if a == 1\n    :a\n  elsif a == 2\n    :b\n  else\n    :c\n  end\nend\n",
        "if_elsif_elsif_else" =>
        "def fx(a)\n  if a == 1\n    :a\n  elsif a == 2\n    :b\n  elsif a == 3\n    :c\n  " \
        "else\n    :d\n  end\nend\n",
        "elsif_chain_no_else" =>
        "def fx(a)\n  if a == 1\n    :a\n  elsif a == 2\n    :b\n  elsif a == 3\n    :c\n  end\nend\n",
        "elsif_empty_body" => "def fx(a)\n  if a == 1\n    :a\n  elsif a == 2\n  end\nend\n",
        "empty_then" => "def fx(a)\n  if a\n  end\nend\n",
        "empty_then_with_else" => "def fx(a)\n  if a\n  else\n    :b\n  end\nend\n",
        "empty_else" => "def fx(a)\n  if a\n    :a\n  else\n  end\nend\n",
        "empty_both" => "def fx(a)\n  if a\n  else\n  end\nend\n",
        "if_then_end" => "def fx(a)\n  if a then end\nend\n",
        "nested_if_in_else" => "def fx(a, b)\n  if a\n    :a\n  else\n    if b\n      :b\n    end\n  end\nend\n",
        "unless_no_else" => "def fx(a)\n  unless a\n    :a\n  end\nend\n",
        "unless_else" => "def fx(a)\n  unless a\n    :a\n  else\n    :b\n  end\nend\n",
        "unless_empty" => "def fx(a)\n  unless a\n  end\nend\n",
        "unless_empty_else" => "def fx(a)\n  unless a\n    :a\n  else\n  end\nend\n",
        "elsif_else_empty" => "def fx(a)\n  if a == 1\n    :a\n  elsif a == 2\n    :b\n  else\n  end\nend\n",
        "modifier_if" => "def fx(a)\n  :a if a\nend\n",
        "modifier_unless" => "def fx(a)\n  :a unless a\nend\n",
        "ternary" => "def fx(a)\n  a ? :a : :b\nend\n",
        "case_when" => "def fx(a)\n  case a\n  when 1 then :a\n  when 2 then :b\n  end\nend\n",
        "case_when_else" => "def fx(a)\n  case a\n  when 1 then :a\n  else :b\n  end\nend\n",
        "case_when_empty_body" => "def fx(a)\n  case a\n  when 1\n  when 2 then :b\n  end\nend\n",
        "case_when_empty_last" => "def fx(a)\n  case a\n  when 1 then :a\n  when 2\n  end\nend\n",
        "case_empty_else" => "def fx(a)\n  case a\n  when 1 then :a\n  else\n  end\nend\n",
        "case_in" => "def fx(a)\n  case a\n  in Integer then :i\n  in String then :s\n  end\nend\n",
        "case_in_else" => "def fx(a)\n  case a\n  in Integer then :i\n  else :o\n  end\nend\n",
        "case_in_empty_body" => "def fx(a)\n  case a\n  in Integer\n  in String then :s\n  end\nend\n",
        "case_in_empty_last" => "def fx(a)\n  case a\n  in Integer then :i\n  in String\n  end\nend\n",
        "while_block" => "def fx\n  i = 0\n  while i < 3\n    i += 1\n  end\nend\n",
        "while_modifier" => "def fx\n  i = 0\n  i += 1 while i < 3\nend\n",
        "while_empty" => "def fx(a)\n  while a\n  end\nend\n",
        "until_empty" => "def fx(a)\n  until a\n  end\nend\n",
        "until_block" => "def fx\n  i = 0\n  until i >= 3\n    i += 1\n  end\nend\n",
        "safe_navigation" => "def fx(a)\n  a&.to_s\nend\n",
        "safe_navigation_args" => "def fx(a)\n  a&.foo(1)\nend\n",
        "safe_navigation_parenless_args" => "def fx(a)\n  a&.foo 1\nend\n",
        "safe_navigation_block" => "def fx(a)\n  a&.foo { 1 }\nend\n",
        "safe_navigation_args_block" => "def fx(a)\n  a&.foo(1) { 1 }\nend\n",
        "safe_navigation_chain_block" => "def fx(a)\n  a&.foo&.bar { 1 }\nend\n",
        "safe_navigation_chain_args_block" => "def fx(a)\n  a&.foo(1)&.bar(2) { 1 }\nend\n",
        "folded_if_true" => "def fx(a)\n  if true\n    :a\n  else\n    :b\n  end\nend\n",
        "folded_if_int" => "def fx(a)\n  if 1\n    :a\n  end\nend\n",
        "folded_unless_false" => "def fx(a)\n  unless false\n    :a\n  end\nend\n",
        "folded_ternary" => "def fx(a)\n  1 ? :a : :b\nend\n",
        "folded_if_void" => "def fx(a)\n  if true\n    :a\n  end\n  a\nend\n",
        "folded_dead_then_nested" => "def fx(a)\n  if false\n    a ? :x : :y\n  end\nend\n",
        "folded_dead_def_branch" =>
          "def fx(a)\n  if false\n    def dead(x)\n      x ? 1 : 2\n    end\n  end\nend\n",
        "folded_dead_lambda_body" => "def fx(a)\n  if false\n    y = -> { a ? 1 : 2 }\n  end\nend\n",
        "folded_dead_else_nested" => "def fx(a)\n  if true\n    :a\n  else\n    a ? :x : :y\n  end\nend\n",
        "folded_live_then_nested" => "def fx(a)\n  if true\n    a ? :x : :y\n  end\nend\n",
        "folded_elsif_survives" => "def fx(a)\n  if false\n    :a\n  elsif a\n    :b\n  end\nend\n",
        "folded_midchain_elsif" =>
          "def fx(a)\n  if a\n    1\n  elsif true\n    2\n  else\n    a ? 3 : 4\n  end\nend\n",
        "folded_unless_dead_then" => "def fx(a)\n  unless true\n    a ? :x : :y\n  else\n    :b\n  end\nend\n",
        "folded_if_line" => "def fx(a)\n  if __LINE__\n    :a\n  end\nend\n",
        "folded_if_encoding" => "def fx(a)\n  if __ENCODING__\n    :a\n  end\nend\n",
        "folded_if_lambda" => "def fx(a)\n  if -> { a }\n    :a\n  end\nend\n",
        "unfolded_if_file" => "def fx(a)\n  if __FILE__\n    :a\n  end\nend\n",
        "unfolded_lambda_call" => "def fx(a)\n  if lambda { a }\n    :a\n  end\nend\n",
        "folded_paren_int" => "def fx(a)\n  if (1)\n    :a\n  end\nend\n",
        "unfolded_paren_nil" => "def fx(a)\n  if (nil)\n    :a\n  end\nend\n",
        "unfolded_paren_string" => "def fx(a)\n  if (\"x\")\n    :a\n  end\nend\n",
        "unfolded_paren_lambda" => "def fx(a)\n  if (-> { a ? 1 : 2 })\n    :a\n  end\nend\n",
        "folded_seq_int" => "def fx(a)\n  if (1; 2)\n    :a\n  else\n    :b\n  end\nend\n",
        "folded_seq_three" => "def fx(a)\n  if (:s; \"t\"; 2)\n    :a\n  end\nend\n",
        "folded_seq_nested" => "def fx(a)\n  if ((1; 2))\n    :a\n  end\nend\n",
        "unfolded_seq_call" => "def fx(a)\n  if (foo; 2)\n    :a\n  end\nend\n",
        "unfolded_seq_asgn" => "def fx(a)\n  if (x = 5; 2)\n    :a\n  end\nend\n",
        "unfolded_seq_last_lvar" => "def fx(a)\n  if (1; a)\n    :a\n  end\nend\n",
        "seq_opaque_nil_last" => "def fx(a)\n  if (1; nil)\n    :a\n  else\n    :b\n  end\nend\n",
        "seq_ivar_read" => "def fx(a)\n  if (@x; 2)\n    :a\n  end\nend\n",
        "seq_static_array" => "def fx(a)\n  if ([1]; 2)\n    :a\n  end\nend\n",
        "seq_dynamic_array" => "def fx(a)\n  if ([a]; 2)\n    :a\n  end\nend\n",
        "seq_static_hash" => "def fx(a)\n  if ({a: 1}; 2)\n    :a\n  end\nend\n",
        "seq_dynamic_hash" => "def fx(a)\n  if ({a: foo}; 2)\n    :a\n  end\nend\n",
        "seq_static_range" => "def fx(a)\n  if ((3..4); 2)\n    :a\n  end\nend\n",
        "seq_self" => "def fx(a)\n  if (self; 2)\n    :a\n  end\nend\n",
        "seq_array_self" => "def fx(a)\n  if ([self]; 2)\n    :a\n  end\nend\n",
        "seq_call_array" => "def fx(a)\n  if ([foo]; 2)\n    :a\n  end\nend\n",
        "seq_empty_paren" => "def fx(a)\n  if ()\n    :a\n  end\nend\n",
        "do_while" => "def fx(a)\n  begin\n    a\n  end while a\nend\n",
        "do_until" => "def fx(a)\n  begin\n    a\n  end until a\nend\n",
        "do_while_multi" => "def fx(a)\n  begin\n    a\n    b\n  end while a\nend\n",
        "oneline_match_required" => "def fx(a)\n  a => Integer\nend\n",
        "oneline_match_predicate" => "def fx(a)\n  a in Integer\nend\n",
        "oneline_match_void" => "def fx(a)\n  a => Integer\n  b\nend\n",
        "empty_then_void" => "def fx(a)\n  if a\n  end\n  b\nend\n",
        "empty_then_else_void" => "def fx(a)\n  if a\n  else\n    :b\n  end\n  b\nend\n",
        "empty_else_void" => "def fx(a)\n  if a\n    :a\n  else\n  end\n  b\nend\n",
        "empty_unless_then_void" => "def fx(a)\n  unless a\n  end\n  b\nend\n",
        "empty_when_void" => "def fx(a)\n  case a\n  when 1\n  end\n  b\nend\n",
        "empty_when_mixed" => "def fx(a)\n  case a\n  when 1\n  when 2 then :b\n  when 3\n  end\nend\n",
        "empty_case_else_void" => "def fx(a)\n  case a\n  when 1 then :a\n  else\n  end\n  b\nend\n",
        "empty_if_in_when" => "def fx(a)\n  case a\n  when 1\n    if b\n    end\n  end\nend\n",
        "empty_if_in_in_arm" => "def fx(a)\n  case a\n  in Integer\n    if b\n    end\n  end\nend\n",
        "empty_if_in_block" => "def fx(a)\n  foo do\n    if b\n    end\n  end\nend\n",
        "empty_if_rhs" => "def fx(a)\n  x = if b\n  end\nend\n"
      }
CALLS = <<~'RUBY'
  def cnt(a)
    r = a&.succ
    r = a ? r : 0
    r += 1 while r < 3
    r -= 1 until r < 3
    case a
    when 1, 2 then :x
    when Integer then :y
    else :z
    end
    case [a, r]
    in [Integer => q, _] if q > 1 then :p
    in [nil, *] then :n
    else :e
    end
    unless a then :u else :v end
  end
  [nil, 1, 2, 5, 5].each { cnt(_1) }
RUBY
$VERBOSE = nil  # "string literal in condition" names the tmp path
Coverage.start(branches: true)
dir = Dir.mktmpdir
FIX.each do |name, src|
  path = File.join(dir, "#{name}.rb")
  File.write(path, src)
  load path
end
File.write(cp = File.join(dir, "calls.rb"), CALLS)
load cp
r = Coverage.result
FIX.each_key do |name|
  b = r[File.join(dir, "#{name}.rb")][:branches]
  puts "#{name}: #{b.map { |k, v| [k[0], *k[2..], v.keys.map { |kk| [kk[0], *kk[2..]] }] }.inspect}"
end
puts "calls: #{r[cp][:branches].inspect}"
