# statsd-instrument / rdf (2026-10-27, 7): a finalizer runs once a GC finds its object dead (not only at exit),
# and a thread that has ended (or was killed before it started) no longer keeps what its block captured
$r = []
def fin(kind) = proc { $r << kind }
def mk(kind)
  o = Object.new
  ObjectSpace.define_finalizer(o, fin(kind))
  case kind
  when :thread_done then t = Thread.new { o }; t.join
  when :thread_kill then t = Thread.new { o; sleep }; Thread.pass; t.kill; t.join
  when :thread_ref then o.instance_variable_set(:@t, Thread.new { o }); o.instance_variable_get(:@t).join
  when :kill_unstarted then t = Thread.new { o; sleep }; o.instance_variable_set(:@t, t); t.kill; t.join
  when :proc then pr = proc { o }; pr.call
  when :undefined then ObjectSpace.undefine_finalizer(o)
  end
  nil
end
%i[plain proc thread_done thread_kill thread_ref kill_unstarted undefined].each { |k| mk(k) }
3.times { GC.start }
p $r.sort

# a finalizer that raises is reported and the others still run; a Thread#raise waits until they are done
class KzBox; end
def mk2(tag, raise_it)
  o = KzBox.new
  ObjectSpace.define_finalizer(o, raise_it ? proc { raise "boom" } : fin(tag))
  nil
end
$VERBOSE = nil
mk2(:a, false); mk2(:b, true); mk2(:c, false)
GC.start
p $r.sort
