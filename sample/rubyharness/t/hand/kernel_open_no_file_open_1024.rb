# Kernel#open does not send File.open (CRuby opens the file in C, rb_io_s_open), so a stubbed File.open is not reached
# (thor's runner_spec stubs File.open while URI.open reads a fixture)
require "tmpdir"
Dir.mktmpdir do |d|
  path = File.join(d, "t.txt")
  File.write(path, "hi\n")
  class << File
    alias __o_open open
    def open(*a, **k, &b) = (p [:stubbed, File.basename(a[0].to_s)]; __o_open(*a, **k, &b))
  end
  p open(path, &:read)
  f = open(path); p [f.class, f.read]; f.close
  p open(path, "r") { |io| io.gets }
  p File.open(path, &:read)
  class << File
    alias open __o_open
  end
end
