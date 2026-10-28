# @@x in a block written at a file's top level: the cref is the top level whatever self runs it (rspec-retry's
# describe { after(:all) { @@x = nil } } is a RuntimeError on CRuby)
def t(tag)
  r = yield
  puts "#{tag}: #{r.inspect}"
rescue => e
  puts "#{tag}: #{e.class} #{e.message}"
end
t(:classnew) { Class.new { @@b = 2 }.class_variables }
t(:classnew_proc) { k = Class.new { @pr = proc { @@c = 3 }; def self.pr = @pr }; Object.new.instance_exec(&k.pr) }
t(:classnew_get) { Class.new { @@cg } }
t(:classnew_soft) { Class.new { @@cs ||= 1 } }
t(:define_method_top) { c = Class.new { define_method(:m) { @@k = 11 } }; c.new.m }
t(:def_in_classnew) { c = Class.new { def m = (@@dm = 1) }; c.new.m }
t(:module_new) { Module.new { @@mn = 1 } }
class K
  t(:in_class_block) { [1].each { @@i = 9 }; K.class_variables }
  t(:in_class_classnew) { Class.new { @@j = 10 }; K.class_variables.sort }
  t(:in_class_dm) { define_method(:dm) { @@dmk = 12 }; new.dm; K.class_variables.sort }
  def self.mk = Class.new { @@mk = 13 }
end
t(:in_method_classnew) { K.mk; K.class_variables.sort }
t(:class_eval_str) { c = Class.new; c.class_eval("[1].each { @@g = 7 }"); c.class_variables }
