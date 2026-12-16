function parseIpv4(s) {
  let v = 0;
  for (const p of s.split(".")) v = v * 256 + Number(p);
  return v;
}
function cidrPrefix(s) {
  const i = s.indexOf("/");
  return i < 0 ? 32 : Number(s.slice(i + 1));
}
function inSubnet(ip, cidr) {
  const slash = cidr.indexOf("/");
  const pref = slash >= 0 ? Number(cidr.slice(slash + 1)) : 32;
  const base = slash >= 0 ? cidr.slice(0, slash) : cidr;
  const mask = pref === 0 ? 0 : (0xFFFFFFFF << (32 - pref)) >>> 0;
  return ((parseIpv4(ip) & mask) >>> 0) === ((parseIpv4(base) & mask) >>> 0);
}
function isPrivate(s) {
  const v = parseIpv4(s);
  const a = v >>> 24, b = (v >>> 16) & 0xFF;
  return a === 0 || a === 10 || a === 127 || (a === 100 && (b & 0xC0) === 64)
      || (a === 169 && b === 254) || (a === 172 && (b & 0xF0) === 16) || (a === 192 && b === 168);
}
let t = 0;
for (let i = 0; i < 20000; i++) {
  t += parseIpv4("10.20.30.40");
  t += cidrPrefix("192.168.1.0/24");
  if (inSubnet("10.9.8.7", "10.0.0.0/8")) t += 1;
  if (isPrivate("172.16.5.4")) t += 2;
}
console.log(`t=${t}`);
