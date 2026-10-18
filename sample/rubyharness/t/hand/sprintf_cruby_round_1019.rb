# CRuby's dtoa rounds half-to-even when the dropped part is within its float error of one half,
# and %g keeps the trailing zeros of such a kept digit string
p sprintf("%.2f", 5.005), sprintf("%.2f", 5.015), sprintf("%.2f", 5.025), sprintf("%.2f", 5.035)
p sprintf("%.0f", 1234567892.5), sprintf("%.0f", 1234567893.5), sprintf("%.1f", 0.25), sprintf("%.3f", 2.0005)
p sprintf("%.2e", 5.015), sprintf("%.3g", 5.015), sprintf("%.3g", 1205), sprintf("%.3g", 21.05), sprintf("%.3g", 8501)
p sprintf("%8.2f|%-8.2f|%+.2f", 5.015, 5.025, -5.015), sprintf("%.3G", 3.005e-08), sprintf("%#.3g", 1201)
p sprintf("%.0E", 2.5e25), sprintf("%.13e", 9.6580676568457365e-159), sprintf("%.2f", 9.995), format("%.2f", 99.995)
srand(3)
r = Array.new(300) { %w[f e g][rand(3)].then { |c| sprintf("%.#{rand(8)}#{c}", "#{rand(10**rand(1..9))}5e#{rand(-9..6)}".to_f) } }
puts r.join(" ")
k = "\u{3012}".encode("EUC-JP")
[->{ sprintf("%1${#{k}}s", key: "v") }, ->{ sprintf("%<#{k}>s", {}) }, ->{ sprintf("%<#{k}><key>s", k.to_sym => "value") }].each do |f|
  begin; f.call; rescue => e; p [e.class, e.message.encoding, e.message.b]; end
end
p sprintf("%<#{k}>s", k.to_sym => "ok")
