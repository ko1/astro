# rack-timeout test_term (2026-10-28, s): another thread sends TERM to us and Thread#raise's the main thread; the
# signal's SignalException wins and the queued exception is gone (CRuby raises it first and the signal's replaces it)
class KzSigX < Exception; end
def kz_sig_run(label)
  m = Thread.current
  t = Thread.new { sleep 0.05; yield(m) }
  r1 = begin; sleep 5; :none; rescue SignalException, KzSigX => e; e.class; end
  r2 = begin; sleep 0.2; :none; rescue SignalException, KzSigX => e; e.class; end
  t.join
  p [label, r1, r2]
end
kz_sig_run(:kill_raise) { |m| Process.kill(:TERM, Process.pid); m.raise(KzSigX) }
kz_sig_run(:raise_kill) { |m| m.raise(KzSigX); Process.kill(:TERM, Process.pid) }
kz_sig_run(:kill_only) { |_| Process.kill(:TERM, Process.pid) }
kz_sig_run(:raise_only) { |m| m.raise(KzSigX) }
kz_sig_run(:usr1_raise) { |m| Process.kill(:USR1, Process.pid); m.raise(KzSigX) }
old = trap(:TERM) { $kz_trapped = true }
kz_sig_run(:trap_kill_raise) { |m| Process.kill(:TERM, Process.pid); m.raise(KzSigX) }
trap(:TERM, old)
p $kz_trapped
