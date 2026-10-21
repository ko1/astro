# IO opened with xml: escapes (and for :attr, quotes) the whole stream, transcoding included; a stateful target
# (ISO-2022-JP) is decorated on the way to its stateless twin.
require "tmpdir"
Dir.mktmpdir do |d|
  Dir.chdir(d) do
    open("raw.txt", "wb", xml: :attr) {|f| f.print '&<>"\''; f.puts "丂あ" }
    p File.read("raw.txt", :mode=>"rb:ascii-8bit")
    open("ascii.txt", "wb:us-ascii", xml: :attr) {|f| f.print '&<>"\''; f.puts "丂あ" }
    p File.read("ascii.txt", :mode=>"rb:ascii-8bit")
    open("iso.txt", "wb:iso-2022-jp", xml: :attr) {|f| f.print '&<>"\''; f.puts "丂あ" }
    p File.read("iso.txt", :mode=>"rb:ascii-8bit")
    open("u16.txt", "wb:utf-16be", xml: :attr) {|f| f.print '&<>"\''; f.puts "丂あ" }
    p File.read("u16.txt", :mode=>"rb:ascii-8bit")
    open("ej.txt", "w:euc-jp:utf-8", xml: :attr) {|f| f.print "丂" }
    p File.read("ej.txt", :mode=>"rb:ascii-8bit")
    open("tx.txt", "w", xml: :text) {|f| f.print '&<>"' }
    p File.read("tx.txt")
    open("ij.txt", "w:iso-2022-jp:utf-8", xml: :attr) { |f| f.print "丂" }
    p File.read("ij.txt", mode: "rb:ascii-8bit")
  end
end
