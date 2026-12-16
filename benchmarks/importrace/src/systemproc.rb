t = 0
600000.times do |i|
  joined = File.join("/tmp/a/b", "file#{i}.txt")
  t += joined.length + File.dirname(joined).length + File.basename(joined).length
end
puts "t=#{t}"
