# annotaterb (2026-10-27, 8): Ripper gives a call's event before its `do` block's (CRuby reduces the call on reading
# `do`), at the `do` without parentheses or the `)` with them; `loop do` keeps the block first
require "ripper"
class KzDo < Ripper
  %i[command method_add_block method_add_arg call command_call do_block brace_block fcall arg_paren].each do |e|
    define_method(:"on_#{e}") { |*a| $kz << [e, lineno, column]; super(*a) }
  end
end
class KzDoScan < KzDo
  def on_kw(*a) = super
end
["factory :user do\n  first_name { 1 }\nend\n", "RSpec.describe X do\n  it { }\nend\n", "foo(1) do\nend\n",
 "a.b 1 do\nend\n", "Fabricator(:r) do\n  reminder_at { 1 }\nend\n", "foo do\nend\n", "a.b do\nend\n",
 "a.b() do\nend\n", "foo() do\nend\n", "a::b 1 do\nend\n", "a&.b(1) do\nend\n", "x.each do |y|\n  y\nend\n",
 "loop do\n  break\nend\n"].each do |s|
  [KzDo, KzDoScan].each do |k|
    $kz = []
    k.new(s).parse
    p $kz
  end
end
p Ripper.sexp("a.b 1 do |x| end")
p Ripper.sexp("foo(1) do end")
