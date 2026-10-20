# --debug-frozen-string-literal (and --debug, -d) makes a frozen literal's FrozenError say where it was created;
# --disable-frozen-string-literal leaves literals plain (no chilled warning); an autoload whose file defined the
# constant at the top level instead warns "Expected ... to define M::C but it didn't" at the reference
require "tmpdir"
def run1020(*opts, code)
  IO.popen([RbConfig.ruby, "--disable=gems", *opts, "-e", code, err: [:child, :out]], &:read)
end
[%w[--debug-frozen-string-literal], %w[--debug=frozen-string-literal], %w[--debug], %w[-d], []].each do |dbg|
  ['"foo" << "bar"', 'x = ["foo"]; x[0] << "b"', '"foo".freeze << "b"', 's = +"foo"; s.freeze; s << "b"',
   '"foo#{1}" << "bar"; p :ok'].each do |code|
    out = run1020("--enable-frozen-string-literal", *dbg, code).lines.reject { |l| l.start_with?("Exception", "  ") }.last
    puts "#{dbg.inspect} #{code}: #{out}"
  end
end
puts run1020("-W:deprecated", "--disable-frozen-string-literal", '"foo" << "bar"; p :plain')
puts run1020("-W:deprecated", "--disable=all", 's = "foo"; s << "bar"; p s').sub(/^-e:1: /, "")   # the position: docs/todo.md
puts run1020("--disable-frozen-string-literal", "--enable-frozen-string-literal", '"foo" << "bar"').lines.last

Dir.mktmpdir do |d|
  File.write("#{d}/some_const.rb", "class SomeConst1020; end")
  puts run1020("-w", <<~RUBY).gsub(d, "D")
    module SomeNamespace1020
      autoload :SomeConst1020, #{"#{d}/some_const.rb".inspect}
      p SomeConst1020
    end
  RUBY
end
