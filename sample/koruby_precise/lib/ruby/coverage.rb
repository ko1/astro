# frozen_string_literal: true
# Coverage — line and method coverage for files loaded (and, in eval mode,
# Strings evaluated) after Coverage.setup / .start.  parse.c instruments those
# sources with counter nodes when they are compiled, so nothing else pays for it;
# the counters live in the VM (korb_cov_*), read here through __cov_peek.
# Branches are the if / unless / while / until / case (when, in) constructs, in CRuby's shape and id order
# (`&.` is not measured).
module Coverage
  @state = :idle      # :idle / :suspended / :running (CRuby's names)
  @mode = nil         # nil: the compatible mode (plain line arrays); else a Hash of modes

  MODES__ = %i[lines oneshot_lines branches methods eval].freeze
  private_constant :MODES__

  def self.supported?(mode)
    raise TypeError, "wrong argument type #{mode.class} (expected Symbol)" unless mode.is_a?(Symbol)
    MODES__.include?(mode)
  end

  def self.setup(opt = (no_arg = true; nil))
    raise RuntimeError, "coverage measurement is already setup" unless @state == :idle
    if no_arg
      mode = nil
    elsif opt == :all
      mode = { lines: true, branches: true, methods: true, eval: true }
    else
      raise TypeError, "no implicit conversion of #{opt.nil? ? 'nil' : opt.class} into Hash" unless opt.respond_to?(:to_hash)
      h = opt.to_hash
      mode = {}
      %i[lines branches methods eval].each { |k| mode[k] = true if h[k] }
      if h[:oneshot_lines]
        raise RuntimeError, "cannot enable lines and oneshot_lines simultaneously" if mode[:lines]
        mode[:oneshot_lines] = true
      end
    end
    @mode = mode
    __cov_setup(mode ? !!mode[:eval] : false, mode ? !!mode[:methods] : false, mode ? !!mode[:branches] : false)
    @state = :suspended
    nil
  end

  def self.resume
    raise RuntimeError, "coverage measurement is not set up yet" if @state == :idle
    raise RuntimeError, "coverage measurement is already running" if @state == :running
    @state = :running
    __cov_set_state(2)
    nil
  end

  def self.suspend
    raise RuntimeError, "coverage measurement is not running" unless @state == :running
    @state = :suspended
    __cov_set_state(1)
    nil
  end

  def self.start(*args, **kw)
    if kw.empty?
      setup(*args)
    else
      raise ArgumentError, "wrong number of arguments (given #{args.size + 1}, expected 0..1)" unless args.empty?
      setup(kw)
    end
    resume
  end

  def self.running? = @state == :running
  def self.state = @state

  def self.peek_result
    raise RuntimeError, "coverage measurement is not enabled" if @state == :idle
    out = {}
    @dm_owners = nil
    __cov_peek.each do |path, lines, meths, first, brs|
      out[path] = __format(path, lines, meths, first, brs)
    end
    @dm_owners = nil
    out
  end

  # No options: stop and clear.  With options, an unnamed one is false (CRuby).
  def self.result(**opt)
    stop, clear = opt.empty? ? [true, true] : [!!opt[:stop], !!opt[:clear]]
    r = peek_result
    if stop && !clear
      warn "stop implies clear", uplevel: 1
      clear = true
    end
    __cov_clear if clear
    if stop
      @state = :idle
      @mode = nil
      __cov_set_state(0)
    end
    r
  end

  # The executable lines of `file` (0) and the others (nil), without running it.
  def self.line_stub(file) = __cov_line_stub(File.read(file), File.expand_path(file))

  class << self
    private

    def __format(path, lines, meths, first, brs)
      return lines unless @mode
      h = {}
      h[:lines] = lines if @mode[:lines]
      h[:oneshot_lines] = first if @mode[:oneshot_lines]   # in the order they first ran
      if @mode[:branches]
        b = {}
        cur = nil
        brs.each_with_index do |(base, type, sl, sc, el, ec, count), id|
          if base then cur = b[[type, id, sl, sc, el, ec]] = {}
          elsif cur then cur[[type, id, sl, sc, el, ec]] = count
          end
        end
        h[:branches] = b
      end
      if @mode[:methods]
        m = {}
        meths.each do |name, sl, sc, el, ec, count, entry|
          if name
            klass = __owner_of(path, name, sl)
            m[[klass, name, sl, sc, el, ec]] = count if klass
          else   # a block: one key per method define_method made of it (CRuby's bmethods)
            __dm_owners.fetch(entry, nil)&.each { |mod, mname, calls| m[[mod, mname, sl, sc, el, ec]] = calls }
          end
        end
        h[:methods] = m
      end
      h
    end

    # body entry => [[module, name, calls], ...] of every define_method'd method, built once per result
    def __dm_owners
      @dm_owners ||= begin
        h = {}
        ObjectSpace.each_object(Module) do |mod|
          (mod.instance_methods(false) + mod.private_instance_methods(false)).each do |n|
            e, calls = __cov_dm_entry(mod, n)
            (h[e] ||= []) << [mod, n, calls] if e
          end
        end
        h
      end
    end

    # The module a `def` at path:line defined `name` in (CRuby keys on it).
    def __owner_of(path, name, line)
      ObjectSpace.each_object(Module) do |mod|
        next unless mod.method_defined?(name, false) || mod.private_method_defined?(name, false)
        return mod if mod.instance_method(name).source_location == [path, line]
      end
      nil
    end
  end
end
