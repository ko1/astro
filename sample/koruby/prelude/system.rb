# Minimal stubs for the process/thread/GC constants that mspec (and some specs)
# reference at load time.  koruby is single-threaded and non-forking; these give
# just enough surface to load mspec and run non-concurrent specs.  Real behavior
# is out of scope (Thread.new runs its block synchronously).

# Thread 本体 (new/join/value/pass/current/...) は C 実装 (builtins/thread.c、
# green thread M:1 — docs/io_design.md)。ここは Ruby で足りる補助だけ。
class ThreadGroup
  def initialize; @__enclosed = false; end
  def enclose; @__enclosed = true; self; end
  def enclosed?; @__enclosed ? true : false; end
  def add(thread)
    raise ThreadError, "can't move to the frozen thread group" if frozen?
    raise ThreadError, "can't move to the enclosed thread group" if @__enclosed
    g = thread.group
    raise ThreadError, "can't move from the frozen thread group" if g&.frozen?
    raise ThreadError, "can't move from the enclosed thread group" if g && g.enclosed?
    thread.send(:__set_group, self)
    self
  end
  def list; Thread.list.select { |t| t.group.equal?(self) }; end
end
ThreadGroup::Default = ThreadGroup.new

class Thread
  # Thread#set_trace_func / #add_trace_func: Kernel#set_trace_func's TracePoint, for this thread only
  def set_trace_func(pr)
    raise TypeError, "trace_func needs to be Proc" unless pr.nil? || pr.is_a?(Proc)
    olds = @__trace_funcs || []
    olds.each { |tp, _| tp.disable }
    @__trace_funcs = []
    loc = caller_locations(1, 1)&.first   # set_trace_func's own c-call reaches the old procs as a C method's does (cfunc_sigs)
    return nil unless pr
    __add_trace_func(pr, :set_trace_func, loc)
  end

  def add_trace_func(pr)
    raise TypeError, "trace_func needs to be Proc" unless pr.is_a?(Proc)
    __add_trace_func(pr, :add_trace_func, caller_locations(1, 1)&.first)
  end

  private def __add_trace_func(pr, mid, loc)
    tp = TracePoint.new(:line, :class, :end, :call, :return, :c_call, :c_return, :raise) do |t|
      pr.call(t.event.to_s.tr("_", "-"), t.path, t.lineno, t.method_id, t.binding, TracePoint.__stf_klass(t.defined_class))
    end
    auto = TracePoint.__tracing?(:c_return)   # traced at the call (a C method in CRuby, cfunc_sigs): its c-return reaches the new proc too
    (@__trace_funcs ||= []) << [tp, pr]
    tp.enable(target_thread: self)
    pr.call("c-return", loc&.path, loc&.lineno || 0, mid, nil, Thread) unless auto
    pr
  end
end

class Thread
  # true にすると runnable が居なくなっても fatal にせず、シグナル（trap）を待ち続ける（CRuby と同じ）。
  @__ignore_deadlock = false
  def self.ignore_deadlock; @__ignore_deadlock; end
  def self.ignore_deadlock=(v); __ignore_deadlock_set(v); @__ignore_deadlock = v; end
  # CRuby: a Thread is not copyable
  # (Kernel#dup / clone raise TypeError "allocator undefined" in C: korb_obj_copy_impl)
  def self.exit; current.kill; end        # 明示定義 (無いと explicit-recv quirk で Kernel#exit に落ちる)
  def self.kill(th)
    raise TypeError, "wrong argument type #{Kernel.__cname(th)} (expected VM/thread)" unless th.is_a?(Thread)
    th.kill
  end
  def group; __group || ThreadGroup::Default; end
  # The running thread's frames are the ones Kernel#caller walks (__caller_strings
  # drops this very frame, so the offsets mean what CRuby's do: 0 = the caller of
  # #backtrace).  Another thread's stack is not reachable from here, so it keeps
  # the stub answer (nil when dead, else a frame naming what it is blocked in).
  def backtrace(*args)
    return __backtrace_other(*args) unless equal?(Thread.__current)
    __bt_current('Thread#backtrace', args)
  end
  def backtrace_locations(*args)
    strs = equal?(Thread.__current) ? __bt_current('Thread#backtrace_locations', args)
                                  : __backtrace_other(*args)
    strs && strs.map { |s| Thread::Backtrace::Location.__new(s) }
  end
  # CRuby reports the call to #backtrace itself as position 0: the same place as
  # the caller's, labelled with the method.  Below it is Kernel#caller's list.
  # __caller_strings(0) drops the #backtrace frame (this `__` helper is not a backtrace frame).
  private def __bt_current(label, args)
    raise ArgumentError, "wrong number of arguments (given #{args.length}, expected 0..2)" if args.length > 2
    list = __caller_strings(0)
    return nil unless list
    list.unshift(list[0].sub(/:in '.*'\z/, ":in '" + label + "'")) unless list.empty?
    return list if args.empty?
    a = args[0]
    if a.is_a?(Range)
      raise ArgumentError, "wrong number of arguments (given #{args.length}, expected 0..2)" if args.length > 1
      return list[a]
    end
    start = Kernel.__num2long(a)
    raise ArgumentError, "negative level (#{start})" if start < 0
    return nil if start > list.length
    len = (args.length >= 2 && !args[1].nil?) ? Kernel.__num2long(args[1]) : nil
    raise ArgumentError, "negative size (#{len})" if len && len < 0
    len ? list[start, len] : list[start..-1]
  end
  # handle_interrupt: マスク列は C 側 (Thread#__int_mask_push) が持ち、配送点が
  # 「今この例外を配ってよいか」を内側のフレームから順に引く。:on_blocking は
  # blocking な配送点 (blop 待ち・join・Mutex) でだけ配られ、Thread.pass のような
  # 非 blocking な点では配られない。
  def self.handle_interrupt(hash, &blk)
    raise ArgumentError, "block is needed." unless blk
    unless hash.is_a?(Hash)                  # rb_to_hash_type: anything else is a TypeError
      raise TypeError, "no implicit conversion of #{Kernel.__cname(hash)} into Hash" unless hash.respond_to?(:to_hash)
      hash = hash.to_hash
    end
    hash.each_value do |v|                   # any key is accepted (CRuby)
      raise ArgumentError, "unknown mask signature" unless [:immediate, :on_blocking, :never].include?(v)
    end
    th = current
    th.send(:__int_mask_push, hash)
    begin
      __check_ints              # :immediate になった pending はブロックの前に走る
      yield
    ensure
      th.send(:__int_mask_pop)
      __check_ints              # マスクが遅らせた分はブロックを出るときに配る
    end
  end
  # The main thread is ending (after at_exit): kill the others and wait, so the
  # ensure clauses of each one's current fiber run — not those of fibers it left
  # suspended (CRuby's rb_thread_terminate_all).
  def self.__terminate_all
    others = list.reject { |t| t.equal?(main) }
    __main_exiting
    others.each { |t| t.kill }
    others.each { |t| begin; t.join; rescue Exception; end }
    nil
  end
  def self.each_caller_location(*args, **kw, &blk)
    raise ArgumentError, "unknown keyword: #{kw.keys.first.inspect}" unless kw.empty?
    raise LocalJumpError, "no block given" unless blk
    # caller_locations' (start = 1, length = nil) / range, one frame further out (this method's own)
    a = args.dup
    if a[0].is_a?(Range)
      r = a[0]
      a[0] = Range.new(r.begin.nil? ? 2 : r.begin + 1, r.end.nil? ? nil : (r.end < 0 ? r.end : r.end + 1), r.exclude_end?)
    else
      a[0] = (a[0].nil? ? 1 : a[0]) + 1
    end
    (caller_locations(*a) || []).each(&blk)
    nil
  end
end

# Queue / SizedQueue — Mutex + ConditionVariable (C 実装) の上の純 Ruby。
class Queue
  def initialize(enum = nil)
    @__items = []; @__mutex = Mutex.new; @__cond = ConditionVariable.new
    @__closed = false
    unless enum.nil?
      if enum.is_a?(Array)
        @__items.concat(enum)
      else
        raise TypeError, "can't convert #{enum.class} into Array" unless enum.respond_to?(:to_a)
        arr = enum.to_a
        raise TypeError, "can't convert #{Kernel.__cname(enum)} into Array (#{Kernel.__cname(enum)}#to_a gives #{Kernel.__cname(arr)})" unless arr.is_a?(Array)
        @__items.concat(arr)
      end
    end
  end
  def push(x)
    __q_ready
    if __in_trap?                  # a trap may have interrupted a holder of the mutex: green threads, so no lock is needed
      raise ClosedQueueError, "queue closed" if @__closed
      @__items << x
      @__cond.signal
      return self
    end
    @__mutex.synchronize do
      raise ClosedQueueError, "queue closed" if @__closed
      @__items << x
      @__cond.signal
    end
    self
  end
  alias << push
  alias enq push
  def pop(non_block = false, timeout: nil)
    timeout = __q_tmo(timeout)
    @__mutex.synchronize do
      raise ArgumentError, "can't set a timeout if non_block is enabled" if timeout && non_block
      while @__items.empty?
        # non_block は close より先: CRuby は閉じた空 queue でも ThreadError
        raise ThreadError, "queue empty" if non_block
        return nil if @__closed
        if timeout
          @__cond.wait(@__mutex, timeout) if timeout >= 0   # a negative timeout does not wait (CRuby: nil)
          return @__items.shift unless @__items.empty?
          return nil                    # timed out (single-shot; clock は秒精度)
        end
        @__cond.wait(@__mutex)
      end
      @__items.shift
    end
  end
  alias shift pop
  alias deq pop
  def empty?; @__items.empty?; end
  def size; @__items.size; end
  alias length size
  def clear; @__mutex.synchronize { @__items.clear }; self; end
  def close
    @__mutex.synchronize { @__closed = true; @__cond.broadcast }
    self
  end
  def closed?; @__closed; end
  def num_waiting; @__cond.send(:__num_waiting); end
  def __q_tmo(t)                      # CRuby: 入口で Float 化 (nil のみ「無期限」)
    __q_ready                         # every pop / SizedQueue#push enters here first
    return nil if t.nil?
    unless t.is_a?(Numeric)
      d = (t == true || t == false) ? t.inspect : t.class
      raise TypeError, "no implicit conversion of #{d} into Float"
    end
    t.to_f
  end
  private :__q_tmo
  def freeze; raise TypeError, "cannot freeze #{self}"; end
  # Thread::Queue.allocate: no state until #initialize (CRuby raises rather than crashing)
  private def __q_ready = (@__mutex or raise TypeError, "#{inspect} not initialized")
  undef_method :initialize_copy                     # CRuby: a queue cannot be dup'd
  def marshal_dump = raise(TypeError, "can't dump #{self.class}")   # Thread::Queue's own (SizedQueue inherits it)
end

class ConditionVariable   # Thread::ConditionVariable (nested later)
  def marshal_dump = raise(TypeError, "can't dump #{self.class}")
  undef_method :initialize_copy                     # CRuby: a condition variable cannot be dup'd
  # the C copy hands back self for this type without asking #initialize_copy, so refuse here as CRuby's would
  def dup = raise(NoMethodError.new("undefined method 'initialize_copy' for an instance of #{self.class}", :initialize_copy))
  def clone(freeze: nil) = dup
end

class SizedQueue < Queue
  # NUM2LONG: nil and a non-numeric are TypeErrors in their own words; a Float truncates; else #to_int
  private def __q_int(v)
    raise TypeError, "no implicit conversion of nil into Integer" if v.nil?
    v = v.to_i if v.is_a?(Float)
    unless v.is_a?(Integer)
      raise TypeError, "no implicit conversion of #{v.equal?(true) ? "true" : v.equal?(false) ? "false" : v.class} into Integer" unless v.respond_to?(:to_int)
      c = v
      v = v.to_int
      raise TypeError, "can't convert #{Kernel.__cname(c)} into Integer (#{Kernel.__cname(c)}#to_int gives #{Kernel.__cname(v)})" unless v.is_a?(Integer)
    end
    raise RangeError, "bignum too big to convert into 'long'" if v >= 2**63 || v < -2**63
    v
  end
  def initialize(max)
    max = __q_int(max)
    raise ArgumentError, "queue size must be positive" unless max > 0
    super()
    @__max = max
    @__cond_full = ConditionVariable.new
  end
  def num_waiting; @__cond.send(:__num_waiting) + @__cond_full.send(:__num_waiting); end
  def clear; @__mutex.synchronize { @__items.clear; @__cond_full.broadcast }; self; end   # the full-queue pushers may go on
  def max; @__max; end
  def max=(v)
    v = __q_int(v)
    raise ArgumentError, "queue size must be positive" unless v > 0
    @__mutex.synchronize { @__max = v; @__cond_full.broadcast }
    v
  end
  def push(x, non_block = false, timeout: nil)
    timeout = __q_tmo(timeout)
    r = @__mutex.synchronize do
      raise ArgumentError, "can't set a timeout if non_block is enabled" if timeout && non_block
      raise ClosedQueueError, "queue closed" if @__closed
      while @__items.size >= @__max
        raise ThreadError, "queue full" if non_block
        if timeout
          @__cond_full.wait(@__mutex, timeout) if timeout >= 0   # a negative timeout does not wait (CRuby: nil)
          raise ClosedQueueError, "queue closed" if @__closed
          break if @__items.size < @__max
          break :timeout
        end
        @__cond_full.wait(@__mutex)
        raise ClosedQueueError, "queue closed" if @__closed
      end
      if @__items.size < @__max
        @__items << x
        @__cond.signal
        nil
      else
        :timeout
      end
    end
    r == :timeout ? nil : self
  end
  alias << push
  alias enq push
  def pop(non_block = false, timeout: nil)
    timeout = __q_tmo(timeout)
    @__mutex.synchronize do
      raise ArgumentError, "can't set a timeout if non_block is enabled" if timeout && non_block
      while @__items.empty?
        # non_block は close より先: CRuby は閉じた空 queue でも ThreadError
        raise ThreadError, "queue empty" if non_block
        return nil if @__closed
        if timeout
          @__cond.wait(@__mutex, timeout) if timeout >= 0   # a negative timeout does not wait (CRuby: nil)
          break unless @__items.empty?
          return nil
        end
        @__cond.wait(@__mutex)
      end
      v = @__items.shift
      @__cond_full.signal
      v
    end
  end
  alias shift pop
  alias deq pop
  def close
    @__mutex.synchronize { @__closed = true; @__cond.broadcast; @__cond_full.broadcast }
    self
  end
end

# CRuby: これらは Thread:: の下が本体で toplevel は alias
Thread.const_set(:Mutex, Mutex)
Thread.const_set(:Queue, Queue)
Thread.const_set(:SizedQueue, SizedQueue)
Thread.const_set(:ConditionVariable, ConditionVariable)
[Mutex, Queue, SizedQueue, ConditionVariable].each { __nest_under(_1, Thread) }   # named Thread::Mutex etc.

# Monitor — CRuby では monitor.c の C 実装。stdlib の monitor.rb は
# MonitorMixin だけを足し、Monitor 本体と Monitor::ConditionVariable が
# 既にあることを前提にするので、ここで core として用意する。
class Monitor
  def initialize
    @__mutex = Mutex.new
    @__owner = nil
    @__count = 0
  end

  # the owner is the fiber (CRuby); a fresh acquire starts the count at 1: a thread killed while holding it left its count behind
  def enter
    f = Fiber.__current
    if @__owner.equal?(f)
      @__count += 1
    else
      @__mutex.lock
      @__owner = f
      @__count = 1
    end
    nil
  end
  alias mon_enter enter

  def try_enter
    if @__owner == Fiber.__current
      @__count += 1
      return true
    end
    return false unless @__mutex.try_lock
    @__owner = Fiber.__current
    @__count = 1
    true
  end
  alias mon_try_enter try_enter
  alias try_mon_enter try_enter

  def exit
    raise ThreadError, "current fiber not owner" unless @__owner == Fiber.__current   # inline: no frame above #exit (CRuby's is C)
    @__count -= 1
    if @__count == 0
      @__owner = nil
      @__mutex.unlock
    end
    nil
  end
  alias mon_exit exit

  def mon_locked?
    @__mutex.locked?
  end

  def mon_owned?
    @__owner == Fiber.__current
  end

  def mon_check_owner
    raise ThreadError, "current fiber not owner" unless @__owner == Fiber.__current
    nil
  end

  # enter / exit inlined: railsbench synchronizes ~10 times a request and each step was a call
  def synchronize
    th = Fiber.__current
    if @__owner.equal?(th)
      @__count += 1
    else
      @__mutex.lock
      @__owner = th
      @__count = 1
    end
    begin
      yield
    ensure
      raise ThreadError, "current fiber not owner" unless @__owner.equal?(Fiber.__current)
      if (@__count -= 1) == 0
        @__owner = nil
        @__mutex.unlock
      end
    end
  end
  alias mon_synchronize synchronize

  def new_cond
    ConditionVariable.new(self)
  end

  # ConditionVariable#wait: 再入回数ごと手放して待ち、起きたら同じ深さまで取り直す。
  def wait_for_cond(cond, timeout)
    raise ThreadError, "current fiber not owner" unless @__owner == Fiber.__current
    count = @__count
    @__owner = nil
    @__count = 0
    begin
      cond.__wait(@__mutex, timeout) ? true : false   # CRuby: whether it was woken
    ensure
      @__owner = Fiber.__current
      @__count = count
    end
  end

  class ConditionVariable
    def initialize(monitor)
      @monitor = monitor
      @cond = ::ConditionVariable.new
    end

    def wait(timeout = nil)
      @monitor.wait_for_cond(self, timeout)
    end

    def wait_until
      until yield
        wait
      end
    end

    def wait_while
      while yield
        wait
      end
    end

    def signal
      @monitor.mon_check_owner
      @cond.signal   # CRuby: returns Thread::ConditionVariable
    end

    def broadcast
      @monitor.mon_check_owner
      @cond.broadcast
    end

    def __wait(mutex, timeout)   # :nodoc: Monitor#wait_for_cond からのみ
      @cond.wait(mutex, timeout)
    end
  end
end

Thread.const_set(:Monitor, Monitor)
__nest_under(Monitor, Thread)

