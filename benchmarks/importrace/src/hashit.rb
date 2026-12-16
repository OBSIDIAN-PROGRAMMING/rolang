require "digest"
chunk = "0123456789abcdef" * 4
t = 0
6000.times do
  h = Digest::SHA256.new
  200.times { h.update(chunk) }
  hx = h.hexdigest
  t += hx.length + hx[0].ord
end
puts "t=#{t}"
