# Marshal compares with ENV / ARGF by identity: an object whose equal? asks other.path (yard's Proxy) must not
# reach ARGF.path, which opens ARGV[0].
class P
  def initialize(n) = @n = n
  def path = @n
  def equal?(o) = o.respond_to?(:path) && path == o.path
  alias == equal?
end
ARGV.replace(["--no-such-file"])
d = Marshal.dump({root: P.new("x"), list: [P.new("y")]})
p d.bytesize
p Marshal.load(d)[:list].map(&:path)