module Process
  # clock_gettime(2) の clockid_t (Linux)。koruby は実際には _clk を無視して
  # monotonic を返すが、定数は本物の値で揃えておく。
  CLOCK_REALTIME           = 0
  CLOCK_MONOTONIC          = 1
  CLOCK_PROCESS_CPUTIME_ID = 2
  CLOCK_THREAD_CPUTIME_ID  = 3
  CLOCK_MONOTONIC_RAW      = 4
  CLOCK_REALTIME_COARSE    = 5
  CLOCK_MONOTONIC_COARSE   = 6
  CLOCK_BOOTTIME           = 7
  CLOCK_REALTIME_ALARM     = 8
  CLOCK_BOOTTIME_ALARM     = 9
  CLOCK_TAI                = 11
  def self.pid; __getpid; end              # not $$: that is captured at boot and stale after fork
  class << self
    # CRuby と同じく fork(2) 本体は Process._fork にあり、fork はそれを呼ぶ
    # (差し替えれば fork の側にも効く)。
    def _fork
      raise Ractor::IsolationError, "can not fork from non-main Ractors" if Thread.__current.instance_variable_get(:@__ractor)
      __fork_raw
    end
    def fork(&blk)
      pid = _fork
      return pid unless pid == 0
      return nil unless blk                # 子・ブロック無し: nil
      begin                                # 子: ブロックを走らせて終了する
        blk.call
        __fork_finish(0)
      rescue Exception => e
        __fork_finish(e)
      end
    end
  end
  # ids are re-read every call: fork (and set*id) change them
  def self.uid  = __process_ids[0]
  def self.euid = __process_ids[1]
  def self.gid  = __process_ids[2]
  def self.egid = __process_ids[3]
  def self.ppid = __process_ids[4]
  CLOCK_EMULATIONS__ = {
    GETTIMEOFDAY_BASED_CLOCK_REALTIME: CLOCK_REALTIME, TIME_BASED_CLOCK_REALTIME: CLOCK_REALTIME,
    GETRUSAGE_BASED_CLOCK_PROCESS_CPUTIME_ID: CLOCK_PROCESS_CPUTIME_ID,
    TIMES_BASED_CLOCK_PROCESS_CPUTIME_ID: CLOCK_PROCESS_CPUTIME_ID,
    CLOCK_BASED_CLOCK_PROCESS_CPUTIME_ID: CLOCK_PROCESS_CPUTIME_ID, TIMES_BASED_CLOCK_MONOTONIC: CLOCK_MONOTONIC,
    CLOCK_REALTIME: CLOCK_REALTIME, CLOCK_MONOTONIC: CLOCK_MONOTONIC, CLOCK_PROCESS_CPUTIME_ID: CLOCK_PROCESS_CPUTIME_ID,
    CLOCK_THREAD_CPUTIME_ID: CLOCK_THREAD_CPUTIME_ID,   # CRuby also takes these names as Symbols
  }.freeze
  private_constant :CLOCK_EMULATIONS__
  CLOCK_IDS__ = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11].freeze   # what clock_gettime(2) accepts on Linux
  private_constant :CLOCK_IDS__
  def self.__clock_id(clk, who)
    if clk.is_a?(Symbol)
      return CLOCK_EMULATIONS__.fetch(clk) { raise Errno::EINVAL, "#{who}(#{clk.inspect})" }
    end
    id = if clk.is_a?(Integer) then clk
         elsif clk.is_a?(Float) then clk.to_i
         elsif !(clk.nil? || true.equal?(clk) || false.equal?(clk)) && clk.respond_to?(:to_int, true) then clk.__send__(:to_int)
         else raise TypeError, "no implicit conversion of #{clk.nil? ? 'nil' : true.equal?(clk) ? 'true' : false.equal?(clk) ? 'false' : clk.class} into Integer"
         end
    raise Errno::EINVAL, "#{who}(#{id})" unless CLOCK_IDS__.include?(id)
    id
  end
  private_class_method :__clock_id
  def self.clock_gettime(clk, unit = :float_second)
    t = __clock_gettime(__clock_id(clk, :clock_gettime))
    case unit
    when :float_second, nil then t          # nil は既定 (:float_second)
    when :float_millisecond then t * 1000.0
    when :float_microsecond then t * 1_000_000.0
    when :second then t.to_i
    when :millisecond then (t * 1000).to_i
    when :microsecond then (t * 1_000_000).to_i
    when :nanosecond then (t * 1_000_000_000).to_i
    else raise ArgumentError, "unexpected unit: #{unit}"
    end
  end

  PRIO_PROCESS = 0
  PRIO_PGRP    = 1
  PRIO_USER    = 2
  def self.getpriority(which, who) = __getpriority(__int_arg(which), __int_arg(who))
  def self.setpriority(which, who, prio) = __setpriority(__int_arg(which), __int_arg(who), __int_arg(prio))
  def self.__int_arg(v)
    unless v.is_a?(Integer)
      raise TypeError, "no implicit conversion of #{v.nil? ? 'nil' : v.equal?(true) ? 'true' : v.equal?(false) ? 'false' : v.class} into Integer" unless v.respond_to?(:to_int)
      n = v.to_int
      raise TypeError, "can't convert #{v.class} into Integer (#{v.class}#to_int gives #{n.nil? ? "nil" : n.equal?(true) ? "true" : n.equal?(false) ? "false" : n.class})" unless n.is_a?(Integer)
      v = n
    end
    raise RangeError, "bignum too big to convert into 'long'" if v >= 2**63 || v < -2**63   # NUM2LONG
    v
  end
  private_class_method :__int_arg
  # Process::Tms — CRuby と同じ Struct 型。値は getrusage(2) から取る
  # (0 固定だと "1 until Process.times.utime > user" が終わらない)。
  Tms = Struct.new(:utime, :stime, :cutime, :cstime)
  def self.times
    u, s, cu, cs = __process_times
    Tms.new(u, s, cu, cs)
  end

  def self.getrlimit(resource) = __getrlimit(__as_rlimit_int(resource))
  def self.setrlimit(resource, soft, hard = nil)
    r = __as_rlimit_int(resource)
    s = __as_rlimit_int(soft, true)
    __setrlimit(r, s, hard.nil? ? s : __as_rlimit_int(hard, true))
  end

  # value false: a resource (rlimit_resource_type, the bare name "CORE"); true: a limit
  # (rlimit_resource_value: INFINITY / SAVED_MAX / SAVED_CUR, all RLIM_INFINITY on Linux).
  # CRuby asks anything else for #to_str first, and only then for #to_int.
  def self.__as_rlimit_int(v, value = false)
    return v if v.is_a?(Integer)
    v = String.try_convert(v) || v unless v.is_a?(Symbol) || v.is_a?(String)
    if v.is_a?(Symbol) || v.is_a?(String)
      key = v.to_s
      tbl = __rlimit_table
      if value
        return tbl["INFINITY"] if key == "INFINITY" || key == "SAVED_MAX" || key == "SAVED_CUR"
        raise ArgumentError, "invalid resource value: #{key}"
      end
      return tbl["RLIMIT_#{key}"] if %w[AS CORE CPU DATA FSIZE MEMLOCK MSGQUEUE NICE NOFILE NPROC RSS RTPRIO RTTIME SIGPENDING STACK].include?(key) && tbl.key?("RLIMIT_#{key}")
      raise ArgumentError, "invalid resource name: #{key}"
    end
    raise TypeError, "no implicit conversion of #{v.nil? ? 'nil' : v == true ? 'true' : v == false ? 'false' : v.class} into Integer" unless v.respond_to?(:to_int)
    i = v.to_int
    raise TypeError, "can't convert #{v.class} into Integer (#{v.class}#to_int gives #{i.nil? ? 'nil' : i.equal?(true) ? 'true' : i.equal?(false) ? 'false' : i.class})" unless i.is_a?(Integer)
    i
  end
  private_class_method :__as_rlimit_int

  # 実クロックは 1ns。CRuby が別実装で埋めている擬似クロックだけ固有の分解能を返す。
  PSEUDO_CLOCK_RES__ = {
    GETTIMEOFDAY_BASED_CLOCK_REALTIME: 1_000,
    TIME_BASED_CLOCK_REALTIME: 1_000_000_000,
    GETRUSAGE_BASED_CLOCK_PROCESS_CPUTIME_ID: 1_000,
    TIMES_BASED_CLOCK_PROCESS_CPUTIME_ID: 10_000_000,
    TIMES_BASED_CLOCK_MONOTONIC: 10_000_000,
    CLOCK_BASED_CLOCK_PROCESS_CPUTIME_ID: 1_000,
  }.freeze
  private_constant :PSEUDO_CLOCK_RES__

  def self.clock_getres(_clk, unit = :float_second)
    __clock_id(_clk, :clock_getres)
    ns = PSEUDO_CLOCK_RES__[_clk] || 1
    case unit
    when :float_second, nil then ns / 1_000_000_000.0
    when :float_millisecond then ns / 1_000_000.0
    when :float_microsecond then ns / 1000.0
    when :second            then ns / 1_000_000_000
    when :millisecond       then ns / 1_000_000
    when :microsecond       then ns / 1000
    when :nanosecond        then ns
    when :hertz             then 1_000_000_000.0 / ns   # ticks per second (reciprocal of :float_second)
    else raise ArgumentError, "unexpected unit: #{unit}"
    end
  end

  @__argv0 = $0.dup.freeze                        # the original name, taken before the script can set $0
  def self.argv0 = @__argv0

  # Reap the child in the background; the thread's value is its Process::Status.
  # CRuby: the reaper is a Process::Waiter (a Thread) whose #pid reads the
  # thread-local :pid; a vanished child is tolerated (the thread just ends nil).
  class Waiter < Thread
    def pid = self[:pid]
  end
  def self.detach(pid)
    unless pid.is_a?(Integer)                        # NUM2PIDT: #to_int, and it must give an Integer
      raise TypeError, "no implicit conversion of #{pid.nil? ? 'nil' : pid.equal?(true) ? 'true' : pid.equal?(false) ? 'false' : pid.class} into Integer" unless pid.respond_to?(:to_int)
      n = pid.to_int
      raise TypeError, "can't convert #{pid.class} into Integer (#{pid.class}#to_int gives #{n.nil? ? "nil" : n.equal?(true) ? "true" : n.equal?(false) ? "false" : n.class})" unless n.is_a?(Integer)
      pid = n
    end
    raise RangeError, "bignum too big to convert into 'long'" if pid >= 2**63 || pid < -2**63   # NUM2PIDT
    w = Waiter.new(pid) do |p|
      begin
        Process.wait2(p)[1]
      rescue Errno::ECHILD
        nil
      end
    end
    w[:pid] = pid                  # before the caller sees it (CRuby sets it at creation)
    w
  end

  # id= accepts an Integer or a user/group *name* (CRuby resolves via getpwnam(3)).
  def self.__uid_arg(v)
    return v if v.is_a?(Integer)
    if v.is_a?(String)
      raise ArgumentError, "string contains null byte" if v.include?("\0")   # obj2uid: StringValueCStr
      require 'etc'
      pw = (Etc.getpwnam(v) rescue nil)
      raise ArgumentError, "can't find user for #{v}" unless pw
      return pw.uid
    end
    raise TypeError, "no implicit conversion of #{v.nil? ? "nil" : v.equal?(true) ? "true" : v.equal?(false) ? "false" : v.class} into Integer"
  end
  def self.__gid_arg(v)
    return v if v.is_a?(Integer)
    if v.is_a?(String)
      raise ArgumentError, "string contains null byte" if v.include?("\0")
      require 'etc'
      gr = (Etc.getgrnam(v) rescue nil)
      raise ArgumentError, "can't find group for #{v}" unless gr
      return gr.gid
    end
    raise TypeError, "no implicit conversion of #{v.nil? ? "nil" : v.equal?(true) ? "true" : v.equal?(false) ? "false" : v.class} into Integer"
  end
  def self.uid=(v);  __set_id(0, __uid_arg(v)); end
  def self.euid=(v); __set_id(1, __uid_arg(v)); end
  def self.gid=(v);  __set_id(2, __gid_arg(v)); end
  def self.egid=(v); __set_id(3, __gid_arg(v)); end

  module Sys
    def self.getuid = Process.uid
    def self.geteuid = Process.euid
    def self.getgid = Process.gid
    def self.getegid = Process.egid
    def self.setuid(v)  = __set_id(0, v)
    def self.seteuid(v) = __set_id(1, v)
    def self.setruid(v) = __set_reid(0, v, -1)
    def self.setgid(v)  = __set_id(2, v)
    def self.setegid(v) = __set_id(3, v)
    def self.setrgid(v) = __set_reid(1, v, -1)
    def self.setreuid(r, e) = __set_reid(0, r, e)
    def self.setregid(r, e) = __set_reid(1, r, e)
    def self.setresuid(r, e, s) = __set_resid(0, __resid(r, false), __resid(e, false), __resid(s, false))
    def self.setresgid(r, e, s) = __set_resid(1, __resid(r, true), __resid(e, true), __resid(s, true))
    # obj2uid / obj2gid + NUM2UIDT: a name, a Float truncates, out of the unsigned long range is a RangeError
    def self.__resid(v, gid)
      v = v.to_i if v.is_a?(Float)
      v = (gid ? Process.__send__(:__gid_arg, v) : Process.__send__(:__uid_arg, v)) unless v.is_a?(Integer)
      raise RangeError, "bignum too big to convert into 'unsigned long'" if v >= 2**64 || v < -2**63
      v & 0xFFFFFFFF
    end
    private_class_method :__resid
    def self.issetugid = false
  end

  module UID
    def self.rid = Process.uid
    def self.eid = Process.euid
    def self.eid=(v); Process.euid = v; end
    def self.change_privilege(v) = (Process.uid = v; Process.uid)
    def self.grant_privilege(v) = (Process.euid = v; Process.euid)
    def self.re_exchange
      r, e = Process.uid, Process.euid
      __set_reid(0, e, r)
      Process.euid
    end
    def self.re_exchangeable? = true
    def self.sid_available? = true
    def self.switch
      r, e = Process.uid, Process.euid
      __set_reid(0, e, r)
      return Process.euid unless block_given?
      begin
        yield
      ensure
        __set_reid(0, r, e)
      end
    end
    def self.from_name(name) = Process.__uid_arg(name)
  end

  module GID
    def self.rid = Process.gid
    def self.eid = Process.egid
    def self.eid=(v); Process.egid = v; end
    def self.change_privilege(v) = (Process.gid = v; Process.gid)
    def self.grant_privilege(v) = (Process.egid = v; Process.egid)
    def self.re_exchange
      r, e = Process.gid, Process.egid
      __set_reid(1, e, r)
      Process.egid
    end
    def self.re_exchangeable? = true
    def self.sid_available? = true
    def self.switch
      r, e = Process.gid, Process.egid
      __set_reid(1, e, r)
      return Process.egid unless block_given?
      begin
        yield
      ensure
        __set_reid(1, r, e)
      end
    end
    def self.from_name(name) = Process.__gid_arg(name)
  end
end

# Resource limits.  The RLIMIT_* numbers are the platform's, so the constant set
# matches what getrlimit(2) actually accepts here.  Done at top level: a builtin
# called from a module *body* (self = the module) does not resolve, only from
# inside a method.
__rlimit_table.each do |name, num|
  if name == "INFINITY"
    Process.const_set(:RLIM_INFINITY, num)
    Process.const_set(:RLIM_SAVED_MAX, num)
    Process.const_set(:RLIM_SAVED_CUR, num)
  else
    Process.const_set(name, num)
  end
end

class Encoding
  UNICODE_VERSION = "18.0.0".freeze   # the tables in builtins/unicode_case.h (RbConfig UNICODE_VERSION)
end

module GC
  # CRuby's heap layout numbers (tests size objects from them); koruby has no such heap, so CRuby's x86_64 values
  INTERNAL_CONSTANTS = { DEBUG: false, RVALUE_SIZE: 40, RBASIC_SIZE: 16, RVALUE_OVERHEAD: 0, HEAP_PAGE_BITMAP_SIZE: 256,
                         HEAP_PAGE_SIZE: 65536, HEAP_COUNT: 12, RVARGC_MAX_ALLOCATE_SIZE: 1024, RVALUE_OLD_AGE: 3 }.freeze
  def self.start(full_mark: true, immediate_mark: true, immediate_sweep: true); __gc_start; nil; end
  def self.enable; prev = @__disabled; @__disabled = false; __gc_disable(false); !!prev; end
  def self.disable; prev = @__disabled; @__disabled = true; __gc_disable(true); !!prev; end
  # GC#garbage_collect (module instance method; include GC で使う)
  def garbage_collect(*); GC.start; nil; end
  # stat: 実 GC の統計を CRuby 形のキーで返す (koruby GC にある分だけ実数、
  # 残りは 0)。stat(hash) は既存 hash を更新して返し、stat(:key) は単値。
  def self.stat(arg = nil)
    return __gc_total_objects if arg.equal?(:total_allocated_objects)
    cnt, minor, major, bytes, ns, objs = __gc_stat_raw
    h = {
      count: cnt, minor_gc_count: minor, major_gc_count: major,
      total_allocated_objects: objs, total_freed_objects: 0,
      heap_allocated_pages: 0, heap_sorted_length: 0, heap_allocatable_pages: 0,
      heap_available_slots: 0, heap_live_slots: 0, heap_free_slots: 0,
      heap_final_slots: 0, heap_marked_slots: 0, heap_eden_pages: 0,
      heap_tomb_pages: 0, total_allocated_pages: 0, total_freed_pages: 0,
      malloc_increase_bytes: bytes, malloc_increase_bytes_limit: 0,
      compact_count: 0,
      read_barrier_faults: 0, total_moved_objects: 0,
      remembered_wb_unprotected_objects: 0, remembered_wb_unprotected_objects_limit: 0,
      old_objects: 0, old_objects_limit: 0, oldmalloc_increase_bytes: 0,
      oldmalloc_increase_bytes_limit: 0, marking_time: 0, sweeping_time: 0,
      time: ns / 1_000_000,
    }
    case arg
    when nil then h
    when Symbol
      raise ArgumentError, "unknown key: #{arg}" unless h.key?(arg)
      h[arg]
    when Hash
      h.each { |k, v| arg[k] = v }
      arg
    else
      raise TypeError, "non-hash or symbol given"
    end
  end
  # CRuby's 12 size pools; koruby has no such heaps, so only slot_size is real (the keys are CRuby's)
  HEAP_SLOT_SIZES__ = [32, 40, 64, 80, 96, 128, 160, 256, 512, 640, 768, 1024].freeze
  HEAP_STAT_KEYS__ = %i[heap_live_slots heap_free_slots heap_final_slots heap_eden_pages heap_eden_slots heap_allocatable_slots
                        total_allocated_pages force_major_gc_count force_incremental_marking_finish_count
                        total_allocated_objects total_freed_objects].freeze
  def self.stat_heap(heap = nil, arg = nil)
    h = {}
    if heap.nil?
      raise TypeError, "non-hash given" unless arg.nil? || arg.is_a?(Hash)
      arg ||= {}
      HEAP_SLOT_SIZES__.size.times { |i| arg[i] = stat_heap(i) }
      return arg
    end
    raise TypeError, "heap_name must be nil or an Integer" unless heap.is_a?(Integer)
    raise ArgumentError, "size pool index out of range" unless (0...HEAP_SLOT_SIZES__.size).cover?(heap)
    raise TypeError, "non-hash or symbol given" unless arg.nil? || arg.is_a?(Symbol) || arg.is_a?(Hash)
    h[:slot_size] = HEAP_SLOT_SIZES__[heap]
    HEAP_STAT_KEYS__.each { |k| h[k] = 0 }
    return h if arg.nil?
    if arg.is_a?(Symbol)
      raise ArgumentError, "unknown key: #{arg}" unless h.key?(arg)
      return h[arg]
    end
    h.each { |k, v| arg[k] = v }
    arg
  end
  def self.count; __gc_stat_raw[0]; end
  # Wired to the collector's real stress flag (the one BARUBY_GC_STRESS sets),
  # so `GC.stress = true` genuinely collects at every allocation.  The assigned
  # value is remembered verbatim because CRuby's reader hands back what was set
  # (it also accepts an Integer bitmask), not a normalized boolean.
  def self.stress; @__stress.nil? ? __gc_stress : @__stress; end
  def self.stress=(v); __gc_stress(v); @__stress = v; end
  # 計測系は koruby GC (precise copying) では未提供。CRuby と同じ「形」だけ
  # 返して、参照するだけのコードが NoMethodError にならないようにする。
  CONFIG_KEYS__ = [:rgengc_allow_full_mark].freeze         # 書き込み可能な既知キー
  def self.config(hash = nil)
    @__gc_config ||= { rgengc_allow_full_mark: true, implementation: "koruby-precise" }   # the key CRuby's default GC reports
    if hash
      raise ArgumentError, "expected keyword arguments" unless hash.is_a?(Hash)
      hash.each do |k, v|
        ks = k.to_sym
        raise ArgumentError, "Attempting to set read-only key \"Implementation\"" if ks == :implementation
        @__gc_config[ks] = v ? true : false if CONFIG_KEYS__.include?(ks)  # 未知キーは無視、値は真偽に (CRuby)
      end
    end
    @__gc_config.dup
  end

  # GC::Profiler: CRuby と同じ形だけ。GC の統計は互換の対象外なので、記録の数は GC.count の差から作り、値は 0 を入れる。
  module Profiler
    @enabled = false
    @recorded = 0
    @since = 0
    def self.enabled?; @enabled; end
    def self.enable; (@since = GC.count; @enabled = true) unless @enabled; nil; end
    def self.disable; (@recorded += GC.count - @since; @enabled = false) if @enabled; nil; end
    def self.clear; @recorded = 0; @since = GC.count; nil; end
    def self.__records; @enabled ? @recorded + GC.count - @since : 0; end
    def self.report(out = $stdout); s = result; out.write(s) unless s.empty?; nil; end
    def self.result
      n = __records
      return "" if n == 0
      s = "GC #{GC.count} invokes.\nIndex    Invoke Time(sec)       Use Size(byte)     Total Size(byte)         Total Object                    GC Time(ms)\n"
      n.times { |i| s << format("%5d %19.3f %20d %20d %20d %30.20f\n", i + 1, 0.0, 0, 0, 0, 0.0) }
      s
    end
    def self.raw_data(*a)
      raise ArgumentError, "wrong number of arguments (given #{a.size}, expected 0)" unless a.empty?
      return nil unless @enabled
      Array.new(__records) do |i|
        { GC_FLAGS: { major_by: nil, gc_by: :method, have_finalizer: false, immediate_sweep: true, weak_references_count: 0 },
          GC_SEQUENCE: i + 1, GC_TIME: 0.0, GC_INVOKE_TIME: 0.0, GC_WALL_TIME: 0.0, GC_INVOKE_WALL_TIME: 0.0,
          GC_PAUSE_TIME: 0.0, GC_STOP_TIME: 0.0, GC_STW_TIME: 0.0, GC_MARK_WALL_TIME: 0.0, GC_SWEEP_WALL_TIME: 0.0,
          GC_COMPACT_WALL_TIME: 0.0, HEAP_USE_SIZE: 0, HEAP_TOTAL_SIZE: 0, HEAP_TOTAL_OBJECTS: 0, MOVED_OBJECTS: 0,
          GC_IS_MARKED: true }
      end
    end
    def self.total_time; 0.0; end
    private_class_method :__records
  end
  def self.total_time; 0; end
  def self.measure_total_time; @__gc_measure.nil? ? true : @__gc_measure; end
  def self.measure_total_time=(v); @__gc_measure = v ? true : false; v; end
  def self.auto_compact; !!@__auto_compact; end
  def self.auto_compact=(v); @__auto_compact = v; v; end
  # the collector moves objects on every collection, so compacting is a full GC; per-type counts are not kept
  def self.compact; __gc_start; latest_compact_info; end
  # CRuby checks its heap invariants here; koruby's checks are build-time (STRESS / PURGE builds)
  def self.verify_internal_consistency = nil
  def self.latest_compact_info; { considered: {}, moved: {}, moved_up: {}, moved_down: {} }; end
  def self.verify_compaction_references(toward: nil, double_heap: false, expand_heap: false); compact; end
  def self.latest_gc_info(arg = nil); arg.is_a?(Symbol) ? nil : {}; end
  private_constant :CONFIG_KEYS__
