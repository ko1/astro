# An uncaught exception is still reported after an at_exit handler calls exit / abort (mkmf's
# "*** extconf.rb failed ***" banner is an abort in at_exit; koruby hid every extconf error behind it).
# Only exit! skips the report.  Each case runs in a child so its exit status and stderr are visible.
rb = RbConfig.ruby
[
  'at_exit { abort "banner" }; raise "boo"',
  'at_exit { exit 3 }; raise "boo"',
  'at_exit { puts 1 }; at_exit { exit 4 }; at_exit { raise "z" }; raise "boo"',
  'at_exit { exit 3 }; exit 5',
  'at_exit { $stderr.puts "x"; Process.exit!(21) }; raise "y"',
  'fork { at_exit { exit 3 }; raise "boo" }; Process.wait; p $?.exitstatus',
  'fork { at_exit { abort "ab" }; raise "boo2" }; Process.wait; p $?.exitstatus',
].each do |src|
  out = IO.popen([rb, "-e", src, err: [:child, :out]], &:read)
  puts "#{src.inspect} => #{$?.exitstatus}", out.gsub(/^\tfrom .*\n/, "")
end
