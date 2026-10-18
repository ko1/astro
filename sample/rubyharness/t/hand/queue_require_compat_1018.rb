# Thread::Queue / SizedQueue: an allocate'd one raises TypeError instead of crashing, dup is NoMethodError,
# a dup'd Queue class without marshal_dump still cannot be dumped.  require: a bare "x.rb" pushed onto $" counts
# as loaded; CRuby's enc/trans/single_byte loads (koruby's transcoders are built in).  A dup'd class is named by
# the constant it is assigned to, not under the original's namespace.
require 'tmpdir'
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/0x\h+/, 'XX')}"; end
t(:q_alloc_push) { Thread::Queue.allocate.push(1) }
t(:q_alloc_pop) { Thread::Queue.allocate.pop }
t(:sq_alloc_push) { Thread::SizedQueue.allocate.push(1) }
t(:q_dup) { Thread::Queue.new.dup }
DQ = Thread::Queue.dup
DQ.class_eval { remove_method :marshal_dump }
t(:dq_dump) { Marshal.dump(DQ.new) }
t(:dq_name) { [DQ.name, Class.new.tap { |k| Object.const_set(:ZQK, Thread::Mutex.dup) }.then { ZQK.name }] }
t(:q_dump) { Marshal.dump(Thread::SizedQueue.new(1)) }
t(:q_works) { q = Thread::Queue.new; q << 1; s = Thread::SizedQueue.new(1); s.push(2); [q.pop, s.pop] }
t(:enc_trans) { require "enc/trans/single_byte" }
Dir.mktmpdir do |d|
  File.write("#{d}/target_q.rb", "raise __FILE__\n")
  File.write("#{d}/provide_q.rb", '$" << "target_q.rb"' + "\n")
  $LOAD_PATH.unshift(d)
  t(:provide) { [require("provide_q"), require("target_q"), $".include?("target_q.rb")] }
  $LOAD_PATH.shift
end