end

module ObjectSpace
  # The copying GC's arena is a gapless bump region, so __heap_objects__ can walk
  # it (see docs/objectspace_heap_walk.md).  It returns a snapshot Array rather
  # than yielding, because a block that allocates would move the heap under the
  # walk cursor.  As in CRuby the walk can also surface not-yet-collected
  # garbage; nothing is yielded twice.
  def self.each_object(*args, &blk)
    if args.size > 1
      raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0..1)"
    end
    mod = args[0]
    raise TypeError, "class or module required" if args.size == 1 && !mod.is_a?(Module)
    return to_enum(:each_object, *args) if blk.nil?
    objs = __heap_objects__(mod)
    objs.each { |o| blk.call(o) }
    objs.size
  end
  # the live heap by CRuby's type names (a copying GC has no free slots: FREE 0).  Index = koruby's header
  # type tag; internal buffers (Array/Hash payloads, String bytes, closure envs) count as T_IMEMO
  COUNT_TYPES__ = [nil, :T_STRING, :T_OBJECT, :T_ARRAY, :T_IMEMO, :T_HASH, :T_STRUCT, :T_OBJECT, :T_CLASS, :T_FLOAT,
                   :T_IMEMO, :T_RATIONAL, :T_COMPLEX, :T_DATA, :T_DATA, :T_REGEXP, :T_DATA, :T_DATA, :T_DATA, :T_BIGNUM,
                   :T_IMEMO, :T_DATA, :T_MATCH, :T_DATA, :T_DATA, :T_DATA, :T_DATA, nil, nil, nil, :T_DATA, :T_MODULE].freeze
  def self.count_objects(h = nil)
    raise TypeError, "non-hash given" unless h.nil? || h.is_a?(Hash)
    h ||= {}
    h.each_key { |k| h[k] = 0 }
    counts = __objspace_type_counts or return h
    by = Hash.new(0)
    counts.each_with_index { |n, i| t = COUNT_TYPES__[i]; by[t] += n if t && n > 0 }
    h[:TOTAL] = by.sum { _2 }
    h[:FREE] = 0
    by.each { |t, n| h[t] = n }
    h
  end
  # GC.start's (weakref's test collects with this and expects a dead referent)
  def self.garbage_collect(full_mark: true, immediate_mark: true, immediate_sweep: true) = (__gc_start; nil)

  # Finalizers.  A C table (__fin_op) holds each object weakly and its [id, callable, ...] strongly; a GC moves the
  # lists of the objects it found dead to a ready list, run after GC.start, at the thread check points (sleep,
  # Thread.pass, blocking IO) and at exit, with the id taken at registration (the object is gone by then).
  def self.define_finalizer(obj, callable = nil, &blk)
    callable = blk if callable.nil?
    raise ArgumentError, "no finalizer given" if callable.nil?
    unless callable.respond_to?(:call, true)           # rb_obj_respond_to(…, TRUE): a private #call counts
      raise ArgumentError, "wrong type argument #{callable.class} (should be callable)"
    end
    # only a real (heap) object can carry one; immediates cannot be finalized
    case obj
    when Integer, Symbol, Float, NilClass, TrueClass, FalseClass
      raise ArgumentError, "cannot define finalizer for #{obj.class}"
    end
    raise FrozenError, "can't modify frozen #{obj.class}: #{obj.inspect}" if obj.frozen?
    # A finalizer whose receiver is the object keeps it alive forever, so CRuby
    # warns about it.  The receiver is the Proc's self / the Method's receiver.
    __warn_self_referential_finalizer__(obj, callable)
    list = __fin_op(0, obj) || __fin_op(1, obj, [obj.__id__])
    # CRuby registers a given callable once per object and hands back the one it
    # already holds, so re-registering an equal callable is a no-op.
    i = 1
    i += 1 while i < list.size && !(list[i].equal?(callable) || list[i] == callable)
    if i < list.size
      [0, list[i]]
    else
      list << callable
      __install_finalizer_hook__
      __finalizers_active__        # lets #clone know it has to copy entries
      [0, callable]
    end
  end

  def self.__warn_self_referential_finalizer__(obj, callable)
    return if $VERBOSE.nil?               # -W0 silences it, as rb_warn does
    recv = case callable
           when Proc   then (callable.binding.receiver rescue nil)
           when Method then callable.receiver
           end
    warn "warning: finalizer references object to be finalized" if recv.equal?(obj)
  end
  private_class_method :__warn_self_referential_finalizer__

  # #dup / #clone copy the original's finalizers onto the copy (CRuby does this
  # in init_copy, which both share).  Called from the C copy path, so it skips
  # define_finalizer's frozen and immediate checks -- the copy is what it is.
  def self.__copy_finalizers__(orig, copy)
    list = __fin_op(0, orig)
    return copy if list.nil? || list.size < 2
    __fin_op(1, copy, [copy.__id__, *list.drop(1)])
    copy
  end

  def self.undefine_finalizer(obj)
    raise FrozenError, "can't modify frozen #{obj.class}: #{obj.inspect}" if obj.frozen?
    __fin_op(2, obj)
    obj
  end

  # At exit: every finalizer left.  One may itself register more (CRuby runs those too), so the drain loops.
  def self.__run_finalizers__
    until (batch = __fin_op(4)).empty?
      __run_finalizer_lists__(batch)
    end
  end

  def self.__run_ready_finalizers__ = __run_finalizer_lists__(__fin_op(3))

  # each list is [id, callable, ...]; an exception from one is reported and the rest still run
  def self.__run_finalizer_lists__(batch)
    j = 0
    while j < batch.size
      list = batch[j]
      j += 1
      id = list[0]
      i = list.size
      while (i -= 1) >= 1                                 # not reverse_each: its frame would show in the report
        f = list[i]
        begin
          f.__send__(:call, id)
        rescue Exception => e
          # rb_warn's wording and gating: silent only when $VERBOSE is nil (-W0).
          unless $VERBOSE.nil?   # rb_warn at exit names the script, then rb_ec_error_print's report
            warn "#{$0}: warning: Exception in finalizer #{f.inspect}"
            # run from C in CRuby: nothing below the finalizer, so the '<main>' the prelude's caller adds goes
            warn e.full_message(highlight: false).sub(/^\tfrom [^\n]*:in '<main>'\n\z/, "")
          end
        end
      end
    end
    nil
  end
  private_class_method :__run_finalizer_lists__

  def self.__install_finalizer_hook__
    return if @finalizer_hook
    @finalizer_hook = true
    at_exit(&ObjectSpace.method(:__run_finalizers__))   # a method proc: no prelude block frame under a finalizer's backtrace
  end
  private_constant :COUNT_TYPES__
end

# 定義済みグローバル (CRuby 初期値)
$/ = "\n".encode(Encoding::US_ASCII).freeze   # input record separator (CRuby: frozen US-ASCII)
$\ = nil         # output record separator
$, = nil         # output field separator
$; = nil         # input field separator
$DEBUG = false if $DEBUG.nil?   # ruby -s -DEBUG=x set it before the prelude ran
$VERBOSE = false
$stdin  = STDIN  if defined?(STDIN)
$stdout = STDOUT if defined?(STDOUT)
$stderr = STDERR if defined?(STDERR)

class IO
  # A read / write that would block in a non-blocking fiber waits in scheduler.io_wait
  # (rb_io_maybe_wait).  The C side knows only the descriptor, so the scheduler gets
  # a non-owning IO on it.
  def self.__sched_park(sched, fd, events, timeout)
    r = sched.io_wait(IO.for_fd(fd, autoclose: false), events, timeout)
    raise IO::TimeoutError, "Timed out waiting for IO to become #{events == IO::WRITABLE ? "writable" : "readable"}!" if r == false
    raise Errno::EAGAIN if r.nil?
    nil
  end
end
class IO
  READABLE = 1   # POLLIN
  PRIORITY = 2   # POLLPRI
  WRITABLE = 4   # POLLOUT
  include Enumerable            # CRuby: IO (and so File) is Enumerable over #each_line
  # a fresh, mutable String every call (CRuby builds one from the fptr's path)
  def to_path
    s = @__io_path
    return +"<#{@__io_std_name}>" if s.nil? && @__io_std_name   # CRuby names the std streams this way
    s.is_a?(String) ? (+s.dup) : s
  end
  alias path to_path            # CRuby: #path IS #to_path
  # io/wait: IO#wait.  CRuby's io_wait has two shapes: exactly (events, timeout)
  # with no Symbol answers the ready-event mask; anything else is the legacy
  # form (Symbols + at most one timeout) and answers self / nil.
  def wait(*args)
    if args.length == 2 && !args[0].is_a?(Symbol) && !args[1].is_a?(Symbol)
      ev = args[0]
      raise TypeError, "no implicit conversion of nil into Integer" if ev.nil?
      ev = ev.to_int if !ev.is_a?(Integer) && ev.respond_to?(:to_int)
      raise TypeError, "no implicit conversion of #{Kernel.__cname(ev)} into Integer" unless ev.is_a?(Integer)
      raise ArgumentError, "Events must be positive integer!" if ev <= 0
      return READABLE if (ev & READABLE) != 0 && __read_pending?   # io_wait_event: buffered bytes are readable now
      r = __wait_events(__io_poll(ev, args[1]), ev)
      return nil if r.zero?
      return (r & ev).zero? ? false : r              # io_wait_event: ready, but not for what was asked
    end
    events = 0
    timeout = nil
    seen = false
    args.each do |x|
      if x.is_a?(Symbol)
        events |= case x
                  when :read, :r, :readable then READABLE
                  when :write, :w, :writable then WRITABLE
                  when :read_write, :rw, :readable_writable then READABLE | WRITABLE
                  else raise ArgumentError, "unsupported mode: #{x}"
                  end
      else
        raise ArgumentError, "timeout given more than once" if seen
        raise TypeError, "can't convert #{x.nil? || x == true || x == false ? x.inspect : x.class} into time interval" unless x.is_a?(Numeric)
        raise ArgumentError, "time interval must not be negative" if x < 0
        timeout = x
        seen = true
      end
    end
    events = READABLE if events.zero?
    return true if (events & READABLE) != 0 && __read_pending?   # the legacy form answers true for buffered bytes (CRuby)
    r = __wait_events(__io_poll(events, timeout), events)
    return nil if r.zero?
    (r & events).zero? ? false : self
  end
  def wait_priority(timeout = nil)
    raise IOError, "closed stream" if closed?
    raise IOError, "not opened for reading" unless __io_readable?
    return true if __read_pending?
    events = __wait_events(__io_poll(PRIORITY, timeout), PRIORITY)
    return nil if events.zero?
    (events & PRIORITY).zero? ? false : self
  end
  # poll(2) revents → IO::READABLE/WRITABLE/PRIORITY the way CRuby maps them:
  # HUP counts as readable, and an error readies every requested event.
  private def __wait_events(revents, events)
    r = 0
    r |= READABLE if (revents & 0x19) != 0      # POLLIN | POLLERR | POLLHUP
    r |= WRITABLE if (revents & 0x0c) != 0      # POLLOUT | POLLERR
    r |= PRIORITY if (revents & 0x02) != 0      # POLLPRI
    r |= events if (revents & 0x28) != 0        # POLLERR | POLLNVAL
    r
  end
end

class File
  # File-only in CRuby (an IO / pipe has no #size or file times)
  def size          # CRuby flushes the write buffer first
    flush
    stat.size
  end
  # The open file's times.  koruby re-stats the path it was opened with, which
  # is all the fd-less File::Stat representation can offer.
  def atime = File.atime(__time_path)
  def ctime = File.ctime(__time_path)
  def mtime = File.mtime(__time_path)
  def birthtime = File.birthtime(__time_path)
  private def __time_path
    raise IOError, "closed stream" if closed?
    @__io_path or raise NotImplementedError, "file times are unavailable for a descriptor with no path"
  end
  # File#lstat — stat の symlink 版。開いているのはファイル本体なので、
  # 開いたときのパスを lstat し直す (パスがなければ #stat と同じ)。
  def lstat
    @__io_path ? File.lstat(@__io_path) : stat
  end
  # NULL / LOCK_* / SEPARATOR* are defined in C (File::Constants / File).
  # LOCK_NB answers false when the lock is held elsewhere; without it, wait.
  def flock(op)
    op = Kernel.__num2int(op)
    loop do
      r = __flock_nb(op)
      return r if r == 0 || (op & File::LOCK_NB) != 0
      sleep 0.01
    end
  end

  # File.path(obj) — the path String an object names: #to_path if it has one,
  # else the String itself (#to_str-coerced).  Pathname is built on this.
  def self.path(obj)
    s = if String === obj then obj
        elsif Kernel.__resp(obj, :to_path, true)                 # rb_get_path: rb_check_funcall (private too)
          r = obj.__send__(:to_path)
          String === r ? r : (r.respond_to?(:to_str, true) ? r.__send__(:to_str) : r)
        elsif Kernel.__resp(obj, :to_str, true) then obj.__send__(:to_str)
        else obj
        end
    unless String === s
      nm = ->(v) { Kernel.__cname(v) }
      if Kernel.__resp(obj, :to_path)          # CRuby names what #to_path gave
        raise TypeError, "no implicit conversion of #{nm.(s)} into String"
      elsif Kernel.__resp(obj, :to_str)
        raise TypeError, "can't convert #{Kernel.__cls(obj)} into String (#{Kernel.__cls(obj)}#to_str gives #{nm.(s)})"
      end
      raise TypeError, "no implicit conversion of #{nm.(obj)} into String"
    end
    unless s.encoding.ascii_compatible?   # before the NUL scan: UTF-16/32 paths are full of NUL bytes
      raise Encoding::CompatibilityError, "path name must be ASCII-compatible (#{s.encoding}): #{s.inspect}"
    end
    raise ArgumentError, "path name contains null byte" if s.include?("\0")
    s.frozen? ? s : s.dup.freeze   # CRuby's rb_str_new_frozen: the caller's String stays mutable
  end
end

