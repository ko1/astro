# Ractor on the green-thread scheduler: each Ractor is a Thread running its block
# with the Ractor as self.  There is no isolation — objects are not checked or
# moved between Ractors — so code that is Ractor-safe on CRuby runs the same here
# (the library "works inside a Ractor" tests), and make_shareable / shareable?
# keep CRuby's deep-freeze meaning.  Arguments are passed as CRuby does: a
# shareable object by reference, anything else as a deep copy.
class Ractor
  class Error < RuntimeError; end
  class RemoteError < Error
    attr_reader :ractor
    def initialize(msg = nil, ractor = nil) = (super(msg); @ractor = ractor)
  end
  class ClosedError < StopIteration; end
  class IsolationError < Error; end
  def self.__ivar_isolated = raise(IsolationError, "can't modify instance variables of a shareable Object")   # ENV's ivar
  class MovedError < Error; end
  class UnsafeError < Error; end
  class MovedObject < BasicObject; end

  # A channel any Ractor can send to; only its creator receives (not enforced here).
  class Port
    def initialize
      @q = Thread::Queue.new
      @owner = Ractor.current
      @id = @owner.__send__(:__next_port_id)
    end
    # a ractor's default port: id 0, owned by that ractor (not the creating one)
    def self.__default_for(r) = allocate.tap { |pt| pt.__send__(:__init_default, r) }
    def __init_default(r) = (@q = Thread::Queue.new; @owner = r; @id = 0)
    private :__init_default
    def send(obj, move: false)
      raise ClosedError, "The port was already closed" if @q.closed?
      @q << Ractor.__copy_arg(obj)
      self
    end
    alias << send
    def receive(timeout: nil)
      raise ClosedError, "The port was already closed" if @q.closed? && @q.empty?
      return @q.pop(timeout: timeout) if timeout   # nil when nothing came in time (Ruby 4.1)
      v = @q.pop
      raise ClosedError, "The port was already closed" if v.nil? && @q.closed? && @q.empty?
      v
    end
    def close = (@q.close; nil)
    def closed? = @q.closed?
    def __ready? = !@q.empty?
    def inspect = "#<Ractor::Port to:##{@owner.instance_variable_get(:@id)} id:#{@id}>"
  end

  @__count = 0
  @__main = nil

  def self.__next_id = (@__count += 1)

  def self.new(*args, name: nil, &blk)
    raise ArgumentError, "must be called with a block" unless blk
    unless @__warned                                  # once, even when $VERBOSE = nil silenced it (CRuby)
      @__warned = true
      if !$VERBOSE.nil? && Warning[:experimental]
        loc = caller_locations(1, 1)&.first
        Warning.warn("#{loc&.path}:#{loc&.lineno}: warning: Ractor API is experimental and may change in future versions of Ruby.\n", category: :experimental)
      end
    end
    raise TypeError, "no implicit conversion of #{Kernel.__cname(name)} into String" unless name.nil? || name.is_a?(String)
    case __proc_isolation(blk)                        # what CRuby's rb_proc_isolate refuses
    when :outer then raise IsolationError, "can not isolate a Proc because it accesses outer variables."
    when :yield then raise IsolationError, "can not isolate a Proc because it uses 'yield'."
    end
    r = allocate
    r.__send__(:__init, name, args.map { |a| __copy_arg(a) }, blk)
    r
  end

  def self.__copy_arg(obj)
    return obj if shareable?(obj)
    raise Error, "can not copy #{obj.class} object." unless __copyable?(obj, {}.compare_by_identity)
    __deep_copy(obj)
  end

  def self.__deep_copy(obj, seen = {}.compare_by_identity)
    return obj if shareable?(obj)                     # CRuby hands a shareable value over as it is
    return seen[obj] if seen.key?(obj)
    if obj.instance_of?(String)
      c = seen[obj] = obj.dup
    elsif obj.instance_of?(Array)
      c = seen[obj] = []
      obj.each { |e| c << __deep_copy(e, seen) }
    elsif obj.instance_of?(Hash) && obj.default_proc.nil?
      c = seen[obj] = {}
      c.compare_by_identity if obj.compare_by_identity?
      c.default = __deep_copy(obj.default, seen)
      obj.each { |k, v| c[__deep_copy(k, seen)] = __deep_copy(v, seen) }
    else
      return seen[obj] = __marshal_copy(obj)
    end
    c.freeze if obj.frozen?                           # the copy keeps the frozen flag
    c
  end

  def self.__marshal_copy(obj)
    Marshal.load(Marshal.dump(obj))
  rescue StandardError
    begin
      obj.dup
    rescue StandardError
      obj
    end
  end

  # what CRuby's deep copy refuses: an unshareable Proc anywhere inside (it names the outermost object)
  def self.__copyable?(obj, seen)
    case obj
    when nil, true, false, Integer, Float, Symbol, Module, Ractor, Ractor::Port then return true
    end
    return true if seen.key?(obj)
    seen[obj] = true
    return false if obj.is_a?(Proc) && !shareable?(obj)
    __refs(obj).all? { |o| __copyable?(o, seen) }
  end

  def self.main
    @__main ||= allocate.tap { |m| m.__send__(:__init_main) }
  end

  def self.current
    Thread.__current.instance_variable_get(:@__ractor) || main
  end

  def self.main? = current.equal?(main)
  def self.count = 1 + Thread.list.count { |t| t.instance_variable_get(:@__ractor) && t.alive? }

  def self.receive(timeout: nil) = current.default_port.receive(timeout: timeout)
  class << self
    alias recv receive
  end
  # `receive` inside the Ractor.new block (self is the ractor): the current one's
  private def receive(timeout: nil) = Ractor.receive(timeout: timeout)
  private def recv = Ractor.receive

  # the first of `ports` with a value waiting: [port, value]
  def self.select(*ports, timeout: nil)
    raise ArgumentError, "specify at least one port" if ports.empty?
    deadline = timeout && Process.clock_gettime(Process::CLOCK_MONOTONIC) + timeout
    spins = 0
    while true                             # not `loop`: it would swallow ClosedError (a StopIteration)
      ports.each do |pt|
        if pt.is_a?(Ractor)                    # a Ractor: ready once it has finished, with its value (Ruby 3.5)
          return [pt, pt.value] if pt.__send__(:__done?)
        elsif pt.__ready? || pt.closed?        # closed and empty: ClosedError
          return [pt, pt.receive]
        end
      end
      return nil if deadline && Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline   # timed out: nil (CRuby)
      # no multi-queue wait: back off so a select nobody answers does not burn a CPU
      (spins += 1) < 64 ? Thread.pass : sleep(0.001)
    end
  end

  def self.store_if_absent(key)
    s = current.__send__(:__store)
    s.key?(key) ? s[key] : (s[key] = block_given? ? yield(key) : raise(LocalJumpError, "no block given"))   # rb_yield from C: no "(yield)"
  end

  def self.[](key) = current[key]
  def self.[]=(key, val)
    current[key] = val
  end

  # ---- shareability: deep frozen, or a Module / immediate / Ractor ----
  def self.shareable?(obj) = __shareable?(obj, {}.compare_by_identity)

  def self.__shareable?(obj, seen)
    case obj
    when nil, true, false, Integer, Float, Symbol, Module, Ractor, Ractor::Port then return true
    end
    return true if seen.key?(obj)
    return false if obj.is_a?(IO)                     # never shareable, frozen or not
    return false if (sio = Kernel.instance_variable_get(:@__korb_stringio)) && sio === obj   # StringIO: T_DATA in CRuby, never shareable (class kept aside until require)
    return false unless obj.frozen?
    seen[obj] = true
    __refs(obj).all? { |o| __shareable?(o, seen) }
  end

  def self.make_shareable(obj, copy: false)
    obj = Marshal.load(Marshal.dump(obj)) if copy && !shareable?(obj)
    __freeze_deep(obj, {}.compare_by_identity)
    obj
  end

  def self.__freeze_deep(obj, seen)
    case obj
    when nil, true, false, Integer, Float, Symbol, Module, Ractor, Ractor::Port then return
    end
    return if seen.key?(obj)
    seen[obj] = true
    raise Error, "can not make shareable object for #{obj.inspect}" if obj.is_a?(IO)
    if (obj.is_a?(Method) || obj.is_a?(UnboundMethod)) && obj.is_a?(Method) && !shareable?(obj.receiver)
      raise Error, "can not make shareable object for #{obj.inspect} because it refers unshareable objects"
    end
    if obj.is_a?(Proc)
      if obj.source_location.nil?                       # a C-level proc: Symbol#to_proc is fine, the rest are not (CRuby)
        raise RuntimeError, "not supported yet" unless obj.inspect.include?("(&:")
      elsif !__shareable?(obj.binding.receiver, {}.compare_by_identity)
        raise IsolationError, "Proc's self is not shareable: #{obj.inspect}"
      end
    end
    obj.freeze
    raise Error, "#freeze does not freeze object correctly" unless obj.frozen?
    __refs(obj).each { |o| __freeze_deep(o, seen) }
  end

  # `# shareable_constant_value: literal`: the parser describes the value's literal shape (L literal, N anything
  # else, [..] Array, {..} Hash pairs); literals are made shareable, the rest must already be (CRuby's compile.c).
  def self.__share_lit(v, shape, i, name)
    case shape[i]
    when "L"
      make_shareable(v)
      i + 1
    when "["
      i += 1
      v.each { |e| i = __share_lit(e, shape, i, name) }
      v.freeze
      i + 1
    when "{"
      i += 1
      v.each { |k, x| i = __share_lit(x, shape, __share_lit(k, shape, i, name), name) }
      v.freeze
      i + 1
    else
      raise IsolationError, "cannot assign unshareable object to #{name}" unless shareable?(v)
      i + 1
    end
  end

  def self.__refs(obj)
    refs = obj.instance_variables.map { |iv| obj.instance_variable_get(iv) }
    case obj
    when Array  then refs.concat(obj)
    when Hash   then obj.each { |k, v| refs << k << v }; refs << obj.default
    when Struct then refs.concat(obj.to_a)
    when Range  then refs << obj.begin << obj.end
    when Set    then refs.concat(obj.to_a)
    end
    refs
  end

  # CRuby rebinds the Proc's self to `self:`; koruby cannot, so the Proc keeps its
  # self (it is not checked) — the common use hands it to define_method, which
  # rebinds self anyway.
  def self.shareable_proc(self: nil, &blk) = blk.freeze
  def self.shareable_lambda(self: nil, &blk) = lambda(&blk).freeze

  # ---- instance ----
  attr_reader :name

  def __init(name, args, blk)
    @name = name
    @__loc = (l = blk&.source_location) ? "#{l[0]}:#{l[1]}" : nil   # where the block was written (CRuby's inspect)
    @id = Ractor.__next_id
    @port = Port.__default_for(self)
    @port_seq = 0
    @store = {}
    @monitors = []
    me = self
    @thread = Thread.new do
      Thread.__current.instance_variable_set(:@__ractor, me)
      Fiber.current.storage = nil           # Thread.new copied the creator's storage; a Ractor starts with none (CRuby; #storage is a copy now)
      ThreadGroup.new.add(Thread.__current)   # each Ractor has its own default group; its threads inherit it
      begin
        v = me.instance_exec(*args, &blk)
      rescue Exception
        me.__send__(:__notify, :aborted)
        raise
      end
      me.__send__(:__notify, :exited)
      v
    end
  end
  private :__init

  def __init_main
    @name = nil
    @id = Ractor.__next_id
    @port = Port.__default_for(self)
    @port_seq = 0
    @store = {}
    @monitors = []
    @thread = Thread.main
  end
  private :__init_main

  def __next_port_id = (@port_seq += 1)
  def __store = @store
  def __notify(what) = @monitors.each { |pt| pt << [self, what] rescue nil }   # [ractor, :exited | :aborted] (Ruby 4.1)
  private :__store, :__notify, :__next_port_id

  def default_port = @port
  def monitor(port) = (@thread.alive? ? @monitors << port : port << [self, (@thread.status.nil? ? :aborted : :exited)]; true)
  def unmonitor(port) = (@monitors.delete(port); nil)
  def close = (was = @port.closed?; @port.close; was)

  def [](key) = @store[key.to_sym]
  def []=(key, val)
    @store[key.to_sym] = val
  end

  def send(obj, move: false) = (@port.send(obj, move: move); self)
  alias << send

  def value
    Ractor.current.__send__(:__next_port_id)   # CRuby waits on a port of its own (also when it was taken)
    raise Error, "The value was already taken" if @taken
    @taken = true
    begin
      @thread.value
    rescue Exception => e
      raise RemoteError.new("thrown by remote Ractor.", self), cause: e
    end
  end
  def join
    died = begin; @thread.join; false; rescue Exception; true; end
    return value && self if died                 # an exception: taken as by #value (RemoteError / already taken)
    Ractor.current.__send__(:__next_port_id)     # CRuby waits on a port of its own, as #value does
    self
  end
  private def __done? = !@thread.equal?(Thread.main) && !@thread.alive?


  def inspect
    st = @thread.equal?(Thread.main) ? "running" : (@thread.alive? ? "running" : "terminated")
    "#<Ractor:##{@id}#{@name ? " #{@name}" : ""}#{@__loc ? " #{@__loc}" : ""} #{st}>"
  end
  alias to_s inspect
end

Ractor.main   # the main Ractor is #1

module Kernel
  # The value of a constant assignment under `# shareable_constant_value:` (the parser adds the call):
  # spec = mode ("E" experimental_everything / "C" experimental_copy / "L" literal) + name + "\x01" + shape.
  private def __korb_shareable(spec)
    case spec[0]
    when "E" then Ractor.make_shareable(self)
    when "C" then Ractor.make_shareable(self, copy: true)
    else
      name, shape = spec[1..].split("\x01", 2)
      Ractor.__share_lit(self, shape, 0, name)
      self
    end
  end
end
