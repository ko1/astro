got = []
trap(:ABRT) { got << :abrt }
Process.kill(:ABRT, $$)
sleep 0.1
p got
trap(:USR1) { got << :usr1 }
Process.kill(:USR1, $$); sleep 0.1
p got
trap(:ABRT) { p :h }
Process.kill(:ABRT, $$); sleep 0.1
trap(:ABRT, "DEFAULT")
p :reset
