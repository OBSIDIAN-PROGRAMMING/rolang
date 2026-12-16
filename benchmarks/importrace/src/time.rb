parts = []
epoch = Time.at(1700000000).utc
800000.times { parts << epoch.strftime("%Y-%m-%d %H:%M:%S") }
t = parts.sum(&:length)
puts "t=#{t}"
