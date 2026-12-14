package main
import ( "fmt"; "os"; "strconv"; "strings" )
func main(){
  data,_:=os.ReadFile(os.Args[1])
  var s int64
  for _, line := range strings.Split(string(data), "\n") {
    if line=="" { continue }
    v,_:=strconv.ParseInt(line,10,64); s+=v
  }
  fmt.Printf("s=%d\n", s)
}
