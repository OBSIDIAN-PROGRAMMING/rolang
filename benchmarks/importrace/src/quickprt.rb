parts = []
300000.times do |i|
  parts << sprintf("%08d|%x|%.2f|%d", i, i, i * 0.5, i)
end
t = parts.sum(&:length)
puts "t=#{t}"