# ARGF — the concatenation of the files named in ARGV, or stdin when ARGV is
# empty.  `ARGF` is an instance of this class; specs (and mspec's argf helper)
# also build their own with `ARGF.class.new(*filenames)`.
#
# Opening is lazy but eager enough that #file / #filename can name the first
# file before anything is read, and the *last* file stays reported after the
# stream is exhausted — both are behaviours the specs pin down.  A file is only
# left behind on the read *after* it hit EOF, so #filename still names it while
# its last line is being processed.
class ARGFClass
  include Enumerable

  # CRuby updates stream state even when the ARGF object is frozen.
  Input = Struct.new(:current, :name, :selection, :lineno, :binmode,
                     :encoding, :inplace, :inplace_out, :inplace_hooked)
  private_constant :Input

  def initialize(*argv)
    @argv = argv
    @input = Input.new(nil, nil, :initial, 0, false)
  end

  attr_reader :argv

  def initialize_copy(other)
    super
    unless equal?(other)
      @argv = other.argv.dup
      @input = other.__send__(:__input).dup
    end
    self
  end

  def to_s; "ARGF"; end
  alias_method :inspect, :to_s

  private def _dump(_limit)
    raise TypeError, "no _dump_data is defined for class #{self.class}"
  end

  # --- stream plumbing -----------------------------------------------------

  private def __input = (@input ||= Input.new(nil, nil, :initial, 0, false))
  private def __stdin_mode? = @input.selection == :stdin

  def __next_file
    input = __input
    if input.selection == :initial || __stdin_mode?
      input.selection = @argv.nil? || @argv.empty? ? :stdin : :next
    end
    if __stdin_mode?
      if input.name != "-" || !input.current.equal?($stdin)
        input.current = $stdin
        input.name = "-"
        __set_gvar("$FILENAME", input.name)
        warn("Can't do inplace edit for stdio") if __inplace
      end
      return true
    end
    return true if input.selection == :current

    until @argv.nil? || @argv.empty?
      name = File.path(@argv.shift)
      input.name = name
      if name == "-"
        if __inplace
          warn("Can't do inplace edit for stdio; skipping")
          next
        end
        io = $stdin
      elsif __inplace
        io = __inplace_open(name)
        next unless io
      else
        io = File.open(name, input.binmode ? "rb" : "r")
      end
      if io.is_a?(IO)
        io.binmode if name == "-" && input.binmode
        io.__send__(:__argf_apply_encoding, input.encoding) if input.encoding
      end
      input.current = io
      input.selection = :current
      __set_gvar("$FILENAME", name)
      return true
    end
    false
  end
  private :__next_file

  # An explicit "-" must reach ARGF#gets so EOF advances the selection.
  def __kernel_io
    if @argv.empty? && (@input.current.nil? || (@input.name == "-" && @input.selection != :current))
      $stdin
    else
      self
    end
  end
  private :__kernel_io

  # the -i suffix in effect: the global ARGF follows $-i
  def __inplace = equal?(ARGF) ? $-i : __input.inplace
  private :__inplace

  # -i: read the original (renamed to name+ext, or unlinked) while $stdout writes the new file
  def __inplace_open(name)
    __inplace_close
    mode = File.stat(name).mode
    ext = __inplace
    if ext.empty?
      io = File.open(name, @input.binmode ? "rb" : "r")
      File.unlink(name)
    else
      ext = ext.encode(name.encoding) unless Encoding.compatible?(name, ext)
      bak = name + ext
      begin
        File.rename(name, bak)
      rescue SystemCallError => e
        warn("Can't rename #{name} to #{bak}: #{e.message.sub(/ @ .*\z/m, '')}, skipping file")
        return nil
      end
      io = File.open(bak, @input.binmode ? "rb" : "r")
    end
    @input.inplace_out = File.open(name, "w", mode & 0o7777)
    $stdout = @input.inplace_out
    unless @input.inplace_hooked
      @input.inplace_hooked = true
      at_exit { __inplace_close }
    end
    io
  end
  private :__inplace_open

  def __inplace_close
    io = @input.inplace_out
    return unless io
    io.close unless io.closed?
    $stdout = STDOUT if $stdout.equal?(io)
    @input.inplace_out = nil
  end
  private :__inplace_close

  def __finish_current
    io = @input.current
    io.close if io && !io.equal?($stdin) && !io.closed?
    @input.selection = :next
  end
  private :__finish_current

  # ARGF_GENERIC_INPUT_P: reading a $stdin that is not an IO (a StringIO, a mock);
  # the line readers then forward to its own method of the same name (argf_forward)
  private def __generic_input? = @input.current.equal?($stdin) && !@input.current.is_a?(IO)

  # The IO to read from, skipping over files already at EOF; nil when the whole
  # stream is exhausted.
  # `probe`: skip a file already at EOF by asking #eof? — which parks on an
  # empty pipe, so the non-blocking readers pass false and let the read decide.
  def __stream(probe = true)
    loop do
      return nil unless __next_file
      io = @input.current
      return io if __stdin_mode? || __generic_input?
      # a file ARGF opened, closed behind our back (an ARGF.dup moved on and closed the shared file): CRuby's read raises.
      # "-" is the user's $stdin: closing it just ends that stream
      raise IOError, "closed stream" if io.closed? && @input.name != "-"
      return io unless io.closed? || (probe && io.eof?)
      __finish_current
    end
  end
  private :__stream

  # --- current file --------------------------------------------------------

  def file
    __next_file
    @input.current
  end

  def filename
    __next_file
    @input.name
  end
  alias_method :path, :filename

  def to_io
    io = file
    __generic_input? ? io.to_io : io
  end

  def fileno
    raise ArgumentError, "no stream" unless __next_file
    @input.current.fileno
  end
  alias_method :to_i, :fileno

  def closed?
    io = file
    io.nil? || io.closed?
  end

  def close
    __next_file
    __finish_current unless __stdin_mode?
    @input.lineno = 0
    self
  end

  def skip
    __finish_current if __input.selection == :current
    self
  end

  def eof?
    __next_file
    @input.current ? @input.current.eof? : false
  end
  alias_method :eof, :eof?

  def rewind
    raise ArgumentError, "no stream to rewind" unless __next_file
    io = @input.current
    return io.rewind if __generic_input?
    previous = io.__send__(:__argf_lineno)
    result = IO.instance_method(:rewind).bind_call(io)
    @input.lineno -= previous
    result
  end

  def pos
    raise ArgumentError, "no stream to tell" unless __next_file
    io = @input.current
    __generic_input? ? io.public_send(__callee__) : IO.instance_method(:tell).bind_call(io)
  end
  alias_method :tell, :pos

  def pos=(n)
    raise ArgumentError, "no stream to set position" unless __next_file
    io = @input.current
    __generic_input? ? io.public_send(:pos=, n) : io.__send__(:__argf_pos_set, n)
  end

  def seek(*args, **kw)
    raise ArgumentError, "no stream to seek" unless __next_file
    io = @input.current
    __generic_input? ? io.seek(*args, **kw) : io.__send__(:__argf_seek, *args, **kw)
  end

  def binmode
    __input.binmode = true
    return self unless __next_file
    io = @input.current
    return io.binmode if io.equal?($stdin) && !io.is_a?(IO)
    io.binmode if io && !io.closed?
    self
  end
  def binmode?; __input.binmode; end

  def set_encoding(...)
    raise ArgumentError, "no stream to set encoding" unless __next_file
    io = @input.current
    if io.is_a?(IO) && IO.instance_method(:closed?).bind_call(io)
      raise IOError, "closed stream"
    end
    io.set_encoding(...)
    @input.encoding = io.__send__(:__argf_encoding) if io.is_a?(IO)
    self
  end
  def external_encoding; __input.current ? file.external_encoding : Encoding.default_external; end
  def internal_encoding; __input.current ? file.internal_encoding : Encoding.default_external; end

  def lineno; __input.lineno; end
  def lineno=(n)
    __input.lineno = Kernel.__num2int(n)
    __set_gvar("$.", @input.lineno) if equal?(::ARGF)
    n
  end
  # `$. = n` in a program (parse.c): $. and the global ARGF's count (CRuby's argf_lineno_setter)
  def __dot_set(n)
    i = Integer.try_convert(n)                      # NUM2INT: a Float truncates, else #to_int
    raise TypeError, "no implicit conversion of #{n.nil? ? "nil" : n.equal?(true) ? "true" : n.equal?(false) ? "false" : n.class} into Integer" if i.nil?
    raise RangeError, "bignum too big to convert into 'long'" if i >= 2**63 || i < -2**63
    raise RangeError, "integer #{i} too big to convert to 'int'" if i > 2**31 - 1
    raise RangeError, "integer #{i} too small to convert to 'int'" if i < -2**31
    __input.lineno = i if equal?(::ARGF)
    __set_gvar("$.", i)
    n
  end

  # --- reading -------------------------------------------------------------

  def gets(*args, **kw)
    lineno = __input.lineno
    while __next_file
      io = @input.current
      generic = __generic_input?
      line = io.gets(*args, **kw)
      if line
        @input.lineno = lineno + 1
        __set_gvar("$.", equal?(::ARGF) || generic ? @input.lineno : io.lineno)
        return line
      end
      return nil if generic || __stdin_mode?
      __finish_current
    end
    nil
  end

  def readline(*args, **kw)
    raise EOFError, "end of file reached" unless __next_file
    return @input.current.readline(*args, **kw) if __generic_input?
    line = gets(*args, **kw)
    raise EOFError, "end of file reached" if line.nil?
    line
  end

  def each_line(*args, **kw, &blk)
    return to_enum(:each_line, *args, **kw) unless blk
    stream_changed = Object.new
    while __next_file
      io = @input.current
      generic = __generic_input?
      global = equal?(::ARGF)
      previous = io.__send__(:__argf_lineno) if global && !generic
      catch(stream_changed) do
        io.each_line(*args, **kw) do |line|
          if !global
            @input.lineno += 1
          elsif !generic
            current = io.__send__(:__argf_lineno)
            @input.lineno += current - previous
            previous = current
            __set_gvar("$.", @input.lineno)
          end
          blk.call(line)
          throw stream_changed if @input.selection == :next || !@input.current.equal?(io)
        end
        __finish_current
      end
    end
    self
  end
  alias_method :each, :each_line
  alias_method :lines, :each_line

  def readlines(*args, **kw)
    lineno = __input.lineno
    lines = []
    while __next_file
      chunk = @input.current.readlines(*args, **kw)
      __finish_current
      lines.concat(chunk)
      @input.lineno = lineno + lines.size
      __set_gvar("$.", @input.lineno) if equal?(::ARGF)
    end
    @input.selection = :initial
    lines
  end
  alias_method :to_a, :readlines

  def read(*args)
    if args.size > 2
      raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0..2)"
    end
    length, buffer = args
    length = Kernel.__num2long(length) unless length.nil?
    unless buffer.nil?
      buffer = Kernel.__string_value(buffer)
      buffer.clear
      args[1] = nil
    end
    result = buffer
    while __next_file
      chunk = @input.current.read(*args)
      result = result ? result << chunk : chunk unless chunk.nil?
      if chunk.nil? || length.nil?
        break if __stdin_mode?
        __finish_current
      else
        remaining = length - result.bytesize
        break if remaining <= 0
        args[0] = remaining
      end
    end
    result
  end

  # readpartial / read_nonblock do not silently cross a file boundary.  Reaching
  # the end of one file advances to the next but yields ONE empty read for that
  # call, so the caller sees the boundary; EOFError comes only once every file
  # is exhausted.
  def __partial(meth, maxlen, buffer, **kw)
    io = __stream(false)
    if io.nil?
      buffer&.replace("")
      raise EOFError, "end of file reached"
    end
    begin
      data = buffer ? io.public_send(meth, maxlen, buffer, **kw) : io.public_send(meth, maxlen, **kw)
      # CRuby's generic readpartial uses the output buffer but discards the return value.
      return data unless data.nil? || (meth == :readpartial && __generic_input?)
    rescue EOFError
    end
    unless __stdin_mode?
      __finish_current
      return buffer || "" unless @argv.empty?
    end
    return nil if kw[:exception] == false
    raise EOFError, "end of file reached"
  end
  private :__partial

  def readpartial(maxlen, buffer = nil); __partial(:readpartial, maxlen, buffer); end

  def read_nonblock(maxlen, buffer = nil, exception: true)
    # CRuby checks the keyword before it looks at any stream, so an exhausted
    # ARGF still reports the bad argument rather than EOFError.
    unless exception == true || exception == false
      raise ArgumentError, "expected true or false as exception: #{exception.inspect}"
    end
    __partial(:read_nonblock, maxlen, buffer, exception: exception)
  end

  def getc
    loop do
      io = __stream
      return nil if io.nil?
      ch = io.getc
      return ch if ch || __stdin_mode?
      __finish_current
    end
  end

  def readchar
    ch = getc
    raise EOFError, "end of file reached" if ch.nil? && !__stdin_mode?
    ch
  end

  def getbyte
    while __next_file
      b = @input.current.getbyte
      return b if b || __stdin_mode?
      __finish_current
    end
    nil
  end

  def readbyte
    return nil unless __next_file
    return @input.current.readbyte if __generic_input?
    b = getbyte
    raise EOFError, "end of file reached" if b.nil?
    b
  end

  def each_char(&blk)
    return to_enum(:each_char) unless blk
    while (ch = getc)
      blk.call(ch)
    end
    self
  end
  alias_method :chars, :each_char

  def each_byte(&blk)
    return to_enum(:each_byte) unless blk
    while (b = getbyte)
      blk.call(b)
    end
    self
  end
  alias_method :bytes, :each_byte

  def each_codepoint(&blk)
    return to_enum(:each_codepoint) unless blk
    each_char { |ch| blk.call(ch.ord) }
    self
  end

  def write(*args)
    io = __input.current
    raise IOError, "not opened for writing" unless io
    raise IOError, "uninitialized stream" unless io.is_a?(IO)
    (@input.selection == :next ? io : @input.inplace_out || io).write(*args)
  end
  def print(*args); $stdout.print(*args); end
  def printf(*args); $stdout.printf(*args); end
  def putc(c); $stdout.putc(c); end
  def puts(*args); $stdout.puts(*args); end

  def inplace_mode = __inplace&.dup
  def inplace_mode=(ext)
    ext = ext ? Kernel.__string_value(ext) : nil
    raise ArgumentError, "string contains null byte" if ext&.each_char&.any? { |ch| ch.bytes.all?(&:zero?) }   # a NUL character, in any encoding
    ext = ext.dup.freeze if ext
    __input.inplace = ext
    __set_gvar("$-i", ext) if equal?(ARGF)
    self
  end
end
# CRuby names this class "ARGF.class" (it is not reachable as a constant there).
class << ARGFClass
  def name; "ARGF.class"; end
  alias_method :to_s, :name
  alias_method :inspect, :name
end
ARGF = ARGFClass.new
Object.__send__(:remove_const, :ARGFClass)   # CRuby has no such constant: ARGF.class is only reachable through ARGF
ARGF.instance_variable_set(:@argv, ARGV)   # the very ARGV (ARGF.argv.equal?(ARGV)), so ARGV.replace steers it
ARGF.instance_variable_set(:@argv, ARGV)    # ARGF.argv IS ARGV (CRuby)
__set_gvar("$<", ARGF)   # the default input stream (read-only for user code)
__set_gvar("$*", ARGV)   # $* is ARGV
$> = $stdout       # the default output stream ($DEFAULT_OUTPUT)
$. = 0             # input line number, bumped by every #gets

module ObjectSpace
  # WeakMap: rows in the VM's weak table (__wmap_op), dropped by the GC once the
  # key, the value or the map itself is collected.  Keys compare by identity.
  # WeakKeyMap below builds on it (weak keys compared by eql?, strong values).
  class WeakMap
    include Enumerable

    def [](k) = __wmap_op(self, 0, k)
    def []=(k, v)
      __wmap_op(self, 1, k, v)
    end
    def include?(k) = __wmap_op(self, 3, k)
    alias_method :key?, :include?
    alias_method :member?, :include?
    def delete(k, &blk)
      return __wmap_op(self, 2, k) if __wmap_op(self, 3, k)
      blk ? blk.call(k) : nil
    end
    def size = __wmap_op(self, 5)
    alias_method :length, :size
    private def __pairs = __wmap_op(self, 4).each_slice(2).to_a
    def keys = __pairs.map(&:first)
    def values = __pairs.map(&:last)

    # `each` on an empty map returns self even without a block; with entries and
    # no block it is a LocalJumpError (CRuby yields eagerly, it is not an
    # Enumerator-returning method).
    def each(&blk)
      ps = __pairs
      return self if ps.empty? && blk.nil?
      raise LocalJumpError, "no block given" if blk.nil?   # rb_yield from C: no "(yield)"
      ps.each { |k, v| blk.call(k, v) if __wmap_op(self, 3, k) }   # an entry deleted by the block is skipped (CRuby)
      self
    end
    alias_method :each_pair, :each

    def each_key(&blk)
      ps = __pairs
      return self if ps.empty? && blk.nil?
      raise LocalJumpError, "no block given" if blk.nil?   # rb_yield from C: no "(yield)"
      ps.each { |k, _| blk.call(k) if __wmap_op(self, 3, k) }
      self
    end

    def each_value(&blk)
      ps = __pairs
      return self if ps.empty? && blk.nil?
      raise LocalJumpError, "no block given" if blk.nil?   # rb_yield from C: no "(yield)"
      ps.each { |k, v| blk.call(v) if __wmap_op(self, 3, k) }
      self
    end

    def inspect
      body = __pairs.map { |k, v| "#{ObjectSpace.__any_to_s(k)} => #{ObjectSpace.__any_to_s(v)}" }.join(", ")
      format("#<ObjectSpace::WeakMap:0x%016x%s>", object_id, body.empty? ? "" : ": #{body}")
    end
  end

  # `#<Class:0xaddr>` for any object, including a BasicObject (which has no
  # #inspect / #class to call).
  def self.__any_to_s(o)
    case o                                            # special constants inspect (CRuby's wmap_inspect)
    when Integer, Symbol, Float, nil, true, false then return o.inspect
    end
    cls = Object.instance_method(:class).bind_call(o) rescue nil
    id  = Object.instance_method(:object_id).bind_call(o) rescue 0
    format("#<%s:0x%016x>", cls ? cls.name : "BasicObject", id)
  end

  # Keys held weakly (compared by eql? / hash, as CRuby), values strongly while their key lives.  A holder [value]
  # per entry is kept in @idx under the key's hash at insertion; the WeakMap @w maps holder => key, and that row goes
  # when the key is collected (the holder itself stays reachable through @idx).  Dead holders are dropped when their
  # bucket is touched, and all at once when the insertions since the last sweep outnumber the live entries.
  class WeakKeyMap
    # The keys live in C (korb_wkmap: weak, found by #hash / #eql?); a value lives in a 1-element cell Array that @cells keeps alive,
    # and the GC empties the cell when its key dies.  Integers / Floats / Symbols / true / false / nil are never collected, so
    # CRuby refuses them as keys and reports them as absent on reads (decided in C, nothing is dispatched to the key).
    def initialize
      @cells = []
      @cap = 64
    end

    def [](key) = (c = __wkm_op(self, 0, key)) && c[0]

    def []=(key, value)
      if (c = __wkm_op(self, 1, key, value))
        @cells << c
        __wkm_compact if @cells.size >= @cap
      end
      value
    end

    def key?(key) = __wkm_op(self, 4, key)

    def getkey(key) = __wkm_op(self, 3, key)

    def delete(key)
      if (c = __wkm_op(self, 2, key))
        v = c[0]
        c.clear
        v
      elsif block_given?
        yield key
      end
    end

    def clear
      __wkm_op(self, 6, nil)
      @cells = []
      @cap = 64
      self
    end

    # No #size/#length: CRuby's WeakKeyMap exposes the count only via #inspect.
    def inspect
      format("#<ObjectSpace::WeakKeyMap:0x%016x size=%d>", object_id, __wkm_op(self, 5, nil))
    end

    private

    # drop the cells whose key died (the GC emptied them), so a loop of inserts that die does not grow @cells without bound
    def __wkm_compact
      @cells.reject!(&:empty?)
      @cap = [64, @cells.size * 2].max
    end
  end
end

# `Module.constants` (no arguments) is a special form: it answers the constants
# visible at the caller's scope, which at top level is Object's.  With an
# argument it is the ordinary Module#constants.  Only for Module itself: Class
# and every class's singleton class inherit this method (rb_mod_s_constants).
class << Module
  alias_method :__constants_of, :constants
  private :__constants_of
  def constants(*args) = (args.empty? && equal?(Module)) ? Object.constants : __constants_of(*args)
end

