require "securerandom"
t = 0
v = 0
1000000.times do
  u = SecureRandom.uuid
  t += 1 if u[14] == "4"
  v += 1 if "89ab".include?(u[19])
  t += u.length
end
puts "t=#{t} v=#{v}"
