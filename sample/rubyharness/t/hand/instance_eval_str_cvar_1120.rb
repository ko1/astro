def t(name) = (r = (yield rescue "#{$!.class}: #{$!.message}"); puts "#{name}: #{r.inspect}")
class K1; @@c = 5; def via = instance_eval("@@c"); def other(o) = o.instance_eval("@@c"); def self.cm = instance_eval("@@c")
  def setit = instance_eval("@@d = 7; @@d"); def self.d = @@d; def defd = instance_eval("defined?(@@c)"); end
class K2; @@c = 9; end
t("top ieval obj") { K1.new.instance_eval("@@c") }
t("top ieval class") { K1.instance_eval("@@c") }
t("top class_eval") { K1.class_eval("@@c") }
t("top module_eval set") { K1.class_eval("@@e = 1; class_variables.sort") }
t("in method self") { K1.new.via }
t("in method other") { K1.new.other(K2.new) }
t("in method other str") { K1.new.other("s") }
t("class method") { K1.cm }
t("set in ieval") { [K1.new.setit, K1.d] }
t("defined") { K1.new.defd }
t("top defined") { K1.new.instance_eval("defined?(@@c)") }
t("top set") { K1.new.instance_eval("@@z = 1") }
t("ieval block top") { K1.new.instance_eval { @@c } }
t("in class body") { class K2; R = K1.new.instance_eval("@@c"); end; K2::R }
t("singleton ieval") { K1.singleton_class.instance_eval("@@c") }
t("iexec str const") { K1.new.instance_eval("self.class") }
