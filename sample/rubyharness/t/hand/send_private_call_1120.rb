# NoMethodError#private_call? after send / __send__ / public_send / plain calls, and send still reaching private / protected methods
def t(name) = (r = (yield rescue "#{$!.class}: #{$!.message}"); puts "#{name}: #{r.inspect}")
pc = ->(&b) { b.call; :none } 
o = Object.new
def o.priv = :p; o.singleton_class.send(:private, :priv)
class PC; protected def prot = :pr; def call_other(x) = x.send(:prot); end
t("send miss") { begin; o.send(:nope); rescue NoMethodError => e; [e.private_call?, e.name, e.receiver.equal?(o)]; end }
t("__send__ miss") { begin; o.__send__(:nope, 1); rescue NoMethodError => e; [e.private_call?, e.args]; end }
t("public_send miss") { begin; o.public_send(:nope); rescue NoMethodError => e; e.private_call?; end }
t("plain miss") { begin; o.nope; rescue NoMethodError => e; e.private_call?; end }
t("self miss") { begin; o.instance_eval { self.nope }; rescue NoMethodError => e; e.private_call?; end }
t("vcall miss") { begin; o.instance_eval { nope }; rescue NameError => e; [e.class, e.private_call?]; end }
t("send private") { o.send(:priv) }
t("public_send private") { begin; o.public_send(:priv); rescue NoMethodError => e; [e.message[/^private method .\w+./], e.private_call?]; end }
t("send protected") { PC.new.call_other(PC.new) }
class MM; def method_missing(n, *a) = n == :ok ? :handled : super; end
t("send mm") { MM.new.send(:ok) }
t("send mm super") { begin; MM.new.send(:zz); rescue NoMethodError => e; [e.private_call?, e.message[/undefined method '\w+'/]]; end }
t("send string") { begin; o.send("nope2"); rescue NoMethodError => e; e.private_call?; end }
t("send splat") { o.send(*[:priv]) }
t("send to nil") { begin; nil.send(:nope); rescue NoMethodError => e; e.private_call?; end }
