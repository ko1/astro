# w19 / w20 gem suites (2026-10-27, 3): color (alias of a Data class's new), warning (relative load's __FILE__),
# rdf-style blank slates (undef'd send family in instance_methods / method_defined?), creek (Date + Float: strftime of the day fraction)
P = Data.define(:x, :y) do
  def initialize(x:, y: 0) = super(x: x, y: y)
end
class << P
  alias_method :from_xy, :new
end
p P.from_xy(1, 2), P.from_xy(1), P.from_xy(x: 5), P.from_xy({x: 6, y: 7}), P.new({x: 6, y: 7})
p((P.from_xy(1, 2, 3) rescue $!), (P.new(1, 2, 3) rescue $!))
Q = Data.define(:a)
class << Q; alias_method :mk, :new; end
p Q.mk(1), Q.mk(a: 2), (Q.mk rescue $!.message)
class R < P; end
p R.from_xy(8, 9)

require "tmpdir"
Dir.mktmpdir do |dir|
  Dir.chdir(dir) do
    Dir.mkdir("sub")
    File.write("sub/x.rb", "$kz_lf << __FILE__ << caller_locations(0, 1)[0].path\n")
    $kz_lf = []
    load "sub/x.rb"
    load "./sub/x.rb"
    $LOAD_PATH.unshift "sub"
    load "x.rb"
    $LOAD_PATH.shift
    p $kz_lf.map { _1.start_with?("/") ? _1.sub(File.realpath(dir), "TMP").sub(dir, "TMP") : _1 }
    p(begin; load "nope/x.rb"; rescue LoadError; $!.message; end)
  end
end

class Sol
  alias_method :__s, :send
  undef_method :send
  undef_method :public_send
end
p Sol.instance_methods.include?(:send), Sol.instance_methods.include?(:public_send), Sol.public_method_defined?(:send),
  Sol.method_defined?(:public_send), Sol.new.respond_to?(:send), Sol.new.__s(:class), Object.public_method_defined?(:send)
p Sol.new.methods.include?(:send), Sol.instance_methods(false)

require "date"
d = Date.new(1899, 12, 30) + 43101.99999
p d, d.strftime("%Y-%m-%d %H:%M:%S.%N"), d.send(:hour)
d = Date.new(2018, 1, 1) + 0.75
p d.strftime("%s %L %T %I %p %r %R %N %3N"), d - 0.25, d + -1.3, Date.new(2018, 1, 1) - 0.000001
p DateTime.new(2018, 1, 1, 10, 0, 0, "+09:00") + 0.6, DateTime.new(2018, 1, 1) + 1e-9, Date.new(2000, 1, 1) + 1234.56789
