require_relative "rubyboy/emulator_headless"

# Game Boy を FRAMES フレーム回して、最後の画面を文字で出す（ROM は rubyboy 同梱の tobu.gb）
FRAMES = 60
emu = Rubyboy::EmulatorHeadless.new("roms/tobu.gb")
FRAMES.times { emu.step }
buf = emu.instance_variable_get(:@ppu).buffer
puts "#{FRAMES} frames, checksum #{buf.each_with_index.sum { |v, i| (v & 0xffffff) * (i % 251 + 1) } % 1_000_003}"
shades = { 0xffffff => " ", 0xaaaaaa => ".", 0x555555 => "o", 0x000000 => "#" }
0.step(143, 6) do |y|
  puts (0.step(159, 2).map { |x| shades.fetch(buf[y * 160 + x] & 0xffffff, "?") }.join.rstrip)
end
