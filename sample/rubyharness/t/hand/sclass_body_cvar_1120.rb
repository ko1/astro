# @@x written in a `class << X` body: the lexical class around the body (CRuby skips the singleton); at the top level, an error
def t(name) = (r = (yield rescue "#{$!.class}: #{$!.message}"); puts "#{name}: #{r.inspect}")
class SC1; @@a = 1; end
t("top sclass write") { eval("class << SC1; @@y = 2; end"); SC1.class_variables.sort }
t("top sclass read") { eval("class << SC1; @@a; end") }
t("top sclass obj") { o = Object.new; eval("class << o; @@q = 1; end") }
class SC2
  @@b = 3
  class << self
    @@c = 4
    def cm = @@b
  end
  R = [class_variables.sort, singleton_class.class_variables.sort]
end
t("in class") { [SC2::R, SC2.cm] }
module SM
  @@m = 5
  class << self; X = @@m; end
end
t("in module") { SM.singleton_class::X }
class SC3; def m = (class << self; @@d = 6; end; self.class.class_variables); end
t("in method") { SC3.new.m }
class SC4
  @@e = 7
  class << self
    class << self; @@f = 8; end
  end
end
t("nested sclass") { SC4.class_variables.sort }
t("defined?") { eval("class << SC1; defined?(@@a); end") }
