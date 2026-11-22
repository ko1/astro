# a #to_str that returns neither a String nor nil: CRuby's "can't convert X into String (X#to_str gives Y)"; a #to_path result goes through StringValue
o = Object.new; def o.to_str = 1
def t = (yield rescue "#{$!.class}: #{$!.message}")
s = "abc"
%i[+ concat << prepend include? start_with? end_with? index rindex count delete squeeze tr tr_s casecmp casecmp? replace insert center ljust rjust split partition rpartition chomp delete_prefix delete_suffix lines unpack unpack1 crypt force_encoding scan sub gsub match match? ==  eql? <=> sum % * ].each do |m|
  ar = case m
       when :insert then [0, o]
       when :center, :ljust, :rjust then [5, o]
       when :tr, :tr_s then [o, "x"]
       when :sub, :gsub then ["a", o]
       when :upto then [o]
       when :* , :sum then [o]
       else [o] end
  puts "#{m}: #{t { s.dup.__send__(m, *ar) }}"
end
puts "Array#join: #{t { [1, 2].join(o) }}"
puts "File.join: #{t { File.join("a", o) }}"
puts "String.new: #{t { String.new(o) }}"
puts "Kernel#String: #{t { String(o) }}"
puts "File.open: #{t { File.open(o) }}"
puts "Symbol: #{t { :a.start_with?(o) }}"
puts "Integer(): #{t { Integer(o) }}"
puts "Array#pack: #{t { [o].pack("a") }}"
puts "ENV[]: #{t { ENV[o] }}"
puts "Regexp.new: #{t { Regexp.new(o) }}"
puts "Regexp.escape: #{t { Regexp.escape(o) }}"
puts "str ===: #{t { s === o }}"
pth = Object.new; def pth.to_path = 2
nl = Object.new; def nl.to_str = nil
good = Object.new; def good.to_str = "x"
[o, pth, good].each do |x|
  puts t { File.join("a", x) }, t { File.exist?(x) }, t { File.fnmatch(x, "a") }, t { File.basename(x) }, t { "s" + x }, t { "abc".count(x) }, t { "abc".casecmp(x) }, t { "abc".casecmp?(x) }, t { "abc" <=> x }, t { [1].join(x) }, t { ENV.fetch(x, 0) }
end
