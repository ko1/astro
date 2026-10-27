# bullet / rspec let (2026-10-27, 11): `super` into a define_method'd method runs its body under the refinements
# where its block was written, as a plain call does (rspec's let memo calls the block's method by super from its own file)
require "tmpdir"
module KzMemo
  def let(name, &blk)
    (@kz_mod ||= Module.new.tap { |m| include m }).__send__(:define_method, name, &blk)
    define_method(name) { (@memo ||= {}).fetch(name) { @memo[name] = super(&nil) } }
  end
  def dm(name, &blk) = define_method(name, &blk)
  def describe(&blk) = Class.new { extend KzMemo }.tap { |k| k.module_exec(&blk); $kz_groups << k }
end
$kz_groups = []
Dir.mktmpdir do |d|
  f = File.join(d, "kz_spec.rb")
  File.write(f, <<~RUBY)
    module KzRef; refine(Object) { def kz_key = :refined }; end
    using KzRef
    KzMemo.instance_method(:describe).bind_call(Object.new.extend(KzMemo)) do
      let(:a) { 1.kz_key }
      let(:b) { [1].map { |o| o.kz_key }.first }
      dm(:c) { 1.kz_key }
    end
  RUBY
  load f
end
g = $kz_groups.last.new
p [(g.a rescue $!.class), (g.b rescue $!.class), (g.c rescue $!.class)]
p (1.kz_key rescue $!.class)
