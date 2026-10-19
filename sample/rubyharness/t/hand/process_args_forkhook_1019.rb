# Process.initgroups NUL, groups= too many, duplex popen as a redirect, IO.popen("-") through Process._fork
def t(label)
  r = yield
  p [label, r]
rescue Exception => ex
  p [label, ex.class, ex.message]
end
t(:initgroups_nul) { Process.initgroups("\0", 0) }
t(:too_many_groups) { Process.groups = [0] * (Process.maxgroups + 1) }
IO.popen("true", "r+") do |d|
  t(:duplex_value) { system("true", d => STDOUT) }
  t(:duplex_key) { system("true", STDOUT => d) }
end
t(:plain_redirect) { system("true", STDOUT => STDOUT) }

module ForkHook
  def _fork
    puts "before"
    ret = super
    puts "after"
    ret
  end
end
Process.singleton_class.prepend(ForkHook)
IO.popen("-") do |io|
  if io
    puts io.read + "bar"
  else
    puts "foo"
  end
end
