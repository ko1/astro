# CRuby's ENV is shareable: an ivar set on it raises Ractor::IsolationError (mocha's ENV.stubs)
p Ractor.shareable?(ENV)
begin; ENV.instance_variable_set(:@a, 1); p :ok; rescue => e; p e.class, e.message; end
module M; def mo = (@mo ||= 1); end
ENV.extend(M)
begin; ENV.mo; rescue => e; p e.class; end
p ENV.instance_variables, ENV.instance_variable_get(:@a)
class Foo; @x = 1; end; p Foo.instance_variable_get(:@x)
