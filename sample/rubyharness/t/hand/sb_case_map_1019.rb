# case mapping in single-byte encodings: ISO-8859 / Windows-125x map their own letters (through UTF-8 and back, a
# character with no image staying), the other pages and ASCII-8BIT map ASCII only; casecmp? folds in the encoding;
# an invalid String pattern for scan / sub / gsub is a RegexpError
%w[ISO-8859-1 ISO-8859-2 ISO-8859-5 ISO-8859-15 Windows-1252 Windows-1251 KOI8-R].each do |en|
  out = (0..255).map do |b|
    s = b.chr.force_encoding(en)
    next nil unless s.valid_encoding?
    [:upcase, :downcase, :swapcase, :capitalize].map { |m| (s.__send__(m).bytes rescue $!.class) } + [(s.downcase(:fold).bytes rescue $!.class), (s.casecmp?(s.upcase) rescue $!.class)]
  end
  puts "#{en}"; out.each_with_index { |o, i| puts "  #{i} #{o.inspect}" }
end
yes = []; no = []
Encoding.list.each do |e|
  next if e.dummy? || !e.ascii_compatible?
  s = (128..255).map(&:chr).join.b.force_encoding(e)
  next unless s.valid_encoding? && s.length == 128
  begin
    ch = s.upcase.b != s.b || s.downcase.b != s.b
  rescue => x
    ch = x.class
  end
  (ch == true ? yes : no) << "#{e.name}#{ch == false ? '' : "(#{ch})"}"
end
puts "MAPS: #{yes.sort.join(' ')}"
puts "ASCII-ONLY: #{no.sort.join(' ')}"
u = "\xA1".force_encoding("UTF-8"); p(("".scan(u) rescue $!), ("abc".sub(u, "") rescue $!), ("abc".gsub(u, "") rescue $!), "a-b".gsub("-", "+"))
