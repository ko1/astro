# a deep match (one C frame per repetition) on the main stack, in a Fiber, in a Thread: the engine guards the stack it runs on
big = "ab" * 100_000 + "c"
deep = "a" * 30_000 + "b" * 30_000
out = []
[[/\A(?:a|b)*c/, big], [/\A(?:(a)|b)*c/, big], [/(?<x>a\g<x>?b)/, deep]].each do |re, s|
  out << [ (re.match?(s) rescue $!.class),
    Fiber.new { (re.match?(s) rescue $!.class) }.resume,
    Thread.new { (re.match?(s) rescue $!.class) }.value,
    Fiber.new { Fiber.new { ((re =~ s) rescue $!.class) }.resume }.resume ]
end
p out
require "strscan"
p Fiber.new { StringScanner.new(big).scan(/(?:a|b)*c/)&.size }.resume, StringScanner.new(big).scan(/(?:(a)|b)*/)&.size
