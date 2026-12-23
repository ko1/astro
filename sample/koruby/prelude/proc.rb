# Proc#curry — partial application.
class Proc
  private def __anon_rest(pr) = pr.__send__(:__builtin_params, 1)
  def self.__curry_arity(n)
    i = Integer.try_convert(n)
    raise TypeError, "no implicit conversion of #{Kernel.__cname(n)} into Integer" if i.nil?
    raise RangeError, "integer #{i} too big to convert to 'int'" if i > 2**31 - 1
    raise RangeError, "integer #{i} too small to convert to 'int'" if i < -2**31
    i
  end
  def to_proc; self; end
  # Enumerable#zip's rb_yield_force_blockarg: a lambda takes a row (2+ values) like a proc: auto-splat, extras dropped, missing nil
  def __zip_row(row)
    ps = parameters
    lead = ps.count { |t, _| t == :req || t == :opt }
    rest = ps.any? { |t, _| t == :rest }
    return call if lead == 0 && !rest && ps.none? { |t, _| t == :req || t == :opt }   # no positional: none is passed (CRuby)
    return call(row) unless lead >= 2 || (lead == 1 && rest)
    a = rest ? row.dup : row.first(lead)
    req = ps.count { |t, _| t == :req }
    a << nil while a.size < req
    call(*a)
  end
  private :__zip_row
  def clone = super()   # no arguments, not even freeze: (CRuby)
  # Mark this Proc so a bare kwargs Hash flows through *args.  CRuby warns (and
  # skips) when the shape cannot carry the flag: no *rest, or any keyword/
  # keyrest, or a post argument after the *rest.
  def ruby2_keywords
    raise FrozenError.new("can't modify frozen Proc: #{inspect}", receiver: self) if frozen?
    case __set_ruby2_keywords(self)           # the shape check is C (see Module#ruby2_keywords)
    when 5 then warn "Skipping set of ruby2_keywords flag for proc (proc not defined in Ruby)", uplevel: 1
    when 6 then warn "Skipping set of ruby2_keywords flag for proc (proc created from method)", uplevel: 1
    when 2
      warn "Skipping set of ruby2_keywords flag for proc (proc accepts keywords or post arguments or proc does not accept argument splat)", uplevel: 1
    end
    self
  end
  def curry(n = nil)
    n = nil.equal?(n) ? (arity < 0 ? -arity - 1 : arity) : Proc.__curry_arity(n)
    # A lambda accepts curry(n) only for an n it could actually be called with:
    # at least its required count and, unless it takes a *rest, at most req+opt.
    if lambda?
      a = arity
      req = a < 0 ? -a - 1 : a
      ps = parameters
      has_rest = ps.any? { |p| p[0] == :rest }
      max = req + ps.count { |p| p[0] == :opt } + (ps.any? { |p| p[0] == :key || p[0] == :keyrest } && ps.none? { |p| p[0] == :keyreq } ? 1 : 0)   # CRuby: optional keywords take one more positional (rb_iseq_min_max_arity)
      if n < req || (!has_rest && n > max)
        raise ArgumentError, "wrong number of arguments (given #{n}, expected #{has_rest ? "#{req}+" : max == req ? req : "#{req}..#{max}"})"
      end
    end
    # Always return a curried Proc (arity -1, params [[:rest]]) — even when the
    # required count is already 0 (a variadic/0-arg callee), where the old
    # immediate-call form returned the result instead of a Proc.
    f = self   # capture the callee as a local so it survives instance_exec self-rebind
    lam = lambda?   # CRuby: the curried Proc keeps the callee's lambda-ness
    make = nil
    step = ->(got, more, blk) do
      all = got + more
      next f.call(*all, &blk) if all.length >= n
      warn "given block not used", uplevel: 0 if blk   # only the call that completes the arguments gets it (CRuby)
      make.call(all)
    end
    make = ->(got) { __curried(lam ? ->(*more, &blk) { step.call(got, more, blk) } : proc { |*more, &blk| step.call(got, more, blk) }) }
    make.call([])
  end

  # CRuby's curried Proc is a builtin with no source of its own: it reports
  # [[:rest]] whatever the implementation's parameter is named, has no
  # #source_location, and refuses #binding.
  private def __curried(pr)
    pr.singleton_class.class_eval do
      define_method(:parameters) { |**| [[:rest]] }
      define_method(:source_location) { nil }
      define_method(:source_range) { nil }
      define_method(:binding) { raise ArgumentError, "Can't create Binding from C level Proc" }
    end
    pr
  end
  # Ruby 4.1: where this proc's block or lambda was written, or nil when it has
  # no Ruby source of its own (a C method turned into a proc).
  def source_range = Ruby::SourceRange.__send__(:__build, __source_range_info)
  private :__source_range_info
  def syntax_tree
    require "koruby/backtrace_node"
    Koruby::BacktraceNode.node_of_range(source_range)   # nil where CRuby keeps no source (-e, eval) or it changed
  end

  # Function composition: (f >> g).(x) == g(f(x)); (f << g).(x) == f(g(x)).
  # The result is a lambda iff the first-executed proc is (matches CRuby):
  # for >> that is self, for << that is the argument g.
  # A block given to the composition goes to whichever half runs FIRST (CRuby).
  def >>(g); pub = Kernel.__resp(g, :call); raise TypeError, "callable object is expected" unless pub || Kernel.__resp(g, :call, true); f = self; __anon_rest(lambda? ? ->(*a, **kw, &b) { pub ? g.call(f.call(*a, **kw, &b)) : g.__send__(:call, f.call(*a, **kw, &b)) } : proc { |*a, **kw, &b| pub ? g.call(f.call(*a, **kw, &b)) : g.__send__(:call, f.call(*a, **kw, &b)) }); end
  def <<(g); pub = Kernel.__resp(g, :call); raise TypeError, "callable object is expected" unless pub || Kernel.__resp(g, :call, true); f = self; __anon_rest((Kernel.__resp(g, :lambda?) ? g.lambda? : true) ? ->(*a, **kw, &b) { f.call(g.call(*a, **kw, &b)) } : proc { |*a, **kw, &b| f.call(g.call(*a, **kw, &b)) }); end
