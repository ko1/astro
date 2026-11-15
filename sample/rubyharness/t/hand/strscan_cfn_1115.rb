require "strscan"

# scan / skip / matched_size / pos= / pointer= : the C hits and what they hand back to Ruby
def show(tag)
  r = begin
    yield
  rescue Exception => e
    [e.class, e.message]
  end
  p [tag, r]
end

s = StringScanner.new("foo bar  baz\nqux 123")
show(:scan_re) { s.scan(/\w+/) }
show(:msize) { s.matched_size }
show(:pos) { s.pos }
show(:skip_re) { s.skip(/\s+/) }
show(:msize2) { s.matched_size }
show(:scan_miss) { s.scan(/\d+/) }
show(:msize_nil) { s.matched_size }
show(:matched_nil) { s.matched }
show(:scan_same_again) { [s.scan(/\w+/), s.matched_size, s.pos, s.matched, s.pre_match, s.post_match] }
show(:skip_miss) { s.skip(/x/) }
show(:scan_str) { [s.scan("  "), s.matched_size, s.pos] }
show(:skip_str) { [s.skip("baz"), s.matched_size, s.pos] }
show(:scan_anchor) { [s.scan(/\n^qux/), s.matched_size] }
show(:skip_eol) { [s.skip(/ $/), s.skip(/ /), s.pos] }
show(:caps) { [s.scan(/(\d)(\d)(x)?/), s[0], s[1], s[2], s[3], s.matched_size, s.captures] }
show(:rest) { [s.rest, s.eos?] }

# pos= / pointer=
show(:pos_set) { [(s.pos = 4), s.pos, s.scan(/\w+/)] }
show(:pos_neg) { [(s.pos = -3), s.pos, s.rest] }
show(:pointer_set) { [(s.pointer = 0), s.pointer, s.scan(/fo/)] }
show(:pos_end) { [(s.pos = s.string.bytesize), s.eos?] }
show(:pos_over) { s.pos = s.string.bytesize + 1 }
show(:pos_under) { s.pos = -(s.string.bytesize + 1) }
show(:pos_float) { s.pos = 2.9 }
o = Object.new
def o.to_int = 5
show(:pos_to_int) { [(s.pos = o).equal?(o), s.pos] }
show(:msize_after_pos) { s.pos = 0; s.scan(/foo/); s.pos = 8; [s.matched_size, s.matched, s.pos] }

# multibyte: the character cursor after pos=, scan, skip
m = StringScanner.new("あいう abc えお")
show(:mb1) { [m.scan(/あい/), m.matched_size, m.pos, m.charpos] }
show(:mb2) { [m.skip(/う /), m.pos, m.charpos] }
show(:mb3) { m.pos = 3; [m.scan(/./), m.pos, m.charpos, m.matched_size] }
show(:mb4) { m.pos = 1; [m.pos, (m.scan(/./) rescue :err).class] }

# getch / get_byte leave a String as the match
g = StringScanner.new("xyz")
show(:getch) { [g.getch, g.matched_size, g.get_byte, g.matched_size, g.matched] }
show(:unscan) { g.unscan; [g.pos, g.matched_size] }

# a #to_str pattern
q = Object.new
def q.to_str = "y"
show(:scan_to_str) { [g.scan(q), g.matched_size] }

# the subject changed under the scanner
t = +"hello world"
ts = StringScanner.new(t)
show(:mut1) { [ts.scan(/hello /), ts.matched_size] }
t << " and more"
show(:mut2) { [ts.scan(/world and/), ts.matched_size, ts.pos] }
t.replace("he")
show(:mut3) { [(ts.scan(/x/) rescue :err), ts.eos?] }
show(:string_set) { ts.string = "new text"; [ts.pos, ts.matched_size, ts.scan(/new/), ts.matched_size] }

# a frozen scanner (koruby raises FrozenError where CRuby scans: not compared here)
f = StringScanner.new("abc").freeze
show(:frozen_msize) { f.matched_size }

# a subclass that overrides and calls super; reflection
class MyScanner < StringScanner
  def scan(pat) = [:mine, super]
  def matched_size = [:ms, super]
end
ms = MyScanner.new("abc def")
show(:sub_scan) { [ms.scan(/abc/), ms.matched_size, ms.skip(/ /), ms.pos] }
show(:arity) { [StringScanner.instance_method(:scan).arity, StringScanner.instance_method(:skip).arity,
                StringScanner.instance_method(:matched_size).arity, StringScanner.instance_method(:pos=).arity] }
show(:public) { [:scan, :skip, :matched_size, :pos=, :pointer=].map { |n| StringScanner.public_method_defined?(n) } }
show(:send) { x = StringScanner.new("12 ab"); [x.send(:scan, /\d+/), x.public_send(:skip, / /), x.method(:scan).call(/ab/), x.__send__(:matched_size)] }

# binary and US-ASCII subjects; a pattern used on two scanners
b = StringScanner.new("\xff\xfeab".b)
show(:bin) { [b.scan(/../n).bytes, b.matched_size, b.skip(/a/), b.pos] }
re = /[a-z]+/
a1 = StringScanner.new("abc 1"); a2 = StringScanner.new("zz")
show(:two) { [a1.scan(re), a2.scan(re), a1.matched_size, a2.matched_size, a1.scan(re), a2.scan(re)] }

# a tokenizer loop (the benchmark's shape)
tok = StringScanner.new("query { a(b: 1) { c d } }")
out = []
until tok.eos?
  tok.skip(/\s+/)
  if tok.skip(/[a-z]+/) then out << [:id, tok.string.byteslice(tok.pos - tok.matched_size, tok.matched_size)]
  elsif tok.skip(/\d+/) then out << [:int, tok.matched_size]
  else tok.pos += 1; out << [:p, tok.string.getbyte(tok.pos - 1)]
  end
end
p out
