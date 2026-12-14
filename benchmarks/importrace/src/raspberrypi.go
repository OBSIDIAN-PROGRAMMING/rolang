package main
import "fmt"
func main(){
  var s int64
  pin27:=int64(0)
  for i:=0;i<1000000;i++ {
    pin27=1
    s+=pin27
    s+=52
  }
  fmt.Printf("s=%d\n", s)
}