end
# Ruby 4.1 #source_range: where the `def` (or the define_method block) was
# written, or nil for a method with no Ruby source.
class Method
  private def __anon_rest(pr) = pr.__send__(:__builtin_params, 1)
  class << self; undef_method :new; end   # made only by #method (CRuby)
  def clone = super()   # no arguments, not even freeze: (CRuby)
  def box = nil   # the Ruby::Box the method belongs to: koruby has no boxes (CRuby without RUBY_BOX: nil); Method only, UnboundMethod has none
  def source_range = Ruby::SourceRange.__send__(:__build, __source_range_info)
  private :__source_range_info
  def syntax_tree
    require "koruby/backtrace_node"
    Koruby::BacktraceNode.node_of_range(source_range)   # nil where CRuby keeps no source (-e, eval) or it changed
  end

  def >>(g); pub = Kernel.__resp(g, :call); raise TypeError, "callable object is expected" unless pub || Kernel.__resp(g, :call, true); m = self; __anon_rest(->(*a, **kw, &b) { pub ? g.call(m.call(*a, **kw, &b)) : g.__send__(:call, m.call(*a, **kw, &b)) }); end
  def <<(g); pub = Kernel.__resp(g, :call); raise TypeError, "callable object is expected" unless pub || Kernel.__resp(g, :call, true); m = self; __anon_rest((Kernel.__resp(g, :lambda?) ? g.lambda? : true) ? ->(*a, **kw, &b) { m.call(g.call(*a, **kw, &b)) } : proc { |*a, **kw, &b| m.call(g.call(*a, **kw, &b)) }); end
  # Method#curry — curry the method's lambda form.  Uses the *method's* arity
  # (Method#to_proc wraps in a variadic forwarder, so its own arity is unreliable).
  def curry(*args)
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0..1)" if args.size > 1
    a = arity
    req = a < 0 ? -a - 1 : a
    if args.empty? || nil.equal?(args[0])
      n = req
    else
      n = Proc.__curry_arity(args[0])
      # n must be at least the required count, and — unless the method takes a
      # rest arg (unbounded) — no more than req+opt (its maximum). CRuby raises
      # ArgumentError otherwise.
      ps = parameters
      has_rest = ps.any? { |p| p[0] == :rest }
      max = req + ps.count { |p| p[0] == :opt } + ((ps.any? { |p| p[0] == :key || p[0] == :keyrest } && ps.none? { |p| p[0] == :keyreq }) ? 1 : 0)   # CRuby: optional keywords take one more positional (rb_iseq_min_max_arity)
      if n < req || (!has_rest && n > max)
        raise ArgumentError, "wrong number of arguments (given #{n}, expected #{has_rest ? "#{req}+" : max == req ? req : "#{req}..#{max}"})"
      end
    end
    to_proc.curry(n)
  end
end

class UnboundMethod
  def clone = super()   # no arguments, not even freeze: (CRuby)
  class << self; undef_method :new; end   # made only by #instance_method / #unbind (CRuby)
  def source_range = Ruby::SourceRange.__send__(:__build, __source_range_info)
  private :__source_range_info
  def syntax_tree
    require "koruby/backtrace_node"
    Koruby::BacktraceNode.node_of_range(source_range)   # nil where CRuby keeps no source (-e, eval) or it changed
  end
end
