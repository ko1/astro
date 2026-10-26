# w19 gem suites (2026-10-27): json_schemer (@@ in a Struct.new / Class.new block of a module body), mocktail (a
# local made in a block param default; *rest blocks' defaults reading earlier params), activemerchant (for with an
# outer scope's index), faraday-gzip (concatenated gzip members), chars (Set subclass ops), doorkeeper (net/http does
# not load resolv), sprockets / id3tag (UTF-16 encode options)
module M
  S = Struct.new(:a) do
    def set = (@@v = 1)
  end
  C = Class.new do
    def set = (@@w = 2)
    K2 = 2
    def k = K2
  end
end
M::S.new(0).set
M::C.new.set
p M.class_variables.sort, M::S.class_variables, M::C.class_variables, M::C.new.k, M.constants.sort

p(->(a = (x = 5)) { [a, x] }.call)
p(proc { |a = (x = 5)| [a, x] }.call)
p(proc { |a = (x = 1), b| [a, b, x] }.call(7))
p(proc { |a, b = (a * 2), *r, c| [a, b, r, c] }.call(1, 2))
p(proc { |a, b = (y = 3), *r| [a, b, y, r] }.call(1))
p(proc { |a, b = 1, c = (b + 1), *r| [a, b, c, r] }.call(0, 5))
p [1, 2].each_slice(1).map { |a, b = (a * 3), *r| [a, b, r] }
2.times { |a = 1| p(defined?(t2) ? t2 : :none); t2 = 1 }

def for_outer(items)
  r = []
  for item in items
    for key, value in item
      if key == :options
        for option in value
          r << option[:name]
        end
      else
        r << key
      end
    end
  end
  [r, item, key, value, option]
end
p for_outer([{ a: 1, options: [{ name: "x" }] }])
y = nil
1.times { 1.times { for y in [7, 8]; end } }
p y

require "zlib"
require "stringio"
g = Zlib.gzip("hello ") + Zlib.gzip("world")
p Zlib::GzipReader.zcat(StringIO.new(g))
gz = Zlib::GzipReader.new(StringIO.new(g))
p gz.unused, gz.read, gz.unused&.bytesize
one = Zlib.gzip("abc")
p Zlib::GzipReader.zcat(StringIO.new(one * 3)), Zlib.gunzip(one), Zlib::GzipReader.new(StringIO.new(one)).tap(&:read).unused

class CS < Set
  def initialize(*a) = (super(); @x = :i; a.each { self << _1 })
  def initialize_copy(o) = (super; @x = [:c, o.instance_variable_get(:@x)])
end
sa = CS.new(1, 2); sb = CS.new(3, 1)
%i[| & - ^ +].each { |op| r = sa.send(op, sb); p [op, r.class, r.instance_variable_get(:@x), r.to_a.size] }
p (Set[1, 2] | [3]).class, (Set[1] & Set[1, 2]).to_a

require "net/http"
p defined?(Resolv), Net::HTTP::VERSION >= "0.10.0"

s16 = "a\r\nb\rc\n".encode("UTF-16LE")
p s16.encode("UTF-8", universal_newline: true), "x\ny".encode("UTF-16LE", crlf_newline: true).bytes
nobom = "\x00\x00a\x00b\x00c".b
p nobom.encode("UTF-8", "UTF-16", invalid: :replace, undef: :replace), (nobom.encode("UTF-8", "UTF-16") rescue $!.message)