module RbConfig
  CONFIG = {
    "host_os" => "linux", "host_cpu" => "x86_64", "arch" => "x86_64-linux",
    "ruby_install_name" => "koruby", "RUBY_INSTALL_NAME" => "koruby",
    "EXEEXT" => "", "bindir" => "/usr/bin", "rubylibdir" => "/usr/lib/ruby",
    "ruby_version" => RUBY_VERSION, "MAJOR" => RUBY_VERSION.split(".")[0],
    "MINOR" => RUBY_VERSION.split(".")[1], "TEENY" => RUBY_VERSION.split(".")[2],
  }
  CONFIG["PATCHLEVEL"] = RUBY_PATCHLEVEL.to_s
  CONFIG["configure_args"] = ""   # not configured: test_rbconfig shellsplits it
  CONFIG["modular_gc_dir"] = ""             # no loadable GC (CRuby's configure without --with-modular-gc)
  CONFIG["UNICODE_VERSION"] = "18.0.0"      # the tables in builtins/unicode_case.h
  CONFIG["UNICODE_EMOJI_VERSION"] = "18.0"
  CONFIG["DLEXT"] = "kompat.so"          # CRuby extensions rebuilt for koruby's compatibility layer (builtins/cext.c)
  CONFIG["EXTSTATIC"] = "static"         # the standard extensions (etc, zlib, ...) are built in: none loads from a .so
  CONFIG["target_os"] = CONFIG["host_os"]
  CONFIG["target_cpu"] = CONFIG["host_cpu"]
  CONFIG["CROSS_COMPILING"] = "no"
  CONFIG["ENABLE_SHARED"] = "no"
  CONFIG["LIBRUBY"] = "libkoruby.a"
  CONFIG["LIBRUBY_SO"] = "libkoruby.so"
  CONFIG["LIBPATHENV"] = "LD_LIBRARY_PATH"
  CONFIG["libdirname"] = "libdir"
  CONFIG["libdir"] = "/usr/lib"
  CONFIG["AR"] = "ar"
  CONFIG["STRIP"] = "strip -S -x"
  CONFIG["archdir"] = CONFIG["rubylibdir"]

  # --- paths -----------------------------------------------------------------
  # koruby runs out of its build directory rather than an installed prefix, so
  # the whole layout is derived from ONE root.  rubygems (Gem.default_dir and
  # friends) and mkmf read these, and they must be mutually consistent or
  # rubygems dies on a nil in File.join.  KORUBY_PREFIX overrides the root.
  # The default root is root/ beside the binary (tools/make_root.sh: stdlib, rubygems,
  # the bundled gems), so koruby alone requires what CRuby would.
  __root = (File.join(File.dirname(File.readlink("/proc/self/exe")), "root") rescue nil)
  __root = nil unless __root && File.directory?(__root)
  __pfx = ENV["KORUBY_PREFIX"] || __root || "/usr"
  # CRuby's "ruby_version" is the ABI version, which for a dev build carries a
  # "+N" suffix (4.1.0+4).  rubygems joins it into Gem.default_dir, so pointing
  # KORUBY_PREFIX at such an install must use the directory that is really
  # there or every default gem goes missing.
  __rv  = RUBY_VERSION
  unless File.directory?("#{__pfx}/lib/ruby/#{__rv}")
    __abi = Dir.glob("#{__pfx}/lib/ruby/#{__rv}+*").sort.last
    __rv = File.basename(__abi) if __abi
  end
  CONFIG["ruby_version"] = __rv
  __arch = CONFIG["arch"]
  CONFIG["prefix"] = __pfx
  CONFIG["exec_prefix"] = __pfx
  CONFIG["bindir"] = "#{__pfx}/bin"
  # bindir / ruby_install_name は「いま走っているインタプリタ」を指す。
  # KORUBY_PREFIX は stdlib の置き場の指定であって binary の置き場ではないので、
  # prefix から組み立てると実在しないパスになる。rubygems は
  # Gem.ruby = File.join(bindir, ruby_install_name + EXEEXT) で子プロセスを起動する
  # (rake のサブプロセステストはこれが実在しないと全滅する)。
  # The running binary itself, not an env var: setting RUBY_EXE at startup leaked
  # it into every child's environment (rspec-core's with_clean_environment).
  # mspec finds us through bindir/ruby_install_name the same way.
  __exe = (File.readlink("/proc/self/exe") rescue nil) || ENV["RUBY_EXE"]
  if __exe && !__exe.empty? && File.exist?(__exe)
    __rb = File.join(File.dirname(__exe), "root/bin/ruby")   # make root's `ruby`: an installed CRuby's shape
    if File.symlink?(__rb) && (File.realpath(__rb) rescue nil) == __exe
      CONFIG["bindir"] = File.dirname(__rb)
      CONFIG["ruby_install_name"] = "ruby"
    else
      CONFIG["bindir"] = File.dirname(__exe)
      CONFIG["ruby_install_name"] = File.basename(__exe)
    end
    CONFIG["RUBY_INSTALL_NAME"] = CONFIG["ruby_install_name"]
  end
  CONFIG["libdir"] = "#{__pfx}/lib"
  CONFIG["libexecdir"] = "#{__pfx}/libexec"
  CONFIG["datarootdir"] = "#{__pfx}/share"
  CONFIG["datadir"] = "#{__pfx}/share"
  CONFIG["sysconfdir"] = "#{__pfx}/etc"
  CONFIG["localstatedir"] = "#{__pfx}/var"
  CONFIG["includedir"] = "#{__pfx}/include"
  CONFIG["rubylibprefix"] = "#{__pfx}/lib/ruby"
  CONFIG["rubylibdir"] = "#{__pfx}/lib/ruby/#{__rv}"
  CONFIG["rubyarchprefix"] = "#{__pfx}/lib/ruby/#{__arch}"
  CONFIG["rubyarchdir"] = "#{__pfx}/lib/ruby/#{__rv}/#{__arch}"
  CONFIG["archdir"] = CONFIG["rubyarchdir"]
  CONFIG["sitedir"] = "#{__pfx}/lib/ruby/site_ruby"
  CONFIG["sitelibdir"] = "#{__pfx}/lib/ruby/site_ruby/#{__rv}"
  CONFIG["sitearchdir"] = "#{__pfx}/lib/ruby/site_ruby/#{__rv}/#{__arch}"
  CONFIG["vendordir"] = "#{__pfx}/lib/ruby/vendor_ruby"
  CONFIG["vendorlibdir"] = "#{__pfx}/lib/ruby/vendor_ruby/#{__rv}"
  CONFIG["vendorarchdir"] = "#{__pfx}/lib/ruby/vendor_ruby/#{__rv}/#{__arch}"
  # CRuby's default $LOAD_PATH tail (site → vendor → rubylibdir; koruby's own
  # lib stands in for the last).  rubygems inserts an activated gem's lib at the
  # index of sitelibdir and falls back to 0 — IN FRONT of -I — when that entry
  # is missing, which shadowed a checked-out gem with its installed copy.
  # copies, as in CRuby: did_you_mean deep-freezes the load path it snapshots
  # (Ractor.make_shareable), which must not freeze CONFIG's own values
  $LOAD_PATH.unshift(CONFIG["sitelibdir"].dup, CONFIG["sitearchdir"].dup,
                     CONFIG["vendorlibdir"].dup, CONFIG["vendorarchdir"].dup)
  # root's CRuby stdlib goes last, behind koruby's own lib/ (which replaces its C-backed parts)
  $LOAD_PATH.push(CONFIG["rubylibdir"].dup) if __root && __pfx == __root
  # the default entries (from sitelibdir on) carry @gem_prelude_index, as CRuby's gem_prelude marks them
  if (__gpi = $LOAD_PATH.index(CONFIG["sitelibdir"]))
    $LOAD_PATH[__gpi..].each { |e| e.instance_variable_set(:@gem_prelude_index, e) }
  end
  CONFIG["rubyhdrdir"] = "#{__pfx}/include/ruby-#{__rv}"
  CONFIG["rubyarchhdrdir"] = "#{__pfx}/include/ruby-#{__rv}/#{__arch}"
  CONFIG["sitehdrdir"] = "#{__pfx}/include/ruby-#{__rv}/site_ruby"
  CONFIG["vendorhdrdir"] = "#{__pfx}/include/ruby-#{__rv}/vendor_ruby"
  CONFIG["mandir"] = "#{__pfx}/share/man"
  CONFIG["docdir"] = "#{__pfx}/share/doc/ruby"
  %w[htmldir psdir pdfdir dvidir].each { |k| CONFIG[k] = CONFIG["docdir"] }
  CONFIG["ridir"] = "#{__pfx}/share/ri"
  CONFIG["infodir"] = "#{__pfx}/share/info"
  CONFIG["localedir"] = "#{__pfx}/share/locale"
  CONFIG["sbindir"] = "#{__pfx}/sbin"
  CONFIG["sharedstatedir"] = "#{__pfx}/com"
  CONFIG["runstatedir"] = "#{__pfx}/var/run"
  CONFIG["oldincludedir"] = "/usr/include"
  CONFIG["archincludedir"] = "#{__pfx}/include/#{__arch}"
  CONFIG["archlibdir"] = "#{__pfx}/lib/#{__arch}"
  CONFIG["sitearchlibdir"] = CONFIG["archlibdir"]
  CONFIG["sitearchincludedir"] = CONFIG["archincludedir"]
  CONFIG["rubysitearchprefix"] = CONFIG["rubyarchprefix"]
  CONFIG["sitearchhdrdir"] = "#{CONFIG["sitehdrdir"]}/#{__arch}"
  CONFIG["vendorarchhdrdir"] = "#{CONFIG["vendorhdrdir"]}/#{__arch}"
  CONFIG["sitearch"] = __arch
  CONFIG["platform"] = __arch
  CONFIG["RUBY_EXEC_PREFIX"] = __pfx
  CONFIG["RUBY_LIB_VERSION"] = ""
  CONFIG["RUBY_SEARCH_PATH"] = ""
  CONFIG["RUBY_VERSION_NAME"] = "ruby-#{__rv}"
  CONFIG["RI_BASE_NAME"] = "ri"
  CONFIG["RUBY_BASE_NAME"] = "ruby"
  CONFIG["RUBY_PROGRAM_VERSION"] = __rv
  CONFIG["RUBY_API_VERSION"] = __rv.split(".")[0, 2].join(".")
  CONFIG["RUBY_SO_NAME"] = "koruby"
  CONFIG["LIBRUBY_A"] = "libkoruby.a"
  CONFIG["LIBRUBYARG"] = "-lkoruby"
  CONFIG["LIBRUBYARG_SHARED"] = "-lkoruby"
  CONFIG["LIBRUBYARG_STATIC"] = "-lkoruby-static"
  CONFIG["LIBEXT"] = "a"
  CONFIG["OBJEXT"] = "o"
  CONFIG["EXECUTABLE_EXTS"] = ""            # "" on unix; optparse splits it
  CONFIG["NULLCMD"] = ":"
  CONFIG["PATH_SEPARATOR"] = ":"
  CONFIG["SOEXT"] = "so"
  CONFIG["host"] = __arch
  CONFIG["host_vendor"] = "pc"
  CONFIG["target"] = __arch
  CONFIG["target_vendor"] = "pc"
  CONFIG["build"] = __arch
  CONFIG["build_os"] = CONFIG["host_os"]
  CONFIG["build_cpu"] = CONFIG["host_cpu"]
  CONFIG["build_vendor"] = "pc"
  # CRuby leaves the values unfrozen even under --enable-frozen-string-literal.
  CONFIG.transform_values! { |v| v.frozen? ? +v : v }
  # mkmf's MAKEFILE_CONFIG (and the build keys of CONFIG: CC, CFLAGS, LDSHARED ...),
  # written by tools/make_root.sh; loaded only when something names it
  __mk = "#{CONFIG["rubylibdir"]}/#{__arch}/koruby_makefile_config.rb"
  # KORUBY_PREFIX names where the stdlib is, not this build: its own root still says how to build for it
  __mk = "#{__root}/lib/ruby/#{RUBY_VERSION}/#{__arch}/koruby_makefile_config.rb" if !File.exist?(__mk) && __root
  autoload :MAKEFILE_CONFIG, __mk if File.exist?(__mk)

  # nil unless koruby is installed under a prefix (the spec guards on it).
  TOPDIR = nil

  def self.ruby; File.join(CONFIG["bindir"], CONFIG["ruby_install_name"] + CONFIG["EXEEXT"]); end

  # CRuby's rbconfig.rb: $(VAR) / ${VAR} references expanded in place (`$(V:pat=sub)` too)
  def self.expand(val, config = CONFIG)
    newval = val.gsub(/\$\$|\$\(([^()]+)\)|\$\{([^{}]+)\}/) {
      var = $&
      if !(v = $1 || $2)
        "$"
      elsif (key = config[v = v[/\A[^:]+(?=(?::(.*?)=(.*))?\z)/]])
        pat, sub = $1, $2
        config[v] = false
        config[v] = RbConfig.expand(key, config)
        key = key.gsub(/#{Regexp.quote(pat)}(?=\s|\z)/n) { sub } if pat
        key
      else
        var
      end
    }
    val.replace(newval) unless newval == val
    val
  end

  # CRuby's: set key in mkconf and recompute every conf value that (transitively) references it; the keys updated
  def self.fire_update!(key, val, mkconf = MAKEFILE_CONFIG, conf = CONFIG)
    return if mkconf[key] == val
    mkconf[key] = val
    keys = [key]
    deps = []
    begin
      re = Regexp.new("\\$\\((?:%1$s)\\)|\\$\\{(?:%1$s)\\}" % keys.join("|"))
      deps |= keys
      keys.clear
      mkconf.each { |k, v| keys << k if re =~ v }
    end until keys.empty?
    deps.each { |k| conf[k] = mkconf[k].dup }
    deps.each { |k| expand(conf[k]) }
    deps
  end
end

# CRuby の rbconfig.rb はこれを **top-level** に置く。bundler の rubygems_ext.rb
# が `CROSS_COMPILING || RUBY_PLATFORM` と裸で参照するので、無いと gem の解決が
# NameError で止まる (i18n のテストが全滅していた)。
CROSS_COMPILING = nil unless defined?(CROSS_COMPILING)
# --disable-gems (main.c): RbConfig / CROSS_COMPILING / MonitorMixin are not there until required (CRuby)
module Kernel
  private def __korb_hide_rbconfig
    Kernel.instance_variable_set(:@__korb_rbconfig, [RbConfig, CROSS_COMPILING])
    Object.__send__(:remove_const, :RbConfig)
    Object.__send__(:remove_const, :CROSS_COMPILING)
    Object.__send__(:remove_const, :MonitorMixin) if Object.autoload?(:MonitorMixin)
    nil
  end
  private def __korb_feature_rbconfig
    rc, cc = Kernel.instance_variable_get(:@__korb_rbconfig)
    return nil unless rc
    Kernel.remove_instance_variable(:@__korb_rbconfig)
    Object.const_set(:RbConfig, rc)
    Object.const_set(:CROSS_COMPILING, cc)
    nil
  end
end

# at_exit: register a block to run (in reverse order) when the program ends.  The
# C main loop drains $__at_exit after the top-level program returns.
$__at_exit = []
$__exit_trap = nil        # Signal.trap(:EXIT) handler; parked at the tail (runs first)
module Kernel
  # CRuby's rb_cmperr: the left operand is named by its class, the right one by
  # #inspect when it is an immediate or a Float.  `coercion` picks the Ruby 3.4
  # reason suffix (a refused numeric #coerce vs a nil <=>).
  def self.__cmperr(a, b, coercion: false)
    subject = case b
              when ::Float, ::Integer, ::Symbol then b.inspect
              else b.nil? || b.equal?(true) || b.equal?(false) ? b.inspect : b.class
              end
    raise ::ArgumentError, "comparison of #{a.class} with #{subject} failed: " \
                           "#{coercion ? 'coercion was not possible' : 'comparator returned nil'}"
  end

  # CRuby defines #tap in Ruby (internal:kernel), so it has a source_location and
  # its frame is labelled "Kernel#tap".  Keep it Ruby here for the same reason.
  def tap
    yield(self)
    self
  end

  # Ruby like #tap (CRuby: internal:kernel), so it has a source_location
  def then
    return __then_enum unless block_given?
    yield(self)
  end
  alias_method :yield_self, :then

  def at_exit(&block)
    raise ArgumentError, "called without a block" unless block
    raise Ractor::IsolationError, "can not call at_exit from non-main Ractors" if Thread.__current.instance_variable_get(:@__ractor)
    if $__exit_trap && $__at_exit.last.equal?($__exit_trap)
      $__at_exit.insert(-2, block)      # stay below the EXIT trap
    else
      $__at_exit << block
    end
    block
  end
  module_function :at_exit   # private Kernel#at_exit and public Kernel.at_exit, as in CRuby
  private def __end_block(pr)   # END { } (node_end_block), the first time it runs
    raise Ractor::IsolationError, "can not use END{} in non-main Ractors" if Thread.__current.instance_variable_get(:@__ractor)
    if $__exit_trap && $__at_exit.last.equal?($__exit_trap)
      $__at_exit.insert(-2, pr)         # below the EXIT trap, as at_exit
    else
      $__at_exit << pr
    end
    nil
  end
end

# #pretty_inspect / #pretty_print exist only once pp is loaded (CRuby); Kernel#pp
# below loads it on first use, and mspec requires it for its failure formatter.

module Kernel
  # pp(*objs) — CRuby's Kernel#pp autoloads the real pretty-printer on first use
  # and then re-dispatches to the definition lib/pp.rb installs over this one.
  def pp(*objs)
    require 'pp'
    pp(*objs)
  end
  private :pp
end

module Process
  # The wait(2) status word behind $?.  `@raw` is the value waitpid filled in.
  class Status
    class << self; alias_method :__new, :new; undef_method :new; end   # CRuby: Process::Status.new is undefined
    # Process::Status.wait(pid, flags = 0) — wait2 の Status だけを返す形。
    # CRuby と違い $? は変えない (呼び出し前の値を戻す)、子が居なければ
    # pid -1 の Status を返す。
    def self.wait(pid = -1, flags = 0)
      pid = pid.to_int if !pid.is_a?(Integer) && pid.respond_to?(:to_int)
      saved = $?
      begin
        _, st = Process.wait2(pid, flags)
        st
      rescue Errno::ECHILD
        Process.__mkstatus(-1, 0)
      ensure
        Process.send(:__set_last_status, saved)
      end
    end
    def initialize(pid, raw)
      @pid = pid
      @raw = raw
      freeze
    end

    def pid = @pid || 0
    def to_i = @raw || 0
    def to_s                                  # CRuby's pst_message
      s = +"pid #{pid}"
      sig_desc = ->(n) { (nm = Signal.signame(n)) ? "SIG#{nm} (signal #{n})" : "signal #{n}" }
      s << " stopped #{sig_desc.(stopsig)}" if stopped?
      s << " #{sig_desc.(termsig)}" if signaled?
      s << " exit #{exitstatus}" if exited?
      s << " (core dumped)" if coredump?
      s
    end
    def inspect = @raw.nil? ? "#<Process::Status: uninitialized>" : "#<Process::Status: #{to_s}>"
    def exited? = ((@raw || 0) & 0x7f) == 0
    def exitstatus = exited? ? (((@raw || 0) >> 8) & 0xff) : nil
    def signaled? = !stopped? && ((@raw || 0) & 0x7f) != 0
    def termsig = signaled? ? ((@raw || 0) & 0x7f) : nil
    def stopped? = ((@raw || 0) & 0xff) == 0x7f
    def stopsig = stopped? ? (((@raw || 0) >> 8) & 0xff) : nil
    def success? = exited? ? exitstatus == 0 : nil
    def coredump? = signaled? && ((@raw || 0) & 0x80) != 0
    def ==(other) = other.is_a?(Status) ? to_i == other.to_i : to_i == other
  end

  def self.__mkstatus(pid, raw) = Status.send(:__new, pid, raw)

  # The fork/exec primitives live on Object (builtins/process.c registers them
  # before this file is parsed); Process just names them.
  WNOHANG = 1
  WUNTRACED = 2
  def self.spawn(*a) = __spawn(*a)
  def self.exec(*a) = __exec(*a)
  def self.wait(*a) = __waitpid(*a)
  def self.wait2(*a) = __waitpid2(*a)
  singleton_class.alias_method :waitpid, :wait     # CRuby: the same method
  singleton_class.alias_method :waitpid2, :wait2
  def self.kill(*a) = __kill(*a)
  def self.getpgid(*a) = __getpgid(*a)
  def self.getpgrp = __getpgid(0)
  def self.last_status = $?
  def self.setpgid(pid, pgid) = __setpgid(__pid_arg(pid), __pid_arg(pgid))
  def self.setpgrp = (__setpgid(0, 0); 0)   # setpgid(0, 0), as CRuby
  def self.__pid_arg(v)          # #to_int で coerce (CRuby と同じ)
    __int_arg(v)
  end
  def self.setsid = __setsid
  # module functions in CRuby; the Kernel ones are private so an explicit
  # `Process.exit` would otherwise be a NoMethodError
  def self.exit(*a) = Kernel.exit(*a)
  def self.exit!(*a) = Kernel.exit!(*a)
  def self.abort(*a) = Kernel.abort(*a)
  def self.daemon(nochdir = false, noclose = false) = __daemon(nochdir, noclose)
end

module Signal
  # Signals are reaped at interpreter check points (builtins/process.c) and
  # delivered here on the main thread.  Trapping a signal blocks it; an
  # untrapped HUP/INT/QUIT/TERM/ALRM/USR1/USR2 is caught only while the
  # process sleeps (a CPU-bound loop still dies by it, so Ctrl-C stays prompt).
  @@handlers = {}

  # Ruby installs its own handlers for these, so a program may not trap them.
  RESERVED__ = %w[SEGV BUS ILL FPE VTALRM].freeze
  # A signal nobody has trapped yet reports the OS disposition; the ones the
  # interpreter itself arms report "DEFAULT" (CRuby arms SIGINT at startup).
  # CRuby arms these at startup (so an untrapped one reports "DEFAULT"); the rest
  # are left to the OS and report "SYSTEM_DEFAULT" until something traps them.
  ARMED__ = %w[ALRM CHLD CLD HUP INT QUIT TERM USR1 USR2 ABRT PIPE SYS].freeze

  # The signal argument: Integer / String / Symbol, or an object with #to_str.
  # Deliberately NOT #to_int — CRuby refuses that.  Returns the short name.
  def self.__signame_arg(sig)
    if sig.is_a?(Integer)
      nm = signame(sig)
      raise ArgumentError, "invalid signal number (#{sig})" if nm.nil?
      return nm
    end
    if sig.is_a?(String) || sig.is_a?(Symbol)
      nm = sig.to_s
    elsif sig.respond_to?(:to_str)
      nm = sig.to_str
      raise ArgumentError, "bad signal type #{sig.class}" unless nm.is_a?(String)
    else
      raise ArgumentError, "bad signal type #{sig.class}"
    end
    raise ArgumentError, "negative signal name: #{nm}" if nm.start_with?("-")
    short = nm.start_with?("SIG") ? nm[3..] : nm
    return short if short == "EXIT"
    raise ArgumentError, "unsupported signal 'SIG#{short}'" if list[short].nil?
    short
  end

  # The command argument, normalized to what #trap stores and hands back:
  # a callable, nil (ignore), or one of "DEFAULT" / "IGNORE" / "SYSTEM_DEFAULT".
  def self.__command_arg(command, blk)
    return blk if command.nil? && blk
    return nil if command.nil?
    if command.is_a?(Symbol) || command.is_a?(String)
      case command.to_s
      when "SIG_DFL", "DEFAULT"     then return "DEFAULT"
      when "SIG_IGN", "IGNORE", ""  then return "IGNORE"   # "" is ignore too (CRuby trap_handler)
      when "SYSTEM_DEFAULT"         then return "SYSTEM_DEFAULT"
      when "EXIT"                   then return "EXIT"
      end
      return command.to_s if command.is_a?(Symbol)        # an unknown name is kept (and handed back) as a String
    end
    command
  end

  # a String left by __command_arg that is not one of its special names: a command to eval (CRuby's rb_eval_cmd_kw)
  def self.__trap_cmd?(h) = h.is_a?(String) && !%w[DEFAULT IGNORE SYSTEM_DEFAULT EXIT].include?(h)
  private_class_method :__trap_cmd?

  def self.trap(sig, command = (no_command = true; nil), &blk)
    raise ArgumentError, "tried to create Proc object without a block" if no_command && blk.nil?
    raise ArgumentError, "signal name with null byte" if (sig.is_a?(String) || sig.is_a?(Symbol)) && sig.to_s.include?("\0")
    raise ArgumentError, "bad signal type Integer" if sig.is_a?(Integer) && (sig >= 2**62 || sig < -2**62)   # no Fixnum: CRuby reads it as a name
    short = __signame_arg(sig)
    raise ArgumentError, "can't trap reserved signal: SIG#{short}" if RESERVED__.include?(short)
    if short == "KILL" || short == "STOP"
      raise Errno::EINVAL, "SIG#{short}"                          # man 2 signal: not catchable
    end
    h = __command_arg(command, blk)
    prev = @@handlers.key?(short) ? @@handlers[short] : (ARMED__.include?(short) ? "DEFAULT" : "SYSTEM_DEFAULT")
    prev = nil if (short == "PIPE" || short == "SYS") && prev == "DEFAULT"   # Ruby's own no-op handlers (SIGPIPE, SIGSYS): reported as nil
    @@handlers[short] = h
    if short == "EXIT"
      # CRuby keeps the EXIT trap in a separate list that runs before every
      # at_exit block.  Here it is parked at the tail of $__at_exit (the drain
      # pops from the end) and Kernel#at_exit inserts underneath it.
      $__at_exit.pop if $__exit_trap && $__at_exit.last.equal?($__exit_trap)
      $__exit_trap = h.respond_to?(:call) ? h : (__trap_cmd?(h) ? proc { TOPLEVEL_BINDING.eval(h) } : nil)   # what it raises is reported after the rest (korb_drain_at_exit_x)
      $__at_exit << $__exit_trap if $__exit_trap
      return prev.respond_to?(:call) || __trap_cmd?(prev) ? prev : nil    # a Proc or a command String
    end
    n = list[short]
    if n && n > 0
      if h == "IGNORE"
        __signal_trap(n, "IGNORE")     # a blocked+ignored signal is discarded by the kernel
        __signal_block(n, false)
      elsif h == "SYSTEM_DEFAULT"
        __signal_trap(n, "SYSTEM_DEFAULT")   # hand it back to the OS (only SYSTEM_DEFAULT does: SIGPIPE kills)
        __signal_block(n, false)
      else                             # "DEFAULT" means *Ruby's* default: raise
                                       # SignalException/Interrupt at a check point
        __signal_trap(n, "DEFAULT")    # undo a previous SIG_IGN; blocked, so it just stays pending
        __signal_block(n, true)        # deliver it ourselves at the next check point
      end
    end
    prev
  end

  # Called from the interpreter with a signal number just reaped from the
  # pending set.  Runs the trap handler, or raises for the default disposition.
  def self.__deliver(signo)
    nm = signame(signo)
    # never trapped → Ruby's default disposition (raise), which is NOT the same
    # as trap(sig, nil), whose stored nil means "ignore"
    unless @@handlers.key?(nm)
      return __raise_default(signo)
    end
    case (h = @@handlers[nm])
    when "IGNORE", "SIG_IGN" then nil
    when "EXIT"              then exit(0)
    when nil                 then nil          # trap(sig, nil) → ignore
    when "DEFAULT", "SIG_DFL", "SYSTEM_DEFAULT"
      __raise_default(signo)
    else
      __trap_ctx(true)   # Mutex#lock refuses inside the handler (CRuby's trap context)
      begin
        if __trap_cmd?(h) then TOPLEVEL_BINDING.eval(h) else h.call(signo) end   # a non-callable handler is a NoMethodError at the point of use (CRuby)
      ensure
        __trap_ctx(false)
      end
    end
  end

  # The default disposition raises — unless Thread.handle_interrupt masks the
  # exception, which then waits in the thread's pending interrupts (CRuby 4.1).
  def self.__raise_default(signo)
    return nil if signo == Signal.list["CONT"] || signo == Signal.list["WINCH"] || signo == Signal.list["CHLD"]   # no Ruby handler: the OS default ignores them
    e = signo == Signal.list["INT"] ? Interrupt.new("") : SignalException.new(signo)
    raise e unless Thread.send(:__signal_defer, e)
    nil
  end
  private_class_method :__raise_default

  def self.signame(signo) = __signal_signame(signo)
  def self.__signo(sig) = sig.is_a?(Integer) ? sig : __signal_signo(sig)

  def self.list                                 # the names are the same frozen Strings every call (CRuby's fstrings)
    @__list ||= begin
      h = { "EXIT" => 0 }                       # CRuby's order: a historical alias right after its signal, POLL last
      (1..31).each do |n|
        next unless (nm = __signal_signame(n))
        h[-nm] = n
        h["IOT"] = n if nm == "ABRT"
        h["CLD"] = n if nm == "CHLD"
      end
      h["POLL"] = h["IO"] if h.key?("IO")
      h.freeze
    end
    @__list.dup
  end
  private_constant :RESERVED__, :ARMED__
end

# SignalException / Interrupt carry the signal they stand for.  Both classes are
# created on the C side; this gives them their #signo / #signm behaviour.
class SignalException < Exception
  def signo = @__signo
  def signm = @__signm

  def initialize(*args)
    raise ArgumentError, "wrong number of arguments (given 0, expected 1)" if args.empty?
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 1..2)" if args.size > 2
    sig, msg = args
    if sig.is_a?(Integer)
      nm = Signal.signame(sig)
      raise ArgumentError, "invalid signal number (#{sig})" if nm.nil?
      @__signo = sig
      @__signm = msg || "SIG#{nm}"
    elsif sig.is_a?(String) || sig.is_a?(Symbol)
      raise ArgumentError, "wrong number of arguments (given 2, expected 1)" unless msg.nil?
      nm = sig.to_s.sub(/\ASIG/, "")
      n = Signal.list[nm]
      raise ArgumentError, "unsupported signal 'SIG#{nm}'" if n.nil?
      @__signo = n
      @__signm = "SIG#{nm}"
    else
      raise ArgumentError, "bad signal type #{sig.class}"
    end
    super(@__signm)
  end

  def message = @__signm
  def to_s = @__signm
