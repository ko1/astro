# lib/ruby の ipaddr（1.3.1: to_bits・unspecified?・zone id の文字）と shellwords（0.3.0: 行継続の "\\\n"）を比較の基準（新しい master）の版に（test_ipaddr、11/24）
require "ipaddr"
require "shellwords"
p IPAddr::VERSION, IPAddr.new("192.168.1.1").to_bits, IPAddr.new("::1").to_bits.size
p IPAddr.new("0.0.0.0").unspecified?, IPAddr.new("::").unspecified?, IPAddr.new("1.2.3.4").unspecified?
p IPAddr.new("fe80::1%eth0.1").to_s, (IPAddr.new("fe80::1%en-0_1~x").zone_id rescue $!.class)
p Shellwords::VERSION, Shellwords.split("a b\\\nc 'd e'"), Shellwords.split("x\\\n y"), "a b".shellescape
