# A #dup of an "r+" IO.popen keeps its own write side: the child sees EOF only after every writer closed.
f = IO.popen([RbConfig.ruby, '-e', '$>.write($<.read)'], 'r+')
f2 = f.dup
f.puts "foo"
f2.puts "bar"
f.close_write
f2.close_write
p f.read, f2.read
f2.close; f.close
g = IO.popen([RbConfig.ruby, '-e', '$>.write($<.read.upcase)'], 'r+')
g2 = g.dup
g.puts "a"; g2.puts "b"
g.close_write
g2.close
p g.read
g.close
