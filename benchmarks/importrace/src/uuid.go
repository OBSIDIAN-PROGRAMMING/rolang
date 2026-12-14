package main
import ( "crypto/rand"; "fmt" )
func main(){
  var t,v int64
  for i:=0;i<1000000;i++ {
    var b [16]byte
    rand.Read(b[:])
    b[6]=(b[6]&0x0f)|0x40; b[8]=(b[8]&0x3f)|0x80
    s:=fmt.Sprintf("%x-%x-%x-%x-%x", b[0:4], b[4:6], b[6:8], b[8:10], b[10:16])
    if s[14]=='4' { t++ }
    c:=s[19]; if c=='8'||c=='9'||c=='a'||c=='b' { v++ }
    t+=int64(len(s))
  }
  fmt.Printf("t=%d v=%d\n", t, v)
}
