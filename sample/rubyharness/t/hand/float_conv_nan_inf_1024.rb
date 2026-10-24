# Float(String) takes digits only: "NaN" / "Infinity" / "inf" are ArgumentErrors (koruby's strtod read them; sequel's
# column_schema_to_ruby_default returned NaN for a "NaN" default)
["NaN", "nan", "Infinity", "-Infinity", " inf", "+inf", "infinity", "1.5", " -2e3 ", "0x1p3", "1_000.5"].each do |s|
  p [s, (Float(s) rescue $!.class), Float(s, exception: false)]
end
p "NaN".to_f, "Infinity".to_f, "-inf".to_f
