# Command line as CRuby: clustered switches (-0e, -an -F:, -we, -de), invalid option / -e / --enable wording, $-p $-l $-a,
# -00 paragraph mode, print's $, and $\\, spawn rlimit_*, -C failure, --parser=.
K = RbConfig.ruby
def run(args, input = "") = IO.popen([K, *args, err: [:child, :out]], "r+") { |io| io.write(input); io.close_write; io.read }.then { [_1.gsub(K, "PROG"), $?.exitstatus] }
p run(%w(-0e) + ["print gets"], "foo\nbar\0baz")
p run(%w(-W0 -an -F: -e) + ["p $F"], "foo:bar:baz\n")
p run(%w(-we) + ["p $VERBOSE"])
p run(%w(-e) + ['p [$-p, $-l, $-a]'])
p run(%w(-p -l -a -e) + ['p [$-p, $-l, $-a]'], "foo\n")
p run(%w(--foobarbazqux)), run(%W(-\x01)), run(%w(-Z)), run(%w(-e)), run(%w(--enable)), run(%w(--disable all -e) + ["p 1"])
p run(%w(--encoding utf-8 -e) + ["p Encoding.default_external"])
p run(%w(--version))[0].start_with?("ruby 4.1.0"), run(%w(-wr pp -e) + ["pp 1"])
p run(%w(-00 -e) + ["p gets, gets"], "foo\nbar\n\n\n\nbaz\n"), run(%w(-e) + ['$/ = ""; p $stdin.gets'], "a\n\n\nb")
p run(%w(-e) + ['$\ = "!"; $, = "-"; print "a", "b"; print; puts'], "")
p run(%w(-C /nonexist -e 1)), run(%w(--parser=prism -e) + ["p 3"])
p run(%w(-e) + ['Process.wait spawn("sh", "-c", "ulimit -c", rlimit_core: 0); p $?.success?'])
