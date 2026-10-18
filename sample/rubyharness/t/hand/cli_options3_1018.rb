# Command line as CRuby (3): -e's own top level (and its blocks) gives no unused-variable warning, a method body does;
# a lone "-" in RUBYOPT, the cli's frozen_string_literal over RUBYOPT's, -s with a name no global can have,
# Process.setproctitle with a NUL.
K = RbConfig.ruby
def run(args, input = "", env = {}) = IO.popen([env, K, *args, err: [:child, :out]], "r+") { |io| io.write(input); io.close_write; io.read }.then { [_1.gsub(K, "PROG"), $?.exitstatus] }
p run(["-we", "a=1"]), run(["-we", "def foo\n  a=1\nend"]), run(["-we", "1.times do\n  a=1\nend"])
p run(%w(-e) + ["p 1"], "", {"RUBYOPT" => " - -"})
p run(%w(--disable=frozen_string_literal -e) + ['p("foo".frozen?)'], "", {"RUBYOPT" => "--enable=frozen_string_literal"}),
  run(%w(--enable=frozen-string-literal -e) + ['p("foo".frozen?)'], "", {"RUBYOPT" => "--disable=frozen-string-literal"})
p run(%w(- -#=foo), "#!ruby -s\np 1\n")
p((Process.setproctitle("a\0") rescue $!))
