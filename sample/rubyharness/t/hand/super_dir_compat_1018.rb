# super in a block whose self was rebound (instance_eval, define_method) is a TypeError naming the classes' #to_s;
# a missing super's NoMethodError has #receiver / #name; caller(lev, 0) is [] at any depth; Thread.each_caller_location(start, len).
# Dir: chdir with no HOME, a plain chdir inside a chdir block warns (naming the block), another thread's raises; unknown keywords.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/0x\h+/, "XX")}"; end
class Sup; def foo = [:super, self.class]; end
class Sub < Sup
  def foo = Object.new.instance_eval { super() }
  def bar = [1].map { super_ok }
  def super_ok = :ok
end
class Sub2 < Sup; define_method(:foo) { Object.new.instance_eval { super() } }; end
class Sub3 < Sup; def foo = [1].map { super() }; end
t(:ie) { Sub.new.foo }
t(:dm_ie) { Sub2.new.foo }
t(:blk) { Sub3.new.foo }
o = Class.new { def foo; super; end }.new
t(:missing) { begin; o.foo; rescue NoMethodError => e; [e.receiver.equal?(o), e.name]; end }
t(:caller0) { [caller(1000, 0), caller(0, 0), caller(1, 1).size] }
t(:each_cl) { a = []; tap { Thread.each_caller_location(1, 1) { |x| a << x.label } }; a }
require 'tmpdir'; require 'fileutils'
def Warning.warn(msg, **) = puts("warn: #{msg.gsub(/\/\S*:\d+/, 'F:L').lines.first}")
Dir.mktmpdir do |root|
  %w[a b c].each { |n| FileUtils.mkdir_p("#{root}/#{n}/dir") }
  FileUtils.touch("#{root}/a/foo.c"); FileUtils.touch("#{root}/b/bar.c")
  t(:chdir_noarg) { h = ENV.delete("HOME"); begin; Dir.chdir; ensure; ENV["HOME"] = h; end }
  t(:conflict) { pwd = Dir.pwd; Dir.chdir(root) { Dir.chdir(pwd) }; :ok }
  t(:unknown_kw) { Dir.open(root, xawqij: "a") {} }
  t(:glob_base) { [Dir.glob("*/*.c", base: root), Dir.chdir(root) { Dir.glob("*.c", base: "a") }, Dir.chdir(root) { Dir.glob("*/", base: "a") }, Dir.chdir(root) { Dir.glob("**/*/", base: "a") }, Dir.glob("*/", base: root).sort] }
  t(:glob_nil_elem) { a = [File.join(root, "*")]; Dir.glob(a).size }
  t(:thread_chdir) do
    q = Thread::Queue.new
    th = Thread.new { q.pop; Dir.chdir(Dir.pwd) rescue $!.class }
    Dir.chdir(root) { q.push nil; th.value }
  end
end
# glob: a trailing lone backslash, a '/' inside [...]; __method__ in a class body opened by eval is nil
Dir.mktmpdir do |root|
  %w[a b c].each { |n| Dir.mkdir("#{root}/#{n}") }
  t(:glob_esc) { [Dir.glob(File.join(root, 'a\\')).map { _1.sub(root, "R") }, Dir.glob(File.join(root, '[abc/def]')).map { _1.sub(root, "R") }] }
end
def eval_class_method = eval("class TCX; __method__; end")
t(:method_in_eval_class) { [eval_class_method, [1].map { __method__ }, binding.eval("__method__")] }
