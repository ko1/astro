# RUBYOPT switches without the hyphen, -w after -W:no-deprecated, RUBY_FREE_AT_EXIT's notice
require "rbconfig"
run = ->(env, *args) do
  IO.popen(env, [RbConfig.ruby, *args], err: [:child, :out], &:read).gsub(RbConfig.ruby, "RUBY")
end
code = "p [$VERBOSE, Warning[:deprecated], Warning[:experimental]]"
puts run.({"RUBYOPT" => "w"}, "-e", code)
puts run.({"RUBYOPT" => "w W:no-deprecated"}, "-e", code)
puts run.({"RUBYOPT" => "-W:no-experimental"}, "-e", code)
puts run.({}, "-W:no-deprecated", "-w", "-e", code)
puts run.({}, "-w", "-W:no-deprecated", "-e", code)
puts run.({}, "-W:no-experimental", "-W", "-e", code)
puts run.({"RUBY_FREE_AT_EXIT" => "1"}, "-e", "p :ok")