end

class Interrupt < SignalException
  def initialize(msg = nil)
    super(Signal.list["INT"], msg || "Interrupt")
  end
end

module Kernel
  # The default #respond_to_missing? — always false.  Defining it (rather than
  # leaving the name unbound) is what makes `Kernel.private_instance_methods`
  # list it and lets a mock replace it; the C fast paths skip a dispatch when the
  # definition they find is this one.
  def respond_to_missing?(name, include_private = false)
    false
  end
  private :respond_to_missing?

  # Ruby 4.x: the default #inspect asks this which ivars to show.  nil = all,
  # which is what the default answers; the C side only dispatches when the
  # definition it finds is NOT this one.
  def instance_variables_to_inspect = nil
  private :instance_variables_to_inspect

  def trap(*args, &blk)
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 1..2)" if args.empty? || args.size > 2
    Signal.trap(*args, &blk)
  end
  module_function :trap

  # test(cmd, file[, file2]) — the file predicates, spelled as a character.
  def test(*args)
    raise ArgumentError, "wrong number of arguments (given 0, expected 2..3)" if args.empty?
    cmd = args[0]
    ch = (cmd.is_a?(String) && cmd.getbyte(0)) || (Kernel.__num2int(cmd) & 0xff)   # NUM2CHR
    ch -= 256 if ch >= 128                                                         # a (signed) char
    n = ch > 0 && ch < 128 && ("bcdefgGkloOprRsSuwWxXzMAC".include?(ch.chr) ? 2 : "-=<>".include?(ch.chr) ? 3 : nil)
    unless n
      raise ArgumentError, "unknown command '#{"\\" if ch == 39 || ch == 92}#{ch.chr}'" if ch > 31 && ch < 127
      raise ArgumentError, "unknown command \"\\x%02X\"" % (ch & 0xffffffff)
    end
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected #{n})" if args.size != n   # test_check
    __process_test(cmd, File.path(args[1]), args[2] && File.path(args[2]))
  end
  module_function :test

  def select(*args) = IO.select(*args)
  module_function :select

  # Global-variable hooks.  The registry lives here; while it is non-empty the
  # assignment path calls __trace_var_fire after the store (korb_gvar_trace_fire).
  def trace_var(name, cmd = (omitted = true; nil), &blk)
    return untrace_var(name) if cmd.nil? && !omitted && blk.nil?          # an explicit nil command drops the hooks
    cmd ||= blk
    raise ArgumentError, "tried to create Proc object without a block" if cmd.nil?
    (($__traced_vars ||= {})[__gvar_entry(name.to_sym)] ||= []) << cmd
    __trace_var_on(true)
    nil
  end
  # Returns the removed commands (CRuby hands back the list it dropped).
  def untrace_var(name, cmd = nil)
    h = ($__traced_vars ||= {})
    k = __gvar_entry(name.to_sym)
    raise NameError.new("undefined global variable #{k}", k) unless h.key?(k) || global_variables.include?(k) || global_variables.include?(name.to_sym)   # an alias's own name is defined too
    list = (h[k] ||= [])                         # a once-traced name stays defined (CRuby), with no hooks
    if cmd
      return nil unless list.delete(cmd)
      r = [cmd]
    else
      r = list.dup
      list.clear
    end
    __trace_var_on(h.each_value.any? { |l| !l.empty? })
    r
  end
  # The newest hook runs first (CRuby); a String is evaluated at the top level.
  def __trace_var_fire(name, value)
    hooks = $__traced_vars && $__traced_vars[name]
    return unless hooks
    running = ($__trace_running ||= {})
    return if running[name]                      # an assignment inside the hook does not fire it again (CRuby)
    running[name] = true
    begin
      hooks.reverse_each { |cmd| cmd.is_a?(String) ? TOPLEVEL_BINDING.eval(cmd) : cmd.call(value) }
    ensure
      running.delete(name)
    end
    nil
  end
  module_function :trace_var, :untrace_var, :__trace_var_fire

  def syscall(num, *args) = __syscall(num, *args)
  # set_trace_func: a TracePoint over CRuby's RUBY_EVENT_ALL (no b-call / b-return), the proc called as
  # proc(event, file, line, id, binding, klass) with "c-call" style names; the first event is its own c-return
  def set_trace_func(pr)
    raise TypeError, "trace_func needs to be Proc" unless pr.nil? || pr.is_a?(Proc)
    old = TracePoint.__stf
    old&.first&.disable                          # before anything else runs under it
    TracePoint.__stf = nil
    loc = caller_locations(1, 1)&.first
    old[1].call("c-call", loc&.path, loc&.lineno || 0, :set_trace_func, nil, Kernel) if old   # the replaced one sees this call
    return nil unless pr
    tp = TracePoint.new(:line, :class, :end, :call, :return, :c_call, :c_return, :raise) do |t|
      pr.call(t.event.to_s.tr("_", "-"), t.path, t.lineno, t.method_id, t.binding, TracePoint.__stf_klass(t.defined_class))
    end
    TracePoint.__stf = [tp, pr]
    pr.call("c-return", loc&.path, loc&.lineno || 0, :set_trace_func, nil, Kernel)
    tp.enable
    pr
  end
  module_function :syscall, :set_trace_func

  # 実体は Object 側の C メソッドで、そちらが先に見つかる。ここに名前を置くのは
  # Kernel.private_instance_methods に並べるためと、Kernel.system の形で呼べるため。
  def system(*args, **opts, &blk); __system(*args, **opts, &blk); end
  def spawn(*args, **opts, &blk);  __spawn(*args, **opts, &blk);  end
  def exec(*args, **opts, &blk);   __exec(*args, **opts, &blk);   end
  module_function :system, :spawn, :exec
end

class Object
  # The Method object for a singleton method, or NameError when the method is
  # not defined on the singleton class itself.
  def singleton_method(name)
    sc = (__own_singleton__ rescue nil)   # never materializes one (a later NoMethodError would read "#<Foo:0x..>"); Integer / Float / Symbol have none: NameError below
    sym = if Symbol === name then name
          elsif String === name then name.to_sym
          else
            n = Kernel.__resp(name, :to_str, true) ? name.__send__(:to_str) : nil   # a #to_str answering nil / a non-String is "not a symbol nor a string"
            raise TypeError, "#{name.inspect} is not a symbol nor a string" unless n.is_a?(String)
            n.to_sym
          end
    # nil/true/false answer #singleton_class with NilClass/TrueClass/FalseClass,
    # which are ordinary classes -- so they never own a singleton method.  The own part
    # is checked on the tables first: #method would call respond_to_missing? / method_missing.
    if sc && sc.singleton_class?
      # The singleton class *and* the modules included/prepended into it count; the
      # inherited part of the chain does not -- including a module prepended to a
      # superclass's singleton, which comes before that class in the ancestors.
      sup = sc.superclass
      own = sup ? sc.ancestors - sup.ancestors : sc.ancestors
      if own.any? { |mod| mod.method_defined?(sym, false) || mod.private_method_defined?(sym, false) }
        m = begin
              method(sym)
            rescue NameError
              nil
            end
        return m if m && own.any? { |mod| mod.equal?(m.owner) && (mod.method_defined?(sym, false) || mod.private_method_defined?(sym, false)) }   # not a method_missing-made Method
      end
    end
    raise NameError.new("undefined singleton method '#{sym}' for '#{inspect}'", sym, receiver: self)
  end
end

# File / FileTest predicates on top of the __process_test character commands
# (the same primitive Kernel#test uses) and __mode_bits.
class File
  # A stat compares (and so ==) by mtime; CRuby mixes Comparable in for that.
  class Stat
    include Comparable

    # File::Stat.allocate: every reader is "uninitialized File::Stat" until #initialize fills it (CRuby's get_stat).
    # Only that object carries the guard: a module prepended to the class trips rspec's any_instance stubs.
    uninit = Module.new do
      (File::Stat.instance_methods(false) - %i[initialize initialize_copy inspect]).each do |m|
        define_method(m) do |*a, &b|
          raise TypeError, "uninitialized File::Stat" unless instance_variable_defined?(:@__mode)
          super(*a, &b)
        end
      end
    end
    define_singleton_method(:allocate) { super().extend(uninit) }

    def inspect
      return "#<File::Stat: uninitialized>" unless instance_variable_defined?(:@__mode)
      s = +"#<File::Stat dev=0x#{dev.to_s(16)}, ino=#{ino}, mode=0#{mode.to_s(8)}, nlink=#{nlink}"
      s << ", uid=#{uid}, gid=#{gid}, rdev=0x#{rdev.to_s(16)}, size=#{size}, blksize=#{blksize.inspect}"
      s << ", blocks=#{blocks.inspect}, atime=#{atime.inspect}, mtime=#{mtime.inspect}, ctime=#{ctime.inspect}"
      s << ">"
    end
  end

  class << self
    def ftype(path)
      path = File.path(path)
      m = __mode_bits(path, false)
      raise Errno::ENOENT.new(nil, nil), "No such file or directory @ rb_file_s_ftype - #{path}" if m.nil?
      mode = m[0]
      case mode & 0o170000
      when 0o140000 then "socket"
      when 0o120000 then "link"
      when 0o100000 then "file"
      when 0o060000 then "blockSpecial"
      when 0o040000 then "directory"
      when 0o020000 then "characterSpecial"
      when 0o010000 then "fifo"
      else "unknown"
      end
    end

    # rb_stat's rb_check_io: an object with #to_io must answer an IO, else "can't convert X into IO (X#to_io gives Y)"; nil = not IO-like (a path)
    private def __chk_io(o)
      return o if IO === o
      return nil if String === o || !Kernel.__resp(o, :to_io, true)
      r = o.to_io
      return nil if r.nil?
      raise TypeError, "can't convert #{Kernel.__cname(o)} into IO (#{Kernel.__cname(o)}#to_io gives #{Kernel.__cname(r)})" unless IO === r
      r
    end
    def empty?(path) = (io = __chk_io(path)) ? io.stat.zero? : __process_test("z".ord, File.path(path), nil)   # an IO is fstat'ed (CRuby)
    alias_method :zero?, :empty?      # CRuby: File.zero? IS File.empty?
    def identical?(a, b)
      ia = __chk_io(a); ib = __chk_io(b)    # rb_stat order: a, then b (a bad #to_io is a TypeError)
      if ia || ib                           # an open file is fstat'ed: it may have been renamed (Logger's shift)
        sa = ia ? ia.stat : File.stat(File.path(a))
        sb = ib ? ib.stat : File.stat(File.path(b))
        return sa.dev == sb.dev && sa.ino == sb.ino
      end
      __process_test("-".ord, File.path(a), File.path(b))
    rescue Errno::ENOENT, SystemCallError
      false
    end
    def pipe?(path)      = (io = __chk_io(path)) ? io.stat.pipe?     : __process_test("p".ord, File.path(path), nil)
    def socket?(path)    = (io = __chk_io(path)) ? io.stat.socket?   : __process_test("S".ord, File.path(path), nil)
    def blockdev?(path)  = (io = __chk_io(path)) ? io.stat.blockdev? : __process_test("b".ord, File.path(path), nil)
    def chardev?(path)   = (io = __chk_io(path)) ? io.stat.chardev?  : __process_test("c".ord, File.path(path), nil)
    def sticky?(path)    = (io = __chk_io(path)) ? io.stat.sticky?   : __process_test("k".ord, File.path(path), nil)
    def setuid?(path)    = (io = __chk_io(path)) ? io.stat.setuid?   : __process_test("u".ord, File.path(path), nil)
    def setgid?(path)    = (io = __chk_io(path)) ? io.stat.setgid?   : __process_test("g".ord, File.path(path), nil)
    def owned?(path)     = (io = __chk_io(path)) ? io.stat.owned?    : __process_test("o".ord, File.path(path), nil)
    # any of the process's groups (File::Stat#grpowned? knows the supplementary ones)
    def grpowned?(path)
      io = __chk_io(path)
      (io ? io.stat : File.stat(File.path(path))).grpowned?
    rescue SystemCallError
      false
    end
    # The _real? family uses real (not effective) ids; with no setuid in play
    # access(2) already answers with the real ids' rights on this runtime.
    def readable_real?(path)   = __process_test("r".ord, File.path(path), nil)
    def writable_real?(path)   = __process_test("w".ord, File.path(path), nil)
    def executable_real?(path) = __process_test("x".ord, File.path(path), nil)

    def world_readable?(path)
      io = __chk_io(path)
      m = io ? [io.stat.mode] : __mode_bits(File.path(path), true)
      (m && (m[0] & 0o004) != 0) ? (m[0] & 0o777) : nil
    end
    def world_writable?(path)
      io = __chk_io(path)
      m = io ? [io.stat.mode] : __mode_bits(File.path(path), true)
      (m && (m[0] & 0o002) != 0) ? (m[0] & 0o777) : nil
    end

    # a Time as [sec, nsec]: a Float loses the nanoseconds (overcommit restores mtimes and compares them)
    def utime(atime, mtime, *paths)
      __utime(__utime_t(atime), __utime_t(mtime), true, *paths)
    end
    def lutime(atime, mtime, *paths)
      __utime(__utime_t(atime), __utime_t(mtime), false, *paths)
    end
    private def __utime_t(t) = t.is_a?(Time) ? [t.to_i, t.nsec] : (t.is_a?(Rational) ? t.to_f : t)   # others reach the C check (a String is a TypeError, a Bignum a RangeError)
  end

  # Instance-side chown/chmod go through the path (koruby IOs keep their path).
  def chown(owner, group)
    File.chown(owner, group, path)
    0
  end
  def chmod(mode)
    File.chmod(mode, path)
    0
  end
end

module FileTest
  %i[empty? identical? pipe? socket? blockdev? chardev? sticky? setuid? setgid?
     owned? grpowned? readable_real? writable_real? executable_real?
     world_readable? world_writable?].each do |m|
    define_method(m) { |*a| File.send(m, *a) }
    module_function m
  end
  alias_method :zero?, :empty?                       # CRuby: the same method
  module_function :zero?
end

# Dir conveniences on top of the C primitives (entries/children/chdir/…).
class Dir
  include Enumerable            # CRuby: Dir is Enumerable over #each
  def self.home(user = nil)
    unless nil.equal?(user) || String === user
      raise TypeError, "no implicit conversion of #{user.equal?(true) ? 'true' : user.equal?(false) ? 'false' : Kernel.__cls(user)} into String" unless Kernel.__resp(user, :to_str)
      user = user.to_str
    end
    raise ArgumentError, "string contains null byte" if user&.include?("\0")
    # a fresh, unfrozen String (ENV[] may hand back a frozen one)
    if user.nil? || user == ""
      h = ENV["HOME"]
      return h.nil? ? __passwd_home(nil) : (+h.dup)
    end
    # /etc/passwd lookup, the portable-enough way.
    File.foreach("/etc/passwd") do |line|
      f = line.split(":")
      return f[5] if f[0] == user
    end rescue nil
    raise ArgumentError, "user #{user} doesn't exist"
  end

  # Ruby 4.1: #children paired with each entry's File.ftype.  The lstat path is
  # built from BINARY copies so a non-UTF-8 entry name still joins cleanly.
  def self.scan(path, **opts, &blk)
    dir = File.path(path)
    pairs = children(dir, **opts).map { |n| [n, __entry_type(dir, n)] }
    return pairs unless blk
    pairs.each { |n, t| blk.call(n, t) }
    nil
  end

  def self.__entry_type(dir, name)
    File.ftype(File.join(dir.b, name.b)).to_sym
  rescue SystemCallError                  # vanished between readdir and lstat
    :unknown
  end

  def scan(&blk)
    dir = path
    return children.map { |n| [n, Dir.__entry_type(dir, n)] } unless blk
    __each_raw { |n| blk.call(n, Dir.__entry_type(dir, n)) unless n == "." || n == ".." }   # a close in the block: IOError
    nil
  end

  # Dir.chdir with no argument goes to $HOME (or $LOGDIR).  CRuby's chdir_lock: while a block form runs, another
  # thread's chdir is a RuntimeError and this thread's plain one only warns (naming where the block began).
  def self.chdir(path = (no_arg = true; nil), &blk)
    if no_arg
      path = ENV["HOME"] || ENV["LOGDIR"]
      raise ArgumentError, "HOME/LOGDIR not set" unless path
    end
    __chdir_guard(!blk.nil?)
    return __chdir(path) unless blk
    __chdir_enter(caller_locations(1, 1)&.first)   # the block goes straight to C: no prelude block frames in a backtrace
    begin
      __chdir(path, &blk)
    ensure
      __chdir_leave
    end
  end

  def self.__chdir_guard(block_given)
    lk = @__chdir_lock
    return unless lk && lk[1] > 0
    raise RuntimeError, "conflicting chdir during another chdir block" unless lk[0].equal?(Thread.__current)
    return if block_given
    note = lk[2] ? "\n#{lk[2].path}:#{lk[2].lineno}: note: previous chdir was here" : ""
    warn("conflicting chdir during another chdir block#{note}", uplevel: 0)   # prelude frames do not count
  end

  def self.__chdir_enter(loc)
    lk = (@__chdir_lock ||= [nil, 0, nil])
    if lk[1] == 0
      lk[0] = Thread.__current
      lk[2] = loc
    end
    lk[1] += 1
  end
  def self.__chdir_leave
    lk = @__chdir_lock
    lk[1] -= 1
    lk[0] = lk[2] = nil if lk[1] == 0
  end
  private_class_method :__chdir_guard, :__chdir_enter, :__chdir_leave

  # `encoding:` only names the encoding of the returned strings, so it is
  # accepted and forwarded rather than being an arity error.
  def self.foreach(path, **opts, &blk)
    return to_enum(:foreach, path, **opts) unless blk
    entries(path, **opts).each(&blk)
    nil
  end

  def self.each_child(path, **opts, &blk)
    return to_enum(:each_child, path, **opts) unless blk
    children(path, **opts).each(&blk)
    nil
  end

  # a path that is not a directory is simply "not empty" (CRuby returns false
  # rather than raising ENOTDIR)
  def self.empty?(path)
    p = File.path(path)
    raise Errno::ENOENT.new(nil, nil), "No such file or directory @ rb_dir_s_empty_p - #{p}" unless File.exist?(p)
    return false unless File.directory?(p)
    children(p).empty?
  end

  # the current user's home from the password database, used when HOME is unset
  def self.__passwd_home(user)
    name = user || (Etc.getlogin rescue nil)
    File.foreach("/etc/passwd") do |line|
      f = line.split(":")
      return f[5] if name ? f[0] == name : f[2].to_i == Process.uid
    end rescue nil
    raise ArgumentError, "couldn't find HOME environment -- expanding `~'"
  end

  def each_child(&blk)
    return to_enum(:each_child) unless blk
    __each_raw { |n| blk.call(n) unless n == "." || n == ".." }   # a close in the block: IOError
    self
  end

  alias_method :__each_raw, :each
  private :__each_raw
  def each(&blk)
    return to_enum(:each) { nil } unless blk
    __each_raw(&blk)
  end

  # CRuby 3.3+: Dir#chdir — change into this directory by its descriptor; the
  # block form returns to where it was even if that path no longer exists.
  def chdir(&blk)
    Dir.send(:__chdir_guard, !blk.nil?)
    return Dir.fchdir(fileno) unless blk
    Dir.send(:__chdir_enter, caller_locations(1, 1)&.first)
    begin
      Dir.fchdir(fileno, &blk)
    ensure
      Dir.send(:__chdir_leave)
    end
  end

  # dirfd(3) equivalent: an fd opened on the directory, created lazily and
  # owned by this Dir (closed with GC; koruby Dir has no explicit close of it).
  def fileno
    raise IOError, "closed directory" if @__dir_closed
    @__dir_fd ||= IO.sysopen(path, File::RDONLY)
  end

  # Dir.for_fd(fd): the directory an open descriptor names; the Dir owns that fd from now on
  def self.for_fd(fd)
    fd = Kernel.__num2int(fd)
    target = begin
      File.readlink("/proc/self/fd/#{fd}")
    rescue SystemCallError
      raise Errno::EBADF, "fdopendir"
    end
    raise Errno::ENOTDIR, "fdopendir" unless File.directory?(target)
    dir = open(target)
    dir.instance_variable_set(:@__dir_fd, fd)
    dir
  end
