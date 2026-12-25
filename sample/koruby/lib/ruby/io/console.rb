# io/console on termios of the IO's own descriptor (builtins/io.c __tty_*), so it
# works on a PTY slave that is not the process's controlling terminal.  A non-tty
# raises Errno::ENOTTY, as CRuby does.

class IO
  module Console
    VERSION = "0.9.5".freeze
  end

  # CRuby prepends this module: tty?(nil / :any ...) picks the platform's notion of a tty (only :any beyond the default off Windows)
  platform_tty = Module.new do
    def tty?(*modes)
      mask = 0
      modes.each do |m|
        if m.nil? then mask |= 1
        elsif !m.is_a?(Symbol) then raise TypeError, "wrong argument type #{m.class} (expected Symbol)"
        elsif m == :any then mask |= 2
        else raise ArgumentError, "unknown tty type: #{m.inspect}"
        end
      end
      (mask & 1 != 0 || mask == 0) ? super() : false
    end
    alias_method :isatty, :tty?
  end
  platform_tty.set_temporary_name("IO::platform_tty")
  prepend platform_tty

  def raw(min: nil, time: nil, intr: nil)
    saved = __tty_get
    raise LocalJumpError, "no block given" unless block_given?   # console.c ttymode: the tty is read (ENOTTY) first, then rb_need_block
    __tty_mode(0, intr)
    begin
      yield self
    ensure
      __tty_set(saved)
    end
  end

  def raw!(min: nil, time: nil, intr: nil)
    __tty_mode(0, intr)
    self
  end

  def cooked
    saved = __tty_get
    raise LocalJumpError, "no block given" unless block_given?   # console.c ttymode: the tty is read (ENOTTY) first, then rb_need_block
    __tty_mode(1)
    begin
      yield self
    ensure
      __tty_set(saved)
    end
  end

  def cooked!
    __tty_mode(1)
    self
  end

  def echo=(flag)
    __tty_mode(flag ? 3 : 2)
    flag
  end

  def echo? = __tty_echo_p

  def noecho
    saved = __tty_get
    raise LocalJumpError, "no block given" unless block_given?   # console.c ttymode: the tty is read (ENOTTY) first, then rb_need_block
    __tty_mode(2)
    begin
      yield self
    ensure
      __tty_set(saved)
    end
  end

  def getch(min: nil, time: nil, intr: nil)
    raw(intr: intr) { getc }
  end

  def getpass(prompt = nil)
    $stderr.print(prompt) if prompt
    line = noecho { gets }
    $stderr.puts
    line&.chomp
  end

  def winsize = __tty_winsize

  def winsize=(size)
    a = Array(size)                                   # CRuby: rb_Array, then 2 or 4 elements (the pixel sizes are unused)
    raise ArgumentError, "wrong number of arguments (given #{a.size}, expected 2 or 4)" unless (a.size == 2) || (a.size == 4)
    rows = a[0].nil? ? 0 : __num2long(a[0], true)
    cols = a[1].nil? ? 0 : __num2long(a[1], true)
    __tty_winsize(rows, cols)
    size
  end

  # IO::ConsoleMode: a copy of the terminal state
  def console_mode = IO::Console::Mode.__new(__tty_get(true))
  def console_mode=(mode)
    __tty_set(mode.__send__(:__state))
    mode
  end

  def ttyname = __tty_ttyname
  def input_pending? = __fionread > 0

  # VT100 sequences (console.c on a non-Windows terminal); each answers self
  def beep = (write("\a"); self)
  def goto(row, col) = (write("\e[#{__num2long(row) + 1};#{__num2long(col) + 1}H"); self)
  def goto_column(col) = (write("\e[#{__num2long(col, true) + 1}G"); self)
  def cursor=(pos)
    row, col = pos
    goto(row, col)
  end
  def cursor_up(n) = __csi_move(n, "A", "B")
  def cursor_down(n) = __csi_move(n, "B", "A")
  def cursor_right(n) = __csi_move(n, "C", "D")
  def cursor_left(n) = __csi_move(n, "D", "C")
  def erase_line(mode) = (write("\e[#{__erase_mode(mode, 2, "line")}K"); self)
  def erase_screen(mode) = (write("\e[#{__erase_mode(mode, 3, "screen")}J"); self)
  def clear_screen = (erase_screen(2); goto(0, 0))
  def scroll_forward(n) = __csi_move(n, "S", "T")
  def scroll_backward(n) = __csi_move(n, "T", "S")
  def hide_cursor = (write("\e[?25l"); self)
  def show_cursor = (write("\e[?25h"); self)
  # NUM2LONG (NUM2ULONG for a column): to_int, no String; a Bignum is a RangeError
  private def __num2long(x, unsigned = false)
    unless x.is_a?(Integer)
      raise TypeError, "no implicit conversion of #{x.nil? || x == true || x == false ? x.inspect : x.class} into Integer" unless x.respond_to?(:to_int)
      x = x.to_int
    end
    if unsigned ? (x > 2**64 - 1 || x < -2**63) : (x > 2**63 - 1 || x < -2**63)
      raise RangeError, "bignum too big to convert into '#{unsigned ? "unsigned long" : "long"}'"
    end
    x
  end
  private def __erase_mode(mode, max, what)
    return 0 if mode.nil?
    raise RangeError, "bignum too big to convert into 'long'" if mode.is_a?(Integer) && !mode.between?(-2**63, 2**63 - 1)
    raise ArgumentError, "wrong #{what} erase mode: #{mode}" unless mode.is_a?(Integer) && mode.between?(0, max)
    mode
  end
  private def __csi_move(n, fwd, back)
    n = __num2long(n)
    write(n >= 0 ? "\e[#{n}#{fwd}" : "\e[#{-n}#{back}") unless n.zero?
    self
  end

  # the position the terminal reports for "\e[6n", 0-based [row, column]
  def cursor
    raw do
      write "\e[6n"
      flush
      resp = +""
      while (ch = getc)
        resp << ch
        break if ch == "R"
      end
      m = /\e\[(\d+);(\d+)R/.match(resp) or raise IOError, "unexpected cursor position response"
      [m[1].to_i - 1, m[2].to_i - 1]
    end
  end

  # Windows console only (CRuby raises the same on other platforms)
  %i[check_winsize_changed pressed? console_input_events].each do |m|
    define_method(m) { |*| raise NotImplementedError, "#{m}() function is unimplemented on this machine" }
  end

  def iflush; self; end
  def oflush; self; end
  def ioflush; self; end

  def IO.console(*)
    @__console = nil if @__console&.closed?
    @__console ||= begin
      File.open("/dev/tty", "r+")
    rescue StandardError
      nil
    end
  end
end

# io/console's IO::generic_readable (included in StringIO): one character or a
# line, ignoring the tty options
# included into the prelude's StringIO class itself (hidden until `require "stringio"`): this file must not make the
# constant visible (CRuby's io/console does not load stringio, `defined?(StringIO)` stays nil)
Kernel.instance_variable_get(:@__korb_stringio).include(Module.new do
  def getch(*) = getc
  # console.c io_getpass: prompt, gets, then a newline written to the same stream
  def getpass(prompt = nil)
    write(prompt) if prompt
    flush if respond_to?(:flush)
    begin
      str = gets
    ensure
      puts
    end
    str&.chomp
  end
end)

# IO#console_mode's value: the termios bytes, edited through __termios_op
module IO::Console; end
class IO::Console::Mode
  def self.__new(state) = allocate.tap { |m| m.__send__(:__init, state) }
  private def __init(state) = (@state = state)
  private def __state = __st
  private def __st = (@state ||= ("\0" * 60).b)   # an allocated Mode is all zeros (struct termios is 60 bytes on Linux)
  def initialize(*)   # CRuby undefines it
    raise NoMethodError.new("undefined method 'initialize' for an instance of IO::Console::Mode", :initialize, receiver: self)
  end
  def initialize_copy(o)
    raise TypeError, "wrong argument type #{o.class} (expected console-mode)" unless o.is_a?(IO::Console::Mode)
    super
    @state = o.__send__(:__state).dup
  end

  def echo = __termios_op(__st, 0, nil)
  alias echo? echo
  def echo=(flag)
    @state = __termios_op(__st, 1, flag)
  end
  def min = __termios_op(__st, 2, nil)
  # NUM2INT, then cc_t: nil is the default (1), and a value outside 0..255 is 255
  private def __cc_int(x)
    raise TypeError, "no implicit conversion of #{x.nil? || x == true || x == false ? x.inspect : x.class} into Integer" unless x.respond_to?(:to_int)
    v = x.to_int
    raise RangeError, "integer #{v} too big to convert to 'int'" if v > 2**31 - 1
    raise RangeError, "integer #{v} too small to convert to 'int'" if v < -2**31
    v
  end
  def min=(n)
    v = n.nil? ? 1 : __cc_int(n)
    @state = __termios_op(__st, 3, v.between?(0, 255) ? v : 255)
  end
  def time = Rational(__termios_op(__st, 4, nil), 10)
  def time=(t)
    v = t.nil? ? 0 : __cc_int(t * 10)
    @state = __termios_op(__st, 5, v.between?(0, 255) ? v : 255)
  end
  def raw!(min: nil, time: nil, intr: nil)
    @state = __termios_op(__st, 6, intr)
    self.min = min if min
    self.time = time if time
    self
  end
  def raw(**kw) = dup.raw!(**kw)
end
IO::ConsoleMode = IO::Console::Mode
