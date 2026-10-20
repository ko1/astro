# IO.allocate has no stream ("uninitialized stream", and #reopen used to crash); a stream switched to sync
# mode abandons what is still buffered at close and at exit (CRuby 4.1), and #sync= itself writes nothing
[-> { IO.allocate.print "" }, -> { IO.allocate.external_encoding }, -> { IO.allocate.internal_encoding },
 -> { IO.allocate.reopen(__FILE__) }, -> { IO.allocate.reopen(IO::NULL) }, -> { IO.allocate.closed? },
 -> { IO.allocate.fileno }, -> { IO.allocate.close }].each { |f| p((f.call rescue $!)) }
p IO.allocate.inspect.start_with?("#<IO:0x")
IO.pipe { |r, w| w.sync = false; w.write("buffered"); w.sync = true; w.close; p r.read }
IO.pipe { |r, w| w.sync = false; w.write("x"); w.sync = true; w.write("y"); w.close; p r.read }
IO.pipe { |r, w| w.sync = false; w.write("kept"); w.close; p r.read }
p IO.popen([RbConfig.ruby, "-e", '$stdout.sync = false; print "a"; $stdout.sync = true'], &:read)
p IO.popen([RbConfig.ruby, "-e", '$stdout.sync = false; print "a"; $stdout.sync = true; print "b"'], &:read)
