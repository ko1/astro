# A gem whose ext/ is only ext/win32 (resolv) is pure Ruby on Linux, so its lib/resolv.rb is loaded, not koruby's
# own lib/resolv.rb (the C-extension-gem rule took any ext/ directory).  ObjectSpace.garbage_collect runs the GC
# like GC.start (it was a no-op: weakref's test never saw a dead referent), with GC.start's keywords.
require "tmpdir"
require "weakref"
Dir.mktmpdir("kogem") do |d|
  Dir.mkdir("#{d}/lib"); Dir.mkdir("#{d}/ext"); Dir.mkdir("#{d}/ext/win32")
  File.write("#{d}/lib/resolv.rb", "module KoFakeResolv; WHO = :gem; end\n")
  $LOAD_PATH.unshift("#{d}/lib")
  require "resolv"
  p defined?(KoFakeResolv::WHO) ? KoFakeResolv::WHO : :other, $LOADED_FEATURES.grep(/resolv\.rb\z/).map { File.basename(File.dirname(_1)) }
end
def make_weakref(level = 10) = level > 0 ? make_weakref(level - 1) : WeakRef.new(Object.new)
weaks = []; weak = nil
100.times do
  weaks << make_weakref
  ObjectSpace.garbage_collect; ObjectSpace.garbage_collect
  break if (weak = weaks.find { |w| !w.weakref_alive? })
end
p weak.nil?, (weak.to_s rescue $!.class)
p ObjectSpace.garbage_collect(full_mark: true, immediate_sweep: true), (ObjectSpace.garbage_collect(foo: 1) rescue $!.class)
