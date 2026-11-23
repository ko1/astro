# RbConfig.expand / fire_update!（CRuby の rbconfig.rb、test/mkmf の base.rb が呼ぶ）と CONFIG["configure_args"]（test_rbconfig が shellsplit する）
require "rbconfig"
mk = { "KZCC" => "gcc", "KZLD" => "$(KZCC) -shared", "X" => "${KZLD} -o", "Y" => "plain", "Z" => "$(KZCC:gcc=clang) z" }
cf = mk.transform_values(&:dup); cf.each_value { RbConfig.expand(_1, cf) }
p cf
p RbConfig.fire_update!("KZCC", "gcc-8", mk, cf), cf, mk
p RbConfig.fire_update!("KZCC", "gcc-8", mk, cf)
p RbConfig.expand(+"a $$ b $(NOPE) ${Y}", { "Y" => "yy" })
p RbConfig::CONFIG["configure_args"].is_a?(String), RbConfig.respond_to?(:expand)
