package main
import ( "fmt"; "io"; "net/http"; "os" )
func main(){
  url:="http://127.0.0.1:"+os.Args[1]+"/"
  var t int64
  for i:=0;i<6000;i++ {
    resp,_:=http.Get(url)
    b,_:=io.ReadAll(resp.Body)
    resp.Body.Close()
    t+=int64(len(b))
  }
  fmt.Printf("t=%d\n", t)
}
