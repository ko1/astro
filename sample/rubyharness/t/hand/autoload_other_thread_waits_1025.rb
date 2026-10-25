# a constant another thread is still autoloading is not there yet: the reader waits for the file to finish (zeitwerk)
require 'tmpdir'
Dir.mktmpdir do |d|
  File.write("#{d}/aw_mod.rb", "module AwMod\n  $q << :started\n  sleep 0.3\n  def self.works? = true\nend\n")
  autoload :AwMod, "#{d}/aw_mod.rb"
  $q = Queue.new
  t = Thread.new { AwMod }
  $q.pop
  p AwMod.works?
  p t.value.equal?(AwMod)
  module AwNs; end
  File.write("#{d}/aw_inner.rb", "module AwNs::Inner\n  $q << :started\n  sleep 0.3\n  X = 1\nend\n")
  AwNs.autoload :Inner, "#{d}/aw_inner.rb"
  t = Thread.new { AwNs::Inner }
  $q.pop
  module AwNs; p Inner::X; end
  t.join
end
