require "json"
arr = (0...200).map { |i| i * 7 % 1000 }
parts = []
30000.times { parts << JSON.generate(arr) }
t = parts.sum(&:length)
data = JSON.parse(parts[123])
puts "t=#{t} v=#{data[3]}"
