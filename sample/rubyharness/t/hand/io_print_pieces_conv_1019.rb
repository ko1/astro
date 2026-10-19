# a converting IO writes each print / puts piece in its own encoding; puts' newline test is per character; encode(xml:)
require "tmpdir"
Dir.chdir(Dir.mktmpdir) do
open("t.lf", "wb:utf-8:utf-16be") { |f| f.print "\0a\0\n".force_encoding("UTF-16BE"); f.puts "\0b".force_encoding("UTF-16BE"); f.puts ["x", 1]; f.print "z", 2 }
p File.binread("t.lf")
open("t2.lf", "w:EUC-JP") { |f| f.puts "あ", ["い"], :sym; f.print "う", "\n"; f.puts }
p File.binread("t2.lf")
$, = nil
open("t3.lf", "w:EUC-JP") { |f| $\ = "!"; f.print "え"; $\ = nil }
p File.binread("t3.lf")
r, w = IO.pipe; w.binmode
w.puts(0x010a.chr(Encoding::UTF_32BE)); w.puts(0x0a01.chr(Encoding::UTF_16LE)); w.puts("a\n"); w.close
p r.read.b
p "&<>\"'".encode("EUC-JP", xml: :attr), "a'b".encode(xml: :attr), "a<b".encode(xml: :text)
end
