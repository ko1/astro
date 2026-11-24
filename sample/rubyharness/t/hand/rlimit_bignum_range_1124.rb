# rlimit の値が Bignum なら RangeError「bignum too big to convert into 'unsigned long'」（spawn / system の rlimit_* と Process.setrlimit、NUM2RLIM。test_process の test_execopts_rlimit_out_of_range、11/24）
p((Process.spawn("true", rlimit_core: 2**64) rescue [$!.class, $!.message]))
p((Process.spawn("true", rlimit_core: [2**64, 0]) rescue [$!.class, $!.message]))
p((Process.setrlimit(:CORE, 2**64) rescue [$!.class, $!.message]))
p((Process.setrlimit(:CORE, 0, 2**65) rescue [$!.class, $!.message]))
p((system("true", rlimit_cpu: 2**65) rescue [$!.class, $!.message]))
p((system("true", rlimit_core: [0, 2**65]) rescue [$!.class, $!.message]))
p system("true", rlimit_core: [0, Process.getrlimit(:CORE)[1]])
