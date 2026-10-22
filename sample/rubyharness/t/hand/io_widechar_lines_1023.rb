# A UTF-16/32 stream read without conversion splits lines on its own "\n" code unit: the default separator and paragraph
# mode's "\n\n" are widened to the stream's encoding (a UTF-16LE "\n\0" left a "\0" at the head of the next line), the
# blank lines around a paragraph are skipped by code unit, also when a pipe cuts a unit in two, and a transcoding stream
# (utf-8:utf-32le) still matches in the UTF-8 it buffers.
require "tmpdir"
Dir.mktmpdir("kowide") do |d|
  path = File.join(d, "w")
  content = "\n\n\n\nhello\n\n\n\nworld"
  [Encoding::UTF_32BE, Encoding::UTF_32LE, Encoding::UTF_16BE, Encoding::UTF_16LE].each do |e|
    File.binwrite(path, content.encode(e))
    u = ->(a) { a.map { _1&.encode("UTF-8") } }
    File.open(path, "rb", encoding: e) { |f| p [e, u.([f.gets, f.gets, f.gets, f.gets, f.gets])] }
    File.open(path, "rb", encoding: e) { |f| p u.([f.gets(""), f.gets(""), f.gets("")]) }
    File.open(path, "rb", encoding: e) { |f| p u.([f.gets("", 1), f.gets("", 2), f.gets(chomp: true)]) }
    File.open(path, "rb", encoding: e) { |f| p u.(f.readlines("")), u.(f.each_line("", chomp: true).to_a) }
    File.open(path, "rb", encoding: e) { |f| p u.(f.readlines("", chomp: true)), f.lineno }
    enc = content.encode(e)
    IO.pipe do |r, w|
      r.binmode; r.set_encoding(e)
      t = Thread.new { w.binmode; w.write(enc.byteslice(0, 1)); sleep 0.01; w.write(enc.byteslice(1..)); w.close }
      p u.([r.gets(""), r.gets("")])
      t.join
    end
  end
  File.write(path, "ab\ncd\n")
  File.open(path, encoding: "utf-8:utf-32le") { |f| p f.readline.encode("UTF-8"), f.gets.encode("UTF-8"), (f.readline("\0") rescue $!.class) }
end
