s = 0
500.times do
  system("/bin/true")
  s += $?.exitstatus
end
puts "s=#{s}"
