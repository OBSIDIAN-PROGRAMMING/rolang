s = 0
File.foreach(ARGV[0]) do |line|
  line = line.strip
  s += line.to_i unless line.empty?
end
puts "s=#{s}"
