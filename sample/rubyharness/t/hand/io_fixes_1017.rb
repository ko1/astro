# IO: gets separator TypeError, close_read/close_write on a closed stream, each_codepoint closing, sysseek with buffered data (2026-10-17)
def t = (yield rescue $!)
r, w = IO.pipe; w << "0123456789\n0123456789"; w.close
p t { r.gets(3, nil) }, t { r.gets(nil, 12) }
File.open(__FILE__) { |f| p t { f.readline(1, 2) }, t { f.readline(Object.new) } }
f = IO.popen(["cat"], "r+"); f.close_read; p t { f.close_read }; f.close; p t { f.close_read }, t { f.close_write }, t { f.close }
f = IO.popen(["cat"], "r+"); f.write "x"; f.close_write; p f.read, t { f.close_write }; f.close; p t { f.close_write }
r2, w2 = IO.pipe; w2.print "abc def"; w2.close; p t { r2.each_codepoint { |c| r2.close if c == 32 } }.class
File.open(__FILE__) { |f| a = [f.getc, f.getc]; a.reverse_each { |c| f.ungetc c }; p t { f.sysseek(1) }.class }