end

module Process
  # groups/waitall などの薄い実装 (koruby は setgroups 系を持たないので
  # 取得のみ、変更は空実装)。
  def self.groups; __getgroups; end
  def self.groups=(v); __setgroups(v); end
  def self.maxgroups; @__maxgroups || 65536; end
  def self.maxgroups=(v)
    n = Kernel.__num2int(v)
    raise ArgumentError, "maxgroups #{n} should be positive" if n <= 0
    @__maxgroups = n
    v
  end
  def self.initgroups(user, group)
    u = user.is_a?(::String) ? user : (::String.try_convert(user) || raise(::TypeError, "no implicit conversion of #{user.nil? ? 'nil' : user == true ? 'true' : user == false ? 'false' : user.class} into String"))
    if group.is_a?(::Integer)   # NUM2GIDT: the range checks and their wording (rb_num2ulong, then the 32-bit check)
      raise ::RangeError, "bignum too big to convert into 'unsigned long'" if group >= (1 << 64) || group <= -(1 << 64)
      raise ::RangeError, "bignum out of range of unsigned long" if group < -(1 << 63)
      raise ::RangeError, "integer #{group} too big to convert to 'unsigned int'" if group > 0xFFFFFFFF
      raise ::RangeError, "integer #{group} too small to convert to 'unsigned int'" if group < -(1 << 31)
    end
    __initgroups(u, group.is_a?(::String) ? __gid_arg(group) : group)
  end
  def self.setproctitle(title) = __setproctitle(title.is_a?(String) ? title : String.try_convert(title) || raise(TypeError, "no implicit conversion of #{Kernel.__cname(title)} into String"))
  def self.getsid(pid = 0); __getsid(pid.nil? ? 0 : pid); end
  def self.warmup; true; end
  # waitall — 全子プロセスを回収して [[pid, status], ...] を返す
  def self.waitall
    res = []
    loop do
      begin
        pid, st = Process.wait2
      rescue Errno::ECHILD
        break
      end
      break if pid.nil?
      res << [pid, st]
    end
    res
  end
end

class Exception
  alias_method :respond_to_missing?, :respond_to_missing?
  private :respond_to_missing?
end

class Struct
  alias_method :initialize_copy, :initialize_copy
  private :initialize_copy
end

