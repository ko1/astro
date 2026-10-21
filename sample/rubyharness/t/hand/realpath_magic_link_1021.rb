# File.realpath of /dev/fd/N for a pipe: realpath(3) says ENOENT, the link (target "pipe:[…]") stands for itself.
IO.pipe do |r, w|
  path = "/dev/fd/#{r.fileno}"
  x = File.realpath(path)
  p x.match?(%r{\A/proc/\d+/fd/\d+\z}), File.identical?(x, path), File.pipe?(x)
end
begin; File.realpath("/nonexistent_dir_1021/x"); rescue SystemCallError => e; p e.class; end
