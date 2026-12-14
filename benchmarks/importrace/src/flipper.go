package main
import "fmt"
func main(){
  var s int64
  for i:=0;i<500000;i++ {
    f:=int64(433920000 + i%1000)
    s += f % 100000
    s++
  }
  fmt.Printf("s=%d\n", s)
}
