# Marshal of a cloned core class's instance, and class names in another encoding.

S = String.clone; A = Array.clone; H = Hash.clone; R = Regexp.clone
s = S.new("abc"); s.instance_variable_set(:@x, 1)
[s, A.new([1, "x"]), H[1, 2], R.new("a.b", Regexp::IGNORECASE)].each do |o|
  d = Marshal.dump(o); l = Marshal.load(d)
  p d, l, l.class, l.instance_variables
end
p Hash.ruby2_keywords_hash?(H.new)

module M; end
iso = Encoding::ISO_8859_1
c = Class.new { attr_accessor "r\xe9sum\xe9".force_encoding(iso) }
M.const_set("R\xe9sum\xe92".force_encoding(iso), c)
p c.name, c.name.encoding
st = Struct.new("r\xe9sum\xe9".force_encoding(iso).intern)
M.const_set("R\xe9sum\xe9".force_encoding(iso), st)
p Marshal.dump(c.new), Marshal.load(Marshal.dump(c.new)).class == c
p Marshal.load(Marshal.dump(st.new(1))) == st.new(1)
p Marshal.load(Marshal.dump(c)) == c

y = "r\xe9".force_encoding(iso).to_sym
p "a#{y}b".encoding, "#{y}=".encoding

o = Object.new; def o.inspect = "r\xe9".force_encoding("ISO-8859-1")
p o

sv = st.new(1)
i = sv.inspect
p i.encoding, i.valid_encoding?, sv, [sv], [sv].inspect.encoding
