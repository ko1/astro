# frozen_string_literal: true
# koruby has no continuations: Kernel#callcc is left undefined, so respond_to?(:callcc) is false and
# callers that check it (as CRuby's own tests do) take their no-callcc path.
Warning.warn("#{__FILE__}: warning: callcc is obsolete; use Fiber instead\n") if $VERBOSE != nil
class Continuation
  class << self; undef_method :new; end
  def call(*) = raise(NotImplementedError, "continuations are not supported")
  alias [] call
end