class Regexp
  alias_method :initialize_copy, :initialize_copy
  private :initialize_copy

  TimeoutError = Class.new(RegexpError)   # a match past Regexp.timeout / Regexp.new(timeout:)
  # Regexp.linear_time? — CRuby は「位置と状態のメモ化で線形時間にできるか」を
  # 答える。メモ化で潰せないのは後方参照 (\1 / \k<n>) と subexpression call
  # (\g<n>) だけで、先読み・後読みは linear。
  # 注意: astrogre はメモ化を持たないバックトラック式なので、koruby が true を
  # 返しても実際の実行が線形とは限らない。CRuby と同じ答えを返す互換のための
  # 述語であって、この実装の保証ではない。
  def self.linear_time?(re, opts = nil)
    if Regexp === re
      warn "warning: flags ignored" if opts && !$VERBOSE.nil?
      src = re.source
    elsif String === re
      src = re
    elsif !nil.equal?(re) && !re.equal?(true) && !re.equal?(false) && Kernel.__resp(re, :to_str)
      src = re.to_str
    else
      raise TypeError, "no implicit conversion of #{Kernel.__cname(re)} into String"   # StringValue (CRuby)
    end
    return false if src.match?(/\\[0-9]|\\k<|\\g<|\(\?~/)
    !__lookahead_captures?(src)
  end
  # A capturing group inside a lookahead (?= / (?! defeats the memoization;
  # inside a lookbehind it does not (what CRuby 4.1 answers).
  def self.__lookahead_captures?(src)
    stack = []   # one entry per open group: true when it is (or is inside) a lookahead
    i = 0
    while i < src.size
      ch = src[i]
      if ch == "\\"
        i += 2; next
      elsif ch == "["                       # skip a character class (nested [ ] and escapes)
        depth = 1; i += 1
        while i < src.size && depth > 0
          if src[i] == "\\" then i += 1
          elsif src[i] == "[" then depth += 1
          elsif src[i] == "]" then depth -= 1
          end
          i += 1
        end
        next
      elsif ch == "("
        inside = stack.last || false
        rest = src[i + 1, 3] || ""
        if rest.start_with?("?=", "?!")
          stack << true
        elsif rest.start_with?("?<=", "?<!")
          stack << false                     # a lookbehind resets it
        elsif rest.start_with?("?")
          return true if inside && (rest.start_with?("?<") || rest.start_with?("?'"))   # named capture
          stack << inside
        else
          return true if inside                # plain capturing group
          stack << inside
        end
      elsif ch == ")"
        stack.pop
      end
      i += 1
    end
    false
  end
  private_class_method :__lookahead_captures?
  def self.timeout; @__timeout; end
  def self.timeout=(sec)
    if nil.equal?(sec)
      @__timeout = nil
    else
      case sec when String, Symbol, true, false   # NUM2DBL
        raise TypeError, "no implicit conversion of #{Kernel.__cname(sec)} into Float"
      end
      f = Float(sec)
      raise ArgumentError, "invalid timeout: #{sec}" if f.nan? || f <= 0
      @__timeout = __timeout_norm(f)   # the uint64 nanoseconds CRuby keeps: clamped, or none when below 1 ns
    end
    __set_timeout(@__timeout)
    sec
  end
  def self.try_convert(obj)
    return obj if Regexp === obj
    return nil unless Kernel.__resp(obj, :to_regexp)
    r = obj.to_regexp
    raise TypeError, "can't convert #{Kernel.__cname(obj)} into Regexp (#{Kernel.__cname(obj)}#to_regexp gives #{Kernel.__cname(r)})" unless r.is_a?(Regexp) || r.nil?
    r
  end
end

class Thread
  # the scheduler slot, read and written without a method a program may have renamed (TRICK 2025 12 swaps every name)
  def __fiber_sched = @__fiber_scheduler
  def __fiber_sched_set(s) = (@__fiber_scheduler = s)
end

class Fiber
  alias_method :inspect, :to_s

  # the current fiber's stack (with this frame, as a cfunc's); another fiber's is not observable here, so [] (CRuby: [] too for an unstarted or finished one)
  def backtrace(start = nil, len = nil)
    alive?   # FiberError "uninitialized fiber" for a dup / clone / allocate
    unless equal?(Fiber.current)
      __bt_check(start, len)
      return []
    end
    start ? (len ? caller(start, len) : caller(start)) : caller(0)
  end
  def backtrace_locations(start = nil, len = nil)
    alive?
    unless equal?(Fiber.current)
      __bt_check(start, len)
      return []
    end
    start ? (len ? caller_locations(start, len) : caller_locations(start)) : caller_locations(0)
  end
  # the argument errors CRuby gives even where the frames cannot be read
  private def __bt_check(start, len)
    return if start.is_a?(Range) && len.nil?
    s = Kernel.__num2long(start) unless start.nil?
    raise ArgumentError, "negative level (#{s})" if s && s < 0
    l = Kernel.__num2long(len) unless len.nil?
    raise ArgumentError, "negative size (#{l})" if l && l < 0
  end
  # The Fiber scheduler is per thread (CRuby).  Kernel#sleep and the backtick's pipe
  # read in a non-blocking fiber go through it; Mutex / Queue / IO in general do not yet.
  def self.scheduler = Thread.__current.__fiber_sched
  # nil in a blocking fiber (the root, or Fiber.new(blocking: true))
  def self.current_scheduler = blocking? ? nil : scheduler
  def self.__set_scheduler(sched)
    th = Thread.__current
    old = th.__fiber_sched
    if old                                 # the previous one runs to completion first
      begin
        __scheduler_close(old)
      ensure
        th.__fiber_sched_set(nil)
      end
    end
    th.__fiber_sched_set(sched)
  end
  private_class_method :__set_scheduler
  # #scheduler_close first: a legacy #close may itself call set_scheduler(nil)
  def self.__scheduler_close(s)
    if s.respond_to?(:scheduler_close, true) then s.__send__(:scheduler_close)
    elsif s.respond_to?(:close, true) then s.__send__(:close)
    end
  end
  def self.__thread_end
    set_scheduler(nil) if scheduler
  end
  def self.schedule(*args, **kw, &blk)
    s = scheduler                          # the thread's, even from a blocking fiber
    raise RuntimeError, "No scheduler is available!" if s.nil?
    s.fiber(*args, **kw, &blk)
  end
end

module Kernel
  # `cmd` in a non-blocking fiber: read the pipe through scheduler.io_wait so other
  # fibers run meanwhile (C's #` sends here only when a scheduler is set)
  private def __sched_backtick(sched, cmd)
    cmd = cmd.to_str
    r, w = IO.pipe
    begin
      pid = Process.spawn(cmd, out: w)
    ensure
      w.close
    end
    out = +""
    begin
      loop do
        chunk = r.read_nonblock(65536, exception: false)
        case chunk
        when :wait_readable then sched.io_wait(r, IO::READABLE, nil)
        when nil then break
        else out << chunk
        end
      end
    ensure
      r.close
      Process.wait(pid)
    end
    out.force_encoding(Encoding.default_external)
  end
end

class Regexp
  # fixed_encoding? — /u /e /s のような encoding 指定が付いているか、あるいは
  # パターン自体が 7bit ASCII に収まらない (非 ASCII バイト・\xNN >= 0x80 の
  # エスケープ・ASCII 非互換の source encoding) 場合。CRuby はこの場合も
  # エンコーディングを固定する。
  def fixed_encoding?
    src = __source_raw                    # #source asks #encoding, which asks here
    return false if src.nil?              # Regexp.allocate: no pattern yet (CRuby answers false)
    return true if (options & Regexp::FIXEDENCODING) != 0
    return false if (options & Regexp::NOENCODING) != 0
    return true unless src.encoding.ascii_compatible?
    return true if __utf8_escape?(src)    # \u{8768} pins the pattern to UTF-8
    return true unless src.ascii_only?
    return false if src.encoding == Encoding::US_ASCII   # a US-ASCII pattern's \xA4 escapes stay unpinned: each target encoding reads them (CRuby)
    src.gsub("\\\\", "").scan(/\\x([0-9a-fA-F]{1,2})/).any? { |h| h[0].to_i(16) > 0x7f }   # `\\\\x` is not an escape
  end

  # Regexp.new/.compile build the object outright, so #initialize only ever runs
  # as `super` from a Regexp subclass's own #initialize — on the uninitialized
  # payload .new handed it.  Anything else is CRuby's "already initialized".
  def initialize(*args)
    raise FrozenError.new("can't modify frozen Regexp: #{inspect}", receiver: self) if frozen?
    __init_pattern(*args)
  end
  private :initialize
end

# RubyVM: koruby has no YJIT / ZJIT, but CRuby code asks about them without a
# defined? guard (csv's test_general: `RubyVM.const_defined?("YJIT")`).  Only the
# predicates exist.  AbstractSyntaxTree is CRuby's prism-mode face: .of refuses
# (as CRuby does for prism-compiled code), .parse has no parse.y to give.
class RubyVM   # a Class in CRuby (`RubyVM.new` is undefined)
  class << self
    undef_method :new
  end
  # CRuby's VM counters.  koruby has no constant caches or shapes to count: the keys are CRuby's, every value 0.
  STAT_KEYS__ = %i[constant_cache_invalidations constant_cache_misses global_cvar_state next_shape_id shape_cache_size].freeze
  def self.stat(arg = nil)
    case arg
    when nil then STAT_KEYS__.to_h { [_1, 0] }
    when Hash then STAT_KEYS__.each { arg[_1] = 0 }; arg
    when Symbol
      raise ArgumentError, "unknown key: #{arg}" unless STAT_KEYS__.include?(arg)
      0
    else raise TypeError, "non-hash or symbol given"
    end
  end
  # eval keeps its source while set (Thread::Backtrace::Location#source_range reads it)
  def self.keep_script_lines = __keep_script_lines
  def self.keep_script_lines=(v)
    __keep_script_lines(v)
  end

  module AbstractSyntaxTree
    class Node; end   # never made: pp reopens it when AbstractSyntaxTree is defined
    def self.of(_body, keep_script_lines: false, error_tolerant: false, keep_tokens: false)
      raise RuntimeError, "cannot get AST for ISEQ compiled by prism"
    end
    # A source with a syntax error raises its SyntaxError first, as CRuby's parse does (test_parse checks the messages).
    def self.parse(src, error_tolerant: false, **)
      RubyVM::InstructionSequence.compile(src) if src.is_a?(String) && !error_tolerant
      raise(NotImplementedError, "RubyVM::AbstractSyntaxTree.parse: koruby has no parse.y AST (use Prism)")
    end
    def self.parse_file(path, error_tolerant: false, **)
      RubyVM::InstructionSequence.compile_file(path) if !error_tolerant && File.file?(path.to_s)
      raise(NotImplementedError, "RubyVM::AbstractSyntaxTree.parse_file: koruby has no parse.y AST (use Prism)")
    end
    # CRuby keeps the node id of every backtrace position; koruby's backtrace has the
    # line only, so error_highlight's id is found again in the file with Prism: the
    # call / constant on that line named like the exception (NameError), else the only
    # call there.  nil when that does not single one out (no highlight, never a wrong one).
    def self.node_id_for_backtrace_location(loc)
      path = loc.absolute_path
      return nil unless path && File.file?(path)
      line = loc.lineno
      exc = loc.instance_variable_get(:@__exc)
      name = exc.name if exc.is_a?(NameError)
      on_line = []
      stack = [Ruby::Prism.parse_file(path).value]
      until stack.empty?
        n = stack.pop
        next unless n.location.start_line <= line && line <= n.location.end_line
        on_line << n if n.location.start_line == line
        stack.concat(n.compact_child_nodes)
      end
      picks = on_line.select { |n| n.is_a?(Ruby::Prism::CallNode) || (name && n.class.name.include?("Constant")) }
      picks = picks.select { |n| n.respond_to?(:name) && n.name == name } if name
      # a call whose BLOCK holds another candidate is not the one that failed (`t { 1 + nil }`);
      # one nested in the ARGUMENTS stays ambiguous
      if picks.size > 1
        picks = picks.reject do |c|
          blk = c.is_a?(Ruby::Prism::CallNode) && c.block
          blk && picks.any? { |o| !o.equal?(c) && blk.location.start_offset <= o.location.start_offset && o.location.end_offset <= blk.location.end_offset }
        end
      end
      if picks.empty?                     # the callee's own line (ArgumentError): its def
        m = loc.base_label.to_s.sub(/\A.*[#.]/, "")
        picks = on_line.select { |n| n.is_a?(Ruby::Prism::DefNode) && n.name.to_s == m }
      end
      picks.size == 1 ? picks[0].node_id : nil
    end
  end

  # Only compile-as-syntax-check and #eval (state_machines validates eval strings
  # with it because RUBY_ENGINE is "ruby").  No binary form: to_binary /
  # load_from_binary stay undefined so bootsnap-style probes keep their fallback.
  class InstructionSequence
    def self.compile(source, file = "<compiled>".encode("US-ASCII"), path = nil, line = 1, options = nil, **kw)
      src = source.respond_to?(:to_io) ? source.to_io.read : source.to_str
      __check_syntax(src, file, line)
      opts = options.is_a?(Hash) ? options.merge(kw) : kw
      if opts.key?(:frozen_string_literal)          # as the magic comment would, one line above the source
        src = "# frozen_string_literal: #{opts[:frozen_string_literal] ? true : false}\n#{src}"
        line -= 1
      end
      i = new_iseq__(src, file, path || file, line)
      dbg = opts.fetch(:debug_frozen_string_literal) { (@compile_option__ || COMPILE_OPTION_DEFAULT__)[:debug_frozen_string_literal] }
      i.instance_variable_set(:@debug_fsl, true) if dbg
      i
    end
    def self.new(...) = compile(...)
    # CRuby's compiler knobs.  koruby has no bytecode compiler, so they are only remembered (tests save and restore them).
    COMPILE_OPTION_KEYS__ = %i[inline_const_cache peephole_optimization tailcall_optimization specialized_instruction
                               operands_unification instructions_unification debug_frozen_string_literal coverage_enabled].freeze
    COMPILE_OPTION_DEFAULT__ = { inline_const_cache: true, peephole_optimization: true, tailcall_optimization: false,
                                 specialized_instruction: true, operands_unification: true, instructions_unification: false,
                                 debug_frozen_string_literal: false, coverage_enabled: true, debug_level: 0, frozen_string_literal: nil }.freeze
    def self.compile_option = (@compile_option__ ||= COMPILE_OPTION_DEFAULT__.dup).dup
    def self.compile_option=(opt)
      cur = (@compile_option__ ||= COMPILE_OPTION_DEFAULT__.dup)
      case opt
      when Hash then opt.each { |k, v| cur[k.to_sym] = v if cur.key?(k.to_sym) }
      when true, false then COMPILE_OPTION_KEYS__.each { |k| cur[k] = opt }
      when nil then @compile_option__ = COMPILE_OPTION_DEFAULT__.dup
      else raise TypeError, "Compile option must be Hash/true/false/nil"
      end
      opt
    end
    def self.compile_file(path, _options = nil)
      compile(File.read(path), path, File.expand_path(path), 1)
    end
    # A Proc's / Method's body: no bytecode, only where it was written (ActiveSupport's assertion messages read
    # to_a[4][:code_location] and absolute_path); nil for a C method, as CRuby
    def self.of(body)
      return nil unless body.is_a?(Proc) || body.is_a?(Method) || body.is_a?(UnboundMethod)
      r = body.source_range
      return nil unless r
      i = allocate
      i.instance_variable_set(:@file, r.path); i.instance_variable_set(:@path, r.absolute_path); i.instance_variable_set(:@line, r.start_line)
      i.instance_variable_set(:@code_location, [r.start_line, r.start_column, r.end_line, r.end_column])
      kind, kept, = __source_record(r.path, nil)
      i.instance_variable_set(:@script_src, kept) if kind == 1 && kept   # an eval parsed under keep_script_lines
      i
    end
    def script_lines
      return nil unless @script_src
      l = @script_src.lines
      l << "" if @script_src.end_with?("\n")
      l
    end
    # A BEGIN that throws runs before anything else.  It goes after the leading comment lines, which keep their magic
    # comments (`# vim: set fileencoding=euc-jp` must stay on the first line); counting from line - 1 keeps the code's lines.
    def self.__check_syntax(src, file, line)
      b = src.b
      head = b[/\A(?:\xEF\xBB\xBF)?(?:[ \t]*(?:#[^\n]*)?\n)*/n].bytesize
      code = (b.byteslice(0, head) + "BEGIN{throw :__korb_iseq_syntax_ok}\n" + b.byteslice(head..)).force_encoding(src.encoding)
      catch(:__korb_iseq_syntax_ok) { __fresh_binding.eval(code, file, line - 1) }
    end
    def self.__fresh_binding = binding
    def self.new_iseq__(src, file, path, line)
      i = allocate
      i.instance_variable_set(:@src, src); i.instance_variable_set(:@file, file)
      i.instance_variable_set(:@path, path); i.instance_variable_set(:@line, line)
      i.instance_variable_set(:@script_src, src) if RubyVM.keep_script_lines
      i
    end
    private_class_method :__check_syntax, :__fresh_binding, :new_iseq__

    def eval
      return TOPLEVEL_BINDING.eval(@src, @path, @line) unless @debug_fsl
      old = __parse_debug_fsl(true)                 # the literals remember where they were made
      begin
        TOPLEVEL_BINDING.eval(@src, @path, @line)
      ensure
        __parse_debug_fsl(old)
      end
    end
    def path = @file
    def absolute_path = @path
    def label = "<compiled>"
    def base_label = "<compiled>"
    def first_lineno = @line
    def inspect = "<RubyVM::InstructionSequence:#{label}@#{@file}:#{@line}>"
    # CRuby's SimpleDataFormat header only (no bytecode): ActionView reads misc[:parser]
    def to_a
      misc = { arg_size: 0, local_size: 0, stack_max: 1, parser: :prism }
      misc[:code_location] = @code_location if @code_location
      ["YARVInstructionSequence/SimpleDataFormat", 4, 1, 1, misc,
       label, @file, @path, @line, :top, [], {}, [], __literal_insns]
    end
    # A body's static Regexp literals, as the putobject instructions CRuby's list has for them (no bytecode here)
    private def __literal_insns
      return [] unless @code_location && @file
      require "koruby/backtrace_node"
      # the file itself first: a class_eval(str, __FILE__) under the same name is the newest record for it
      src, first = @path && File.file?(@path) ? [File.binread(@path), 1] : (Koruby::BacktraceNode.source_of(@file, @path) rescue nil)
      return [] unless src
      sl, sc, el, ec = @code_location
      lines = src.lines
      return [] if sl - first < 0 || el - first >= lines.size
      body = lines[(sl - first)..(el - first)]
      body[-1] = body[-1].byteslice(0, ec)
      body[0] = body[0].byteslice(sc..)
      insns = []
      stack = [Ruby::Prism.parse(body.join).value]
      while (n = stack.pop)
        if n.is_a?(Ruby::Prism::RegularExpressionNode)
          re = (Kernel.eval(n.slice) rescue nil)
          insns << [:putobject, re] if re
        end
        stack.concat(n.compact_child_nodes.reverse)
      end
      insns
    rescue StandardError, SyntaxError
      []
    end
  end
  module YJIT
    def self.enabled? = false
    def self.stats_enabled? = false
    def self.log_enabled? = false
    def self.trace_exit_locations_enabled? = false
  end
  module ZJIT
    def self.enabled? = false
    def self.stats_enabled? = false
    def self.trace_exit_locations_enabled? = false
  end
end

# Ruby 3.5+: RUBY_* 定数の Module 名前空間ミラー。
module Ruby
  autoload :Prism, "ruby/prism"   # the parser that parsed the running program (CRuby's prism_init.c)
  VERSION        = RUBY_VERSION
  PATCHLEVEL     = RUBY_PATCHLEVEL
  COPYRIGHT      = RUBY_COPYRIGHT
  DESCRIPTION    = RUBY_DESCRIPTION
  ENGINE         = RUBY_ENGINE
  ENGINE_VERSION = RUBY_ENGINE_VERSION
  PLATFORM       = RUBY_PLATFORM
  RELEASE_DATE   = RUBY_RELEASE_DATE
  REVISION       = RUBY_REVISION

  # Ruby 4.1: the source extent of a method, block or lambda.  Lines are 1-based
  # and columns are 0-based BYTE offsets into their line; end_column is exclusive.
  # Built only by #source_range, so there is no public constructor (as in CRuby).
  class SourceRange
    attr_reader :path, :absolute_path, :start_line, :start_column, :end_line, :end_column

    class << self
      # Instances come only from #source_range, so CRuby leaves this class with
      # neither a constructor nor an allocator.  __alloc keeps the real one.
      alias_method :__alloc, :allocate
      private :__alloc

      # CRuby undefines the constructor and leaves #allocate raising.  koruby's
      # undef_method does not reach an inherited `new`, so shadow it instead —
      # same exception, but it stays visible in .methods.
      def new(*) = raise(NoMethodError, "undefined method 'new' for class Ruby::SourceRange")
      def allocate = raise(TypeError, "allocator undefined for Ruby::SourceRange")

      # info = [path, start_line, start_column, end_line, end_column], or nil.
      def __build(info)
        return nil unless info
        r = __alloc
        r.__send__(:__init, info)
        r
      end
      private :__build
    end

    def inspect
      "#<Ruby::SourceRange #{@absolute_path || @path}:(#{@start_line},#{@start_column})-(#{@end_line},#{@end_column})>"
    end

    private def __init(info)
      @path = info[0]
      # nil for a name no file was ever read under (an eval filename, -e), which
      # is the same rule Thread::Backtrace::Location#absolute_path follows.
      @absolute_path =
        if info.size > 5 || @path.empty? || @path.start_with?('<') || @path == '-e'   # [5]: given (an eval's is nil)
          info[5]
        else
          __source_abs_path(@path)
        end
      @start_line   = info[1]
      @start_column = info[2]
      @end_line     = info[3]
      @end_column   = info[4]
    end
  end
end

# Random::Formatter is a core module in CRuby (random.c): rand / random_number on
# top of the receiver's #bytes, included and extended by Random.  The vendored
# lib/random/formatter.rb reopens it and adds hex / alphanumeric / uuid.
class Random
  module Formatter
    def random_number(n = 0)
      if Random === self || (Class === self && self <= Random)
        n = Random.__rn_conv(n)
        return Random.__rn_default?(n) ? rand : rand(n)
      end
      __fmt_rand(n, false)
    end
    def rand(n = 0) = __fmt_rand(n, true)

    # CRuby random_real + int_pair_to_real_exclusive: two LE uint32 words a, b -> (a>>5, b>>6) as 26 + 27 bits
    private def __fmt_float(excl = true)
      a, b = __fmt_bytes(8).unpack("L<L<")
      return ((a >> 5) * 67108864 + (b >> 6)) * (1.0 / 9007199254740992) if excl
      ((((a << 32) | b) * ((1 << 53) | 1)) >> 64).to_f * (1.0 / 9007199254740992)   # int_pair_to_real_inclusive
    end

    # CRuby obj_random_bytes: bytes(n) must be a String of exactly n bytes
    private def __fmt_bytes(n)
      v = bytes(n)
      raise TypeError, "wrong argument type #{v.class} (expected String)" unless v.is_a?(String)
      raise RangeError, "random data too short #{v.bytesize}" if v.bytesize < n
      raise RangeError, "random data too long #{v.bytesize}" if v.bytesize > n
      v
    end

    # [0, n) like random_ulong_limited / random_ulong_limited_big for an object without a generator (reads whole words, keeps spare bits)
    private def __fmt_int(n)
      limit = n - 1
      return 0 if limit == 0
      w = limit.bit_length
      if limit < (1 << 62)
        nb = w > 32 ? 8 : 4
        mask = (1 << w) - 1
        full = (1 << (nb * 8)) - 1
        bits = rest = 0
        loop do
          if (mask & ~rest) != 0
            bits = __fmt_bytes(nb).unpack1(nb == 8 ? "Q<" : "L<")
            rest = full
          end
          val = bits
          bits >>= w
          rest >>= w
          val &= mask
          return val if val <= limit
        end
      end
      len = (w + 31) / 32
      mask = 0xffffffff >> (len * 32 - w)
      loop do
        r = __fmt_bytes(len * 4).unpack("L<*")
        r[0] &= mask
        val = r.inject(0) { |acc, x| (acc << 32) | x }
        return val if val <= limit   # word-wise MSW-first compare == integer compare
      end
    end

    private def __fmt_rand(n, strict)
      case n
      when nil then return __fmt_float
      when Range
        lo, hi = n.begin, n.end
        if lo.is_a?(Integer) && hi.is_a?(Integer)
          span = hi - lo + (n.exclude_end? ? 0 : 1)
          return span > 0 ? lo + __fmt_int(span) : nil
        end
        raise ArgumentError, "invalid argument - #{n}" unless lo.is_a?(Numeric) && hi.is_a?(Numeric)   # CRuby rand_range: false → invalid_argument
        span = hi.to_f - lo.to_f
        return nil if span < 0
        return lo + __fmt_float(n.exclude_end?) * span
      when Float
        return n * __fmt_float if n > 0
      when Numeric
        i = n.to_int
        return __fmt_int(i) if i > 0
        return __fmt_float if i == 0
      else
        raise ArgumentError, "invalid argument - #{n}" unless n.respond_to?(:to_int)   # CRuby: neither rb_check_to_int nor a Range
        i = n.to_int
        return __fmt_int(i) if i > 0
        return __fmt_float if i == 0
      end
      raise ArgumentError, "invalid argument - #{n.inspect}" if strict && !(n.is_a?(Numeric) && n == 0)
      __fmt_float
    end
  end
  Base.include Formatter   # CRuby: Random::Base carries the Formatter (Random < Base < Formatter)
  Base.extend Formatter
end

class Random
  class Base   # the allocator-less root class of Random (CRuby): Base and its other subclasses have no allocator, Random's own does
    extend(Module.new do   # a module, so Base.singleton_methods(false) stays empty
      def allocate = self <= Random ? super : raise(TypeError, "allocator undefined for #{self}")
      def new(*a, **k, &b) = self <= Random ? super : raise(TypeError, "allocator undefined for #{self}")
    end)
  end
end

# Random's class-level RNG functions are public singleton methods in CRuby
# (Kernel#rand / #srand are private instance methods, so they are not reachable
# through `Random.rand`).
class Random
  private :state, :left   # CRuby: private
  class << self
    private :state, :left
    def srand(*args) = Kernel.srand(*args)
    # seed / bytes / new_seed are C (the default generator; new_seed is fresh OS entropy)
  end

  # an object with to_int (that gives an Integer) is that Integer; a Range of non-numbers is invalid (CRuby rand_range)
  def self.__rn_conv(n)
    case n
    when nil, Numeric then n
    when Range
      b = n.begin
      e = n.end
      raise ArgumentError, "invalid argument - #{n}" unless (b.nil? || b.is_a?(Numeric)) && (e.nil? || e.is_a?(Numeric))
      n
    else
      i = n.respond_to?(:to_int) ? n.to_int : nil
      raise ArgumentError, "invalid argument - #{n}" unless i.is_a?(Integer)
      i
    end
  end

  # nil / 0 / negative / an empty Range: no bound (a Float); anything that is not a number or a Range is an error
  def self.__rn_default?(n)
    case n
    when nil then true
    when Numeric then n <= 0
    when Range then (b = n.begin) && (e = n.end) && ((c = b <=> e).nil? || c > 0 || (c == 0 && n.exclude_end?)) ? true : false
    else raise ArgumentError, "invalid argument - #{n}"
    end
  end

  # the state blob is the copy's own: a shallow ivar copy would make both draw from one generator
  def initialize_copy(orig)
    return self if BasicObject.instance_method(:equal?).bind_call(self, orig)   # CRuby: copying onto itself returns before the frozen check
    super
    mt = orig.instance_variable_get(:@__mt)
    instance_variable_set(:@__mt, mt.dup) if mt
    self
  end

  # Two generators are equal when they would produce the same sequence: same
  # class, same seed and same internal state (what Marshal round-trips).
  def ==(other)
    return false unless other.is_a?(Random)
    return false unless self.class == other.class
    # #b on both: the state is a byte blob, and String#== would call two equal
    # states different when their encoding tags differ (a rebuilt one is binary).
    seed == other.seed &&
      instance_variable_get(:@__mt).b == other.instance_variable_get(:@__mt).b
  end

  # Marshal: CRuby dumps [state, left, seed], where state is the 624 MT words as
  # one Integer (word 0 lowest) and `left` counts the words not yet consumed
  # since the last twist — its `next` cursor sits at state + MT_N + 1 - left,
  # which is exactly the index @__mt keeps as its trailing word.
  MT_N = 624
  private_constant :MT_N

  def marshal_dump
    return [0, 0, 0] unless instance_variable_get(:@__mt)   # uninitialized: nothing dumped (the load then says "wrong value")
    w = instance_variable_get(:@__mt).unpack("L*")
    n = 0
    (MT_N - 1).downto(0) { |i| n = (n << 32) | w[i] }
    [n, MT_N + 1 - w[MT_N], seed]
  end

  def marshal_load(ary)
    raise FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self) if frozen?
    raise TypeError, "wrong argument type #{ary.class} (expected Array)" unless Array === ary
    raise ArgumentError, "wrong dump data" unless (1..3) === ary.size
    conv = ->(v) { Integer === v ? v : (v.respond_to?(:to_int) ? v.to_int : raise(TypeError, v.nil? ? "no implicit conversion from nil to integer" : "no implicit conversion of #{Kernel.__cname(v)} into Integer")) }   # NUM2ULONG
    ary = [conv.(ary[0]), *ary[1..]]
    left = ary.size >= 2 ? conv.(ary[1]) : 1
    raise ArgumentError, "wrong value" if left.to_i > MT_N || left.to_i <= 0   # NUM2ULONG makes a negative huge
    ary = [ary[0], left, ary.size >= 3 ? ary[2] : 0]
    n = ary[0].to_i
    w = Array.new(MT_N) { v = n & 0xffffffff; n >>= 32; v }
    w << MT_N + 1 - ary[1].to_i
    instance_variable_set(:@__mt, w.pack("L*"))
    instance_variable_set(:@__seed, ary[2])
    self
  end
  private :marshal_dump, :marshal_load   # CRuby: private (Marshal reaches them through rb_funcall)
end

# ENV — the C side (builtins/env.c) provides the primitives; the Hash-shaped
# conveniences and the argument checking live here.
class << ENV
  # A name/value must be a String (or #to_str-able); a name may be neither
  # empty nor contain "=" (setenv(3) rejects those).
  private def __env_name(k)
    unless k.is_a?(String)
      raise TypeError, "no implicit conversion of #{Kernel.__cname(k)} into String" unless k.respond_to?(:to_str)
      k = k.to_str
      raise TypeError, "no implicit conversion into String" unless k.is_a?(String)
    end
    raise Errno::EINVAL, "setenv(#{k})" if k.empty? || k.include?("=")
    k
  end
  private def __env_value(v)
    return v if String === v
    raise TypeError, "no implicit conversion of #{Kernel.__cname(v)} into String" unless Kernel.__resp(v, :to_str)
    s = v.to_str
    raise TypeError, "no implicit conversion into String" unless s.is_a?(String)
    s
  end

  def to_a = to_h.to_a
  # update / merge! take anything with #to_hash (rb_to_hash_type)
  alias __update update
  def update(*hashes, &blk)
    hashes = hashes.map { |h| Hash === h ? h : (Hash.try_convert(h) || h) }   # not convertible: the C side raises the TypeError (a BasicObject too)
    __update(*hashes, &blk)
  end
  alias merge! update
  def rehash = nil
  def first(*a) = a.empty? ? to_a.first : to_a.first(*a)   # first(nil) is a TypeError (Enumerable#first)
  def any?(&b) = b ? to_h.any?(&b) : !empty?
  def none?(&b) = to_h.none?(&b)
  def all?(&b) = to_h.all?(&b)
  def count(*a, &b) = a.empty? && b.nil? ? size : to_h.count(*a, &b)
  def find(&b) = b ? to_h.find(&b) : __to_enum_sized(:find)
  def filter_map(&b) = b ? to_h.filter_map(&b) : __to_enum_sized(:filter_map)
  def sum(init = 0, &b) = to_h.sum(init, &b)
  def min_by(&b) = b ? to_h.min_by(&b) : __to_enum_sized(:min_by)
  def max_by(&b) = b ? to_h.max_by(&b) : __to_enum_sized(:max_by)
  def sort_by(&b) = b ? to_h.sort_by(&b) : __to_enum_sized(:sort_by)
  def group_by(&b) = b ? to_h.group_by(&b) : to_enum(:group_by)
  def partition(&b) = b ? to_h.partition(&b) : to_enum(:partition)
  def flat_map(&b) = b ? to_h.flat_map(&b) : to_enum(:flat_map)
  def zip(*a, &b) = to_h.zip(*a, &b)
  def sort(&b) = to_h.sort(&b)
  def map(&b) = b ? to_h.map(&b) : to_enum(:map)
  def collect(&b) = map(&b)
  def each_entry(&b) = b ? (to_h.each { |kv| b.call(kv) }; self) : to_enum(:each_entry)
  def each_with_index(&b) = b ? (to_h.each_with_index { |kv, i| b.call(kv, i) }; self) : to_enum(:each_with_index)
  def each_with_object(o, &b) = b ? to_h.each_with_object(o, &b) : to_enum(:each_with_object, o)
  def reduce(*a, &b) = to_h.reduce(*a, &b)
  def inject(*a, &b) = to_h.inject(*a, &b)

  # ENV.shift removes and returns the first pair (nil when empty).
  def shift
    k = keys.first
    return nil if k.nil?
    v = self[k]
    delete(k)
    [k, v]
  end

  # env_replace: each pair is set as it is checked, and only then are the names it did not
  # mention deleted, so an error keeps the pairs before it and deletes nothing.
  def replace(other)
    keys = self.keys
    return self if other.equal?(self)
    h = other.is_a?(Hash) ? other : (other.respond_to?(:to_hash) ? other.to_hash : nil)
    raise TypeError, "no implicit conversion of #{other.nil? ? "nil" : other == true ? "true" : other == false ? "false" : other.class} into Hash" unless h.is_a?(Hash)
    h.each do |k, v|
      name = __env_name(k)
      self[name] = v
      nb = name.b
      keys.reject! { |x| x.b == nb }   # keylist_delete: the name's bytes, whatever the key's encoding
    end
    keys.each { |k| delete(k) }
    self
  end

  # A value that is neither a String nor #to_str-convertible answers nil (CRuby).
  def value?(v)
    v = __env_value(v) unless String === v
    values.include?(v)
  rescue TypeError
    nil
  end
  alias has_value? value?    # a real alias: ENV.method(:has_value?) == ENV.method(:value?)
  # Ruby 4.1: Hash#fetch_values for ENV — a missing name raises KeyError unless
  # a block supplies its replacement.  ENV.fetch does the name coercion.
  def fetch_values(*names, &blk)
    names.map { |name| blk ? fetch(name, &blk) : fetch(name) }
  end

  def inspect = to_h.inspect
end

class << ENV
  # select / reject and their ! forms return an Enumerator when no block is given.
  def select(&b) = b ? __select(&b) : __to_enum_sized(:select)
  def reject(&b) = b ? __reject(&b) : __to_enum_sized(:reject)
  def select!(&b) = b ? __select!(&b) : __to_enum_sized(:select!)
  def reject!(&b) = b ? __reject!(&b) : __to_enum_sized(:reject!)
  alias filter select      # a real alias: ENV.method(:filter) == ENV.method(:select)
  alias filter! select!
  # each / each_pair likewise yield an Enumerator when block-less.
  alias __each each
  def each(&b) = b ? __each(&b) : __to_enum_sized(:each)
  alias each_pair each
  alias __each_key each_key
  alias __each_value each_value
  def each_key(&b) = b ? __each_key(&b) : __to_enum_sized(:each_key)
  def each_value(&b) = b ? __each_value(&b) : __to_enum_sized(:each_value)
  alias __keep_if keep_if
  alias __delete_if delete_if
  def keep_if(&b) = b ? __keep_if(&b) : __to_enum_sized(:keep_if)
  def delete_if(&b) = b ? __delete_if(&b) : __to_enum_sized(:delete_if)
  # ENV is not copyable (CRuby raises rather than handing out a broken twin).
  def clone(freeze: nil)
    unless freeze.nil? || freeze == true || freeze == false
      raise ArgumentError, "unexpected value for freeze: #{freeze.class}"
    end
    raise TypeError, "Cannot clone ENV, use ENV.to_h to get a copy of ENV as a hash"
  end
  def dup
    raise TypeError, "Cannot dup ENV, use ENV.to_h to get a copy of ENV as a hash"
  end
  alias __delete delete
  # ENV.delete calls the block with the name when the variable is absent.
  def delete(name)
    r = __delete(name)                      # nil only when the name was absent (no ENV.key?: rspec counts it)
    return yield(name) if r.nil? && block_given?
    r
  end
end
ENV.extend(Enumerable)
class << ENV   # CRuby undefines the copy hooks on ENV's singleton (respond_to? is false, a call is NoMethodError)
  undef_method :initialize_copy, :initialize_dup, :initialize_clone
end

# $LOAD_PATH.resolve_feature_path(feature) — what `require feature` would load,
# as [:rb | :so, absolute path], without loading it.  nil when not found.
def $LOAD_PATH.resolve_feature_path(feature)
  unless feature.is_a?(String) || feature.respond_to?(:to_str)
    raise TypeError, "no implicit conversion of #{feature.nil? || feature == true || feature == false ? feature.inspect : feature.class} into String"
  end
  f = feature.is_a?(String) ? feature : feature.to_str
  cands = f.end_with?(".rb", ".so") ? [f] : ["#{f}.rb", "#{f}.so"]
  if f.start_with?("/", "./", "../")
    cands.each { |p| return [p.end_with?(".so") ? :so : :rb, File.expand_path(p)] if File.file?(p) }
    return nil
  end
  each do |dir|
    cands.each do |p|
      full = File.join(dir.to_s, p)
      return [p.end_with?(".so") ? :so : :rb, File.expand_path(full)] if File.file?(full)
    end
  end
  nil
end

class Data
  # CRuby: no changes → self; else a new instance built through #initialize with the merged members
  def with(*args, **changes)
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0)" unless args.empty?
    return self if changes.empty?
    h = Data.instance_method(:to_h).bind_call(self)   # CRuby's #with reads the members itself, not through an overridden #to_h
    changes.each { |k, v| h[k.is_a?(String) ? k.to_sym : k] = v }
    obj = self.class.allocate
    obj.__send__(:initialize, **h)
    obj.freeze
  end
end

# Process's module functions (rb_define_module_function): the private instance halves.  _fork / abort / exec / exit /
# exit! / fork / last_status / spawn are singleton-only in CRuby.
module Process
  (singleton_methods(false) - %i[_fork abort exec exit exit! fork last_status spawn]).each do |m|
    next if method_defined?(m) || private_method_defined?(m)
    define_method(m) { |*a, **kw, &b| Process.__send__(m, *a, **kw, &b) }
    private m
  end
end
