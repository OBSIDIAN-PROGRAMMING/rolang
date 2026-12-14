package main
import ( "fmt"; "sync" )
func work(x int64) int64 { var s int64; for i:=int64(0);i<x;i++ { s+=i%7 }; return s }
func main(){
  var wg sync.WaitGroup
  res:=make([]int64,8)
  for k:=0;k<8;k++ { wg.Add(1); go func(k int){ defer wg.Done(); res[k]=work(30000000) }(k) }
  wg.Wait()
  var s int64
  for _,v:=range res { s+=v }
  fmt.Printf("s=%d\n", s)
}
