argv = ARGV
target = ""
env = "staging"
force = false
target = argv[1] if argv.length > 1 && argv[0] == "push"
i = 2
while i < argv.length
  if argv[i] == "--force"
    force = true
  elsif argv[i] == "--env" && i + 1 < argv.length
    i += 1
    env = argv[i]
  elsif argv[i].start_with?("--env=")
    env = argv[i][6..-1]
  end
  i += 1
end
puts "#{target} #{env} #{force}"
