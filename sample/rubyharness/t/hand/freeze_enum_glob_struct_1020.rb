# "lit".freeze honours a reopened String#freeze; Enumerable's kept blocks answer nil; Struct positions;
# Dir.glob's `***` follows directory symlinks (not into an ancestor); Dir#each with a close; constants in
# `module m::X` bodies; Class.allocate
require "tmpdir"

e = Object.new
class << e
  include Enumerable
  attr_reader :block
  def each(&b) = (@block = b; nil)
end
yielded = []
p e.min_by(2) { |x| yielded << x; x }
p e.block.call(1), yielded
p e.sum
p e.block.call(1)
p e.uniq
p e.block.call(:a)
p e.max(2)
p e.block.call(3)
o = Object.new; def o.each = (yield 3; yield 1; yield 2; yield 1); o.extend(Enumerable)
p o.sort_by { -_1 }, o.min_by(2) { _1 }, o.max_by(2) { _1 }, o.sort_by { 0 }

S = Struct.new(:a, :b); s = S.new(1, 2)
[2**62, 2**64, -2**62, 5, -5, 1.9, Object.new.tap { def _1.to_int = 1 }].each do |i|
  p [(s[i] rescue $!), begin; s[i] = 0; rescue => x; x; end]
end

Dir.mktmpdir do |d|
  Dir.mkdir("#{d}/dir"); Dir.mkdir("#{d}/dir/sub")
  File.write("#{d}/dir/sub/file", ""); File.write("#{d}/file", "")
  File.symlink("dir", "#{d}/link"); File.symlink("sub", "#{d}/dir/inner"); File.symlink(".", "#{d}/loop")
  g = ->(pat) { Dir.glob(pat, base: d) }
  p g["**/file"], g["***/file"], g["**/***/**/file"], g["***/"], g["loop/***/file"], g["****/file"], g["\\***/file"]
  %w[a b].each { |n| Dir.mkdir("#{d}/#{n}"); File.write("#{d}/#{n}/file", "") }
  File.symlink("../b", "#{d}/a/back"); File.symlink("../a", "#{d}/b/back")
  p Dir.glob("{a,b}/***/file", base: d), Dir.glob("a/***/", base: d)
  dd = Dir.open(d)
  p((dd.each { dd.close } rescue $!))
  dd = Dir.open(d)
  p((dd.each_child { dd.close } rescue $!))
end

module M1020a; module Foo; X = 1; end; end
module M1020b; module Foo; X = 2; end; end
p([M1020a, M1020b].map { |m| module m::Foo; X; end })

p((Class.allocate rescue $!), Class.instance_method(:allocate).bind_call(Rational).class)

class String
  undef freeze
  def freeze(*a) = a[0]
end
p "foo".freeze
class String; undef freeze; def freeze(&) = block_given?; end
p "x".freeze {}, "x".freeze
