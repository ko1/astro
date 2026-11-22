def t = (yield; :ok) rescue [$!.class, $!.message]
f = File.open("/dev/full", "w"); p t { f.write("x"); f.flush }
f2 = File.open("/dev/full", "w"); p t { f2.syswrite("x") }
f3 = File.open("/dev/full", "w"); f3.sync = true; p t { f3.write("x") }
f4 = File.open("/dev/full", "w"); p t { f4.print("x"); f4.close }
r, w = IO.pipe; r.close; p t { w.write("x"); w.flush }
r2, w2 = IO.pipe; r2.close; p t { w2.syswrite("x") }
r3, w3 = IO.pipe; r3.close; p t { w3.print("y"); w3.close }
f5 = File.open("/dev/null", "w"); p t { f5.write("x"); f5.flush; f5.close }
r9, w9 = IO.pipe; $stdout.reopen(w9); r9.close; x = t { puts "q" * 70000 }; STDERR.puts x.inspect
