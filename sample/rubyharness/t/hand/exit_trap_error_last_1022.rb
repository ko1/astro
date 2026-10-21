# The EXIT trap runs first, but what it raises is reported after the END / at_exit blocks (CRuby keeps it as errinfo) and gives the status.
def run(code) = IO.popen([RbConfig.ruby, "-"], "r+", err: [:child, :out]) { |io| io.write(code); io.close_write; io.read }.then { puts _1; p $?.exitstatus }
run %q(Signal.trap(:EXIT) {raise "EXIT"};END{raise "END1"};;END{raise "END2"};;END{raise "END3"};;)
run %q(Signal.trap(:EXIT) { puts "T" }; END { puts "E1" }; END { puts "E2" }; at_exit { puts "A" })
run %q(END { puts "E1" }; Signal.trap(:EXIT) { |x| p x }; END { puts "E2" })
run %q(Signal.trap(:EXIT) { exit 3 }; at_exit { puts "A" })
run %q(Signal.trap(:EXIT) { raise "X" }; Signal.trap(:EXIT) { puts "second" }; at_exit { puts "A" })
run %q(Signal.trap(:EXIT) { raise "X" }; at_exit { exit 4 })
