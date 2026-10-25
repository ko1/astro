# :c_call / :c_return :new around X.new once Class#new is refined (CRuby's opt_new gives way; power_assert does this)
module R; refine Class do; def new = nil; end; end
C = Class.new
ev = []
tp = TracePoint.new(:c_call, :c_return) { |t| ev << [t.event, t.method_id, t.defined_class, (t.event == :c_return ? t.return_value.class : nil)] }
tp.enable { C.new; C.new.class }
ev.each { p _1 }
