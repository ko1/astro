# Coverage.line_stub(file): 0 on the lines that have a line event, nil elsewhere, from a parse alone (koruby gave all nil;
# simplecov's oneshot_lines adapter and SimulateCoverage build on it).  A file that is not Ruby is a SyntaxError.
require "coverage"
require "tmpdir"
Dir.mktmpdir do |d|
  f = File.join(d, "a.rb")
  File.write(f, <<~RUBY)
    # comment
    x = 1
    def m(a)
      a +
        1
    end

    if x
      p :no
    else
      m(2)
    end
    [1, 2].map do |v|
      v * 2
    end.size
  RUBY
  p Coverage.line_stub(f)
  g = File.join(d, "b.yml")
  File.write(g, "development: &default\n  adapter: mysql2\n")
  p(begin; Coverage.line_stub(g); rescue SyntaxError => e; e.class; end)
  p defined?(Kernel.m).nil?, Object.private_method_defined?(:m)
end
Coverage.start(lines: true)
p Coverage.running?
