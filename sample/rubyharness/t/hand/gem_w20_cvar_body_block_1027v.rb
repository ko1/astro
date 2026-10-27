# yard (2026-10-27, 9): a block written in a class body and called later keeps that class's cvars when the file was
# required from inside a method: past the returned body the link names a dead frame (koruby read it: wrong class / SEGV)
require "tmpdir"
module KzNM
  def self.on_invalidate(&b) = (@cbs ||= []) << b
  def self.invalidate = @cbs.each(&:call)
end
class KzRunner
  def load_it(dir) = require(File.join(dir, "kz_rr"))
  def run(n) = n == 0 ? KzNM.invalidate : run(n - 1)
end
Dir.mktmpdir do |d|
  File.write(File.join(d, "kz_rr.rb"), "class KzRR\n  def m = (@@m ||= :computed)\n  KzNM.on_invalidate { @@m = nil }\nend\n")
  KzRunner.new.load_it(d)
  r = []
  (0..12).each do |n|
    KzRR.new.m
    KzRunner.new.run(n)
    r << (KzRR.class_variable_get(:@@m).nil? ? 1 : 0)
  end
  p r
end
