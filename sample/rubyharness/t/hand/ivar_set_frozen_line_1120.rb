# FrozenError from @x = v: the raising frame shows the assignment's line
class FZ
  def set
    @x = 1
  end
  def set_or
    @y ||= 2
  end
  def multi
    a = 1
    @a, @b = a, 2
  end
  attr_writer :w
end
def where(e) = e.backtrace_locations.first(2).map { |l| [l.lineno, l.label] }
o = FZ.new.freeze
[-> { o.set }, -> { o.set_or }, -> { o.multi }, -> { o.w = 3 }, -> { o.instance_eval { @z = 4 } },
 -> { 1.instance_eval { @q = 5 } }, -> { :sym.instance_eval { @q = 5 } }, -> { "lit".freeze.instance_eval { @q = 6 } },
 -> { FZ.dup.freeze.instance_eval { @c = 7 } }].each do |f|
  begin
    f.call
    p :no_error
  rescue => e
    p [e.class, where(e)]
  end
end
