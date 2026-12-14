package main
import ( "crypto/sha256"; "encoding/hex"; "fmt" )
func main(){
  chunk:="0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
  var t int64
  for i:=0;i<6000;i++ {
    h:=sha256.New()
    for j:=0;j<200;j++ { h.Write([]byte(chunk)) }
    hx:=hex.EncodeToString(h.Sum(nil))
    t+=int64(len(hx))+int64(hx[0])
  }
  fmt.Printf("t=%d\n", t)
}
