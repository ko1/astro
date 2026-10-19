# a transcoding stream converts as it reads (CRuby's readconv): separators, getc, errors
require "tmpdir"
Dir.mktmpdir do |d|
  path = File.join(d, "t")
  t = ->(data, mode, &blk) { File.binwrite(path, data); File.open(path, mode) { |f| blk.(f) } }
  show = ->(e) { [e.class, e.message, (e.error_bytes.dump rescue e.error_char.dump)] }
  p t.("before ÿ after", "r:utf-8:iso-8859-1") { |f| s = f.gets("\xFF".force_encoding("iso-8859-1")); [s, s.encoding] }
  p t.("\e$B\x23\x30\x23\x31\e(B", "r:iso-2022-jp:euc-jp") { |f| [f.getc, f.getc, f.getc] }
  p t.("\xa1xyz", "r:euc-jp:utf-8") { |f| begin; f.getc; rescue => e; [show.(e), f.read(10)]; end }
  p t.("a\xa1", "r:euc-jp:utf-8") { |f| r = [f.getc]; begin; f.getc; rescue => e; r << show.(e); end; r }
  p t.("ab\xa4\xa2\x8e", "r:euc-jp:utf-8") { |f| r = []; begin; loop { x = f.getc or break; r << x }; rescue => e; r << show.(e); end; r }
  p t.("\xa4\xa2\xa1\xa1z", "r:euc-jp:iso-8859-1") { |f| begin; f.read; rescue => e; show.(e); end }
  p t.("\xe3\x81\x82z", "r:utf-8:iso-8859-1") { |f| begin; f.getc; rescue => e; show.(e); end }
  p t.("あ\x82\xa0", "r:utf-8:euc-jp") { |f| [f.getc.dump, (f.set_encoding("shift_jis", "euc-jp"); f.getc.dump)] }
  p t.("あ\x82\xa0", "r:utf-8:euc-jp") { |f| [f.getc.dump, (f.set_encoding(nil); f.read.b.dump)] }
  p t.("line1\nline2\nあ\n", "r:utf-8:euc-jp") { |f| f.each_line.map { |l| [l.encoding.to_s, l.bytesize] } }
  p t.("a\r\nb\r\n", "rt:utf-8:euc-jp") { |f| f.read }
  p t.("あい", "r:utf-8:euc-jp") { |f| f.ungetc("0"); [f.read.dump] }
  p t.("あx", "r:utf-8:euc-jp") { |f| [f.getc.dump, (f.read(1) rescue $!.class), f.eof?] }
  p t.("あ" * 5000, "r:utf-8:euc-jp") { |f| s = f.read; [s.bytesize, s.encoding.to_s, s.valid_encoding?] }
end
IO.pipe do |r, w|
  r.set_encoding("euc-jp:utf-8")
  w << "\xa4\xa2\xa4\xa4\n"; w.close
  p r.gets, r.gets
end
# invalid: / undef: :replace on a converting read; gets(limit) does not split a character; File.read's encoding: "BOM|..."
Dir.mktmpdir do |d|
  path = File.join(d, "t")
  File.binwrite(path, "a\x80b")
  p File.open(path, "r:utf-8:euc-jp", invalid: :replace, &:read), File.open(path, "r:utf-8:euc-jp", invalid: :replace, replace: "", &:read)
  p File.open(path, "r:utf-8:euc-jp", undef: :replace) { |f| [(f.read rescue $!.class), f.read] }
  File.binwrite(path, "a�b")
  p File.open(path, "r:utf-8:euc-jp", undef: :replace, &:read), File.open(path, "r:utf-8:euc-jp", invalid: :replace) { |f| [(f.read rescue $!.class), f.read] }
  File.binwrite(path, "\xa4\xa2\xa4\xa4\xa4\xa6\n\xa4\xa8")
  p (1..6).map { |n| File.open(path, "r:euc-jp") { |f| f.gets(n).bytesize } }
  File.binwrite(path, "﻿a\xff")
  r = File.read(path, encoding: "BOM|UTF-8"); p r, r.encoding, r.valid_encoding?
  r = File.read(path, encoding: "BOM|UTF-8:UTF-8"); p r, r.valid_encoding?
end
# "rb:ext[:int]" keeps the encodings; ungetc(Integer) in a multibyte encoding; each_char / getc split as String does
Dir.mktmpdir do |d|
  path = File.join(d, "t")
  File.binwrite(path, "a\r\n\xc2\xa2")
  p %w[rb rb:euc-jp rb:euc-jp:utf-8 r].map { |m| File.open(path, m) { |f| r = f.read; [r.b, r.encoding.to_s] } }
  File.binwrite(path, "A")
  p File.open(path, "r:GB18030") { |f| f.ungetc(0x8431A439); s = f.read; [s.b, s.encoding.to_s] }, File.open(path, "r:euc-jp") { |f| f.ungetc(0xa4a2); f.read.b }
  File.open(File::NULL, "rt:us-ascii") { |f| f.ungetc("あ"); p f.each_char.map { |c| [c.b, c.encoding.to_s] } }
  File.binwrite(path, "\xE3\x81")
  p %w[r rt].map { |m| File.open(path, m) { |f| [f.getc, f.getc, f.getc] } }
  File.binwrite(path, "a\xE3\x41あ\xF0\x9F\x98\x80\xC3")
  p File.open(path) { |f| f.each_char.to_a }
  p((File.open(path, "r:utf-16be") {} rescue $!.class), File.open(path, "rb:utf-16be") { |f| f.external_encoding.to_s })
  f1 = File.open(path, "rb:UTF-16LE"); f2 = File.open(path, "r:UTF-8"); f1.reopen(f2); p f1.external_encoding; f1.close; f2.close
end
r, w = IO.pipe; r.close; w.close
class << r; undef_method :closed?; end
p r.inspect, (r.autoclose? rescue $!.class)
