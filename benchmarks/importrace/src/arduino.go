package main
import "fmt"
func main(){
  var n,s int64
  analog := int64(0)
  for {
    analog = 777 + n%251
    s += analog
    n++
    if n >= 20000000 { break }
  }
  fmt.Printf("s=%d n=%d\n", s, n)
}
