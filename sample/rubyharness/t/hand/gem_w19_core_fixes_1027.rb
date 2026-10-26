# w19 / w20 gem suites (2026-10-27): rdf (StringIO#initialize), webmock (defined?(A::B)), groupdate (Time#<=>),
# montrose (Lazy#each), activemerchant (Hash#zip), rubycritic (uniq { }), counter_culture (strftime),
# simple-rss (Rational order), twitter_cldr (Hash#min { }), creek / chars (String#upto)
require "stringio"
class SIO < StringIO
  def initialize(body) = (@r = super(body).class)
  attr_reader :r
end
p SIO.new("x").r, StringIO.allocate.send(:initialize, "y").class
p ObjectSpace.respond_to?(:_id2ref, true)

module Net; class HTTP; VERSION = "0.1"; end; end
p defined?(HTTP::VERSION), defined?(Net::HTTP::VERSION)
module Net; p defined?(HTTP::VERSION); end

a = Time.at(1367452799, 999999999, :nsec, in: "UTC"); b = Time.utc(2013, 5, 2)
p b <=> a, a <=> b, b > a, a == b, Time.at(1367452799, 500000000, :nsec, in: "UTC") < b

e = Enumerator.new { |y| y << 1; :done }
p e.lazy.each { }, e.lazy.map { _1 }.each { }, e.lazy.take(0).each { }

p({ "x" => 1 }.zip({ "x" => 3 }), { a: 1 }.zip([1], { b: 2 }.each))

class K
  attr_reader :v
  def initialize(v) = @v = v
  def hash = @v.hash
  def eql?(o) = o.is_a?(K) && o.v == @v
end
p [1, 2].uniq { K.new(0) }.size, [K.new(1), K.new(1)].uniq { |x| x }.size
arr = [1, 2]; p arr.uniq! { K.new(0) }, arr

t = Time.utc(2026, 10, 26, 1, 2, 3)
p t.strftime("%H:%M:%S.178363000 %z"), t.strftime("x123456789"), t.strftime("%40Y").size, t.strftime("%05d|%-5d|%_3m")

r1 = -Rational(1788393600000000001, 1000000000); r2 = -Rational(1788393600000000002, 1000000000)
p r1 <=> r2, [r1, 0] <=> [r2, 1], [r1, r2].min == r2, Rational(1, 3) <=> 0, 0 <=> Rational(-1, 3)

h = { "a" => 3, "b" => 1, "c" => 2 }
p h.min { |(_, x), (_, y)| x <=> y }, h.max { |x, y| x[1] <=> y[1] }, h.minmax { |x, y| x[1] <=> y[1] }, h.min(1) { |x, y| x[1] <=> y[1] }

p ("A".."AZ").to_a.size, ("Y".."AB").to_a, "Ab".upto("B").to_a, "".upto("a").to_a, "".upto("").to_a, "az".upto("bc").to_a
p "a".force_encoding("US-ASCII").upto("b".force_encoding("US-ASCII")).map(&:encoding).uniq
